#pragma once

#include "CoreMinimal.h"
#include "Buildables/FGBuildable.h"
#include "CargoTubeStation.generated.h"

class ACargoTubeBuildable;
class ACargoPod;
class UFGItemDescriptor;
class UFGInventoryComponent;
class UFGFactoryConnectionComponent;

UENUM(BlueprintType)
enum class ECargoStationMode : uint8
{
	Off,
	Supply,   // conveyor input fills the station; pods take from it
	Request,  // pods fill the station up to the target; conveyor output drains it
};

/**
 * Single-floor station that sits beside a cargo tube (greybox, step 3).
 *
 * It owns an inventory and two conveyor ports. The mode decides which port is live: Supply collects
 * from the input, Request feeds the output. A Request station owns one pod, which fetches its item from the
 * nearest Supply station (by tube distance) whenever stock drops below the target.
 *
 * Server-authoritative: the tube link, the pod and all transfers exist on the server only.
 * Mode, item and target replicate so clients can show them.
 *
 * Base class is plain AFGBuildable on purpose: game 1.2 CL 520140 grew AFGBuildableFactory (and so
 * AFGBuildableStorage) by 16 bytes over the SML 3.12.0 headers, so a subclass built against those
 * headers reads base fields at the wrong offsets and its own members overlap the game's (crashed on
 * save load in ApplyMode). AFGBuildable's layout matches. Check with the skill's scripts/sizes.py.
 *
 * Station-local frame: origin on the floor at the centre, -Y faces the tube, +Y is the outer face
 * with the conveyor ports. See CargoTubeStationHologram.cpp for the snap geometry.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeStation : public AFGBuildable
{
	GENERATED_BODY()

public:
	ACargoTubeStation();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type reason) override;
	virtual void Tick(float dt) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void Factory_Tick(float dt) override;
	virtual void GetDismantleInventoryReturns(TArray<FInventoryStack>& out_returns) const override;

	/** The station's storage. */
	UFGInventoryComponent* GetStationInventory() const { return mInventory; }

	/** Server only. Sets mode, item and target, then updates conveyor gating, slot filters and the pod. */
	void Configure(ECargoStationMode mode, TSubclassOf<UFGItemDescriptor> item, int32 target);

	ECargoStationMode GetMode() const { return mMode; }
	TSubclassOf<UFGItemDescriptor> GetItem() const { return mItem; }
	int32 GetTarget() const { return mTarget; }
	ACargoTubeBuildable* GetTube() const { return mTube.Get(); }
	float GetTubeDistance() const { return mTubeDistance; }
	ACargoPod* GetPod() const { return mPod; }
	int32 GetStock() const;

	/** Items the station still wants (Request mode), 0 otherwise. */
	int32 GetShortage() const;

	/** Where the station meets its tube, in station-local space: the tube's centre line. */
	static FVector TubeAttachLocal();

	/** Lateral distance from the tube's centre line to the station's origin. */
	static float SideOffsetCm();

	/** Station footprint (greybox mesh and clearance): length along the tube, depth, height. */
	static FVector Footprint();

	/** Inventory slots. */
	static constexpr int32 InventorySlots = 24;

private:
	/** Finds the tube beside this station and where along it the station sits. */
	void ResolveTube();
	void ApplyMode();

	UPROPERTY(SaveGame, Replicated)
	ECargoStationMode mMode = ECargoStationMode::Off;

	UPROPERTY(SaveGame, Replicated)
	TSubclassOf<UFGItemDescriptor> mItem;

	UPROPERTY(SaveGame, Replicated)
	int32 mTarget = 0;

	/** Pod spawned for Request mode. Set on the Blueprint (Build_CargoTubeStation). */
	UPROPERTY(EditDefaultsOnly, Category = "CargoTube")
	TSubclassOf<ACargoPod> mPodClass;

	UPROPERTY(Transient)
	TObjectPtr<ACargoPod> mPod;

	UPROPERTY(SaveGame)
	TObjectPtr<UFGInventoryComponent> mInventory;

	/** Empty inventory given to the output port while it should be idle. */
	UPROPERTY(Transient)
	TObjectPtr<UFGInventoryComponent> mIdleOutputInventory;

	/** Conveyor ports, found in BeginPlay (Blueprint components Input0 / Output0). */
	TArray<TWeakObjectPtr<UFGFactoryConnectionComponent>> mInputs;
	TArray<TWeakObjectPtr<UFGFactoryConnectionComponent>> mOutputs;

	TWeakObjectPtr<ACargoTubeBuildable> mTube;
	float mTubeDistance = 0.f;
	double mNextResolveTime = 0.0;
};
