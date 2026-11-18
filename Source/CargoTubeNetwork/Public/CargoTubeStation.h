#pragma once

#include "CoreMinimal.h"
#include "Buildables/FGBuildableStorage.h"
#include "CargoTubeStation.generated.h"

class ACargoTubeBuildable;
class ACargoPod;
class UFGItemDescriptor;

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
 * It is a vanilla storage container underneath, so it has an inventory, the vanilla storage UI and
 * conveyor I/O. The mode decides which conveyor port is live: Supply collects from the input,
 * Request feeds the output. A Request station owns one pod, which fetches its item from the
 * nearest Supply station (by tube distance) whenever stock drops below the target.
 *
 * Server-authoritative: the tube link, the pod and all transfers exist on the server only.
 * Mode, item and target replicate so clients can show them.
 *
 * Station-local frame: origin on the floor at the centre, -Y faces the tube, +Y is the outer face
 * with the conveyor ports. See CargoTubeStationHologram.cpp for the snap geometry.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeStation : public AFGBuildableStorage
{
	GENERATED_BODY()

public:
	ACargoTubeStation();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type reason) override;
	virtual void Tick(float dt) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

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

protected:
	virtual void Factory_CollectInput_Implementation() override;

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

	/** Empty inventory given to the output port while it should be idle. */
	UPROPERTY(Transient)
	TObjectPtr<UFGInventoryComponent> mIdleOutputInventory;

	TWeakObjectPtr<ACargoTubeBuildable> mTube;
	float mTubeDistance = 0.f;
	double mNextResolveTime = 0.0;
};
