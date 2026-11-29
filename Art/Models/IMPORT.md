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
  mirrored. That's expected. Keep the reversed faces: UE keeps the file's winding (tested 2026-11-20 with a
  cube). The inside-out station seen in game that day was a stale import from the retired mirror script.
- **Check the bounds after import** against `manifest.json`. StationBase should be Y -987..405 and the
  segment 0..100 x -798..798 x -798..798. When reimporting over an existing asset, its stored
  `import_uniform_scale` is kept, so delete the asset or reset its import data first.
- Sockets are `SOCKET_*` empties parented to each mesh. UE should import them as static mesh sockets.
- Bevels are already applied. UV0 comes from Smart UV Project, so let UE generate the lightmap UVs.
- No collision is authored. The tube and station already use box collision on the C++ side.
- Triangle counts run from 30k (segment) to 120k (junction). Nanite is fine for everything except the
  glass parts.

## Material slots (shared names across all meshes)

Surface wear (2026-11-23): the build script writes `Textures/T_CT_Grime.png` (R blotches, G vertical rain streaks,
B speckle, tileable). `Scripts/create_assets.py` imports it as `/CargoTubeNetwork/Textures/T_CT_Grime` (linear,
masks) and every slot material except glass and the glows samples it world-space triplanar, 4 m per repeat, so it
needs no UVs and follows bent tubes. Dirt pulls the colour toward a brown-grey and roughens it; the amount is per
slot (`GRIME_AMOUNT`, kept the same in both scripts). The Blender previews use the same recipe.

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
| CT_Fluid | liquid seen through glass (fluid station tanks, fluid pod), no wear |

## Meshes

| Mesh | Origin and use |
|---|---|
| SM_CargoTube_Segment | Drop-in for the greybox spline mesh: 1 m along +X from the tube axis, tiles every segment. Panelled look since 2026-11-30 (light panels top and bottom, side window bands, no dark ring per metre): new `CT_Paint_Light` slot (secondary swatch), slot order changed, ~12k tris, bounds Z -788..797. Reimport and re-run the slot materials. |
| SM_CargoTube_Pod | Pod centre = lane centre (Y = +-372.8, Z = 0 in tube space). Bogies wrap a rail whose top is at Z = -249.2. |
| SM_CargoTube_StationBase | Drop-in for the station greybox: origin on the floor centre, -Y faces the tube. `SOCKET_TubeAttach` (0, -1255, 800) matches `TubeAttachLocal()`. One two-way belt port, `SOCKET_Conveyor0` at (0, 400, 100), and a power connector above it, `SOCKET_PowerConnection` at (0, 400, 300), where `ACargoTubeStation` puts `mPowerConnection` (keep the two in step if either moves). Restyled 2026-11-23 after Refined Power's modular reactor: a capsule body (flat long sides, round ends, wall 55 cm in) inside four free-standing corner columns, ring flanges, two rows of large curved cladding plates (vents, stencil plates) on the service level, orange risers, rounded windows, a porthole, a rounded dock hatch and a slanted glass pod-bay gallery. Everything stays inside the 16 x 8 m footprint except the clamp arms (now on the corner columns), which reach round the tube (down to Y = -1032). Only the +X ladder rails rise above `SOCKET_Stack` (to Z = 1680), where the module's ladder carries on. ~117k triangles. Review renders: `Previews/06b_*`, `06c_*`. |
| SM_CargoTube_StationModule | Stackable top, 8 m, `SOCKET_Stack` at 800, sits on the base's (or the module below's) `SOCKET_Stack`. Same capsule, frame, flanges and roof deck as the base, with a curved glass band showing loader arms, cargo canisters and a feed chute round the shaft. One port housing centred at (0, 400, 135) (moved from x -260 on 2026-11-25), `SOCKET_ConveyorIn1` (two-way in code). The unused +X housing (`SOCKET_ConveyorOut1`) was removed 2026-11-25. Column pads dip 3 cm under its origin into the cap below; corner platform railings on the top module stand 40 cm above its roof. ~99k triangles. Belt ports on both meshes are rounded housings with strip curtains and a belt lip; close-up `Previews/06e_station_port_power.png`, stack `Previews/06d_station_stack.png`. |
| SM_CargoTube_FluidStationBase | Fluid twin of the station base (2026-11-25; in game since the same day as Build_CargoTubeFluidStation, native ACargoTubeFluidStation, see DESIGN.md "Fluid stations"). Same origin, footprint, `SOCKET_TubeAttach`, `SOCKET_Stack` and `SOCKET_PowerConnection`; the belt port is a vanilla-style pipe port, `SOCKET_Pipe0` at (0, 400, 160), and a pump skid replaces the cabinet. Place `SM_CargoTube_StationClamp` with it, as with the belt station. Preview `Previews/10_*`, `10b_*`. |
| SM_CargoTube_FluidStationModule | Fluid twin of the module: same frame and `SOCKET_Stack`, pipe port `SOCKET_PipeIn1` centred at (0, 400, 175), glass tanks of liquid instead of cargo canisters, pumps with hose arms into the shaft. |
| SM_CargoTube_FluidPod | Fluid twin of the pod: same envelope, origin and `SOCKET_LiftHook`; glass sight band round the liquid, pipe couplings instead of cargo hatches. Preview `Previews/11_fluid_pod.png`. |
| SM_CargoTube_SupportBase / Pole / Cradle | Three-part support. Base at the ground (pole starts 80 cm up). Pole is a 100 cm unit: scale Z to (tube centre height - 1093.3 cm). Cradle origin = tube centre. The build thread now owns the support as the tube's start pole with height variations, so use these as the meshes for those parts or ask for a different split. |
| SM_CargoTube_Junction | 4-way, origin at ground centre, connections at +-1600 cm on X and Y at Z 1200 (`SOCKET_Tube0..3`). No buildable yet. |
| SM_CargoTube_Turnaround | One connection at (-1600, 0, 1200). No buildable yet. |
