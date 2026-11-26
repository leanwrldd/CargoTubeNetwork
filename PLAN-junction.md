# Plan: Cargo Tube Junction (next feature)

For: a Sonnet agent on medium effort. Written 2026-11-19 after an in-game test pass.
Repo: `C:\SF\Mods\CargoTubeNetwork` (junctioned into `C:\SF\SML\Mods\GameFeatures\CargoTubeNetwork`).
Read `C:\SF\CLAUDE.md`, this repo's `README.md` and `DESIGN.md`, and load the `satisfactory-mod` skill first.

## Why this feature

Today a tube end connects to exactly one other tube end, so every network is a single line. Routing
(`CargoTubeRouting::FindPath`) is already a Dijkstra over tube ends, the junction mesh is already imported
(`Content/Mesh/SM_CargoTube_Junction`, from `Art/Models/Export`), and DESIGN.md names junctions as the next
building block. A junction turns lines into networks without touching stations or pods much.

## Scope (v1)

In:
- New buildable **Cargo Tube Junction**: a fixed node with 4 tube ports (N/E/S/W, one per side, at tube
  centre height), placed like a factory building on the 8 m grid. Tubes snap to its ports with the existing
  tube hologram.
- Routing through junctions: any port to any other port.
- Pods ride through a junction along a straight line (port to centre to port).
- **One pod inside a junction at a time** (simple reservation). A pod that finds it taken waits at the entry.
- Build menu entry in the Cargo Tubes subcategory, unlocked with the tube, cost below.

Out (later): turnaround variant, signals, per-path reservations (two pods crossing on non-conflicting paths),
station UI, pod persistence, junction ports at other heights.

## Ground rules (traps already hit in this repo)

- **Do not subclass `AFGBuildableFactory` or anything under it** (storage, reservoir, junction, pump...). Game
  1.2 CL 520140 made `AFGBuildableFactory` 16 bytes bigger than the SML 3.12.0 headers, so a subclass corrupts
  memory. Verified again 2026-11-19 with `scripts/sizes.py` (game 1984 vs SML 1968). Subclass `AFGBuildable`,
  as `ACargoTubeStation` does. `AFGBuildable` and `AFGBuildablePipeBase` sizes match.
- Junction ports must be `UCargoTubeConnectionComponent` (so `IsAllowedPartner` accepts tube ends) and must
  never link to fluid pipes or hypertubes.
- Every size comes from `Public/CargoTubeConstants.h`. Add new constants there, not magic numbers.
- Assets are made headlessly by `Scripts/create_assets.py` (run via `Scripts/create_assets.ps1`). Add the
  junction there, following the station block (`# === Step 3 ...`). Never hand-edit `.uasset` files.
- No native hooks are needed. If you add one, wrap it in `#if !WITH_EDITOR`.
- After C++ changes, rebuild the editor target before running the asset script (the script loads the editor
  DLL): `C:\SF\scripts\build-editor.ps1`. Then `C:\SF\scripts\alpakit-dev.bat -Mod CargoTubeNetwork` in a
  visible window (see the user's memory notes: launch it, don't poll it).
- Commits: author as the user's git identity (leanwrldd), no Co-Authored-By lines.

## Steps

### 1. Constants (`Public/CargoTubeConstants.h`)

- `JunctionSizeCm = OuterDiameterCm * 1.5f` (24 m cube footprint, a multiple of the 8 m grid). Check this
  against `Art/Models/Export/manifest.json` for `SM_CargoTube_Junction` (bounds, port sockets) and use the
  manifest numbers if they differ. The art thread placed junction ports "16 m out" with `TUBE_Z` 12 m.
- `JunctionPortOffsetCm` (centre to each port face) and `JunctionPortHeightCm` (floor to tube centre) from
  the same manifest.

### 2. `ACargoTubeJunction` (new `Public/CargoTubeJunction.h`, `Private/CargoTubeJunction.cpp`)

- `UCLASS() class ACargoTubeJunction : public AFGBuildable`.
- 4 `UCargoTubeConnectionComponent` created in the constructor (`Port0..Port3`), placed at
  `(+-JunctionPortOffsetCm, 0, JunctionPortHeightCm)` and `(0, +-JunctionPortOffsetCm, ...)`, each facing
  outward (the connection's forward vector points away from the junction). Look at how
  `ACargoTubeBuildable`'s constructor sets mobility and attachment, and copy that.
- API:
  - `int32 GetPortCount() const` (4), `UCargoTubeConnectionComponent* GetPort(int32)`.
  - `ACargoTubeBuildable* GetTubeAtPort(int32 port, int32& out_tubeEnd) const`.
  - `FVector GetPortWorldLocation(int32 port) const`, `FVector GetCentreWorldLocation() const`.
  - Reservation: `bool TryReserve(AActor* pod)`, `void Release(AActor* pod)`,
    `bool IsReservedBy(const AActor* pod) const`. Store a `TWeakObjectPtr<AActor> mReservedBy` (server only,
    not saved; a stale weak pointer counts as free).
- Clearance: one box for the footprint. Copy the station's `m_clearance_data` approach in `create_assets.py`.

### 3. Tubes see junctions (`CargoTubeBuildable`)

`ACargoTubeBuildable::GetNeighbour` returns only another tube. Add, next to it:

```cpp
/** What is connected at this end: another tube, a junction port, or nothing. */
struct FCargoTubeEndLink { ACargoTubeBuildable* Tube = nullptr; int32 TubeEnd = -1; ACargoTubeJunction* Junction = nullptr; int32 Port = -1; };
FCargoTubeEndLink GetEndLink(int32 end) const;
```

Keep `GetNeighbour` working (it is used by routing today) or replace its callers.

### 4. Routing (`CargoTubeRouting`)

Extend the leg type so a leg can be a junction crossing:

```cpp
struct FCargoTubeLeg
{
    TWeakObjectPtr<ACargoTubeBuildable> Tube;      // set for a tube leg
    float From = 0.f, To = 0.f;
    TWeakObjectPtr<ACargoTubeJunction> Junction;   // set for a junction leg
    int32 InPort = -1, OutPort = -1;
    bool IsJunction() const { return Junction.IsValid() || InPort >= 0; }
};
```

In `FindPath`, when the far end of a tube leads to a junction port, relax every *other* port of that
junction: cost = `2 * JunctionPortOffsetCm` (port to centre to port), then continue onto the tube at that
port (if any). Keep the existing node key `(tube, end)`; a junction crossing is an edge between two such
nodes. Record the junction and ports on the node so leg reconstruction can emit a junction leg between the
two tube legs. Update the header comment that says "no junction buildables exist yet".

Write the expected legs for these cases into a comment and check them by reading the log (step 7):
1. Station A and B on the same tube (no junction): unchanged behaviour.
2. A on tube 1, B on tube 2, tubes 1 and 2 on opposite ports of one junction: 3 legs.
3. Same, but 90 degree ports.
4. Two junctions in a row.

### 5. Pods (`CargoPod`)

- `PlaceAt` / `TickTravel` handle junction legs: distance runs from 0 to `2 * JunctionPortOffsetCm`; first
  half lerps from the in-port to the centre, second half from the centre to the out-port. Facing = travel
  direction. Lane offset as on tubes (right-hand side of travel).
- **Reservation**: before starting a junction leg, call `TryReserve(this)`. If it fails, stay at the end of the
  previous tube leg and retry next tick (no state change, no log spam: log once per wait). Call `Release`
  when the junction leg ends, in `AbortToHome`, and in `EndPlay`/destruction.
- `AbortToHome` already handles a removed tube; handle a removed junction the same way.

### 6. Assets (`Scripts/create_assets.py`)

Following the station block:
- `Build_CargoTubeJunction` (parent `/Script/CargoTubeNetwork.CargoTubeJunction`) with a static mesh
  component using `SM_CargoTube_Junction`, plus box collision for the footprint via the existing
  `add_box_collision` helper.
- Hologram: plain `FGFactoryHologram` is fine for v1 (grid placement, rotation).
- `Desc_CargoTubeJunction` (subcategory `SC_CargoTubes`, like the other descriptors), `Recipe_CargoTubeJunction`.
- Cost (proposal, flag it to the user as a guess): 4 Electromagnetic Control Rod, 10 Steel Beam, 20 Concrete.
- Add the recipe path to `RecipePaths` in `Private/CargoTubeWorldModule.cpp` so it unlocks with the tube.

### 7. Verify

Compile and package. In game (the user plays; you cannot type `/ct` yourself, see "Testing limits"):
- Log on load: each junction lists its 4 ports and what each links to (add that log, like the tube's
  BeginPlay link log).
- Build: tube into a junction port snaps; a fluid pipe or hypertube does **not** snap to a junction port.
- Routing log for each case in step 4 (`fetching from ... (N m away, K legs)`), with K as expected.
- Two Request stations whose pods both cross one junction: one waits, then goes; no overlap; no deadlock.
- Save, reload: junction links survive (tube BeginPlay logs them).
- Dismantle a junction with a pod inside: the pod aborts home, no crash.

Update DESIGN.md (junction size, ports, reservation rule, cost) and README.md (current state).

## Testing limits worth knowing

- Launching the game straight into a save (`steam.exe -applaunch 526870 -ExecCmds="open .../Persistent_Level?listen?skiponboarding?loadgame=<save>"`)
  spawns a NEW empty player at the map start, not the user's character.
- SmartMCP can build through the real hologram (`smartmcp_build`, paid from inventory/Depot) and trace
  collision (`world/trace`), but with **Assistant mode** on (the user's setting, leave it alone) it refuses
  teleport and camera moves, and it cannot type chat, so `/ct` station setup needs the user.
- The Develop save currently **crashes on load with AdvancedFluidBuffer installed** (see the 2026-11-19 entry
  in DESIGN.md or the session notes). Move `FactoryGame\Mods\GameFeatures\AdvancedFluidBuffer` aside while
  testing CargoTube on that save, and put it back afterwards. Back up the save first.
