# Greybox cargo tube segment, built headlessly in Blender:
#   blender -b --factory-startup --python Art/build_tube_mesh.py
# Writes Art/Export/SM_CargoTube_Segment.fbx: a hollow tube along +X with a vertical divider
# splitting it into two lanes. Sizes come from Source/.../CargoTubeConstants.h, so the C++ and the
# mesh cannot drift apart. Modelled in centimetres; create_assets.py checks the imported bounds.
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
R_OUT = DIAMETER / 2.0
WALL = max(10.0, DIAMETER * 0.035)
R_IN = R_OUT - WALL
DIVIDER = max(6.0, DIAMETER * 0.015)   # full thickness of the lane divider
SIDES = 40

bpy.ops.wm.read_factory_settings(use_empty=True)
mesh = bpy.data.meshes.new("SM_CargoTube_Segment")
obj = bpy.data.objects.new("SM_CargoTube_Segment", mesh)
bpy.context.collection.objects.link(obj)
bm = bmesh.new()


def ring(radius, x):
    return [bm.verts.new((x, radius * math.cos(2 * math.pi * i / SIDES), radius * math.sin(2 * math.pi * i / SIDES)))
            for i in range(SIDES)]


o0, o1 = ring(R_OUT, 0.0), ring(R_OUT, LENGTH)
i0, i1 = ring(R_IN, 0.0), ring(R_IN, LENGTH)
smooth = []
for k in range(SIDES):
    n = (k + 1) % SIDES
    smooth.append(bm.faces.new((o0[k], o0[n], o1[n], o1[k])))   # outer wall, facing out
    smooth.append(bm.faces.new((i0[k], i1[k], i1[n], i0[n])))   # inner wall, facing in
    bm.faces.new((o0[k], i0[k], i0[n], o0[n]))                  # end caps (rings)
    bm.faces.new((o1[k], o1[n], i1[n], i1[k]))
for f in smooth:
    f.smooth = True

# Lane divider: a vertical plate on the tube axis, inner wall to inner wall.
h = R_IN - 1.0
t = DIVIDER / 2.0
c = [bm.verts.new(v) for v in [
    (0, -t, -h), (LENGTH, -t, -h), (LENGTH, t, -h), (0, t, -h),
    (0, -t, h), (LENGTH, -t, h), (LENGTH, t, h), (0, t, h)]]
for quad in [(0, 1, 5, 4), (2, 3, 7, 6), (3, 0, 4, 7), (1, 2, 6, 5), (4, 5, 6, 7), (3, 2, 1, 0)]:
    bm.faces.new([c[i] for i in quad])

bmesh.ops.recalc_face_normals(bm, faces=[f for f in bm.faces if not f.smooth])
bm.to_mesh(mesh)
bm.free()

mat = bpy.data.materials.new("M_CargoTube_Greybox")
mesh.materials.append(mat)

os.makedirs(os.path.join(HERE, "Export"), exist_ok=True)
out = os.path.join(HERE, "Export", "SM_CargoTube_Segment.fbx")
bpy.ops.export_scene.fbx(filepath=out, use_selection=False, object_types={"MESH"},
                         global_scale=0.01, apply_unit_scale=True, apply_scale_options="FBX_SCALE_NONE",  # modelled in cm, Blender units are m
                         axis_forward="X", axis_up="Z", mesh_smooth_type="FACE", add_leaf_bones=False)
print(f"CTN-BLENDER: wrote {out} diameter={DIAMETER} length={LENGTH} wall={WALL:.1f}")
