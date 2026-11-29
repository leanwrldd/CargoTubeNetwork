#pragma once

#include "CoreMinimal.h"
#include "Buildables/FGBuildable.h"
#include "CargoTubeStationModule.generated.h"

class ACargoTubeStation;
enum class ECargoStationMode : uint8;
class UFGFactoryConnectionComponent;

/**
 * Stackable extension for a Cargo Tube Station (user decision 2026-11-22). Snaps onto the station's roof or the top
 * module, or under the station's floor or the bottom module (user decision 2026-11-22, "hanging"); no limit. Each module gives its station more inventory slots (setting Stations > Inventory Slots per Module),
 * one belt input and one belt output of its own, and one more pod (see ACargoTubeStation "Pod bays").
 *
 * Linking follows Modular Balancers (mklierman's LoadBalancers): the hologram tells the new module what it was snapped
 * to (mBelow, saved and replicated), and the module registers itself with the station at the bottom of the stack in
 * BeginPlay and unregisters in EndPlay. The station owns all the logic; a module only holds its port.
 *
 * Plain AFGBuildable for the same reason as the station (AFGBuildableFactory's layout does not match the headers).
 * Local frame matches the station's: origin on the floor centre, -Y faces the tube, ports on the +Y face.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeStationModule : public AFGBuildable
{
	GENERATED_BODY()

public:
	/** Takes an initializer so ACargoTubeFluidStationModule can skip the belt port components (Input1 / Output1). */
	ACargoTubeStationModule(const FObjectInitializer& ObjectInitializer);

	/** Fluid module (ACargoTubeFluidStationModule): a pipe port instead of the belt port; stacks only on fluid stations. */
	virtual bool IsFluidModule() const { return false; }
	/** True for a fluid station or fluid module, false for anything else. */
	static bool IsFluidPart(const AActor* part);

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type reason) override;
	virtual void Tick(float dt) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	/** The output port forwards here; passed on to the station, which locks (see ACargoTubeStation::Factory_GrabOutput_Implementation). */
	virtual bool Factory_PeekOutput_Implementation(const UFGFactoryConnectionComponent* connection, TArray<FInventoryItem>& out_items, TSubclassOf<UFGItemDescriptor> type) const override;
	virtual bool Factory_GrabOutput_Implementation(UFGFactoryConnectionComponent* connection, FInventoryItem& out_item, float& out_OffsetBeyond, TSubclassOf<UFGItemDescriptor> type) override;
	/** Dismantling a module also dismantles every module further from the station on its side (above it, or under it). */
	virtual void GetChildDismantleActors_Implementation(TArray<AActor*>& out_ChildDismantleActors) const override;

	/**
	 * The station or module this one is attached to, one step closer to the station: the part it sits on, or for a
	 * hanging module the part it hangs under. Set by the hologram before BeginPlay.
	 */
	AFGBuildable* GetBelow() const { return mBelow; }
	void SetBelow(AFGBuildable* attachedTo, bool hangsBelow = false) { mBelow = attachedTo; mHangsBelow = hangsBelow; }
	/** A newly built module takes its station's colour (swatch, paint, material) instead of the player's current
	 *  swatch. Fresh builds only: never on load, so a module repainted later keeps its own colour. */
	void InheritStationColour();
	/** True for a module under the station (it hangs under mBelow), false for one on top. */
	bool HangsBelow() const { return mHangsBelow; }

	/** The station at the bottom of the stack, or null. Works before the station's own BeginPlay. */
	ACargoTubeStation* GetStation() const;

	/** 1 = directly on the station, 2 = on that module, and so on; -1 = directly under it, -2 under that. 0 when the stack is broken. */
	int32 GetStackIndex() const;

	UFGFactoryConnectionComponent* GetInput() const { return mInput; }
	UFGFactoryConnectionComponent* GetOutput() const { return mOutput; }

	/** All machines, called by the station: makes the port an input or an output for `mode` (see ACargoTubeStation::ApplyPortDirections). */
	void ApplyPortDirections(ECargoStationMode mode);

	/** Height of a station or module, i.e. where the next module goes; 0 for anything else. */
	static float StackHeightOf(const AActor* actor);

	/** The station or module at the top of the stack `part` belongs to (`part` is a station or a module), or null. */
	static AFGBuildable* FindTopOfStack(AActor* part);
	/** Same, at the bottom. */
	static AFGBuildable* FindBottomOfStack(AActor* part);

	/** Module footprint (length along the tube, depth, height). */
	static FVector Footprint();

	/** Where the module's one port sits (module-local); both port components live here while in use. */
	static FVector PortHomeLocation();

private:
	/** Server: mBelow is unset (an old hologram path, or a blueprint): find what we stand on, or hang under, by position. */
	void ResolveBelowByLocation();
	void Register();

	UFUNCTION()
	void OnRep_Below();

	UPROPERTY(SaveGame, ReplicatedUsing = OnRep_Below)
	TObjectPtr<AFGBuildable> mBelow;

	/** See HangsBelow. Old saves have only modules on top, so false is right for them. */
	UPROPERTY(SaveGame, Replicated)
	bool mHangsBelow = false;

	/** The station this module registered with (to unregister even if mBelow is gone by then). */
	TWeakObjectPtr<ACargoTubeStation> mRegisteredWith;

	/**
	 * One port, built like the station's: an input and an output component at the same spot (the art's -X housing).
	 * The station's mode picks the live one; the other is parked out of belt reach. Names Input1 / Output1 are kept
	 * so belts saved on the old two-port module stay connected.
	 */
	UPROPERTY(VisibleAnywhere, Category = "CargoTube")
	TObjectPtr<UFGFactoryConnectionComponent> mInput;

	UPROPERTY(VisibleAnywhere, Category = "CargoTube")
	TObjectPtr<UFGFactoryConnectionComponent> mOutput;
};
