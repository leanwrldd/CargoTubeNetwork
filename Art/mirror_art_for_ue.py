# RETIRED 2026-11-18: since art commit c8fb739 the art thread mirrors Y in its own export, so running
# this on the current Art/Models/Export files would flip them back. Kept for reference; it refuses to run
# unless CTN_FORCE_MIRROR=1 is set.
import os as _os
import sys as _sys
if _os.environ.get("CTN_FORCE_MIRROR") != "1":
    print("CTN-MIRROR: retired (art export is pre-mirrored since c8fb739); set CTN_FORCE_MIRROR=1 to run anyway")
    _sys.exit(0)

# Re-exports the art thread's FBXs (Art/Models/Export, read-only here) for UE, mirrored on Y:
#   blender -b --factory-startup --python Art/mirror_art_for_ue.py
# The art script models in UE axes (+Y = UE right) inside Blender's right-handed space, and UE's FBX
# importer flips one axis, so asymmetric meshes (the station, which hangs off the -Y side) imported
# mirrored on Y (seen 2026-11-18: StationBase Y -405..987 instead of -987..405). UE's import options
# only allow a uniform scale, so the mirror is undone here. Output: Art/Export/Art_<name>.fbx, in cm,
# with the same export settings as the greybox scripts; SOCKET_ empties are mirrored with the mesh.
import json
import os

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
MODELS = os.path.join(HERE, "Models", "Export")
OUT = os.path.join(HERE, "Export")
MANIFEST = json.load(open(os.path.join(MODELS, "manifest.json"), encoding="utf-8"))["meshes"]
NAMES = ["SM_CargoTube_Segment", "SM_CargoTube_Pod", "SM_CargoTube_StationBase", "SM_CargoTube_StationModule",
         "SM_CargoTube_Junction", "SM_CargoTube_Turnaround"]

for name in NAMES:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=os.path.join(MODELS, f"{name}.fbx"))
    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    sockets = [o for o in bpy.data.objects if o.type == "EMPTY" and o.name.startswith("SOCKET_")]
    socket_world = {s.name: s.matrix_world.translation.copy() for s in sockets}
    for o in [o for o in bpy.data.objects if o not in meshes and o not in sockets]:
        bpy.data.objects.remove(o)
    # One mesh object with transforms applied.
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    mesh = bpy.context.view_layer.objects.active
    for s in sockets:   # unparent so the mesh's transforms can be applied on its own
        s.parent = None
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    # Scale to cm (checked against the manifest's X size) and mirror Y.
    want = MANIFEST[name]
    xs = [v.co.x for v in mesh.data.vertices]
    k = (want["bounds_max_cm"][0] - want["bounds_min_cm"][0]) / max(max(xs) - min(xs), 1e-6)
    mesh.scale = (k, -k, k)
    bpy.ops.object.transform_apply(scale=True)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.flip_normals()   # a negative scale turns the faces inside out
    bpy.ops.object.mode_set(mode="OBJECT")
    for s in sockets:
        p = socket_world[s.name]
        s.matrix_world.translation = (p.x * k, -p.y * k, p.z * k)
        s.rotation_euler = (0, 0, 0)
        s.scale = (1, 1, 1)
        s.parent = mesh
        s.matrix_parent_inverse = mesh.matrix_world.inverted()
    mesh.name = name
    ys = [v.co.y for v in mesh.data.vertices]
    bpy.ops.object.select_all(action="SELECT")
    path = os.path.join(OUT, f"Art_{name}.fbx")
    bpy.ops.export_scene.fbx(filepath=path, use_selection=True, object_types={"MESH", "EMPTY"}, global_scale=0.01,
                             apply_unit_scale=True, apply_scale_options="FBX_SCALE_NONE",
                             axis_forward="X", axis_up="Z", mesh_smooth_type="FACE", add_leaf_bones=False)
    print(f"CTN-MIRROR: {name}: scale x{k:.4g}, Blender y {min(ys):.0f}..{max(ys):.0f}, {len(sockets)} sockets -> {path}")
