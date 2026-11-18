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
	virtual void UpdateSplineComponent() override;
	virtual void UpdateClearanceData() override;

	/** Returns why the spline is unusable, or nullptr when it is fine. */
	const TCHAR* ValidateSpline(const TArray<FSplinePointData>& spline) const;

	TArray<FSplinePointData> mLastValidSplineData;
	double mLastRejectLogTime = -1.0;
};
