#include "CargoTubeBuildable.h"

#include "CargoTubeConnectionComponent.h"
#include "CargoTubeConstants.h"
#include "CargoTubeHologram.h"
#include "FGClearanceData.h"

ACargoTubeBuildable::ACargoTubeBuildable()
{
	mConnection0 = CreateDefaultSubobject<UCargoTubeConnectionComponent>(TEXT("CargoTubeConnection0"));
	mConnection0->SetMobility(EComponentMobility::Static);
	mConnection0->SetupAttachment(RootComponent);
	mConnection1 = CreateDefaultSubobject<UCargoTubeConnectionComponent>(TEXT("CargoTubeConnection1"));
	mConnection1->SetMobility(EComponentMobility::Static);
	mConnection1->SetupAttachment(RootComponent);

	mMeshLength = CargoTube::MeshSegmentLengthCm;
	mHologramClass = ACargoTubeHologram::StaticClass();
}

ACargoTubeBuildable* ACargoTubeBuildable::GetNeighbour(int32 end, int32& out_theirEnd) const
{
	out_theirEnd = -1;
	const UFGPipeConnectionComponentBase* mine = GetTubeConnection(end);
	const UFGPipeConnectionComponentBase* other = mine ? mine->GetConnection() : nullptr;
	ACargoTubeBuildable* tube = other ? Cast<ACargoTubeBuildable>(other->GetOwner()) : nullptr;
	if (!tube) return nullptr;
	out_theirEnd = tube->GetTubeConnection(0) == other ? 0 : 1;
	return tube;
}

float ACargoTubeBuildable::GetTubeLength() const
{
	return mSplineComponent ? mSplineComponent->GetSplineLength() : 0.f;
}

void ACargoTubeBuildable::GetPointAtDistance(float distance, FVector& out_location, FVector& out_direction) const
{
	const float d = FMath::Clamp(distance, 0.f, GetTubeLength());
	out_location = mSplineComponent->GetLocationAtDistanceAlongSpline(d, ESplineCoordinateSpace::World);
	out_direction = mSplineComponent->GetDirectionAtDistanceAlongSpline(d, ESplineCoordinateSpace::World);
}

void ACargoTubeBuildable::GenerateCachedClearanceData(TArray<FFGClearanceData>& out_clearanceData)
{
	Super::GenerateCachedClearanceData(out_clearanceData);
	CargoTube::WidenPipeClearance(out_clearanceData);
}

void CargoTube::WidenPipeClearance(TArray<FFGClearanceData>& clearance)
{
	const double half = OuterDiameterCm * 0.5;
	for (FFGClearanceData& data : clearance)
	{
		FBox& box = data.ClearanceBox;
		// Vanilla boxes are centred on the spline in Y/Z; keep that centre and set the half-extent.
		const double cy = (box.Min.Y + box.Max.Y) * 0.5;
		const double cz = (box.Min.Z + box.Max.Z) * 0.5;
		box.Min.Y = cy - half; box.Max.Y = cy + half;
		box.Min.Z = cz - half; box.Max.Z = cz + half;
	}
}
