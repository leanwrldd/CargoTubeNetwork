#include "CargoTubeStationHologram.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeConstants.h"
#include "CargoTubeStation.h"
#include "FGConstructDisqualifier.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"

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

bool ACargoTubeStationHologram::DoMultiStepPlacement(bool isInputFromARelease)
{
	// Clamped onto a tube: one click, as before. Free-standing: the first click fixes the spot, the second builds at the
	// height chosen in between (user decision 2026-11-29, like a belt's height step).
	if (mSnappedTube.IsValid() || mAdjustingHeight) return Super::DoMultiStepPlacement(isInputFromARelease);
	mAdjustingHeight = true;
	mGroundLocation = GetActorLocation();
	mGroundRotation = GetActorRotation();
	mLiftCm = 0.f;
	return false;
}

void ACargoTubeStationHologram::UpdateLiftFromAim()
{
	const APawn* pawn = GetConstructionInstigator();
	const AController* controller = pawn ? pawn->GetController() : nullptr;
	if (!controller) return;
	FVector eye;
	FRotator view;
	controller->GetPlayerViewPoint(eye, view);
	// Closest point on the aim ray to the vertical line through the ground spot: its height is the aimed height.
	const FVector dir = view.Vector();
	const FVector toSpot = mGroundLocation - eye;
	const FVector2D dirXY(dir.X, dir.Y);
	const double horiz = dirXY.Size();
	if (horiz < KINDA_SMALL_NUMBER) return;   // looking straight up or down: keep the height
	const double along = FVector2D(toSpot.X, toSpot.Y).Dot(dirXY / horiz) / horiz;   // ray parameter at the spot
	if (along <= 0.0) return;                 // the spot is behind the builder
	const double aimedZ = eye.Z + dir.Z * along;
	const float lift = FMath::Clamp(static_cast<float>(aimedZ - mGroundLocation.Z), 0.f, CargoTube::StationMaxLiftCm);
	mLiftCm = FMath::RoundToFloat(lift / CargoTube::StationLiftStepCm) * CargoTube::StationLiftStepCm;
}

void ACargoTubeStationHologram::SetHologramLocationAndRotation(const FHitResult& hitResult)
{
	if (mAdjustingHeight)
	{
		// Second step: the spot and facing stay; only the height follows the aim.
		UpdateLiftFromAim();
		SetActorLocationAndRotation(mGroundLocation + FVector(0.f, 0.f, mLiftCm), mGroundRotation);
	}
	else
	{
		Super::SetHologramLocationAndRotation(hitResult);   // runs TrySnapToActor
		mLiftCm = 0.f;
	}
	// Our own legs, traced from the lifted station (vanilla legs drew nothing on stations, 2026-11-28).
	if (mPreviewLegs.IsEmpty())
	{
		// Same look as the rest of the hologram: borrow the station mesh's (hologram) material.
		UMaterialInterface* material = nullptr;
		TArray<UStaticMeshComponent*> meshes;
		GetComponents<UStaticMeshComponent>(meshes);
		for (const UStaticMeshComponent* mesh : meshes) if (mesh && mesh->GetMaterial(0)) { material = mesh->GetMaterial(0); break; }
		for (UStaticMeshComponent* leg : ACargoTubeStation::MakeLegs(this))
		{
			if (material) for (int32 i = 0; i < leg->GetNumMaterials(); ++i) leg->SetMaterial(i, material);
			mPreviewLegs.Add(leg);
		}
	}
	mLegLengths.Reset();
	mLegsValid = true;
	if (OnLegs()) mLegsValid = ACargoTubeStation::TraceLegs(GetWorld(), GetActorTransform(), { this }, mLegLengths);
	TArray<UStaticMeshComponent*> legs;
	for (UStaticMeshComponent* leg : mPreviewLegs) legs.Add(leg);
	ACargoTubeStation::PoseLegs(legs, mLegLengths);
}

void ACargoTubeStationHologram::CheckValidPlacement()
{
	Super::CheckValidPlacement();
	// Not snapped = free-standing, allowed since 2026-11-28; only a clamped station has tube checks.
	if (!mSnappedTube.IsValid())
	{
		// On the ground it needs a floor like any building (vanilla's test, CheckValidFloor). Raised on legs, vanilla's
		// test would fail (its base is in the air): it fails only if one of our legs misses the ground.
		if (OnLegs())
		{
			mConstructDisqualifiers.Remove(UFGCDInvalidFloor::StaticClass());
			if (!mLegsValid) AddConstructDisqualifier(UFGCDInvalidFloor::StaticClass());
		}
		return;
	}
	mConstructDisqualifiers.Remove(UFGCDInvalidFloor::StaticClass());   // hangs off the tube: no floor needed
	if (!mTubeStraight)
		AddConstructDisqualifier(UCargoTubeCDStraightTube::StaticClass());
	else if (FMath::Abs(mTubePitch) > CargoTube::StationMaxSlopeDeg + 0.05f)
		AddConstructDisqualifier(UCargoTubeCDTubeTooSteep::StaticClass());
}

#undef LOCTEXT_NAMESPACE

void ACargoTubeStationHologram::CheckValidFloor()
{
	// Clamped stations hang off the tube; raised ones stand on legs (checked in CheckValidPlacement). Only a
	// free-standing station still on the ground needs vanilla's floor.
	if (!mSnappedTube.IsValid() && !OnLegs()) Super::CheckValidFloor();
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
	if (ACargoTubeStation* station = Cast<ACargoTubeStation>(inBuildable))
	{
		station->SetInitialMode(ECargoStationMode::Supply);
		station->SetFreeStanding(!mSnappedTube.IsValid());
		// Leg lengths from the station's final transform, before its BeginPlay makes the legs. Built on the ground: none.
		if (OnLegs())
		{
			TArray<float> lengths;
			ACargoTubeStation::TraceLegs(GetWorld(), station->GetActorTransform(), { station, this }, lengths);
			station->SetLegLengths(lengths);
		}
	}
}
