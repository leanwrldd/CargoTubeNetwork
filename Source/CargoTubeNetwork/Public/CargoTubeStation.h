#pragma once

#include "CoreMinimal.h"
#include "Buildables/FGBuildable.h"
#include "CargoPod.h"
#include <atomic>
#include "CargoTubeStation.generated.h"

class ACargoTubeBuildable;
class ACargoPod;
class UFGItemDescriptor;
class UFGInventoryComponent;
class UFGFactoryConnectionComponent;
enum class EFactoryConnectionDirection : uint8;

UENUM(BlueprintType)
enum class ECargoStationMode : uint8
{
	Off,
	Supply,   // the port is an input: anything on the belt fills the station; pods take what they need from it
	Request,  // the port is an output: a pod fills the station with one item up to the target; the belt drains it
};

/** Which way the belt on the station's port runs (the port is an input and an output at the same spot). */
UENUM(BlueprintType)
enum class ECargoPortState : uint8
{
	NoBelt,
	BeltIn,    // a belt feeds into the station (usable in Supply)
	BeltOut,   // a belt leaves the station (usable in Request)
	Both,
};

/**
 * Single-floor station that sits beside a cargo tube (greybox, step 3).
 *
 * It owns an inventory and one conveyor port, built as an input and an output component at the same spot
 * (vanilla connections are strictly input or output; see DESIGN.md "Station port"). The mode decides which
 * one is live: Supply takes anything from a belt flowing in, Request offers its stock to a belt flowing out.
 * A Request station owns one pod plus one per stacked module (ACargoTubeStationModule); each fetches its item whenever
 * stock, counting what the other pods bring, drops below the target: from its
 * linked supplier if one is set (like a drone port's destination), else from the nearest Supply station
 * holding it (by tube distance). Pods dock inside stations (see CargoPod).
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
	// Pods are not saved; the cargo they carry is (mSavedPodCargo), so it is delivered on load instead of lost.
	virtual void PreSaveGame_Implementation(int32 saveVersion, int32 gameVersion) override;
	virtual void PostSaveGame_Implementation(int32 saveVersion, int32 gameVersion) override;
	virtual void PostLoadGame_Implementation(int32 saveVersion, int32 gameVersion) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void Factory_Tick(float dt) override;
	/**
	 * Output ports forward peek/grab here (station and module outputs alike). They all drain one inventory, and
	 * belts tick in parallel, so the game's own inventory grab (read slot, then RemoveFromIndex, no lock) let two
	 * belts take the same last item: the second removed from an empty slot and hit check(itemClass) in OnItemsRemoved.
	 */
	virtual bool Factory_PeekOutput_Implementation(const UFGFactoryConnectionComponent* connection, TArray<FInventoryItem>& out_items, TSubclassOf<UFGItemDescriptor> type) const override;
	virtual bool Factory_GrabOutput_Implementation(UFGFactoryConnectionComponent* connection, FInventoryItem& out_item, float& out_OffsetBeyond, TSubclassOf<UFGItemDescriptor> type) override;
	/** Shared by the station's and its modules' outputs. Thread safe against other belts (factory tick). */
	bool PeekOutputLocked(TArray<FInventoryItem>& out_items, TSubclassOf<UFGItemDescriptor> type) const;
	bool GrabOutputLocked(FInventoryItem& out_item, TSubclassOf<UFGItemDescriptor> type);
	virtual void GetDismantleInventoryReturns(TArray<FInventoryStack>& out_returns) const override;
	virtual bool IsUseable_Implementation() const override { return true; }
	/** Dismantling the station also dismantles the modules stacked on it. */
	virtual void GetChildDismantleActors_Implementation(TArray<AActor*>& out_ChildDismantleActors) const override;

	// Modules (CargoTubeStationModule.h). Registered on every machine, so clients can count them too.
	void RegisterModule(class ACargoTubeStationModule* module);
	void UnregisterModule(class ACargoTubeStationModule* module);
	/** Stacked modules, bottom first. */
	TArray<class ACargoTubeStationModule*> GetModules() const;
	/** How many times the station is extended. */
	int32 GetModuleCount() const;

	/**
	 * Pod bays: where the pod in bay `bay` waits while idle, in world space. All in the dock's column, so a pod moves
	 * straight up and down between its bay and the dock. See CargoTube::StationBaseBayZCm.
	 */
	FVector GetBayLocation(int32 bay) const;
	/** True when that bay is the dock itself (one pod, no modules): its pod keeps the dock while idle. */
	bool BayHoldsDock(int32 bay) const;

	/**
	 * Server. The bay column is two stacks, one each side of the dock (user decisions 2026-11-22): the upper side is
	 * bay 0 in the station plus bays 1, 2... in the modules on top; the lower side is bays -1, -2... in the modules
	 * underneath. Each side is packed towards the dock with no gaps, and pods cannot pass each other. A pod coming
	 * home takes the bay next to the dock on a side with room (upper first) and pushes every pod on that side one bay
	 * further out; only the pod next to the dock on its side may leave, and the others move one bay in behind it.
	 * Pods are interchangeable, so whichever pod is next to the dock is the one that goes.
	 */
	/** `pod` enters next to the dock, pushing the others on that side out. Returns its bay (0 or -1). */
	int32 EnterBayColumn(ACargoPod* pod);
	/** `pod` leaves the column; the pods further out on its side move one bay in. */
	void LeaveBayColumn(ACargoPod* pod);
	/** True when nothing sits between `pod` and the dock on its side. */
	bool IsBottomOfBayColumn(const ACargoPod* pod) const;
	/**
	 * True when every pod between `pod` and the dock on its side is resting after unloading (user decision 2026-11-23).
	 * The new arrival always lands next to the dock, so without this a resting pod would block the rested ones above.
	 * The leaving pod rides straight through the resting ones; they stay in their bays.
	 */
	bool CanLeaveBayColumn(const ACargoPod* pod) const;
	/** Bays on the upper side (1 + modules on top) or the lower side (modules underneath). */
	int32 BayCapacity(bool upper) const;
	/** Pods in the column on that side. */
	int32 CountBayColumn(bool upper) const;

	/**
	 * Fluid station (ACargoTubeFluidStation): a pipe port instead of the belt port, fluids only. Pods and suppliers only
	 * pair stations of the same kind, and modules only stack on their own kind.
	 */
	virtual bool IsFluidStation() const { return false; }
	/** Whether this kind of station stores `item`: solids for belt stations, liquids and gases for fluid stations. */
	bool AcceptsItem(TSubclassOf<UFGItemDescriptor> item) const;

	/** Shared station / module port: makes one component of an input-output pair live, or parks it (all machines). */
	static void ApplySharedPortDirection(UFGFactoryConnectionComponent* port, bool live, EFactoryConnectionDirection real, const FVector* home);

	/** Server: items still wanted once what the other pods carry or are fetching arrives (`pod` itself excluded). */
	int32 GetShortageFor(const ACargoPod* pod) const;

	/** Pods this station owns, and how many of them are out of their bays (replicated, for the UI). */
	int32 GetPodCount() const { return mRepPodCount; }
	int32 GetPodsOut() const { return mRepPodsOut; }
	/** Pods the station should own: one per bay in Request mode (1 + modules), else none. Any machine. */
	int32 GetWantedPodCount() const;
	/** Server: owns more pods than it should (a module went away); idle surplus pods must not take new trips. */
	bool HasSurplusPods() const;

	/** The station's storage. */
	UFGInventoryComponent* GetStationInventory() const { return mInventory; }

	/**
	 * Server only. Sets mode, item and target, then updates conveyor gating, slot filters and the pod.
	 * Supply ignores the item (it supplies whatever it holds) but keeps it for a later switch to Request.
	 */
	void Configure(ECargoStationMode mode, TSubclassOf<UFGItemDescriptor> item, int32 target);

	/** The last mode other than Off: what the standby switch returns to. */
	ECargoStationMode GetLastActiveMode() const { return mLastActiveMode; }

	/** Display name (Station Name field in the window, /ct info). Max NameMaxLength characters. */
	const FString& GetStationName() const { return mStationName; }
	/** Server only. Trims and clips; an empty name gets a default one. */
	void SetStationName(const FString& name);
	static constexpr int32 NameMaxLength = 32;

	ECargoStationMode GetMode() const { return mMode; }
	TSubclassOf<UFGItemDescriptor> GetItem() const { return mItem; }
	/** Request target in effect: the station's capacity for its item while the target is Full. */
	int32 GetTarget() const;
	/** The target as set, FullTarget included: what to pass back to Configure to keep the setting. */
	int32 GetTargetSetting() const { return mTarget; }
	/** "Keep it full": a request target that follows the station's capacity (modules added or removed included). */
	static constexpr int32 FullTarget = TNumericLimits<int32>::Max();
	bool IsTargetFull() const { return mTarget == FullTarget; }
	/** What the station holds of `item` at most: every slot one stack. */
	int32 GetCapacityFor(TSubclassOf<UFGItemDescriptor> item) const;
	ACargoTubeBuildable* GetTube() const { return mTube.Get(); }
	/** The pod Blueprint this station spawns (BP_CargoPod); passenger pods use it too. */
	TSubclassOf<ACargoPod> GetPodClass() const { return mPodClass; }
	float GetTubeDistance() const { return mTubeDistance; }
	/** The pod worth showing: the first one that is busy, else the first one. Null without pods. Server only. */
	ACargoPod* GetPod() const;
	/** Request: items of the requested item. Supply / Off: all items held. */
	int32 GetStock() const;
	int32 GetStockOf(TSubclassOf<UFGItemDescriptor> item) const;
	/** Held items, one entry per item type, most first. */
	void GetHeldItems(TArray<struct FItemAmount>& out) const;
	int32 GetUsedSlots() const;

	/** Which way the belt on the port runs (replicated). */
	ECargoPortState GetPortState() const;

	/** Pod speed in km/h for the UI (replicated, 0 without a pod). */
	float GetPodSpeedKmh() const { return mReplicatedPodSpeedKmh; }

	// Throughput and trip times (server computes, replicated for the UI and /ct info).
	/** Request: items/min the pod brings (measured from recent trips if any, else estimated). Supply: items/min sent to pods. */
	float GetThroughputPerMin() const { return mRepThroughput; }
	bool IsThroughputMeasured() const { return mRepThroughputMeasured; }
	/** Request: seconds until the pod is back (pod out) or of a full round trip (pod home); < 0 = unknown / no supplier. */
	float GetTripSeconds() const { return mRepTripSeconds; }
	bool IsPodOut() const { return mRepPodOut; }
	/** Request: estimated seconds from this station to its supplier (undock, ride, dock); < 0 when unknown. */
	float GetOneWaySeconds() const { return mRepOneWaySeconds; }
	/** Request: estimated full cycle, there and back including docking, loading and unloading; < 0 when unknown. */
	float GetRoundTripSeconds() const { return mRepRoundTripSeconds; }

	/** Server, called by the pod. */
	void NotifyTripStarted(const ACargoPod* pod);
	void NotifyTripCompleted(const ACargoPod* pod, int32 delivered);
	void RecordSentToPod(int32 count);

	/** Server: one pod at a time may dock inside. True if `pod` holds (or just took) the dock. */
	bool ClaimDock(ACargoPod* pod);
	void ReleaseDock(ACargoPod* pod);
	/** Where a docked pod's centre sits, in world space (inside the station, behind the docking hatch). */
	FVector GetDockLocation() const;

	/** Replicated view of the tube link and pod, for the UI on any machine. */
	/** Snap point 0 (station -X end, facing +X) or 1 (+X end, facing -X) of the station's tube line. */
	class UFGPipeConnectionComponentBase* GetTubeSnapPoint(int32 index) const { return index == 0 ? mTubeSnapPoint0 : mTubeSnapPoint1; }

	bool IsLinkedToTube() const { return HasAuthority() ? mTube.IsValid() : mReplicatedLinked; }
	/** False when the station has no pod (not requesting, or not linked yet). */
	bool GetPodStatus(ECargoPodState& outState, int32& outCargo) const;

	/**
	 * Requester side of a link: the one station this station's pod fetches from. Null = automatic (nearest Supply
	 * station holding the item). Only the requester stores the link; supply stations do not change. Replicated.
	 */
	ACargoTubeStation* GetLinkedSupplier() const { return IsValid(mLinkedSupplier) ? mLinkedSupplier.Get() : nullptr; }
	/** Server only. Null clears the link (back to automatic); this station itself is refused. */
	void SetLinkedSupplier(ACargoTubeStation* supplier);

	/**
	 * Server: the station a pod from here would fetch from right now, or null. Linked: only the linked station,
	 * if it is in Supply mode and reachable. Automatic: the reachable Supply station that brings the most items per
	 * second of round trip (DESIGN.md "Supplier choice"), counting only stock no other pod is already on its way
	 * for; with mustHoldItem false, the nearest Supply station at all when none has any (for trip estimates).
	 * mustHoldItem also applies to the linked station. `forPod`: the pod asking, whose own pickup is not counted
	 * against the stock and whose shortage share sizes the load; null (estimates) ignores other pods' pickups.
	 */
	ACargoTubeStation* ChooseSupplier(bool mustHoldItem, TArray<struct FCargoTubeLeg>* outLegs = nullptr, float* outLength = nullptr,
		const ACargoPod* forPod = nullptr) const;

	/**
	 * Server, automatic requesters only: a further Supply station for `pod` to top up at, from where it stands
	 * (`fromTube` at `fromDistance`, docked at `current`), wanting `want` more items. Null when no station has stock
	 * to spare, or when the detour brings fewer items per second than a fresh trip from home to that station would
	 * (then the pod goes home and a later trip fetches it).
	 */
	ACargoTubeStation* ChooseTopUpSupplier(const class ACargoTubeBuildable* fromTube, float fromDistance, const ACargoTubeStation* current,
		int32 want, const ACargoPod* pod, TArray<struct FCargoTubeLeg>& outLegs) const;

	/** Server, on a supplier: items of `item` that pods other than `except` are on their way here to collect. */
	int32 GetReservedStock(TSubclassOf<UFGItemDescriptor> item, const ACargoPod* except) const;

	/**
	 * Request: the supplier the pod uses right now (the linked one, else the automatic choice, refreshed every few
	 * seconds), null when none can serve it. Replicated, so a supply station's window can list who it serves.
	 */
	ACargoTubeStation* GetCurrentSupplier() const { return IsValid(mRepCurrentSupplier) ? mRepCurrentSupplier.Get() : nullptr; }
	/**
	 * Server, Request: every supplier this station's pods are heading to or loading at right now (with several bays
	 * they can differ in Automatic: each pod takes the nearest one holding the item when it leaves). With every pod
	 * home, the current choice alone. Empty otherwise.
	 */
	void GetActiveSuppliers(TArray<ACargoTubeStation*>& out) const;

	/** Items the station still wants (Request mode), 0 otherwise. */
	int32 GetShortage() const;

	/** Where the station meets its tube, in station-local space: the tube's centre line. */
	static FVector TubeAttachLocal();

	/**
	 * The tube's slope along the station's +X, in degrees (+ = rising toward +X), for a tube running `tubeDir` (world)
	 * past a station facing `stationRotation`. Either tube direction gives the same answer.
	 */
	static float TubePitchFor(const FVector& tubeDir, const FRotator& stationRotation);
	/**
	 * Pitches the clamp arms and docking collar (the static mesh component whose mesh is the station clamp) round
	 * TubeAttachLocal on `owner`: the station itself, or its hologram for the preview.
	 */
	static void PoseClamp(AActor* owner, float pitchDeg);

	/**
	 * Free-standing legs (user decision 2026-11-28; vanilla UFGFactoryLegsComponent drew nothing on this class).
	 * TraceLegs: from each leg's top (a footprint corner at the station's base) straight down to the first blocking
	 * surface, ignoring `ignore`. Returns false if any leg finds nothing within StationLegMaxLengthCm.
	 * MakeLegs: the leg mesh components on `owner` (station or hologram), created at runtime, hidden.
	 * PoseLegs: stretches them to `lengths` (vanilla FactoryLeg mesh, scaled from its own bounds); hides all if
	 * `lengths` is not one per leg.
	 */
	static bool TraceLegs(const UWorld* world, const FTransform& stationTransform, const TArray<const AActor*>& ignore, TArray<float>& outLengths);
	static TArray<UStaticMeshComponent*> MakeLegs(AActor* owner);
	static void PoseLegs(const TArray<UStaticMeshComponent*>& legs, const TArray<float>& lengths);
	/** Server, before BeginPlay (hologram ConfigureActor): the traced leg lengths of a new free-standing station. */
	void SetLegLengths(const TArray<float>& lengths) { mLegLengths = lengths; }

	/** Lateral distance from the tube's centre line to the station's origin. */
	static float SideOffsetCm();

	/** Station footprint (greybox mesh and clearance): length along the tube, depth, height. */
	static FVector Footprint();

	/**
	 * Starting mode for a station being built (called by the hologram before BeginPlay, which applies it).
	 * The class default stays Off so saved Off stations still load as Off.
	 */
	void SetInitialMode(ECargoStationMode mode)
	{
		mMode = mode;
		if (mode != ECargoStationMode::Off) mLastActiveMode = mode;
	}

	/**
	 * Built on its own on legs, not clamped onto a tube (hologram, before BeginPlay). Stays true once a tube links.
	 * False for every station saved before free-standing stations existed: those were all clamped.
	 */
	bool IsFreeStanding() const { return mFreeStanding; }
	void SetFreeStanding(bool freeStanding) { mFreeStanding = freeStanding; }
	/** Actually stands on legs: free-standing AND raised when built. A free-standing station built on the ground has none. */
	bool HasLegs() const;

	/** Inventory slots right now (mod settings: Inventory Slots + Inventory Slots per Module x modules, plus any extra slots still holding items). */
	int32 GetInventorySlots() const;

	/**
	 * Server, called every frame by a pod loading or unloading here. Marks the station as transferring (so it is
	 * active and draws power) and returns whether the transfer may progress: true when the
	 * settings need no power, or the station has power.
	 */
	bool RequestTransferPower();

	/** True when the station may work: no power needed by the settings, or connected to a grid with power. */
	bool HasStationPower() const;

	/**
	 * For the display board and pioneer trips: true while the station sits on a live grid, idle or not. HasStationPower alone is not
	 * enough: an idle station draws 0 MW, and the power info then reports no power until a pod transfers.
	 */
	bool HasGridPower() const;

	/** Power the station draws right now, in MW. */
	float GetCurrentPowerDrawMW() const;

protected:
	/** All machines, after the mode changed (locally or by replication). */
	virtual void OnModeChanged() {}

private:
	/** Finds the tube beside this station and where along it the station sits. */
	void ResolveTube();
	void ApplyMode();
	/** Server: copies tube link and pod state into the replicated status fields. */
	void UpdateReplicatedStatus();
	/** Server, every few seconds: best supplier route, simulated round trip (cached until the route changes). */
	void UpdateTripEstimate();

	UPROPERTY(SaveGame, ReplicatedUsing = OnRep_Mode)
	ECargoStationMode mMode = ECargoStationMode::Off;

	UFUNCTION()
	void OnRep_Mode();

	UFUNCTION()
	void OnRep_ClampPitch();

	UFUNCTION()
	void OnRep_LegLengths();

	/**
	 * Hides the port component the mode does not use from belt snapping (all machines): an unconnected unused
	 * component is set to FCD_ANY, which the belt hologram's FindOverlappingConnections never offers to a belt
	 * end (it wants exactly INPUT or OUTPUT). The live one, and any component with a belt on it, keeps its real
	 * direction. mDirection is not saved, so this is reapplied on load. See DESIGN.md "Station port".
	 */
	void ApplyPortDirections();

	/** Supply: pulls up to maxGrabs items per input from the belt. Used by Factory_Tick, or by Tick if factory ticks stop. */
	void PullFromInputs(int32 maxGrabs);
	/** Rate-limited LogCargoTube line: mode, both port components (direction, belt), factory ticks and items moved. */
	void LogPortDiagnostics();

	// Port diagnostics (Factory_Tick runs on worker threads, hence atomics).
	std::atomic<int32> mFactoryTicks{0};
	std::atomic<int32> mItemsPulled{0};
	int32 mLastSeenFactoryTicks = 0;
	double mLastFactoryTickSeenAt = 0.0;
	double mNextDiagnosticsAt = 0.0;
	double mNextSlowTickAt = 0.0;
	int32 mStockAtLastLog = 0;

	UPROPERTY(SaveGame, Replicated)
	TSubclassOf<UFGItemDescriptor> mItem;

	UPROPERTY(SaveGame, Replicated)
	int32 mTarget = 0;

	UPROPERTY(SaveGame, Replicated)
	FString mStationName;

	/** See GetLinkedSupplier. Saved as an actor reference; a dismantled supplier clears it. */
	UPROPERTY(SaveGame, Replicated)
	TObjectPtr<ACargoTubeStation> mLinkedSupplier;

	/** See GetCurrentSupplier. Not saved: recomputed from the trip estimate. */
	UPROPERTY(Replicated)
	TObjectPtr<ACargoTubeStation> mRepCurrentSupplier;

	/** Old saves default to Supply. */
	UPROPERTY(SaveGame, Replicated)
	ECargoStationMode mLastActiveMode = ECargoStationMode::Supply;

	UPROPERTY(Replicated)
	uint8 mReplicatedPortState = 0;

	UPROPERTY(Replicated)
	float mReplicatedPodSpeedKmh = 0.f;

	UPROPERTY(Replicated)
	float mRepThroughput = 0.f;

	UPROPERTY(Replicated)
	bool mRepThroughputMeasured = false;

	UPROPERTY(Replicated)
	float mRepTripSeconds = -1.f;

	UPROPERTY(Replicated)
	bool mRepPodOut = false;

	UPROPERTY(Replicated)
	float mRepOneWaySeconds = -1.f;

	UPROPERTY(Replicated)
	float mRepRoundTripSeconds = -1.f;

	// Server-side trip bookkeeping.
	TWeakObjectPtr<ACargoTubeStation> mEstSupplier;
	float mEstRouteLengthCm = -1.f;
	float mEstRoundTripSeconds = -1.f;
	float mEstOneWaySeconds = -1.f;
	double mNextEstimateAt = 0.0;
	/** When each pod out on a trip left (FPlatformTime seconds). */
	TMap<TWeakObjectPtr<const ACargoPod>, double> mTripStarts;
	TArray<FVector2f> mRecentTrips;               // (items delivered, seconds), last few
	TArray<TPair<double, int32>> mSentToPods;     // Supply: (time, items) over the last minutes

	/** Status for the UI (the tube link and pod are server only). mReplicatedPodState is ECargoPodState + 1, 0 = no pod. */
	UPROPERTY(Replicated)
	bool mReplicatedLinked = false;

	UPROPERTY(Replicated)
	uint8 mReplicatedPodState = 0;

	UPROPERTY(Replicated)
	int32 mReplicatedPodCargo = 0;

	UPROPERTY(Replicated)
	int32 mRepPodCount = 0;

	UPROPERTY(Replicated)
	int32 mRepPodsOut = 0;

	/** Pod spawned for Request mode. Set on the Blueprint (Build_CargoTubeStation). */
	UPROPERTY(EditDefaultsOnly, Category = "CargoTube")
	TSubclassOf<ACargoPod> mPodClass;

	/** Request: one pod plus one per module. Index = the pod's bay. Entries can be null while a pod is respawned. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<ACargoPod>> mPods;

	/** Server, slow tick: spawns missing pods, removes idle ones the station no longer has bays for. */
	void UpdatePods();

	/**
	 * Cargo aboard this station's pods (and any still pending) at save time. Written only for the save (PreSaveGame,
	 * emptied again in PostSaveGame); on load it moves to mPendingPodCargo.
	 */
	UPROPERTY(SaveGame)
	TArray<FInventoryStack> mSavedPodCargo;

	/** Server: loaded pod cargo not yet handed to a respawned pod. Each new pod takes one stack and unloads it at once. */
	TArray<FInventoryStack> mPendingPodCargo;

	/** Registered modules (any order; GetModules sorts). */
	TArray<TWeakObjectPtr<class ACargoTubeStationModule>> mModules;

	/** The modules' ports, rebuilt when the set of modules changes. Fixed directions, never parked. */
	TArray<TWeakObjectPtr<UFGFactoryConnectionComponent>> mModuleInputs;
	TArray<TWeakObjectPtr<UFGFactoryConnectionComponent>> mModuleOutputs;
	bool mModulesDirty = true;
	/** Rebuilds the module port lists and hands their outputs the right inventory. */
	void RefreshModulePorts();

	UPROPERTY(SaveGame)
	TObjectPtr<UFGInventoryComponent> mInventory;

	/** Power port on the outer face, above the conveyor port; created in C++, so the Blueprint needs no change. */
	UPROPERTY(VisibleAnywhere, Category = "CargoTube")
	TObjectPtr<class UFGPowerConnectionComponent> mPowerConnection;

	UPROPERTY(VisibleAnywhere, Category = "CargoTube")
	TObjectPtr<class UFGPowerInfoComponent> mPowerInfo;

	/**
	 * Snap-only points at both ends of the station's tube line (on the tube's centre line, at the station's ends),
	 * each facing the other end. A tube hologram aimed at a station with no tube snaps to them, so a tube can be
	 * rebuilt through a station after its old tube was dismantled. Created in C++; the Blueprint needs no change.
	 */
	UPROPERTY(VisibleAnywhere, Category = "CargoTube")
	TObjectPtr<class UFGPipeConnectionComponentBase> mTubeSnapPoint0;

	UPROPERTY(VisibleAnywhere, Category = "CargoTube")
	TObjectPtr<class UFGPipeConnectionComponentBase> mTubeSnapPoint1;

	/** Server: when a pod last asked to transfer here (FPlatformTime seconds). */
	double mLastTransferRequestAt = -1000.0;

	/** Server: sets the power draw from the settings and whether a pod is transferring. */
	void UpdatePowerDraw();

	/** Server: keeps the station's power connection hidden-linked to its tube's third rail (and only that one). */
	void SyncTubePower();
	TWeakObjectPtr<class UFGPowerConnectionComponent> mPoweredRail;

	/** Server: sizes the inventory to the setting without dropping items (occupied extra slots stay). */
	void ApplyInventorySize();

	/** Empty inventory given to the output port while it should be idle. */
	UPROPERTY(Transient)
	TObjectPtr<UFGInventoryComponent> mIdleOutputInventory;

	/** Serialises output grabs: belts on the station's and modules' outputs tick on different worker threads. */
	mutable FCriticalSection mOutputLock;
	std::atomic<bool> mLoggedForwardedGrab{false};

	TWeakObjectPtr<ACargoPod> mDockedPod;

	/** Conveyor port, found in BeginPlay (Blueprint components Input0 / Output0, both at the centre of the outer face). */
	TArray<TWeakObjectPtr<UFGFactoryConnectionComponent>> mInputs;
	TArray<TWeakObjectPtr<UFGFactoryConnectionComponent>> mOutputs;
	/** Each port component's Blueprint location (relative), so ApplyPortDirections can park an unused one and bring it back. */
	TMap<TWeakObjectPtr<UFGFactoryConnectionComponent>, FVector> mPortHomeLocations;

	TWeakObjectPtr<ACargoTubeBuildable> mTube;
	float mTubeDistance = 0.f;

	/** Server: the linked tube's slope at the station (ResolveTube); every machine pitches the clamp mesh to it. */
	UPROPERTY(SaveGame, ReplicatedUsing = OnRep_ClampPitch)
	float mClampPitch = 0.f;
	double mNextResolveTime = 0.0;

	/** See IsFreeStanding. */
	UPROPERTY(SaveGame, Replicated)
	bool mFreeStanding = false;

	/** Free-standing: each leg's length (TraceLegs, at build time). Empty on clamped stations. */
	UPROPERTY(SaveGame, ReplicatedUsing = OnRep_LegLengths)
	TArray<float> mLegLengths;

	/** Runtime leg meshes (MakeLegs), posed from mLegLengths. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> mLegMeshes;

	/** Airport-style display board on the outer wall (CargoTubeStationDisplay.h). Not on dedicated servers. */
	UPROPERTY(Transient)
	TObjectPtr<class UCargoTubeStationDisplayComponent> mDisplay;
};
