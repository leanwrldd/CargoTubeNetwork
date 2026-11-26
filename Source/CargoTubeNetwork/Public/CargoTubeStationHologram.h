#pragma once

#include "CoreMinimal.h"
#include "FGConstructDisqualifier.h"
#include "Hologram/FGBuildableHologram.h"
#include "CargoTubeStationHologram.generated.h"

class ACargoTubeBuildable;

/** The tube under the station curves, so the station's clamp arms could not grip it. */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeCDStraightTube : public UFGConstructDisqualifier
{
	GENERATED_BODY()

public:
	UCargoTubeCDStraightTube();
};

/** The tube under the station is straight but slopes more than CargoTube::StationMaxSlopeDeg. */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeCDTubeTooSteep : public UFGConstructDisqualifier
{
	GENERATED_BODY()

public:
	UCargoTubeCDTubeTooSteep();
};

/**
 * Station hologram: aim at a cargo tube and the station snaps flush beside it, on the side you
 * aimed at, aligned with the tube. Cannot be built anywhere else.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeStationHologram : public AFGBuildableHologram
{
	GENERATED_BODY()

public:
	virtual bool IsValidHitResult(const FHitResult& hitResult) const override;
	virtual bool TrySnapToActor(const FHitResult& hitResult) override;
	virtual void CheckValidPlacement() override;
	virtual void CheckValidFloor() override;
	virtual void GetIgnoredClearanceActors(TSet<AActor*>& ignoredActors) const override;

protected:
	/** New stations start in Supply mode. */
	virtual void ConfigureActor(class AFGBuildable* inBuildable) const override;

private:
	TWeakObjectPtr<ACargoTubeBuildable> mSnappedTube;
	/** Whether the snapped tube runs straight along the whole station (see TrySnapToActor). */
	bool mTubeStraight = false;
	/** The snapped tube's slope along the station's +X (degrees); the preview's clamp arms follow it. */
	float mTubePitch = 0.f;
};
