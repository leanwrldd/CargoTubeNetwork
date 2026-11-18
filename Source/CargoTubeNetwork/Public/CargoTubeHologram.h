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

	virtual void SetHologramLocationAndRotation(const FHitResult& hitResult) override;
	virtual bool TrySnapToActor(const FHitResult& hitResult) override;

protected:
	virtual void CheckValidPlacement() override;

private:
	/**
	 * The vanilla pipe hologram always spawns hypertube-sized support poles as children and cannot
	 * run without them (SetHologramLocationAndRotation dereferences them unchecked), so instead of
	 * removing them we keep them disabled: hidden, not charged, not built. Vanilla does the same
	 * when a pipe snaps to an existing connection. Until the tube has its own 6 m support it floats.
	 */
	void DisableSupportChildren();

	/** Before the first click, keep the preview stub a straight, level piece so rotating it cannot twist the mesh. */
	void StraightenStartStub();

	virtual void UpdateSplineComponent() override;
	virtual void UpdateClearanceData() override;

	/** Returns why the spline is unusable, or nullptr when it is fine. */
	const TCHAR* ValidateSpline(const TArray<FSplinePointData>& spline) const;

	TArray<FSplinePointData> mLastValidSplineData;
	double mLastRejectLogTime = -1.0;
};
