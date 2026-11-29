# CargoTube Network models, built headlessly in Blender 5.x:
#   blender -b --factory-startup --python Art/Models/build_cargotube_models.py [-- --no-render]
#   (env CT_ONLY=<name part> renders just the matching preview shots)
#   blender -b --factory-startup --python Art/Models/build_cargotube_models.py -- --icons
#   renders only the build menu icons (Art/Icons/Export/IC_*_256.png and _64.png), no FBX export or previews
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
#   Tube: two lanes side by side (no divider since 2026-11-26), pod centres at (Y = +-LANE_Y, Z = 0) in tube space,
#         floating in the open tube (no deck) on two tiers at Z = +-TIER_Z, electric rods on both side walls
#         (inside and out) at each tier height.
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
ICONS_ONLY = "--icons" in sys.argv
RENDER = "--no-render" not in sys.argv and not ICONS_ONLY
ICONS = os.path.join(REPO, "Art", "Icons", "Export")
SAMPLES = int(os.environ.get("CT_SAMPLES", 96))
# Tube segment look. D is the shipped look (picked 2026-11-30; the old dark ring every metre strobed on a
# 16 m tube). CT_TUBE_STYLE=A|B|C|D renders another look into Previews/Variants/<style>/ and exports nothing,
# so the shipped FBX and previews stay untouched.
#   A old: dark 10 cm ring with bolts every metre, all glass
#   B quiet rings: one thin steel ring per metre, no dark band, no bolts
#   C sparse heavy rings: 4 m segment (preview only, the C++ constant is NOT changed) with one big ring each
#   D panelled: opaque light panels top and bottom, glass window bands on both sides, thin window mullions
SHIPPED_TUBE_STYLE = "D"
VARIANT = os.environ.get("CT_TUBE_STYLE", "").upper()
TUBE_STYLE = VARIANT or SHIPPED_TUBE_STYLE
if VARIANT:
    PREVIEWS = os.path.join(HERE, "Previews", "Variants", VARIANT)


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
if TUBE_STYLE == "C":
    SEG_L = 4.0
LANE_Y = constant("LaneOffsetCm") / 100.0        # lane centre off the axis
POD_R = constant("PodDiameterCm") / 200.0        # pod body radius
POD_L = constant("PodLengthCm") / 100.0          # pod length, nose to nose
ST_L = constant("StationLengthCm") / 100.0       # station footprint: along the tube
ST_D = constant("StationDepthCm") / 100.0        #                    away from the tube
ST_H = constant("StationHeightCm") / 100.0       #                    height
ST_GAP = constant("StationGapCm") / 100.0
ST_SIDE = R + ST_D / 2 + ST_GAP                  # station centre to tube axis (ACargoTubeStation::SideOffsetCm)

R_IN = R - 0.25                                  # clear inner radius (inside the ribs)
GLASS_IN, GLASS_OUT = R_IN + 0.05, R_IN + 0.13   # glass zone (ribs, stringers and the deck are sized to it)
GLASS_R = (GLASS_IN + GLASS_OUT) / 2             # the glass itself: ONE single-sided surface (CT_Glass two-sided)
POD_SR = POD_R / 1.2                             # pod model is designed at 1.2 m radius, then scaled
RAIL_TOP = -POD_R - 0.2 * POD_SR                 # old rail top, now only the pod skid level and a manifest value
try:                                             # two pod tiers per lane, at axis +- this (constants, else 230)
    TIER_Z = constant("PodTierOffsetCm") / 100.0
except RuntimeError:
    TIER_Z = 2.30
ROD_R = 0.33                                     # electric rod radius (inside and outside rods)
ROD_RI = R_IN - 0.03 - 0.14 - ROD_R              # inner rods: distance from the axis, 14 cm clear of the rib
ROD_RO = R + 0.03 + ROD_R                        # outer rods: distance from the axis, 5 cm clear of the rib crest


def rod_spots(rr):
    """(y, z) of the rods on the +Y wall at distance rr from the axis, one per pod tier."""
    return [(math.sqrt(rr ** 2 - TIER_Z ** 2), sz * TIER_Z) for sz in (-1, 1)]


ROD_GLOW = (0.04, 0.12)                          # glow strip half thickness / half height, 3 cm into the rod
ROD_REACH = rod_spots(ROD_RO)[0][0] + ROD_R + 2 * ROD_GLOW[0] - 0.03   # outer rods' farthest Y (glow strip face)
ST_GAP_NEED = math.ceil((ROD_REACH + 0.10 - R) * 20) / 20              # station face 10 cm past it, 5 cm steps
if ST_GAP < ST_GAP_NEED:
    print(f"[ctn] WARNING StationGapCm {ST_GAP * 100:.0f} < {ST_GAP_NEED * 100:.0f} needed to clear the outer rods; "
          f"the art uses {ST_GAP_NEED * 100:.0f}. Set StationGapCm = {ST_GAP_NEED * 100:.0f}.", flush=True)
    ST_GAP = ST_GAP_NEED
    ST_SIDE = R + ST_D / 2 + ST_GAP
DECK_Z = RAIL_TOP - 0.35                         # deck top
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
    "CT_Fluid":        ((0.03, 0.32, 0.55), 0.0, 0.06, "fluid"),   # liquid seen through glass (fluid station/module/pod)
}


# Surface wear, shared with the game (Scripts/create_assets.py samples the same texture, world-space triplanar,
# GRIME_TILE_M metres per repeat): R = large blotches, G = vertical rain streaks, B = fine speckle. Each slot
# says how dirty it gets; dirt pulls the colour toward GRIME_RGB (so it darkens paint and dusts dark steel),
# roughens it, and the speckle breaks up the flat colour a little everywhere.
TEXTURES = os.path.join(HERE, "Textures")
GRIME_PNG = os.path.join(TEXTURES, "T_CT_Grime.png")
GRIME_TILE_M = 4.0
GRIME_RGB = (0.16, 0.14, 0.11)
GRIME_AMOUNT = {"CT_Paint_Orange": 0.55, "CT_Paint_Light": 0.45, "CT_Steel": 0.45, "CT_Steel_Dark": 0.5,
                "CT_Concrete": 0.7, "CT_Rubber": 0.25, "CT_Hazard": 0.5}


def make_grime_texture(size=1024, seed=7):
    """Tileable grime mask (see above), made with periodic FFT-filtered noise so it repeats seamlessly."""
    import numpy as np
    rng = np.random.default_rng(seed)
    f = np.fft.fftfreq(size) * size

    def noise(cx, cy):
        w = np.fft.fft2(rng.standard_normal((size, size)))
        g = np.exp(-(f[None, :] ** 2) / (2 * cx ** 2) - (f[:, None] ** 2) / (2 * cy ** 2))
        n = np.real(np.fft.ifft2(w * g))
        return (n - n.min()) / (n.max() - n.min())

    def smooth(e0, e1, x):
        t = np.clip((x - e0) / (e1 - e0), 0, 1)
        return t * t * (3 - 2 * t)

    blot = smooth(0.42, 0.78, 0.6 * noise(3, 3) + 0.4 * noise(14, 14))
    streak = smooth(0.55, 0.9, noise(70, 2.5)) * smooth(0.3, 0.7, noise(4, 4))   # rows = V = world Z on walls
    speck = 0.6 * noise(160, 160) + 0.4 * smooth(0.6, 0.95, noise(60, 60))
    img = np.stack([blot, streak, speck, np.ones_like(blot)], axis=-1).astype(np.float32)
    os.makedirs(TEXTURES, exist_ok=True)
    im = bpy.data.images.new("T_CT_Grime", size, size, alpha=True, float_buffer=False)
    im.colorspace_settings.name = "Non-Color"
    im.pixels.foreach_set(img[::-1].ravel())                                 # Blender rows run bottom-up
    im.filepath_raw = GRIME_PNG
    im.file_format = "PNG"
    im.save()
    return im


def add_grime(nt, bs, col, rough, amount):
    """Preview version of the game's wear: box-projected grime texture on object coordinates."""
    N = nt.nodes
    L = nt.links.new
    tc = N.new("ShaderNodeTexCoord")
    mp = N.new("ShaderNodeMapping")
    mp.inputs["Scale"].default_value = (1 / GRIME_TILE_M,) * 3
    L(tc.outputs["Object"], mp.inputs["Vector"])
    tex = N.new("ShaderNodeTexImage")
    tex.image = GRIME_IMG
    tex.projection = "BOX"
    tex.projection_blend = 0.3
    L(mp.outputs["Vector"], tex.inputs["Vector"])
    sep = N.new("ShaderNodeSeparateColor")
    L(tex.outputs["Color"], sep.inputs["Color"])
    geo = N.new("ShaderNodeNewGeometry")
    nsep = N.new("ShaderNodeSeparateXYZ")
    L(geo.outputs["Normal"], nsep.inputs["Vector"])

    def math(op, a, b=None, clamp=False):
        m = N.new("ShaderNodeMath")
        m.operation = op
        m.use_clamp = clamp
        for i, v in enumerate((a, b)):
            if v is None:
                continue
            if isinstance(v, (int, float)):
                m.inputs[i].default_value = v
            else:
                L(v, m.inputs[i])
        return m.outputs[0]

    wall = math("SUBTRACT", 1.0, math("ABSOLUTE", nsep.outputs["Z"]))                 # streaks only on walls
    dirt = math("MULTIPLY", math("ADD", math("MULTIPLY", sep.outputs["Red"], 0.65),
                                 math("MULTIPLY", math("MULTIPLY", sep.outputs["Green"], wall), 0.7), clamp=True), amount)
    mix = N.new("ShaderNodeMix")
    mix.data_type = "RGBA"
    mix.inputs["A"].default_value = (*col, 1)
    mix.inputs["B"].default_value = (*GRIME_RGB, 1)
    L(dirt, mix.inputs["Factor"])
    vary = math("ADD", 0.9, math("MULTIPLY", sep.outputs["Blue"], 0.2))
    mul = N.new("ShaderNodeMix")
    mul.data_type = "RGBA"
    mul.blend_type = "MULTIPLY"
    mul.inputs["Factor"].default_value = 1.0
    L(mix.outputs["Result"], mul.inputs["A"])
    L(vary, mul.inputs["B"])
    L(mul.outputs["Result"], bs.inputs["Base Color"])
    r = math("ADD", math("ADD", rough, math("MULTIPLY", dirt, 0.3)), math("MULTIPLY", math("SUBTRACT", sep.outputs["Blue"], 0.5), 0.12), clamp=True)
    L(r, bs.inputs["Roughness"])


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
    elif extra == "fluid":                                     # a faint glow so it reads through the glass
        bs.inputs["Emission Color"].default_value = (*col, 1)
        bs.inputs["Emission Strength"].default_value = 0.6
    elif name in GRIME_AMOUNT:
        add_grime(nt, bs, col, rough, GRIME_AMOUNT[name])
    return m


# ---------------------------------------------------------------- geometry helpers
class Frame:
    """Local frame: u along ex, v along ey, w along ez."""

    def __init__(self, origin, ex, ey, ez):
        self.o, self.ex, self.ey, self.ez = Vector(origin), Vector(ex), Vector(ey), Vector(ez)

    def __call__(self, u, v, w):
        return self.o + self.ex * u + self.ey * v + self.ez * w


def axis_frame(axis, center=(0, 0, 0)):
    """Frame along an axis. "ZY": vertical with ey = +Y and ez = -X, the cross-section a built vertical cargo tube
    gets in game (lane right = world Y, up = dir x right: ACargoTubeBuildable::LaneRight), so a vertical collar's
    divider lines up with the tube on it."""
    if axis == "ZY":
        return Frame(center, (0, 0, 1), (0, 1, 0), (-1, 0, 0))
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
    def __init__(self, name, bevel=0.025, scale=None, bevel_segments=2):
        self.name = name
        self.scale = scale  # (sx, sy, sz) applied to the finished geometry and sockets, before the bevel
        self.bevel = bevel
        self.bevel_segments = bevel_segments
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

    def prism(self, axis, profile, u0, u1, mat, center=(0, 0, 0), nlen=1, smooth=False, caps=True):
        secs = [(u0 + (u1 - u0) * i / nlen, profile) for i in range(nlen + 1)]
        self.loft(axis_frame(axis, center), secs, mat, smooth, caps)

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

    def shell(self, axis, r, u0, u1, mat, center=(0, 0, 0), seg=SEG, nlen=1, arc=None, rot=0.0):
        """ONE open surface of radius r (a number or a callable of angle) round axis, faces pointing away
        from the axis, no thickness and no end caps. Used for glass: a closed glass slab renders two
        translucent layers per wall and reads twice as opaque."""
        bm, fr = self.bm, axis_frame(axis, center)
        rf = r if callable(r) else (lambda a, rr=r: rr)
        full = arc is None
        a0, a1 = (0.0, TAU) if full else arc
        na = seg if full else max(2, int(round(seg * (a1 - a0) / TAU)))
        angs = [rot + a0 + (a1 - a0) * k / na for k in range(na if full else na + 1)]
        grid = [[bm.verts.new(fr(u0 + (u1 - u0) * i / nlen, rf(a) * math.cos(a), rf(a) * math.sin(a))) for a in angs]
                for i in range(nlen + 1)]
        m = len(angs)
        faces = []
        for a, b in zip(grid, grid[1:]):
            for k in range(m if full else m - 1):
                j = (k + 1) % m
                faces.append(bm.faces.new((a[k], a[j], b[j], b[k])))   # outward for a right-handed frame
        idx = self._mi(mat)
        for f in faces:
            f.material_index = idx
            f.smooth = seg > 12 and not callable(r)

    def sheet(self, p0, p1, up, height, mat, normal, nlen=1):
        """ONE flat quad strip from p0 to p1 (bottom edge), `height` tall along `up`, facing `normal`.
        Single-sided glass pane (see shell)."""
        p0, p1, upv = Vector(p0), Vector(p1), Vector(up).normalized() * height
        bm = self.bm
        lo = [bm.verts.new(p0 + (p1 - p0) * (i / nlen)) for i in range(nlen + 1)]
        hi = [bm.verts.new(v.co + upv) for v in lo]
        faces = []
        for i in range(nlen):
            f = bm.faces.new((lo[i], lo[i + 1], hi[i + 1], hi[i]))
            f.normal_update()
            if f.normal.dot(Vector(normal)) < 0:
                f.normal_flip()
            faces.append(f)
        idx = self._mi(mat)
        for f in faces:
            f.material_index = idx
            f.smooth = False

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
            mod.segments = self.bevel_segments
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


def tube_inside(b, fr, u0, u1, nx=1, joints=True, caps=True):
    """Open tube interior between u0 and u1 along frame fr (tube space): no deck, the pods float. One
    electric rod per side wall at pod-centre height with a glow strip facing the lane. No lane divider: the glass
    sheet down the middle, its top and bottom rails, the posts and the lane lights hung on it were removed (user ask
    2026-11-26). `joints` is kept for the callers but no longer adds anything.
    caps=False leaves the long parts open at u0/u1, for the tiled segment: a cap there would sit exactly on
    the neighbouring segment's cap. Parts that sit on each other overlap by 1-2 cm instead of touching, and
    strips stand 2 cm proud, so no two surfaces are coplanar."""
    L = u1 - u0

    def sec(prof):
        return [(u0 + L * i / nx, prof) for i in range(nx + 1)]

    def lft(prof, mat, smooth=False):
        b.loft(fr, sec(prof), mat, smooth=smooth, caps=caps)

    for s in (-1, 1):                                                                               # wall rods
        for y, z in rod_spots(ROD_RI):                                                              # one per tier
            rod_run(lft, s * y, z, -s)                                                             # glow faces the lane


def rod_run(lft, y, z, face):
    """One electric rod along the frame at (y, z) with its glow strip on the side facing `face` (+-1 in Y).
    Both use the caller's loft sections, so on a bent spline the strip deforms with the rod and never drifts."""
    lft([(y + px, z + py) for px, py in circle(ROD_R, 20)], "CT_Steel", smooth=True)
    gt, gh = ROD_GLOW
    lft(rect(gt, gh, y + face * (ROD_R + gt - 0.03), z), "CT_Emissive")


def tube_outer_rods(b, fr, u0, u1, nx=1, caps=True):
    """The same rods outside the tube, two per side at the tier heights, glow facing outward."""
    L = u1 - u0

    def lft(prof, mat, smooth=False):
        b.loft(fr, [(u0 + L * i / nx, prof) for i in range(nx + 1)], mat, smooth=smooth, caps=caps)

    for s in (-1, 1):
        for y, z in rod_spots(ROD_RO):
            rod_run(lft, s * y, z, s)


def rod_brackets(b, fr, u, w=0.12):
    """Brackets at u along fr (on a rib), running radially: inner rods out into the rib (ends 5 cm past its
    inner face R_IN - 0.03, all corners inside the rib and the glass), outer rods in from 13 cm under the rib
    crest. Each bracket starts at its rod's centre."""
    for s in (-1, 1):
        for rr, r_rib in ((ROD_RI, R_IN + 0.02), (ROD_RO, R - 0.15)):
            for y, z in rod_spots(rr):
                k = r_rib / rr
                b.beam(fr(u, s * y, z), fr(u, s * y * k, z * k), 0.4, w, "CT_Steel_Dark", up=tuple(fr.ex))


def tube_collar(b, s, u_inner, u_outer, center=(0, 0, 0), along="X"):
    """Tube stub from a building wall (u_inner) out to its connection face (u_outer) on the 8 m grid,
    with a framed portal at the wall and a half rib at the connection face (mates with a tube rib)."""
    lo, hi = sorted((s * u_inner, s * u_outer))
    fr = axis_frame(along, center)
    b.shell(along, GLASS_R, lo, hi, "CT_Glass", center)
    tube_inside(b, fr, lo, hi, joints=False)
    tube_outer_rods(b, fr, lo, hi)
    for u in (s * (u_inner + 0.4), s * (u_outer - 0.06)):   # rod brackets into the portal ring and the half rib
        rod_brackets(b, fr, u)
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
    b.sheet(a + n * 0.01 + Vector((0, 0, z0)), c + n * 0.01 + Vector((0, 0, z0)), (0, 0, 1), z1 - z0, "CT_Glass", n)   # one pane
    for z in (z0, z1):
        b.beam(a + n * 0.04 + Vector((0, 0, z)), c + n * 0.04 + Vector((0, 0, z)), 0.12, 0.14, "CT_Steel_Dark")
    for i in range(mullions + 2):
        p = a + (c - a) * (i / (mullions + 1)) + n * 0.04
        b.beam(p + Vector((0, 0, z0)), p + Vector((0, 0, z1)), 0.12, 0.1, "CT_Steel_Dark", up=tuple(n))
    b.beam(a + n * 0.12 + Vector((0, 0, z0 - 0.05)), c + n * 0.12 + Vector((0, 0, z0 - 0.05)), 0.3, 0.06, "CT_Paint_Orange")


def rrect(hw, hh, r, n=8):
    """Rounded rectangle (half width hw, half height hh, corner radius r), counter-clockwise, convex."""
    pts = []
    for cx, cy, a0 in ((hw - r, hh - r, 0.0), (-(hw - r), hh - r, math.pi / 2),
                       (-(hw - r), -(hh - r), math.pi), (hw - r, -(hh - r), 1.5 * math.pi)):
        pts += [(cx + r * math.cos(a0 + math.pi / 2 * k / n), cy + r * math.sin(a0 + math.pi / 2 * k / n)) for k in range(n + 1)]
    return pts


def conveyor_port(b, x, y_face, z, tag, sign=1, role=None):
    """Vanilla-style belt port on a wall whose footprint edge is y = y_face (sign = outward Y; the wall face is
    55 cm in). Everything is rounded: a rounded-rectangle housing standing out of the wall, a narrower orange
    bezel stepped in front of it, a rubber liner round the opening, black strip curtains clipped to the rounded
    opening, and a belt lip on rollers with a drum at its nose, at the connection height. The socket sits on
    the face at belt height, where the station puts its FGFactoryConnectionComponent.
    A pill light on the bezel shows the port's role: glow = output, hazard = input, hazard with a glowing
    centre = two-way (mode set in code), dark = unused. role ('in', 'out', 'both', 'off') defaults from the tag."""
    role = role or ("in" if tag.startswith("In") else "out" if tag.startswith("Out") else "both")

    def ys(a, c):
        return tuple(sorted((y_face - sign * a, y_face - sign * c)))

    zc = z + 0.42                                        # opening centre (opening runs z - 0.04 .. z + 0.88)
    C = (x, 0, zc)
    LW, LH, LR = 0.68, 0.46, 0.15                        # liner inner opening
    ring = lambda ri, ro, a, c, mat: b.ring("Y", pr(ri), pr(ro), *ys(a, c), mat, center=C, seg=128)
    ring(rrect(0.74, 0.52, 0.2), rrect(0.98, 0.78, 0.38), 0.6, 0.12, "CT_Steel_Dark")           # housing
    ring(rrect(0.75, 0.53, 0.21), rrect(0.88, 0.68, 0.32), 0.13, 0.02, "CT_Paint_Orange")       # bezel
    ring(rrect(LW, LH, LR), rrect(0.76, 0.54, 0.22), 0.5, 0.06, "CT_Rubber")                    # liner
    b.prism("Y", rrect(0.7, 0.48, 0.17), *ys(0.5, 0.46), "CT_Rubber", center=C)                 # dark back
    ra = ys(0.2, 0.2)[0]
    b.rod((x - LW, ra, zc + LH - 0.06), (x + LW, ra, zc + LH - 0.06), 0.025, "CT_Steel", seg=8)  # curtain rail
    n = 11
    for i in range(n):                                                                           # strip curtain
        dx = -LW + (i + 0.5) * (2 * LW / n)
        e = abs(dx) + 0.055 - (LW - LR)                   # outer edge of the strip into the corner arc
        top = zc + LH - (LR - math.sqrt(max(0.0, LR ** 2 - e ** 2)) if e > 0 else 0.0) - 0.03
        d = 0.17 + 0.025 * (i % 2)
        ca, cb = ys(d + 0.008, d - 0.008)
        b.box((x + dx - 0.055, ca, z + 0.05), (x + dx + 0.055, cb, top), "CT_Rubber")
    ea, eb = ys(0.48, 0.05)                                                                      # belt lip on rollers
    b.box((x - 0.6, ea, z - 0.07), (x + 0.6, eb, z - 0.01), "CT_Rubber")
    b.cyl("X", 0.03, x - 0.6, x + 0.6, "CT_Rubber", center=(0, y_face - sign * 0.05, z - 0.04), seg=16)   # nose drum
    for s_ in (-1, 1):
        b.cyl("X", 0.05, x + s_ * 0.6, x + s_ * 0.66, "CT_Steel", center=(0, y_face - sign * 0.05, z - 0.04), seg=16)
    for d in (0.12, 0.32):
        b.cyl("X", 0.045, x - 0.58, x + 0.58, "CT_Steel", center=(0, y_face - sign * d, z - 0.12), seg=12)
    la, lb = ys(0.028, 0.008)
    lamp_mat = {"out": "CT_Emissive", "off": "CT_Steel_Dark"}.get(role, "CT_Hazard")
    b.prism("Y", stadium(0.34, 0.045), la, lb, lamp_mat, center=(x, 0, zc + 0.6))                # role light
    if role == "both":
        la, lb = ys(0.012, 0.0)                          # glowing centre 4 mm proud of the pill
        b.prism("Y", stadium(0.1, 0.03), la, lb, "CT_Emissive", center=(x, 0, zc + 0.6))
    fa = ys(0.12, 0.12)[0]                                                                       # bolts round the housing face
    b.bolts_on_face([(x + bx, fa, zc + bz) for bx, bz in ((-0.93, 0.0), (0.93, 0.0), (-0.45, 0.73), (0.45, 0.73),
                                                         (-0.45, -0.73), (0.45, -0.73))],
                    (0, sign, 0), size=0.03, height=0.015)
    b.socket(f"Conveyor{tag}", (x, y_face, z), 90 if sign > 0 else -90)


def power_connector(b, x, y_face, z, sign=1):
    """Vanilla-style power connection on a wall whose footprint edge is y = y_face (wall face 55 cm in): round
    bolted plate, short body, stacked ribbed insulator discs and a yellow contact tip at the footprint edge,
    where the station puts its FGPowerConnectionComponent (wires attach there). Rounded warning sign beside it."""
    yw = y_face - sign * 0.56

    def seg(a, c, r, mat, n=24):
        lo, hi = sorted((yw + sign * a, yw + sign * c))
        b.cyl("Y", r, lo, hi, mat, center=(x, 0, z), seg=n)

    seg(0.0, 0.1, 0.38, "CT_Steel_Dark", 40)                                                     # plate
    seg(0.09, 0.12, 0.33, "CT_Steel_Dark", 40)                                                   # plate step
    b.bolt_ring("Y", (x, 0, z), 0.355, 6, yw + sign * 0.1, size=0.03, height=0.03, sign=sign, rot=math.pi / 6)
    seg(0.1, 0.24, 0.22, "CT_Steel_Dark", 32)                                                    # body
    seg(0.1, 0.14, 0.26, "CT_Paint_Orange", 32)                                                  # collar
    seg(0.24, 0.46, 0.11, "CT_Steel_Dark")                                                       # core
    for k in range(4):                                                                           # insulator discs
        a = 0.26 + 0.05 * k
        seg(a, a + 0.03, 0.2 - 0.015 * k, "CT_Paint_Light", 32)
    seg(0.46, 0.5, 0.13, "CT_Steel")                                                             # terminal
    seg(0.5, 0.56, 0.08, "CT_Hazard")                                                            # contact tip
    ws = (x + 0.62, 0, z)                                                                        # warning sign, clear of the cladding ribs
    b.prism("Y", rrect(0.15, 0.15, 0.05, 4), *sorted((yw + sign * 0.06, yw + sign * 0.11)), "CT_Hazard", center=ws)
    bolt = [(0.03, 0.1), (-0.05, -0.01), (0.0, -0.01), (-0.03, -0.1), (0.05, 0.01), (0.0, 0.01)]
    b.prism("Y", bolt, *sorted((yw + sign * 0.1, yw + sign * 0.115)), "CT_Steel_Dark", center=ws)
    b.socket("PowerConnection", (x, y_face, z), 90 if sign > 0 else -90)


# Pipe coupling sizes, taken from AdvancedFluidBuffer (Art/build_mesh.py), whose ports were fitted to a vanilla
# pipe end (outer radius ~65 cm): the pipe has to sit INSIDE the mouth, so the throat must clear 65 cm. The old
# port here had a 37 cm bore, half a pipe's size, so every pipe end swallowed it.
PIPE_REF_R = 0.65          # vanilla pipe end, outer radius
PIPE_THROAT_R = 0.73       # clear bore (146 cm)
PIPE_MOUTH_R = 0.75        # bore at the face (150 cm)
PIPE_LIP_R = 0.82          # contact lip round the mouth, flush with the face
PIPE_LEDGE_R = 0.83        # recessed bolt ledge starts here
PIPE_BOLT_PCD_R = 0.895    # 12 bolts on this circle
PIPE_FLANGE_R = 1.0        # flange rim (200 cm)
PIPE_FLANGE_T = 0.2        # flange depth
PIPE_RECESS = 0.07         # bolt ledge below the face
PIPE_NECK_R = 0.93         # collar between the wall plate and the flange
PIPE_PLATE_HW, PIPE_PLATE_HH = 1.14, 0.98   # wall plate half sizes (AFB housing 232 x 212, a little shorter here)
assert PIPE_REF_R < PIPE_THROAT_R < PIPE_MOUTH_R < PIPE_LIP_R < PIPE_LEDGE_R < PIPE_BOLT_PCD_R < PIPE_FLANGE_R


def pipe_port(b, x, y_face, z, tag, sign=1, role="both"):
    """Vanilla-size pipe coupling on a wall whose footprint edge is y = y_face (wall face 55 cm in), modelled on
    AdvancedFluidBuffer's ports: a rounded bolted wall plate, a collar with an orange band and gussets, a 2 m
    flange ending on the footprint edge with a flush contact lip round a 150 cm mouth, 12 bolt heads on a recessed
    ledge, and a dark 146 cm bore a pipe end (130 cm) seats in. Handwheel valve on the -X side (above is the power
    connector), role light pill on the plate's +X side. The socket (Pipe<tag>) sits on the face at the bore centre,
    where the fluid station puts its FGPipeConnectionComponent."""
    def ys(a, c):
        return tuple(sorted((y_face - sign * a, y_face - sign * c)))
    C = (x, 0, z)
    S = 64
    b.prism("Y", rrect(PIPE_PLATE_HW, PIPE_PLATE_HH, 0.3), *ys(0.6, 0.44), "CT_Steel_Dark", center=C)     # wall plate
    b.bolts_on_face([(x + dx, y_face - sign * 0.44, z + dz) for dx in (-1.0, 1.0) for dz in (-0.84, 0.84)],
                    (0, sign, 0), size=0.04, height=0.035)
    b.cyl("Y", PIPE_NECK_R, *ys(0.45, PIPE_FLANGE_T - 0.02), "CT_Steel_Dark", center=C, seg=S)            # collar
    b.cyl("Y", PIPE_NECK_R + 0.03, *ys(0.36, 0.3), "CT_Paint_Orange", center=C, seg=S)
    for k in range(8):                                                                                    # gussets
        a = math.radians(22.5 + 45 * k)
        r = (PIPE_NECK_R + PIPE_FLANGE_R) / 2
        b.cbox((x + r * math.cos(a), y_face - sign * (PIPE_FLANGE_T + 0.11), z + r * math.sin(a)),
               (0.12, 0.2, 0.12), "CT_Steel")
    # flange: back face at PIPE_FLANGE_T, rim, recessed bolt ledge, flush contact lip round the mouth
    b.ring("Y", PIPE_LEDGE_R, PIPE_FLANGE_R, *ys(PIPE_FLANGE_T, PIPE_RECESS), "CT_Steel", center=C, seg=S)
    b.ring("Y", PIPE_FLANGE_R - 0.05, PIPE_FLANGE_R, *ys(PIPE_RECESS, 0.0), "CT_Steel", center=C, seg=S)
    b.ring("Y", PIPE_MOUTH_R, PIPE_LIP_R, *ys(PIPE_FLANGE_T, 0.0), "CT_Steel", center=C, seg=S)
    b.ring("Y", PIPE_LIP_R, PIPE_LEDGE_R + 0.005, *ys(PIPE_FLANGE_T, PIPE_RECESS), "CT_Steel", center=C, seg=S)
    b.bolt_ring("Y", C, PIPE_BOLT_PCD_R, 12, y_face - sign * PIPE_RECESS, size=0.058, height=0.05, sign=sign,
                rot=math.radians(15))
    b.ring("Y", PIPE_THROAT_R, PIPE_MOUTH_R + 0.005, *ys(0.45, 0.0), "CT_Steel_Dark", center=C, seg=S)    # bore wall
    b.cyl("Y", PIPE_THROAT_R + 0.01, *ys(0.45, 0.42), "CT_Rubber", center=C, seg=S)                       # dark cap
    # handwheel valve on the -X side of the collar
    vx = x - (PIPE_NECK_R + 0.4)
    vy = y_face - sign * 0.27
    b.cyl("X", 0.06, vx, x - PIPE_NECK_R + 0.05, "CT_Steel", center=(0, vy, z), seg=10)                    # stem
    b.ring("X", 0.19, 0.23, vx - 0.03, vx + 0.03, "CT_Hazard", center=(0, vy, z), seg=32)                 # handwheel
    for k in range(3):
        a = k * math.pi / 3
        d = Vector((0, math.cos(a), math.sin(a))) * 0.2
        c = Vector((vx, vy, z))
        b.rod(c - d, c + d, 0.018, "CT_Hazard", seg=6)
    lamp_mat = {"out": "CT_Emissive", "off": "CT_Steel_Dark"}.get(role, "CT_Hazard")
    lx = x + (PIPE_PLATE_HW - 0.07)
    b.prism("Y", rrect(0.04, 0.32, 0.035), *ys(0.46, 0.43), lamp_mat, center=(lx, 0, z))
    if role == "both":
        b.prism("Y", rrect(0.025, 0.09, 0.02), *ys(0.435, 0.42), "CT_Emissive", center=(lx, 0, z))
    b.socket(f"Pipe{tag}", (x, y_face, z), 90 if sign > 0 else -90)


def stack_ring(b, z, hl, hw):
    """Top of a station piece: stadium collar round the shaft that the next module sits on, plus pins."""
    b.ring("Z", pr(stadium(hl + 0.1, hw + 0.1)), pr(stadium(hl + 0.7, hw + 0.7)), z, z + 0.2, "CT_Paint_Orange", seg=96)
    for x in (-5.8, 5.8):
        for y in (-2.7, 2.7):
            b.cyl("Z", 0.25, z, z + 0.08, "CT_Steel_Dark", center=(x, y, 0), seg=16)
            b.cyl("Z", 0.12, z + 0.04, z + 0.4, "CT_Steel", center=(x, y, 0), seg=12)


def lift_shaft(b, z0, z1, hl, hw, rib_step=2.0):
    """Stadium-section glass lift shaft (a pod rides it lying along X), ribs and corner guide rails."""
    b.shell("Z", pr(stadium(hl + 0.04, hw + 0.04)), z0, z1, "CT_Glass", seg=96)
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
    are sized to tile. Shipped look (TUBE_STYLE D): light panels top and bottom, glass window bands on
    both sides with one thin mullion per metre, continuous wall rods and stringers. No deck: the pods
    float in the open tube.
    Nothing has a face at x = 0 or x = SEG_L: the continuous parts are open-ended (they meet the next
    segment's open ends), and the rib sits mid-segment, so neighbouring segments never share a surface."""
    b = Builder("SM_CargoTube_Segment", bevel=0.012)
    nx = max(8, int(round(SEG_L / 0.125)))   # 8 loops per metre on everything that runs along the tube,
    X = axis_frame("X")                     # so a bent spline mesh follows the curve instead of a chord
    hw = 0.05   # half rib width: one 10 cm rib per segment, centred
    xm = SEG_L / 2
    if TUBE_STYLE == "D":
        win = math.radians(36)   # window bands +-36 deg round both sides; edges sit on the stringers at +-36
        for a0 in (-win, math.pi - win):
            b.shell("X", GLASS_R, 0.0, SEG_L, "CT_Glass", nlen=nx, seg=96, arc=(a0, a0 + 2 * win))
        for a0 in (win, math.pi + win):   # panels: open-ended arc prisms, so no cap meets the next segment's
            n = 32                          # (side faces sit under the +-36 deg stringers)
            angs = [a0 + (math.pi - 2 * win) * k / n for k in range(n + 1)]
            prof = [(GLASS_OUT * math.cos(a), GLASS_OUT * math.sin(a)) for a in angs]
            prof += [(GLASS_IN * math.cos(a), GLASS_IN * math.sin(a)) for a in reversed(angs)]
            b.prism("X", prof, 0.0, SEG_L, "CT_Paint_Light", nlen=nx, smooth=True, caps=False)
        for a0 in (-win, math.pi - win):   # thin mullion in each window, carries the rod brackets
            b.ring("X", R_IN - 0.03, R - 0.1, xm - 0.03, xm + 0.03, "CT_Steel", seg=96, arc=(a0, a0 + 2 * win))
    else:
        b.shell("X", GLASS_R, 0.0, SEG_L, "CT_Glass", nlen=nx, seg=96)   # one glass layer, no thickness
    if TUBE_STYLE == "B":
        b.ring("X", R_IN - 0.03, GLASS_OUT + 0.06, xm - 0.03, xm + 0.03, "CT_Steel", seg=96)
    elif TUBE_STYLE == "C":
        hw = 0.25   # one 50 cm ring per 4 m: dark core, orange collar, bolts both faces
        b.ring("X", R_IN - 0.03, R_IN + 0.08, xm - hw, xm + hw, "CT_Steel", seg=96)
        b.ring("X", R_IN + 0.08, R - 0.02, xm - hw, xm + hw, "CT_Steel_Dark", seg=96)
        b.ring("X", R - 0.03, R + 0.12, xm - hw + 0.08, xm + hw - 0.08, "CT_Paint_Orange", seg=96)
        for face, sign in ((xm - hw, -1), (xm + hw, 1)):
            b.bolt_ring("X", (0, 0, 0), R - 0.1, 48, face, sign=sign, size=0.05, height=0.035,
                        rot=(math.pi / 48 if sign < 0 else 0.0))
    elif TUBE_STYLE == "A":
        b.ring("X", R_IN + 0.08, R - 0.02, xm - hw, xm + hw, "CT_Steel_Dark", seg=96)
        b.ring("X", R_IN - 0.03, R_IN + 0.08, xm - hw, xm + hw, "CT_Steel", seg=96)
        for face, sign in ((xm - hw, -1), (xm + hw, 1)):
            b.bolt_ring("X", (0, 0, 0), R - 0.1, 32, face, sign=sign, size=0.035, height=0.025,
                        rot=(math.pi / 32 if sign < 0 else 0.0))
    for k in range(10):   # stringers (orange pair low on the sides); outer face 2 cm under the rib's crest
        a = TAU * k / 10
        mat = "CT_Paint_Orange" if k in (6, 9) else "CT_Steel"
        v, w = (GLASS_OUT + 0.03) * math.cos(a), (GLASS_OUT + 0.03) * math.sin(a)
        prof = [(v + c * math.cos(a) - d * math.sin(a), w + c * math.sin(a) + d * math.cos(a))
                for c, d in ((-0.05, -0.1), (0.05, -0.1), (0.05, 0.1), (-0.05, 0.1))]
        b.prism("X", prof, 0.0, SEG_L, mat, nlen=nx, caps=False)
    for a in (math.radians(84), math.radians(96)):   # cable conduits on top
        v, w = (GLASS_OUT + 0.07) * math.cos(a), (GLASS_OUT + 0.07) * math.sin(a)
        b.prism("X", [(v + px, w + py) for px, py in circle(0.07, 10)], 0.0, SEG_L, "CT_Steel_Dark", nlen=nx, caps=False)
    if TUBE_STYLE in ("A", "C"):
        b.box((xm - 0.06, -1.1, GLASS_OUT - 0.02), (xm + 0.06, 1.1, GLASS_OUT + 0.08), "CT_Steel_Dark")   # top 2 cm under the rib crest
    tube_inside(b, X, 0.0, SEG_L, nx, caps=False)
    tube_outer_rods(b, X, 0.0, SEG_L, nx, caps=False)
    rod_brackets(b, X, xm)   # one bracket set per segment, on the rib
    b.socket("TubeStart", (0, 0, 0), 180)
    b.socket("TubeEnd", (SEG_L, 0, 0), 0)
    return b.build(col)


def arc_points(r, a0, a1, n, x):
    """n points on the arc a0..a1 (radians, round X) at radius r, axial position x."""
    return [Vector((x, r * math.cos(a0 + (a1 - a0) * (k + 0.5) / n), r * math.sin(a0 + (a1 - a0) * (k + 0.5) / n)))
            for k in range(n)]


def build_support_cradle(col):
    """Origin at the tube centre. The clamp band hugs the lower tube; the yoke ends 3.8 m below the
    centre, where the pole's top meets it. Sized for the beefier pole (flanges +-0.52 design units).
    Layered band (band, bolted doubler plate, edge lips, fins), rubber pads, side braces from the band
    down to the saddle, a stiffened I-beam saddle on a bolted head plate, ear beacons and a cable run."""
    R0, G0 = 3.04, 2.995   # designed for a 3 m tube radius, scaled by SUP_S; the pads clear the ribs (R - 2 cm)
    b = Builder("SM_CargoTube_SupportCradle", bevel=0.04, scale=(SUP_S,) * 3, bevel_segments=1)   # chamfers: ~20k tris budget
    # The band and the clamp ears stop below the lower outer rods (z = -TIER_Z - ROD_R) with 15 cm to spare: the
    # ears' bolt tops (0.38 above their centre at R0 + 0.32) set the end angle.
    z_lim = (-TIER_Z - ROD_R - 0.15) / SUP_S
    a_end = math.asin((0.38 - z_lim) / (R0 + 0.32)) + math.radians(0.5)
    a0, a1 = math.pi + a_end, TAU - a_end
    npad = 9                                                                               # rubber liner pads
    for k in range(npad):
        pa = a0 + (a1 - a0) * k / npad
        pb = a0 + (a1 - a0) * (k + 0.82) / npad
        b.ring("X", G0, R0 + 0.01, -0.55, 0.55, "CT_Rubber", arc=(pa + 0.01, pb), seg=48)
    b.ring("X", R0, R0 + 0.3, -0.6, 0.6, "CT_Paint_Orange", arc=(a0, a1), seg=40)                 # band
    b.ring("X", R0 + 0.29, R0 + 0.34, -0.42, 0.42, "CT_Steel_Dark", arc=(a0 + 0.06, a1 - 0.06), seg=40)   # doubler plate
    for xb in (-0.34, 0.34):                                                               # doubler bolt rows
        for p in arc_points(R0 + 0.34, a0 + 0.1, a1 - 0.1, 9, xb):
            n = Vector((0, p.y, p.z)).normalized()
            b.rod(p - n * 0.01, p + n * 0.035, 0.03, "CT_Steel", seg=6)
    for xs in (-0.62, 0.62):                                                               # edge lips
        b.ring("X", R0 + 0.24, R0 + 0.38, xs - 0.04, xs + 0.04, "CT_Paint_Orange", arc=(a0, a1), seg=40)
    for k in range(9):                                                                     # stiffener fins
        a = a0 + (a1 - a0) * (k + 0.5) / 9
        p = Vector((0, (R0 + 0.28) * math.cos(a), (R0 + 0.28) * math.sin(a)))
        q = Vector((0, (R0 + 0.52) * math.cos(a), (R0 + 0.52) * math.sin(a)))
        b.beam(p, q, 0.08, 1.16, "CT_Paint_Orange", up=(1, 0, 0))
    b.ring("X", R0 + 0.29, R0 + 0.36, 0.46, 0.54, "CT_Steel_Dark", arc=(a0 + 0.12, a1 - 0.12), seg=40)  # cable run on the band
    for a in (a0, a1):                                                                     # clamp ears, bolts, beacons
        y, z = (R0 + 0.32) * math.cos(a), (R0 + 0.32) * math.sin(a)
        b.cbox((0, y, z), (1.3, 0.6, 0.5), "CT_Steel_Dark")
        b.cbox((0, y, z - 0.27), (1.36, 0.66, 0.06), "CT_Paint_Orange")                  # ear foot plate
        for xb in (-0.4, 0.4):
            b.rod((xb, y, z + 0.24), (xb, y, z + 0.38), 0.06, "CT_Steel", seg=6)
            b.rod((xb, y, z - 0.38), (xb, y, z - 0.24), 0.06, "CT_Steel", seg=6)
        b.lamp((0, y, z + 0.3), (0.22, 0.26, 0.1), (0, 0, 1))
    # saddle: I-beam crossbar with web stiffeners, struts to the head plate, side braces up to the band
    # The I-beam is 1.1 wide along the tube, NOT 1.2: at 1.2 its flange faces sat at x = +-0.6, the same
    # plane as the band's end faces, and z-fought right under the band. Keep every saddle part inside +-0.56.
    zs = -R0 - 0.36
    b.ibeam((0, -2.0, zs), (0, 2.0, zs), 1.1, 0.5, "CT_Steel_Dark", up=(0, 0, 1))
    for ys in (-1.6, -0.9, 0.9, 1.6):
        for sx in (-1, 1):
            x0, x1 = sorted((sx * 0.02, sx * 0.52))
            b.box((x0, ys - 0.025, zs - 0.2), (x1, ys + 0.025, zs + 0.2), "CT_Steel")
    for s in (-1, 1):
        y0, y1 = s * 2.0 - 0.03, s * 2.0 + 0.03
        b.box((-0.57, y0, zs - 0.25), (0.57, y1, zs + 0.25), "CT_Steel_Dark")               # end plates
        b.beam((0, s * 1.7, -R0 - 0.5), (0, s * 0.6, -3.5), 0.5, 0.4, "CT_Steel_Dark", up=(1, 0, 0))
        b.beam((0, s * 2.0, -R0 - 0.14), (0, s * 2.0, -R0 + 0.45), 0.9, 0.3, "CT_Steel_Dark", up=(1, 0, 0))
        ab = math.radians(180 + 32) if s < 0 else math.radians(-32)
        top = Vector((0, (R0 + 0.29) * math.cos(ab), (R0 + 0.29) * math.sin(ab)))
        for xb in (-0.42, 0.42):                                                           # side braces
            b.beam(Vector((xb, top.y, top.z)), Vector((xb, s * 1.85, zs + 0.2)), 0.16, 0.16, "CT_Steel_Dark")
    b.box((-0.75, -0.75, -3.8), (0.75, 0.75, -3.5), "CT_Steel")                           # head plate
    b.box((-0.78, -0.78, -3.62), (0.78, 0.78, -3.56), "CT_Paint_Orange")                  # accent band
    for s in (-1, 1):                                                                      # head plate knee braces
        b.loft(Frame((0, s * 0.72, -3.52), (0, s, 0), (1, 0, 0), (0, 0, 1)),
               [(0.0, rect(0.04, 0.17, 0, 0.17)), (0.5, rect(0.04, 0.02, 0, 0.02))], "CT_Steel_Dark")
    b.bolts_on_face([(x, y, -3.5) for x in (-0.68, 0.68) for y in (-0.68, -0.25, 0.25, 0.68)], (0, 0, 1),
                    size=0.05, height=0.05)
    b.box((0.04, -0.3, -R0 - 0.5), (0.065, 0.3, -R0 - 0.24), "CT_Paint_Light")             # nameplate on the saddle web
    b.socket("PoleTop", (0, 0, -3.8), 0)
    return b.build(col)


def build_support_pole(col):
    """1 m tall unit H-beam, origin at its base. Scale Z to the needed height: every part is continuous
    along Z (no repeating detail), so the stretch never shows. Section 1.04 x 1.04 design units
    (2.77 m at 16 m): flanges with cover plates, orange web stripes, a conduit and a cable tray."""
    b = Builder("SM_CargoTube_SupportPole", bevel=0.0, scale=(SUP_S, SUP_S, 1.0))
    for prof in (rect(0.52, 0.05, 0, 0.47), rect(0.52, 0.05, 0, -0.47), rect(0.045, 0.43)):
        b.prism("Z", prof, 0.0, 1.0, "CT_Steel")
    for sy in (-1, 1):
        b.prism("Z", rect(0.36, 0.015, 0, sy * 0.53), 0.0, 1.0, "CT_Steel_Dark")          # flange cover plates
        b.prism("Z", rect(0.012, 0.3, sy * 0.052, 0), 0.0, 1.0, "CT_Paint_Orange")       # web stripes
    b.prism("Z", [(0.59 + x, y) for x, y in circle(0.08, 10)], 0.0, 1.0, "CT_Steel_Dark")  # conduit
    b.prism("Z", rect(0.012, 0.12, -0.53, 0), 0.0, 1.0, "CT_Steel_Dark")                  # cable tray back
    for yt in (-0.11, 0.11):
        b.prism("Z", rect(0.05, 0.012, -0.57, yt), 0.0, 1.0, "CT_Steel_Dark")             # tray sides
    for yc in (-0.05, 0.03):
        b.prism("Z", [(-0.575 + x, yc + y) for x, y in circle(0.035, 8)], 0.0, 1.0, "CT_Rubber")   # cables
    return b.build(col)


def build_support_base(col):
    """Ground footing, origin at ground. The pole starts at Z = 0.3. Concrete footing, a second concrete
    step, the steel base plate with anchor bolts, straight and corner gussets, an orange pole shoe and
    a hazard band on all four faces of the concrete step."""
    b = Builder("SM_CargoTube_SupportBase", bevel=0.04, scale=(SUP_S,) * 3, bevel_segments=1)
    b.loft(axis_frame("Z"), [(0.0, chamfer_rect(1.5, 1.5, 0.3)), (0.12, chamfer_rect(1.5, 1.5, 0.3)),
                             (0.18, chamfer_rect(1.38, 1.38, 0.26))], "CT_Concrete")
    b.loft(axis_frame("Z"), [(0.17, chamfer_rect(1.15, 1.15, 0.2)), (0.24, chamfer_rect(1.12, 1.12, 0.19))], "CT_Concrete")
    b.box((-0.95, -0.95, 0.23), (0.95, 0.95, 0.3), "CT_Steel_Dark")
    for x in (-0.76, 0.76):                                                        # base plate anchor bolts
        for y in (-0.76, 0.76):
            b.cyl("Z", 0.1, 0.29, 0.32, "CT_Steel", center=(x, y, 0), seg=12)      # washer
            b.cyl("Z", 0.065, 0.31, 0.4, "CT_Steel", center=(x, y, 0), seg=6, smooth=False)  # nut
            b.cyl("Z", 0.03, 0.39, 0.5, "CT_Steel", center=(x, y, 0), seg=8)       # stud
    pts = [(sx * 1.27, sy * 0.55) for sx in (-1, 1) for sy in (-1, 1)] + \
          [(sx * 0.55, sy * 1.27) for sx in (-1, 1) for sy in (-1, 1)]
    for x, y in pts:                                                               # footing anchor bolts
        b.cyl("Z", 0.055, 0.17, 0.23, "CT_Steel", center=(x, y, 0), seg=6, smooth=False)
    for s in (-1, 1):   # gussets: off the flanges along Y, along the web's open sides along X
        b.loft(Frame((0, s * 0.5, 0.29), (0, s, 0), (1, 0, 0), (0, 0, 1)),
               [(0.0, rect(0.04, 0.26, 0, 0.26)), (0.44, rect(0.04, 0.03, 0, 0.03))], "CT_Steel_Dark")
        b.loft(Frame((s * 0.03, 0, 0.29), (s, 0, 0), (0, 1, 0), (0, 0, 1)),
               [(0.0, rect(0.04, 0.32, 0, 0.32)), (0.9, rect(0.04, 0.03, 0, 0.03))], "CT_Steel_Dark")
    for sx in (-1, 1):  # corner gussets off the flange tips, short of the anchor bolts
        for sy in (-1, 1):
            d = Vector((sx, sy, 0)).normalized()
            b.loft(Frame((sx * 0.48, sy * 0.5, 0.29), d, Vector((-d.y, d.x, 0)), (0, 0, 1)),
                   [(0.0, rect(0.03, 0.18, 0, 0.18)), (0.2, rect(0.03, 0.03, 0, 0.03))], "CT_Steel_Dark")
    for sy in (-1, 1):  # orange pole shoe hugging the H outline
        y0, y1 = sorted((sy * 0.52, sy * 0.58))
        b.box((-0.58, y0, 0.29), (0.58, y1, 0.45), "CT_Paint_Orange")
    for sx in (-1, 1):
        x0, x1 = sorted((sx * 0.52, sx * 0.58))
        b.box((x0, -0.52, 0.29), (x1, 0.52, 0.45), "CT_Paint_Orange")
    # Hazard band on the concrete step's four flat faces. The step tapers 1.15 -> 1.12 from z 0.17 to 0.24 and
    # its chamfer (leg 0.2) starts at |x| = 0.94 at z 0.2, so the band stays within |x| <= 0.85 and spans
    # 1.12..1.155 out from the centre: 1-3 cm proud of the slightly sloped face, never past a corner.
    hz0, hz1, hl, nst = 0.185, 0.225, 0.85, 8
    for k in range(nst):
        u0, u1 = -hl + 2 * hl * k / nst, -hl + 2 * hl * (k + 1) / nst
        mat = "CT_Hazard" if k % 2 == 0 else "CT_Steel_Dark"
        for sg in (-1, 1):
            w0, w1 = sorted((sg * 1.12, sg * 1.155))
            b.box((u0, w0, hz0), (u1, w1, hz1), mat)    # faces +-Y
            b.box((w0, u0, hz0), (w1, u1, hz1), mat)    # faces +-X
    b.socket("PoleBase", (0, 0, 0.3), 0)
    return b.build(col)




# ---------------------------------------------------------------- pod
def build_pod(col, fluid=False):
    """Origin at the pod centre (= lane centre). Designed 2.4 m across and about 4.7 m long, scaled to the
    constants. Pods float (two tiers TIER_Z apart), so nothing hangs below or stands above the body: every
    fitting stays within P + 0.035 of the axis (body radius + 6 cm at 16 m), and glowing maglev strips run
    along both lower flanks, facing the wall rods.
    fluid=True makes SM_CargoTube_FluidPod: same envelope, noses, bands, maglev strips and LiftHook, but the middle
    is a glass sight band showing the liquid (CT_Fluid) between steel stringers, and the side cargo hatches are
    bolted pipe couplings with yellow valve caps."""
    P = 1.2                            # designed at 1.2 m radius, scaled to the constants
    b = Builder("SM_CargoTube_FluidPod" if fluid else "SM_CargoTube_Pod", bevel=0.015, scale=(POD_L / 4.68, POD_SR, POD_SR))
    half = 1.6
    X = axis_frame("X")
    if fluid:   # tank: painted ends, a glass sight band round the liquid, stringers and rings across it
        for x0, x1 in ((-half, -0.62), (0.62, half)):
            b.cyl("X", P, x0, x1, "CT_Paint_Light")
            b.cyl("X", P - 0.025, x0, x1, "CT_Steel_Dark")
        b.shell("X", P - 0.01, -0.62, 0.62, "CT_Glass", seg=64)
        b.cyl("X", P - 0.09, -0.62, 0.62, "CT_Fluid", seg=64)
        for s_ in (-1, 1):
            b.ring("X", P - 0.1, P + 0.02, s_ * 0.6 - 0.04, s_ * 0.6 + 0.04, "CT_Steel_Dark", seg=64)
        b.ring("X", P - 0.05, P + 0.02, -0.03, 0.03, "CT_Steel_Dark", seg=64)
        for k in range(8):
            a = math.pi / 8 + k * math.pi / 4
            v, w = (P + 0.005) * math.cos(a), (P + 0.005) * math.sin(a)
            b.beam(X(-0.6, v, w), X(0.6, v, w), 0.08, 0.04, "CT_Steel", up=(0, math.cos(a), math.sin(a)))
    else:
        # body panels with grooves between them
        for x0, x1 in ((-half, -0.62), (-0.58, 0.58), (0.62, half)):
            b.cyl("X", P, x0, x1, "CT_Paint_Light")
        b.cyl("X", P - 0.025, -half, half, "CT_Steel_Dark")
    for s in (-1, 1):
        # nose: orange cap, rib rings, headlight cluster, buffers
        b.ellipsoid((s * half, 0, 0), (0.7, P, P), "CT_Paint_Orange")
        b.ring("X", P - 0.04, P + 0.03, s * half - 0.08, s * half + 0.08, "CT_Rubber")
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
        b.ring("X", P - 0.02, P + 0.035, s * 1.0 - 0.13, s * 1.0 + 0.13, "CT_Paint_Orange")
        b.bolt_ring("X", (0, 0, 0), P + 0.008, 20, s * 1.13, sign=s, size=0.025, height=0.02)
        y = s * P
        if fluid:   # pipe coupling on each flank (towards one nose, clear of the band), flush, and a fluid sign
            xc = -s * 1.32
            b.cyl("Y", 0.26, *sorted((s * (P - 0.08), s * (P + 0.03))), "CT_Steel_Dark", center=(xc, 0, 0.05), seg=32)
            b.cyl("Y", 0.17, *sorted((s * (P - 0.08), s * (P + 0.034))), "CT_Hazard", center=(xc, 0, 0.05), seg=24)
            b.bolt_ring("Y", (xc, 0, 0.05), 0.22, 8, s * (P + 0.012), size=0.02, height=0.015, sign=s)
            xs0, xs1 = sorted((s * 1.18, s * 1.48))
            b.box((xs0, y - 0.012, -0.18), (xs1, y + 0.012, 0.22), "CT_Hazard")
            b.box((xs0 + 0.08, y + s * 0.012 - 0.004, -0.08), (xs1 - 0.08, y + s * 0.012 + 0.004, 0.12), "CT_Steel_Dark")
        else:       # cargo hatch: frame, recessed door, handles, hazard edge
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
    # maglev strips: two per side on the lower flank (below the hatch), 1.2 cm proud, broken by the bands
    for side_a in (math.radians(-42), math.radians(180 + 42)):
        for da in (-0.035, 0.035):
            a = side_a + da * 3
            b.ring("X", P - 0.01, P + 0.012, -1.5, 1.5, "CT_Emissive", arc=(a - 0.03, a + 0.03), seg=96)
    # lift hook: a flush lug plate on top, its eye recessed into the body
    b.box((-0.35, -0.25, P - 0.1), (0.35, 0.25, P + 0.03), "CT_Steel_Dark")
    b.box((-0.12, -0.08, P - 0.06), (0.12, 0.08, P + 0.035), "CT_Steel")
    b.socket("LiftHook", (0, 0, P + 0.035), 0)   # on the lug plate
    return b.build(col)




# ---------------------------------------------------------------- station (shared dressing)
# Base and modules share one language (after Refined Power's modular reactor): a capsule body (flat long sides,
# round ends) inside a frame of four free-standing corner columns, chunky ring flanges where floors and modules
# meet, a band of light panel tiles on a dark shell, orange pipe risers standing off the round ends, braces and
# grated platforms at the corners. Everything stays inside the ST_L x ST_D footprint; the capsule wall sits 55 cm
# in, its flanges reach 5 cm short of the edge, and the columns fill the corners the round ends leave free.
ST_HL, ST_HW = ST_L / 2 - 0.55, ST_D / 2 - 0.55           # capsule wall: half length, half width
ST_EC = ST_HL - ST_HW                                      # round-end centres at x = +-this
ST_WYO = ST_HW                                             # flat outer (+Y) wall
ST_SHAFT_HOLE = pr(stadium(SHAFT_HL + 0.12, SHAFT_HW + 0.12))
ST_SEG = 96                                                # segments round the capsule rings


def capsule(off, n=14):
    """Capsule outline grown by off from the wall (negative = inside)."""
    return stadium(ST_HL + off, ST_HW + off, n)


def cap_ring(b, off_in, off_out, z0, z1, mat, arc=None):
    b.ring("Z", pr(capsule(off_in)), pr(capsule(off_out)), z0, z1, mat, seg=ST_SEG, arc=arc)


def cap_walk(off, step, start=0.0):
    """Points every `step` metres round the capsule grown by off: (point, outward normal, tangent)."""
    poly = [Vector((*p, 0)) for p in capsule(off, 48)]
    segs, total = [], 0.0
    for i in range(len(poly)):
        p, q = poly[i], poly[(i + 1) % len(poly)]
        segs.append((p, q, total))
        total += (q - p).length
    out, s = [], start
    while s < total - 1e-6:
        for p, q, s0 in segs:
            L = (q - p).length
            if s0 <= s <= s0 + L:
                t = (q - p).normalized()
                out.append((p + t * (s - s0), Vector((t.y, -t.x, 0)), t))
                break
        s += step
    return out


def cap_point(end, a, off):
    """Point on a round end (end = +-1) at angle a (radians, 0 = along +-X), grown by off; with its normal."""
    n = Vector((end * math.cos(a), math.sin(a), 0))
    return Vector((end * ST_EC, 0, 0)) + n * (ST_HW + off), n


def st_column(b, sx, sy, z_pad, z_top, flanges):
    """Orange corner column on a round bolted pad (pad top z_pad + 0.1), a collar and a brace into the capsule
    at every flange, a dark cap ending at z_top (the next module's pad sits on it) and a beacon lamp on the
    end face under the cap. Nothing goes above z_top, so modules stack cleanly."""
    HX, HY = ST_L / 2, ST_D / 2
    cx, cy = sx * (HX - 0.5), sy * (HY - 0.5)
    b.prism("Z", chamfer_rect(0.35, 0.35, 0.08), z_pad - 0.02, z_top - 0.2, "CT_Paint_Orange", center=(cx, cy, 0))
    b.cyl("Z", 0.5, z_pad - 0.03, z_pad + 0.1, "CT_Steel_Dark", center=(cx, cy, 0), seg=32)
    b.bolt_ring("Z", (cx, cy, 0), 0.43, 8, z_pad + 0.1, size=0.035, height=0.04, rot=math.pi / 8)
    for z0, z1 in flanges:
        b.prism("Z", chamfer_rect(0.42, 0.42, 0.12), z0 + 0.06, z1 - 0.06, "CT_Steel_Dark", center=(cx, cy, 0))
        p, _ = cap_point(sx, sy * math.pi / 4, 0.3)
        b.beam((cx - sx * 0.3, cy - sy * 0.3, (z0 + z1) / 2), (p.x, p.y, (z0 + z1) / 2), 0.3, (z1 - z0) - 0.16, "CT_Steel_Dark")
    b.box((cx - 0.42, cy - 0.42, z_top - 0.2), (cx + 0.42, cy + 0.42, z_top), "CT_Steel_Dark")
    b.lamp((cx + sx * 0.41, cy, z_top - 0.6), (0.12, 0.3, 0.3), (sx, 0, 0))


def st_flange(b, z0, z1, arc=None):
    """Ring flange round the capsule: web, two proud lips and an orange pin-stripe. Their inner faces stop 3 cm
    inside the 25 cm wall (-0.25 .. 0): at -0.25 they sat exactly on the module shell's inner face and z-fought
    with it under the ceiling (seen through the shaft glass from the roof)."""
    cap_ring(b, -0.22, 0.25, z0 + 0.06, z1 - 0.06, "CT_Steel_Dark", arc)
    cap_ring(b, -0.22, 0.5, z0, z0 + 0.09, "CT_Steel_Dark", arc)
    cap_ring(b, -0.22, 0.5, z1 - 0.09, z1, "CT_Steel_Dark", arc)
    zm = (z0 + z1) / 2
    cap_ring(b, 0.2, 0.27, zm - 0.04, zm + 0.04, "CT_Paint_Orange", arc)


def st_platforms(b, z):
    """Grated corner platforms on a flange at z (top), round each column, with railings on the footprint edges."""
    HX, HY = ST_L / 2, ST_D / 2
    for sx in (-1, 1):
        for sy in (-1, 1):
            x0, x1 = sorted((sx * 6.55, sx * (HX - 0.02)))
            y0, y1 = sorted((sy * 2.55, sy * (HY - 0.02)))
            b.box((x0, y0, z), (x1, y1, z + 0.07), "CT_Steel_Dark")
            for k in range(1, 7):                                            # grating bars
                x = x0 + (x1 - x0) * k / 7
                b.box((x - 0.02, y0 + 0.02, z + 0.07), (x + 0.02, y1 - 0.02, z + 0.1), "CT_Steel")
            ex, ey = sx * (HX - 0.08), sy * (HY - 0.08)
            b.railing([(sx * 6.55, ey), (ex, ey), (ex, sy * 2.55)], z + 0.07, height=1.05, post_step=1.0)


def cap_path(off, n=48):
    """Arc-length walker round the capsule grown by off: returns (total length, f(s) -> (point, normal, tangent))."""
    poly = [Vector((*p, 0)) for p in capsule(off, n)]
    segs, total = [], 0.0
    for i in range(len(poly)):
        p, q = poly[i], poly[(i + 1) % len(poly)]
        segs.append((p, q, total, (q - p).length))
        total += (q - p).length

    def at(s):
        s %= total
        for p, q, s0, L in segs:
            if s0 <= s <= s0 + L + 1e-9:
                t = (q - p).normalized()
                return p + t * (s - s0), Vector((t.y, -t.x, 0)), t
        p, q, s0, L = segs[-1]
        t = (q - p).normalized()
        return q, Vector((t.y, -t.x, 0)), t
    return total, at


def st_panels(b, rows, skip=lambda x0, x1, y, za, zb: False, width=2.3, gap=0.09, vents=True):
    """Cladding: large curved plates round the capsule wall, one per row and bay, 6 cm proud with gaps between
    them that show the dark shell. Each plate has corner bolts; some carry a louvre vent or a stencil plate.
    rows = [(z0, z1), ...]. skip(x0, x1, y, z0, z1) leaves a plate out (doors, hatches)."""
    total, at = cap_path(0.0)
    n = max(1, round(total / (width + gap)))
    pitch = total / n
    bm = b.bm
    for k in range(n):
        s0, s1 = k * pitch + gap / 2 + pitch / 2, (k + 1) * pitch - gap / 2 + pitch / 2   # bays start mid-flat-side
        steps = max(2, int((s1 - s0) / 0.3))
        path = [at(s0 + (s1 - s0) * i / steps) for i in range(steps + 1)]
        xs = [p.x for p, _, _ in path]
        ymid = path[steps // 2][0].y
        for r, (za, zb) in enumerate(rows):
            if skip(min(xs), max(xs), ymid, za, zb):
                continue
            ring = []
            for p, nn, _ in path:
                o, i_ = p + nn * 0.06, p - nn * 0.01
                ring.append([bm.verts.new((o.x, o.y, za)), bm.verts.new((o.x, o.y, zb)),
                             bm.verts.new((i_.x, i_.y, zb)), bm.verts.new((i_.x, i_.y, za))])
            faces, outer = [], []
            for a, c in zip(ring, ring[1:]):
                for q in range(4):
                    faces.append(bm.faces.new((a[q], c[q], c[(q + 1) % 4], a[(q + 1) % 4])))
                    if q == 0:
                        outer.append(faces[-1])
            faces.append(bm.faces.new(ring[0]))
            faces.append(bm.faces.new(list(reversed(ring[-1]))))
            b._finish(faces, "CT_Paint_Light", outer)
            pa, na, _ = at(s0 + 0.14)
            pb, nb, _ = at(s1 - 0.14)
            b.bolts_on_face([Vector((*(pa + na * 0.06).xy, z)) for z in (za + 0.14, zb - 0.14)], tuple(na), size=0.03, height=0.02)
            b.bolts_on_face([Vector((*(pb + nb * 0.06).xy, z)) for z in (za + 0.14, zb - 0.14)], tuple(nb), size=0.03, height=0.02)
            pc, nc, tc = at((s0 + s1) / 2)
            c = pc + nc * 0.06
            if vents and r == 0 and k % 3 == 1 and abs(nc.y) < 0.99 and zb - za > 1.6:     # louvre vent, not on the flat faces
                zc = za + 0.75
                b.beam(Vector((*(c - tc * 0.45).xy, zc)), Vector((*(c + tc * 0.45).xy, zc)), 0.03, 0.75, "CT_Steel_Dark")
                for j in range(6):
                    zz = zc - 0.3 + 0.12 * j
                    b.beam(Vector((*(c - tc * 0.4 + nc * 0.03).xy, zz)), Vector((*(c + tc * 0.4 + nc * 0.03).xy, zz)),
                           0.05, 0.035, "CT_Steel", up=(0, 0, 1))
            elif r == len(rows) - 1 and k % 4 == 2:                                       # stencil plate
                q = c - tc * 0.6
                b.beam(Vector((*(q - tc * 0.25).xy, zb - 0.32)), Vector((*(q + tc * 0.25).xy, zb - 0.32)), 0.02, 0.16, "CT_Hazard")


def st_risers(b, z0, z1, clamps):
    """Orange pipe risers in pairs at 60 degrees round each end, 30 cm off the wall, turning into it at both
    ends, clamped; they pass through the flanges like collars."""
    for end in (-1, 1):
        for sa in (-1, 1):
            p, n = cap_point(end, sa * math.radians(60), 0.3)
            t = Vector((-n.y, n.x, 0))
            for d in (-0.18, 0.18):
                q = p + t * d
                for zt in (z0, z1):
                    b.rod(Vector((q.x, q.y, zt)), Vector((*(q - n * 0.32).xy, zt)), 0.09, "CT_Paint_Orange", seg=12)
                    b.ellipsoid((q.x, q.y, zt), (0.09, 0.09, 0.09), "CT_Paint_Orange", segs=(12, 6))
                b.rod(Vector((q.x, q.y, z0)), Vector((q.x, q.y, z1)), 0.09, "CT_Paint_Orange", seg=12)
                for zc in clamps:
                    b.cyl("Z", 0.12, zc - 0.06, zc + 0.06, "CT_Steel", center=(q.x, q.y, 0), seg=12)
            for zc in clamps:
                b.beam(Vector((*(p - n * 0.32).xy, zc)), Vector((p.x, p.y, zc)), 0.5, 0.08, "CT_Steel_Dark")


def st_roof(b, H, header_z0):
    """Orange header (the ceiling below) from header_z0, fascia, roof deck, low parapet and vents, and the
    stack ring. Everything above the deck stays under H, where the next module's floor starts."""
    cap_ring_hole = lambda off, z0, z1, mat: b.ring("Z", ST_SHAFT_HOLE, pr(capsule(off)), z0, z1, mat, seg=ST_SEG)
    cap_ring_hole(0.25, header_z0, H - 0.45, "CT_Paint_Orange")
    cap_ring(b, 0.2, 0.3, H - 0.75, H - 0.67, "CT_Steel_Dark")
    cap_ring_hole(0.43, H - 0.47, H - 0.2, "CT_Steel_Dark")
    cap_ring(b, 0.25, 0.42, H - 0.22, H - 0.06, "CT_Paint_Light")
    for sx in (-1, 1):
        b.box((sx * 6.1 - 0.5, -0.6, H - 0.22), (sx * 6.1 + 0.5, 0.6, H - 0.14), "CT_Steel_Dark")
        for k in range(5):
            x = sx * 6.1 - 0.4 + 0.2 * k
            b.box((x - 0.05, -0.55, H - 0.15), (x + 0.05, 0.55, H - 0.05), "CT_Steel")
    stack_ring(b, H - 0.2, SHAFT_HL, SHAFT_HW)


def st_ladder(b, z0, z_top, rung0=None):
    """Caged ladder on the +X end's apex: rails from z0 to z_top + 1 (the next piece's ladder starts there),
    hoops every 90 cm."""
    b.ladder(Vector((ST_HL + 0.05, 0.0, z0)), z_top, (1, 0, 0))
    if rung0 is not None:
        q, side = Vector((ST_HL + 0.3, 0.0, rung0)), Vector((0, 0.3, 0))
        b.rod(q - side, q + side, 0.022, "CT_Steel", seg=6)
    cage_c = (ST_HL + 0.28, 0.0, 0)
    zs = z0 + 2.2 if rung0 is None else z0
    z = zs
    while z < z_top + 0.8:
        b.ring("Z", 0.22, 0.25, z, z + 0.05, "CT_Steel", center=cage_c, arc=(-math.pi / 2, math.pi / 2), seg=24)
        z += 0.9
    for a in (-1.0, 0.0, 1.0):
        p = (cage_c[0] + 0.235 * math.cos(a), 0.235 * math.sin(a))
        b.rod((*p, zs), (*p, z_top + 0.65), 0.018, "CT_Steel", seg=6)


def st_window(b, xc, zc, hw, hh, sign=1):
    """Rounded lit window on a flat capsule side (y = sign * ST_WYO): rounded frame ring, dark interior with a
    ceiling light, pane, centre mullion, orange sill."""
    y = sign * ST_WYO
    ys = lambda a, c: tuple(sorted((y + sign * a, y + sign * c)))
    C = (xc, 0, zc)
    b.ring("Y", pr(rrect(hw, hh, 0.35)), pr(rrect(hw + 0.14, hh + 0.14, 0.45)), *ys(-0.05, 0.12), "CT_Steel_Dark", center=C, seg=96)
    b.prism("Y", rrect(hw + 0.02, hh + 0.02, 0.36), *ys(-0.02, 0.01), "CT_Steel_Dark", center=C)
    ya, yb = ys(0.0, 0.025)
    b.box((xc - hw + 0.2, ya, zc + hh - 0.3), (xc + hw - 0.2, yb, zc + hh - 0.2), "CT_Emissive")              # ceiling light
    b.prism("Y", rrect(hw + 0.01, hh + 0.01, 0.36), *ys(0.055, 0.065), "CT_Glass", center=C)
    ya, yb = ys(0.0, 0.1)
    b.box((xc - 0.05, ya, zc - hh), (xc + 0.05, yb, zc + hh), "CT_Steel_Dark")                                 # mullion
    ya, yb = ys(0.0, 0.25)
    b.box((xc - hw - 0.1, ya, zc - hh - 0.18), (xc + hw + 0.1, yb, zc - hh - 0.1), "CT_Paint_Orange")          # sill


def st_porthole(b, end, zc, r=1.0):
    """Round bolted porthole on a round end's apex (end = +-1): steel ring, orange outer ring, dark lit interior."""
    u = lambda d: end * (ST_HL + d)
    C = (0, 0, zc)
    b.ring("X", r, r + 0.25, *sorted((u(-0.25), u(0.14))), "CT_Steel_Dark", center=C, seg=48)
    b.ring("X", r + 0.22, r + 0.38, *sorted((u(-0.2), u(0.07))), "CT_Paint_Orange", center=C, seg=48)
    b.cyl("X", r + 0.01, *sorted((u(-0.4), u(-0.2))), "CT_Steel_Dark", center=C, seg=48)
    xa, xb = sorted((u(-0.2), u(-0.18)))
    b.box((xa, -r * 0.6, zc + r * 0.55), (xb, r * 0.6, zc + r * 0.65), "CT_Emissive")                 # ceiling light
    b.cyl("X", r + 0.01, *sorted((u(0.04), u(0.05))), "CT_Glass", center=C, seg=48)
    b.bolt_ring("X", C, r + 0.13, 12, u(0.14), size=0.035, height=0.03, sign=end)


# ---------------------------------------------------------------- station
def build_station_base(col, fluid=False):
    """Tube-side station, origin on its floor centre. Footprint ST_L along the tube (+X) x ST_D deep x ST_H
    tall (constants), -Y faces the tube, whose axis is at (0, -ST_SIDE, R): the floor is level with the
    tube's underside. Pods dock through the hatch on the tube side; the lift shaft takes them up into
    stacked modules (Stack socket on the roof). Conveyor port and power connector on the outer (+Y) face.

    A capsule on a rounded concrete plinth: service level in light panel tiles on a dark shell (port, power,
    door, cabinets, cable tray), a flange, the dock hall in light paint with orange pilasters, rounded lit
    windows and round portholes on the ends, a second flange with grated corner platforms, a slanted glass
    pod-bay gallery round the lift shaft (bay 0 sits in it), orange header and the roof deck modules stack on.
    The dock hatch is a big rounded frame. Corner columns carry beacons under their caps; orange risers climb
    the round ends. Nothing leaves the footprint (bar the clamp arms) or rises above ST_H (bar the ladder)."""
    b = Builder("SM_CargoTube_FluidStationBase" if fluid else "SM_CargoTube_StationBase", bevel=0.03, bevel_segments=1)
    Z = axis_frame("Z")
    HX, HY, H = ST_L / 2, ST_D / 2, ST_H
    WYO, WYT = ST_WYO, -ST_HW
    PL = 0.6                                              # plinth top
    G1, G2 = (5.35, 6.05), (12.35, 13.0)                  # flanges
    GZ0, GZ1 = 13.15, 15.15                               # gallery glass
    hx, z0, z1 = POD_L / 2 + 0.6, R - POD_R - 0.7, R + POD_R + 0.7   # hatch opening (z0 also starts the shaft)
    hh = (z1 - z0) / 2
    yt = -(HY - 0.4)                                      # hatch frame front at yt - 0.4 = footprint edge

    # --- plinth: rounded concrete slab, hazard bands on the long faces
    b.loft(Z, [(0.0, rrect(HX - 0.02, HY - 0.02, 0.45)), (PL - 0.1, rrect(HX - 0.02, HY - 0.02, 0.45)),
               (PL, rrect(HX - 0.12, HY - 0.12, 0.35))], "CT_Concrete")
    for sy in (-1, 1):
        for xa, xb in ((-7.4, -1.25), (1.25, 7.4)):
            b.hazard_stripes((xa, sy * (HY - 0.05), 0.22), (xb, sy * (HY - 0.05), 0.22), 0.18, (0, sy, 0),
                             n=int((xb - xa) / 0.35), depth=0.02)

    # --- capsule core, frame, flanges
    b.prism("Z", capsule(0.0), PL - 0.05, G1[0] + 0.1, "CT_Steel_Dark")
    b.prism("Z", capsule(0.0), G1[1] - 0.1, 12.95, "CT_Paint_Light")
    for sx in (-1, 1):
        for sy in (-1, 1):
            st_column(b, sx, sy, PL, H, (G1, G2))
    gap = (math.atan2(-(HY - 0.05), hx + 0.7), math.atan2(-(HY - 0.05), -(hx + 0.7)) + TAU)   # flange skips the hatch
    st_flange(b, *G1, arc=gap)
    st_flange(b, *G2)
    st_platforms(b, G2[1])

    # --- service level: two rows of cladding plates (none behind the door), risers on the round ends
    DOOR_X = -3.0
    st_panels(b, [(PL + 0.05, 3.5), (3.59, G1[0] - 0.05)],
              skip=lambda x0, x1, y, za, zb: y > 0 and za < 3.5 and x0 < DOOR_X + 1.0 and x1 > DOOR_X - 1.0)
    st_risers(b, PL + 0.5, 12.0, (2.0, 4.0, 7.4, 9.6, 11.2))

    # --- dock hall: orange band, pilasters, rounded windows, sign, portholes
    cap_ring(b, -0.05, 0.05, 7.35, 7.7, "CT_Paint_Orange")
    pil = [cap_point(e, sa * a, 0.0) for e in (-1, 1) for sa in (-1, 1) for a in (math.radians(35), math.radians(70), math.pi / 2)]
    for p, n in pil:
        if n.y < -0.99:                                    # flat tube side: the hatch frame is there
            continue
        b.beam(Vector((*(p + n * 0.1).xy, G1[1])), Vector((*(p + n * 0.1).xy, G2[0])), 0.24, 0.24, "CT_Paint_Orange", up=tuple(n))
    for xc in (-2.0, 2.0):
        st_window(b, xc, 9.9, 1.3, 1.4)
    b.prism("Y", rrect(1.9, 0.32, 0.16), WYO - 0.02, WYO + 0.12, "CT_Paint_Orange", center=(0, 0, 11.95))   # sign
    b.prism("Y", rrect(1.75, 0.22, 0.1), WYO + 0.1, WYO + 0.15, "CT_Steel_Dark", center=(0, 0, 11.95))
    for k in range(5):
        x = -1.4 + 0.7 * k
        b.prism("Y", rrect(0.2, 0.08, 0.06, 4), WYO + 0.14, WYO + 0.16, "CT_Emissive" if k != 2 else "CT_Hazard", center=(x, 0, 11.95))
    st_porthole(b, -1, 9.9)                                # the +X apex carries the ladder

    # --- dock hatch: rounded frame, leaves with a seam, rams, lamps
    C = (0, 0, R)
    b.ring("Y", pr(rrect(hx - 0.05, hh - 0.05, 0.95)), pr(rrect(hx + 0.5, hh + 0.5, 1.4)), yt - 0.4, WYT + 0.05,
           "CT_Paint_Orange", center=C, seg=128)
    b.ring("Y", pr(rrect(hx + 0.12, hh + 0.12, 1.05)), pr(rrect(hx + 0.32, hh + 0.32, 1.25)), yt - 0.45, yt - 0.38,
           "CT_Steel_Dark", center=C, seg=128)
    b.prism("Y", rrect(hx, hh, 0.95), yt - 0.12, WYT + 0.05, "CT_Steel_Dark", center=C)            # leaves
    b.box((-hx + 0.3, yt - 0.16, R - 0.06), (hx - 0.3, yt - 0.1, R + 0.06), "CT_Steel")             # leaf seam
    for sx in (-1, 1):
        for zz in (R - 2.2, R + 2.2):
            b.prism("Y", rrect(0.5, 0.18, 0.1, 4), yt - 0.15, yt - 0.1, "CT_Hazard", center=(sx * (hx - 1.0), 0, zz))
    for sx in (-1, 1):                                                                              # rams
        xr = sx * (hx + 0.75)
        b.rod((xr, yt - 0.25, z0 + 0.4), (xr, yt - 0.25, R + 0.2), 0.14, "CT_Steel_Dark", seg=16)
        b.rod((xr, yt - 0.25, R + 0.2), (xr, yt - 0.25, z1 - 0.4), 0.08, "CT_Steel", seg=16)
        for zz in (z0 + 0.3, z1 - 0.3):
            b.cyl("Y", 0.2, yt - 0.4, yt - 0.05, "CT_Steel_Dark", center=(xr, 0, zz), seg=20)
    for xl in (-2.6, 2.6):
        b.lamp((xl, yt - 0.45, R + hh + 0.22), (0.7, 0.1, 0.16), (0, -1, 0))
    # Clamp arms and docking collar are SM_CargoTube_StationClamp (build_station_clamp): the game pitches that
    # mesh round TubeAttach to follow a sloped tube. Here stay only the arms' anchors on the columns, tall enough
    # that a pitched arm still lands on one (ACargoTubeStation clamps the pitch to CargoTube::StationMaxSlopeDeg).
    axis = (0, -ST_SIDE, R)
    for xc in (-(HX - 0.5), HX - 0.5):
        b.box((xc - 0.45, yt - 0.35, R - 1.5), (xc + 0.45, yt, R + 1.9), "CT_Steel_Dark")    # anchor on the column

    # --- outer face, service level: two-way conveyor port (socket Conveyor0), power, door, panels, cable tray
    if fluid:   # fluid station: one two-way pipe port, socket Pipe0 (ACargoTubeFluidStation::mPipePort)
        # Flange 0.6 .. 2.6 m: sits on the plinth and stops under the power connector's plate (2.62 m).
        pipe_port(b, 0.0, HY, constant("FluidStationPipeZCm") / 100.0, "0", sign=1)
    else:
        conveyor_port(b, 0.0, HY, 1.0, "0", sign=1)   # one two-way port, socket Conveyor0 (mode set in code)
    power_connector(b, 0.0, HY, 3.0)                # matches mPowerConnection (0, Footprint.Y / 2, 300)
    b.rod((0.0, WYO + 0.12, 3.36), (0.0, WYO + 0.12, 4.62), 0.05, "CT_Steel_Dark", seg=10)   # conduit up to the tray
    # personnel door: rounded frame, leaf with a round vision port, curved canopy, lamp
    DZ = PL + 1.3
    b.ring("Y", pr(rrect(0.72, 1.32, 0.32)), pr(rrect(0.9, 1.5, 0.48)), WYO - 0.05, WYO + 0.16, "CT_Paint_Orange",
           center=(DOOR_X, 0, DZ), seg=96)
    b.prism("Y", rrect(0.73, 1.33, 0.33), WYO - 0.02, WYO + 0.06, "CT_Steel_Dark", center=(DOOR_X, 0, DZ))
    b.cyl("Y", 0.2, WYO + 0.05, WYO + 0.07, "CT_Glass", center=(DOOR_X, 0, DZ + 0.55), seg=24)
    b.ring("Y", 0.2, 0.26, WYO + 0.05, WYO + 0.09, "CT_Steel", center=(DOOR_X, 0, DZ + 0.55), seg=24)
    b.box((DOOR_X - 0.5, WYO + 0.05, DZ - 0.25), (DOOR_X + 0.5, WYO + 0.12, DZ - 0.18), "CT_Steel")   # push bar
    b.ring("X", 0.5, 0.58, DOOR_X - 1.15, DOOR_X + 1.15, "CT_Steel_Dark", center=(0, WYO, DZ + 1.55),
           arc=(0.0, math.pi / 2), seg=32)                                                         # canopy
    b.lamp((DOOR_X, WYO + 0.2, DZ + 1.55), (0.5, 0.16, 0.08), (0, 0, -1))
    # control panel and electrical cabinet right of the port, conduits up to the cable tray
    b.prism("Y", rrect(0.45, 0.7, 0.12), WYO - 0.02, WYO + 0.3, "CT_Steel_Dark", center=(3.1, 0, 1.6))
    b.prism("Y", rrect(0.33, 0.28, 0.08), WYO + 0.29, WYO + 0.32, "CT_Emissive", center=(3.1, 0, 1.85))
    for k in range(3):
        b.cyl("Y", 0.04, WYO + 0.3, WYO + 0.35, "CT_Hazard" if k == 1 else "CT_Steel", center=(2.85 + 0.25 * k, 0, 1.25), seg=10)
    if fluid:                                                                # pump skid instead of the cabinet
        b.box((1.05, WYO - 0.02, PL - 0.02), (2.7, WYO + 0.5, PL + 0.14), "CT_Steel_Dark")
        b.cyl("X", 0.24, 1.15, 1.95, "CT_Paint_Orange", center=(0, WYO + 0.27, PL + 0.55), seg=24)        # motor
        for xb in (1.3, 1.55, 1.8):
            b.cyl("X", 0.26, xb - 0.03, xb + 0.03, "CT_Steel_Dark", center=(0, WYO + 0.27, PL + 0.55), seg=24)
        b.cyl("X", 0.12, 1.95, 2.1, "CT_Steel", center=(0, WYO + 0.27, PL + 0.55), seg=16)                 # coupling
        b.cyl("Y", 0.34, WYO + 0.06, WYO + 0.48, "CT_Steel_Dark", center=(2.35, 0, PL + 0.55), seg=32)    # volute
        b.cyl("Y", 0.36, WYO + 0.2, WYO + 0.32, "CT_Paint_Orange", center=(2.35, 0, PL + 0.55), seg=32)
        b.rod((2.35, WYO + 0.27, PL + 0.85), (2.35, WYO + 0.27, 2.55), 0.12, "CT_Steel", seg=16)          # discharge
        b.rod((2.35, WYO + 0.27, 2.55), (2.35, WYO - 0.02, 2.55), 0.12, "CT_Steel", seg=16)
        b.ellipsoid((2.35, WYO + 0.27, 2.55), (0.12, 0.12, 0.12), "CT_Steel", segs=(16, 8))
        b.cyl("Y", 0.2, WYO - 0.02, WYO + 0.06, "CT_Steel_Dark", center=(2.35, 0, 2.55), seg=20)
        b.cyl("Z", 0.16, 1.9, 2.05, "CT_Steel_Dark", center=(2.35, WYO + 0.27, 0), seg=16)               # gauge
        b.cyl("Y", 0.09, WYO + 0.37, WYO + 0.42, "CT_Paint_Light", center=(2.35, 0, 2.2), seg=16)
    else:
        b.prism("Y", rrect(0.6, 1.0, 0.15), WYO - 0.02, WYO + 0.4, "CT_Paint_Light", center=(1.95, 0, PL + 1.0))
        b.box((1.94, WYO + 0.39, PL + 0.1), (1.96, WYO + 0.42, PL + 1.9), "CT_Steel_Dark")             # door seam
        b.prism("Y", rrect(0.16, 0.1, 0.05, 4), WYO + 0.39, WYO + 0.42, "CT_Hazard", center=(1.6, 0, PL + 1.7))
        for k in range(3):
            b.cyl("Y", 0.035, WYO + 0.39, WYO + 0.43, "CT_Emissive", center=(2.15 + 0.13 * k, 0, PL + 1.75), seg=10)
        for xc in (1.65, 1.95, 2.25):
            b.rod((xc, WYO + 0.2, PL + 2.0), (xc, WYO + 0.2, 4.62), 0.04, "CT_Steel_Dark", seg=8)
    b.box((-3.9, WYO - 0.02, 4.6), (3.9, WYO + 0.42, 4.64), "CT_Steel")                             # cable tray
    for yl in (WYO + 0.04, WYO + 0.42):
        b.box((-3.9, yl - 0.02, 4.6), (3.9, yl, 4.8), "CT_Steel")
    for x in (-3.5, -1.5, 0.5, 2.5):
        b.box((x - 0.04, WYO - 0.02, 4.5), (x + 0.04, WYO + 0.42, 4.6), "CT_Steel_Dark")

    # --- ladder on the +X apex
    st_ladder(b, PL, H - 0.2)

    # --- pod-bay gallery: slanted glass capsule round the lift shaft, mullions, transom, consoles inside
    poly0, poly1 = capsule(-0.4, 24), capsule(0.05, 24)
    b.ring("Z", ST_SHAFT_HOLE, pr(capsule(-0.15)), 12.93, GZ0, "CT_Steel_Dark", seg=ST_SEG)            # floor
    cap_ring(b, -0.53, -0.2, GZ0 - 0.05, GZ0 + 0.18, "CT_Steel_Dark")                               # sill
    bm, gi = b.bm, b._mi("CT_Glass")
    m = len(poly0)
    for i in range(m):
        j = (i + 1) % m
        e = Vector(poly0[j]) - Vector(poly0[i])
        nrm = Vector((e.y, -e.x, 0)).normalized()
        quad = [bm.verts.new((*poly0[i], GZ0)), bm.verts.new((*poly0[j], GZ0)),
                bm.verts.new((*poly1[j], GZ1)), bm.verts.new((*poly1[i], GZ1))]
        f = bm.faces.new(quad)
        f.normal_update()
        if f.normal.dot(nrm) < 0:
            f.normal_flip()
        f.material_index, f.smooth = gi, True
    acc, last = 0.0, -9.0                                                    # mullions every ~1.7 m round
    for i in range(m):
        if acc - last >= 1.7:
            pb, pt = Vector((*poly0[i], GZ0 + 0.1)), Vector((*poly1[i], GZ1 + 0.05))
            nv = (Vector((*poly0[i], 0)) - Vector((math.copysign(min(abs(poly0[i][0]), ST_EC), poly0[i][0]), 0, 0))).normalized()
            b.beam(pb + nv * 0.05, pt + nv * 0.05, 0.1, 0.1, "CT_Steel_Dark", up=tuple(nv))
            last = acc
        acc += (Vector(poly0[(i + 1) % m]) - Vector(poly0[i])).length
    cap_ring(b, -0.2, -0.1, (GZ0 + GZ1) / 2 - 0.03, (GZ0 + GZ1) / 2 + 0.03, "CT_Steel_Dark")        # transom
    for sx in (-1, 1):                                                       # consoles at the ends, facing the shaft
        xa, xb = sorted((sx * 5.0, sx * 5.7))
        b.prism("Z", rrect(0.35, 1.2, 0.15), GZ0, GZ0 + 0.85, "CT_Paint_Light", center=(sx * 5.35, 0, 0))
        b.beam((sx * 5.15, -1.0, GZ0 + 1.15), (sx * 5.15, 1.0, GZ0 + 1.15), 0.08, 0.5, "CT_Steel_Dark", up=(-sx * 0.3, 0, 1))
        b.beam((sx * 5.1, -0.9, GZ0 + 1.15), (sx * 5.1, 0.9, GZ0 + 1.15), 0.02, 0.4, "CT_Emissive", up=(-sx * 0.3, 0, 1))
    for sy in (-1, 1):                                                       # ceiling light strips
        b.box((-4.0, sy * 2.95 - 0.06, GZ1 - 0.08), (4.0, sy * 2.95 + 0.06, GZ1 - 0.02), "CT_Emissive")

    # --- header, roof deck, low parapet, stack ring the modules sit on (shared with modules), and the shaft
    st_roof(b, H, GZ1 - 0.05)
    lift_shaft(b, z0 - 0.3, H - 0.2, SHAFT_HL, SHAFT_HW)
    b.socket("TubeAttach", axis, 0)
    b.socket("Stack", (0, 0, H), 0)
    return b.build(col)


def build_station_clamp(col):
    """The station's clamp arms and docking collar: everything that touches the tube. Same origin and axes as
    SM_CargoTube_StationBase (station floor centre, -Y faces the tube), so placed at the station's origin it sits
    exactly where these parts were in the base. The game pitches it round its TubeAttach socket (the tube axis
    under the hatch) to follow a sloped tube; the station body stays level."""
    b = Builder("SM_CargoTube_StationClamp", bevel=0.03, bevel_segments=1)
    HX, HY = ST_L / 2, ST_D / 2
    hx, z0, z1 = POD_L / 2 + 0.6, R - POD_R - 0.7, R + POD_R + 0.7   # hatch opening, as in build_station_base
    yt = -(HY - 0.4)
    axis = (0, -ST_SIDE, R)
    # clamp arms that hold the station on the tube (round the tube axis, outside its radius), on the columns
    for xc in (-(HX - 0.5), HX - 0.5):
        a_rod = math.asin(TIER_Z / ROD_RO)                  # outer rods at +-this round the tube axis
        a_gap = a_rod + math.radians(10)                    # arms stay ~10 degrees (1.4 m) clear of them
        for arc in ((a_gap, math.radians(72)), (math.radians(-64), -a_gap)):
            b.ring("X", R + 0.02, R + 0.08, xc - 0.35, xc + 0.35, "CT_Rubber", center=axis, arc=arc)
            b.ring("X", R + 0.08, R + 0.5, xc - 0.4, xc + 0.4, "CT_Paint_Orange", center=axis, arc=arc)
            b.ring("X", R + 0.4, R + 0.62, xc - 0.12, xc + 0.12, "CT_Steel_Dark", center=axis, arc=arc)
            a = arc[1] if arc[1] > 0 else arc[0]
            p = Vector((xc, axis[1] + (R + 0.35) * math.cos(a), axis[2] + (R + 0.35) * math.sin(a)))
            b.cbox(p, (0.9, 0.7, 0.7), "CT_Steel_Dark")
            b.bolts_on_face([p + Vector((dx, 0, 0.35 * (1 if a > 0 else -1))) for dx in (-0.25, 0.25)], (0, 0, 1 if a > 0 else -1),
                            size=0.06, height=0.08)
    # docking collar: a bellows tunnel round the hatch frame from the station face toward the tube, stopping
    # 5 cm off the tube's rib crest; its side walls are slotted where the outer rods (at the tier heights) pass
    y_out, y_in = yt - 0.4, -ST_SIDE + R + 0.03          # station face, collar end (station-local Y)
    cx, cz0, cz1 = hx + 0.5, z0 - 0.5, z1 + 0.5          # inside of the collar = outside of the hatch frame
    t = 0.08
    slots = sorted((R + sz * TIER_Z - ROD_R - 0.15, R + sz * TIER_Z + ROD_R + 0.15) for sz in (-1, 1))
    side_z = [(cz0 - t, slots[0][0]), (slots[0][1], slots[1][0]), (slots[1][1], cz1 + t)]
    for frac, mat, th in ((0.0, "CT_Rubber", t), (0.5, "CT_Steel_Dark", t + 0.06), (1.0, "CT_Steel_Dark", t + 0.06)):
        if frac == 0.0:      # rubber sleeve over the whole depth
            ya, yb = y_in + 0.02, y_out + 0.02   # 2 cm short of the seal ring's face, 2 cm into the hatch frame
        else:                # steel stiffener frames: one mid-depth, one at the tube end (seal ring)
            yc = y_out + (y_in - y_out) * frac
            ya, yb = sorted((yc - 0.06, yc + 0.06))
            ya = max(ya, y_in)
        ya, yb = sorted((ya, yb))
        off = (th - t) / 2
        for zc in (cz0 - t / 2, cz1 + t / 2):                          # top and bottom walls
            b.box((-cx - th, ya, zc - th / 2), (cx + th, yb, zc + th / 2), mat)
        for sx in (-1, 1):                                              # side walls, slotted for the rods
            e = 0.01 if off == 0 else 0.0      # sleeve sides stop 1 cm inside the top/bottom walls' faces
            xa, xb = sorted((sx * (cx - off), sx * (cx + t + off - e)))
            for i, (za, zb) in enumerate(side_z):
                za += e if i == 0 else 0.0
                zb -= e if i == len(side_z) - 1 else 0.0
                b.box((xa, ya, za), (xb, yb, zb), mat)
    b.socket("TubeAttach", axis, 0)
    return b.build(col)


def build_station_module(col, fluid=False):
    """Stackable station module, origin on its floor centre (= the Stack socket below it). Same footprint and
    language as the base, StationModuleHeightCm tall: the corner columns carry on from below, a floor flange, a
    band of cladding plates with one belt port centred on the flat outer face (ConveyorIn1, two-way in code), a curved glass band all round showing the storage hall (loader arms reaching into the shaft from
    both ends, orange cargo canisters, a feed chute from the port), a top flange with corner platforms and the
    same roof deck and stack ring as the base. The shaft runs straight through; risers and ladder carry on."""
    b = Builder("SM_CargoTube_FluidStationModule" if fluid else "SM_CargoTube_StationModule", bevel=0.03, bevel_segments=1)
    HX, HY = ST_L / 2, ST_D / 2
    WYO = ST_WYO
    H = constant("StationModuleHeightCm") / 100.0
    G1, G2 = (0.3, 0.95), (H - 1.3, H - 0.65)            # floor and top flanges
    WZ0, WZ1 = 3.75, G2[0] - 0.1                          # glass band

    # --- floor slab, hazard edge round the shaft
    b.ring("Z", ST_SHAFT_HOLE, pr(capsule(0.43)), 0.0, 0.3, "CT_Steel_Dark", seg=ST_SEG)
    b.ring("Z", ST_SHAFT_HOLE, pr(stadium(SHAFT_HL + 0.5, SHAFT_HW + 0.5)), 0.3, 0.32, "CT_Hazard", seg=128)

    # --- shell: dark below the glass, light above; curved glass band with mullions, sill and head
    cap_ring(b, -0.25, 0.0, 0.28, WZ0 + 0.05, "CT_Steel_Dark")
    cap_ring(b, -0.25, 0.0, WZ1 - 0.05, G2[1] - 0.05, "CT_Paint_Light")
    b.shell("Z", pr(capsule(-0.1)), WZ0, WZ1, "CT_Glass", seg=ST_SEG)
    for p, n, t in cap_walk(-0.02, 1.6, 0.8):
        b.beam(Vector((p.x, p.y, WZ0)), Vector((p.x, p.y, WZ1)), 0.1, 0.16, "CT_Steel_Dark", up=tuple(n))
    cap_ring(b, -0.2, -0.04, (WZ0 + WZ1) / 2 + 0.3 - 0.03, (WZ0 + WZ1) / 2 + 0.3 + 0.03, "CT_Steel_Dark")   # transom
    cap_ring(b, -0.2, 0.22, WZ0 - 0.12, WZ0, "CT_Paint_Orange")                                    # sill
    cap_ring(b, -0.2, 0.1, WZ1, WZ1 + 0.08, "CT_Steel_Dark")                                       # head

    # --- frame
    for sx in (-1, 1):
        for sy in (-1, 1):
            st_column(b, sx, sy, 0.0, H, (G1, G2))
    st_flange(b, *G1)
    st_flange(b, *G2)
    st_platforms(b, G2[1])

    # --- lower band: cladding plates, the one belt port with its lamp; risers and ladder carry on from below
    # One port per module (user decision 2026-11-22); the +X housing it used to share the face with is gone.
    st_panels(b, [(G1[1] + 0.05, WZ0 - 0.17)])
    xp = -constant("StationModulePortXCm") / 100.0                    # centred on the face (2026-11-25)
    PZ = constant("FluidStationModulePipeZCm") / 100.0
    if fluid:
        # socket PipeIn1. The 2 m flange (PZ +- 1.0) must clear the floor flange's top lip (G1 = 0.95 m).
        assert PZ - PIPE_FLANGE_R >= G1[1], (PZ, G1)
        pipe_port(b, xp, HY, PZ, "In1", sign=1)
    else:
        conveyor_port(b, xp, HY, 1.35, "In1", sign=1, role="both")      # two-way in code (Supply in, Request out)
    # lamp over the port, under the glass band's sill (WZ0 - 0.12)
    b.lamp((xp, WYO + 0.12, 3.38 if fluid else 2.95), (1.0, 0.16, 0.12), (0, 1, 0))
    st_risers(b, 1.3, H - 1.6, (2.4, 5.0))
    st_ladder(b, 0.8, H - 0.2, rung0=0.8)

    # --- inside: shaft, loader arms on the end axes, cargo canisters, feed chutes, ceiling lights
    lift_shaft(b, 0.0, H, SHAFT_HL, SHAFT_HW)
    for sx in (-1, 1):
        if fluid:                                                            # pump with a hose arm into the shaft
            px = sx * 5.9
            b.cyl("Z", 0.55, 0.3, 0.6, "CT_Steel_Dark", center=(px, 0, 0), seg=32)
            b.bolt_ring("Z", (px, 0, 0), 0.47, 8, 0.6, size=0.035, height=0.04)
            b.cyl("Z", 0.42, 0.6, 1.5, "CT_Steel_Dark", center=(px, 0, 0), seg=32)
            b.cyl("Z", 0.45, 0.95, 1.1, "CT_Paint_Orange", center=(px, 0, 0), seg=32)
            b.cyl("Z", 0.32, 1.5, 2.3, "CT_Paint_Orange", center=(px, 0, 0), seg=32)                      # motor
            for zb in (1.7, 1.9, 2.1):
                b.cyl("Z", 0.34, zb - 0.03, zb + 0.03, "CT_Steel_Dark", center=(px, 0, 0), seg=32)
            hx = sx * (SHAFT_HL + 0.45)
            b.rod((px, 0, 2.3), (px, 0, 3.6), 0.12, "CT_Steel", seg=16)
            b.ellipsoid((px, 0, 3.6), (0.12, 0.12, 0.12), "CT_Steel", segs=(16, 8))
            b.rod((px, 0, 3.6), (hx, 0, 3.6), 0.12, "CT_Steel", seg=16)
            b.cyl("X", 0.2, *sorted((hx, hx + sx * 0.35)), "CT_Steel_Dark", center=(0, 0, 3.6), seg=20)    # coupler
            b.cyl("X", 0.15, *sorted((hx - sx * 0.08, hx)), "CT_Hazard", center=(0, 0, 3.6), seg=20)
            b.rod((px, 0, 3.6), (px, 0, G2[1] - 0.05), 0.08, "CT_Steel", seg=12)                         # hanger
        else:
            base = Vector((sx * 5.9, 0.0, 0.3))
            b.cyl("Z", 0.6, 0.3, 0.85, "CT_Steel_Dark", center=(base.x, base.y, 0), seg=24)
            b.bolt_ring("Z", (base.x, base.y, 0), 0.5, 8, 0.85, size=0.04, height=0.04)
            b.cyl("Z", 0.45, 0.85, 1.5, "CT_Paint_Orange", center=(base.x, base.y, 0), seg=24)
            j1 = Vector((sx * 5.5, 0.0, 4.6))
            j2 = Vector((sx * (SHAFT_HL + 0.5), 0.0, 3.4))
            b.beam(base + Vector((0, 0, 1.3)), j1, 0.35, 0.45, "CT_Paint_Orange", up=(0, 1, 0))
            b.cyl("Y", 0.3, -0.4, 0.4, "CT_Steel_Dark", center=(j1.x, 0, j1.z), seg=16)
            b.beam(j1, j2, 0.28, 0.35, "CT_Paint_Orange", up=(0, 1, 0))
            b.rod(base + Vector((-sx * 0.3, 0.25, 1.4)), j1 + Vector((sx * 0.3, 0.25, -0.6)), 0.07, "CT_Steel", seg=10)   # ram
            b.cbox(j2 + Vector((0, 0, -0.3)), (0.5, 0.7, 0.6), "CT_Steel_Dark")
            for dy in (-0.25, 0.25):
                b.beam(j2 + Vector((0, dy, -0.6)), j2 + Vector((-sx * 0.35, dy, -1.0)), 0.06, 0.12, "CT_Steel")
        for sy in (-1, 1):                                                   # canisters (cargo) or glass tanks (fluid)
            c = (sx * (ST_EC + 2.3 * math.cos(math.radians(70))), sy * 2.3 * math.sin(math.radians(70)), 0)
            b.cyl("Z", 0.66, 0.3, 0.6, "CT_Steel_Dark", center=c, seg=32)
            if fluid:
                b.shell("Z", 0.58, 0.6, 4.7, "CT_Glass", center=c, seg=40)
                b.cyl("Z", 0.52, 0.6, 3.5 + 0.5 * sy * sx, "CT_Fluid", center=c, seg=40)
                for k in range(4):                                           # cage bars
                    a = math.pi / 4 + k * math.pi / 2
                    q = (c[0] + 0.6 * math.cos(a), c[1] + 0.6 * math.sin(a))
                    b.rod((*q, 0.6), (*q, 4.7), 0.03, "CT_Steel_Dark", seg=8)
            else:
                b.cyl("Z", 0.58, 0.6, 4.7, "CT_Paint_Orange", center=c, seg=32)
            for zb in (1.3, 2.65, 4.0):
                b.ring("Z", 0.58, 0.64, zb - 0.06, zb + 0.06, "CT_Steel", center=c, seg=32)
            b.ellipsoid((c[0], c[1], 4.7), (0.58, 0.58, 0.32), "CT_Steel_Dark", half_above=0.0, segs=(32, 12))
            b.cyl("Z", 0.12, 4.9, G2[1] - 0.05, "CT_Steel", center=c, seg=12)
            b.prism("Y", rrect(0.2, 0.12, 0.05, 4), c[1] - sy * 0.62, c[1] - sy * 0.59, "CT_Hazard", center=(c[0], 0, 2.0))
    if fluid:                                                                # riser pipe from the port
        b.rod((xp, WYO - 0.45, PZ), (xp, WYO - 0.2, PZ), 0.16, "CT_Steel", seg=16)
        b.ellipsoid((xp, WYO - 0.45, PZ), (0.16, 0.16, 0.16), "CT_Steel", segs=(16, 8))
        b.rod((xp, WYO - 0.45, PZ), (xp, WYO - 0.45, G2[1] - 0.05), 0.16, "CT_Steel", seg=16)
        for zb in (2.6, 4.2, 5.6):
            b.cyl("Z", 0.21, zb - 0.05, zb + 0.05, "CT_Steel_Dark", center=(xp, WYO - 0.45, 0), seg=16)
    else:                                                                    # chute from the port housing
        b.prism("Z", rrect(0.35, 0.2, 0.08), 2.4, H - 1.6, "CT_Steel", center=(xp, WYO - 0.45, 0))
        for zb in (3.2, 4.4, 5.6):
            b.prism("Z", rrect(0.39, 0.24, 0.1), zb, zb + 0.08, "CT_Steel_Dark", center=(xp, WYO - 0.45, 0))
    for sy in (-1, 1):
        b.box((-3.5, sy * 3.0 - 0.06, G2[1] - 0.11), (3.5, sy * 3.0 + 0.06, G2[1] - 0.05), "CT_Emissive")

    # --- roof (ceiling is the header) and the stack ring
    st_roof(b, H, G2[1] - 0.05)
    b.socket("Stack", (0, 0, H), 0)
    return b.build(col)


# ---------------------------------------------------------------- junction and turnaround
def hub_body(b, radius, seg, rot, floor=True, outline=None, glass_arcs=None, base=True, top_hole=None):
    """Shared junction/turnaround housing round the tube level: concrete plinth, battered steel skirt,
    glass wall band with mullions, light upper band, sloped roof with beacon and vents, and inside a
    floor at deck height with a turntable carrying both lane rails (floor=False leaves the middle open: the
    junction, where the plate read as a road slab across the tube level, user ask 2026-11-25).
    outline: a convex polygon (vertices at `radius` scale) instead of the regular seg-gon; glass_arcs: then the glass
    wall, its bands and mullions only on these (a0, a1) angle ranges, the rest left open for the caller's bulkheads.
    base=False: no plinth or skirt (a housing that hangs in the line, the bottom entry junction); a bottom plate with
    a round hole of JunctionBottomHoleRadiusCm closes it instead, under the orange band (a ring too, so the hole stays
    open: user report 2026-11-26, the band was a capped loft that sealed it).
    top_hole (m): a round hole through ceiling and roof for a collar going up (the top port): the roof is a low cone
    ring rising JunctionTopRoofRiseCm from its lip to an orange sleeve round the hole; no beacon disk or mast.
    Returns (glass_lo, glass_hi, top)."""
    Z = axis_frame("Z")
    smooth = seg > 12

    def poly(r):
        if outline is not None:
            return [(x * r / radius, y * r / radius) for x, y in outline]
        return circle(r, seg, rot)

    lo, hi = TUBE_Z - R - 0.8, TUBE_Z + R + 0.8
    if base:
        b.loft(Z, [(0.0, poly(radius + 1.0)), (0.3, poly(radius + 1.0)), (0.45, poly(radius + 0.9))], "CT_Concrete")
        b.loft(Z, [(0.45, poly(radius + 0.7)), (lo - 0.3, poly(radius + 0.15))], "CT_Steel_Dark", smooth=smooth)
    else:
        hole = constant("JunctionBottomHoleRadiusCm") / 100.0
        b.holed_plate(poly(radius + 0.25), hole, lo - 0.6, lo - 0.3, "CT_Steel_Dark", seg=96)
        b.ring("Z", hole - 0.05, hole + 0.25, lo - 0.62, lo - 0.28, "CT_Paint_Orange", seg=SEG)   # hole rim
    if base:
        b.loft(Z, [(lo - 0.3, poly(radius + 0.25)), (lo, poly(radius + 0.25))], "CT_Paint_Orange", smooth=smooth)
    else:   # a ring from the hole rim out, or its caps would seal the hole
        b.ring("Z", hole + 0.2, pr(poly(radius + 0.25)), lo - 0.3, lo, "CT_Paint_Orange", seg=96)
    if glass_arcs is None:
        b.shell("Z", radius - 0.07, lo, hi, "CT_Glass", seg=seg, rot=rot)
        for zt in (lo + (hi - lo) / 3, lo + 2 * (hi - lo) / 3):
            b.ring("Z", radius - 0.12, radius + 0.06, zt - 0.08, zt + 0.08, "CT_Steel_Dark", seg=seg, rot=rot)
    else:
        edge = poly(radius)
        for arc in glass_arcs:   # 2 steps: the middle sample lies on the straight edge, so the pane stays flat
            b.shell("Z", lambda a: poly_radius(edge, a) - 0.07, lo, hi, "CT_Glass", seg=2 * TAU / (arc[1] - arc[0]), arc=arc)
            for zt in (lo + (hi - lo) / 3, lo + 2 * (hi - lo) / 3):
                b.ring("Z", lambda a: poly_radius(edge, a) - 0.12, lambda a: poly_radius(edge, a) + 0.06,
                       zt - 0.08, zt + 0.08, "CT_Steel_Dark", seg=2 * TAU / (arc[1] - arc[0]), arc=arc)
    if top_hole is None:
        b.loft(Z, [(hi, poly(radius)), (hi + 1.2, poly(radius))], "CT_Paint_Light", smooth=smooth)
        b.loft(Z, [(hi + 1.2, poly(radius + 0.35)), (hi + 1.5, poly(radius + 0.35))], "CT_Steel_Dark", smooth=smooth)
        b.loft(Z, [(hi + 1.5, poly(radius + 0.1)), (hi + 4.0, poly(radius * 0.55))], "CT_Steel_Dark", smooth=smooth)
        top = hi + 4.0
        b.cyl("Z", radius * 0.25, top, top + 0.5, "CT_Paint_Orange", seg=32)
        b.cyl("Z", 0.35, top + 0.5, top + 1.1, "CT_Steel_Dark", seg=16)
        b.ellipsoid((0, 0, top + 1.1), (0.4, 0.4, 0.4), "CT_Emissive", half_above=0.0, segs=(16, 8))
        vent_top = top + 0.6

        def roof_z(f):     # roof surface height at f * radius
            return hi + 1.5 + 2.5 * (1 - (f - 0.55) / 0.45)
    else:
        rise = constant("JunctionTopRoofRiseCm") / 100.0
        top = hi + 1.5 + rise
        r_top = top_hole + 0.4
        b.ring("Z", top_hole, pr(poly(radius)), hi, hi + 1.2, "CT_Paint_Light", seg=96)              # ceiling ring
        b.ring("Z", top_hole, pr(poly(radius + 0.35)), hi + 1.2, hi + 1.5, "CT_Steel_Dark", seg=96)
        b.loft(Z, [(hi + 1.5, poly(radius + 0.1)), (top, poly(r_top))], "CT_Steel_Dark", smooth=smooth, caps=False)
        b.ring("Z", top_hole - 0.05, top_hole + 0.6, hi - 0.02, top + 0.3, "CT_Paint_Orange", seg=SEG)  # sleeve round the hole
        vent_top = top + 1.2

        def roof_z(f):
            return hi + 1.5 + rise * (radius + 0.1 - f * radius) / (radius + 0.1 - r_top)
    for k in range(2):
        a = math.pi / 3 + k * math.pi
        rv = (poly_radius(poly(radius), a) if outline is not None else radius) * 0.75
        x, y = rv * math.cos(a), rv * math.sin(a)
        zr = roof_z(0.75) - 0.4
        b.cyl("Z", 0.45, zr, vent_top, "CT_Steel", center=(x, y, 0), seg=16)
        b.cyl("Z", 0.62, vent_top, vent_top + 0.15, "CT_Steel_Dark", center=(x, y, 0), seg=16)
    if glass_arcs is not None:     # a post on each glass edge, where the panes meet the caller's bulkheads
        edge = poly(radius)
        mull = [(poly_radius(edge, a) * math.cos(a), poly_radius(edge, a) * math.sin(a)) for arc in glass_arcs for a in arc]
    elif outline is not None:
        mull = list(poly(radius))   # a post on every corner
    else:
        n_mull = seg if seg <= 12 else 32
        mull = [(radius * math.cos(a), radius * math.sin(a)) for a in
                ((rot + TAU * k / n_mull) if seg <= 12 else TAU * (k + 0.5) / n_mull for k in range(n_mull))]
    for x, y in mull:
        a = math.atan2(y, x)
        mat, size = ("CT_Paint_Orange", 0.45) if (seg <= 12 or outline is not None) else ("CT_Steel_Dark", 0.18)
        b.beam((x, y, lo - 0.3), (x, y, hi + 1.2), size, size, mat, up=(math.cos(a), math.sin(a), 0))
    # interior: columns, floor below the pods, turntable with a glowing edge (the pods float over it)
    if not floor:
        return lo, hi, top
    tz = TUBE_Z + DECK_Z
    for k in range(8):
        a = TAU * k / 8 + rot
        x, y = radius * 0.62 * math.cos(a), radius * 0.62 * math.sin(a)
        b.ibeam((x, y, 0.45), (x, y, tz - 0.5), 0.5, 0.5, "CT_Steel_Dark", up=(math.cos(a), math.sin(a), 0))
    b.holed_plate(poly(radius - 0.15), radius - 2.2, tz - 0.5, tz, "CT_Steel_Dark", seg=96)
    tr = radius - 2.3
    b.cyl("Z", tr, tz - 0.3, tz, "CT_Steel", seg=SEG)
    b.ring("Z", tr - 0.25, tr + 0.1, tz - 0.3, tz + 0.06, "CT_Paint_Orange", seg=SEG)
    b.ring("Z", tr - 0.2, tr - 0.05, tz + 0.05, tz + 0.09, "CT_Emissive", seg=SEG)   # edge glow, 3 cm proud
    b.cyl("Z", 1.2, tz, tz + 0.4, "CT_Steel_Dark", seg=32)
    b.bolt_ring("Z", (0, 0, 0), 0.9, 16, tz + 0.4, size=0.06)
    for k in range(16):
        a = TAU * k / 16
        b.cyl("Z", 0.18, tz - 0.5, tz - 0.3, "CT_Steel_Dark", center=(tr * 0.95 * math.cos(a), tr * 0.95 * math.sin(a), 0), seg=12)
    return lo, hi, top


def drum_ring(b, along, s, r_in, r_out, rd, t, mat, center=(0, 0, 0), seg=128):
    """Annulus round a horizontal tube axis (along X or Y, on the s side) whose two faces lie on the vertical drum
    surfaces of radius rd (outer) and rd - t (inner) about Z: a curved bulkhead or gasket round a tube opening in a
    round housing. r_in / r_out may be callables of the angle round the tube axis."""
    bm, fr = b.bm, axis_frame(along, center)
    rin = r_in if callable(r_in) else (lambda a, r=r_in: r)
    rout = r_out if callable(r_out) else (lambda a, r=r_out: r)
    angs = [TAU * k / seg for k in range(seg)]

    def vert(rr, a, drum):
        v, w = rr * math.cos(a), rr * math.sin(a)
        return bm.verts.new(fr(s * math.sqrt(max(drum * drum - v * v, 0.0)), v, w))

    outer = [(vert(rin(a), a, rd), vert(rout(a), a, rd)) for a in angs]
    inner = [(vert(rin(a), a, rd - t), vert(rout(a), a, rd - t)) for a in angs]
    faces = []
    for k in range(seg):
        j = (k + 1) % seg
        faces.append(bm.faces.new((outer[k][0], outer[j][0], outer[j][1], outer[k][1])))   # outer face
        faces.append(bm.faces.new((inner[k][0], inner[k][1], inner[j][1], inner[j][0])))   # inner face
        faces.append(bm.faces.new((outer[k][0], inner[k][0], inner[j][0], outer[j][0])))   # opening rim
        faces.append(bm.faces.new((outer[k][1], outer[j][1], inner[j][1], inner[k][1])))   # outer rim
    b._finish(faces, mat)


def junction_collar(b, along, s, rd, u_outer, center, u_start=None):
    """Tube stub of the round junction, from inside the drum wall out to the connection at u_outer (user report
    2026-11-26: the plain tube_collar started 4 m inside the housing, so its rods and glass stuck into the room with
    no collision, and it had none of the tube's ribs). Every part starts where it meets the vertical drum surface of
    radius rd about Z (rd = the middle of the bulkhead, so the cut ends hide in it): glass, wall and outer rods,
    stringers and conduits as on the tube segment, and ribs on the segment's rhythm, one per metre at the half-metre
    marks counted from the connection, so they carry on the tube's own ribs. A rib the drum cuts keeps only its arcs
    outside. A half rib closes the connection face like tube_collar's.
    u_start: a flat start instead (every part starts at u_start, no drum cut): the vertical collars of the bottom entry
    junction, which leave through the bottom plate and the roof (user report 2026-11-26: they used the plain tube_collar
    and looked unlike the side ports)."""
    fr = axis_frame(along, center)

    def u_at(v):        # where the drum surface is at lateral offset v from the tube axis
        if u_start is not None:
            return u_start
        return math.sqrt(max(rd * rd - v * v, 0.0))

    def run(v_reach, prof, mat, smooth=False):
        b.loft(fr, [(s * u_at(v_reach), prof), (s * u_outer, prof)], mat, smooth=smooth)

    seg = 96                                       # glass: one surface, clipped to the drum angle by angle
    angs = [TAU * k / seg for k in range(seg)]
    rows = [(b.bm.verts.new(fr(s * u_at(abs(GLASS_R * math.cos(a)) + 0.05), GLASS_R * math.cos(a), GLASS_R * math.sin(a))),
             b.bm.verts.new(fr(s * u_outer, GLASS_R * math.cos(a), GLASS_R * math.sin(a)))) for a in angs]
    idx = b._mi("CT_Glass")
    for k in range(seg):
        j = (k + 1) % seg
        quad = (rows[k][0], rows[j][0], rows[j][1], rows[k][1]) if s > 0 else (rows[k][1], rows[j][1], rows[j][0], rows[k][0])
        f = b.bm.faces.new(quad)
        f.material_index = idx
        f.smooth = True
    for rr, inward in ((ROD_RI, True), (ROD_RO, False)):   # wall rods inside, outer rods outside; glow as on the tube
        for side in (-1, 1):
            for y, z in rod_spots(rr):
                reach = y + ROD_R + 0.1
                run(reach, [(side * y + px, z + py) for px, py in circle(ROD_R, 20)], "CT_Steel", smooth=True)
                gt, gh = ROD_GLOW
                face = -side if inward else side
                run(reach, rect(gt, gh, side * y + face * (ROD_R + gt - 0.03), z), "CT_Emissive")
    for k in range(10):                            # stringers, as build_tube_segment
        a = TAU * k / 10
        mat = "CT_Paint_Orange" if k in (6, 9) else "CT_Steel"
        v, w = (GLASS_OUT + 0.03) * math.cos(a), (GLASS_OUT + 0.03) * math.sin(a)
        prof = [(v + c * math.cos(a) - d * math.sin(a), w + c * math.sin(a) + d * math.cos(a))
                for c, d in ((-0.05, -0.1), (0.05, -0.1), (0.05, 0.1), (-0.05, 0.1))]
        run(abs(v) + 0.12, prof, mat)
    for a in (math.radians(84), math.radians(96)):   # cable conduits on top
        v, w = (GLASS_OUT + 0.07) * math.cos(a), (GLASS_OUT + 0.07) * math.sin(a)
        run(abs(v) + 0.08, [(v + px, w + py) for px, py in circle(0.07, 10)], "CT_Steel_Dark", smooth=True)
    hw = 0.05
    u_rods = u_at(rod_spots(ROD_RI)[0][0] + ROD_R)   # brackets only where the wall rods are outside the drum
    u = u_outer - 0.5
    while u > u_at(R):
        if u_start is not None or u >= rd:
            spans = [None]
        else:
            alpha = math.acos(min(1.0, math.sqrt(rd * rd - u * u) / R))
            spans = [(-alpha, alpha), (math.pi - alpha, math.pi + alpha)]
        for arc in spans:
            b.ring(along, R_IN + 0.08, R - 0.02, s * u - hw, s * u + hw, "CT_Steel_Dark", center, seg=96, arc=arc)
            b.ring(along, R_IN - 0.03, R_IN + 0.08, s * u - hw, s * u + hw, "CT_Steel", center, seg=96, arc=arc)
        if u > u_rods:
            rod_brackets(b, fr, s * u)
        u -= 1.0
    f0, f1 = sorted((s * (u_outer - 0.12), s * u_outer))   # half rib at the connection face (mates with a tube rib)
    b.ring(along, R_IN, R, f0, f1, "CT_Paint_Orange", center)
    b.bolt_ring(along, center, R - 0.1, 32, s * (u_outer - 0.12), sign=-s, rot=math.pi / 32)


def junction_collar_start(housing_r):
    """Where the junction's tube collars start (m from the centre): far enough inside the drum that the collar's
    portal rings (out to R + 1.2, up to 0.8 m along) stay inside the bulkhead's inner face."""
    return math.sqrt((housing_r - 0.3) ** 2 - (R + 1.2) ** 2) - 0.85


def junction_walkway(b, housing_r, collar_u, hole=None, post_z=0.45):
    """Floor at the tubes' floor height (JunctionWalkwayTopCm, flush with the tube's collision floor) over the whole
    drum (user asks 2026-11-25/26: running out of a tube dropped players 4 m to the plinth, and then into the gaps
    beside a walkway cross). A steel walkway cross marks the way between the ports and runs into each collar; dark
    grating fills the quadrants between its arms out to the wall. Posts down to the plinth. Pods ride well above it
    (the lowest pod bottom is about 3 m higher). Collision: Scripts/create_assets.py.
    hole (m): the bottom entry junction, where pods rise through the middle: the floor is a ring from the hole out to
    the wall instead (walkway arms only from the hole's edge, no centre plate), with a railing round the hole; posts
    stand on post_z (its bottom plate) instead of the plinth."""
    half = constant("JunctionWalkwayWidthCm") / 200.0
    if hole is not None:
        zt = constant("JunctionWalkwayTopCm") / 100.0
        zd = zt - 0.08
        rq = housing_r - 0.32
        end = math.sqrt(rq * rq - half * half)   # arms run to the wall (the collars start in it)
        b.ring("Z", hole, rq, zd - 0.06, zd, "CT_Steel_Dark", seg=SEG)                   # floor ring
        for i in range(int(TAU * (hole + rq) / 2 / 0.6)):                                 # radial slats
            a = TAU * i / int(TAU * (hole + rq) / 2 / 0.6)
            c, sn = math.cos(a), math.sin(a)
            b.beam((hole * c, hole * sn, zd + 0.03), ((rq - 0.05) * c, (rq - 0.05) * sn, zd + 0.03), 0.05, 0.06, "CT_Steel")
        for k in range(4):                                                                # arms from the hole into the collars
            a = k * math.pi / 2
            c, sn = math.cos(a), math.sin(a)

            def P(u, v, z=0.0):
                return (u * c - v * sn, u * sn + v * c, z)

            b.beam(P(hole, 0, zt - 0.03), P(end, 0, zt - 0.03), 2 * half, 0.06, "CT_Steel")
            for v in (-half, half):
                b.beam(P(hole, v, zt - 0.02), P(end, v, zt - 0.02), 0.08, 0.05, "CT_Hazard")
        for k in range(8):                                                                # posts to the bottom plate
            a = TAU * (k + 0.5) / 8
            rr = (hole + rq) / 2
            p = (rr * math.cos(a), rr * math.sin(a))
            b.ibeam((*p, post_z), (*p, zd - 0.06), 0.3, 0.3, "CT_Steel_Dark", up=(math.cos(a), math.sin(a), 0))
        b.railing(circle(hole + 0.08, 32), zt, height=constant("JunctionBottomRailHeightCm") / 100.0, closed=True)
        return
    zt = constant("JunctionWalkwayTopCm") / 100.0
    zd = zt - 0.08                             # top of the frames; the slats stand on them up to zt
    rq = housing_r - 0.32                      # floor edge, just inside the bulkhead and glass
    end = math.sqrt(rq * rq - half * half)     # arms run to the wall, where the collars start
    for k in range(4):
        a = k * math.pi / 2
        c, s = math.cos(a), math.sin(a)

        def P(u, v, z=0.0):
            return (u * c - v * s, u * s + v * c, z)

        for v in (-half + 0.06, half - 0.06):  # walkway arm: edge beams, stringer, slats across
            b.beam(P(half, v, zd - 0.14), P(end, v, zd - 0.14), 0.12, 0.28, "CT_Steel_Dark")
        b.beam(P(half, 0, zd - 0.1), P(end, 0, zd - 0.1), 0.2, 0.2, "CT_Steel_Dark")
        n = max(2, int((end - half) / 0.3))
        for i in range(n + 1):
            u = half + (end - half) * i / n
            b.beam(P(u, -half + 0.02, zd + 0.04), P(u, half - 0.02, zd + 0.04), 0.1, 0.08, "CT_Steel")
        for v in (-half, half):               # hazard edge between walkway and grating
            b.beam(P(half, v, zt - 0.02), P(end, v, zt - 0.02), 0.08, 0.05, "CT_Hazard")
        # quadrant grating between this arm and the next: a dark plate under slats, the wall arc as its edge
        a0, a1 = math.asin(half / rq), math.pi / 2 - math.asin(half / rq)
        quad = [(half, half)] + [(rq * math.cos(t), rq * math.sin(t)) for t in [a0 + (a1 - a0) * i / 24 for i in range(25)]]
        quad = [(x * c - y * s, x * s + y * c) for x, y in quad]
        b.prism("Z", quad, zd - 0.06, zd, "CT_Steel_Dark")
        m = int(rq / 0.6)
        for i in range(1, m):                  # slats along the arm's direction, clipped to the wall
            v = half + (rq - half) * i / m
            u1 = math.sqrt(max(rq * rq - v * v, 0.0)) - 0.05
            if u1 > half + 0.2:
                b.beam(P(half, v, zd + 0.03), P(u1, v, zd + 0.03), 0.05, 0.06, "CT_Steel")
        for u, v in ((housing_r * 0.5, housing_r * 0.5), (housing_r * 0.55, half + 0.3), (half + 0.3, housing_r * 0.55)):
            b.ibeam(P(u, v, 0.45), P(u, v, zd - 0.06), 0.3, 0.3, "CT_Steel_Dark", up=P(1, 0))
    b.box((-half, -half, zd - 0.12), (half, half, zt), "CT_Steel_Dark")                       # centre plate
    b.ibeam((0, 0, 0.45), (0, 0, zd - 0.12), 0.35, 0.35, "CT_Steel_Dark", up=(1, 0, 0))


def build_junction(col, bottom=False):
    """bottom=True: the bottom entry junction (SM_CargoTube_JunctionBottom, ACargoTubeJunctionBottom): a fifth
    collar straight down to a connection 16 m under the crossing (socket Tube4) and a sixth straight up to one 16 m above
    it (socket Tube5, through a hole in the roof), no plinth or ladder, a holed bottom plate and a ring floor round the
    hole.
    4-way junction, origin at ground centre. Round drum housing (JunctionHousingRadiusCm; user ask 2026-11-26: the
    square housing with cut corners felt too cubey). Each tube enters through a solid orange bulkhead curved to the
    drum, with a dark gasket round the tube; narrow glass sits between the four bulkheads. The tube collars start
    inside the drum and run out to the connections 2 foundations out (+-16 m) on X and Y at TUBE_Z (sockets Tube0..3,
    counter-clockwise)."""
    b = Builder("SM_CargoTube_JunctionBottom" if bottom else "SM_CargoTube_Junction", bevel=0.04)
    radius = constant("JunctionHousingRadiusCm") / 100.0
    reach = 2 * GRID
    hb = R + 1.4                                   # bulkhead half-width round each opening, past the gasket
    side = math.asin(hb / radius)                  # each bulkhead spans +-side round its port's direction
    arcs = [(math.pi / 2 * k + side, math.pi / 2 * (k + 1) - side) for k in range(4)]
    hole = constant("JunctionBottomHoleRadiusCm") / 100.0
    lo, hi, top = hub_body(b, radius, 64, 0.0, floor=False, outline=circle(radius, 64), glass_arcs=arcs, base=not bottom,
                           top_hole=hole if bottom else None)
    bulk_lo, bulk_hi = lo - 0.3 - TUBE_Z, hi - TUBE_Z   # skirt top band to the light band, about the tube axis

    def bulk_r(a):
        c, sn = abs(math.cos(a)), abs(math.sin(a))
        return min(hb / c if c > 1e-6 else 1e9, (bulk_hi if math.sin(a) >= 0 else -bulk_lo) / sn if sn > 1e-6 else 1e9)

    collar_u = junction_collar_start(radius)
    for k, (along, s) in enumerate((("X", 1), ("Y", 1), ("X", -1), ("Y", -1))):
        drum_ring(b, along, s, R + 0.5, bulk_r, radius, 0.3, "CT_Paint_Orange", (0, 0, TUBE_Z), seg=192)   # bulkhead
        drum_ring(b, along, s, R - 0.1, R + 0.6, radius + 0.15, 0.5, "CT_Steel_Dark", (0, 0, TUBE_Z))     # gasket
        junction_collar(b, along, s, radius - 0.15, reach, (0, 0, TUBE_Z))
        loc = (s * reach, 0, TUBE_Z) if along == "X" else (0, s * reach, TUBE_Z)
        b.socket(f"Tube{k}", loc, 90 * k)
    if bottom:
        junction_walkway(b, radius, collar_u, hole=hole, post_z=lo - 0.3)
        # Vertical collars, built like the side ones: down from the bottom plate's underside and up from the sleeve's top,
        # each with a dark gasket where it leaves the housing (as the side collars' gaskets on the drum).
        for s, u0 in ((-1, TUBE_Z - (lo - 0.6)), (1, top + 0.3 - TUBE_Z)):
            junction_collar(b, "ZY", s, 0.0, reach, (0, 0, TUBE_Z), u_start=u0)
            g0, g1 = sorted((s * (u0 - 0.05), s * (u0 + 0.45)))
            b.ring("ZY", R - 0.1, R + 0.9, g0, g1, "CT_Steel_Dark", (0, 0, TUBE_Z))
        b.socket("Tube4", (0, 0, TUBE_Z - reach), 0)
        b.socket("Tube5", (0, 0, TUBE_Z + reach), 0)
    else:
        junction_walkway(b, radius, collar_u)
    for k in range(4):
        a = math.pi / 4 + k * math.pi / 2
        n = Vector((math.cos(a), math.sin(a), 0))
        b.lamp(n * (radius + 0.12) + Vector((0, 0, hi + 0.6)), (0.35, 0.35, 0.35), tuple(n))
    if not bottom:   # the bottom entry junction hangs in the line: nothing to climb from
        a = math.pi / 4
        n = Vector((math.cos(a), math.sin(a), 0))
        b.ladder(n * (radius + 0.6) + Vector((0, 0, 0.45)), hi + 1.5, n)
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
    faces reversed and sockets mirrored, is what gets exported. The manifest stays in true UE coordinates.
    Keep the reverse_faces: UE keeps the file's winding (2026-11-20 test with a cube exported mirrored with and
    without it; only the reversed one came in outward). The inside-out meshes seen in game that day were
    stale imports from the retired mirror_art_for_ue.py, not this export."""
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


def shot(cam, col, name, direction, res=(1600, 1000), lens=40, ortho=None, fill=1.0, target=None, cam_loc=None):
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
    if cam_loc:   # explicit camera (interior views)
        cam.data.type = "PERSP"
        cam.data.lens = lens
        cam.location = Vector(cam_loc)
        cam.data.clip_end = 2000
    elif ortho:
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
    place(A["SM_CargoTube_StationClamp"], col, (x, tube_y + ST_SIDE, z))
    for i in range(modules):
        place(A["SM_CargoTube_StationModule"], col, (x, tube_y + ST_SIDE, z + ST_H + 8.0 * i))


# ---------------------------------------------------------------- main
for o in list(bpy.data.objects):
    bpy.data.objects.remove(o)
GRIME_IMG = make_grime_texture()
MAT = {n: make_material(n) for n in MATERIALS}
os.makedirs(EXPORT, exist_ok=True)
os.makedirs(PREVIEWS, exist_ok=True)

assets_col = bpy.data.collections.new("Assets")
bpy.context.scene.collection.children.link(assets_col)
A = {}
FLUID_BUILDERS = (lambda c: build_pod(c, fluid=True), lambda c: build_station_base(c, fluid=True),
                  lambda c: build_station_module(c, fluid=True), lambda c: build_junction(c, bottom=True))
for fn in (build_tube_segment, build_support_cradle, build_support_pole, build_support_base, build_pod,
           build_station_base, build_station_clamp, build_station_module, build_junction, build_turnaround) + FLUID_BUILDERS:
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
if not ICONS_ONLY and not VARIANT:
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

    c_stbase = new_col("Shot_StationBase")
    place(A["SM_CargoTube_StationBase"], c_stbase, (0, 0, 0))
    place(A["SM_CargoTube_StationClamp"], c_stbase, (0, 0, 0))
    human(c_stbase, (-3.0, 5.5, 0))

    c_ststack = new_col("Shot_StationStack")
    place(A["SM_CargoTube_StationBase"], c_ststack, (0, 0, 0))
    place(A["SM_CargoTube_StationClamp"], c_ststack, (0, 0, 0))
    for i in range(2):
        place(A["SM_CargoTube_StationModule"], c_ststack, (0, 0, ST_H + 8.0 * i))
    human(c_ststack, (-3.0, 5.5, 0))

    c_fluid = new_col("Shot_FluidStation")
    place(A["SM_CargoTube_FluidStationBase"], c_fluid, (0, 0, 0))
    place(A["SM_CargoTube_StationClamp"], c_fluid, (0, 0, 0))
    for i in range(2):
        place(A["SM_CargoTube_FluidStationModule"], c_fluid, (0, 0, ST_H + 8.0 * i))
    human(c_fluid, (-3.0, 5.5, 0))

    c_fpod = new_col("Shot_FluidPod")
    place(A["SM_CargoTube_FluidPod"], c_fpod, (0, 0, 0.3 - RAIL_TOP), 0)
    human(c_fpod, (1.5, -4.0, 0))

    c_junction = new_col("Shot_Junction")
    place(A["SM_CargoTube_Junction"], c_junction, (0, 0, 0))
    for k in range(4):
        yaw = 90 * k
        d = Vector((math.cos(math.radians(yaw)), math.sin(math.radians(yaw)), 0))
        place_run(A, c_junction, d * reach + Vector((0, 0, TUBE_Z)), yaw, 8)
    place_pod(A, c_junction, (reach, 0, TUBE_Z), 0, 4, 1)
    human(c_junction, (14, -14, 0))

    c_jbottom = new_col("Shot_JunctionBottom")
    jb_z = reach + 2.0                        # lifted so the bottom collar (16 m under the crossing) clears the floor
    place(A["SM_CargoTube_JunctionBottom"], c_jbottom, (0, 0, jb_z))
    for k in range(4):
        yaw = 90 * k
        d = Vector((math.cos(math.radians(yaw)), math.sin(math.radians(yaw)), 0))
        place_run(A, c_jbottom, d * reach + Vector((0, 0, jb_z + TUBE_Z)), yaw, 8)
    human(c_jbottom, (0, -11.5, jb_z + constant("JunctionWalkwayTopCm") / 100.0))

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
        (c_tube, "02b_tube_interior", dict(direction=(-1, 0, 0), res=(1600, 1000), lens=18,
                                           cam_loc=(0.6, -1.0, TUBE_Z + 0.4), target=(14, -3.2, TUBE_Z - 0.9))),
        (c_support, "03_support", dict(direction=(1.0, -0.8, 0.4), res=(1200, 1200), fill=0.75)),
        (c_pod, "04_pod", dict(direction=(1.0, -1.1, 0.5), fill=0.75)),
        (c_station, "05_station_on_tube", dict(direction=(0.7, 1.0, 0.45), res=(1400, 1200), fill=0.62)),
        (c_station, "06_station_tube_side", dict(direction=(0.45, -1.0, 0.3), res=(1400, 1000), fill=0.6)),
        (c_stbase, "06b_station_base_outer", dict(direction=(-0.8, 1.0, 0.35), res=(1400, 1200), fill=0.72)),
        (c_stbase, "06c_station_base_tube_side", dict(direction=(0.7, -1.0, 0.3), res=(1400, 1200), fill=0.72)),
        (c_ststack, "06d_station_stack", dict(direction=(-0.8, 1.0, 0.3), res=(1200, 1400), fill=0.72)),
        (c_fluid, "10_fluid_station_stack", dict(direction=(-0.8, 1.0, 0.3), res=(1200, 1400), fill=0.72)),
        (c_fluid, "10b_fluid_station_port", dict(direction=(0.45, 1.0, 0.2), res=(1200, 1000), ortho=5.5, target=(0.0, 3.8, 2.4))),
        (c_fpod, "11_fluid_pod", dict(direction=(1.0, -1.1, 0.5), fill=0.75)),
        (c_stbase, "06e_station_port_power", dict(direction=(0.45, 1.0, 0.2), res=(1200, 1000), ortho=5.5, target=(0.0, 3.8, 2.1))),
        (c_junction, "07_junction", dict(direction=(0.8, -1.0, 0.7), fill=0.7)),
        (c_jbottom, "07b_junction_bottom", dict(direction=(0.5, -0.7, -1.0), res=(1600, 1000), lens=20,
                                            cam_loc=(9.0, -12.0, 2.0), target=(0, 0, reach + 2.0 + 2.0))),
        (c_jbottom, "07c_junction_bottom_top", dict(direction=(0.8, -1.0, 0.75), fill=0.7)),
        (c_turn, "08_turnaround", dict(direction=(0.6, -1.0, 0.55), fill=0.75)),
        (c_hero, "09_overview", dict(direction=(0.55, -1.0, 0.7), lens=35, fill=0.72)),
    ]
    if not only:
        for f in os.listdir(PREVIEWS):
            if f.endswith(".png"):
                os.remove(os.path.join(PREVIEWS, f))
    for col_, name, kw in shots:
        if not only or any(o and o in name for o in only.split(",")):
            shot(cam, col_, name, **kw)



# ---------------------------------------------------------------- build menu icons
def icon_shot(cam, col, name, direction, margin=1.08):
    """Square icon of col on a transparent background, perspective 3/4 view fitted to the meshes.
    Writes <name>_256.png (big icon) and <name>_64.png (small icon, rendered, not scaled down)."""
    sc = bpy.context.scene
    for c in bpy.context.view_layer.layer_collection.children:
        c.exclude = c.name != col.name
    bpy.context.view_layer.update()   # new instances have identity matrix_world until the depsgraph runs
    pts = [o.matrix_world @ Vector(c) for o in col.objects if o.type == "MESH" for c in o.bound_box]
    centre = sum(pts, Vector()) / len(pts)
    d = Vector(direction).normalized()
    cam.data.type = "PERSP"
    cam.data.lens = 60
    cam.data.sensor_fit = "AUTO"
    cam.rotation_euler = (-d).to_track_quat("-Z", "Y").to_euler()
    cam.location = centre + d * 1000
    sc.render.resolution_x = sc.render.resolution_y = 512   # fit in the square frame the icons render at
    sc.render.resolution_percentage = 100
    bpy.context.view_layer.update()
    flat = [v for p in pts for v in p]
    loc, _ = cam.camera_fit_coords(bpy.context.evaluated_depsgraph_get(), flat)
    cam.location = centre + (Vector(loc) - centre) * margin
    cam.data.clip_end = 5000
    for size in (256, 64):
        sc.render.resolution_x = sc.render.resolution_y = size * 2
        sc.render.resolution_percentage = 50
        sc.render.filepath = os.path.join(ICONS, f"{name}_{size}.png")
        log(f"icon {name}_{size}")
        bpy.ops.render.render(write_still=True)


if ICONS_ONLY:
    os.makedirs(ICONS, exist_ok=True)

    def icon_col(n):
        c = bpy.data.collections.new(n)
        bpy.context.scene.collection.children.link(c)
        return c

    i_tube = icon_col("Icon_Tube")            # short run with a pod in each lane
    place_run(A, i_tube, (0, 0, 0), 0, 20)
    place_pod(A, i_tube, (0, 0, 0), 0, 6, 1)
    place_pod(A, i_tube, (0, 0, 0), 0, 14, -1)

    i_support = icon_col("Icon_Support")      # the assembled support, pole cut short so it stays readable
    base_top = 0.3 * SUP_S
    place(A["SM_CargoTube_SupportBase"], i_support, (0, 0, 0))
    place(A["SM_CargoTube_SupportPole"], i_support, (0, 0, base_top), 0, (1, 1, 4.0))
    place(A["SM_CargoTube_SupportCradle"], i_support, (0, 0, base_top + 4.0 + 3.8 * SUP_S))

    i_station = icon_col("Icon_Station")
    place(A["SM_CargoTube_StationBase"], i_station, (0, 0, 0))
    place(A["SM_CargoTube_StationClamp"], i_station, (0, 0, 0))

    i_pod = icon_col("Icon_Pod")              # research upgrades for pods
    place(A["SM_CargoTube_Pod"], i_pod, (0, 0, 0))

    i_module = icon_col("Icon_StationModule")
    place(A["SM_CargoTube_StationModule"], i_module, (0, 0, 0))

    i_fstation = icon_col("Icon_FluidStation")   # Fluid Tube Station and its module (code 2026-11-25)
    place(A["SM_CargoTube_FluidStationBase"], i_fstation, (0, 0, 0))
    place(A["SM_CargoTube_StationClamp"], i_fstation, (0, 0, 0))

    i_fmodule = icon_col("Icon_FluidStationModule")
    place(A["SM_CargoTube_FluidStationModule"], i_fmodule, (0, 0, 0))

    i_jbottom = icon_col("Icon_JunctionBottom")   # seen from below, so the fifth collar reads
    place(A["SM_CargoTube_JunctionBottom"], i_jbottom, (0, 0, 0))

    i_junction = icon_col("Icon_Junction")   # the 4-way housing; its collars already carry the four arms
    place(A["SM_CargoTube_Junction"], i_junction, (0, 0, 0))

    assets_col.hide_render = True
    cam = setup_render()
    sc = bpy.context.scene
    sc.render.film_transparent = True
    sc.render.image_settings.color_mode = "RGBA"
    sc.render.image_settings.color_depth = "8"
    try:
        sc.view_settings.look = "AgX - Medium High Contrast"
    except TypeError:
        log("look 'AgX - Medium High Contrast' missing, keeping the default")
    sc.world.node_tree.nodes["Background"].inputs["Strength"].default_value = 1.1
    for col_, name, direction in [
        (i_tube, "IC_CargoTube", (0.55, -1.0, 0.45)),
        (i_support, "IC_CargoTubeSupport", (1.0, -0.8, 0.35)),
        (i_station, "IC_CargoTubeStation", (-0.8, 1.0, 0.45)),
        (i_module, "IC_CargoTubeStationModule", (-0.8, 1.0, 0.55)),
        (i_fstation, "IC_CargoTubeFluidStation", (-0.8, 1.0, 0.45)),
        (i_fmodule, "IC_CargoTubeFluidStationModule", (-0.8, 1.0, 0.55)),
        (i_junction, "IC_CargoTubeJunction", (0.8, -1.0, 0.7)),
        (i_jbottom, "IC_CargoTubeJunctionBottom", (0.8, -1.0, -0.3)),
        (i_pod, "IC_CargoPod", (1.0, -1.1, 0.5)),
    ]:
        icon_shot(cam, col_, name, direction)
    log("icons done")
else:
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "CargoTubeModels.blend"))
log("done")
