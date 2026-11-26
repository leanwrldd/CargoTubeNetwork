#include "CargoTubeStationHologram.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeConstants.h"
#include "CargoTubeStation.h"
#include "FGConstructDisqualifier.h"

#define LOCTEXT_NAMESPACE "CargoTubeNetwork"

UCargoTubeCDStraightTube::UCargoTubeCDStraightTube()
{
	mDisqfualifyingText = LOCTEXT("NeedsStraightTube", "Needs a straight stretch of tube!");
}

UCargoTubeCDTubeTooSteep::UCargoTubeCDTubeTooSteep()
{
	mDisqfualifyingText = FText::Format(LOCTEXT("TubeTooSteep", "Tube too steep here: stations clamp to slopes up to {0} degrees!"),
		FText::AsNumber(FMath::RoundToInt(CargoTube::StationMaxSlopeDeg)));
}

namespace
{
	// The station body is level; its clamp arms and collar are one rigid mesh pitched to the tube's slope, so they
	// wrap a straight tube of any slope up to CargoTube::StationMaxSlopeDeg. Any farther off straight and the arms
	// visibly float off or sink into a curved tube (a 16 m bend is ~1.3 m off at the arms).
	constexpr float StraightToleranceCm = 10.f;
	constexpr int32 StraightSamples = 9;

	/**
	 * Largest distance of the spline's centre line from the straight line through `point` along `dir` (the tube's
	 * own direction there, slope included) over the station's length. Sampled within this tube only: a station
	 * across a joint is checked up to the tube's end.
	 */
	float MaxDeviationFromLine(const USplineComponent* spline, float key, const FVector& point, const FVector& dir)
	{
		const float half = ACargoTubeStation::Footprint().X * 0.5f;
		const float length = spline->GetSplineLength();
		const float at = spline->GetDistanceAlongSplineAtSplineInputKey(key);
		float worst = 0.f;
		for (int32 i = 0; i < StraightSamples; ++i)
		{
			const float d = FMath::Clamp(at - half + 2.f * half * i / (StraightSamples - 1), 0.f, length);
			const FVector offset = spline->GetLocationAtDistanceAlongSpline(d, ESplineCoordinateSpace::World) - point;
			worst = FMath::Max(worst, (offset - dir * FVector::DotProduct(offset, dir)).Size());
		}
		return worst;
	}
}

bool ACargoTubeStationHologram::IsValidHitResult(const FHitResult& hitResult) const
{
	return Cast<ACargoTubeBuildable>(hitResult.GetActor()) != nullptr || Super::IsValidHitResult(hitResult);
}

bool ACargoTubeStationHologram::TrySnapToActor(const FHitResult& hitResult)
{
	ACargoTubeBuildable* tube = Cast<ACargoTubeBuildable>(hitResult.GetActor());
	USplineComponent* spline = tube ? tube->GetSplineComponent() : nullptr;
	if (!spline)
	{
		mSnappedTube = nullptr;
		mTubeStraight = false;
		mTubePitch = 0.f;
		ACargoTubeStation::PoseClamp(this, 0.f);
		return Super::TrySnapToActor(hitResult);
	}

	const float key = spline->FindInputKeyClosestToWorldLocation(hitResult.ImpactPoint);
	const FVector point = spline->GetLocationAtSplineInputKey(key, ESplineCoordinateSpace::World);
	const FVector tubeDir = spline->GetDirectionAtSplineInputKey(key, ESplineCoordinateSpace::World);
	FVector along = tubeDir;
	along.Z = 0.f;
	if (!along.Normalize()) along = FVector::ForwardVector;   // vertical tube: no side to stand on, pick one
	const FVector right = FVector::CrossProduct(FVector::UpVector, along);
	const float side = FVector::DotProduct(hitResult.ImpactPoint - point, right) >= 0.f ? 1.f : -1.f;

	// Station +X runs along the tube and its -Y faces the tube, whichever side it is on.
	const FRotator rotation = FRotationMatrix::MakeFromXZ(along * side, FVector::UpVector).Rotator();
	const FVector location = point - rotation.RotateVector(ACargoTubeStation::TubeAttachLocal());
	SetActorLocationAndRotation(location, rotation);
	mSnappedTube = tube;
	// Still snaps on a curve or steep slope so the player sees where it would go; CheckValidPlacement then refuses it.
	mTubeStraight = MaxDeviationFromLine(spline, key, point, tubeDir.GetSafeNormal()) <= StraightToleranceCm;
	mTubePitch = ACargoTubeStation::TubePitchFor(tubeDir, rotation);
	ACargoTubeStation::PoseClamp(this, FMath::Clamp(mTubePitch, -CargoTube::StationMaxSlopeDeg, CargoTube::StationMaxSlopeDeg));
	return true;
}

void ACargoTubeStationHologram::CheckValidPlacement()
{
	Super::CheckValidPlacement();
	if (!mSnappedTube.IsValid())
		AddConstructDisqualifier(UFGCDMustSnap::StaticClass());
	else if (!mTubeStraight)
		AddConstructDisqualifier(UCargoTubeCDStraightTube::StaticClass());
	else if (FMath::Abs(mTubePitch) > CargoTube::StationMaxSlopeDeg + 0.05f)
		AddConstructDisqualifier(UCargoTubeCDTubeTooSteep::StaticClass());
}

#undef LOCTEXT_NAMESPACE

void ACargoTubeStationHologram::CheckValidFloor()
{
	// Stations hang off the tube; they need no floor under them.
	if (!mSnappedTube.IsValid()) Super::CheckValidFloor();
}

void ACargoTubeStationHologram::GetIgnoredClearanceActors(TSet<AActor*>& ignoredActors) const
{
	Super::GetIgnoredClearanceActors(ignoredActors);
	if (mSnappedTube.IsValid()) ignoredActors.Add(mSnappedTube.Get());
}

void ACargoTubeStationHologram::ConfigureActor(AFGBuildable* inBuildable) const
{
	Super::ConfigureActor(inBuildable);
	// Runs before the station's BeginPlay, whose ApplyMode sets up the port and filters for this mode.
	if (ACargoTubeStation* station = Cast<ACargoTubeStation>(inBuildable)) station->SetInitialMode(ECargoStationMode::Supply);
}
