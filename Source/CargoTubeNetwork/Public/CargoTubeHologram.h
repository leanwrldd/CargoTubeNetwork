#pragma once

#include "CoreMinimal.h"
#include "FGConstructDisqualifier.h"
#include "Hologram/FGPipelineHologram.h"
#include "CargoTubeHologram.generated.h"

/** A tube end is higher above the ground than the tallest support, so the support would not reach it. */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeCDSupportTooShort : public UFGConstructDisqualifier
{
	GENERATED_BODY()

public:
	UCargoTubeCDSupportTooShort();
};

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

	/** Also accepts a hit on a built tube, support or tubeless station that has a free end or snap point. */
	virtual bool IsValidHitResult(const FHitResult& hitResult) const override;

	/**
	 * Snaps the start (or the end) to a free cargo tube end near the hit. Vanilla only looks 350 cm
	 * around the hit point, while on a 16 m tube the hit is up to 8 m+ from the end's connection.
	 */
	virtual bool TrySnapToActor(const FHitResult& hitResult) override;

	/**
	 * Forces mDefaultPipelineSupportRecipe to Recipe_CargoTubeSupport before vanilla spawns the start/end pole
	 * children. Seen in game 2026-11-28 (0.2.0): the children came up as the vanilla Holo_PipelineSupport
	 * (hypertube pole, hidden inside the 16 m tube) although the Holo_CargoTube asset points at our recipe.
	 */
	virtual void SpawnChildren(AActor* hologramOwner, FVector spawnLocation, APawn* hologramInstigator) override;

	/** Also ignores the stations along this tube, which hug it. */
	virtual void GetIgnoredClearanceActors(TSet<AActor*>& ignoredActors) const override;

protected:
	/** Refuses a tube end its support pole cannot reach (the drop is taller than the tallest support). */
	virtual void CheckValidPlacement() override;

	/** Clears a snapped tube end's link to its support's snap-only connection so the new tube can link to it. */
	virtual void ConfigureComponents(class AFGBuildable* inBuildable) const override;

private:
	// Supports: the vanilla pipe hologram's first build step IS its support pole, and
	// SetHologramLocationAndRotation dereferences the pole children unchecked, so they must stay.
	// Holo_CargoTube points mDefaultPipelineSupportRecipe at our own Recipe_CargoTubeSupport
	// (tube-sized pole heights, no vertical tilt) instead. Disabling the poles (tried in 186f7c4)
	// made the hologram invisible and unplaceable ("Pipe must snap to a Pipe Support...").

	/**
	 * Before the first click, replace whatever vanilla routed for the preview stub with one straight piece
	 * (level unless the start is snapped to a tube end), so rotating it cannot curl the mesh.
	 */
	void StraightenStartStub();

	virtual void UpdateSplineComponent() override;
	virtual void UpdateClearanceData() override;

	/** Returns why the spline is unusable, or nullptr when it is fine. */
	const TCHAR* ValidateSpline(const TArray<FSplinePointData>& spline) const;

	/**
	 * The free cargo tube end the given end of this hologram (0 start, 1 end) should snap to for this hit, or null.
	 * out_info describes a miss when the hit was on a tube or a support, and stays empty otherwise.
	 */
	UFGPipeConnectionComponentBase* FindFreeTubeEnd(const FHitResult& hitResult, int32 end, FString& out_info) const;

	/** True in the build steps where vanilla snaps an end to a connection. */
	bool IsConnectionSnapStep(int32& out_end) const;

	/** Once a second: everything that could carry the pre-click yaw, and what the stub ended up as. */
	void LogStubDiagnostics(const FVector& vanillaFirst, const FVector& vanillaLast, const FVector& finalDir, bool usedPole);
	double mLastStubLogTime = -1.0;

	/** Once a second before the first click: the spline component's points and the first spline mesh's state. */
	void LogSplineComponentDiagnostics();
	double mLastSplineCompLogTime = -1.0;

	/** Gives every preview spline mesh an upright up vector, matching the built tube and the pod lanes. */
	void KeepCrossSectionUpright();

	/** Hides the plain (non-spline) tube-mesh components that sit unrotated at the start. */
	void HideStrayPreviewMeshes();

	/** Every 2 s before the first click: every primitive on this hologram and its pole children. */
	void LogPrimitiveDump();
	double mLastPrimitiveDumpTime = -1.0;

	/** Rate-limited LogCargoTube line for the snap path. */
	void LogSnap(const FString& text);

	double mLastSupportShortLogTime = -1.0;

	TArray<FSplinePointData> mLastValidSplineData;
	double mLastRejectLogTime = -1.0;
	FString mLastSnapLog;
	double mLastSnapLogTime = -1.0;
};
