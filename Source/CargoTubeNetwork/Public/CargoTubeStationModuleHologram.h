#pragma once

#include "CoreMinimal.h"
#include "FGConstructDisqualifier.h"
#include "Hologram/FGBuildableHologram.h"
#include "CargoTubeStationModuleHologram.generated.h"

class AFGBuildable;

/** Modules cannot hang under a free-standing station: its legs are there (user decision 2026-11-28). */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeCDNoHangOnLegs : public UFGConstructDisqualifier
{
	GENERATED_BODY()

public:
	UCargoTubeCDNoHangOnLegs();
};

/**
 * Station module hologram: aim at a Cargo Tube Station, or any module on one, and it snaps onto the top of that stack,
 * or under its bottom, lined up with the station. Which end: a module on top or underneath picks its own side; on the
 * station itself, aiming at its upper half builds on top, at its lower half underneath. Cannot be built anywhere else.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeStationModuleHologram : public AFGBuildableHologram
{
	GENERATED_BODY()

public:
	virtual bool IsValidHitResult(const FHitResult& hitResult) const override;
	virtual bool TrySnapToActor(const FHitResult& hitResult) override;
	virtual void CheckValidPlacement() override;
	virtual void CheckValidFloor() override;
	virtual void GetIgnoredClearanceActors(TSet<AActor*>& ignoredActors) const override;

protected:
	/** Tells the new module what it sits on (Modular Balancers' hologram sets GroupLeader the same way). */
	virtual void ConfigureActor(AFGBuildable* inBuildable) const override;

private:
	/** The part the new module attaches to: under it on top, or above it when mSnappedHanging. */
	TWeakObjectPtr<AFGBuildable> mSnappedBelow;
	bool mSnappedHanging = false;
};
