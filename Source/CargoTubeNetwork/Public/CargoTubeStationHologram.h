#pragma once

#include "CoreMinimal.h"
#include "CargoTubeConstants.h"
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
 * aimed at, aligned with the tube (one click). Aimed anywhere else it stands on its own: the first
 * click places it on the ground, then aiming up or down raises it on legs (like a belt's height)
 * and the second click builds. A tube built through its end snap points links later.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeStationHologram : public AFGBuildableHologram
{
	GENERATED_BODY()

public:
	virtual bool IsValidHitResult(const FHitResult& hitResult) const override;
	virtual bool TrySnapToActor(const FHitResult& hitResult) override;
	virtual void SetHologramLocationAndRotation(const FHitResult& hitResult) override;
	virtual bool DoMultiStepPlacement(bool isInputFromARelease) override;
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
	/** Free-standing, second build step: placed, now raising. The station's ground spot and facing are frozen. */
	bool mAdjustingHeight = false;
	FVector mGroundLocation = FVector::ZeroVector;
	FRotator mGroundRotation = FRotator::ZeroRotator;
	/** Current lift above mGroundLocation (multiples of CargoTube::StationLiftStepCm). */
	float mLiftCm = 0.f;
	/** Raised (mLiftCm >= one step): standing on legs, not on the floor. */
	bool OnLegs() const { return !mSnappedTube.IsValid() && mLiftCm >= CargoTube::StationLiftStepCm; }
	/** Updates mLiftCm from where the builder aims: the point on the aim ray nearest the vertical line through the spot. */
	void UpdateLiftFromAim();
	/** Free-standing: every leg traced from the lifted station reached the ground (SetHologramLocationAndRotation). */
	bool mLegsValid = true;
	/** Their lengths, handed to the new station in ConfigureActor. */
	TArray<float> mLegLengths;
	/** Preview legs (ACargoTubeStation::MakeLegs), made on first use. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> mPreviewLegs;
};
