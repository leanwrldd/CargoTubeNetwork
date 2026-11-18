# Greybox station and pod meshes, built headlessly in Blender:
#   blender -b --factory-startup --python Art/build_greybox_meshes.py
# Placeholders only; the real models are made separately (Art/Models/).
#   SM_CargoTubeStation_Greybox: box, origin on the floor centre. Size = ACargoTubeStation::Footprint().
#   SM_CargoPod_Greybox: capsule along +X, origin at its centre, sized to fit one lane.
# Modelled in cm and exported with global_scale=0.01 (see build_tube_mesh.py).
import math
import os
import re

import bpy
import bmesh

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "Export")

CONSTANTS = os.path.join(os.path.dirname(HERE), "Source", "CargoTubeNetwork", "Public", "CargoTubeConstants.h")
TEXT = open(CONSTANTS, encoding="utf-8").read()


def constant(name):
    """Evaluates `constexpr float Name = <expr>;` from CargoTubeConstants.h (numbers, names, * / + -)."""
    text = open(CONSTANTS, encoding="utf-8").read()
    expr = re.search(r"\b" + name + r"\s*=\s*([^;]+);", text).group(1)
    expr = re.sub(r"(\d+\.?\d*)f\b", r"\1", expr)
    return float(eval(re.sub(r"[A-Za-z_]\w*", lambda m: repr(constant(m.group(0))), expr)))


STATION = (constant("StationLengthCm"), constant("StationDepthCm"), constant("StationHeightCm"))
POD_LENGTH, POD_DIAMETER = constant("PodLengthCm"), constant("PodDiameterCm")
SUPPORT_HEIGHTS = [constant("SupportMinHeightCm") + i * constant("SupportHeightStepCm")
                   for i in range(int(constant("SupportVariationCount")))]
SUPPORT_WIDTH = constant("SupportColumnWidthCm")
print(f"CTN-BLENDER: station {STATION}, pod {POD_LENGTH:.0f} x {POD_DIAMETER:.0f}, supports {SUPPORT_HEIGHTS}")


def export(obj, name):
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    path = os.path.join(OUT, f"{name}.fbx")
    bpy.ops.export_scene.fbx(filepath=path, use_selection=True, object_types={"MESH"}, global_scale=0.01,
                             apply_unit_scale=True, apply_scale_options="FBX_SCALE_NONE",
                             axis_forward="X", axis_up="Z", mesh_smooth_type="FACE", add_leaf_bones=False)
    print(f"CTN-BLENDER: wrote {path}")


def new_object(name):
    mesh = bpy.data.meshes.new(name)
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    mesh.materials.append(bpy.data.materials.new(f"M_{name}"))
    return obj, mesh


bpy.ops.wm.read_factory_settings(use_empty=True)
os.makedirs(OUT, exist_ok=True)

# Station: a plain box standing on its origin.
obj, mesh = new_object("SM_CargoTubeStation_Greybox")
bm = bmesh.new()
bmesh.ops.create_cube(bm, size=1.0)
bmesh.ops.scale(bm, vec=STATION, verts=bm.verts)
bmesh.ops.translate(bm, vec=(0, 0, STATION[2] / 2), verts=bm.verts)
bm.to_mesh(mesh)
bm.free()
export(obj, "SM_CargoTubeStation_Greybox")

# Pod: cylinder with hemispherical-ish caps along +X.
obj, mesh = new_object("SM_CargoPod_Greybox")
bm = bmesh.new()
r = POD_DIAMETER / 2
body = POD_LENGTH - POD_DIAMETER
bmesh.ops.create_uvsphere(bm, u_segments=24, v_segments=12, radius=r)
for v in bm.verts:   # stretch the sphere's middle into a cylinder along X
    v.co.x += math.copysign(body / 2, v.co.x) if abs(v.co.x) > 1e-3 else 0.0
for f in bm.faces:
    f.smooth = True
bm.to_mesh(mesh)
bm.free()
export(obj, "SM_CargoPod_Greybox")

# Support columns: square column standing on its origin, one per pole height (SupportMinHeightCm...).
for h in SUPPORT_HEIGHTS:
    name = f"SM_CargoTubeSupport_{int(round(h))}"
    obj, mesh = new_object(name)
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.scale(bm, vec=(SUPPORT_WIDTH, SUPPORT_WIDTH, h), verts=bm.verts)
    bmesh.ops.translate(bm, vec=(0, 0, h / 2), verts=bm.verts)
    bm.to_mesh(mesh)
    bm.free()
    export(obj, name)
