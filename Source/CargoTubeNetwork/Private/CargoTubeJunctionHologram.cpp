#include "CargoTubeJunctionHologram.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeConnectionComponent.h"
#include "CargoTubeConstants.h"
#include "CargoTubeJunction.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeStationHologram.h"
#include "FGConstructDisqualifier.h"

#define LOCTEXT_NAMESPACE "CargoTubeNetwork"

UCargoTubeCDJunctionTubeLevel::UCargoTubeCDJunctionTubeLevel()
{
	mDisqfualifyingText = LOCTEXT("JunctionTubeLevel", "Tube too steep for a junction here!");
}

UCargoTubeCDJunctionTubeShort::UCargoTubeCDJunctionTubeShort()
{
	mDisqfualifyingText = LOCTEXT("JunctionTubeShort", "Tube too short to fit a junction into!");
}

#undef LOCTEXT_NAMESPACE

namespace
{
	constexpr int32 JunctionStraightSamples = 9;
	/** Port 2 (-X) faces back along the tube's direction, port 0 (+X) forward along it. */
	constexpr int32 JunctionBackPort = 2;
	constexpr int32 JunctionForwardPort = 0;

	/** A tube end a junction port may link to: free, or held only by a support's snap-only connection. */
	bool IsTubeEndFreeForJunction(const ACargoTubeBuildable* tube, int32 end)
	{
		const UFGPipeConnectionComponentBase* conn = tube->GetTubeConnection(end);
		if (!IsValid(conn)) return false;
		const UFGPipeConnectionComponentBase* partner = conn->GetConnection();
		return !partner || !partner->IsA<UCargoTubeConnectionComponent>();
	}

	float JunctionSlopeDeg(const FVector& dir)
	{
		return FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(dir.GetSafeNormal().Z, -1.f, 1.f)));
	}

	/** Junction rotation with port 0 (+X) along `along`: pitched with it, roll 0, so ports 1 / 3 stay level. */
	FRotator AlongRotation(const FVector& along)
	{
		const FVector dir = along.GetSafeNormal();
		return dir.IsNearlyZero() ? FRotator::ZeroRotator : dir.Rotation();
	}

	/** Upright on `up` (a vertical port's axis), port 0 the way the player looks, flattened onto the plane across `up`. */
	FRotator UprightRotation(const FVector& up, const FHitResult& hitResult)
	{
		FVector view = hitResult.TraceEnd - hitResult.TraceStart;
		view -= up * FVector::DotProduct(view, up);
		if (!view.Normalize()) view = FVector::CrossProduct(up, FVector::RightVector).GetSafeNormal();
		return FRotationMatrix::MakeFromZX(up, view).Rotator();
	}
}

bool ACargoTubeJunctionHologram::BuildsBottomPort() const
{
	const ACargoTubeJunction* junction = GetDefaultBuildable<ACargoTubeJunction>();
	return junction && junction->HasBottomPort();
}

void ACargoTubeJunctionHologram::PlaceCentre(const FVector& centre, const FRotator& rotation)
{
	SetActorLocationAndRotation(centre - rotation.RotateVector(FVector(0.f, 0.f, CargoTube::JunctionPortHeightCm)), rotation);
}

void ACargoTubeJunctionHologram::SetHologramLocationAndRotation(const FHitResult& hitResult)
{
	Super::SetHologramLocationAndRotation(hitResult);
	// Free placement of the bottom entry junction: its bottom port sits on the aimed surface instead of 4 m inside it.
	if (mSnap == ESnap::None && BuildsBottomPort())
		AddActorWorldOffset(GetActorUpVector() * (CargoTube::JunctionPortOffsetCm - CargoTube::JunctionPortHeightCm));
}

void ACargoTubeJunctionHologram::ClearSnap()
{
	mSnap = ESnap::None;
	mSnappedTube = nullptr;
	mSpliceAt = 0.f;
	mSnappedEnd = -1;
	mTubeTooShort = false;
	mTubeStraight = true;
	mTubeSlopeDeg = 0.f;
	mTubeRunsDown = false;
}

bool ACargoTubeJunctionHologram::IsValidHitResult(const FHitResult& hitResult) const
{
	return Cast<ACargoTubeBuildable>(hitResult.GetActor()) != nullptr || Super::IsValidHitResult(hitResult);
}

bool ACargoTubeJunctionHologram::TrySnapToActor(const FHitResult& hitResult)
{
	ACargoTubeBuildable* tube = Cast<ACargoTubeBuildable>(hitResult.GetActor());
	USplineComponent* spline = tube ? tube->GetSplineComponent() : nullptr;
	ClearSnap();
	if (!IsValid(spline) || spline->GetNumberOfSplinePoints() < 2) return Super::TrySnapToActor(hitResult);

	const float length = tube->GetTubeLength();
	const float key = spline->FindInputKeyClosestToWorldLocation(hitResult.ImpactPoint);
	const float aimed = spline->GetDistanceAlongSplineAtSplineInputKey(key);
	const float reach = CargoTube::JunctionPortOffsetCm + CargoTube::JunctionMinRemnantCm;
	mSnappedTube = tube;

	// Near a free end: the junction continues the tube from there.
	const int32 end = aimed < reach && aimed <= length * 0.5f ? 0 : (aimed > length - reach ? 1 : -1);
	if (end >= 0 && IsTubeEndFreeForJunction(tube, end))
	{
		FVector location, direction;
		tube->GetPointAtDistance(end == 0 ? 0.f : length, location, direction);
		const FVector outward = (end == 0 ? -direction : direction).GetSafeNormal();
		mSnappedEnd = end;
		const float vertical = FMath::Cos(FMath::DegreesToRadians(CargoTube::JunctionBottomSnapMaxTiltDeg));
		if (BuildsBottomPort() && FMath::Abs(outward.Z) >= vertical)
		{
			// The tube comes up from below: port 4 (-Z) sits on the end; it hangs down from above: port 5 (+Z). The
			// junction's up runs along the tube, and port 0 points the way the player looks.
			const bool fromBelow = outward.Z > 0.f;
			mSnap = fromBelow ? ESnap::AtEndBottom : ESnap::AtEndTop;
			mTubeSlopeDeg = 0.f;
			PlaceCentre(location + outward * CargoTube::JunctionPortOffsetCm, UprightRotation(fromBelow ? outward : -outward, hitResult));
			return true;
		}
		// Port 2 (-X) sits on the end facing the tube, so +X points away from it, pitched with the end.
		mSnap = ESnap::AtEnd;
		mTubeSlopeDeg = JunctionSlopeDeg(outward);
		PlaceCentre(location + outward * CargoTube::JunctionPortOffsetCm, AlongRotation(outward));
		return true;
	}

	// Mid-tube: cut it. Aims too close to an end slide inward so both pieces keep JunctionMinRemnantCm.
	mSnap = ESnap::OnTube;
	mTubeTooShort = length < 2.f * reach;
	mSpliceAt = mTubeTooShort ? length * 0.5f : FMath::Clamp(aimed, reach, length - reach);
	FVector point, direction;
	tube->GetPointAtDistance(mSpliceAt, point, direction);
	direction = direction.GetSafeNormal();
	mTubeSlopeDeg = JunctionSlopeDeg(direction);

	// The cut ends must land on the ports: the tube runs straight across the junction.
	float worst = 0.f;
	for (int32 i = 0; i < JunctionStraightSamples; ++i)
	{
		const float d = FMath::Clamp(mSpliceAt - CargoTube::JunctionPortOffsetCm + 2.f * CargoTube::JunctionPortOffsetCm * i / (JunctionStraightSamples - 1),
			0.f, length);
		FVector sample, sampleDir;
		tube->GetPointAtDistance(d, sample, sampleDir);
		const FVector offset = sample - point;
		worst = FMath::Max(worst, (offset - direction * FVector::DotProduct(offset, direction)).Size());
	}
	mTubeStraight = worst <= CargoTube::JunctionStraightToleranceCm;

	// A (near) vertical tube through the bottom entry junction: upright on it, the cut ends on ports 4 and 5.
	if (BuildsBottomPort() && FMath::Abs(direction.Z) >= FMath::Cos(FMath::DegreesToRadians(CargoTube::JunctionBottomSnapMaxTiltDeg)))
	{
		mSnap = ESnap::OnTubeVertical;
		mTubeRunsDown = direction.Z < 0.f;
		mTubeSlopeDeg = 0.f;
		PlaceCentre(point, UprightRotation(mTubeRunsDown ? -direction : direction, hitResult));
		return true;
	}

	// Pitched with the tube, so both cut ends land on ports 2 and 0 whatever the slope.
	PlaceCentre(point, AlongRotation(direction));
	return true;
}

void ACargoTubeJunctionHologram::CheckValidPlacement()
{
	Super::CheckValidPlacement();
	if (mSnap == ESnap::None) return;
	if (!mSnappedTube.IsValid())
		AddConstructDisqualifier(UFGCDMustSnap::StaticClass());
	else if ((mSnap == ESnap::OnTube || mSnap == ESnap::OnTubeVertical) && mTubeTooShort)
		AddConstructDisqualifier(UCargoTubeCDJunctionTubeShort::StaticClass());
	else if ((mSnap == ESnap::OnTube || mSnap == ESnap::OnTubeVertical) && !mTubeStraight)
		AddConstructDisqualifier(UCargoTubeCDStraightTube::StaticClass());
	else if (FMath::Abs(mTubeSlopeDeg) > CargoTube::JunctionMaxTubeSlopeDeg)
		AddConstructDisqualifier(UCargoTubeCDJunctionTubeLevel::StaticClass());
}

void ACargoTubeJunctionHologram::CheckValidFloor()
{
	// On a tube the junction hangs in the line like a hypertube junction; it needs no floor. Neither does the bottom
	// entry junction placed freely: it stands on its bottom port's collar.
	if (mSnap == ESnap::None && !BuildsBottomPort()) Super::CheckValidFloor();
}

void ACargoTubeJunctionHologram::GetIgnoredClearanceActors(TSet<AActor*>& ignoredActors) const
{
	Super::GetIgnoredClearanceActors(ignoredActors);
	if (mSnap != ESnap::None && mSnappedTube.IsValid()) ignoredActors.Add(mSnappedTube.Get());
}

void ACargoTubeJunctionHologram::ConfigureComponents(AFGBuildable* inBuildable) const
{
	Super::ConfigureComponents(inBuildable);
	ACargoTubeJunction* junction = Cast<ACargoTubeJunction>(inBuildable);
	ACargoTubeBuildable* tube = mSnappedTube.Get();
	if (!junction || !IsValid(tube) || mSnap == ESnap::None || !junction->HasAuthority()) return;

	auto link = [junction](int32 port, UFGPipeConnectionComponentBase* tubeEnd)
	{
		UCargoTubeConnectionComponent* mine = junction->GetPort(port);
		if (!IsValid(mine) || !IsValid(tubeEnd)) return;
		// SetConnection refuses (warning only) when either side is already linked; a support's snap-only link gives way.
		if (UFGPipeConnectionComponentBase* partner = tubeEnd->GetConnection())
		{
			UE_LOG(LogCargoTube, Log, TEXT("Junction build: clearing link %s of %s from tube end %s of %s"), *partner->GetName(),
				*GetNameSafe(partner->GetOwner()), *tubeEnd->GetName(), *GetNameSafe(tubeEnd->GetOwner()));
			tubeEnd->ClearConnection();
		}
		mine->SetConnection(tubeEnd);
		// The tube twists its end onto the port's cross-section (a pitched junction's side ports are rolled).
		if (ACargoTubeBuildable* linked = Cast<ACargoTubeBuildable>(tubeEnd->GetOwner())) linked->RefreshEndRolls();
		UE_LOG(LogCargoTube, Log, TEXT("Junction build: %s port %d linked to %s of %s (%.0f cm apart)"), *junction->GetName(), port,
			*tubeEnd->GetName(), *GetNameSafe(tubeEnd->GetOwner()),
			FVector::Dist(junction->GetPortWorldLocation(port), tubeEnd->GetComponentLocation()));
	};

	if (mSnap == ESnap::AtEnd || mSnap == ESnap::AtEndBottom || mSnap == ESnap::AtEndTop)
	{
		const int32 port = mSnap == ESnap::AtEndBottom ? ACargoTubeJunction::BottomPort
			: mSnap == ESnap::AtEndTop ? ACargoTubeJunction::TopPort : JunctionBackPort;
		link(port, tube->GetTubeConnection(mSnappedEnd));
		return;
	}

	// Pieces come back as [0, at - offset] and [at + offset, length], outer ends relinked to what they had; the cut ends are
	// piece 0's connection 1 (behind the junction, port 2) and piece 1's connection 0 (ahead of it, port 0).
	const FString tubeName = tube->GetName();
	TArray<AFGBuildablePipeBase*> pieces = AFGBuildablePipeBase::Splice(tube, mSpliceAt, 2.f * CargoTube::JunctionPortOffsetCm, junction);
	if (pieces.Num() != 2 || !IsValid(pieces[0]) || !IsValid(pieces[1]))
	{
		UE_LOG(LogCargoTube, Warning, TEXT("Junction build: splicing %s at %.0f cm failed (%d pieces); junction left unlinked"),
			*tubeName, mSpliceAt, pieces.Num());
		return;
	}
	UE_LOG(LogCargoTube, Log, TEXT("Junction build: spliced %s at %.0f cm into %s and %s"), *tubeName, mSpliceAt,
		*pieces[0]->GetName(), *pieces[1]->GetName());
	int32 behind = JunctionBackPort, ahead = JunctionForwardPort;
	if (mSnap == ESnap::OnTubeVertical)
	{
		// Piece 0 is the stretch before the cut: below the junction on a tube running up, above it on one running down.
		behind = mTubeRunsDown ? ACargoTubeJunction::TopPort : ACargoTubeJunction::BottomPort;
		ahead = mTubeRunsDown ? ACargoTubeJunction::BottomPort : ACargoTubeJunction::TopPort;
	}
	link(behind, pieces[0]->GetConnection1());
	link(ahead, pieces[1]->GetConnection0());
}
