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
- Before the first click the 2 m preview stub is forced straight and level, so rotating it cannot
  twist the 16 m mesh. 0.5 x 1 m segment = 0.5 m minimum length, well under the stub.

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
  SM_CargoTubeSupport_<height>. StationModule, Junction, Turnaround are imported but not used yet.
- Supports: Art/build_support_meshes.py assembles base + pole + cradle per height. The cradle hangs
  10.1 m below the tube centre, so heights are 12 / 20 / 28 / 36 / 44 m (base to tube centre).
- Collision: 1 m x 16 m x 16 m box per segment, footprint box on the station, pole column on supports.
