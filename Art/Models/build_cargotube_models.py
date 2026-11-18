# CargoTube Network models, built headlessly in Blender 5.x:
#   blender -b --factory-startup --python Art/Models/build_cargotube_models.py [-- --no-render]
#   (env CT_ONLY=<name part> renders just the matching preview shots)
#
# Writes:
#   Art/Models/Export/SM_CargoTube_*.fbx     one static mesh per asset, sockets as SOCKET_* nulls
#   Art/Models/Export/manifest.json          bounds, material slots, sockets (cm, UE axes) per mesh
#   Art/Models/Previews/*.png                review renders (skipped with --no-render)
#   Art/Models/CargoTubeModels.blend         the scene, for inspection
#
# Every size the game relies on is read from Source/.../CargoTubeConstants.h (tube diameter, segment
# length, lane offset, pod size, station footprint), so the art follows the C++ when those change.
#
# Units: modelled in metres. Exported with global_scale=1.0, apply_unit_scale=True,
# FBX_SCALE_NONE, which writes the same file as the greybox script's "cm values x 0.01" and so should
# import into UE at exact cm with import_uniform_scale = 1. CHECK the imported bounds against
# manifest.json anyway (skill: Blender round-trips hide scale and X-mirror errors).
#
# Conventions (all assets): +X forward, +Z up.
#   Tube: lanes either side of a vertical divider, pod centres at (Y = +-LANE_Y, Z = 0) in tube space,
#         riding a rail on a flat deck below them.
#   Supports and ground buildings put the tube centre at TUBE_Z above ground; connections on the 8 m grid.
#   Station: origin on its floor centre, +X along the tube, -Y faces the tube (as CargoTubeStationHologram).
#   Every hard edge gets a small bevel (applied before export), so nothing reads as a raw box.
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
    """Evaluates `constexpr float Name = <expr>;` from CargoTubeConstants.h (numbers, names, * / + -)."""
    text = open(CONSTANTS, encoding="utf-8").read()
    m = re.search(r"\b" + name + r"\s*=\s*([^;]+);", text)
    if not m:
        raise RuntimeError(f"{name} not found in {CONSTANTS}")
    expr = re.sub(r"(\d+\.?\d*)f\b", r"\1", m.group(1))
    return float(eval(re.sub(r"[A-Za-z_]\w*", lambda t: repr(constant(t.group(0))), expr)))


def log(msg):
    print("[ctn]", msg, flush=True)


# ---------------------------------------------------------------- sizes (metres)
R = constant("OuterDiameterCm") / 200.0          # outermost radius (clearance)
SEG_L = constant("MeshSegmentLengthCm") / 100.0  # spline mesh segment length
LANE_Y = constant("LaneOffsetCm") / 100.0        # lane centre off the axis
POD_R = constant("PodDiameterCm") / 200.0        # pod body radius
POD_L = constant("PodLengthCm") / 100.0          # pod length, nose to nose
ST_L = constant("StationLengthCm") / 100.0       # station footprint: along the tube
ST_D = constant("StationDepthCm") / 100.0        #                    away from the tube
ST_H = constant("StationHeightCm") / 100.0       #                    height
ST_GAP = constant("StationGapCm") / 100.0
ST_SIDE = R + ST_D / 2 + ST_GAP                  # station centre to tube axis (ACargoTubeStation::SideOffsetCm)

R_IN = R - 0.25                                  # clear inner radius (inside the ribs)
GLASS_IN, GLASS_OUT = R_IN + 0.05, R_IN + 0.13   # glass shell
POD_SR = POD_R / 1.2                             # pod model is designed at 1.2 m radius, then scaled
RAIL_TOP = -POD_R - 0.2 * POD_SR                 # rail top under each lane (pod skid rides 3 cm above)
RAIL_HW = 0.22 * POD_SR                          # rail cap half width (the pod's bogies wrap it)
DECK_Z = RAIL_TOP - 0.35                         # deck top
DECK_HW = math.sqrt(GLASS_IN ** 2 - DECK_Z ** 2) - 0.05   # deck half width (meets the shell)
SUP_S = R / 3.0                                  # supports are designed for a 3 m radius, then scaled
TUBE_Z = 12.0                                    # tube centre above ground on supports / ground buildings
GRID = 8.0                                       # foundation size
SEG = 64                                         # circle resolution
TAU = 2 * math.pi
log(f"tube R={R} seg={SEG_L} lane={LANE_Y:.2f} pod={POD_L:.2f}x{2 * POD_R:.2f} station={ST_L}x{ST_D}x{ST_H} side={ST_SIDE}")


# ---------------------------------------------------------------- materials
MATERIALS = {
    # slot name: (base colour linear, metallic, roughness, extra)
    "CT_Paint_Orange": ((0.80, 0.22, 0.02), 0.0, 0.45, None),
    "CT_Paint_Light":  ((0.58, 0.59, 0.58), 0.0, 0.50, None),
    "CT_Steel":        ((0.55, 0.56, 0.58), 1.0, 0.35, None),
    "CT_Steel_Dark":   ((0.06, 0.065, 0.07), 0.6, 0.55, None),
    "CT_Concrete":     ((0.30, 0.30, 0.29), 0.0, 0.85, None),
    "CT_Rubber":       ((0.02, 0.02, 0.02), 0.0, 0.80, None),
    "CT_Hazard":       ((0.85, 0.55, 0.02), 0.0, 0.50, None),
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


# ---------------------------------------------------------------- geometry helpers
class Frame:
    """Local frame: u along ex, v along ey, w along ez."""

    def __init__(self, origin, ex, ey, ez):
        self.o, self.ex, self.ey, self.ez = Vector(origin), Vector(ex), Vector(ey), Vector(ez)

    def __call__(self, u, v, w):
        return self.o + self.ex * u + self.ey * v + self.ez * w


def axis_frame(axis, center=(0, 0, 0)):
    if axis == "X":
        return Frame(center, (1, 0, 0), (0, 1, 0), (0, 0, 1))
    if axis == "Y":
        return Frame(center, (0, 1, 0), (-1, 0, 0), (0, 0, 1))
    return Frame(center, (0, 0, 1), (1, 0, 0), (0, 1, 0))


def dir_frame(p0, p1, up=(0, 0, 1)):
    d = Vector(p1) - Vector(p0)
    ex = d.normalized()
    upv = Vector(up)
    if abs(ex.dot(upv)) > 0.99:
        upv = Vector((1, 0, 0)) if abs(ex.x) < 0.9 else Vector((0, 1, 0))
    ey = upv.cross(ex).normalized()
    ez = ex.cross(ey)
    return Frame(p0, ex, ey, ez), d.length


def circle(r, n, rot=0.0):
    return [(r * math.cos(rot + TAU * k / n), r * math.sin(rot + TAU * k / n)) for k in range(n)]


def rect(hw, hh, cv=0.0, cw=0.0):
    return [(cv - hw, cw - hh), (cv + hw, cw - hh), (cv + hw, cw + hh), (cv - hw, cw + hh)]


def chamfer_rect(hx, hy, c):
    """Rectangle with 45 degree corner chamfers of leg c, counter-clockwise."""
    return [(-hx + c, -hy), (hx - c, -hy), (hx, -hy + c), (hx, hy - c),
            (hx - c, hy), (-hx + c, hy), (-hx, hy - c), (-hx, -hy + c)]


def poly_radius(poly, a):
    """Distance from the origin to a convex polygon's edge along angle a."""
    d = Vector((math.cos(a), math.sin(a)))
    best = 1e9
    for i in range(len(poly)):
        p, q = Vector(poly[i]), Vector(poly[(i + 1) % len(poly)])
        e = q - p
        den = d.x * e.y - d.y * e.x
        if abs(den) < 1e-9:
            continue
        t = (p.x * e.y - p.y * e.x) / den
        s = (p.x * d.y - p.y * d.x) / den
        if t > 0 and -1e-6 <= s <= 1 + 1e-6:
            best = min(best, t)
    return best


class Builder:
    def __init__(self, name, bevel=0.025, scale=None):
        self.name = name
        self.scale = scale  # (sx, sy, sz) applied to the finished geometry and sockets, before the bevel
        self.bevel = bevel
        self.bm = bmesh.new()
        self.mats = []
        self.sockets = []  # (name, location, yaw degrees)

    def _mi(self, mat):
        if mat not in self.mats:
            self.mats.append(mat)
        return self.mats.index(mat)

    def _finish(self, faces, mat, smooth_faces=()):
        idx = self._mi(mat)
        for f in faces:
            f.material_index = idx
            f.smooth = False
        for f in smooth_faces:
            f.smooth = True
        bmesh.ops.recalc_face_normals(self.bm, faces=faces)

    # --- core primitives
    def loft(self, frame, sections, mat, smooth=False, caps=True):
        """sections = [(u, [(v, w), ...]), ...], all profiles with the same point count."""
        bm = self.bm
        rings = [[bm.verts.new(frame(u, v, w)) for v, w in prof] for u, prof in sections]
        n = len(sections[0][1])
        sides = []
        for a, b in zip(rings, rings[1:]):
            for k in range(n):
                j = (k + 1) % n
                sides.append(bm.faces.new((a[k], a[j], b[j], b[k])))
        caps_f = [bm.faces.new(rings[0]), bm.faces.new(list(reversed(rings[-1])))] if caps else []
        self._finish(sides + caps_f, mat, sides if smooth else ())

    def prism(self, axis, profile, u0, u1, mat, center=(0, 0, 0), nlen=1, smooth=False):
        secs = [(u0 + (u1 - u0) * i / nlen, profile) for i in range(nlen + 1)]
        self.loft(axis_frame(axis, center), secs, mat, smooth)

    def box(self, mn, mx, mat, nx=1):
        """Axis-aligned box from corner mn to corner mx, subdivided nx times along X."""
        (x0, y0, z0), (x1, y1, z1) = mn, mx
        self.prism("X", [(y0, z0), (y1, z0), (y1, z1), (y0, z1)], x0, x1, mat, nlen=nx)

    def cbox(self, c, size, mat):
        c, s = Vector(c), Vector(size) / 2
        self.box(c - s, c + s, mat)

    def cyl(self, axis, r, u0, u1, mat, center=(0, 0, 0), seg=SEG, rot=0.0, nlen=1, smooth=True):
        self.prism(axis, circle(r, seg, rot), u0, u1, mat, center, nlen, smooth=smooth and seg > 12)

    def beam(self, p0, p1, w, h, mat, up=(0, 0, 1), nlen=1):
        """Rectangular bar from p0 to p1 (w across, h along 'up')."""
        f, L = dir_frame(p0, p1, up)
        self.loft(f, [(L * i / nlen, rect(w / 2, h / 2)) for i in range(nlen + 1)], mat)

    def ibeam(self, p0, p1, w, h, mat, up=(0, 0, 1), t=None):
        """I-section from p0 to p1: flanges w wide, total height h."""
        t = t or max(0.02, h * 0.12)
        f, L = dir_frame(p0, p1, up)
        for prof in (rect(w / 2, t / 2, 0, h / 2 - t / 2), rect(w / 2, t / 2, 0, -h / 2 + t / 2), rect(t / 2, h / 2 - t)):
            self.loft(f, [(0, prof), (L, prof)], mat)

    def rod(self, p0, p1, r, mat, seg=12):
        f, L = dir_frame(p0, p1)
        prof = circle(r, seg)
        self.loft(f, [(0, prof), (L, prof)], mat, smooth=seg > 6)

    def ring(self, axis, r_in, r_out, u0, u1, mat, center=(0, 0, 0), seg=SEG, nlen=1, arc=None, rot=0.0):
        """Annulus along axis. r_in / r_out may be callables of angle (for non-round outlines).
        arc=(a0, a1) radians makes a partial, end-capped arc."""
        bm, fr = self.bm, axis_frame(axis, center)
        rin = r_in if callable(r_in) else (lambda a, r=r_in: r)
        rout = r_out if callable(r_out) else (lambda a, r=r_out: r)
        full = arc is None
        a0, a1 = (0.0, TAU) if full else arc
        na = seg if full else max(2, int(round(seg * (a1 - a0) / TAU)))
        angs = [rot + a0 + (a1 - a0) * k / na for k in range(na if full else na + 1)]
        grid = []
        for i in range(nlen + 1):
            u = u0 + (u1 - u0) * i / nlen
            grid.append([(bm.verts.new(fr(u, rin(a) * math.cos(a), rin(a) * math.sin(a))),
                          bm.verts.new(fr(u, rout(a) * math.cos(a), rout(a) * math.sin(a)))) for a in angs])
        m = len(angs)
        kmax = m if full else m - 1
        curved, flat = [], []
        for a, b in zip(grid, grid[1:]):
            for k in range(kmax):
                j = (k + 1) % m
                curved.append(bm.faces.new((a[k][1], a[j][1], b[j][1], b[k][1])))
                curved.append(bm.faces.new((a[k][0], b[k][0], b[j][0], a[j][0])))
        for row in (grid[0], grid[-1]):
            for k in range(kmax):
                j = (k + 1) % m
                flat.append(bm.faces.new((row[k][0], row[j][0], row[j][1], row[k][1])))
        if not full:
            for k in (0, m - 1):
                for a, b in zip(grid, grid[1:]):
                    flat.append(bm.faces.new((a[k][0], a[k][1], b[k][1], b[k][0])))
        smooth = seg > 12 and not callable(r_out)
        self._finish(curved + flat, mat, curved if smooth else ())

    def holed_plate(self, outline, r_hole, z0, z1, mat, center=(0, 0, 0), seg=64):
        """Horizontal plate with a convex polygon outline and a round hole in the middle."""
        self.ring("Z", r_hole, lambda a: poly_radius(outline, a), z0, z1, mat, center, seg=seg)

    def ellipsoid(self, center, radii, mat, half_above=None, segs=(32, 16)):
        res = bmesh.ops.create_uvsphere(self.bm, u_segments=segs[0], v_segments=segs[1], radius=1.0)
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

    # --- detail helpers
    def bolt_ring(self, axis, center, r, n, u, mat="CT_Steel", size=0.045, height=0.04, sign=1, rot=0.0):
        """n hex bolt heads on a circle of radius r around axis, standing on the plane u, facing sign."""
        fr = axis_frame(axis, center)
        for k in range(n):
            a = rot + TAU * k / n
            p = fr(u, r * math.cos(a), r * math.sin(a))
            q = fr(u + sign * height, r * math.cos(a), r * math.sin(a))
            self.rod(p, q, size, mat, seg=6)

    def bolts_on_face(self, pts, normal, mat="CT_Steel", size=0.035, height=0.035):
        n = Vector(normal).normalized()
        for p in pts:
            self.rod(Vector(p), Vector(p) + n * height, size, mat, seg=6)

    def railing(self, pts, z0, height=1.1, mat="CT_Steel", post_step=1.6, closed=False):
        pts = [Vector((p[0], p[1], z0)) for p in pts]
        if closed:
            pts.append(pts[0])
        for a, b in zip(pts, pts[1:]):
            L = (b - a).length
            n = max(1, int(round(L / post_step)))
            for i in range(n + 1):
                p = a + (b - a) * (i / n)
                self.beam(p, p + Vector((0, 0, height)), 0.06, 0.06, mat, up=(1, 0, 0))
            for h in (height, height * 0.55):
                self.beam(a + Vector((0, 0, h)), b + Vector((0, 0, h)), 0.06, 0.06, mat)
            self.beam(a + Vector((0, 0, 0.08)), b + Vector((0, 0, 0.08)), 0.02, 0.12, "CT_Hazard")  # kick plate

    def ladder(self, base, top_z, outward, width=0.6, mat="CT_Steel"):
        base, n = Vector(base), Vector(outward).normalized()
        side = Vector((-n.y, n.x, 0)) * (width / 2)
        p = base + n * 0.25
        for s in (-1, 1):
            self.beam(p + side * s, Vector((*(p + side * s).xy, top_z + 1.0)), 0.07, 0.05, mat, up=tuple(n))
            self.beam(p + side * s - n * 0.2 + Vector((0, 0, top_z - base.z - 0.3)),
                      p + side * s + Vector((0, 0, top_z - base.z - 0.3)), 0.05, 0.05, mat)   # stand-off
        z = base.z + 0.3
        while z < top_z + 0.9:
            q = Vector((p.x, p.y, z))
            self.rod(q - side, q + side, 0.022, mat, seg=6)
            z += 0.3

    def vent_grille(self, frame, u0, u1, w0, w1, depth, mat_frame="CT_Steel_Dark", mat_slat="CT_Steel", n=None):
        """Louvre grille on a wall: frame ex runs along the slats, ey across them (w0..w1), ez out of the wall."""
        n = n or max(3, int((w1 - w0) / 0.12))
        prof = rect((w1 - w0) / 2 + 0.04, max(0.04, depth / 2), (w0 + w1) / 2, max(0.04, depth / 2))
        self.loft(frame, [(u0, prof), (u1, prof)], mat_frame)
        for i in range(n):
            w = w0 + (w1 - w0) * (i + 0.5) / n
            slat = rect(0.035, 0.012, w, max(0.08, depth) + 0.012)
            self.loft(frame, [(u0, slat), (u1, slat)], mat_slat)

    def lamp(self, c, size, normal, mat_housing="CT_Steel_Dark"):
        c, n = Vector(c), Vector(normal).normalized()
        sx, sy, sz = size
        self.cbox(c, size, mat_housing)
        self.cbox(c + n * ((abs(n.x) * sx + abs(n.y) * sy + abs(n.z) * sz) / 2 + 0.01),
                  (sx * (0.15 if abs(n.x) > 0.5 else 0.8), sy * (0.15 if abs(n.y) > 0.5 else 0.8),
                   sz * (0.15 if abs(n.z) > 0.5 else 0.8)), "CT_Emissive")

    def hazard_stripes(self, p0, p1, height, normal, n=8, depth=0.02):
        """Alternating hazard/dark diagonal-looking band from p0 to p1 on a wall facing normal."""
        p0, p1, nn = Vector(p0), Vector(p1), Vector(normal).normalized()
        for i in range(n):
            a = p0 + (p1 - p0) * (i / n)
            b = p0 + (p1 - p0) * ((i + 1) / n)
            self.beam(a + nn * depth, b + nn * depth, depth * 2, height, "CT_Hazard" if i % 2 == 0 else "CT_Steel_Dark")

    def socket(self, name, loc, yaw=0.0):
        self.sockets.append((name, Vector(loc), yaw))

    def build(self, collection):
        mesh = bpy.data.meshes.new(self.name)
        if self.scale:
            bmesh.ops.transform(self.bm, matrix=Matrix.Diagonal((*self.scale, 1.0)), verts=self.bm.verts)
            self.sockets = [(n, Vector([l[i] * self.scale[i] for i in range(3)]), y) for n, l, y in self.sockets]
        self.bm.to_mesh(mesh)
        self.bm.free()
        for name in self.mats:
            mesh.materials.append(MAT[name])
        obj = bpy.data.objects.new(self.name, mesh)
        collection.objects.link(obj)
        if self.bevel:
            bpy.context.view_layer.objects.active = obj
            mod = obj.modifiers.new("Bevel", "BEVEL")
            mod.width = self.bevel
            mod.segments = 2
            mod.limit_method = "ANGLE"
            mod.angle_limit = math.radians(30)
            mod.use_clamp_overlap = True
            for o in bpy.context.view_layer.objects:
                o.select_set(o == obj)
            bpy.ops.object.modifier_apply(modifier=mod.name)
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



# ---------------------------------------------------------------- shared parts
def stadium(hl, hw, n=12):
    """Rounded-end rectangle (half length hl along X, half width hw), counter-clockwise."""
    c = hl - hw
    pts = [(c + hw * math.cos(-math.pi / 2 + math.pi * k / n), hw * math.sin(-math.pi / 2 + math.pi * k / n)) for k in range(n + 1)]
    pts += [(-c + hw * math.cos(math.pi / 2 + math.pi * k / n), hw * math.sin(math.pi / 2 + math.pi * k / n)) for k in range(n + 1)]
    return pts


def pr(poly):
    return lambda a: poly_radius(poly, a)


def tube_inside(b, fr, u0, u1, nx=1, joints=True):
    """Deck, girders, rails, divider and lane lights between u0 and u1 along frame fr (tube space)."""
    L = u1 - u0
    zb = GLASS_IN - 0.03

    def sec(prof):
        return [(u0 + L * i / nx, prof) for i in range(nx + 1)]

    b.loft(fr, sec(rect(DECK_HW, 0.15, 0, DECK_Z - 0.15)), "CT_Steel_Dark")                       # deck
    for y in (-0.5, 0.5, -(DECK_HW - 0.45), DECK_HW - 0.45):
        b.loft(fr, sec(rect(0.08, 0.008, y, DECK_Z + 0.008)), "CT_Hazard")                       # lane edge paint
    top = DECK_Z - 0.3
    for y in (0.0, -LANE_Y, LANE_Y):                                                                # deck girders
        for prof in (rect(0.25, 0.03, y, top - 0.03), rect(0.25, 0.03, y, top - 0.77), rect(0.03, 0.37, y, top - 0.4)):
            b.loft(fr, sec(prof), "CT_Steel")
    for s in (-1, 1):                                                                               # rails
        y = s * LANE_Y
        b.loft(fr, sec(rect(0.35, 0.03, y, DECK_Z + 0.03)), "CT_Steel_Dark")
        web_lo, web_hi = DECK_Z + 0.06, RAIL_TOP - 0.15
        b.loft(fr, sec(rect(0.07, (web_hi - web_lo) / 2, y, (web_hi + web_lo) / 2)), "CT_Steel_Dark")
        b.loft(fr, sec(rect(RAIL_HW, 0.075, y, RAIL_TOP - 0.075)), "CT_Steel")
        b.loft(fr, sec(rect(0.03, 0.04, y + s * 0.11, DECK_Z + 0.16)), "CT_Paint_Orange")          # power rail
    h0, h1 = DECK_Z + 0.2, zb - 0.3                                                                 # divider
    b.loft(fr, sec(rect(0.03, (h1 - h0) / 2, 0, (h1 + h0) / 2)), "CT_Glass")
    for prof in (rect(0.15, 0.03, 0, zb - 0.03), rect(0.15, 0.03, 0, zb - 0.3), rect(0.03, 0.15, 0, zb - 0.165)):
        b.loft(fr, sec(prof), "CT_Steel")
    b.loft(fr, sec(rect(0.12, 0.1, 0, DECK_Z + 0.1)), "CT_Steel")
    for s in (-1, 1):
        b.loft(fr, sec(rect(0.02, 0.04, s * 0.05, POD_R + 0.6)), "CT_Emissive")                   # lane lights
    if joints:
        for a0, a1 in ((u0, u0 + 0.03), (u1 - 0.03, u1)):
            prof = rect(0.07, (h1 - h0) / 2, 0, (h1 + h0) / 2)
            b.loft(fr, [(a0, prof), (a1, prof)], "CT_Steel_Dark")


def tube_collar(b, s, u_inner, u_outer, center=(0, 0, 0), along="X"):
    """Tube stub from a building wall (u_inner) out to its connection face (u_outer) on the 8 m grid,
    with a framed portal at the wall and a half rib at the connection face (mates with a tube rib)."""
    lo, hi = sorted((s * u_inner, s * u_outer))
    fr = axis_frame(along, center)
    b.ring(along, GLASS_IN, GLASS_OUT, lo + 0.002, hi - 0.002, "CT_Glass", center)
    tube_inside(b, fr, lo, hi, joints=False)
    w0, w1 = sorted((s * u_inner, s * (u_inner + 0.8)))
    b.ring(along, R_IN, R + 0.6, w0, w1, "CT_Paint_Orange", center)
    p0, p1 = sorted((s * (u_inner - 0.4), s * (u_inner + 0.3)))
    b.ring(along, R + 0.5, R + 1.2, p0, p1, "CT_Steel_Dark", center, seg=24, rot=math.pi / 24)
    b.bolt_ring(along, center, R + 0.3, 32, s * (u_inner + 0.8), sign=s, size=0.06, height=0.05)
    for k in range(8):   # hydraulic seal clamps
        a = math.pi / 8 + k * math.pi / 4
        cv, cw = (R + 0.75) * math.cos(a), (R + 0.75) * math.sin(a)
        c0, c1 = sorted((s * (u_inner - 0.1), s * (u_inner + 0.7)))
        b.loft(fr, [(c0, rect(0.25, 0.25, cv, cw)), (c1, rect(0.25, 0.25, cv, cw))], "CT_Steel_Dark")
        b.rod(fr(s * (u_inner + 0.7), cv * 0.985, cw * 0.985), fr(s * (u_inner + 1.2), cv * 0.97, cw * 0.97), 0.08, "CT_Steel", seg=10)
    f0, f1 = sorted((s * (u_outer - 0.12), s * u_outer))
    b.ring(along, R_IN, R, f0, f1, "CT_Paint_Orange", center)
    b.bolt_ring(along, center, R - 0.1, 32, s * (u_outer - 0.12), sign=-s, rot=math.pi / 32)


def window(b, p0, p1, z0, z1, normal, mullions=2):
    """Framed window on a wall between floor points p0 and p1 (xy), facing normal."""
    n = Vector((*normal, 0)).normalized()
    a, c = Vector((*p0, 0)) + n * 0.04, Vector((*p1, 0)) + n * 0.04
    b.beam(a - n * 0.025 + Vector((0, 0, (z0 + z1) / 2)), c - n * 0.025 + Vector((0, 0, (z0 + z1) / 2)), 0.02, z1 - z0, "CT_Steel_Dark")
    b.beam(a + Vector((0, 0, (z0 + z1) / 2)), c + Vector((0, 0, (z0 + z1) / 2)), 0.05, z1 - z0, "CT_Glass")
    for z in (z0, z1):
        b.beam(a + n * 0.04 + Vector((0, 0, z)), c + n * 0.04 + Vector((0, 0, z)), 0.12, 0.14, "CT_Steel_Dark")
    for i in range(mullions + 2):
        p = a + (c - a) * (i / (mullions + 1)) + n * 0.04
        b.beam(p + Vector((0, 0, z0)), p + Vector((0, 0, z1)), 0.12, 0.1, "CT_Steel_Dark", up=tuple(n))
    b.beam(a + n * 0.12 + Vector((0, 0, z0 - 0.05)), c + n * 0.12 + Vector((0, 0, z0 - 0.05)), 0.3, 0.06, "CT_Paint_Orange")


def conveyor_port(b, x, y_face, z, tag, sign=1):
    """Conveyor port housing on a wall whose outer face is at y = y_face (sign = outward Y). The socket
    sits on the face, 1 m-ish up, where the station Blueprint puts its FGFactoryConnectionComponent."""
    y0, y1 = sorted((y_face - sign * 0.9, y_face))
    b.box((x - 0.95, y0, z - 0.75), (x + 0.95, y1, z + 1.15), "CT_Paint_Orange")
    b.box((x - 0.7, y0 - 0.05, z - 0.5), (x + 0.7, y1 + 0.05 * sign, z + 0.9), "CT_Steel_Dark")
    b.box((x - 1.05, y0 - sign * 0.15, z + 1.15), (x + 1.05, y1, z + 1.3), "CT_Steel_Dark")
    yy = y_face + sign * 0.02
    b.box((x - 0.5, yy - 0.01, z - 0.7), (x + 0.5, yy + 0.01, z - 0.58), "CT_Emissive" if tag.startswith("Out") else "CT_Hazard")
    b.socket(f"Conveyor{tag}", (x, y_face, z), 90 if sign > 0 else -90)


def stack_ring(b, z, hl, hw):
    """Top of a station piece: stadium collar round the shaft that the next module sits on, plus pins."""
    b.ring("Z", pr(stadium(hl + 0.1, hw + 0.1)), pr(stadium(hl + 0.7, hw + 0.7)), z, z + 0.2, "CT_Paint_Orange", seg=96)
    for x in (-5.8, 5.8):
        for y in (-2.7, 2.7):
            b.cyl("Z", 0.25, z, z + 0.08, "CT_Steel_Dark", center=(x, y, 0), seg=16)
            b.cyl("Z", 0.12, z, z + 0.4, "CT_Steel", center=(x, y, 0), seg=12)


def lift_shaft(b, z0, z1, hl, hw, rib_step=2.0):
    """Stadium-section glass lift shaft (a pod rides it lying along X), ribs and corner guide rails."""
    b.ring("Z", pr(stadium(hl, hw)), pr(stadium(hl + 0.08, hw + 0.08)), z0 + 0.002, z1 - 0.002, "CT_Glass", seg=96)
    z = z0
    while z <= z1 + 1e-6:
        b.ring("Z", pr(stadium(hl - 0.08, hw - 0.08)), pr(stadium(hl + 0.16, hw + 0.16)),
               max(z0, z - 0.1), min(z1, z + 0.1), "CT_Paint_Orange", seg=96)
        z += rib_step
    for sx in (-1, 1):
        for sy in (-1, 1):
            x, y = sx * (hl - hw * 0.35), sy * (hw - 0.25)
            b.ibeam((x, y, z0), (x, y, z1), 0.22, 0.22, "CT_Steel", up=(0, sy, 0))


SHAFT_HL, SHAFT_HW = POD_L / 2 + 0.5, POD_R + 0.45     # lift shaft inner half sizes


# ---------------------------------------------------------------- tube and supports
def build_tube_segment(col):
    """Spline mesh. Origin at the tube axis at the segment start; runs +X for SEG_L (1 m: the pipe
    hologram's minimum length is half the mesh length). Everything repeats every segment, so the details
    are sized to tile: one slim rib per metre, continuous deck, rails, divider and stringers."""
    b = Builder("SM_CargoTube_Segment", bevel=0.012)
    nx = max(2, int(round(SEG_L / 0.5)))
    X = axis_frame("X")
    hw = 0.05   # half rib width; two segments meet in one 10 cm rib
    b.ring("X", GLASS_IN, GLASS_OUT, 0.002, SEG_L - 0.002, "CT_Glass", nlen=nx, seg=96)
    for x0, x1, face, sign in ((0.0, hw, hw, 1), (SEG_L - hw, SEG_L, SEG_L - hw, -1)):
        b.ring("X", R_IN + 0.08, R - 0.02, x0, x1, "CT_Steel_Dark", seg=96)
        b.ring("X", R_IN - 0.03, R_IN + 0.08, x0, x1, "CT_Steel", seg=96)
        b.bolt_ring("X", (0, 0, 0), R - 0.1, 32, face, sign=sign, size=0.035, height=0.025,
                    rot=(math.pi / 32 if sign < 0 else 0.0))
    for k in range(10):   # stringers (orange pair low on the sides)
        a = TAU * k / 10
        mat = "CT_Paint_Orange" if k in (6, 9) else "CT_Steel"
        v, w = (GLASS_OUT + 0.05) * math.cos(a), (GLASS_OUT + 0.05) * math.sin(a)
        prof = [(v + c * math.cos(a) - d * math.sin(a), w + c * math.sin(a) + d * math.cos(a))
                for c, d in ((-0.05, -0.1), (0.05, -0.1), (0.05, 0.1), (-0.05, 0.1))]
        b.prism("X", prof, 0.0, SEG_L, mat, nlen=nx)
    for a in (math.radians(84), math.radians(96)):   # cable conduits on top
        v, w = (GLASS_OUT + 0.07) * math.cos(a), (GLASS_OUT + 0.07) * math.sin(a)
        b.prism("X", [(v + px, w + py) for px, py in circle(0.07, 10)], 0.0, SEG_L, "CT_Steel_Dark", nlen=nx)
    b.box((SEG_L / 2 - 0.06, -1.1, GLASS_OUT - 0.02), (SEG_L / 2 + 0.06, 1.1, GLASS_OUT + 0.1), "CT_Steel_Dark")
    tube_inside(b, X, 0.0, SEG_L, nx)
    xm = SEG_L / 2   # one deck frame per segment: posts from the girders to the shell, cross brace
    for y in (0.0, -LANE_Y, LANE_Y):
        floor = -math.sqrt(GLASS_IN ** 2 - y ** 2)
        b.ibeam((xm, y, floor + 0.02), (xm, y, DECK_Z - 1.07), 0.3, 0.3, "CT_Steel_Dark", up=(1, 0, 0))
    zc = (DECK_Z - 1.07 - math.sqrt(GLASS_IN ** 2 - LANE_Y ** 2)) / 2
    b.beam((xm, -LANE_Y, zc), (xm, LANE_Y, zc), 0.12, 0.2, "CT_Steel_Dark")
    b.socket("TubeStart", (0, 0, 0), 180)
    b.socket("TubeEnd", (SEG_L, 0, 0), 0)
    return b.build(col)


def build_support_cradle(col):
    """Origin at the tube centre. The clamp band hugs the lower tube; the yoke ends 3.8 m below the
    centre, where the pole's top meets it."""
    R0, G0 = 3.0, 2.92   # designed for a 3 m tube radius, scaled by SUP_S
    b = Builder("SM_CargoTube_SupportCradle", bevel=0.04, scale=(SUP_S,) * 3)
    a0, a1 = math.radians(160), math.radians(380)
    b.ring("X", G0, R0, -0.35, 0.35, "CT_Rubber", arc=(a0, a1))                    # liner
    b.ring("X", R0, R0 + 0.22, -0.4, 0.4, "CT_Paint_Orange", arc=(a0, a1))                 # band
    for xs in (-0.42, 0.42):                                                               # edge lips
        b.ring("X", R0 + 0.16, R0 + 0.28, xs - 0.03, xs + 0.03, "CT_Paint_Orange", arc=(a0, a1))
    for k in range(9):                                                                     # stiffener fins
        a = a0 + (a1 - a0) * (k + 0.5) / 9
        p = Vector((0, (R0 + 0.22) * math.cos(a), (R0 + 0.22) * math.sin(a)))
        q = Vector((0, (R0 + 0.42) * math.cos(a), (R0 + 0.42) * math.sin(a)))
        b.beam(p, q, 0.05, 0.8, "CT_Paint_Orange", up=(1, 0, 0))
    for a in (a0, a1):                                                                     # clamp ears + bolts
        y, z = (R0 + 0.25) * math.cos(a), (R0 + 0.25) * math.sin(a)
        b.cbox((0, y, z), (0.9, 0.5, 0.42), "CT_Steel_Dark")
        for xb in (-0.25, 0.25):
            b.rod((xb, y, z + 0.21), (xb, y, z + 0.33), 0.05, "CT_Steel", seg=6)
            b.rod((xb, y, z - 0.33), (xb, y, z - 0.21), 0.05, "CT_Steel", seg=6)
    # saddle: I-beam crossbar, angled struts down to the pole mount
    b.ibeam((0, -1.9, -R0 - 0.35), (0, 1.9, -R0 - 0.35), 0.8, 0.45, "CT_Steel_Dark", up=(0, 0, 1))
    for s in (-1, 1):
        b.beam((0, s * 1.6, -R0 - 0.55), (0, s * 0.35, -3.55), 0.5, 0.14, "CT_Steel_Dark", up=(1, 0, 0))
        b.beam((0, s * 1.9, -R0 - 0.12), (0, s * 1.9, -R0 + 0.25), 0.8, 0.08, "CT_Steel_Dark", up=(1, 0, 0))
    b.box((-0.5, -0.5, -3.8), (0.5, 0.5, -3.5), "CT_Steel")                               # pole cap plate
    b.box((-0.32, -0.32, -3.5), (0.32, 0.32, -R0 - 0.55), "CT_Steel")
    b.bolts_on_face([(x, y, -3.5) for x in (-0.4, 0.4) for y in (-0.4, 0.4)], (0, 0, 1))
    b.box((0.405, -0.25, -R0 - 0.5), (0.43, 0.25, -R0 - 0.2), "CT_Paint_Light")             # nameplate
    b.socket("PoleTop", (0, 0, -3.8), 0)
    return b.build(col)




def build_support_pole(col):
    """1 m tall unit H-beam, origin at its base. Scale Z to the needed height (only straight parts,
    so stretching does not distort anything)."""
    b = Builder("SM_CargoTube_SupportPole", bevel=0.0, scale=(SUP_S, SUP_S, 1.0))
    for prof in (rect(0.3, 0.03, 0, 0.27), rect(0.3, 0.03, 0, -0.27), rect(0.025, 0.24)):
        b.prism("Z", prof, 0.0, 1.0, "CT_Steel")
    b.prism("Z", [(0.42 + x, y) for x, y in circle(0.06, 10)], 0.0, 1.0, "CT_Steel_Dark")  # conduit
    return b.build(col)




def build_support_base(col):
    """Ground footing, origin at ground. The pole starts at Z = 0.3."""
    b = Builder("SM_CargoTube_SupportBase", bevel=0.04, scale=(SUP_S,) * 3)
    b.loft(axis_frame("Z"), [(0.0, chamfer_rect(1.5, 1.5, 0.3)), (0.12, chamfer_rect(1.5, 1.5, 0.3)),
                             (0.18, chamfer_rect(1.38, 1.38, 0.26))], "CT_Concrete")
    b.box((-0.85, -0.85, 0.18), (0.85, 0.85, 0.3), "CT_Steel_Dark")
    for x in (-0.65, 0.65):
        for y in (-0.65, 0.65):
            b.cyl("Z", 0.1, 0.3, 0.32, "CT_Steel", center=(x, y, 0), seg=12)      # washer
            b.cyl("Z", 0.065, 0.32, 0.4, "CT_Steel", center=(x, y, 0), seg=6, smooth=False)  # nut
            b.cyl("Z", 0.03, 0.4, 0.5, "CT_Steel", center=(x, y, 0), seg=8)       # stud
    for s in (-1, 1):   # gussets around the pole
        b.loft(Frame((0, s * 0.33, 0.3), (0, s, 0), (1, 0, 0), (0, 0, 1)),
               [(0.0, rect(0.02, 0.2, 0, 0.2)), (0.45, rect(0.02, 0.02, 0, 0.02))], "CT_Steel_Dark")
        b.loft(Frame((s * 0.33, 0, 0.3), (s, 0, 0), (0, 1, 0), (0, 0, 1)),
               [(0.0, rect(0.02, 0.2, 0, 0.2)), (0.45, rect(0.02, 0.02, 0, 0.02))], "CT_Steel_Dark")
    b.hazard_stripes((-1.38, -1.4, 0.15), (1.38, -1.4, 0.15), 0.05, (0, -1, 0), n=10)
    b.socket("PoleBase", (0, 0, 0.3), 0)
    return b.build(col)




# ---------------------------------------------------------------- pod
def build_pod(col):
    """Origin at the pod centre (= lane centre). Body 2.4 m across, about 4.6 m long, rides the rail."""
    P, RT0 = 1.2, RAIL_TOP / POD_SR   # designed at 1.2 m radius, scaled to the constants
    b = Builder("SM_CargoTube_Pod", bevel=0.015, scale=(POD_L / 4.68, POD_SR, POD_SR))
    half = 1.6
    X = axis_frame("X")
    # body panels with grooves between them
    for x0, x1 in ((-half, -0.62), (-0.58, 0.58), (0.62, half)):
        b.cyl("X", P, x0, x1, "CT_Paint_Light")
    b.cyl("X", P - 0.025, -half, half, "CT_Steel_Dark")
    for s in (-1, 1):
        # nose: orange cap, rib rings, headlight cluster, buffers
        b.ellipsoid((s * half, 0, 0), (0.7, P, P), "CT_Paint_Orange")
        b.ring("X", P - 0.04, P + 0.04, s * half - 0.08, s * half + 0.08, "CT_Rubber")
        b.ring("X", P * 0.86, P * 0.9, s * (half + 0.33) - 0.03, s * (half + 0.33) + 0.03, "CT_Steel_Dark")
        lx0, lx1 = sorted((s * (half + 0.58), s * (half + 0.72)))
        b.cyl("X", 0.36, lx0, lx1, "CT_Steel_Dark", seg=24)
        ex0, ex1 = sorted((s * (half + 0.72), s * (half + 0.74)))
        b.cyl("X", 0.27, ex0, ex1, "CT_Emissive", seg=24)
        for k in range(4):                       # marker lights
            a = math.pi / 4 + k * math.pi / 2
            v, w = 0.62 * math.cos(a), 0.62 * math.sin(a)
            p0 = X(s * (half + 0.5), v, w)
            b.rod(p0, X(s * (half + 0.6), v, w), 0.07, "CT_Emissive", seg=10)
        for v in (-0.75, 0.75):                  # buffer pistons
            p0, p1 = X(s * (half + 0.25), v, -0.5), X(s * (half + 0.62), v, -0.5)
            b.rod(p0, p1, 0.07, "CT_Steel", seg=10)
            b.rod(p1, X(s * (half + 0.68), v, -0.5), 0.17, "CT_Rubber", seg=16)
        # orange bands with bolts
        b.ring("X", P - 0.02, P + 0.05, s * 1.0 - 0.13, s * 1.0 + 0.13, "CT_Paint_Orange")
        b.bolt_ring("X", (0, 0, 0), P + 0.02, 20, s * 1.13, sign=s, size=0.025, height=0.02)
        # cargo hatch: frame, recessed door, handles, hazard edge
        y = s * P
        b.box((-0.85, y - 0.04, -0.62), (0.85, y + 0.04, 0.68), "CT_Paint_Orange")
        b.box((-0.75, y + s * 0.04 - 0.012, -0.52), (0.75, y + s * 0.04 + 0.012, 0.58), "CT_Steel_Dark")
        for xh in (-0.45, 0.45):
            b.rod((xh - 0.15, y + s * 0.1, 0.05), (xh + 0.15, y + s * 0.1, 0.05), 0.025, "CT_Steel", seg=8)
            for xe in (xh - 0.15, xh + 0.15):
                b.rod((xe, y + s * 0.05, 0.05), (xe, y + s * 0.1, 0.05), 0.02, "CT_Steel", seg=6)
        b.hazard_stripes((-0.75, y, -0.6), (0.75, y, -0.6), 0.06, (0, s, 0), n=8, depth=0.025)
        # status light strip and vents on the shoulders
        a = math.radians(55)
        sv, sw = s * (P + 0.005) * math.cos(a), (P + 0.005) * math.sin(a)
        nrm = Vector((0, s * math.cos(a), math.sin(a)))
        b.rod(Vector((-1.45, sv, sw)), Vector((-1.05, sv, sw)), 0.035, "CT_Emissive", seg=8)
        for i in range(6):
            xv = 1.1 + i * 0.07
            b.beam(Vector((xv, sv, sw)) - nrm * 0.01, Vector((xv, sv, sw)) + nrm * 0.03, 0.03, 0.35, "CT_Steel_Dark",
                   up=(1, 0, 0))
    # maglev bogies fore and aft, joined by a keel beam
    for xb in (-1.05, 1.05):
        b.box((xb - 0.45, -0.5, -P - 0.02), (xb + 0.45, 0.5, -P + 0.3), "CT_Steel_Dark")
        for sy in (-1, 1):
            b.box((xb - 0.4, sy * 0.28 - 0.04, RT0 - 0.16), (xb + 0.4, sy * 0.28 + 0.04, -P), "CT_Steel_Dark")
            b.box((xb - 0.35, sy * 0.24 - 0.04, RT0 - 0.16), (xb + 0.35, sy * 0.24, RT0 - 0.12), "CT_Steel")
            b.box((xb - 0.3, sy * 0.33, RT0 + 0.02), (xb + 0.3, sy * 0.42, -P + 0.05), "CT_Paint_Orange")
        b.box((xb - 0.35, -0.24, RT0 + 0.03), (xb + 0.35, 0.24, RT0 + 0.08), "CT_Emissive")  # mag glow
    b.box((-1.5, -0.2, -P - 0.05), (1.5, 0.2, -P + 0.12), "CT_Steel_Dark")
    # lift hook lug and antenna
    b.box((-0.35, -0.25, P - 0.1), (0.35, 0.25, P + 0.05), "CT_Steel_Dark")
    b.ring("Y", 0.12, 0.24, -0.06, 0.06, "CT_Steel", center=(0, 0, P + 0.22), seg=24)
    b.rod((-1.2, 0.3, P - 0.1), (-1.2, 0.3, P + 0.45), 0.018, "CT_Steel", seg=6)
    b.rod((-1.2, 0.3, P + 0.45), (-1.2, 0.3, P + 0.5), 0.04, "CT_Emissive", seg=8)
    b.socket("LiftHook", (0, 0, P + 0.34), 0)
    return b.build(col)




# ---------------------------------------------------------------- station
def build_station_base(col):
    """Tube-side station, origin on its floor centre. Footprint ST_L along the tube (+X) x ST_D deep x ST_H
    tall (constants), -Y faces the tube, whose axis is at (0, -ST_SIDE, R): the floor is level with the
    tube's underside. Pods dock through the hatch on the tube side; the lift shaft takes them up into
    stacked modules (Stack socket on the roof). Conveyor ports on the outer (+Y) face match the Blueprint."""
    b = Builder("SM_CargoTube_StationBase", bevel=0.04)
    Z = axis_frame("Z")
    cr = chamfer_rect
    HX, HY, H, C = ST_L / 2, ST_D / 2, ST_H, 1.2
    wall = cr(HX - 0.4, HY - 0.4, C - 0.12)
    b.loft(Z, [(0.0, cr(HX - 0.3, HY - 0.3, C - 0.12)), (0.15, cr(HX, HY, C)), (0.3, cr(HX, HY, C))], "CT_Steel_Dark")
    b.loft(Z, [(0.3, cr(HX - 0.12, HY - 0.12, C - 0.04)), (5.0, cr(HX - 0.35, HY - 0.35, C - 0.1))], "CT_Steel_Dark")
    for zr in (1.8, 3.4):
        t = (zr - 0.3) / 4.7
        d = 0.12 + 0.23 * t - 0.05
        b.loft(Z, [(zr - 0.06, cr(HX - d, HY - d, C - 0.05)), (zr + 0.06, cr(HX - d, HY - d, C - 0.05))], "CT_Steel")
    b.loft(Z, [(5.0, cr(HX - 0.2, HY - 0.2, C - 0.05)), (5.35, cr(HX - 0.2, HY - 0.2, C - 0.05))], "CT_Paint_Orange")
    b.loft(Z, [(5.35, wall), (12.6, wall)], "CT_Paint_Light")
    b.loft(Z, [(12.6, cr(HX - 0.3, HY - 0.3, C - 0.1)), (12.8, cr(HX - 0.05, HY - 0.05, C - 0.02)),
               (13.1, cr(HX - 0.05, HY - 0.05, C - 0.02))], "CT_Steel_Dark")
    top = cr(6.6, 3.2, 0.9)
    b.loft(Z, [(13.1, cr(HX - 0.2, HY - 0.2, C - 0.06)), (15.2, top)], "CT_Steel_Dark")
    b.loft(Z, [(15.2, cr(6.2, 2.95, 0.8)), (H - 0.2, cr(6.2, 2.95, 0.8))], "CT_Steel")
    for vx, vy in wall:                                                           # pilasters
        b.cbox((vx, vy, (5.35 + 12.6) / 2), (0.38, 0.38, 12.6 - 5.35), "CT_Paint_Orange")
    # windows: outer face and both ends
    yo = HY - 0.4
    for x0, x1, m in ((-6.3, -3.4, 1), (-2.2, 2.2, 2), (3.4, 6.3, 1)):
        window(b, (x0, yo), (x1, yo), 8.6, 11.8, (0, 1), mullions=m)
    for s in (-1, 1):
        window(b, (s * (HX - 0.4), -1.9 * s), (s * (HX - 0.4), 1.9 * s), 8.6, 11.8, (s, 0), mullions=1)
    # docking hatch on the tube side, centred on the near lane's pod height
    yt = -(HY - 0.4)
    hx, z0, z1 = POD_L / 2 + 0.6, R - POD_R - 0.7, R + POD_R + 0.7
    b.box((-hx, yt - 0.12, z0), (hx, yt - 0.02, z1), "CT_Steel_Dark")                       # door leaves
    b.box((-hx, yt - 0.16, R - 0.06), (hx, yt - 0.1, R + 0.06), "CT_Steel")                  # leaf seam
    for zz in (z0 - 0.25, z1 + 0.25):
        b.box((-hx - 0.45, yt - 0.4, zz - 0.25), (hx + 0.45, yt, zz + 0.25), "CT_Paint_Orange")
    for xx in (-hx - 0.25, hx + 0.25):
        b.box((xx - 0.25, yt - 0.4, z0 - 0.5), (xx + 0.25, yt, z1 + 0.5), "CT_Paint_Orange")
        b.rod((xx + (0.5 if xx > 0 else -0.5), yt - 0.25, z0 + 0.3), (xx + (0.5 if xx > 0 else -0.5), yt - 0.25, z1 - 0.3),
              0.09, "CT_Steel", seg=12)
        b.cbox((xx + (0.5 if xx > 0 else -0.5), yt - 0.25, z0 + 0.15), (0.3, 0.3, 0.3), "CT_Steel_Dark")
        b.cbox((xx + (0.5 if xx > 0 else -0.5), yt - 0.25, z1 - 0.15), (0.3, 0.3, 0.3), "CT_Steel_Dark")
    b.hazard_stripes((-hx, yt - 0.4, z0 - 0.6), (hx, yt - 0.4, z0 - 0.6), 0.25, (0, -1, 0), n=14, depth=0.02)
    for xl in (-hx + 1.0, hx - 1.0):
        b.lamp((xl, yt - 0.3, z1 + 0.75), (0.6, 0.2, 0.2), (0, -1, 0))
    # clamp arms that hold the station on the tube (round the tube axis, outside its radius)
    axis = (0, -ST_SIDE, R)
    for xc in (-(HX - 1.6), HX - 1.6):
        for arc in ((math.radians(6), math.radians(72)), (math.radians(-64), math.radians(-6))):
            b.ring("X", R + 0.02, R + 0.08, xc - 0.35, xc + 0.35, "CT_Rubber", center=axis, arc=arc)
            b.ring("X", R + 0.08, R + 0.5, xc - 0.4, xc + 0.4, "CT_Paint_Orange", center=axis, arc=arc)
            b.ring("X", R + 0.4, R + 0.62, xc - 0.12, xc + 0.12, "CT_Steel_Dark", center=axis, arc=arc)
            a = arc[1] if arc[1] > 0 else arc[0]
            p = Vector((xc, axis[1] + (R + 0.35) * math.cos(a), axis[2] + (R + 0.35) * math.sin(a)))
            b.cbox(p, (1.0, 0.7, 0.7), "CT_Steel_Dark")
            b.bolts_on_face([p + Vector((dx, 0, 0.35 * (1 if a > 0 else -1))) for dx in (-0.25, 0.25)], (0, 0, 1 if a > 0 else -1),
                            size=0.06, height=0.08)
        b.box((xc - 0.55, yt - 0.35, R - 1.5), (xc + 0.55, yt, R + 1.9), "CT_Steel_Dark")    # wall anchor
    # outer face: conveyor ports (Blueprint Input0 / Output0), control panel, pipes
    conveyor_port(b, -2.0, HY, 1.0, "In0", sign=1)
    conveyor_port(b, 2.0, HY, 1.0, "Out0", sign=1)
    b.box((-5.0, HY - 0.6, 0.3), (-3.8, HY - 0.15, 2.2), "CT_Steel_Dark")
    b.box((-4.85, HY - 0.16, 1.2), (-3.95, HY - 0.14, 1.95), "CT_Emissive")
    b.box((-5.05, HY - 0.65, 2.2), (-3.75, HY - 0.15, 2.32), "CT_Paint_Orange")
    for xp in (4.9, 5.4):
        b.rod((xp, HY - 0.15, 0.3), (xp, HY - 0.15, 12.6), 0.12, "CT_Steel", seg=12)
        for zb in (1.5, 3.5, 5.5, 7.5, 9.5, 11.5):
            b.box((xp - 0.07, HY - 0.42, zb - 0.07), (xp + 0.07, HY - 0.12, zb + 0.07), "CT_Steel_Dark")
    # ends: vent grilles low down, ladder to the roof on +X
    for s in (-1, 1):
        fr = Frame((s * (HX - 0.2), 0, 0), (0, 0, 1), (0, s, 0), (s, 0, 0))
        b.vent_grille(fr, 1.2, 3.6, -1.6, 1.6, 0.1, n=12)
    b.ladder(Vector((HX - 0.4, -2.6, 5.35)), 13.1, (1, 0, 0))
    for sx in (-1, 1):   # roof vents on the hips
        b.box((sx * 6.6 - 0.7, -1.0, 13.3), (sx * 6.6 + 0.7, 1.0, 14.3), "CT_Steel")
        fr = Frame((sx * 7.31, 0, 13.8), (0, 1, 0), (0, 0, 1), (sx, 0, 0))
        b.vent_grille(fr, -0.9, 0.9, -0.35, 0.35, 0.02, n=6)
    lift_shaft(b, z0 - 0.3, H - 0.2, SHAFT_HL, SHAFT_HW)
    stack_ring(b, H - 0.2, SHAFT_HL, SHAFT_HW)
    b.socket("TubeAttach", axis, 0)
    b.socket("Stack", (0, 0, H), 0)
    return b.build(col)


def build_station_module(col):
    """Stackable station module, origin on its floor centre (= the Stack socket below it). Same ST_L x ST_D
    footprint with round ends, 8 m tall. The shaft runs through; loader arms at both ends move cargo between
    a parked pod and hoppers over two more conveyor ports on the outer face."""
    b = Builder("SM_CargoTube_StationModule", bevel=0.03)
    HX, HY, H = ST_L / 2, ST_D / 2, 8.0
    outline = stadium(HX, HY, 16)
    hole = pr(stadium(SHAFT_HL + 0.2, SHAFT_HW + 0.2))
    b.ring("Z", hole, pr(stadium(HX - 0.3, HY - 0.3, 16)), 0.0, 0.18, "CT_Steel_Dark", seg=128)
    b.ring("Z", hole, pr(outline), 0.18, 0.35, "CT_Steel_Dark", seg=128)
    b.ring("Z", hole, pr(stadium(SHAFT_HL + 0.55, SHAFT_HW + 0.55)), 0.35, 0.37, "CT_Hazard", seg=128)
    b.ring("Z", hole, pr(outline), H - 0.35, H - 0.12, "CT_Steel_Dark", seg=128)
    b.ring("Z", hole, pr(stadium(HX - 0.15, HY - 0.15, 16)), H - 0.12, H, "CT_Paint_Light", seg=128)
    b.ring("Z", pr(stadium(HX - 0.25, HY - 0.25, 16)), pr(stadium(HX - 0.08, HY - 0.08, 16)), H - 0.6, H - 0.35, "CT_Paint_Orange", seg=128)
    # tapered columns on the straight sides with knee braces
    for sx in (-1, 1):
        for sy in (-1, 1):
            c = Vector((sx * (HX - HY), sy * (HY - 0.5), 0))
            b.loft(Frame(c, (0, 0, 1), (1, 0, 0), (0, 1, 0)),
                   [(0.35, rect(0.42, 0.42)), (0.7, rect(0.42, 0.42)), (H - 0.7, rect(0.28, 0.28)), (H - 0.35, rect(0.4, 0.4))],
                   "CT_Paint_Orange")
            b.beam(c + Vector((-sx * 0.3, 0, H - 2.0)), c + Vector((-sx * 1.6, 0, H - 0.45)), 0.14, 0.14, "CT_Steel_Dark")
            b.beam(c + Vector((sx * 0.3, 0, H - 2.0)), c + Vector((sx * 1.6, 0, H - 0.45)), 0.14, 0.14, "CT_Steel_Dark")
            b.lamp(c + Vector((0, -sy * 0.4, 3.2)), (0.16, 0.16, 0.5), (0, -sy, 0))
    # round end walls with a window band, ribs and a grille
    for sx in (-1, 1):
        ctr = (sx * (HX - HY), 0, 0)
        arc = (-math.radians(70), math.radians(70)) if sx > 0 else (math.pi - math.radians(70), math.pi + math.radians(70))
        r0, r1 = HY - 0.45, HY - 0.25
        b.ring("Z", r0, r1, 0.35, 4.4, "CT_Paint_Light", center=ctr, arc=arc, seg=72)
        b.ring("Z", r0 + 0.07, r1 - 0.07, 4.4, 6.4, "CT_Glass", center=ctr, arc=arc, seg=72)
        b.ring("Z", r0 + 0.04, r0 + 0.08, 4.4, 6.4, "CT_Steel_Dark", center=ctr, arc=arc, seg=72)
        b.ring("Z", r0, r1, 6.4, H - 0.35, "CT_Paint_Light", center=ctr, arc=arc, seg=72)
        b.ring("Z", r1, r1 + 0.08, 4.3, 4.45, "CT_Paint_Orange", center=ctr, arc=arc, seg=72)
        for k in range(8):
            a = arc[0] + (arc[1] - arc[0]) * k / 7
            n = Vector((math.cos(a), math.sin(a), 0))
            p = Vector(ctr) + n * r1
            b.beam(p + Vector((0, 0, 0.35)), p + Vector((0, 0, H - 0.35)), 0.14, 0.16, "CT_Steel_Dark", up=tuple(n))
        n = Vector((sx, 0, 0))
        fr = Frame(Vector(ctr) + n * (r1 - 0.02), (0, 0, 1), (0, sx, 0), n)
        b.vent_grille(fr, 1.2, 3.4, -1.2, 1.2, 0.1, n=12)
        # loader arm reaching into the shaft end, and a hopper over the port below it
        base = Vector((sx * 5.6, -0.6, 0.35))
        b.cyl("Z", 0.6, 0.35, 0.9, "CT_Steel_Dark", center=(base.x, base.y, 0), seg=24)
        b.cyl("Z", 0.45, 0.9, 1.5, "CT_Paint_Orange", center=(base.x, base.y, 0), seg=24)
        j1 = Vector((sx * 5.2, -0.6, 4.6))
        j2 = Vector((sx * (SHAFT_HL + 0.5), -0.6, 3.4))
        b.beam(base + Vector((0, 0, 1.3)), j1, 0.35, 0.45, "CT_Paint_Orange", up=(0, 1, 0))
        b.cyl("Y", 0.3, -1.0, -0.2, "CT_Steel_Dark", center=(j1.x, 0, j1.z), seg=16)
        b.beam(j1, j2, 0.28, 0.35, "CT_Paint_Orange", up=(0, 1, 0))
        b.cbox(j2 + Vector((0, 0, -0.3)), (0.5, 0.7, 0.6), "CT_Steel_Dark")
        for dy in (-0.25, 0.25):
            b.beam(j2 + Vector((0, dy, -0.6)), j2 + Vector((-sx * 0.35, dy, -1.0)), 0.06, 0.12, "CT_Steel")
        hx = sx * 2.6
        b.loft(Frame((hx, HY - 1.4, 0), (0, 0, 1), (1, 0, 0), (0, 1, 0)),
               [(2.3, rect(0.45, 0.35)), (2.9, rect(0.9, 0.6)), (4.6, rect(1.1, 0.75)), (4.8, rect(1.15, 0.8))], "CT_Steel")
        b.beam((hx, HY - 1.4, 2.3), (hx, HY - 0.5, 1.9), 0.4, 0.3, "CT_Steel_Dark")
    conveyor_port(b, -2.6, HY, 1.35, "In1", sign=1)
    conveyor_port(b, 2.6, HY, 1.35, "Out1", sign=1)
    # guard rails on the open long sides
    b.railing([(-(HX - HY) + 0.5, HY - 0.25), (-3.7, HY - 0.25)], 0.35)
    b.railing([(-1.5, HY - 0.25), (1.5, HY - 0.25)], 0.35)
    b.railing([(3.7, HY - 0.25), (HX - HY - 0.5, HY - 0.25)], 0.35)
    b.railing([(-(HX - HY) + 0.5, -(HY - 0.25)), ((HX - HY) - 0.5, -(HY - 0.25))], 0.35)
    for sy in (-1, 1):
        b.box((-3.5, sy * (HY - 1.0) - 0.06, H - 0.42), (3.5, sy * (HY - 1.0) + 0.06, H - 0.35), "CT_Emissive")
    lift_shaft(b, 0.0, H, SHAFT_HL, SHAFT_HW)
    stack_ring(b, H - 0.2, SHAFT_HL, SHAFT_HW)
    b.socket("Stack", (0, 0, H), 0)
    return b.build(col)


# ---------------------------------------------------------------- junction and turnaround
def hub_body(b, radius, seg, rot):
    """Shared junction/turnaround housing round the tube level: concrete plinth, battered steel skirt,
    glass wall band with mullions, light upper band, sloped roof with beacon and vents, and inside a
    floor at deck height with a turntable carrying both lane rails. Returns (glass_lo, glass_hi, top)."""
    Z = axis_frame("Z")
    smooth = seg > 12

    def poly(r):
        return circle(r, seg, rot)

    lo, hi = TUBE_Z - R - 0.8, TUBE_Z + R + 0.8
    b.loft(Z, [(0.0, poly(radius + 1.0)), (0.3, poly(radius + 1.0)), (0.45, poly(radius + 0.9))], "CT_Concrete")
    b.loft(Z, [(0.45, poly(radius + 0.7)), (lo - 0.3, poly(radius + 0.15))], "CT_Steel_Dark", smooth=smooth)
    b.loft(Z, [(lo - 0.3, poly(radius + 0.25)), (lo, poly(radius + 0.25))], "CT_Paint_Orange", smooth=smooth)
    b.ring("Z", radius - 0.1, radius - 0.04, lo, hi, "CT_Glass", seg=seg, rot=rot)
    for zt in (lo + (hi - lo) / 3, lo + 2 * (hi - lo) / 3):
        b.ring("Z", radius - 0.12, radius + 0.06, zt - 0.08, zt + 0.08, "CT_Steel_Dark", seg=seg, rot=rot)
    b.loft(Z, [(hi, poly(radius)), (hi + 1.2, poly(radius))], "CT_Paint_Light", smooth=smooth)
    b.loft(Z, [(hi + 1.2, poly(radius + 0.35)), (hi + 1.5, poly(radius + 0.35))], "CT_Steel_Dark", smooth=smooth)
    b.loft(Z, [(hi + 1.5, poly(radius + 0.1)), (hi + 4.0, poly(radius * 0.55))], "CT_Steel_Dark", smooth=smooth)
    top = hi + 4.0
    b.cyl("Z", radius * 0.25, top, top + 0.5, "CT_Paint_Orange", seg=32)
    b.cyl("Z", 0.35, top + 0.5, top + 1.1, "CT_Steel_Dark", seg=16)
    b.ellipsoid((0, 0, top + 1.1), (0.4, 0.4, 0.4), "CT_Emissive", half_above=0.0, segs=(16, 8))
    for k in range(2):
        a = math.pi / 3 + k * math.pi
        x, y = radius * 0.75 * math.cos(a), radius * 0.75 * math.sin(a)
        zr = hi + 1.5 + 2.5 * (1 - (0.75 - 0.55) / 0.45) - 0.4
        b.cyl("Z", 0.45, zr, top + 0.6, "CT_Steel", center=(x, y, 0), seg=16)
        b.cyl("Z", 0.62, top + 0.6, top + 0.75, "CT_Steel_Dark", center=(x, y, 0), seg=16)
    n_mull = seg if seg <= 12 else 32
    for k in range(n_mull):
        a = (rot + TAU * k / n_mull) if seg <= 12 else TAU * (k + 0.5) / n_mull
        x, y = radius * math.cos(a), radius * math.sin(a)
        mat, size = ("CT_Paint_Orange", 0.45) if seg <= 12 else ("CT_Steel_Dark", 0.18)
        b.beam((x, y, lo - 0.3), (x, y, hi + 1.2), size, size, mat, up=(math.cos(a), math.sin(a), 0))
    # interior: columns, floor at deck height, turntable with both lane rails
    tz = TUBE_Z + DECK_Z
    for k in range(8):
        a = TAU * k / 8 + rot
        x, y = radius * 0.62 * math.cos(a), radius * 0.62 * math.sin(a)
        b.ibeam((x, y, 0.45), (x, y, tz - 0.5), 0.5, 0.5, "CT_Steel_Dark", up=(math.cos(a), math.sin(a), 0))
    b.holed_plate(poly(radius - 0.15), radius - 2.2, tz - 0.5, tz, "CT_Steel_Dark", seg=96)
    tr = radius - 2.3
    b.cyl("Z", tr, tz - 0.3, tz, "CT_Steel", seg=SEG)
    b.ring("Z", tr - 0.25, tr + 0.1, tz - 0.3, tz + 0.06, "CT_Paint_Orange", seg=SEG)
    for sy in (-1, 1):
        b.box((-(tr - 0.3), sy * LANE_Y - RAIL_HW, tz), (tr - 0.3, sy * LANE_Y + RAIL_HW, tz + (RAIL_TOP - DECK_Z)), "CT_Steel")
    b.cyl("Z", 1.2, tz, tz + 0.4, "CT_Steel_Dark", seg=32)
    b.bolt_ring("Z", (0, 0, 0), 0.9, 16, tz + 0.4, size=0.06)
    for k in range(16):
        a = TAU * k / 16
        b.cyl("Z", 0.18, tz - 0.5, tz - 0.3, "CT_Steel_Dark", center=(tr * 0.95 * math.cos(a), tr * 0.95 * math.sin(a), 0), seg=12)
    return lo, hi, top


def build_junction(col):
    """4-way junction, origin at ground centre. Octagonal housing, flat faces toward the arms; tube
    connections 2 foundations out (+-16 m) on X and Y at TUBE_Z (sockets Tube0..3, counter-clockwise)."""
    b = Builder("SM_CargoTube_Junction", bevel=0.04)
    apothem = R + 2.5
    radius = apothem / math.cos(math.pi / 8)
    reach = 2 * GRID
    lo, hi, top = hub_body(b, radius, 8, math.pi / 8)
    for k, (along, s) in enumerate((("X", 1), ("Y", 1), ("X", -1), ("Y", -1))):
        tube_collar(b, s, apothem, reach, (0, 0, TUBE_Z), along)
        loc = (s * reach, 0, TUBE_Z) if along == "X" else (0, s * reach, TUBE_Z)
        b.socket(f"Tube{k}", loc, 90 * k)
    for k in range(4):
        a = math.pi / 4 + k * math.pi / 2
        n = Vector((math.cos(a), math.sin(a), 0))
        b.lamp(n * (apothem + 0.12) + Vector((0, 0, hi + 0.6)), (0.35, 0.35, 0.35), tuple(n))
    a = math.pi / 4
    n = Vector((math.cos(a), math.sin(a), 0))
    b.ladder(n * (apothem + 0.6) + Vector((0, 0, 0.45)), hi + 1.5, n)
    return b.build(col)


def build_turnaround(col):
    """End-of-line turnaround, origin at ground centre. One connection at -X, 2 foundations out. A pod rolls
    onto the turntable in one lane, turns 180 degrees, and leaves in the other."""
    b = Builder("SM_CargoTube_Turnaround", bevel=0.04)
    radius = R + 2.5
    reach = 2 * GRID
    lo, hi, top = hub_body(b, radius, SEG, 0.0)
    for k in range(24):
        a = TAU * (k + 0.5) / 24
        if abs(a - math.pi) < math.radians(48):
            continue
        n = Vector((math.cos(a), math.sin(a), 0))
        b.beam(n * (radius + 0.2) + Vector((0, 0, 0.9)), n * (radius + 0.12) + Vector((0, 0, lo - 0.3)), 0.16, 0.35, "CT_Paint_Orange", up=tuple(n))
        b.beam(n * (radius + 0.05) + Vector((0, 0, hi)), n * (radius + 0.05) + Vector((0, 0, hi + 1.2)), 0.16, 0.3, "CT_Paint_Orange", up=tuple(n))
    dz, dr, dh = hi + 2.6, radius * 0.5, 2.8
    b.ellipsoid((0, 0, dz), (dr, dr, dh), "CT_Glass", half_above=0.0)
    for k in range(12):
        a = TAU * k / 12
        pts = [Vector(((dr + 0.04) * math.cos(t) * math.cos(a), (dr + 0.04) * math.cos(t) * math.sin(a), dz + (dh + 0.04) * math.sin(t)))
               for t in [math.radians(v) for v in range(0, 91, 10)]]
        for p, q in zip(pts, pts[1:]):
            b.beam(p, q, 0.14, 0.1, "CT_Steel_Dark")
    b.ring("Z", dr - 0.05, dr + 0.4, dz - 0.15, dz + 0.05, "CT_Paint_Orange")
    tube_collar(b, -1, radius - 0.2, reach, (0, 0, TUBE_Z))
    b.ladder(Vector((0, -(radius + 0.6), 0.45)), hi + 1.5, (0, -1, 0))
    for ang in (150, 210):
        a = math.radians(ang)
        n = Vector((math.cos(a), math.sin(a), 0))
        b.lamp(n * (radius + 0.12) + Vector((0, 0, hi + 0.6)), (0.35, 0.35, 0.35), tuple(n))
    b.socket("Tube0", (-reach, 0, TUBE_Z), 180)
    return b.build(col)


# ---------------------------------------------------------------- export
def export(obj):
    """Writes obj to Export/<name>.fbx for UE. UE's FBX importer flips Y on these files (seen 2026-11-18:
    StationBase came in at Y -405..987 instead of -987..405), so a temporary copy mirrored on Y, with
    faces reversed and sockets mirrored, is what gets exported. The manifest stays in true UE coordinates."""
    out = os.path.join(EXPORT, obj.name + ".fbx")
    me_ue = obj.data.copy()
    bm = bmesh.new()
    bm.from_mesh(me_ue)
    bmesh.ops.transform(bm, matrix=Matrix.Diagonal((1.0, -1.0, 1.0, 1.0)), verts=bm.verts)
    bmesh.ops.reverse_faces(bm, faces=bm.faces)
    bm.to_mesh(me_ue)
    bm.free()
    held = {c: c.name for c in obj.children}
    for c in obj.children:            # free the plain names for the export copy
        c.name = c.name + "__held"
    real_name = obj.name
    obj.name = real_name + "__held"
    tmp = bpy.data.objects.new(real_name, me_ue)
    bpy.context.scene.collection.objects.link(tmp)
    temps = [tmp]
    sockets = {}
    for c, n in held.items():
        sname = n.split("__", 1)[1]
        e = bpy.data.objects.new(sname, None)
        e.location = (c.location.x, -c.location.y, c.location.z)
        e.rotation_euler = (0, 0, -c.rotation_euler.z)
        e.parent = tmp
        bpy.context.scene.collection.objects.link(e)
        temps.append(e)
        sockets[sname] = {"location_cm": [round(v * 100, 1) for v in c.location],
                          "yaw_deg": round(math.degrees(c.rotation_euler.z), 1)}
    for o in bpy.context.view_layer.objects:
        o.select_set(o in temps)
    bpy.context.view_layer.objects.active = tmp
    bpy.ops.export_scene.fbx(filepath=out, use_selection=True, object_types={"MESH", "EMPTY"},
                             global_scale=1.0, apply_unit_scale=True, apply_scale_options="FBX_SCALE_NONE",
                             axis_forward="X", axis_up="Z", mesh_smooth_type="FACE", add_leaf_bones=False,
                             use_mesh_modifiers=True, bake_space_transform=False)
    for o in temps:
        bpy.data.objects.remove(o)
    bpy.data.meshes.remove(me_ue)
    obj.name = real_name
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


def human(col, loc):
    b = Builder("ScaleRef_Human_1_8m", bevel=0)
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



def place_support(A, col, x, y, yaw=0.0):
    base_top = 0.3 * SUP_S
    place(A["SM_CargoTube_SupportBase"], col, (x, y, 0), yaw)
    place(A["SM_CargoTube_SupportPole"], col, (x, y, base_top), yaw, (1, 1, TUBE_Z - 3.8 * SUP_S - base_top))
    place(A["SM_CargoTube_SupportCradle"], col, (x, y, TUBE_Z), yaw)


def place_run(A, col, start, yaw, length):
    """Tube run of `length` metres from start, made of SEG_L segments."""
    d = Vector((math.cos(math.radians(yaw)), math.sin(math.radians(yaw)), 0))
    for i in range(int(round(length / SEG_L))):
        place(A["SM_CargoTube_Segment"], col, Vector(start) + d * (SEG_L * i), yaw)


def place_pod(A, col, along_start, yaw, dist, lane, z=None):
    d = Vector((math.cos(math.radians(yaw)), math.sin(math.radians(yaw)), 0))
    side = Vector((-d.y, d.x, 0))
    place(A["SM_CargoTube_Pod"], col, Vector(along_start) + d * dist + side * (lane * LANE_Y), yaw)


def place_station(A, col, x, tube_y, modules=1):
    """Station hung on the +Y side of a tube running along X at y = tube_y."""
    z = TUBE_Z - R
    place(A["SM_CargoTube_StationBase"], col, (x, tube_y + ST_SIDE, z))
    for i in range(modules):
        place(A["SM_CargoTube_StationModule"], col, (x, tube_y + ST_SIDE, z + ST_H + 8.0 * i))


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
            "segment_length_cm": SEG_L * 100, "lane_centre_cm": [0, round(LANE_Y * 100, 1), 0],
            "rail_top_z_cm": round(RAIL_TOP * 100, 1), "deck_top_z_cm": round(DECK_Z * 100, 1),
            "support_tube_centre_height_cm": TUBE_Z * 100,
            "support_pole": "SM_CargoTube_SupportPole is 100 cm tall: scale Z to "
                            f"(tube centre height - {round(3.8 * SUP_S * 100 + 0.3 * SUP_S * 100, 1)} cm), base top at {round(0.3 * SUP_S * 100, 1)} cm",
            "meshes": {}}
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

    reach = 2 * GRID
    c_tube = new_col("Shot_Tube")
    place_run(A, c_tube, (0, 0, TUBE_Z), 0, 24)
    place_support(A, c_tube, 4, 0)
    place_support(A, c_tube, 20, 0)
    place_pod(A, c_tube, (0, 0, TUBE_Z), 0, 8, 1)
    place_pod(A, c_tube, (0, 0, TUBE_Z), 0, 17, -1)
    human(c_tube, (12, -11, 0))

    c_support = new_col("Shot_Support")
    place_support(A, c_support, 0, 0)
    human(c_support, (3.5, -5.5, 0))

    c_pod = new_col("Shot_Pod")
    place(A["SM_CargoTube_Pod"], c_pod, (0, 0, 0.3 - RAIL_TOP), 0)
    human(c_pod, (1.5, -4.0, 0))

    c_station = new_col("Shot_Station")
    place_run(A, c_station, (-16, 0, TUBE_Z), 0, 32)
    place_support(A, c_station, -12, 0)
    place_support(A, c_station, 12, 0)
    place_station(A, c_station, 0, 0, modules=1)
    place_pod(A, c_station, (0, 0, TUBE_Z), 180, 0, -1)
    human(c_station, (6, 9, 0))

    c_junction = new_col("Shot_Junction")
    place(A["SM_CargoTube_Junction"], c_junction, (0, 0, 0))
    for k in range(4):
        yaw = 90 * k
        d = Vector((math.cos(math.radians(yaw)), math.sin(math.radians(yaw)), 0))
        place_run(A, c_junction, d * reach + Vector((0, 0, TUBE_Z)), yaw, 8)
    place_pod(A, c_junction, (reach, 0, TUBE_Z), 0, 4, 1)
    human(c_junction, (14, -14, 0))

    c_turn = new_col("Shot_Turnaround")
    place(A["SM_CargoTube_Turnaround"], c_turn, (0, 0, 0))
    place_run(A, c_turn, (-reach, 0, TUBE_Z), 180, 16)
    place_support(A, c_turn, -26, 0)
    human(c_turn, (-14, -14, 0))

    c_hero = new_col("Shot_Overview")
    place(A["SM_CargoTube_Junction"], c_hero, (0, 0, 0))
    place_run(A, c_hero, (reach, 0, TUBE_Z), 0, 40)
    place_station(A, c_hero, 36, 0, modules=1)
    place_run(A, c_hero, (-reach, 0, TUBE_Z), 180, 24)
    place(A["SM_CargoTube_Turnaround"], c_hero, (-40 - reach, 0, 0), 180)
    place_run(A, c_hero, (0, reach, TUBE_Z), 90, 24)
    place(A["SM_CargoTube_Turnaround"], c_hero, (0, 40 + reach, 0), 90)
    place_run(A, c_hero, (0, -reach, TUBE_Z), -90, 12)
    for x in (24, 48):
        place_support(A, c_hero, x, 0)
    place_support(A, c_hero, -28, 0)
    place_support(A, c_hero, 0, 28, 90)
    place_pod(A, c_hero, (reach, 0, TUBE_Z), 0, 6, 1)
    place_pod(A, c_hero, (reach, 0, TUBE_Z), 0, 28, -1)
    place_pod(A, c_hero, (-reach, 0, TUBE_Z), 180, 12, 1)
    place_pod(A, c_hero, (0, reach, TUBE_Z), 90, 10, -1)
    human(c_hero, (14, -14, 0))

    assets_col.hide_render = True
    cam = setup_render()
    only = os.environ.get("CT_ONLY", "")
    shots = [
        (c_tube, "01_tube_and_supports", dict(direction=(0.75, -1.0, 0.45), fill=0.8)),
        (c_tube, "02_tube_section", dict(direction=(-1, 0, 0), res=(1000, 1000), ortho=2 * R + 5, target=(0, 0, TUBE_Z - 1.5))),
        (c_support, "03_support", dict(direction=(1.0, -0.8, 0.4), res=(1200, 1200), fill=0.75)),
        (c_pod, "04_pod", dict(direction=(1.0, -1.1, 0.5), fill=0.75)),
        (c_station, "05_station_on_tube", dict(direction=(0.7, 1.0, 0.45), res=(1400, 1200), fill=0.62)),
        (c_station, "06_station_tube_side", dict(direction=(0.45, -1.0, 0.3), res=(1400, 1000), fill=0.6)),
        (c_junction, "07_junction", dict(direction=(0.8, -1.0, 0.7), fill=0.7)),
        (c_turn, "08_turnaround", dict(direction=(0.6, -1.0, 0.55), fill=0.75)),
        (c_hero, "09_overview", dict(direction=(0.55, -1.0, 0.7), lens=35, fill=0.72)),
    ]
    if not only:
        for f in os.listdir(PREVIEWS):
            if f.endswith(".png"):
                os.remove(os.path.join(PREVIEWS, f))
    for col_, name, kw in shots:
        if not only or only in name:
            shot(cam, col_, name, **kw)

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "CargoTubeModels.blend"))
log("done")
