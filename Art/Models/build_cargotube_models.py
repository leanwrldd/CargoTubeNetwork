# CargoTube Network models, built headlessly in Blender 5.x:
#   blender -b --factory-startup --python Art/Models/build_cargotube_models.py [-- --no-render]
#
# Writes:
#   Art/Models/Export/SM_CargoTube_*.fbx     one static mesh per asset, sockets as SOCKET_* nulls
#   Art/Models/Export/manifest.json          bounds, material slots, sockets (cm, UE axes) per mesh
#   Art/Models/Previews/*.png                review renders (skipped with --no-render)
#   Art/Models/CargoTubeModels.blend         the scene, for inspection
#
# Units: modelled in metres. Exported with global_scale=1.0, apply_unit_scale=True,
# FBX_SCALE_NONE, which writes the same file as the greybox script's "cm values x 0.01" and so should
# import into UE at exact cm with import_uniform_scale = 1. CHECK the imported bounds against
# manifest.json anyway (skill: Blender round-trips hide scale and X-mirror errors).
#
# Conventions (all assets):
#   +X forward, +Z up, origin as listed per asset below.
#   Tube centre height above ground for ground buildings and supports: TUBE_Z (5 m).
#   Tube connections sit on the 8 m grid: 8 m from a building's centre.
#   Lanes: the tube is split by a vertical divider into two lanes, centres at Y = +-LANE_Y.
import json
import math
import os
import re
import sys

import bpy
import bmesh
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
CONSTANTS = os.path.join(REPO, "Source", "CargoTubeNetwork", "Public", "CargoTubeConstants.h")
EXPORT = os.path.join(HERE, "Export")
PREVIEWS = os.path.join(HERE, "Previews")
RENDER = "--no-render" not in sys.argv
SAMPLES = int(os.environ.get("CT_SAMPLES", 96))


def constant(name):
    text = open(CONSTANTS, encoding="utf-8").read()
    m = re.search(rf"\b{name}\s*=\s*([0-9.]+)f?;", text)
    if not m:
        raise RuntimeError(f"{name} not found in {CONSTANTS}")
    return float(m.group(1))


def log(msg):
    print("[ctn]", msg, flush=True)


# ---------------------------------------------------------------- sizes (metres)
R = constant("OuterDiameterCm") / 200.0        # 3.0  outermost radius (clearance)
SEG_L = constant("MeshSegmentLengthCm") / 100.0  # 4.0 spline mesh segment length
R_IN = R - 0.18                                  # 2.82 clear inner radius (inside the ribs)
GLASS_IN, GLASS_OUT = R_IN + 0.04, R_IN + 0.10   # glass shell
LANE_Y = R_IN / 2.0                              # 1.41 lane centre (largest circle in a half disc)
POD_R = 1.2                                      # pod body radius (2.4 m across)
RAIL_TOP = -POD_R - 0.18                         # maglev rail top under each lane
TUBE_Z = 5.0                                     # tube centre above ground for ground buildings
GRID = 8.0                                       # foundation size
SEG = 48                                         # circle resolution

# ---------------------------------------------------------------- materials
MATERIALS = {
    # slot name: (base colour linear, metallic, roughness, extra)
    "CT_Paint_Orange": ((0.80, 0.22, 0.02), 0.0, 0.45, None),
    "CT_Paint_Light":  ((0.62, 0.63, 0.62), 0.0, 0.50, None),
    "CT_Steel":        ((0.55, 0.56, 0.58), 1.0, 0.35, None),
    "CT_Steel_Dark":   ((0.06, 0.065, 0.07), 0.6, 0.55, None),
    "CT_Concrete":     ((0.30, 0.30, 0.29), 0.0, 0.85, None),
    "CT_Rubber":       ((0.02, 0.02, 0.02), 0.0, 0.80, None),
    "CT_Glass":        ((0.80, 0.92, 0.95), 0.0, 0.04, "glass"),
    "CT_Emissive":     ((0.60, 0.90, 1.00), 0.0, 0.30, "emit"),
}


def make_material(name):
    col, metal, rough, extra = MATERIALS[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    bs = nt.nodes.get("Principled BSDF")
    bs.inputs["Base Color"].default_value = (*col, 1)
    bs.inputs["Metallic"].default_value = metal
    bs.inputs["Roughness"].default_value = rough
    out = nt.nodes.get("Material Output")
    if extra == "glass":
        bs.inputs["Transmission Weight"].default_value = 1.0
        bs.inputs["IOR"].default_value = 1.45
        # Let shadow rays through so the tube interior is lit in previews.
        lp = nt.nodes.new("ShaderNodeLightPath")
        tr = nt.nodes.new("ShaderNodeBsdfTransparent")
        mix = nt.nodes.new("ShaderNodeMixShader")
        nt.links.new(lp.outputs["Is Shadow Ray"], mix.inputs[0])
        nt.links.new(bs.outputs[0], mix.inputs[1])
        nt.links.new(tr.outputs[0], mix.inputs[2])
        nt.links.new(mix.outputs[0], out.inputs["Surface"])
    elif extra == "emit":
        bs.inputs["Emission Color"].default_value = (*col, 1)
        bs.inputs["Emission Strength"].default_value = 12.0
    return m


# ---------------------------------------------------------------- mesh builder
def axis_map(axis, u, v, w):
    """Local (u along axis, v/w across) to world."""
    if axis == "X":
        return Vector((u, v, w))
    if axis == "Y":
        return Vector((-v, u, w))
    return Vector((v, w, u))


class Builder:
    def __init__(self, name):
        self.name = name
        self.bm = bmesh.new()
        self.mats = []
        self.sockets = []  # (name, location, yaw degrees)

    def _mi(self, mat):
        if mat not in self.mats:
            self.mats.append(mat)
        return self.mats.index(mat)

    def _finish(self, faces, mat, smooth_sides=()):
        idx = self._mi(mat)
        for f in faces:
            f.material_index = idx
            f.smooth = False
        for f in smooth_sides:
            f.smooth = True
        bmesh.ops.recalc_face_normals(self.bm, faces=faces)

    def prism(self, axis, profile, u0, u1, mat, center=(0, 0, 0), nlen=1, smooth=False):
        """Closed polygon `profile` [(v, w)...] extruded along `axis` from u0 to u1 in nlen sections."""
        bm, c = self.bm, Vector(center)
        rings = []
        for i in range(nlen + 1):
            u = u0 + (u1 - u0) * i / nlen
            rings.append([bm.verts.new(c + axis_map(axis, u, v, w)) for v, w in profile])
        n = len(profile)
        sides = []
        for i in range(nlen):
            a, b = rings[i], rings[i + 1]
            for k in range(n):
                j = (k + 1) % n
                sides.append(bm.faces.new((a[k], a[j], b[j], b[k])))
        caps = [bm.faces.new(rings[0]), bm.faces.new(list(reversed(rings[-1])))]
        self._finish(sides + caps, mat, sides if smooth else ())

    def box(self, mn, mx, mat, nx=1):
        """Axis-aligned box from corner mn to corner mx, subdivided nx times along X."""
        (x0, y0, z0), (x1, y1, z1) = mn, mx
        prof = [(y0, z0), (y1, z0), (y1, z1), (y0, z1)]
        self.prism("X", prof, x0, x1, mat, nlen=nx)

    def cyl(self, axis, r, u0, u1, mat, center=(0, 0, 0), seg=SEG, rot=0.0, nlen=1, smooth=True):
        prof = [(r * math.cos(rot + 2 * math.pi * k / seg), r * math.sin(rot + 2 * math.pi * k / seg)) for k in range(seg)]
        self.prism(axis, prof, u0, u1, mat, center, nlen, smooth=smooth and seg > 12)

    def ring(self, axis, r_in, r_out, u0, u1, mat, center=(0, 0, 0), seg=SEG, nlen=1, arc=None, rot=0.0):
        """Annulus (thick-walled tube) along axis. arc=(a0, a1) radians makes a partial, end-capped arc."""
        bm, c = self.bm, Vector(center)
        full = arc is None
        a0, a1 = (0.0, 2 * math.pi) if full else arc
        na = seg if full else max(2, int(round(seg * (a1 - a0) / (2 * math.pi))))
        angs = [a0 + (a1 - a0) * k / na for k in range(na if full else na + 1)]
        grid = []  # grid[i][k] = (inner, outer)
        for i in range(nlen + 1):
            u = u0 + (u1 - u0) * i / nlen
            row = []
            for a in angs:
                a += rot
                ca, sa = math.cos(a), math.sin(a)
                row.append((bm.verts.new(c + axis_map(axis, u, r_in * ca, r_in * sa)),
                            bm.verts.new(c + axis_map(axis, u, r_out * ca, r_out * sa))))
            grid.append(row)
        m = len(angs)
        kmax = m if full else m - 1
        curved, flat = [], []
        for i in range(nlen):
            a, b = grid[i], grid[i + 1]
            for k in range(kmax):
                j = (k + 1) % m
                curved.append(bm.faces.new((a[k][1], a[j][1], b[j][1], b[k][1])))   # outer
                curved.append(bm.faces.new((a[k][0], b[k][0], b[j][0], a[j][0])))   # inner
        for row in (grid[0], grid[-1]):
            for k in range(kmax):
                j = (k + 1) % m
                flat.append(bm.faces.new((row[k][0], row[j][0], row[j][1], row[k][1])))
        if not full:
            for k in (0, m - 1):
                for i in range(nlen):
                    flat.append(bm.faces.new((grid[i][k][0], grid[i][k][1], grid[i + 1][k][1], grid[i + 1][k][0])))
        self._finish(curved + flat, mat, curved if seg > 12 else ())

    def ellipsoid(self, center, radii, mat, half_above=None):
        """UV sphere scaled to radii. half_above=z keeps only the part at or above local z (a dome)."""
        res = bmesh.ops.create_uvsphere(self.bm, u_segments=32, v_segments=16, radius=1.0)
        verts = res["verts"]
        bmesh.ops.transform(self.bm, matrix=Matrix.Translation(center) @ Matrix.Diagonal((*radii, 1.0)), verts=verts)
        if half_above is not None:
            cut = [v for v in verts if v.co.z < center[2] + half_above - 1e-4]
            bmesh.ops.delete(self.bm, geom=cut, context="VERTS")
            verts = [v for v in verts if v.is_valid]
        faces = list({f for v in verts for f in v.link_faces})
        idx = self._mi(mat)
        for f in faces:
            f.material_index = idx
            f.smooth = True

    def socket(self, name, loc, yaw=0.0):
        self.sockets.append((name, Vector(loc), yaw))

    def build(self, collection):
        mesh = bpy.data.meshes.new(self.name)
        bmesh.ops.remove_doubles(self.bm, verts=self.bm.verts, dist=1e-5)
        self.bm.to_mesh(mesh)
        self.bm.free()
        for name in self.mats:
            mesh.materials.append(MAT[name])
        obj = bpy.data.objects.new(self.name, mesh)
        collection.objects.link(obj)
        for sname, loc, yaw in self.sockets:
            e = bpy.data.objects.new(f"{self.name}__SOCKET_{sname}", None)  # renamed at export
            e.empty_display_type = "ARROWS"
            e.empty_display_size = 1.0
            e.location = loc
            e.rotation_euler = (0, 0, math.radians(yaw))
            e.parent = obj
            collection.objects.link(e)
        unwrap(obj)
        return obj


def unwrap(obj):
    bpy.context.view_layer.objects.active = obj
    for o in bpy.context.view_layer.objects:
        o.select_set(o == obj)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.smart_project(angle_limit=math.radians(60), island_margin=0.004, scale_to_bounds=False)
    bpy.ops.object.mode_set(mode="OBJECT")


# ---------------------------------------------------------------- assets
def tube_collar(b, axis_sign_x, u_inner, u_outer, center=(0, 0, 0), along="X"):
    """Tube stub from a building wall (u_inner) out to its connection face (u_outer), on the 8 m grid."""
    s = axis_sign_x
    lo, hi = sorted((s * u_inner, s * u_outer))
    b.ring(along, GLASS_IN, GLASS_OUT, lo + 0.002, hi - 0.002, "CT_Glass", center)
    # collar at the wall, flange at the connection face (half rib width, so it mates with a tube rib)
    w0, w1 = sorted((s * u_inner, s * (u_inner + 0.5)))
    b.ring(along, R_IN, R + 0.25, w0, w1, "CT_Steel_Dark", center)
    f0, f1 = sorted((s * (u_outer - 0.12), s * u_outer))
    b.ring(along, R_IN, R, f0, f1, "CT_Paint_Orange", center)


def build_tube_segment(col):
    """Spline mesh. Origin at the tube axis at the segment start; runs +X for SEG_L. Many X sections
    so it bends cleanly when deformed along the spline."""
    b = Builder("SM_CargoTube_Segment")
    nx = 8
    b.ring("X", GLASS_IN, GLASS_OUT, 0.002, SEG_L - 0.002, "CT_Glass", nlen=nx)  # inset: no z-fight with ribs
    # Half-width ribs at both ends: two segments meet in one full rib.
    for x0, x1 in ((0.0, 0.12), (SEG_L - 0.12, SEG_L)):
        b.ring("X", R_IN, R, x0, x1, "CT_Paint_Orange")
        b.ring("X", R_IN - 0.05, R_IN, x0, x1, "CT_Steel_Dark")  # butts the rib, no overlap
    # Lane divider: glass pane between steel top and bottom beams.
    zb = GLASS_IN - 0.02
    b.box((0, -0.03, -zb + 0.2), (SEG_L, 0.03, zb - 0.2), "CT_Glass", nx)
    b.box((0, -0.1, zb - 0.24), (SEG_L, 0.1, zb), "CT_Steel", nx)
    b.box((0, -0.1, -zb), (SEG_L, 0.1, -zb + 0.24), "CT_Steel", nx)
    # Maglev rail under each lane: web from the shell floor, wide cap on top.
    for s in (-1, 1):
        y = s * LANE_Y
        floor = -math.sqrt(GLASS_IN ** 2 - y ** 2) - 0.05
        b.box((0, y - 0.07, floor), (SEG_L, y + 0.07, RAIL_TOP - 0.1), "CT_Steel_Dark", nx)
        b.box((0, y - 0.22, RAIL_TOP - 0.12), (SEG_L, y + 0.22, RAIL_TOP), "CT_Steel", nx)
    b.socket("TubeStart", (0, 0, 0), 180)
    b.socket("TubeEnd", (SEG_L, 0, 0), 0)
    return b.build(col)


def build_support_cradle(col):
    """Origin at the tube centre. The clamp band hugs the lower tube; the yoke ends 3.8 m below the
    centre, where the pole's top meets it."""
    b = Builder("SM_CargoTube_SupportCradle")
    band_in, band_out = R, R + 0.25
    b.ring("X", band_in, band_out, -0.4, 0.4, "CT_Paint_Orange", arc=(math.radians(165), math.radians(375)))
    for a in (math.radians(165), math.radians(375)):           # clamp blocks at the band tips
        y, z = (R + 0.2) * math.cos(a), (R + 0.2) * math.sin(a)
        b.box((-0.45, y - 0.25, z - 0.2), (0.45, y + 0.25, z + 0.2), "CT_Steel_Dark")
    b.box((-0.45, -1.7, -R - 0.55), (0.45, 1.7, -R - 0.1), "CT_Steel_Dark")   # saddle
    for s in (-1, 1):                                                         # gussets
        b.box((-0.06, s * 1.7 - 0.06, -R - 0.55), (0.06, s * 1.7 + 0.06, -R + 0.25), "CT_Steel_Dark")
    b.box((-0.5, -0.5, -3.8), (0.5, 0.5, -R - 0.5), "CT_Steel")              # pole mount
    b.socket("PoleTop", (0, 0, -3.8), 0)
    return b.build(col)


def build_support_pole(col):
    """1 m tall unit pole, origin at its base. Scale Z to the needed height."""
    b = Builder("SM_CargoTube_SupportPole")
    b.cyl("Z", 0.38, 0.0, 1.0, "CT_Steel", seg=8, rot=math.pi / 8, smooth=False)
    return b.build(col)


def build_support_base(col):
    """Ground plate, origin at ground. The pole starts at Z = 0.3."""
    b = Builder("SM_CargoTube_SupportBase")
    b.box((-1.5, -1.5, 0), (1.5, 1.5, 0.15), "CT_Concrete")
    b.box((-0.9, -0.9, 0.15), (0.9, 0.9, 0.3), "CT_Steel_Dark")
    for x in (-0.65, 0.65):
        for y in (-0.65, 0.65):
            b.cyl("Z", 0.07, 0.3, 0.38, "CT_Steel", center=(x, y, 0), seg=6, smooth=False)
    b.socket("PoleBase", (0, 0, 0.3), 0)
    return b.build(col)


def build_pod(col):
    """Origin at the pod centre (= lane centre). Body 2.4 m across, 4.5 m long, rides a rail under it."""
    b = Builder("SM_CargoTube_Pod")
    half = 1.6
    b.cyl("X", POD_R, -half, half, "CT_Paint_Light")
    for s in (-1, 1):
        b.ellipsoid((s * half, 0, 0), (0.66, POD_R, POD_R), "CT_Paint_Orange")
        b.cyl("X", 0.32, s * (half + 0.55), s * (half + 0.67), "CT_Emissive", seg=24)
        b.ring("X", POD_R - 0.02, POD_R + 0.05, s * 0.95 - 0.14, s * 0.95 + 0.14, "CT_Paint_Orange")
        b.ring("X", POD_R - 0.05, POD_R + 0.08, s * half - 0.06, s * half + 0.06, "CT_Rubber")
        b.box((-0.75, s * POD_R - 0.03, -0.55), (0.75, s * POD_R + 0.03, 0.6), "CT_Steel_Dark")  # hatch
    b.box((-1.7, -0.42, RAIL_TOP + 0.03), (1.7, 0.42, -POD_R + 0.25), "CT_Steel_Dark")           # maglev skid
    b.ring("Z", 0.22, 0.34, POD_R - 0.05, POD_R + 0.14, "CT_Steel", seg=24)                       # lift hook
    b.socket("LiftHook", (0, 0, POD_R + 0.14), 0)
    return b.build(col)


def stack_ring(b, z):
    b.ring("Z", R, R + 0.6, z, z + 0.2, "CT_Paint_Orange")
    for x in (-7.6, 7.6):
        for y in (-7.6, 7.6):
            b.cyl("Z", 0.18, z, z + 0.35, "CT_Steel", center=(x, y, 0), seg=12)


def build_station_base(col):
    """16 x 16 m (2 x 2 foundations), 10 m tall, origin at ground centre. Tube passes through along X
    at TUBE_Z; the lift shaft leaves through the roof, where modules stack."""
    b = Builder("SM_CargoTube_StationBase")
    H = 10.0
    b.box((-8, -8, 0), (8, 8, 0.4), "CT_Concrete")
    for x in (-7.6, 7.6):
        for y in (-7.6, 7.6):
            b.box((x - 0.4, y - 0.4, 0.4), (x + 0.4, y + 0.4, H), "CT_Paint_Orange")
    hole = R + 0.4
    for s in (-1, 1):
        x0, x1 = sorted((s * 7.55, s * 7.75))
        b.box((x0, -7.2, 0.4), (x1, -hole, H - 0.3), "CT_Steel_Dark")
        b.box((x0, hole, 0.4), (x1, 7.2, H - 0.3), "CT_Steel_Dark")
        b.box((x0, -hole, TUBE_Z + hole), (x1, hole, H - 0.3), "CT_Steel_Dark")
        b.box((x0, -hole, 0.4), (x1, hole, TUBE_Z - hole), "CT_Steel_Dark")
        tube_collar(b, s, 7.0, GRID, (0, 0, TUBE_Z))
        # side walls: steel below, window band, steel above
        y0, y1 = sorted((s * 7.55, s * 7.75))
        b.box((-7.2, y0, 0.4), (7.2, y1, 6.0), "CT_Steel_Dark")
        b.box((-7.2, y0 + 0.07, 6.0), (7.2, y1 - 0.07, 9.0), "CT_Glass")
        b.box((-7.2, y0, 9.0), (7.2, y1, H - 0.3), "CT_Steel_Dark")
    b.box((-1.0, 7.75, 0.4), (1.0, 7.85, 2.6), "CT_Paint_Light")                      # personnel door
    # interior: transfer chamber under the shaft, seen through the windows
    b.box((-4.5, -4.0, 0.4), (4.5, 4.0, 1.2), "CT_Steel")
    b.ring("Z", GLASS_IN, GLASS_OUT, TUBE_Z + R, H, "CT_Glass")
    b.ring("Z", R_IN, R, TUBE_Z + R - 0.3, TUBE_Z + R, "CT_Paint_Orange")
    b.box((-8, -8, H - 0.3), (8, 8, H), "CT_Steel")                                   # roof
    stack_ring(b, H)
    b.socket("Tube0", (GRID, 0, TUBE_Z), 0)
    b.socket("Tube1", (-GRID, 0, TUBE_Z), 180)
    b.socket("Stack", (0, 0, H), 0)
    return b.build(col)


def build_station_module(col):
    """Stackable 16 x 16 x 8 m module, origin at its floor centre (= the Stack socket below it).
    The shaft runs through; two pod bays sit either side of it, each with a conveyor in and out."""
    b = Builder("SM_CargoTube_StationModule")
    H, hole = 8.0, R + 0.2
    for z0, z1 in ((0.0, 0.3), (H - 0.3, H)):          # floor and roof decks with a shaft hole
        b.box((-8, -8, z0), (8, -hole, z1), "CT_Steel_Dark")
        b.box((-8, hole, z0), (8, 8, z1), "CT_Steel_Dark")
        b.box((-8, -hole, z0), (-hole, hole, z1), "CT_Steel_Dark")
        b.box((hole, -hole, z0), (8, hole, z1), "CT_Steel_Dark")
    for x in (-7.6, 7.6):
        for y in (-7.6, 7.6):
            b.box((x - 0.4, y - 0.4, 0.3), (x + 0.4, y + 0.4, H - 0.3), "CT_Paint_Orange")
    for s in (-1, 1):                                   # end walls (X) are clad, sides (Y) are open bays
        x0, x1 = sorted((s * 7.55, s * 7.75))
        b.box((x0, -7.2, 0.3), (x1, 7.2, H - 0.3), "CT_Steel_Dark")
        y0, y1 = sorted((s * 7.6, s * 7.7))
        b.box((-7.2, y0, 1.05), (7.2, y1, 1.15), "CT_Steel")                       # guard rail
        b.box((-7.2, y0, 0.3), (-7.1, y1, 1.15), "CT_Steel")
        b.box((7.1, y0, 0.3), (7.2, y1, 1.15), "CT_Steel")
    b.ring("Z", GLASS_IN, GLASS_OUT, 0.0, H, "CT_Glass", nlen=2)
    for z0, z1 in ((0.0, 0.15), (H - 0.15, H)):
        b.ring("Z", R_IN, R, z0, z1, "CT_Paint_Orange")
    for k in range(4):                                  # lift guide rails inside the shaft
        a = math.pi / 4 + k * math.pi / 2
        x, y = (R_IN - 0.15) * math.cos(a), (R_IN - 0.15) * math.sin(a)
        b.box((x - 0.1, y - 0.1, 0.0), (x + 0.1, y + 0.1, H), "CT_Steel")
    for s in (-1, 1):
        yc = s * 5.3
        b.box((-2.8, yc - 1.3, 0.3), (2.8, yc + 1.3, 0.9), "CT_Steel")             # pod cradle
        b.box((-2.4, yc - 0.6, 0.9), (2.4, yc + 0.6, 1.0), "CT_Paint_Orange")
        for x in (-3.0, 3.0):                                                         # gantry
            b.box((x - 0.2, yc - 0.2, 0.3), (x + 0.2, yc + 0.2, 6.2), "CT_Paint_Orange")
        b.box((-3.2, yc - 0.25, 6.2), (3.2, yc + 0.25, 6.7), "CT_Paint_Orange")
        b.box((-0.5, yc - 0.4, 5.6), (0.5, yc + 0.4, 6.2), "CT_Steel_Dark")           # hoist
        for x, tag in ((-5.4, "In"), (5.4, "Out")):                                   # conveyor ports
            y0, y1 = sorted((s * 7.1, s * 7.9))
            b.box((x - 0.8, y0, 0.3), (x + 0.8, y1, 2.0), "CT_Paint_Orange")
            b.box((x - 0.6, y0 - 0.02, 0.5), (x + 0.6, y1 + 0.02, 1.8), "CT_Steel_Dark")
            b.socket(f"Conveyor{tag}{'L' if s < 0 else 'R'}", (x, s * 7.9, 1.0), 90 * s)
    stack_ring(b, H)
    b.socket("Stack", (0, 0, H), 0)
    return b.build(col)


def hub_body(b, radius, seg, rot, lip=0.0):
    """Shared junction/turnaround housing: steel plinth band, glass wall band, steel crown, turntable."""
    lo, hi = TUBE_Z - 4.2, TUBE_Z + 4.2
    b.box((-radius, -radius, 0), (radius, radius, 0.3), "CT_Concrete")
    for k in range(4):
        a = math.pi / 4 + k * math.pi / 2
        x, y = (radius - 1.3) * math.cos(a), (radius - 1.3) * math.sin(a)
        b.box((x - 0.5, y - 0.5, 0.3), (x + 0.5, y + 0.5, lo), "CT_Steel")
    b.cyl("Z", radius, lo, lo + 1.4, "CT_Steel_Dark", seg=seg, rot=rot)
    b.ring("Z", radius - 0.12, radius - 0.04, lo + 1.4, hi - 1.0, "CT_Glass", seg=seg, rot=rot)
    b.cyl("Z", radius, hi - 1.0, hi, "CT_Steel_Dark", seg=seg, rot=rot)
    b.cyl("Z", radius * 0.8, hi, hi + 0.5, "CT_Paint_Orange", seg=seg, rot=rot)
    # turntable: pods park on it to switch direction/lane
    b.cyl("Z", radius - 1.0, lo + 1.4, lo + 1.6, "CT_Steel", seg=SEG)
    b.ring("Z", radius - 1.2, radius - 0.9, lo + 1.4, lo + 1.7, "CT_Paint_Orange", seg=SEG)
    b.box((-(radius - 1.3), -0.22, lo + 1.6), (radius - 1.3, 0.22, lo + 1.75), "CT_Steel_Dark")
    if seg <= 12:   # orange posts on the corners of a polygonal housing
        for k in range(seg):
            a = rot + 2 * math.pi * k / seg
            x, y = radius * math.cos(a), radius * math.sin(a)
            b.box((x - 0.18, y - 0.18, lo), (x + 0.18, y + 0.18, hi), "CT_Paint_Orange")
    return lo, hi


def build_junction(col):
    """4-way junction, origin at ground centre. Octagonal housing; tube connections at +-8 m on X and
    Y at TUBE_Z (sockets Tube0..3, counter-clockwise from +X)."""
    b = Builder("SM_CargoTube_Junction")
    radius = 6.5 / math.cos(math.pi / 8)          # apothem 6.5 m, flat faces toward the 4 arms
    hub_body(b, radius, 8, math.pi / 8)
    for k, (along, s) in enumerate((("X", 1), ("Y", 1), ("X", -1), ("Y", -1))):
        tube_collar(b, s, 6.2, GRID, (0, 0, TUBE_Z), along)
        loc = (s * GRID, 0, TUBE_Z) if along == "X" else (0, s * GRID, TUBE_Z)
        b.socket(f"Tube{k}", loc, 90 * k)
    return b.build(col)


def build_turnaround(col):
    """End-of-line turnaround, origin at ground centre. One connection at -X 8 m. A pod rolls onto the
    turntable in one lane, turns 180 degrees, and leaves in the other."""
    b = Builder("SM_CargoTube_Turnaround")
    radius = 6.4
    lo, hi = hub_body(b, radius, SEG, 0.0)
    b.ellipsoid((0, 0, hi + 0.5), (radius * 0.8, radius * 0.8, 1.6), "CT_Glass", half_above=0.0)
    tube_collar(b, -1, 6.0, GRID, (0, 0, TUBE_Z))
    b.socket("Tube0", (-GRID, 0, TUBE_Z), 180)
    return b.build(col)


# ---------------------------------------------------------------- export
def export(obj):
    for o in bpy.context.view_layer.objects:
        o.select_set(o == obj or o.parent == obj)
    bpy.context.view_layer.objects.active = obj
    out = os.path.join(EXPORT, obj.name + ".fbx")
    held = {c: c.name for c in obj.children}
    for c in obj.children:  # Blender names are global; UE wants plain SOCKET_<name>
        c.name = c.name.split("__", 1)[1]
    bpy.ops.export_scene.fbx(filepath=out, use_selection=True, object_types={"MESH", "EMPTY"},
                             global_scale=1.0, apply_unit_scale=True, apply_scale_options="FBX_SCALE_NONE",
                             axis_forward="X", axis_up="Z", mesh_smooth_type="FACE", add_leaf_bones=False,
                             use_mesh_modifiers=True, bake_space_transform=False)
    sockets = {c.name: {"location_cm": [round(v * 100, 1) for v in c.location],
                        "yaw_deg": round(math.degrees(c.rotation_euler.z), 1)} for c in obj.children}
    for c, n in held.items():
        c.name = n
    me = obj.data
    xs = [v.co for v in me.vertices]
    mn = [min(c[i] for c in xs) * 100 for i in range(3)]
    mx = [max(c[i] for c in xs) * 100 for i in range(3)]
    return {
        "fbx": os.path.relpath(out, REPO).replace("\\", "/"),
        "bounds_min_cm": [round(v, 1) for v in mn],
        "bounds_max_cm": [round(v, 1) for v in mx],
        "triangles": sum(len(p.vertices) - 2 for p in me.polygons),
        "material_slots": [m.name for m in me.materials],
        "sockets": sockets,
    }


# ---------------------------------------------------------------- preview layout
def place(obj, col, loc, yaw=0.0, scale=(1, 1, 1)):
    inst = bpy.data.objects.new(obj.name + "_inst", obj.data)
    inst.location = loc
    inst.rotation_euler = (0, 0, math.radians(yaw))
    inst.scale = scale
    col.objects.link(inst)
    return inst


def place_support(A, col, x, y, yaw=0.0):
    place(A["SM_CargoTube_SupportBase"], col, (x, y, 0), yaw)
    pole = TUBE_Z - 3.8 - 0.3
    place(A["SM_CargoTube_SupportPole"], col, (x, y, 0.3), yaw, (1, 1, pole))
    place(A["SM_CargoTube_SupportCradle"], col, (x, y, TUBE_Z), yaw)


def place_run(A, col, start, yaw, n):
    d = Vector((math.cos(math.radians(yaw)), math.sin(math.radians(yaw)), 0))
    for i in range(n):
        place(A["SM_CargoTube_Segment"], col, Vector(start) + d * (SEG_L * i), yaw)


def place_pod(A, col, along_start, yaw, dist, lane):
    d = Vector((math.cos(math.radians(yaw)), math.sin(math.radians(yaw)), 0))
    side = Vector((-d.y, d.x, 0))
    place(A["SM_CargoTube_Pod"], col, Vector(along_start) + d * dist + side * (lane * LANE_Y), yaw)


def human(col, loc):
    b = Builder("ScaleRef_Human_1_8m")
    b.cyl("Z", 0.22, 0.0, 1.5, "CT_Paint_Light", seg=16)
    b.ellipsoid((0, 0, 1.62), (0.16, 0.16, 0.18), "CT_Paint_Light")
    o = b.build(col)
    o.location = loc
    return o


def make_floor(col):
    me = bpy.data.meshes.new("Floor")
    s = 400.0
    me.from_pydata([(-s, -s, 0), (s, -s, 0), (s, s, 0), (-s, s, 0)], [], [(0, 1, 2, 3)])
    m = bpy.data.materials.new("Floor")
    m.use_nodes = True
    nt = m.node_tree
    bs = nt.nodes.get("Principled BSDF")
    bs.inputs["Roughness"].default_value = 0.8
    tc = nt.nodes.new("ShaderNodeTexCoord")
    sep = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(tc.outputs["Object"], sep.inputs[0])
    lines = []
    for axis in ("X", "Y"):     # 8 m foundation grid lines
        div = nt.nodes.new("ShaderNodeMath"); div.operation = "DIVIDE"; div.inputs[1].default_value = GRID
        nt.links.new(sep.outputs[axis], div.inputs[0])
        fr = nt.nodes.new("ShaderNodeMath"); fr.operation = "FRACT"
        nt.links.new(div.outputs[0], fr.inputs[0])
        sub = nt.nodes.new("ShaderNodeMath"); sub.operation = "SUBTRACT"; sub.inputs[1].default_value = 0.5
        nt.links.new(fr.outputs[0], sub.inputs[0])
        ab = nt.nodes.new("ShaderNodeMath"); ab.operation = "ABSOLUTE"
        nt.links.new(sub.outputs[0], ab.inputs[0])
        gt = nt.nodes.new("ShaderNodeMath"); gt.operation = "GREATER_THAN"; gt.inputs[1].default_value = 0.494
        nt.links.new(ab.outputs[0], gt.inputs[0])
        lines.append(gt)
    mx = nt.nodes.new("ShaderNodeMath"); mx.operation = "MAXIMUM"
    nt.links.new(lines[0].outputs[0], mx.inputs[0]); nt.links.new(lines[1].outputs[0], mx.inputs[1])
    mixc = nt.nodes.new("ShaderNodeMix"); mixc.data_type = "RGBA"
    mixc.inputs["A"].default_value = (0.16, 0.17, 0.18, 1)
    mixc.inputs["B"].default_value = (0.42, 0.43, 0.45, 1)
    nt.links.new(mx.outputs[0], mixc.inputs["Factor"])
    nt.links.new(mixc.outputs["Result"], bs.inputs["Base Color"])
    me.materials.append(m)
    col.objects.link(bpy.data.objects.new("Floor", me))


def setup_render():
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    sc.cycles.samples = SAMPLES
    sc.cycles.use_denoising = True
    sc.cycles.max_bounces = 8
    sc.cycles.transmission_bounces = 8
    sc.cycles.transparent_max_bounces = 16
    sc.cycles.device = "CPU"
    try:
        prefs = bpy.context.preferences.addons["cycles"].preferences
        for t in ("OPTIX", "CUDA"):
            prefs.compute_device_type = t
            prefs.get_devices()
            if any(d.type == t for d in prefs.devices):
                for d in prefs.devices:
                    d.use = d.type == t
                sc.cycles.device = "GPU"
                log(f"render device {t}")
                break
    except Exception as e:  # noqa: BLE001
        log(f"GPU setup failed, using CPU: {e}")
    sc.view_settings.view_transform = "AgX"
    sc.render.image_settings.file_format = "PNG"
    w = sc.world or bpy.data.worlds.new("World")
    sc.world = w
    w.use_nodes = True
    nt = w.node_tree
    nt.nodes.clear()
    tc = nt.nodes.new("ShaderNodeTexCoord")
    sep = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(tc.outputs["Generated"], sep.inputs[0])
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.color_ramp.elements[0].position = 0.5
    ramp.color_ramp.elements[0].color = (0.25, 0.27, 0.3, 1)
    ramp.color_ramp.elements[1].position = 0.9
    ramp.color_ramp.elements[1].color = (0.45, 0.6, 0.85, 1)
    nt.links.new(sep.outputs["Z"], ramp.inputs["Fac"])
    bg = nt.nodes.new("ShaderNodeBackground")
    bg.inputs["Strength"].default_value = 0.8
    nt.links.new(ramp.outputs["Color"], bg.inputs["Color"])
    out = nt.nodes.new("ShaderNodeOutputWorld")
    nt.links.new(bg.outputs[0], out.inputs["Surface"])
    sun = bpy.data.lights.new("Sun", "SUN")
    sun.energy = 3.2
    sun.angle = math.radians(3)
    so = bpy.data.objects.new("Sun", sun)
    so.rotation_euler = (math.radians(50), 0, math.radians(35))
    sc.collection.objects.link(so)
    cd = bpy.data.cameras.new("Cam")
    cam = bpy.data.objects.new("Cam", cd)
    sc.collection.objects.link(cam)
    sc.camera = cam
    return cam


def shot(cam, col, name, direction, res=(1600, 1000), lens=40, ortho=None, fill=1.0, target=None):
    sc = bpy.context.scene
    for c in bpy.context.view_layer.layer_collection.children:
        c.exclude = c.name not in (col.name, "Floor")
    pts = []
    for o in col.objects:
        if o.type == "MESH":
            pts += [o.matrix_world @ Vector(c) for c in o.bound_box]
    mn = Vector([min(p[i] for p in pts) for i in range(3)])
    mx = Vector([max(p[i] for p in pts) for i in range(3)])
    centre = Vector(target) if target else (mn + mx) / 2
    radius = (mx - mn).length / 2 * fill
    d = Vector(direction).normalized()
    sc.render.resolution_x, sc.render.resolution_y = res
    if ortho:
        cam.data.type = "ORTHO"
        cam.data.ortho_scale = ortho
        cam.location = centre + d * 100
        cam.data.clip_end = 1000
    else:
        cam.data.type = "PERSP"
        cam.data.lens = lens
        fov = 2 * math.atan(18 / lens) * min(1.0, res[1] / res[0])
        cam.location = centre + d * (radius / math.sin(fov / 2))
        cam.data.clip_end = 2000
    cam.rotation_euler = (centre - cam.location).to_track_quat("-Z", "Y").to_euler()
    sc.render.filepath = os.path.join(PREVIEWS, name + ".png")
    log(f"render {name}")
    bpy.ops.render.render(write_still=True)


# ---------------------------------------------------------------- main
for o in list(bpy.data.objects):
    bpy.data.objects.remove(o)
MAT = {n: make_material(n) for n in MATERIALS}
os.makedirs(EXPORT, exist_ok=True)
os.makedirs(PREVIEWS, exist_ok=True)

assets_col = bpy.data.collections.new("Assets")
bpy.context.scene.collection.children.link(assets_col)
A = {}
for fn in (build_tube_segment, build_support_cradle, build_support_pole, build_support_base, build_pod,
           build_station_base, build_station_module, build_junction, build_turnaround):
    o = fn(assets_col)
    A[o.name] = o
    log(f"built {o.name}: {len(o.data.polygons)} faces")

manifest = {"units": "cm, UE axes (+X forward, +Z up)", "tube_outer_diameter_cm": R * 200,
            "segment_length_cm": SEG_L * 100, "lane_centre_y_cm": round(LANE_Y * 100, 1),
            "tube_centre_height_cm": TUBE_Z * 100, "meshes": {}}
for name, o in A.items():
    manifest["meshes"][name] = export(o)
with open(os.path.join(EXPORT, "manifest.json"), "w", encoding="utf-8") as f:
    json.dump(manifest, f, indent=2)
log("exported " + ", ".join(A))

if RENDER:
    floor_col = bpy.data.collections.new("Floor")
    bpy.context.scene.collection.children.link(floor_col)
    make_floor(floor_col)

    def new_col(n):
        c = bpy.data.collections.new(n)
        bpy.context.scene.collection.children.link(c)
        return c

    c_tube = new_col("Shot_Tube")
    place_run(A, c_tube, (0, 0, TUBE_Z), 0, 4)
    place_support(A, c_tube, 2, 0)
    place_support(A, c_tube, 10, 0)
    place_pod(A, c_tube, (0, 0, TUBE_Z), 0, 4.5, 1)
    place_pod(A, c_tube, (0, 0, TUBE_Z), 0, 11.0, -1)
    human(c_tube, (6, -4.5, 0))

    c_parts = new_col("Shot_Parts")
    place_support(A, c_parts, 0, 0)
    place(A["SM_CargoTube_Pod"], c_parts, (0, 7, POD_R + 0.2), 30)
    human(c_parts, (2.5, 2.5, 0))

    c_station = new_col("Shot_Station")
    place(A["SM_CargoTube_StationBase"], c_station, (0, 0, 0))
    place(A["SM_CargoTube_StationModule"], c_station, (0, 0, 10))
    place(A["SM_CargoTube_StationModule"], c_station, (0, 0, 18))
    place_run(A, c_station, (8, 0, TUBE_Z), 0, 3)
    place_run(A, c_station, (-8, 0, TUBE_Z), 180, 3)
    place_pod(A, c_station, (8, 0, TUBE_Z), 0, 5, -1)
    place(A["SM_CargoTube_Pod"], c_station, (0, -5.3, 10 + 0.9 + POD_R + 0.15), 0)
    human(c_station, (3, -10, 0))

    c_junction = new_col("Shot_Junction")
    place(A["SM_CargoTube_Junction"], c_junction, (0, 0, 0))
    for k in range(4):
        yaw = 90 * k
        d = Vector((math.cos(math.radians(yaw)), math.sin(math.radians(yaw)), 0))
        place_run(A, c_junction, d * GRID + Vector((0, 0, TUBE_Z)), yaw, 2)
    place_pod(A, c_junction, (8, 0, TUBE_Z), 0, 4.5, 1)
    human(c_junction, (9, -9, 0))

    c_turn = new_col("Shot_Turnaround")
    place(A["SM_CargoTube_Turnaround"], c_turn, (0, 0, 0))
    place_run(A, c_turn, (-8, 0, TUBE_Z), 180, 3)
    place_support(A, c_turn, -16, 0)
    human(c_turn, (-9, -9, 0))

    c_hero = new_col("Shot_Overview")
    place(A["SM_CargoTube_Junction"], c_hero, (0, 0, 0))
    place_run(A, c_hero, (8, 0, TUBE_Z), 0, 6)
    place(A["SM_CargoTube_StationBase"], c_hero, (40, 0, 0))
    place(A["SM_CargoTube_StationModule"], c_hero, (40, 0, 10))
    place(A["SM_CargoTube_StationModule"], c_hero, (40, 0, 18))
    place_run(A, c_hero, (-8, 0, TUBE_Z), 180, 4)
    place(A["SM_CargoTube_Turnaround"], c_hero, (-32, 0, 0), 180)
    place_run(A, c_hero, (0, 8, TUBE_Z), 90, 4)
    place(A["SM_CargoTube_Turnaround"], c_hero, (0, 32, 0), 90)
    place_run(A, c_hero, (0, -8, TUBE_Z), -90, 2)
    for x in (16, 24):
        place_support(A, c_hero, x, 0)
    place_support(A, c_hero, -16, 0)
    place_support(A, c_hero, 0, 16, 90)
    place_pod(A, c_hero, (8, 0, TUBE_Z), 0, 6, 1)
    place_pod(A, c_hero, (8, 0, TUBE_Z), 0, 17, -1)
    place_pod(A, c_hero, (-8, 0, TUBE_Z), 180, 9, 1)
    place_pod(A, c_hero, (0, 8, TUBE_Z), 90, 7, -1)
    human(c_hero, (7, -9, 0))

    assets_col.hide_render = True
    cam = setup_render()
    shot(cam, c_tube, "01_tube_and_supports", (0.75, -1.0, 0.45), fill=0.95)
    shot(cam, c_tube, "02_tube_section", (-1, 0, 0), res=(1000, 1000), ortho=8.4, target=(0, 0, TUBE_Z - 0.6))
    shot(cam, c_parts, "03_support_and_pod", (1.0, -0.8, 0.45), fill=0.9)
    shot(cam, c_station, "04_station_base_2_modules", (0.9, -1.1, 0.55), fill=0.85)
    shot(cam, c_junction, "05_junction", (0.8, -1.0, 0.75), fill=0.85)
    shot(cam, c_turn, "06_turnaround", (0.5, -1.0, 0.6), fill=0.9)
    shot(cam, c_hero, "07_overview", (0.55, -1.0, 0.7), lens=35, fill=0.8)

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "CargoTubeModels.blend"))
log("done")
