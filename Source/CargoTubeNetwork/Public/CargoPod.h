#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CargoTubeRouting.h"
#include "CargoPod.generated.h"

class ACargoTubeStation;
class UFGItemDescriptor;
class UStaticMesh;
class UStaticMeshComponent;

UENUM(BlueprintType)
enum class ECargoPodState : uint8
{
	IdleAtHome,
	ToSupplier,
	Loading,
	ToHome,
	Unloading,
};

/**
 * Self-propelled cargo pod (greybox, step 3). A plain replicated actor, not an AFGVehicle.
 *
 * Owned by one Request station ("home"). The server runs the whole trip in Tick (game thread, so
 * touching inventories is safe): when home is short, route to the nearest Supply station with
 * stock, wait LoadSeconds while loading, ride home, unload, repeat. Movement replicates through
 * the actor's replicated movement; state and cargo replicate for display.
 *
 * Not saved: pods are respawned by their station on load, and cargo in transit is lost (prototype).
 * Single lane per direction: a pod rides in the lane to the right of its travel direction.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoPod : public AActor
{
	GENERATED_BODY()

public:
	ACargoPod();

	virtual void PostInitializeComponents() override;
	virtual void Tick(float dt) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Server: called by the station right after spawning. Parks the pod at home. */
	void InitHome(ACargoTubeStation* home);

	bool IsIdleAtHome() const { return mState == ECargoPodState::IdleAtHome; }
	ECargoPodState GetState() const { return mState; }
	int32 GetCargoCount() const { return mCargoCount; }

	/** Mesh for the pod body. Set on the Blueprint (BP_CargoPod); swap here for the real model. */
	UPROPERTY(EditDefaultsOnly, Category = "CargoTube")
	TObjectPtr<UStaticMesh> mPodMesh;

	UPROPERTY(EditDefaultsOnly, Category = "CargoTube")
	float SpeedCmPerSec = 2000.f;

	UPROPERTY(EditDefaultsOnly, Category = "CargoTube")
	float LoadSeconds = 3.f;

	/** How far the pod rides from the tube's centre line, sideways into its lane. */
	UPROPERTY(EditDefaultsOnly, Category = "CargoTube")
	float LaneOffsetCm = 373.f;   // CargoTube::LaneOffsetCm, set in the constructor

private:
	void TickIdle();
	/** Moves along mLegs; returns true on arrival. False with empty legs = route broke. */
	bool TickTravel(float dt);
	void PlaceAt(const FCargoTubeLeg& leg, float distance);
	void AbortToHome(const TCHAR* why);
	void SetState(ECargoPodState state);

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> mMesh;

	UPROPERTY(Replicated)
	ECargoPodState mState = ECargoPodState::IdleAtHome;

	UPROPERTY(Replicated)
	TSubclassOf<UFGItemDescriptor> mCargoItem;

	UPROPERTY(Replicated)
	int32 mCargoCount = 0;

	TWeakObjectPtr<ACargoTubeStation> mHome;
	TWeakObjectPtr<ACargoTubeStation> mSupplier;
	TArray<FCargoTubeLeg> mLegs;
	int32 mLegIndex = 0;
	float mLegDistance = 0.f;
	float mTimer = 0.f;
};
