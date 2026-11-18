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

protected:
	/** Vanilla builds 1.5 m clearance boxes along the spline; widen them to the tube's size. */
	virtual void GenerateCachedClearanceData(TArray<FFGClearanceData>& out_clearanceData) override;
};

namespace CargoTube
{
	/** Sets the Y/Z (cross-section) extents of vanilla pipe clearance boxes to the cargo tube's diameter. */
	void WidenPipeClearance(TArray<FFGClearanceData>& clearance);
}
