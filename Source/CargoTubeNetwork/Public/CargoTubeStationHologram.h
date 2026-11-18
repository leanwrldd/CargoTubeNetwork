#pragma once

#include "CoreMinimal.h"
#include "Hologram/FGBuildableHologram.h"
#include "CargoTubeStationHologram.generated.h"

class ACargoTubeBuildable;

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

private:
	TWeakObjectPtr<ACargoTubeBuildable> mSnappedTube;
};
