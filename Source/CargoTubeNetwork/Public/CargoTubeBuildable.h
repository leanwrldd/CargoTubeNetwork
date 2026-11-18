#pragma once

#include "CoreMinimal.h"
#include "Buildables/FGBuildablePipeBase.h"
#include "CargoTubeBuildable.generated.h"

struct FFGClearanceData;

/**
 * Greybox cargo tube: a spline buildable on the same base as pipes and hypertubes, but neither of
 * them, so it carries no fluid and players cannot ride it. Placed with ACargoTubeHologram.
 *
 * The Blueprint subclass (Build_CargoTube, made by Scripts/create_assets.py) sets mMesh,
 * mHologramClass and the display name.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeBuildable : public AFGBuildablePipeBase
{
	GENERATED_BODY()

public:
	ACargoTubeBuildable();

	virtual void BeginPlay() override;

	/** End connection 0 or 1 (spline start / end). */
	UFGPipeConnectionComponentBase* GetTubeConnection(int32 end) const { return end == 0 ? mConnection0 : mConnection1; }

	/** The tube connected at end 0 or 1, and which of its ends that is. Null if nothing is connected. */
	ACargoTubeBuildable* GetNeighbour(int32 end, int32& out_theirEnd) const;

	/** Length of the tube along its spline. */
	float GetTubeLength() const;

	/** World location and travel direction at a distance along the spline. */
	void GetPointAtDistance(float distance, FVector& out_location, FVector& out_direction) const;

protected:
	/** Vanilla builds 1.5 m clearance boxes along the spline; widen them to the tube's size. */
	virtual void GenerateCachedClearanceData(TArray<FFGClearanceData>& out_clearanceData) override;
};

namespace CargoTube
{
	/** Sets the Y/Z (cross-section) extents of vanilla pipe clearance boxes to the cargo tube's diameter. */
	void WidenPipeClearance(TArray<FFGClearanceData>& clearance);
}
