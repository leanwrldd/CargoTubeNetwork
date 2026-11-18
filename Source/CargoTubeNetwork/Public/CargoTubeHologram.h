#pragma once

#include "CoreMinimal.h"
#include "Hologram/FGPipelineHologram.h"
#include "CargoTubeHologram.generated.h"

/**
 * Places cargo tubes with the vanilla pipe/hypertube routing and build modes, scaled up:
 * bend radii and clearance follow CargoTube::OuterDiameterCm. Validates every routed spline before
 * it reaches the spline component and keeps the last good one if routing produces garbage.
 *
 * The Blueprint subclass (Holo_CargoTube) copies the build modes and support recipes from
 * the vanilla Holo_PipeHyper.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeHologram : public AFGPipelineHologram
{
	GENERATED_BODY()

public:
	ACargoTubeHologram();

private:
	// Supports: the vanilla pipe hologram's first build step IS its support pole, and
	// SetHologramLocationAndRotation dereferences the pole children unchecked, so they must stay.
	// Holo_CargoTube points mDefaultPipelineSupportRecipe at our own Recipe_CargoTubeSupport
	// (tube-sized pole heights, no vertical tilt) instead. Disabling the poles (tried in 186f7c4)
	// made the hologram invisible and unplaceable ("Pipe must snap to a Pipe Support...").

	/** Before the first click, keep the preview stub a straight, level piece so rotating it cannot twist the mesh. */
	void StraightenStartStub();

	virtual void UpdateSplineComponent() override;
	virtual void UpdateClearanceData() override;

	/** Returns why the spline is unusable, or nullptr when it is fine. */
	const TCHAR* ValidateSpline(const TArray<FSplinePointData>& spline) const;

	TArray<FSplinePointData> mLastValidSplineData;
	double mLastRejectLogTime = -1.0;
};
