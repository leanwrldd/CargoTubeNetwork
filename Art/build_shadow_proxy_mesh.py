# Shadow stand-in for the cargo tube, built headlessly in Blender:
#   blender -b --factory-startup --python Art/build_shadow_proxy_mesh.py
# Writes Art/Export/SM_CargoTube_ShadowProxy.fbx: a closed, low-poly solid cylinder along +X, the same
# 1 m piece as SM_CargoTube_Segment, so it tiles and bends along the spline the same way. The tube's lattice
# shell casts a busy striped shadow; the game draws this instead (its material shows only in the shadow pass,
# see create_assets.py make_shadow_only_material and ACargoTubeBuildable::SetupAbstractInstances).
import math
import os
import re

import bpy
import bmesh

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
CONSTANTS = os.path.join(REPO, "Source", "CargoTubeNetwork", "Public", "CargoTubeConstants.h")


def constant(name):
    text = open(CONSTANTS, encoding="utf-8").read()
    m = re.search(rf"\b{name}\s*=\s*([0-9.]+)f?;", text)
    if not m:
        raise RuntimeError(f"{name} not found in {CONSTANTS}")
    return float(m.group(1))


DIAMETER = constant("OuterDiameterCm")
LENGTH = constant("MeshSegmentLengthCm")
RADIUS = DIAMETER / 2.0
SIDES = 16   # a shadow needs no more

bpy.ops.wm.read_factory_settings(use_empty=True)
mesh = bpy.data.meshes.new("SM_CargoTube_ShadowProxy")
obj = bpy.data.objects.new("SM_CargoTube_ShadowProxy", mesh)
bpy.context.collection.objects.link(obj)
bm = bmesh.new()


def ring(x):
    return [bm.verts.new((x, RADIUS * math.cos(2 * math.pi * i / SIDES), RADIUS * math.sin(2 * math.pi * i / SIDES)))
            for i in range(SIDES)]


r0, r1 = ring(0.0), ring(LENGTH)
for k in range(SIDES):
    n = (k + 1) % SIDES
    bm.faces.new((r0[k], r0[n], r1[n], r1[k]))
bm.faces.new(list(reversed(r0)))   # end caps: closed, so it casts from every light angle
bm.faces.new(r1)
bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
bm.to_mesh(mesh)
bm.free()

mesh.materials.append(bpy.data.materials.new("CT_ShadowOnly"))

os.makedirs(os.path.join(HERE, "Export"), exist_ok=True)
out = os.path.join(HERE, "Export", "SM_CargoTube_ShadowProxy.fbx")
bpy.ops.export_scene.fbx(filepath=out, use_selection=False, object_types={"MESH"},
                         global_scale=0.01, apply_unit_scale=True, apply_scale_options="FBX_SCALE_NONE",  # modelled in cm, Blender units are m
                         axis_forward="X", axis_up="Z", mesh_smooth_type="FACE", add_leaf_bones=False)
print(f"CTN-BLENDER: wrote {out} diameter={DIAMETER} length={LENGTH} sides={SIDES}")
