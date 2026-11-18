# Importing the CargoTube models

latif approved using these as the current art on 2026-11-18. They will change later, so keep the
import scripted and re-runnable.

Source: `Art/Models/build_cargotube_models.py` (headless Blender 5.2). It reads the sizes from
`CargoTubeConstants.h`, so rerun it after any constant change. Exact bounds, material slots and
sockets for every mesh are in `Export/manifest.json` (cm, UE axes).

## FBX settings

- Modelled in metres and exported with `global_scale=1.0, apply_unit_scale=True,
  apply_scale_options=FBX_SCALE_NONE, axis_forward=X, axis_up=Z`. That writes the same file as the
  greybox script (cm values x 0.01), so import with `import_uniform_scale = 1`.
- **The files are pre-mirrored on Y for UE** (since 2026-11-18). UE's FBX importer flipped Y on the
  earlier export (StationBase landed at Y -405..987). The exporter now writes a Y-mirrored copy with
  faces reversed and sockets mirrored, so the UE import comes out in the coordinates `manifest.json`
  lists. That makes `Art/mirror_art_for_ue.py` unnecessary. Reopened in Blender, these FBXs look
  mirrored. That's expected.
- **Check the bounds after import** against `manifest.json`. StationBase should be Y -987..405 and the
  segment 0..100 x -798..798 x -798..798. When reimporting over an existing asset, its stored
  `import_uniform_scale` is kept, so delete the asset or reset its import data first.
- Sockets are `SOCKET_*` empties parented to each mesh. UE should import them as static mesh sockets.
- Bevels are already applied. UV0 comes from Smart UV Project, so let UE generate the lightmap UVs.
- No collision is authored. The tube and station already use box collision on the C++ side.
- Triangle counts run from 30k (segment) to 120k (junction). Nanite is fine for everything except the
  glass parts.

## Material slots (shared names across all meshes)

| Slot | Look |
|---|---|
| CT_Paint_Orange | FICSIT orange paint (good primary colour slot) |
| CT_Paint_Light | light grey paint (secondary slot) |
| CT_Steel | bare metal |
| CT_Steel_Dark | dark painted steel |
| CT_Concrete | concrete |
| CT_Rubber | black rubber |
| CT_Hazard | yellow hazard paint |
| CT_Glass | clear glass, translucent |
| CT_Emissive | light-blue glow (lamps, lane lights) |

## Meshes

| Mesh | Origin and use |
|---|---|
| SM_CargoTube_Segment | Drop-in for the greybox spline mesh: 1 m along +X from the tube axis, tiles every segment. |
| SM_CargoTube_Pod | Pod centre = lane centre (Y = +-372.8, Z = 0 in tube space). Bogies wrap a rail whose top is at Z = -249.2. |
| SM_CargoTube_StationBase | Drop-in for the station greybox: origin on the floor centre, -Y faces the tube. `SOCKET_TubeAttach` (0, -1210, 800) matches `TubeAttachLocal()`. The conveyor port housings sit at the Blueprint's Input0/Output0 (-200/200, 400, 100). Its clamp arms reach past the footprint, round the tube (down to Y = -987), outside the tube radius. |
| SM_CargoTube_StationModule | Optional stackable top (8 m, `SOCKET_Stack` at the base's 1600). The code has no module yet. It has its own port housings at (-260/260, 400, 135). |
| SM_CargoTube_SupportBase / Pole / Cradle | Three-part support. Base at the ground (pole starts 80 cm up). Pole is a 100 cm unit: scale Z to (tube centre height - 1093.3 cm). Cradle origin = tube centre. The build thread now owns the support as the tube's start pole with height variations, so use these as the meshes for those parts or ask for a different split. |
| SM_CargoTube_Junction | 4-way, origin at ground centre, connections at +-1600 cm on X and Y at Z 1200 (`SOCKET_Tube0..3`). No buildable yet. |
| SM_CargoTube_Turnaround | One connection at (-1600, 0, 1200). No buildable yet. |
