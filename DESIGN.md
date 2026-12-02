# CargoTube Network: design notes

The full design (logistics rules, junctions, stations, pods) lives in the project's design doc.
This file records decisions that affect the code and the art.

## Tube size

- **The cargo tube is about 4x the size of a vanilla hypertube** (user decision, 2026-11-18).
  Read as 4x the diameter, so the cross-section is about 16x the area.
- Vanilla hypertube size (2026-11-18, read from the 1.2 shipping DLL, CL 517554-era build):
  `AFGBuildablePipeBase::CreateClearanceData` builds each clearance box with Y/Z half-extents of
  **75 cm, so the tube's clearance cross-section is 1.5 m x 1.5 m**. That code is shared by pipelines
  and hypertubes, so it is a clearance envelope, not a measured mesh diameter. The SML placeholder
  meshes (`SM_HyperTube_01`) are 2.56 m cubes and say nothing. `mMeshLength` is 100 cm.
  TODO: confirm with a built hypertube's bounds in game (SmartMCP) before modelling.
- Working CargoTube size: **16 m outer diameter** (user decision 2026-11-18, replacing the earlier
  6 m = 4x hypertube). Everything derives from `CargoTube::OuterDiameterCm` in
  `Source/CargoTubeNetwork/Public/CargoTubeConstants.h`; the mesh scripts and `create_assets.py`
  read that header, so changing it and rerunning them resizes everything.
- Implication: vanilla hypertube meshes, supports and attachments cannot be reused as is; the
  tube needs its own spline mesh, supports and clearance data.

## Costs

- **Cargo Tube Station**: 2 Motor, 5 Electromagnetic Control Rod, 10 Rubber, 10 Modular Frame
  (regular, not Heavy). User decision, 2026-11-18. Set in `Scripts/create_assets.py` (`STATION_COST`).
- **Cargo Tube**: the Hypertube's cost plus 1 Electromagnetic Control Rod per cost unit, i.e.
  1 Copper Sheet + 1 Steel Pipe + 1 Electromagnetic Control Rod (user decision, 2026-11-18; the user
  said "steel sheet", which is not an item, so Copper Sheet as on Hypertubes). Read from the vanilla
  `Recipe_PipeHyper` at asset time. Length scaling is vanilla's: `AFGPipelineHologram::GetBaseCostMultiplier`
  calls `GetCostMultiplierForLength(splineLength, 2 x mMeshLength)`, one unit per 2 m with the 1 m
  segment, identical to a Hypertube.
- **Cargo Tube Station Module**: 2 Electromagnetic Control Rod, 5 Rubber, 5 Modular Frame. Placeholder (half a
  station, no motors), not a user decision yet. `Scripts/create_assets.py` (`MODULE_COST`).
- **Cargo Tube Junction**: 4 Electromagnetic Control Rod, 10 Steel Beam, 20 Concrete. Placeholder (from
  PLAN-junction.md), not a user decision yet. `Scripts/create_assets.py` (`JUNCTION_COST`).
- **Cargo Tube Bottom Entry Junction**: 5 Electromagnetic Control Rod, 14 Steel Beam, 8 Concrete. Placeholder
  (2026-11-26: one more port, no plinth), not a user decision yet. `Scripts/create_assets.py` (`JUNCTION_BOTTOM_COST`).
- **Fluid Tube Station**: the station's cost with 10 Plastic in place of the Rubber. **Fluid Tube Station Module**: the
  module's, likewise. Placeholders (2026-11-25), not user decisions. `Scripts/create_assets.py`, fluid section.

## Fluid stations (2026-11-25; tested in game, single player, 0.2.0)

User ask: make the fluid station, fluid module and fluid pod models work in game.

- `ACargoTubeFluidStation` subclasses `ACargoTubeStation` (`IsFluidStation()` true). Same footprint, hologram, tube
  link, modes, bays, pods, power and window. Its Blueprint has no belt port components; the C++ constructor adds one
  `UFGPipeConnectionFactory` "Pipe0" at the art's `SOCKET_Pipe0` (0, 400, 160), facing out.
- Supply: port is `PCT_CONSUMER`, `Factory_Tick` pulls whatever fluid the network carries (`Factory_PullPipeInput`,
  capped at free room). Request: port is `PCT_PRODUCER`, pushes the requested fluid (`Factory_PushPipeOutput`). An
  untyped network gets the fluid from the actor `Tick` via `AFGPipeSubsystem::TrySetNetworkFluidDescriptor` (not
  thread-safe from Factory_Tick). Off: `PCT_ANY`, nothing moves.
- The port is the fluid integrant itself (vanilla machines' component), so the station never registers with the pipe
  subsystem. Disassembly of 1.2: `UFGPipeConnectionFactory::BeginPlay` only sets its own integrant pointer; the network
  picks it up when a pipe registers and walks its connections (`RegisterFluidIntegrant` -> `AddFluidIntegrantToNetwork`).
  Port fluid box 10 m3, set through reflection on the protected `mFluidBoxVolume`.
- Inventory: fluids only (inventory units, 1000 per m3), same slot count settings; one slot holds a fluid stack (50 m3).
  `AcceptsItem` gates the inventory filter and `Configure`. Pods carry `stack size x Capacity Stacks` like items, so
  one fluid pod is 50 m3 per capacity stack.
- Pairing: `ChooseSupplier`, `SetLinkedSupplier` and the window's supplier list only pair stations of the same kind.
- `ACargoTubeFluidStationModule` subclasses the module; its initializer skips Input1/Output1 (now optional subobjects)
  and adds `UFGPipeConnectionFactory` "PipeIn1" at `SOCKET_PipeIn1` (0, 400, 175). The station moves fluid through it.
  The module hologram refuses to snap a fluid module onto a belt stack or the other way round.
- Pod: `BP_CargoFluidPod`, plain `ACargoPod` with the fluid pod mesh, set as the fluid station's `mPodClass`.
- Window: fluids in the picker, amounts and target in m3 (the station still stores units), pipe port card text.
  The inventory panel shows the game's BPW_FluidTank orb alone (fill = fraction of capacity, no plate or labels; user asked 2026-11-26),
  scaled into the panel: SetFluidType(fluid), UpdateValues(CurrentAmount, MaxAmount, ConsumptionValue) in m3, matched
  by parameter name; its consumption line is hidden. One fluid shown: the requested one, else the most held. If the
  widget fails to load, plain native gauges (one per fluid) are shown instead. User asked for this look 2026-11-25.
  Hand transfers refuse to put raw fluid into a player's inventory (it would accept it).
- Unlocks: Fluid Tube Station with "CargoTube Network", the fluid module with "Station Modules".
- Untested: whether the vanilla inventory grid shows fluid amounts sensibly; pressure/flow from a station producer.

## Research tree (2026-11-24; tested in game, single player, 0.2.0)

User request 2026-11-24: a MAM tree unlocks the buildings and holds the upgrades. Built by `Scripts/create_research.py`
(`/CargoTubeNetwork/Research/`), registered by `UCargoTubeWorldModule::LoadResearch`. This replaces the old patch that
added the recipes to the Hypertube milestone. Saves that already had the recipes keep them.

- The tree opens when **Schematic_4-4** (the Hypertubes milestone) is bought, so the tubes still arrive at the same
  point in progression.
- **CargoTube Network** (root): unlocks tube, support, station. **Station Modules** (child): unlocks the module.
- Four upgrade lines, three levels each, all children of the root. Each level needs the one below it.
  The effect sizes live in `CargoTubeConstants.h` ("MAM research upgrades"), and `FCargoTubeSettings::Get` applies
  them on top of the mod settings (the settings stay the base values):
  - Pod Top Speed: 100 -> 150 / 200 / 300 km/h (user decision 2026-11-25)
  - Pod Acceleration: 0 to top speed in 30 -> 20 / 15 / 10 s, to the current (upgraded) top speed
  - Pod Cargo Capacity: 1 -> 2 / 4 / 8 stacks
  - Pod Braking (replaced Station Storage, 2026-11-25): 13 -> 19.5 / 26 / 39 m/s^2
  Each research's description opens with what it changes ("+50 km/h pod top speed.").
  The speed and time settings were renamed (BaseTopSpeedKmh, BaseTimeToTopSpeed) so configs saved with the old
  300 km/h / 10 s defaults pick up the new base.
- Costs and times are placeholders (not user decisions): roughly tier 4 parts for level 1, tier 5-6 for level 2, and
  tier 7-8 for level 3; 2 / 4 / 8 minutes. Edit `LINES` in the script and rerun it.

## Build menu

- All CargoTube buildables live in their own subcategory, **Cargo Tubes**, under Transport, right
  after Hypertubes (`SC_CargoTubes`, a child of the vanilla `SC_HyperTubes`, so it borrows its icon
  for now). New buildables' descriptors should use it too.

## Placement notes

- The tube mesh segment is 1 m long, like vanilla pipes and hypertubes. The pipe hologram rejects
  pieces shorter than half the segment ("Pipe is too short!"), and its pre-click stub is only 2 m.
- Bend radii: routing 1 diameter (16 m), minimum 1 radius (8 m), so the mesh does not pinch.
- Clearance: 16 m square cross-section around the spline (vanilla's 1.5 m boxes widened).
- Supports: the vanilla pipe hologram cannot run without its support-pole children, so they are
  kept but disabled (hidden, not charged, not built). Tubes float until there is a proper support.
- Before the first click the preview stub is rebuilt as one straight 2-point piece (level, or following
  a snapped tube end's slope). Vanilla routing bent it with our 8 m min bend radius at most yaws (two
  crossing loops, 2026-11-20). 0.5 x 1 m segment = 0.5 m minimum length, well under the stub.

## Sizes at 16 m (all from CargoTubeConstants.h)

| Thing | Size |
|---|---|
| Tube | 16 m outer diameter, 1 m mesh segments, two lanes split by a vertical divider |
| Lane centre | 3.7 m either side of the axis |
| Pod (greybox) | 6.7 m long, 4.3 m across |
| Station (greybox) | 16 m along the tube x 8 m deep x 16 m tall; floor level with the tube's underside |
| Station link tolerance | 6.4 m from the tube's centre line |


## Art (pass 2, imported 2026-11-18)

- Meshes come from the art thread's Art/Models/Export (read-only for the build side). Art/mirror_art_for_ue.py
  re-exports them mirrored on Y into Art/Export/Art_*.fbx, because UE's FBX import flips Y for this
  Blender export; create_assets.py imports those and checks every mesh against manifest.json.
- Fixed asset paths for swapping: SM_CargoTube_Segment, SM_CargoTubeStation, SM_CargoPod,
  SM_CargoTubeSupport_<height>. Turnaround is imported but not used yet.
- Supports: Art/build_support_meshes.py assembles base + pole + cradle per height. The cradle hangs
  10.1 m below the tube centre, so heights are 12 / 20 / 28 / 36 / 44 m (base to tube centre).
- Collision: footprint box on the station, pole column on supports. The tube's mesh boxes do not count on a
  built tube: built pipes get collision only from `AFGBuildablePipeBase::BeginPlay`, which adds hard-coded
  40 x 80 x 80 cm boxes at variable steps (on a straight run, only near the ends). `ACargoTubeBuildable::AddTubeCollision`
  adds 16 m boxes every ~4 m along the spline (world space, like vanilla). Verified in game 2026-11-19: before,
  traces went through the middle of a built tube and stations could only snap near its ends; after, the top
  of the tube is hit everywhere and a station snapped and linked mid-tube.
  2026-11-22: each ~4 m section is now a hollow 16-sided shell of 60 cm slabs (flat facet on top) instead of one
  16 m square box, which felt square to walk on, plus a 66 cm box along each of the four outer electric rods so
  players can stand on them (`CollisionShell*`, `OuterRod*` in CargoTubeConstants.h, must match the art).

## Known: Develop save crashes on load with AdvancedFluidBuffer (2026-11-19)

`EXCEPTION_ACCESS_VIOLATION` in `AFGPipeNetwork::GetFirstFluidIntegrant` under `AFGPipeSubsystem::RebuildPipeNetwork`
on the first tick. Not this mod: with `AdvancedFluidBuffer` moved out of the game's Mods folder the same save
loads fine with CargoTube. The pipe networks that crash hold `Build_AdvancedFluidBuffer` tanks. That mod
subclasses `AFGBuildablePipeReservoir`, which (via `AFGBuildableFactory`) is 16 bytes bigger in the game than
in the SML 3.12.0 headers, and its constructor writes reservoir fields at the header offsets, where the game
keeps the fluid-interface vtable pointer. Commit 6a28f74's "pipe network rebuild crash" was most likely this
same crash; its partner whitelist stays, as it is still correct.

## Junction (2026-11-25; tested in game, single player, 0.2.0)

- **Cargo Tube Junction** (`ACargoTubeJunction`, a plain `AFGBuildable` like the station): a 4-way intersection
  placed like a factory building (`AFGFactoryHologram`) on the 8 m grid. Mesh `SM_CargoTube_Junction` (32 x 32 m,
  26.3 m tall). Four `UCargoTubeConnectionComponent` ports `TubePort0..3` at +X, +Y, -X, -Y, 16 m out
  (`JunctionPortOffsetCm`), 12 m up (`JunctionPortHeightCm`, the tube height of a ground building), facing out.
  Aim the tube hologram anywhere at a junction to start or end on its nearest free port.
- **Placing on tubes** (2026-11-25, `ACargoTubeJunctionHologram`; tested in game, single player, 0.2.0). Aim the
  junction at a tube mid-span: it centres on the tube (port 0 along it) and building cuts the 32 m between ports 2
  and 0 out of the tube with vanilla `AFGBuildablePipeBase::Splice` (like a hypertube junction), linking the two cut
  ends to those ports. Both remaining pieces must be >= 4 m (`JunctionMinRemnantCm`; aims nearer an end slide
  inward). Aim within 20 m of a free tube end (or one held only by a support) and it sits beyond the end instead,
  port 2 on it, and links it. On a sloped tube (2026-11-26, user ask) the junction pitches with it: ports 0 / 2 run
  along the tube, ports 1 / 3 stay level, roll 0. Any slope up to vertical (`JunctionMaxTubeSlopeDeg` = 90). Mid-tube
  the tube must stay within 15 cm of straight across the cut. No floor needed when snapped. The cut-out tube length is
  not refunded (as vanilla). Stations on the remaining pieces relink to the new tube within 5 s (their resolve
  timer); pods on the old tube abort home.
  Dismantling a junction whose only two tubes sit on opposite ports joins them back into one tube across its span
  (`ACargoTubeJunction::JoinTubes`: new tube from both splines, outer links and paint kept, pieces removed). Any
  other layout leaves the tube ends free. Placed freely (not on a tube) it still does NOT link tube ends that
  already lie at its ports.
- **Routing**: any port to any other, never back out of the port it came in by. A junction crossing is an edge
  between two tube ends in `CargoTubeRouting::FindPath`; legs are `FCargoTubeLeg` with `IsJunction()`. Crossing
  length: 32 m straight through, a quarter circle (radius 16 m round the corner between the ports, ~25 m) on a turn.
  Pods keep their lane (right of travel) and tier through the crossing.
- **Traffic** (2026-11-25, replaces the first one-pod-at-a-time lock; tested in game, single player, 0.2.0):
  - *Conflict table.* Each of the 12 paths is sampled every 50 cm with the pod's real footprint (6.7 x 4.3 m plus
    50 cm all round, lane offset included, tiers ignored). For each pair (A, B) it stores how far along A a pod must
    be before a pod may enter B (`ACargoTubeJunction::GetReleaseDistance`, logged once as "Junction conflicts").
    Right turns only conflict with paths merging into the same exit; opposite straights never conflict; crossing
    straights and left turns conflict near the middle. Pods from the same entry only need the one ahead 8.2 m in
    (they are spaced by following already).
  - *Safety rule* (`CanEnter`, at the entry port): no pod inside on a conflicting path short of its release point,
    and the pod can still keep its following distance behind the exit lane (`HasExitRoom`). Pods inside never
    stop, so this cannot deadlock. It holds whatever the predictions do.
  - *Flow* (smarter approach 2026-12-01, user report: "pods slow down at junctions most of the time"). Pods take ~30 s
    to reach top speed, so every needless slowdown costs many seconds. A pod books its path within stopping distance +
    20 m + 10 s of travel (was 2 s: a yield squeezed into the last ~100 m was a big dip and a long climb back; spread
    over the approach it is a few km/h). Each frame the junction plans entry times in order of earliest possible
    arrival (full acceleration up to top speed), keeping 0.25 s between conflicting pods (+0.25 s if either is
    accelerating or braking; none between pods from the same entry). The order follows the pods: one that falls
    behind is overtaken once another would arrive 0.5 s sooner (`JunctionReorderSeconds`), never once it can no longer
    stop, and pods queued on one entry keep their physical order. An earlier pod's release time uses the speed it
    will cross at, not its speed now (an accelerating pod used to block slots long after it had crossed).
    A pod whose slot is within 0.05 s of its earliest arrival is not slowed at all (it used to be capped at its average
    speed to the port, so accelerating pods crossed slow and cruising ones dropped to the accelerating tier). Early for
    its slot, it holds its speed while that still gets it there no sooner, then accelerates again; otherwise it eases
    off to distance / time to slot. Misprediction only costs a stop at the port.
  - *Exit following.* Approaching and inside, a pod keeps a following distance (as on a tube) to the pods ahead in
    its exit lane, measured through the crossing (`GetExitFollowLimit`). Replaces the old all-or-nothing rule (any
    pod slower than us within 13 m of the exit = brake to a stop), which also fought the planner's merge spacing.
  - A pod books one junction at a time (the next one on its route) and releases it out of the far port, on abort,
    on a new route, and when destroyed. Not saved.
- **Pod following** (same date): pods find the pods on their own tube from a per-frame index (one pass over all
  pods per frame) instead of looping over every pod per pod per tick. Following now compares drawn tier heights, so
  a pod still gliding between tiers counts in both and a cruising pod no longer runs through one that started to
  climb.
- Collision: the housing as one box plus one per tube collar; clearance is the housing only (10.5 m apothem).
- Clients get the junction and ports in `FCargoPodNetMotion` and extrapolate along the crossing.
- **Tilt and lanes** (2026-11-26). Crossings are junction-local; lanes are not: a pod's right is the tube convention
  in world space (`ACargoTubeBuildable::LaneRight`: Z x dir, world +Y going straight up and -Y going straight down),
  so lanes line up at every port of a pitched junction. Where a crossing starts or ends vertical that convention
  jumps, so `GetLaneFrame` turns the right vector from the in port's to the out port's over the crossing. Because of
  that, the conflict table is built per junction on first use from the world-space lanes, with 3D oriented pod boxes
  (tall enough for both tiers); a level junction gets the same table as the old top-down one. Pods also take their
  roll from the lane frame (`MakeFromXZ(dir, up)`), which only differs from before on vertical runs. Vertical tubes:
  pods going up and down used to share the +Y lane; they are now on opposite sides.
- **Tube twist at junction ports** (2026-11-26, user decision). A pitched junction's side ports (1 / 3) are rolled
  about their axis by the pitch, and the bottom port's collar has its own frame, but built tubes framed their
  cross-section with world up, so collar and tube rods did not line up. Each tube now saves a roll per end
  (`ACargoTubeBuildable::mStartRoll` / `mEndRoll`, radians, replicated) matching the port it is linked to (the port
  component's up), eased back to world up over 24 m (`TubeEndTwistLengthCm`; half the tube if shorter). Never more than
  90 deg: the cross-section looks the same turned half a turn, and the junction then flips that port's frame up to
  match (`GetPortFrameUp`). The pieces carry their start / end roll in per-instance custom floats 33 / 34 (after
  vanilla's 33) and `SPLINE_BEND_HLSL` rolls the cross-section by them. Pods use the same frame on tubes
  (`GetLaneRightAtDistance`) and in junctions (`GetLaneFrame`: up turns from the in port's frame up to the out
  port's), so lanes stay continuous; the conflict table rebuilds if a port's flip changes. Set by
  `RefreshEndRolls`: tube BeginPlay, junction hologram linking, junction dismantle (ends untwist). Not twisted yet:
  the tube hologram preview (it shows world up) and the tube's collision after a later relink (until reload; vanilla
  offers no way to clear spline collision).
- **Bottom Entry Junction** (2026-11-26, user ask; `ACargoTubeJunctionBottom`, `Build_CargoTubeJunctionBottom`, mesh
  `SM_CargoTube_JunctionBottom`). The junction plus `TubePort4` facing straight down, 16 m under the crossing
  (4 m under the floor plane). Paths 4 -> k and k -> 4 are quarter circles in a vertical plane (25 m). Path indices
  are sized for 5 ports (`MaxPorts`). Same hologram: aimed at a free tube end pointing up (within 45 deg,
  `JunctionBottomSnapMaxTiltDeg`) it puts port 4 on that end, its up along the tube and port 0 the way the player
  looks; otherwise it snaps like the junction (port 4 then points wherever the tilt takes it). Placed freely it is
  lifted so port 4 sits on the aimed surface and needs no floor. Art: the round drum without plinth or ladder, a
  bottom plate with an 8.5 m hole (`JunctionBottomHoleRadiusCm`), the floor a ring round the hole with a railing,
  and a vertical collar built in the frame a vertical tube gets in game. Dismantle only rejoins tubes on opposite side
  ports, as before.
  Top port (2026-11-26, user ask): `TubePort5` facing straight up, 16 m over the crossing, so a vertical line can
  run through. 4 <-> 5 is straight (32 m); 5 <-> side ports are quarter circles like port 4's. `MaxPorts` is 6. The
  hologram puts port 5 on a free tube end pointing down (same 45 deg), and aimed mid-tube at a tube within 45 deg of
  vertical it stands upright on it and splices the cut ends onto ports 4 and 5. Dismantle also rejoins a 4 / 5 pair.
  Art: ceiling and roof have the same 8.5 m hole, the roof is a low cone ring (`JunctionTopRoofRiseCm`) up to an
  orange sleeve, no beacon disk. Both vertical collars are now built like the side collars (`junction_collar` with a
  flat start: ribs every metre, stringers, conduits, rods) with a dark gasket where they leave the housing. Fixed with
  it: the orange band under the glass was a capped loft, which sealed the bottom hole visually.

## Free-standing stations (2026-11-28; not tested in game yet)

User ask: build stations on their own, then connect tubes. Spec: `docs/superpowers/specs/2026-11-28-freestanding-station-design.md`.
- The station hologram no longer requires a tube. Aimed at a tube it clamps on as before, one click (straight and slope
  checks). Aimed anywhere else it is free-standing, in two build steps like a belt's height (user decision 2026-11-29):
  the first click places it on the ground (vanilla floor check); then the spot and facing freeze and aiming up or down
  raises it (`UpdateLiftFromAim`: the aim ray's closest point to the vertical line through the spot), in 1 m steps
  (`StationLiftStepCm`) up to `StationMaxLiftCm` = 20 m; the second click builds. A 4 m lift puts the tube centre line
  at the lowest support's 12 m. Raised at least one step, it stands on legs and skips vanilla's floor check.
  (2026-11-28 it was always lifted 4 m; replaced by the height step.)
- `ACargoTubeStation::mFreeStanding` (SaveGame, replicated), set by the hologram in `ConfigureActor`. False for every
  station saved before this, which were all clamped. It stays true after a tube links.
- Tubes afterwards: unchanged. The tube hologram snaps to the station's `TubeSnapPoint0/1` (offered while the station
  has no tube) and `ResolveTube` links it within 5 s.
- Legs: our own (2026-11-28). Vanilla `UFGFactoryLegsComponent` was tried first and drew nothing on this class (the
  component was there, no leg instances), so it was removed again. `ACargoTubeStation::MakeLegs` adds four runtime
  `UStaticMeshComponent`s with vanilla's `FactoryLeg` mesh, one per footprint corner (`StationLegInsetCm` in);
  `TraceLegs` line-traces each straight down (visibility channel, up to `StationLegMaxLengthCm` = max lift + 16 m);
  `PoseLegs` scales the mesh from its own bounds to `StationLegWidthCm` across and the traced length. Lengths are traced
  in the hologram's `ConfigureActor` and saved/replicated in `mLegLengths`. No collision on the legs. The hologram
  shows the same legs (borrowing its own material) and, raised, refuses to build if a leg finds no ground; it drops
  vanilla's "surface too uneven" (`UFGCDInvalidFloor`) only then. A station built on the ground has no legs.
- Modules: stacking on top works on any station; hanging under a free-standing station is refused
  (`UCargoTubeCDNoHangOnLegs`).

## Station modes (user decisions 2026-11-20)

- **Supply** takes no item: its port is an input and it accepts anything the belt brings (no slot filter),
  and offers every item it holds. **Request** picks one item and a target; its port is an output that drains
  the station. **Off** (the UI's standby switch) moves nothing.
- A Request station's pod picks a Supply station that **holds** the requested item and loads only that item
  (automatic choice: see "Supplier choice" below; it was the nearest holder until 2026-12-01). `Configure` keeps the item on a Supply station (ignored there),
  so switching back to Request remembers it. Old saves with an item on a Supply station load fine; it is ignored.
- `mLastActiveMode` (saved, replicated, defaults to Supply on old saves) is what standby returns to.
- `/ct supply` takes no item (one is accepted and ignored), `/ct request <target> <item>` is unchanged,
  `/ct off` now keeps the target, `/ct info` lists held items for Supply and shows the port and pod speed.

## Supplier link (2026-11-22; tested in game, single player, 0.2.0)

Optional, like a drone port's destination, but set only on the **requester**: supply stations do not change and
can serve any number of linked and automatic requesters.
- `ACargoTubeStation::mLinkedSupplier` (SaveGame, replicated actor reference). Null = automatic (the old rule).
  Old saves load as automatic. A dismantled supplier clears the link (1 Hz check), back to automatic.
- `ChooseSupplier(mustHoldItem)` is the one supplier rule, shared by the pod (`TickIdle`, must hold the item) and
  the trip estimate (falls back to a Supply station without stock). Linked: that station or nothing. If it is not
  in Supply mode, has none of the item, or has no tube route, the pod **waits**; it never falls back to another
  supplier, since that would defeat the link.
- UI: tray row "Supplier" + button (Request only) showing the linked name or "Automatic". The button swaps the
  right panel from the item list to a supplier list (Automatic first, then Supply stations by straight-line
  distance, because route lengths are server only), with each station's distance and stock of the requested item.
  The search field filters it. Picking a row sends `Server_LinkSupplier` through the RCO (optimistic, like
  Configure); only the requester must be within reach. The trip readout says "Supplier not supplying" or
  "No route to supplier" when a link cannot be served.
- `/ct link <station name>` (exact, or a unique partial match) and `/ct link auto`; `/ct info` shows the supplier.

## Supplier choice (2026-12-01; untested in game)

Automatic requesters used to take the nearest Supply station with stock > 0, so a pod would ride out for the last
3 items of a nearby station while a full one sat slightly further on, and every pod chased the same station.
- **Reservations.** A pod heading for a supplier holds its planned load there (`mPlannedLoad` while `mSupplier` is
  that station; `ACargoTubeStation::GetReservedStock` sums them, per item, over all pods). Other pods count only the
  *spare* stock (held minus reserved). The plan is capped at the spare stock, so the rest of the shortage stays open
  and a second pod can fetch it from another station at the same time. Loading clears the plan.
- **Score.** `ChooseSupplier` takes the station with the most items per second of round trip:
  `min(spare, want) / (2 * route / top speed + 2 * (rest + 2 dock moves))`. A full station a bit further on beats a
  nearby one that is nearly empty; ties go to the shorter route. Linked stations still mean that one or nothing, but
  a pod now waits when another pod already has the linked station's stock spoken for.
- **Top-ups.** After a stop, an automatic pod that still has room while its station is still short may go on to
  another Supply station (`ContinueTrip` / `ChooseTopUpSupplier`), up to `CargoTube::PodMaxSupplierStops` (3)
  stations per trip. It does so only if the detour (`there + home->s - straight home`, plus one stop) brings
  items at least as fast as a separate full trip from home to that station would; otherwise it goes home and a later
  trip uses the score above. The station it just left is skipped.
- A stop where nothing was loaded (stock taken meanwhile) skips the rest and moves straight on.
- Estimates (`ChooseSupplier(false)` without a pod) ignore reservations and fall back to the nearest Supply station.

## Station modules (user decisions 2026-11-22; tested in game, single player, 0.2.0)

Extending a station = stacking **Cargo Tube Station Modules** on its roof, or hanging them under its floor (user
decision 2026-11-22; `mHangsBelow`, saved and replicated; aim at the station's lower half, or at a module underneath,
to build under the stack's bottom). Stack index is signed: 1, 2... on top, -1, -2... underneath (art: `SM_CargoTube_StationModule`, 16 x 8 x
8 m, `SOCKET_Stack` at the station's 1600). No limit. Each module adds:
- inventory slots: setting **Stations > Inventory Slots per Module** (default 24) on top of Inventory Slots;
- one belt port at the art's -X housing (user decision 2026-11-22; the +X housing is unused). Built like the station's
  shared port: an input and an output component (`Input1` / `Output1`, names kept so old saves stay connected) at
  the same spot, the one the station's mode does not use parked (`ApplySharedPortDirection`). Input in Supply,
  output in Request; Supply pulls from every input, in Request every output serves the station inventory;
- one more pod in Request mode.

Linking copies Modular Balancers (mklierman's LoadBalancers, `GroupLeader`): the hologram's `ConfigureActor` sets
`ACargoTubeStationModule::mBelow` (SaveGame, replicated) to what it snapped onto; the module registers with the
station at the bottom of the chain in BeginPlay / OnRep and unregisters in EndPlay. The station owns all logic.
If `mBelow` arrives unset (the server's copy of the hologram), the module finds the stack top under its floor, or
the stack bottom over its roof, within 50 cm. Aiming at any part of a stack builds on that end of it. Dismantling a
station also dismantles all its modules; dismantling a module dismantles everything further out on its side
(`GetChildDismantleActors`), so a stack never has a gap.

**Pod bays.** Several pods share one hatch, so an idle pod no longer sits in the dock. With no modules nothing
changes: the one pod waits in the dock and holds it. With modules the pods at home wait in the dock's column (bay 0
near the station ceiling, `StationBaseBayZCm`; bay k mid-height in module k). With modules underneath there is a lower
side too: bays -1, -2... mid-height in those modules, below the dock. Each side is a stack (user decision
2026-11-22): pods fill it outwards from the dock with no gaps and never pass each other. Only the pod next to the
dock on its side may leave; it claims the dock, rides the lift to it (`Unparking`), undocks, and the pods further out
move one bay in behind it (`LeaveBayColumn`). On return a pod docks, unloads, then enters next to the dock (bay 0, or bay -1 once the upper side is full) and pushes every pod
on that side one bay further out, all moving together (`EnterBayColumn`), and only frees the dock once it is up. Pods are interchangeable, so a pod's
bay changes as the others come and go. Bays follow the module count: an idle pod whose bay moved rides there at its
next idle check. A surplus pod (module removed) is destroyed once it is back and idle, top of the column first. Pods split the shortage: `GetShortageFor(pod)` subtracts what the
other pods carry or set out to fetch (`mPlannedLoad`), so N pods never chase one shortage. Trip readout = the pod
due back first; throughput = one pod's measured rate x pods.

## Station port (2026-11-20)

- One port, centred on the outer face: `Input0` and `Output0` both at (0, 400, 100), yaw 90, in
  `create_assets.py` (were at x = -200 / +200). The mode picks the live one: Supply pulls from a belt on the
  input, Request feeds a belt on the output (`SetInventory` to the station inventory, else an empty one).
- Why two components: read from the 1.2 DLL, `UFGFactoryConnectionComponent::CanConnectTo` only pairs INPUT with
  OUTPUT (`FCD_ANY` never connects), and `Factory_GrabOutput` asserts on any direction other than INPUT/OUTPUT,
  so a single `FCD_ANY` port is out. Flipping `mDirection` at runtime would leave a connected belt mismatched and
  needs the direction kept in sync on clients for the build gun's snapping. So: two components at one spot.
- **Only the live one is snappable** (first in-game test showed both arrows). Read from the 1.2 DLL:
  `FindCompatibleOverlappingConnections` asks `FindOverlappingConnections` for exactly OUTPUT when a belt's input
  end snaps and exactly INPUT for its output end, and that skips any candidate with another direction or already
  connected. `ACargoTubeStation::ApplyPortDirections` therefore sets the unused component to `FCD_ANY` while it is
  unconnected (Off: both). No arrow, no snap. It runs on every machine (BeginPlay, `OnRep_Mode`, `Configure`, and
  the 1 Hz station tick), since snapping runs on the building player's machine and `mDirection` is not saved.
  Nothing ever calls `GrabOutput` on an `FCD_ANY` component (it asserts): an unconnected one has no partner, and
  the station's own input loop skips anything that is not currently INPUT.
- A belt already on the now-unused component keeps that component's real direction and simply stops: Supply
  never pulls from the output, and the output serves an empty inventory unless in Request.
- The UI and `/ct info` say which way the belt runs and whether the current mode uses it.
- Old saves: belts were connected to the components by name, so they stay connected to `Input0`/`Output0`; their
  end just sits 2 m off the new port position until rebuilt. No crash path found (not verified in game).

- **Belt transfers (2026-11-22, after "the port doesn't even work").** Supply pulls in `Factory_Tick`
  (`PullFromInputs`: `Factory_PeekOutput` / `Factory_GrabOutput` on the live input, which forward to the belt's
  output end, read from the 1.2 DLL). If no factory tick arrives for a second, the station's actor Tick (now every
  frame, slow work still 1 Hz) does the same pull, so a station that is not factory-ticked still works. Request:
  the output component serves the station inventory through `SetInventory`, with
  `SetForwardPeekAndGrabToBuildable(false)` (otherwise the component calls `AFGBuildable::Factory_GrabOutput`,
  which this class does not implement) and any slot (`SetInventoryAccessIndex(INDEX_NONE)`).
  Diagnostics: every 10 s, per station with a belt or with stock changes, a `LogCargoTube` line
  `<station> port: mode N | in: Input0=IN/ANY(hidden) belt X | out: ... | factory ticks/10s N | pulled N |
  stock N | output serves station/empty inventory`.

## Pods: docking, motion, tiers (2026-11-20; tested in game, single player, 0.2.0)

- **Docking.** Pods wait inside stations, not in the tube. Dock point: centred along the station, `DockDepthCm`
  (half the 8 m depth) in from the tube-side wall, at the tube axis height, where the art's hatch is centred
  (opening +-283.5 cm, so neither tier fits it). The move takes `DockMoveSeconds` (1.5 s) in two eased legs:
  docking eases from the pod's tier to axis height in the lane, then slides sideways in; undocking slides out at
  axis height, then eases up into the top tier. Pods face along the tube throughout. New states, appended so old
  numbers keep their meaning: Docking, Undocking, WaitingForDock. IdleAtHome, Loading and Unloading are docked.
- **One pod per dock**, first come first served (`ACargoTubeStation::ClaimDock`); a second pod waits in the lane
  (WaitingForDock). Supply station dismantled while a pod is docked or on its way: the pod slides out (if docked)
  and heads home. Home dismantled: the station destroys its pod. No route home: the pod snaps back docked at home.
- **Instant transfers, rest in the bay (user decision 2026-11-23).** Loading and unloading happen the moment a pod
  docks, so it frees the dock at once (a station without power holds the pod in its dock until power returns). The
  old transfer time (setting key `TransferSeconds`, shown as Pod Rest Time) is now a rest after unloading: the pod
  backs into the bay next to the dock, pushing the column out as before, and may not go out again until rested.
  Because the newest pod always lands next to the dock, a rested pod further out may leave past resting ones
  (`ACargoTubeStation::CanLeaveBayColumn`); it rides straight through them, they stay in their bays. Not saved:
  pods respawn rested.
- **A rest at every stop (user decision 2026-11-28).** The pod also rests after loading, in the supplier's dock
  (still in the Loading state, `mLoadedAtSupplier`), so it holds that dock for the rest. Default 30 s (was 3 s),
  under the new setting key `RestSeconds` so configs saved with the old 3 s default pick it up. MAM research line
  Rest Time divides it: 30 -> 20 / 10 / 5 s (`ResearchRestDivisor`). Trip estimates count two rests.
- **Motion** (`CargoTubeConstants.h`): max 8333 cm/s (300 km/h), accel 950 cm/s^2 (0 to 300 km/h in about
  8.8 s), braking 1300 cm/s^2. It brakes to stop exactly at the route end (v^2 = 2 a d over all remaining legs),
  creeping at 100 cm/s for the last bit. Bends: radius from three route points 3 m apart at 0 / 5 / 15 / 30 / 60 /
  120 / 240 m ahead, speed cap sqrt(600 cm/s^2 x R), reachable by braking from here (8 m bend = 25 km/h, 16 m = 35,
  100 m = 88, 1 km = 279). Junctions: see "Junction" (reservation waits).
- **Tiers.** Each lane has two tiers, `PodTierOffsetCm` = 230 cm below and above the axis: bottom = cruising at
  >= 95 % of the 300 km/h max (not the curve limit) with no stop coming, top = accelerating or braking (back up below 85 % or when braking
  for a stop). The switch eases over 15 m of travel (smoothstep on distance). Following: within one tube, lane and
  tier, a pod keeps 3 m nose to tail behind the pod ahead (brakes to its speed, stops if it has stopped). There is
  no spacing across tube pieces yet; pods in different tiers pass freely.
- **Replication.** Pods no longer use replicated movement (30 Hz steps of 2.8 m at full speed). They replicate
  `FCargoPodNetMotion` (tube, distance, direction, speed, tier, free pose); clients extrapolate along the spline
  and pull towards the server distance, and ease towards the free pose while docking. The station replicates the
  pod's speed in km/h for the UI.

## Station UI (2026-11-20; tested in game, single player, 0.2.0)

Press E on a station: `UCargoTubeStationWidget` (Source/.../CargoTubeStationWidget.*). `/ct` still works.

- **How it opens.** `ACargoTubeStation`'s constructor sets the private `AFGBuildable::mInteractWidgetSoftClass` (to
  the native widget class) and `mIsUseable` through reflection. Vanilla `AFGBuildable::OnUse` (1.2 DLL) loads that
  soft class and calls `AFGHUD::OpenInteractUI(class, this)`.
- **Why native, no widget asset.** Python cannot build a WidgetBlueprint tree in 5.6 (`WidgetBlueprintFactory`
  makes an empty tree and `WidgetTree.RootWidget` is not settable; tried). A Blueprint child of `Widget_UseableBase`
  hits the same wall, and duplicating a vanilla widget brings SML's empty stub overrides. So a native
  `UFGInteractWidget` builds its tree in `RebuildWidget` from the game's widget Blueprints and assets, loaded by path.
- **Look** (reworked after the first in-game test, "doesn't look like vanilla"). Vanilla building windows get their
  look from one background material per building, with widgets placed on a fixed canvas over it. This window uses
  the **Drone Port's** canvas (999 x 661) and background `MI_UI_BGDronePort` (dark recessed status column, brushed
  main area, info cards, two inventory panels, bottom tray), and copies `BPW_Drone_Port`'s positions, font
  (`DescriptionText` Regular 10 / 14), colours (white labels, orange 0.78/0.29/0.05 values, dividers 0.09) and
  icons (TXUI_Drone_*). Parts:
  - Header: `Widget_Window_DarkMode` with one entry in `mTabs` (Blueprint struct ImageAndText) for the tab header.
  - Left column (sizes from the BP's brushes: status icon 40, LastFuelBox icon 80 with text wrapping at 100,
    the others 32, card icons 30 x 30 with text from x = 380): STATION STATUS + orange status, TUBE link, big
    item (requested, or most held), stock, target, pod state, pod speed; dividers incl. the 1 x 240 one between
    the inventory panels. Each icon is used once per area.
  - Fuel-slot spot: the requested item's icon over an empty slot frame drawn by us (the slot material's
    `RectangleBackground_Rounded` texture, 9-sliced, empty-slot grey). `Widget_InventorySlot` itself showed a
    placeholder icon and "215" with no inventory behind it, and driving its material left a magenta default.
  - Top field: the **station name** (`mStationName`, saved and replicated, max 32 characters, default
    "Cargo Station NNN"), edited in place like the Drone Port's port name; commit on Enter or focus loss
    through the RCO (`RequestSetName`). Also shown in `/ct info`.
  - Cards: Mode (its text also carries what the old mode note said), Conveyor Port, Pod.
  - Left panel: "Station Inventory:" `Widget_Scrollbox` + `Widget_Inventory` (4 columns, big slots), using the
    panel's full height (the Drone Port's grid plus its sort bar area; there is no Sort button any more).
  - Right panel: Request = a `Widget_InputBox` search field in the label row and the item picker below it;
    Supply / Off = empty. (The held-items list was dropped at the user's request.)
  - Tray: `BPW_DarkButton` Supply / Request, a `Widget_Label` "Target" with one number field styled like the
    Station Name field (DescriptionText 14, orange, centred, in a dark 9-sliced rounded box, 120 x 34; digits
    only, select-all on focus, clamped to 0..24 stacks of the item, committed on Enter or focus loss, Esc
    cancels; Request only), and `Widget_StandbyButton` (standby = Off; off again = the last active mode).
  - Double-click on a slot in either grid moves every stack of that item to the other inventory, as in vanilla:
    the slot's `ShouldGrabllAllOfType` tells it is a "move all" request; vanilla then calls
    `BP_RemoteCallObject.Server_GrabAllItemsFromInventory`, we call the same native
    `UFGInventoryLibrary::GrabAllItemsFromInventory` through our RCO (station filter still applies).
- **Sounds** (base-game Wwise events, `CargoTubeSound.cpp`, `PostAkEvent`; none on a dedicated server): window
  open/close `Play_UI_FactoryInteract_Open/Close`; mode buttons `Play_UI_MainMenu_Click`; standby
  `Play_UI_StandBy_Ticked/UnTicked`; double-click transfer `Play_UI_GrabAllDumpAll`; pod undock start
  `Play_B_Doors_Opening`, docking start `Play_Drone_Station_Docking`, hatch shut after docking or undocking
  `Play_B_Doors_Closing`, departure `Sfx_HyperTube_Junction_Whoosh`, loading
  `Play_F_LoadingStation_Truck_Arm_Pickup_Box`, unloading `..._Arm_Unload_Box`. Pod sounds fire on state
  changes (server `SetState`, clients `OnRep_State`), so never per tick. Travel loop: the drone flight loop
  `Play_Drone_Transport_BlastOff` on the pod from departure, `Stop_Drone_Transport_BlastOff` when it stops for a
  dock, docks or is destroyed (3D with the drone's attenuation; no speed RTPC exists in the cooked game parameters).
- **Manual transfers, take 2 (2026-11-22).** The first test showed no transfer reached our code: the vanilla slots
  consume double clicks and drops and pass them to `Widget_UseableBase`'s graph. The window now registers a Slate
  input preprocessor while open (`FCargoTubeStationInput`), which sees every double click and every mouse release
  during a drag first and never swallows them: double click on a station or player slot = move all of that item to
  the other inventory; a slot dragged from one grid and released over the other grid = move that stack. Slots are
  found by their cached geometry in each grid's `mSlots`. The player grid is found by scanning the window's widgets
  (and child user widgets) for a `Widget_Inventory` bound to the player's inventory, retried twice a second.
  `OnSlotMoved` stays bound as a second route, ignored for 0.5 s after a native move. Every step logs (`Station UI:`
  grid bound / double click / drag released / move sent, and the server's moved counts).
- **Throughput and trip times** (left column + `/ct info`, tested in game, single player, 0.2.0). Every 5 s a Request station picks the
  supplier its pod would use (nearest Supply holding the item, else the nearest Supply) and, when that route changes,
  simulates the round trip once with the pod's own motion model (`ACargoPod::EstimateTravelSeconds`: acceleration,
  braking to stop, bend limits, 0.1 s steps; no other pods) plus 4 dock moves and two rests (transfers are instant since 2026-11-23, a rest at each end since 2026-11-28). Shown: stock/target,
  pod state with speed, "Trip m:ss" (pod home) or "Back in m:ss" (pod out, from the trip start), and items/min:
  measured over the last 5 completed trips (items delivered / trip time) once there is one, else "~X/min est."
  (one pod load = stack size x PodCapacityStacks per round trip). Supply stations show items/min sent to pods over
  the last 5 minutes. Values are single line with ellipsis and the full text as tooltip; replicated at 1 Hz.
- **Standby switch:** drawn through the widget's own `SetStandbyButtonBrush(productionIsPaused)` with paused = Off
  mode, set on open and on every mode change (setting the texture by hand had resized the rocker off-centre).
- **Player inventory beside the station** (like a storage container; tested in game, single player, 0.2.0). How a
  vanilla move works, from the cooked Blueprint signatures (dumped with `UCargoTubeDevLibrary`, see below):
  each `Widget_InventorySlot` raises `OnMoveStack(Sender)` (quick transfer) and handles `OnDrop` /
  `DropOntoInventorySlot`; its `Widget_Inventory` re-broadcasts `OnSlotMoved(Widget_InventorySlot_C* SourceInventorySlot)`;
  `Widget_Window_DarkMode` and `Widget_PlayerInventoryAddon` relay (`OnStackMoved`, `SlotStackMoveEvent`), and
  `Widget_UseableBase`'s graph finally calls `BP_RemoteCallObject.Server_MoveItem(Source, Destination,
  sourceIdx, destinationIdx)`. The slot widgets never move items themselves (no RCO reference in them).
  This window: sets the window's `mCanShowInventory` / `mCreateInventoryAddonOnConstruction` (Widget_Storage's
  values) and calls `SetInventoryVisibility(true)`; binds `OnSlotMoved` on its own grid and on the addon's grid,
  reads the slot's `mSlotIdx` and moves "to the other inventory" with `UCargoTubeRemoteCallObject::RequestMoveStack`
  (server: station within 50 m, only station <-> that player's own inventory, `AddStack` with partial add, then
  `RemoveFromIndex` for what fit). `NativeOnDrop` also handles a slot dragged from one grid and released over the
  other grid's panel. Rules: taking out always works; putting in follows the station's slot filter (Supply:
  anything; Request: only the requested item), which `AddStack` enforces.
  Not known until tested: whether a drag released exactly onto a slot of the other grid reaches us (the target
  slot handles that drop itself and its graph may expect `Widget_UseableBase`); quick transfer and drops onto the
  panel should work.
- **Station inventory replication:** `SetIsReplicated(true)` on the station inventory (server, BeginPlay). FG's
  conditional inventory replication treats an inventory with no relevancy owner as relevant to every connection
  (read from the 1.2 DLL, `UFGInventoryComponent::IsPropertyRelevantForConnection`).
- **Dev library:** `UCargoTubeDevLibrary` (BlueprintCallable, for the headless scripts) lists a class's functions with
  their parameter types; Python cannot. Used to read the vanilla drag/drop signatures above.
- **Contract check.** `Scripts/check_station_ui.ps1` checks every path, variable, function, event and inner widget
  used against the SML project (creates no assets). Rerun after a game or SML update.
- **Server path.** Changes go through `UCargoTubeRemoteCallObject` (`RequestConfigure`, `RequestSort`): direct on the
  host, else a Server RPC on the player's RCO (registered by the root `UCargoTubeGameInstanceModule`; refuses players
  more than 50 m away). Changes show at once and roll back with a message if they cannot be sent.
- **Status for clients.** The station replicates tube link, pod state, cargo, pod speed and port state, with
  `FlushNetDormancy` on change. Untested on a client, including whether the station inventory's contents replicate.
- Close on E (keys mapped to `IA_Use`, fallback E) and Esc are native code.

## Pioneer transport (2026-11-30; builds, NOT tested in game yet)

User ask: a second tab in the station window, like the train menu's map and station list; pick a station and a pod
carries the pioneer there.

- **Tab.** `Widget_Window_DarkMode` gets two `mTabs` entries ("Cargo Tube Station", "Pioneer Transport", icon
  `Map_Icon`), but that alone draws ONE full-width title tab (seen in game twice, live header dump 2026-11-30): the
  window's `Widget_TabsContainer` only lays out several buttons when it is linked to a `Widget_SlidingTabs` page set,
  and re-running `InitTabs` just rebuilds the single button. So `BuildHeaderTabs` collapses that button and adds two
  vanilla `Widget_SlidingTabs_Button`s (240x36 each) to the container's `mContainer` canvas, with `SetTitle`, `SetIcon`,
  `SetActive` and clicks on their inner `mButton`. Clicks arrive on `OnTabButtonClicked(int32 ButtonIndex)` (signature read from the SML project with
  `UCargoTubeDevLibrary`; checked again at runtime before binding). Second route: the window's `GetActiveTabIndex` is
  polled every frame and only changes are acted on. The two pages share the body in an overlay: `mCanvas` (station)
  and `UCargoTubeTravelPanel`. The player inventory beside the window is hidden on the transport tab.
- **Map.** The game's own `Widget_Map`, embedded as the locomotive menu does, built the first time the tab opens. Panning
  uses its input actions via `ListenForInputActions(this window)`. If a drag does not move the map picture, the panel
  pans `mMapScrollContainer`'s render translation itself (logged once). Zoom: the map's own wheel handling, plus a
  slider calling `ZoomMap(double)` between `mMinZoom` and `mMaxZoom`. Opening the tab zooms to 35 % of the range and
  calls `ScrollToWorldPosition(station)`.
- **Overlay** (`UCargoTubeMapOverlay`, an SLeafWidget, hit-test invisible). It is not inside the map's zoom/pan tree.
  Each frame it projects normalized positions (`UFGMapFunctionLibrary::GetNormalizedPosition`) through the `mMap`
  image's cached geometry, so lines stay thin, icons stay one size and text stays sharp. It draws tubes (dark casing,
  warm line, sampled every 15 m, rebuilt every 5 s), junctions, pods on the tubes (passenger pods in cyan) and station
  markers (vanilla `MapCompass_StaticActor_*` pieces plus the station icon). "You are here" has a white pulsing ring.
  The selected destination is orange, with its route glowing and light pulses running along it. Without a map image
  it draws its own backdrop and fits the network into the box. Clicks: the window's input preprocessor forwards
  down/move/up, and a click under 6 px of travel picks the marker within 16 px.
- **List** (left): departing-from card, search, destinations sorted by route length. Route length and ride time
  (`EstimateTravelSeconds` + 2 dock moves + boarding) need the tube links, so only single player and the host have
  them. Clients see the straight-line distance. Unreachable stations are greyed and sorted last.
- **Renaming** (2026-12-02; builds, not tested in game). The "This station" card's name and the picked station's name
  in the bottom bar are `UEditableText` fields; Enter or clicking away renames, Esc reverts, empty keeps the old name.
  This station goes through `RequestSetName`. Any other station goes by directory Id through `RequestRenameStation` /
  `Server_RenameStation`, which needs the player in reach of the window's station, not the renamed one, since a client
  has no actor for a far station. Optimistic: the new name shows at once in the list, map and bottom bar
  (`mPendingNames`). It is dropped when the directory shows it, and rolled back with an error after 8 s if it never does.
- **Trip** (server, `ACargoPod::StartPassengerTrip`, `CargoPodPassenger.cpp`). Checks: in reach (50 m), alive, not
  driving or already riding, both stations on tubes, origin powered, a route exists. A pod of the origin's
  `mPodClass` spawns in the origin's dock with `mPassengerTrip` set. It runs `TickPassenger` instead of the cargo
  logic, but uses the cargo pod's motion, lanes, following, junction booking, dock moves, sounds and client smoothing.
  States, appended: `PassengerBoarding` (0.9 s, the camera blends out), Undocking, `PassengerRide`, Docking,
  `PassengerArrived` (2 s, then the pod is destroyed). **Passenger pods never claim docks**, so a parked cargo pod
  cannot hold a pioneer in the tube; the two may overlap in a dock for a moment.
- **Overtaking** (2026-12-02; builds, NOT tested in game). At 2x speed a pioneer pod used to end up stuck behind any
  cruising cargo pod, since both cruise in the bottom tier. A middle lane for pioneers was considered and dropped: the
  divider sits on the axis, three 4.27 m pods do not fit across the tube at tier height, one lane would carry both
  directions head on, and docking from the middle crosses the cargo lane. Instead a pioneer pod passes in the other tier
  of its own lane (`ACargoPod::UpdateOvertake`, pioneer pods only, tubes only). It switches when a pod slower than the
  speed it wants (cruise and stop limits) is within the distance it would need to brake to that pod's speed, plus the
  following gap, the 15 m switch and `PodOvertakeMarginCm` (20 m), and the other tier is clear beside and behind it and
  gets it further. Behind counts a closing pod's braking distance (another pioneer). It goes back to the speed rule's
  tier once that tier is clear beside and behind and nothing slow is close ahead in it. It never reconsiders mid-switch.
  `mBottomTier` stays the speed rule's tier (junction booking reads it as "unsteady"); `mOvertakeTier` overrides what is
  drawn. Through a junction the decision is held.
- **Clear tier before switching** (2026-12-02, all pods; builds, NOT tested in game). A tier switch used to start
  whenever the speed rule said so, so a pod braking for a stop could climb into one passing beside it. Now
  `mTierHeadingBottom` is the tier a pod actually eases towards. It only takes the wanted tier (`mOvertakeTier`, else
  `mBottomTier`) when `ScanTier` finds nothing beside the pod in that tier, nor close enough behind that it would be cut
  off (a closing pod's braking distance included). Otherwise the pod stays put and tries again next tick; following
  still works because it goes by drawn heights. Turning back mid-switch is always allowed, since the pod still fills the
  tier it is leaving. `UpdateOvertake` decides from the heading, not the wanted tier. Not covered: pods on two
  different tubes (the lane index is per tube), and inside junctions, where tiers are not tracked.
- **Seating.** On the server the pioneer is hidden, with collision off and `DisableMovement`, attached to the pod
  (snap location), and `bIgnoreClientMovementErrorChecksAndCorrection` set for the ride. Equipment attached to them is
  hidden too, then shown again. Getting out: detach, `TeleportTo` the exit, `MOVE_Falling`, corrections back on. The exit
  is in front of the outer face, traced to the ground within 6 m below the station floor; otherwise the roof of the
  stack. `mPassenger`, `mPassengerExit` and the yaw replicate. The rider's machine (`UpdateLocalRider`, from OnRep and
  a tick poll) does the same seating locally. It adds a spring arm and camera to the pod: chase view, lag, no roll,
  free look from the control rotation, a speed FOV kick. It also adds `UCargoPassengerHud` (destination, km/h, arrival
  time, progress bar). Getting out turns the view back to the pawn, facing away from the station.
- **Safety:** a timeout (120 s + 4x the ride + docks) ejects at the destination, as do a dismantled destination and a
  route broken mid-ride. If the passenger disappears, the pod is removed. A pod ended with the pioneer aboard steps them
  out in EndPlay. `/ct eject` steps out at once.
- **Server path:** `UCargoTubeRemoteCallObject::RequestPassengerTrip` (direct with authority, else
  `Server_RequestPassengerTrip`; a refusal comes back in chat through `Client_PassengerTripRefused`).
- **Not known until tested:** whether `Widget_Map` pans and zooms embedded this way (it needs its interact window); the
  `Map_Icon` tab icon path; whether the FG camera manager accepts a non-pawn view target (if it doesn't, the ride still
  works, seen from inside the pod); saving mid-ride (pods are not saved, so the pioneer would load at tube height);
  multiplayer client seating and corrections.
- `Scripts/check_station_ui.py` only checks paths in `CargoTubeStationWidget.cpp`. The transport tab's vanilla paths are
  in `CargoTubeTravelPanel.cpp` (`CargoTravelUI`) and `CargoTubeMapOverlay.cpp` (`CargoMapStyle`).
