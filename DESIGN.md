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
- Working CargoTube size: **about 6 m outer diameter (3 m radius)**, clearance half-extent 300 cm.
  Fits inside one 8 m foundation width with room for supports, and leaves space for two lanes.
- Implication: vanilla hypertube meshes, supports and attachments cannot be reused as is; the
  tube needs its own spline mesh, supports and clearance data.

## Costs

- **Cargo Tube Station**: 2 Motor, 5 Electromagnetic Control Rod, 10 Rubber, 10 Modular Frame
  (regular, not Heavy). User decision, 2026-11-18. Set in `Scripts/create_assets.py` (`STATION_COST`).
- **Cargo Tube**: placeholder, 4x the Hypertube's recipe per piece (`COST_MULTIPLIER`).

## Build menu

- All CargoTube buildables live in their own subcategory, **Cargo Tubes**, under Transport, right
  after Hypertubes (`SC_CargoTubes`, a child of the vanilla `SC_HyperTubes`, so it borrows its icon
  for now). New buildables' descriptors should use it too.

## Placement notes

- The tube mesh segment is 1 m long, like vanilla pipes and hypertubes. The pipe hologram rejects
  pieces shorter than half the segment ("Pipe is too short!"), and its pre-click stub is only 2 m.
- Bend radii: routing 1 diameter (6 m), minimum 1 radius (3 m), so the mesh does not pinch.
