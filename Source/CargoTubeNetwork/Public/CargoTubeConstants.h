#pragma once

#include "CoreMinimal.h"

/**
 * Every size the cargo tube derives from. Change OuterDiameterCm here and rerun
 * Scripts/create_assets.ps1 (the mesh script reads this file) to resize the tube.
 */
namespace CargoTube
{
	/** Outer diameter of the tube (user decision 2026-11-18: 16 m; was 6 m). See DESIGN.md. */
	constexpr float OuterDiameterCm = 1600.f;

	/**
	 * Length of one mesh segment along the spline. Must match the generated mesh. Keep it at the
	 * vanilla pipe/hypertube value: AFGPipelineHologram caches the buildable's mMeshLength in
	 * BeginPlay, rejects anything shorter than half of it as "Pipe is too short!" (ValidateMinLength),
	 * and tiles the hologram's spline meshes by it. The pre-click stub is only 200 cm long, so a 400 cm
	 * segment made the tube unplaceable and curled the mesh around the start pole.
	 */
	constexpr float MeshSegmentLengthCm = 100.f;

	/** Half-width of the clearance box vanilla AFGBuildablePipeBase::CreateClearanceData builds (read from the 1.2 DLL). */
	constexpr float VanillaPipeClearanceHalfExtentCm = 75.f;

	/** A vanilla hypertube's clearance width, the size its hologram's bend radii were tuned for. */
	constexpr float VanillaHypertubeDiameterCm = 2.f * VanillaPipeClearanceHalfExtentCm;

	/** How much bigger than a hypertube the tube is. */
	constexpr float ScaleVsHypertube = OuterDiameterCm / VanillaHypertubeDiameterCm;

	/**
	 * Hologram bend radii. Below the tube's own radius the mesh pinches on the inside of a bend, so
	 * the minimum is the radius; the routing radius is one diameter. Scaling vanilla's 300 cm by the
	 * full 4x (1200 cm) routed short pieces into loops.
	 */
	constexpr float BendRadiusCm = OuterDiameterCm;
	constexpr float BendRadius2DCm = OuterDiameterCm * (199.f / 300.f);   // vanilla's 2D/3D ratio
	constexpr float MinBendRadiusCm = OuterDiameterCm * 0.5f;

	/** Built tube collision: box length along the spline, and how far neighbouring boxes overlap. */
	constexpr float CollisionStepCm = 400.f;
	constexpr float CollisionOverlapCm = 50.f;

	/**
	 * The collision is a hollow polygon shell round the axis, not one square box (user report 2026-11-22: the tube
	 * felt square). 16 sides keep the facets within 15 cm of the round mesh; one facet sits flat on top.
	 */
	constexpr int32 CollisionShellSides = 16;
	constexpr float CollisionShellThicknessCm = 60.f;

	/**
	 * The four electric rods outside the tube, one per pod tier on each side (Art: ROD_RO, ROD_R, TIER_Z).
	 * They get small box collision so a player can stand on them. Must match the art.
	 */
	constexpr float OuterRodRadiusCm = 33.f;
	constexpr float OuterRodAxisDistanceCm = OuterDiameterCm * 0.5f + 3.f + OuterRodRadiusCm;

	/** Longest single tube piece, as the hologram's mMaxSplineLength. Same as a vanilla hypertube. */
	constexpr float MaxSplineLengthCm = 10000.f;

	/**
	 * Pods and lanes scale with the tube. Two lanes side by side, split by the vertical divider in the
	 * mesh; a pod rides centred in the lane to the right of its travel direction.
	 * At 16 m: lane centre 3.7 m off the axis, pod 6.7 m long and 4.3 m across.
	 */
	constexpr float LaneOffsetCm = OuterDiameterCm * 0.233f;
	constexpr float PodLengthCm = OuterDiameterCm * 0.417f;
	constexpr float PodDiameterCm = OuterDiameterCm * 0.267f;

	/**
	 * Station footprint, on the 8 m foundation grid: one tube diameter long and tall, one foundation
	 * deep. Its floor is level with the tube's underside, so the tube's centre is half a diameter up.
	 */
	constexpr float StationLengthCm = OuterDiameterCm;
	constexpr float StationDepthCm = 800.f;
	constexpr float StationHeightCm = OuterDiameterCm;
	constexpr float StationGapCm = 55.f;   // clears the outer wall rods (art, 2026-11-20)

	/**
	 * Station modules (user decision 2026-11-22): stackable tops, no limit. Each one adds inventory slots, one belt port
	 * and one more pod. Same footprint as the station, one foundation tall (Art: SM_CargoTube_StationModule,
	 * SOCKET_Stack at 800). The port is an input in Supply and an output in Request, like the station's own (user
	 * decision 2026-11-22), and sits centred on the outer face (user decision 2026-11-25; it was at -260 cm).
	 */
	constexpr float StationModuleHeightCm = 800.f;
	constexpr float StationModulePortXCm = 0.f;
	constexpr float StationModulePortZCm = 135.f;
	// Fluid station and module pipe ports, centred on the outer face (art sockets SOCKET_Pipe0 / SOCKET_PipeIn1).
	// The couplings are vanilla pipe size (2 m flange, AdvancedFluidBuffer's dimensions), so the module's sits at
	// 205 cm to clear its floor flange (top at 95 cm); the station's at 160 cm stops under the power connector.
	constexpr float FluidStationPipeZCm = 160.f;
	constexpr float FluidStationModulePipeZCm = 205.f;

	/**
	 * Pod bays: where an idle pod waits. With no modules the one pod waits in the dock itself (holding it, as before).
	 * With modules every pod has a bay in the dock's column: bay 0 high in the station, bay k in the middle of module k.
	 * A pod rides the lift between its bay and the dock, so only a pod that is actually moving through the hatch holds it.
	 */
	constexpr float StationBaseBayZCm = StationHeightCm - PodDiameterCm * 0.5f - 80.f;

	/**
	 * Support pole heights (pole base to tube centre). The art's cradle hangs 10.1 m below the tube
	 * centre on a pole standing on a 0.8 m base, so the lowest support is its 12 m design height
	 * (tube underside 4 m off the ground); the rest step up by half a diameter. One mesh per height,
	 * assembled by Art/build_support_meshes.py.
	 */
	constexpr float SupportMinHeightCm = 1200.f;
	/**
	 * A free-standing station (built on its own, not clamped onto a tube) is placed on the ground, then raised on legs in
	 * a second build step, like a belt's height (user decision 2026-11-29). Raised in StationLiftStepCm steps up to
	 * StationMaxLiftCm. A lift of SupportMinHeightCm - OuterDiameterCm / 2 (4 m) puts its tube centre line at the lowest
	 * support's height, so a level tube runs from it to a support.
	 */
	constexpr float StationLiftStepCm = 100.f;
	constexpr float StationMaxLiftCm = 2000.f;
	/** Free-standing legs (ACargoTubeStation::TraceLegs / PoseLegs): one per footprint corner, this far in from it. */
	constexpr int32 StationLegCount = 4;
	constexpr float StationLegInsetCm = 100.f;
	constexpr float StationLegWidthCm = 120.f;      // the leg mesh is scaled to this across, whatever its own size
	constexpr float StationLegMaxLengthCm = StationMaxLiftCm + 1600.f;   // the lift plus up to 16 m of uneven ground
	constexpr float SupportHeightStepCm = OuterDiameterCm * 0.5f;
	/**
	 * 12 to 100 m. Was 5 (up to 44 m) until 2026-11-28: past the tallest mesh the pole stayed on the ground and the
	 * tube floated above it. A drop taller than the tallest support is refused (UCargoTubeCDSupportTooShort).
	 */
	constexpr int32 SupportVariationCount = 12;
	constexpr float SupportMaxHeightCm = SupportMinHeightCm + (SupportVariationCount - 1) * SupportHeightStepCm;
	constexpr float SupportColumnWidthCm = 300.f;   // art pole is 277 cm since 2026-11-20 (thicker supports)

	/**
	 * Pod motion. Base (no research, user decision 2026-11-25): 100 km/h, 0 to top speed in 30 s; fully researched
	 * 300 km/h in 10 s. Braking a bit harder. Bends never slow a pod (user decision 2026-11-22). MinSpeed keeps a braking pod
	 * creeping until it arrives. The live values come from the mod settings (CargoTubeSettings.h).
	 */
	constexpr float PodMaxSpeedCmPerSec = 2777.8f;       // 100 km/h
	constexpr float PodAccelCmPerSec2 = PodMaxSpeedCmPerSec / 30.f;
	constexpr float PodDecelCmPerSec2 = 1300.f;
	constexpr float PodMinSpeedCmPerSec = 100.f;
	/**
	 * Pioneer transport pods ride this many times faster than cargo pods (user decision 2026-11-30): top speed,
	 * acceleration and braking all scale, so 0 to top speed takes the same time and a ride takes about half as long.
	 */
	constexpr float PassengerSpeedScale = 2.f;

	/**
	 * Two tiers per lane (user decision 2026-11-20): bottom tier = cruising at the speed limit, top tier =
	 * accelerating or braking, so a fast pod passes under a slow one. Tier centres sit PodTierOffsetCm below /
	 * above the tube axis; a 4.27 m pod fits both beside the divider. The art's wall rods match this value.
	 * The switch eases over PodTierTransitionCm of travel. Hysteresis: down to the bottom tier at >= 95 % of PodMaxSpeedCmPerSec (not the curve limit)
	 * with no stop coming up, back up below 85 % or when braking for a stop.
	 * Within one tier a pod keeps PodFollowGapCm (nose to tail) behind the pod ahead on the same tube and lane.
	 */
	constexpr float PodTierOffsetCm = 230.f;
	constexpr float PodTierTransitionCm = 1500.f;
	constexpr float PodTierDownFraction = 0.95f;
	constexpr float PodTierUpFraction = 0.85f;
	constexpr float PodFollowGapCm = 300.f;
	/**
	 * Pioneer pods overtake (user decision 2026-12-02, instead of a middle lane): a pioneer pod closing on a slower pod in
	 * its tier switches to the other tier when that is clear, and back once past. It starts the switch this much earlier
	 * than it would have had to start braking (on top of the switch's own PodTierTransitionCm).
	 */
	constexpr float PodOvertakeMarginCm = 2000.f;

	/**
	 * Docking (user decision 2026-11-20: pods wait inside stations, not in the tube). The dock point is centred
	 * along the station, DockDepthCm in from its tube-side wall (= the middle of the 8 m deep station), at the
	 * tube centre's height, which is where the docking hatch is centred (Art build_station_base). Each way
	 * takes DockMoveSeconds with ease in/out. One pod per station dock, first come first served.
	 */
	constexpr float DockDepthCm = StationDepthCm * 0.5f;
	constexpr float DockMoveSeconds = 1.5f;

	/** Supply stations an automatic pod may load at on one trip: the first, plus top-ups when it is still not full. */
	constexpr int32 PodMaxSupplierStops = 3;

	/**
	 * Junction (intersection): a fixed 4-way node on the 8 m grid, origin on the floor at its centre (Art:
	 * SM_CargoTube_Junction, sockets Tube0..3). Ports sit two foundations out on +X, +Y, -X, -Y (counter-clockwise), at
	 * the tube centre height of a ground building, facing outward. The housing is a round drum of JunctionHousingRadiusCm
	 * (user ask 2026-11-26: the square housing felt too cubey): a curved bulkhead round each tube opening, narrow glass
	 * between them. The tube collars run from inside the drum out to the ports and are part of the mesh.
	 * A pod crosses port to port: straight through on opposite ports, on a quarter circle of radius JunctionPortOffsetCm
	 * (centred on the corner between the two ports) on neighbouring ones.
	 *
	 * Traffic (ACargoTubeJunction): pods book their path once within stopping distance + JunctionReserveMarginCm +
	 * JunctionBookingLookaheadSeconds of travel (long, because pods take ~30 s to reach top speed: a yield spread over a
	 * long approach costs a small speed dip, one squeezed into the last 100 m a big one and a long climb back). Conflicts
	 * come from pod-sized boxes (PodLengthCm x PodDiameterCm, grown by JunctionConflictMarginCm on every side) sampled
	 * every JunctionSampleStepCm along each path. Planned entries keep JunctionTimeMarginSeconds between conflicting pods,
	 * plus JunctionUnsteadyMarginSeconds for a pod that is accelerating or braking. Pods are planned in order of their
	 * earliest possible arrival; a pod only overtakes another in that order once it would arrive JunctionReorderSeconds
	 * sooner, and never once the other can no longer stop. A slot within JunctionSlotToleranceSeconds of a pod's earliest
	 * arrival does not slow it at all. Through the junction a pod keeps a following distance to the pod ahead on its exit
	 * tube, as on a tube (ACargoTubeJunction::GetExitFollowLimit).
	 */
	constexpr float JunctionPortOffsetCm = 1600.f;
	constexpr float JunctionPortHeightCm = 1200.f;
	constexpr float JunctionHousingRadiusCm = 1450.f;
	constexpr float JunctionHeightCm = 2630.f;
	/**
	 * Floor inside the junction (user asks 2026-11-25/26): grating over the whole drum, flush with the tube's collision
	 * floor (the bottom shell facet's inner face), so a player runs from any tube to any other and cannot fall into the
	 * housing. A walkway cross JunctionWalkwayWidthCm wide (the tube's flat bottom facet) marks the way between the ports.
	 * Art: junction_walkway; collision: Scripts/create_assets.py.
	 */
	constexpr float JunctionWalkwayWidthCm = 300.f;
	constexpr float JunctionWalkwayTopCm = JunctionPortHeightCm - OuterDiameterCm * 0.5f + CollisionShellThicknessCm;
	constexpr float JunctionReserveMarginCm = 2000.f;
	constexpr float JunctionBookingLookaheadSeconds = 10.f;
	constexpr float JunctionConflictMarginCm = 50.f;
	constexpr float JunctionSampleStepCm = 50.f;
	constexpr float JunctionTimeMarginSeconds = 0.25f;
	constexpr float JunctionUnsteadyMarginSeconds = 0.25f;
	constexpr float JunctionReorderSeconds = 0.5f;
	constexpr float JunctionSlotToleranceSeconds = 0.05f;

	/**
	 * Junction placement on tubes (ACargoTubeJunctionHologram). Aimed at a tube, the junction centres on it, port 0 along
	 * the tube, and building it cuts 2 * JunctionPortOffsetCm out of the tube (AFGBuildablePipeBase::Splice) and links
	 * the two cut ends to ports 2 and 0. Each remaining piece must be at least JunctionMinRemnantCm long. Aimed within
	 * JunctionPortOffsetCm + JunctionMinRemnantCm of a free tube end, the junction instead sits beyond that end with
	 * port 2 on it. The junction pitches with the tube there (see JunctionMaxTubeSlopeDeg), and (mid-tube) the tube must
	 * stay within JunctionStraightToleranceCm of a straight line across the cut.
	 */
	constexpr float JunctionMinRemnantCm = 400.f;
	constexpr float JunctionStraightToleranceCm = 15.f;
	/**
	 * Sloped tubes (user ask 2026-11-26): on a sloped tube, or at a sloped free end, the junction pitches to match, so
	 * ports 0 / 2 run along the tube and ports 1 / 3 stay level. Any slope up to vertical is accepted.
	 */
	constexpr float JunctionMaxTubeSlopeDeg = 90.f;

	/**
	 * Tube twist (user decision 2026-11-26). A tube frames its cross-section with world up (the bend shader in
	 * Scripts/create_assets.py, ACargoTubeBuildable::ConventionFrame), but a port can be rolled about its axis: ports 1 / 3
	 * of a pitched junction roll by the pitch, and the bottom port's collar has its own frame. So a tube linked to a
	 * junction port stores a roll for that end (ACargoTubeBuildable::mStartRoll / mEndRoll) that matches the port, and
	 * eases back to world up over TubeEndTwistLengthCm (half the tube when it is shorter than two of those). The cross-
	 * section looks the same turned 180 degrees, so a roll never needs to exceed 90 degrees.
	 */
	constexpr float TubeEndTwistLengthCm = 2400.f;
	/** A tube end counts as vertical (twist matched exactly, no half-turn shortcut) when its direction's |Z| is above this. */
	constexpr float VerticalEndMinAbsZ = 0.9f;

	/**
	 * Bottom entry junction (ACargoTubeJunctionBottom, user ask 2026-11-26): the junction plus port 4 facing straight
	 * down, JunctionPortOffsetCm below the crossing centre (so 4 m under the floor plane of a ground junction: it has
	 * no plinth and hangs in the line). Pods ride from it to every side port on a quarter circle of radius
	 * JunctionPortOffsetCm in a vertical plane. Its hologram puts port 4 on a free tube end whose outward direction is
	 * within JunctionBottomSnapMaxTiltDeg of straight up (tilting the junction to match), and placed freely it sits
	 * with port 4 on the aimed surface. The drum's bottom is a plate with a round hole (radius
	 * JunctionBottomHoleRadiusCm) the vertical collar comes up through; the floor at JunctionWalkwayTopCm is a ring
	 * from that hole out to the wall, with a railing JunctionBottomRailHeightCm high round the hole.
	 * Port 5 faces straight up, JunctionPortOffsetCm above the crossing centre (user ask 2026-11-26), so a vertical tube
	 * can run on through. Its collar leaves through a hole of the same radius in the ceiling: the roof is a low cone ring
	 * rising JunctionTopRoofRiseCm from its lip to a sleeve round the hole (no beacon disk). Aimed at a free tube end that
	 * points down, port 5 snaps onto it; aimed mid-tube at a tube within JunctionBottomSnapMaxTiltDeg of vertical, the
	 * junction stands upright on it and the cut ends go to ports 4 and 5.
	 */
	constexpr float JunctionBottomSnapMaxTiltDeg = 45.f;
	constexpr float JunctionBottomHoleRadiusCm = OuterDiameterCm * 0.5f + 50.f;
	constexpr float JunctionBottomRailHeightCm = 110.f;
	constexpr float JunctionTopRoofRiseCm = 150.f;

	/** How far a station may sit from the tube's centre line and still link to it. */
	constexpr float StationAttachToleranceCm = OuterDiameterCm * 0.4f;
	/**
	 * Steepest straight tube a station may clamp to. The body stays level; only its clamp arms and docking collar
	 * (SM_CargoTubeStationClamp) pitch with the tube. Past this the collar's station end turns visibly out of line
	 * with the level hatch frame it seals against (~9 cm per degree at its corners).
	 */
	constexpr float StationMaxSlopeDeg = 5.f;

	/**
	 * MAM research upgrades (Research_CargoTube_<Name><Level>, Scripts/create_research.py), three levels each, applied on
	 * top of the mod settings, which stay the base values. Each table is indexed by level (0 = not researched) and is a
	 * multiplier on the base setting (user decision 2026-11-25), at default settings:
	 *   Speed:        top speed           100 -> 150 / 200 / 300 km/h
	 *   Acceleration: time to top speed    30 ->  20 /  15 /  10 s (to the current top speed, whatever it is)
	 *   PodCapacity:  stacks per pod        1 ->   2 /   4 /   8
	 *   Braking:      braking              13 -> 19.5 / 26 /  39 m/s^2
	 *   RestTime:     pod rest per stop    30 ->  20 /  10 /   5 s (a divisor, like Acceleration; user decision 2026-11-28)
	 * Braking replaced the old Station Storage line (user decision 2026-11-25).
	 * Scripts/create_research.py reads these tables to write the research texts; keep the "{ a, b, c, d }" form.
	 */
	constexpr int32 ResearchUpgradeLevels = 3;
	constexpr float ResearchSpeedScale[] = { 1.f, 1.5f, 2.f, 3.f };
	constexpr float ResearchAccelTimeDivisor[] = { 1.f, 1.5f, 2.f, 3.f };
	constexpr int32 ResearchPodStacksScale[] = { 1, 2, 4, 8 };
	constexpr float ResearchBrakingScale[] = { 1.f, 1.5f, 2.f, 3.f };
	constexpr float ResearchRestDivisor[] = { 1.f, 1.5f, 3.f, 6.f };

	/** Spline sanity limits for the hologram. Vanilla routing makes well under this many points. */
	constexpr int32 MaxSplinePoints = 64;
	constexpr double MaxSplineChordLengthCm = 4.0 * MaxSplineLengthCm;
}
