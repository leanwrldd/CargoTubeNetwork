#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FGActorRepresentationInterface.h"
#include "FGInventoryComponent.h"
#include "CargoTubeRouting.h"
#include "CargoPod.generated.h"

class ACargoTubeBuildable;
class ACargoTubeJunction;
class ACargoTubeStation;
class ACharacter;
class APlayerController;
class UCameraComponent;
class UCargoPassengerHud;
class USpringArmComponent;
class UFGItemDescriptor;
class UStaticMesh;
class UStaticMeshComponent;
class UNiagaraComponent;

/** New values go at the end: the station replicates the state as a number for its UI. */
UENUM(BlueprintType)
enum class ECargoPodState : uint8
{
	IdleAtHome,      // docked inside its home station
	ToSupplier,
	Loading,         // docked inside the supply station
	ToHome,
	Unloading,       // docked inside its home station
	Docking,         // moving from the tube lane through the hatch into a station
	Undocking,       // moving from inside a station back out into the lane
	WaitingForDock,  // stopped in the lane: another pod holds that station's dock
	Parking,         // riding the lift from the home dock up to its bay
	Unparking,       // riding the lift from its bay down to the home dock
	// Pioneer transport (a passenger pod, spawned for one trip; see ACargoPod::StartPassengerTrip).
	PassengerBoarding,   // in the origin's dock, the pioneer aboard, the camera blending out to the chase view
	PassengerRide,       // riding the tubes to the destination
	PassengerArrived,    // in the destination's dock, the pioneer stepped out; the pod goes away shortly
};

/** What clients need to draw the pod smoothly: where it is along which tube, and how fast it goes. */
USTRUCT()
struct FCargoPodNetMotion
{
	GENERATED_BODY()

	/** Null while the pod is off the tube (docking, docked, undocking, crossing a junction). */
	UPROPERTY()
	TObjectPtr<ACargoTubeBuildable> Tube;

	/** Set while the pod crosses a junction from InPort to OutPort; Distance then runs along the crossing. */
	UPROPERTY()
	TObjectPtr<ACargoTubeJunction> Junction;

	UPROPERTY()
	int8 InPort = -1;

	UPROPERTY()
	int8 OutPort = -1;

	UPROPERTY()
	float Distance = 0.f;

	/** +1 or -1: which way along the spline the pod travels (also picks its lane). */
	UPROPERTY()
	int8 Direction = 1;

	UPROPERTY()
	float Speed = 0.f;

	/** 0 = top tier (accelerating / braking), 1 = bottom tier (cruising). */
	UPROPERTY()
	float TierProgress = 0.f;

	UPROPERTY()
	FVector_NetQuantize10 FreeLocation = FVector::ZeroVector;

	UPROPERTY()
	FRotator FreeRotation = FRotator::ZeroRotator;
};

/**
 * Self-propelled cargo pod (greybox). A plain replicated actor, not an AFGVehicle.
 *
 * Owned by one Request station ("home"). The server runs the whole trip in Tick (game thread, so
 * touching inventories is safe): it waits docked inside its home station; when home is short it undocks
 * into the lane, rides to the nearest Supply station holding the item, docks inside it (one pod per dock,
 * first come first served), loads, undocks, rides home, docks and unloads.
 *
 * Motion (DESIGN.md "Pod motion"): accelerates from rest to PodMaxSpeedCmPerSec, slows for tight bends
 * (lateral acceleration limit) and brakes to stop exactly at the end of its route.
 *
 * Clients get FCargoPodNetMotion instead of replicated movement and extrapolate along the tube spline.
 * Not saved: pods are respawned (docked) by their station on load; cargo in transit is lost (prototype).
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoPod : public AActor, public IFGActorRepresentationInterface
{
	GENERATED_BODY()

public:
	ACargoPod();

	virtual void PostInitializeComponents() override;
	virtual void Tick(float dt) override;
	virtual void EndPlay(const EEndPlayReason::Type reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// Begin IFGActorRepresentationInterface (only registered while highlighted)
	virtual bool AddAsRepresentation() override;
	virtual bool UpdateRepresentation() override;
	virtual bool RemoveAsRepresentation() override;
	virtual bool IsActorStatic() override { return false; }
	virtual FVector GetRealActorLocation() override { return GetActorLocation(); }
	virtual FRotator GetRealActorRotation() override { return GetActorRotation(); }
	virtual UTexture2D* GetActorRepresentationTexture() override;
	virtual UMaterialInterface* GetActorRepresentationCompassMaterial() override;
	virtual FText GetActorRepresentationText() override;
	virtual FLinearColor GetActorRepresentationColor() override;
	virtual ERepresentationType GetActorRepresentationType() override { return ERepresentationType::RT_Default; }
	virtual bool GetActorShouldShowInCompass() override { return mHighlighted; }
	virtual bool GetActorShouldShowOnMap() override { return mHighlighted; }
	virtual ECompassViewDistance GetActorCompassViewDistance() override { return ECompassViewDistance::CVD_Always; }
	// End IFGActorRepresentationInterface

	/**
	 * Server: highlight like a highlighted map marker: compass + map icon and the marker beam on the pod.
	 * Applies to every player. Replicated; pods spawned while any pod is highlighted start highlighted.
	 */
	void SetHighlighted(bool highlighted);
	bool IsHighlighted() const { return mHighlighted; }

	/** Server: highlights or clears every pod in the world. Returns how many pods there are. */
	static int32 SetAllHighlighted(UWorld* world, bool highlighted);

	/** Server: called by the station right after spawning. Parks the pod in its bay inside home (the dock, for bay 0 without modules). */
	void InitHome(ACargoTubeStation* home, int32 bay = 0);

	/** Items this pod carries, or has set out to fetch: the station counts them against its shortage. */
	int32 GetCommittedLoad() const { return mCargoCount + mPlannedLoad; }

	/** Items of `item` this pod is on its way to collect at `supplier` (not loaded yet), else 0. Server. */
	int32 GetPendingPickupAt(const ACargoTubeStation* supplier, TSubclassOf<UFGItemDescriptor> item) const;

	bool IsIdleAtHome() const { return mState == ECargoPodState::IdleAtHome; }

	/** Server: still resting after a stop (loading and unloading are instant; this is the transfer time instead). */
	bool IsCoolingDown() const { return mCooldownLeft > 0.f; }

	/** Bay at home this pod waits in, NoBay while it is out of the bay column (see ACargoTubeStation::EnterBayColumn). */
	int32 GetBay() const { return mBay; }
	/** Out of the column. Bays are signed (negative = in a module under the station), so not -1. */
	static constexpr int32 NoBay = MIN_int32;
	/** Server, called by the home station as pods push each other along the column. Rides the lift there if idle. */
	void SetBay(int32 bay);
	ECargoPodState GetState() const { return mState; }
	int32 GetCargoCount() const { return mCargoCount; }
	TSubclassOf<UFGItemDescriptor> GetCargoItem() const { return mCargoItem; }
	/** Server, right after InitHome on load: puts saved cargo back aboard; the idle pod then docks and unloads it. */
	void RestoreCargo(const FInventoryStack& stack);
	float GetSpeedCmPerSec() const { return HasAuthority() ? mSpeed : mNet.Speed; }

	/**
	 * Seconds a pod needs to ride `legs` from rest to rest with the real motion model (acceleration, braking to stop
	 * at the end, bend speed limits; no other pods). Simulated in 0.1 s steps; meant for a cached estimate, not per frame.
	 */
	static float EstimateTravelSeconds(const UObject* worldContext, const TArray<FCargoTubeLeg>& legs, float speedScale = 1.f);

	/** This pod's top speed, acceleration and braking: the mod settings, times PassengerSpeedScale for a pioneer pod. */
	float GetSpeedScale() const;
	float GetMaxSpeed() const;
	float GetAccel() const;
	float GetDecel() const;

	/** Server: where the pod is in a lane, for following. False while it is not travelling on a tube. */
	bool GetLanePosition(const ACargoTubeBuildable*& outTube, float& outDistance, int8& outDirection, bool& outBottomTier) const;

	/** Server: every pod travelling on `tube` (distance, direction, bottom tier), from a per-frame index. */
	static void ForEachPodOnTube(UWorld* world, const ACargoTubeBuildable* tube, TFunctionRef<void(const ACargoPod*, float, int8, bool)> visit);

	// ------------------------------------------------------------------ pioneer transport

	/**
	 * Server: sends `pc`'s pioneer from `origin` to `destination` in a pod of its own (DESIGN.md "Pioneer transport").
	 * Checks reach, power and the route, spawns the pod in the origin's dock and seats the pioneer. Returns an empty
	 * string on success, else why not (shown to the player).
	 */
	static FString StartPassengerTrip(APlayerController* pc, ACargoTubeStation* origin, ACargoTubeStation* destination);

	/** The pod `character` rides in, or null. Any machine (reads the replicated passenger). */
	static ACargoPod* FindRideOf(const ACharacter* character);

	/** Server: ends the ride at once and steps the pioneer out at the destination (or the origin when unreachable). */
	void EjectPassenger(const TCHAR* why);

	bool IsPassengerPod() const { return mPassengerTrip; }
	ACharacter* GetPassenger() const { return mPassenger; }
	ACargoTubeStation* GetPassengerDestination() const { return mPassengerDestination; }
	/** Seconds to arrival (< 0 unknown) and share of the route done (0..1); replicated for the rider's HUD. */
	float GetPassengerEtaSeconds() const { return mPassengerEta; }
	float GetPassengerProgress() const { return mPassengerProgress; }

	/** Where a pioneer steps out of `station`: in front of its outer face on the ground, else on its roof. Server. */
	static FTransform PassengerExitFor(const ACargoTubeStation* station, const AActor* ignore);

	/** Mesh for the pod body. Set on the Blueprint (BP_CargoPod); swap here for the real model. */
	UPROPERTY(EditDefaultsOnly, Category = "CargoTube")
	TObjectPtr<UStaticMesh> mPodMesh;

	/** Unused since the mod settings took over (Pods > Loading / Unloading Time); kept so BP_CargoPod still loads cleanly. */
	UPROPERTY(EditDefaultsOnly, Category = "CargoTube")
	float LoadSeconds = 3.f;

	/** How far the pod rides from the tube's centre line, sideways into its lane. */
	UPROPERTY(EditDefaultsOnly, Category = "CargoTube")
	float LaneOffsetCm = 373.f;   // CargoTube::LaneOffsetCm, set in the constructor

private:
	void TickIdle();
	/** Moves along mLegs with the speed profile; returns true on arrival (at rest). False with empty legs = route broke. */
	bool TickTravel(float dt);
	/** Speed limit from max speed and the bends ahead (no stop). */
	float CruiseLimit() const;
	/**
	 * Speed cap for the next junction on the route (ACargoTubeJunction): books the crossing well ahead; when the slot is
	 * later than the pod could arrive, holds its speed or eases off just enough to arrive on time. Keeps a following
	 * distance to the pod ahead on the exit tube, through the crossing too. Inside a crossing it also reports progress.
	 */
	float JunctionLimit();
	/** At the entry port: true if the pod may cross now (safety rule), and marks it inside. Logs a wait once. */
	bool EnterJunction(const FCargoTubeLeg& leg);
	void ReleaseJunction();
	/** Speed cap from the pod ahead in the same tube, lane and tier; outBlocked when it must stand still. */
	float FollowLimit(bool& outBlocked) const;

	/** What a pod sees in one tier of its lane, on its own tube (ScanTier). */
	struct FTierScan
	{
		/** Nose-to-tail gap to the nearest pod ahead slower than the speed asked about, and its speed. */
		float AheadGap = TNumericLimits<float>::Max();
		float AheadSpeed = 0.f;
		/** No pod beside us, or close enough behind that moving in would cut it off. */
		bool SideClear = true;
	};
	/** Server: scans the tier drawn at `tierProgress` (0 top, 1 bottom) of our lane for pods slower than `desiredSpeed`. */
	FTierScan ScanTier(float tierProgress, float desiredSpeed) const;
	/**
	 * Server, pioneer pods only: moves to the other tier to pass a slower pod ahead, and back to the speed rule's tier
	 * once it is clear (DESIGN.md "Overtaking"). Sets mOvertakeTier. `desiredSpeed` is the speed we would go with
	 * nobody ahead (cruise and stop limits).
	 */
	void UpdateOvertake(float desiredSpeed);

	float RemainingRouteDistance() const;
	/** Point `ahead` cm further along the route; false past its end. */
	bool RoutePoint(float ahead, FVector& out) const;
	void PoseAt(const FCargoTubeLeg& leg, float distance, float tierProgress, FVector& outLocation, FRotator& outRotation) const;
	/** Centre-line point and travel direction on a tube or junction leg; false when its tube or junction is gone. */
	static bool LegPoint(const FCargoTubeLeg& leg, float distance, FVector& outLocation, FVector& outDirection);
	void PlaceAt(const FCargoTubeLeg& leg, float distance, float tierProgress);

	/** Docks at `station` if its dock is free, else waits in the lane. `after` runs once docked. */
	void TryDock(ACargoTubeStation* station, ECargoPodState after);
	void BeginDock(ACargoTubeStation* station, ECargoPodState after);
	/** Leaves the current dock towards the start of mLegs; `after` runs once in the lane. */
	void BeginUndock(ECargoPodState after);
	/** Returns true when the dock move has finished. */
	bool TickDockMove(float dt);
	/** Straight move inside home between bay and dock (state Parking or Unparking); `after` runs at the end. */
	void BeginLift(const FVector& to, ECargoPodState state, ECargoPodState after);
	/** Takes the home dock (true if it is ours now). */
	bool ClaimHomeDock();
	/** Holding the home dock: from wherever the pod waits, get into the dock, then unload or undock towards `after`. */
	void LeaveBayThen(ECargoPodState after);
	void ReleaseDock();
	/** From wherever the pod is (on the last leg's end), routes home; aborts if there is no route. */
	void HeadHome();
	/** Done at a supplier: tops up at another one if still short and worth the detour (automatic only), else HeadHome. */
	void ContinueTrip();

	void AbortToHome(const TCHAR* why);
	void SetState(ECargoPodState state);
	void UpdateNetMotion();
	void TickClient(float dt);

	UPROPERTY(VisibleAnywhere, Category = "CargoTube")
	TObjectPtr<UStaticMeshComponent> mMesh;

	UPROPERTY(ReplicatedUsing = OnRep_State)
	ECargoPodState mState = ECargoPodState::IdleAtHome;

	UFUNCTION()
	void OnRep_State(ECargoPodState previous);

	/** One-shot sounds on state changes (hatch, docking, depart whoosh, load/unload). All machines but dedicated servers. */
	void PlayStateSound(ECargoPodState from, ECargoPodState to);
	bool mTravelLoopPlaying = false;

	UPROPERTY(ReplicatedUsing = OnRep_Highlighted)
	bool mHighlighted = false;

	UFUNCTION()
	void OnRep_Highlighted();
	/** All machines but dedicated servers: spawns or removes the beam to match mHighlighted. */
	void UpdateHighlightBeam();

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> mBeamMesh;

	UPROPERTY(Transient)
	TObjectPtr<UNiagaraComponent> mBeamFX;

	UPROPERTY(Replicated)
	TSubclassOf<UFGItemDescriptor> mCargoItem;

	UPROPERTY(Replicated)
	int32 mCargoCount = 0;

	UPROPERTY(Replicated)
	FCargoPodNetMotion mNet;

	TWeakObjectPtr<ACargoTubeStation> mHome;
	TWeakObjectPtr<ACargoTubeStation> mSupplier;
	/** Which bay at home this pod waits in, NoBay while out of the column. Changes as pods push each other along. */
	int32 mBay = NoBay;
	/**
	 * Set when it leaves for a supplier, cleared once loaded (the cargo counts from then on). While set it also
	 * reserves that much of mSupplier's stock, so other pods look elsewhere (ACargoTubeStation::GetReservedStock).
	 */
	int32 mPlannedLoad = 0;
	/** Suppliers loaded at (or set out for) on this trip, up to CargoTube::PodMaxSupplierStops. */
	int32 mSupplierStops = 0;

public:
	/** The station this pod is fetching from while out on a trip (ToSupplier, Loading), else null. */
	ACargoTubeStation* GetSupplier() const
	{
		// WaitingForDock is left out: it happens at home too, where mSupplier still names the last supplier.
		return mState == ECargoPodState::ToSupplier || mState == ECargoPodState::Loading ? mSupplier.Get() : nullptr;
	}

private:
	TArray<FCargoTubeLeg> mLegs;
	int32 mLegIndex = 0;
	float mLegDistance = 0.f;
	float mTimer = 0.f;
	/** Seconds of rest left after unloading at home, or after loading at the supplier (server). Not saved: pods respawn rested. */
	float mCooldownLeft = 0.f;
	/** Server: loaded and now resting in the supplier's dock (still in the Loading state, see Tick). */
	bool mLoadedAtSupplier = false;
	float mSpeed = 0.f;
	float mTierProgress = 0.f;
	/** The speed rule's tier (bottom = cruising). Junction booking reads this, not the overtaking override. */
	bool mBottomTier = false;
	/** Pioneer pods passing a slower pod: the tier they ride instead of mBottomTier's. -1 none, 0 top, 1 bottom. */
	int8 mOvertakeTier = -1;
	/**
	 * The tier mTierProgress is easing towards (true = bottom). It only follows the wanted tier (mOvertakeTier, else
	 * mBottomTier) when the wanted tier is clear beside and behind the pod, so no pod ever moves into another.
	 */
	bool mTierHeadingBottom = false;

	/** The junction this pod has booked or is crossing (server). At most one at a time, so pods never deadlock across two. */
	TWeakObjectPtr<ACargoTubeJunction> mHeldJunction;
	bool mJunctionWaitLogged = false;

	// Dock move (server).
	TWeakObjectPtr<ACargoTubeStation> mDockStation;   // the station whose dock we hold or wait for
	ECargoPodState mAfterDock = ECargoPodState::IdleAtHome;
	FVector mMoveFrom = FVector::ZeroVector;
	FVector mMoveTo = FVector::ZeroVector;
	FVector mMoveMid = FVector::ZeroVector;   // lane point at hatch (axis) height
	bool mMoveVerticalFirst = true;
	bool mMoveStraight = false;   // lift moves: one eased leg, from -> to
	FQuat mRotFrom = FQuat::Identity;
	FQuat mRotTo = FQuat::Identity;

	// Client smoothing.
	float mClientDistance = 0.f;
	float mClientTier = 0.f;
	TWeakObjectPtr<ACargoTubeBuildable> mClientTube;
	TWeakObjectPtr<ACargoTubeJunction> mClientJunction;
	int8 mClientInPort = -1;

	// ------------------------------------------------------------------ pioneer transport

	/** True for a riding state (on the tubes), for lanes, sounds and replication. */
	static bool IsRidingState(ECargoPodState s)
	{
		return s == ECargoPodState::ToSupplier || s == ECargoPodState::ToHome || s == ECargoPodState::PassengerRide;
	}

	/** Server: one tick of a passenger pod (it never runs the cargo logic). */
	void TickPassenger(float dt);
	/** Server: seats `character` (hidden, no collision, no movement, attached to the pod). */
	void BoardPassenger(ACharacter* character);
	/** Server: steps the pioneer out at `exit` and clears the passenger (replicated). */
	void UnboardPassenger(const FTransform& exit);
	/** Server: updates mPassengerEta / mPassengerProgress from the route left and the speed. */
	void UpdatePassengerEta();

	/** Every machine but a dedicated server: starts or ends the local view of a ride when the local pawn is (no longer) aboard. */
	void UpdateLocalRider();
	void BeginLocalRide(ACharacter* character);
	void EndLocalRide(ACharacter* character);
	/** Rider's machine: free look around the pod and a speed FOV kick on the chase camera. */
	void TickRideCamera(float dt);
	/** Server and rider's machine: a pioneer just put at the exit with movement still off. See mSteppedOut. */
	void BeginStepOut(ACharacter* character);
	void TickStepOut(float dt);
	/** Movement back on (falling), at rest. Also called straight away when the pod goes before the next tick. */
	void FinishStepOut();

	UFUNCTION()
	void OnRep_Passenger();

	UPROPERTY(Replicated)
	bool mPassengerTrip = false;

	UPROPERTY(ReplicatedUsing = OnRep_Passenger)
	TObjectPtr<ACharacter> mPassenger;

	UPROPERTY(Replicated)
	TObjectPtr<ACargoTubeStation> mPassengerDestination;

	UPROPERTY(Replicated)
	float mPassengerEta = -1.f;

	UPROPERTY(Replicated)
	float mPassengerProgress = 0.f;

	/** Where the pioneer stepped out (set together with clearing mPassenger, so clients put their pawn there too). */
	UPROPERTY(Replicated)
	FVector_NetQuantize10 mPassengerExit = FVector::ZeroVector;

	UPROPERTY(Replicated)
	float mPassengerExitYaw = 0.f;

	// Server.
	TWeakObjectPtr<ACargoTubeStation> mPassengerOrigin;
	float mPassengerRouteLength = 0.f;
	float mPassengerClock = 0.f;
	float mPassengerTimeout = 0.f;
	/** Actors attached to the pioneer (equipment) we hid for the ride, shown again when they step out. */
	TArray<TWeakObjectPtr<AActor>> mHiddenAttached;

	/**
	 * Server and rider's machine: the pioneer who just stepped out, until they have settled. Moving the pawn from its
	 * seat to the exit is a jump of several metres in one frame, and with movement switched on in that same frame the
	 * pioneer left at ~300 m/s (one frame's worth of that jump; the engine's own movement does not do this, so it is
	 * Satisfactory's or another mod's). So the pawn is put at the exit with movement still off, movement comes back a
	 * frame later at rest, and for a moment after that any speed beyond a sane limit is taken away again.
	 */
	TWeakObjectPtr<ACharacter> mSteppedOut;
	uint64 mSteppedOutFrame = 0;
	float mSteppedOutClock = 0.f;
	bool mSteppedOutMoving = false;

	// Rider's machine.
	TWeakObjectPtr<ACharacter> mLocalRider;
	FRotator mRideLookBase = FRotator::ZeroRotator;

	UPROPERTY(Transient)
	TObjectPtr<USpringArmComponent> mRideArm;

	UPROPERTY(Transient)
	TObjectPtr<UCameraComponent> mRideCamera;

	UPROPERTY(Transient)
	TObjectPtr<UCargoPassengerHud> mRideHud;
};
