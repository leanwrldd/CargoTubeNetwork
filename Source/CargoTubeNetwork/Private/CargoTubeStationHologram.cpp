#include "CargoTubeStationHologram.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeStation.h"
#include "FGConstructDisqualifier.h"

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
		return Super::TrySnapToActor(hitResult);
	}

	const float key = spline->FindInputKeyClosestToWorldLocation(hitResult.ImpactPoint);
	const FVector point = spline->GetLocationAtSplineInputKey(key, ESplineCoordinateSpace::World);
	FVector along = spline->GetDirectionAtSplineInputKey(key, ESplineCoordinateSpace::World);
	along.Z = 0.f;
	if (!along.Normalize()) along = FVector::ForwardVector;   // vertical tube: no side to stand on, pick one
	const FVector right = FVector::CrossProduct(FVector::UpVector, along);
	const float side = FVector::DotProduct(hitResult.ImpactPoint - point, right) >= 0.f ? 1.f : -1.f;

	// Station +X runs along the tube and its -Y faces the tube, whichever side it is on.
	const FRotator rotation = FRotationMatrix::MakeFromXZ(along * side, FVector::UpVector).Rotator();
	const FVector location = point - rotation.RotateVector(ACargoTubeStation::TubeAttachLocal());
	SetActorLocationAndRotation(location, rotation);
	mSnappedTube = tube;
	return true;
}

void ACargoTubeStationHologram::CheckValidPlacement()
{
	Super::CheckValidPlacement();
	if (!mSnappedTube.IsValid())
		AddConstructDisqualifier(UFGCDMustSnap::StaticClass());
}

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
