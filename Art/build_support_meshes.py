# Assembles one Cargo Tube Support mesh per pole height from the art thread's pieces
# (Art/Models/Export: SupportBase + SupportPole scaled in Z + SupportCradle), headlessly in Blender:
#   blender -b --factory-startup --python Art/build_support_meshes.py
# Writes Art/Export/SM_CargoTubeSupport_<height>.fbx (origin = pole base on the ground, tube centre at
# +height), replacing the greybox columns. Heights come from CargoTubeConstants.h, layout numbers
# from Art/Models/Export/manifest.json. Does not modify anything under Art/Models.
import json
import os
import re

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
MODELS = os.path.join(HERE, "Models", "Export")
OUT = os.path.join(HERE, "Export")
TEXT = open(os.path.join(REPO, "Source", "CargoTubeNetwork", "Public", "CargoTubeConstants.h"), encoding="utf-8").read()
MANIFEST = json.load(open(os.path.join(MODELS, "manifest.json"), encoding="utf-8"))["meshes"]


def constant(name):
    expr = re.search(r"\b" + name + r"\s*=\s*([^;]+);", TEXT).group(1)
    expr = re.sub(r"(\d+\.?\d*)f\b", r"\1", expr)
    return float(eval(re.sub(r"[A-Za-z_]\w*", lambda m: repr(constant(m.group(0))), expr)))


HEIGHTS = [constant("SupportMinHeightCm") + i * constant("SupportHeightStepCm")
           for i in range(int(constant("SupportVariationCount")))]
BASE_TOP = MANIFEST["SM_CargoTube_SupportBase"]["sockets"]["SOCKET_PoleBase"]["location_cm"][2]     # 80
CRADLE_POLE_TOP = MANIFEST["SM_CargoTube_SupportCradle"]["sockets"]["SOCKET_PoleTop"]["location_cm"][2]  # -1013.3
POLE_UNIT = MANIFEST["SM_CargoTube_SupportPole"]["bounds_max_cm"][2]                                    # 100


def import_piece(name):
    """Imports an art FBX and rescales it so 1 Blender unit = 1 cm, checked against the manifest bounds."""
    before = set(bpy.data.objects)
    bpy.ops.import_scene.fbx(filepath=os.path.join(MODELS, f"{name}.fbx"))
    objs = [o for o in bpy.data.objects if o not in before and o.type == "MESH"]
    for o in [o for o in bpy.data.objects if o not in before and o.type != "MESH"]:
        bpy.data.objects.remove(o)
    bpy.ops.object.select_all(action="DESELECT")
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    if len(objs) > 1:
        bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    want = MANIFEST[name]
    want_x = want["bounds_max_cm"][0] - want["bounds_min_cm"][0]
    xs = [v.co.x for v in obj.data.vertices]
    k = want_x / max(max(xs) - min(xs), 1e-6)
    obj.scale = (k, k, k)
    bpy.ops.object.transform_apply(scale=True)
    ys = [v.co.y for v in obj.data.vertices]
    zs = [v.co.z for v in obj.data.vertices]
    print(f"CTN-SUPPORT: {name} scale x{k:.4g}, y {min(ys):.1f}..{max(ys):.1f} (manifest {want['bounds_min_cm'][1]}..{want['bounds_max_cm'][1]}), "
          f"z {min(zs):.1f}..{max(zs):.1f} (manifest {want['bounds_min_cm'][2]}..{want['bounds_max_cm'][2]})")
    return obj


os.makedirs(OUT, exist_ok=True)
for h in HEIGHTS:
    pole_len = h + CRADLE_POLE_TOP - BASE_TOP   # pole runs from the base top to the cradle's pole socket
    if pole_len <= 0:
        raise RuntimeError(f"height {h} too low for the cradle (needs > {BASE_TOP - CRADLE_POLE_TOP})")
    bpy.ops.wm.read_factory_settings(use_empty=True)
    base = import_piece("SM_CargoTube_SupportBase")
    pole = import_piece("SM_CargoTube_SupportPole")
    cradle = import_piece("SM_CargoTube_SupportCradle")
    pole.scale = (1, 1, pole_len / POLE_UNIT)
    pole.location = (0, 0, BASE_TOP)
    cradle.location = (0, 0, h)   # cradle origin = tube centre
    for o in (pole, cradle):
        bpy.context.view_layer.objects.active = o
        bpy.ops.object.select_all(action="DESELECT")
        o.select_set(True)
        bpy.ops.object.transform_apply(location=True, scale=True)
    bpy.ops.object.select_all(action="DESELECT")
    for o in (base, pole, cradle):
        o.select_set(True)
    bpy.context.view_layer.objects.active = base
    bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    name = f"SM_CargoTubeSupport_{int(round(h))}"
    obj.name = name
    path = os.path.join(OUT, f"{name}.fbx")
    bpy.ops.export_scene.fbx(filepath=path, use_selection=True, object_types={"MESH"}, global_scale=0.01,
                             apply_unit_scale=True, apply_scale_options="FBX_SCALE_NONE",
                             axis_forward="X", axis_up="Z", mesh_smooth_type="FACE", add_leaf_bones=False)
    zs = [v.co.z for v in obj.data.vertices]
    print(f"CTN-SUPPORT: wrote {path}: height {h:.0f}, pole {pole_len:.0f} cm, z {min(zs):.0f}..{max(zs):.0f}, "
          f"{len(obj.data.polygons)} faces, slots {[m.name for m in obj.data.materials]}")
