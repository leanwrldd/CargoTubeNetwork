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
