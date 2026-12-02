#pragma once

#include "CoreMinimal.h"
#include "Buildables/FGBuildable.h"
#include "CargoTubeJunction.generated.h"

class ACargoTubeBuildable;
class UCargoTubeConnectionComponent;

/**
 * Cargo Tube Junction: a fixed 4-way intersection placed like a factory building on the 8 m grid. Four tube ports
 * (CargoTubeConstants.h, "Junction"), one per side, which tubes snap to with the normal tube hologram. Pods route
 * through it from any port to any other.
 *
 * Traffic (DESIGN.md "Junction"), server only:
 * - 12 paths (in port -> other out port). A table worked out once from the real geometry (pod-sized boxes along each
 *   path, lane offset included) says, for every pair of paths A and B, how far along A a pod must be before a pod may
 *   enter B without their bodies ever overlapping (GetReleaseDistance). -1 = the two paths never touch.
 * - Safety rule (CanEnter): a pod may pass the entry port only when every pod inside on a conflicting path is already
 *   past its release distance, and the exit tube has room for it. Pods inside never stop, so this never deadlocks.
 * - Flow: approaching pods book their path with their earliest possible arrival (Book), well ahead (pods accelerate
 *   slowly, so a yield is cheap only when spread over a long approach). Each frame the junction plans entry times in
 *   arrival order (GetPlannedEntry), the order following a pod that falls behind. A pod whose slot is no later than it
 *   could arrive anyway is not slowed at all; otherwise it holds its speed or eases off just enough to arrive on time,
 *   keeping as much speed through the port as it can. Misprediction only costs a stop at the port; the safety rule
 *   above still holds.
 * - Through the crossing pods keep a following distance to the pod ahead on their exit tube (GetExitFollowLimit), so
 *   they never brake to a stop for a pod that will long have moved on.
 *
 * Plain AFGBuildable on purpose, like ACargoTubeStation: AFGBuildableFactory is 16 bytes bigger in game CL 520140
 * than in the SML 3.12.0 headers. The Blueprint (Build_CargoTubeJunction, Scripts/create_assets.py) adds the mesh.
 *
 * Junction-local frame: origin on the floor at the centre; port k faces yaw 90 * k (port 0 = +X, 1 = +Y, 2 = -X, 3 = -Y).
 * Placed on a sloped tube the whole junction pitches with it (ACargoTubeJunctionHologram), so nothing here assumes the
 * actor is level: geometry is junction-local and lanes follow the tube convention in world space (LaneFrame).
 * ACargoTubeJunctionBottom adds port 4 facing straight down (-Z) and port 5 straight up (+Z), for vertical tubes.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeJunction : public AFGBuildable
{
	GENERATED_BODY()

public:
	ACargoTubeJunction();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type reason) override;

	/**
	 * Undoes a splice: when exactly two ports hold tubes and they are opposite, the two tubes are joined back into one
	 * across the junction's span (server only). Any other layout just leaves the tube ends free.
	 */
	virtual void Dismantle_Implementation() override;

	/**
	 * Server: replaces tubes `a` and `b` with one tube running a -> gap -> b, where `aEnd` / `bEnd` are the facing ends.
	 * The outer ends keep their links. Returns the new tube, or null (nothing changed) on failure.
	 */
	static ACargoTubeBuildable* JoinTubes(ACargoTubeBuildable* a, int32 aEnd, ACargoTubeBuildable* b, int32 bEnd);

	/** Side ports 0..3, plus the bottom port 4 and top port 5 on ACargoTubeJunctionBottom. Path indices are sized for MaxPorts. */
	static constexpr int32 PortCount = 4;
	static constexpr int32 MaxPorts = 6;
	static constexpr int32 BottomPort = 4;
	static constexpr int32 TopPort = 5;
	int32 GetPortCount() const { return mPortCount; }
	bool HasBottomPort() const { return mPortCount > BottomPort; }
	bool HasTopPort() const { return mPortCount > TopPort; }
	UCargoTubeConnectionComponent* GetPort(int32 port) const;
	/** Which port `connection` is, or -1. */
	int32 FindPort(const class UFGPipeConnectionComponentBase* connection) const;

	/** The tube linked at `port` and which of its ends that is; null when the port is free. */
	ACargoTubeBuildable* GetTubeAtPort(int32 port, int32& out_tubeEnd) const;

	FVector GetPortWorldLocation(int32 port) const;
	/** Outward direction of a port, in world space. */
	FVector GetPortWorldNormal(int32 port) const;
	/** The crossing point at tube centre height. */
	FVector GetCentreWorldLocation() const;

	/** Length of the path a pod rides from `inPort` to `outPort` (straight or quarter circle). */
	float GetCrossingLength(int32 inPort, int32 outPort) const;
	/** Point and travel direction `distance` cm along the crossing from `inPort` to `outPort`. */
	void GetCrossingPoint(int32 inPort, int32 outPort, float distance, FVector& out_location, FVector& out_direction) const;
	/**
	 * GetCrossingPoint plus the lane's right vector (world space), where a pod rides LaneOffsetCm off the crossing line:
	 * up x travel, with up turning from the in port's cross-section up to the out port's (GetPortFrameUp). Tubes twist
	 * their ends onto the same ups (ACargoTubeBuildable::RefreshEndRolls), so lanes line up at every port. Between two
	 * side ports up is the junction's own up throughout.
	 */
	void GetLaneFrame(int32 inPort, int32 outPort, float distance, FVector& out_location, FVector& out_direction, FVector& out_right) const;

	/**
	 * Cross-section up at a port (world): the port component's up, which is the collar's up in the art, turned half a
	 * turn when the tube on it chose to twist the other way round (its cross-section looks the same either way).
	 */
	FVector GetPortFrameUp(int32 port) const;

	/** Path index for in -> out (in == out is never a path). */
	static int32 PathIndex(int32 inPort, int32 outPort) { return inPort * MaxPorts + outPort; }
	/**
	 * How far along path A (cm) a pod must be before another pod may enter path B. -1 when they never conflict.
	 * Worked out per junction on first use from the real world-space lanes (they depend on the junction's tilt).
	 */
	float GetReleaseDistance(int32 pathA, int32 pathB) const;

	/**
	 * Server, approaching pod: books (or updates) its crossing. `distanceToEntry` and `speed` predict its arrival;
	 * `unsteady` (accelerating or braking, the top tier) widens its safety margin.
	 */
	void Book(class ACargoPod* pod, int32 inPort, int32 outPort, float distanceToEntry, float speed, bool unsteady);
	/** Server: the pod is inside, `distance` cm along its path. */
	void MarkInside(class ACargoPod* pod, float distance, float speed);
	void Unbook(const class ACargoPod* pod);
	bool IsBookedBy(const class ACargoPod* pod) const;
	/** Server: may `pod` pass the entry port onto in -> out right now (safety rule; exit room checked separately). */
	bool CanEnter(const class ACargoPod* pod, int32 inPort, int32 outPort) const;
	/**
	 * Server: the earliest world time `pod` should enter at, from this frame's plan. +inf when it cannot be planned.
	 * `out_delay` gets how much later that is than the pod could arrive anyway (0 = the junction does not hold it up).
	 */
	double GetPlannedEntry(const class ACargoPod* pod, double* out_delay = nullptr);
	/**
	 * Server: speed cap that keeps a following distance (PodFollowGapCm, as on a tube) behind the pods in the lane leaving
	 * through `outPort`, for a pod `distanceToExit` cm short of that port (approach + crossing, or what is left of the
	 * crossing) braking at `decel`. Any tier counts. +inf when nothing is ahead.
	 */
	float GetExitFollowLimit(int32 outPort, float distanceToExit, float decel) const;
	/** Server: safety rule at the entry port: a pod at `speed` can still keep its distance behind the exit lane. */
	bool HasExitRoom(int32 inPort, int32 outPort, float speed, float decel) const;

private:
	friend class ACargoTubeJunctionBottom;

	struct FBooking
	{
		TWeakObjectPtr<class ACargoPod> Pod;
		int32 Path = 0;
		double Key = 0.0;        // planning order: earliest arrival, only moved when it drifts JunctionReorderSeconds (see Book)
		double OrderKey = 0.0;   // Key, made to rise along each entry port's queue (Plan): pods behind cannot go first
		double Arrival = 0.0;    // earliest possible arrival now (full acceleration up to top speed)
		float EntrySpeed = 0.f;  // speed at the port on that earliest arrival
		float DistanceToEntry = 0.f;
		float Speed = 0.f;
		bool Unsteady = false;
		bool Inside = false;
		float Distance = 0.f;    // along the path, once inside
		double Planned = 0.0;
	};
	FBooking* FindBooking(const class ACargoPod* pod);
	const FBooking* FindBooking(const class ACargoPod* pod) const;
	/** Recomputes Planned for every booking (once per frame). */
	void Plan();

	TArray<FBooking> mBookings;
	uint64 mPlannedFrame = MAX_uint64;
	/** GetReleaseDistance's table, MaxPorts^2 x MaxPorts^2; built on first use. */
	mutable TArray<float> mReleaseTable;
	/** Which ports' frame ups were flipped (GetPortFrameUp) when the table was built; a change rebuilds it. */
	mutable int32 mReleaseFlipMask = -1;
	mutable uint64 mFlipCheckedFrame = MAX_uint64;
	int32 GetFlipMask() const;
	void BuildReleaseTable() const;

	/** Junction-local location of a port (tube centre height for the side ports). */
	static FVector PortLocal(int32 port);
	/** Junction-local outward direction of a port. */
	static FVector PortNormalLocal(int32 port);
	/** Junction-local crossing point and direction (GetCrossingPoint without the actor transform). */
	static void CrossingLocal(int32 inPort, int32 outPort, float distance, FVector& out_location, FVector& out_direction);
	static float CrossingLengthOf(int32 inPort, int32 outPort);

	UPROPERTY(VisibleAnywhere, Category = "Cargo Tube")
	TObjectPtr<UCargoTubeConnectionComponent> mPort0;
	UPROPERTY(VisibleAnywhere, Category = "Cargo Tube")
	TObjectPtr<UCargoTubeConnectionComponent> mPort1;
	UPROPERTY(VisibleAnywhere, Category = "Cargo Tube")
	TObjectPtr<UCargoTubeConnectionComponent> mPort2;
	UPROPERTY(VisibleAnywhere, Category = "Cargo Tube")
	TObjectPtr<UCargoTubeConnectionComponent> mPort3;

protected:
	/** Only ACargoTubeJunctionBottom creates these: port 4 down, port 5 up. */
	UPROPERTY(VisibleAnywhere, Category = "Cargo Tube")
	TObjectPtr<UCargoTubeConnectionComponent> mPort4;
	UPROPERTY(VisibleAnywhere, Category = "Cargo Tube")
	TObjectPtr<UCargoTubeConnectionComponent> mPort5;
	int32 mPortCount = PortCount;
};

/**
 * Bottom Entry Junction: the 4-way junction plus port 4 facing straight down and port 5 straight up, each
 * JunctionPortOffsetCm from the crossing centre (CargoTubeConstants.h, "Bottom entry junction"). Pods ride between a
 * vertical port and every side port on a quarter circle in a vertical plane, and straight through between 4 and 5. Its
 * housing has no plinth (it hangs in the line); the Blueprint is Build_CargoTubeJunctionBottom.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeJunctionBottom : public ACargoTubeJunction
{
	GENERATED_BODY()

public:
	ACargoTubeJunctionBottom();
};
