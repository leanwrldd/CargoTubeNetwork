# Generates the Cargo Tube Station window art: a plain backdrop plus 9-slice pieces the widget
# code places and stretches. This script IS the layered source: every layer is a function below.
#   python Art/UI/build_ui_art.py
# Writes Art/UI/Export/*.png, Art/UI/Previews/*.png and Art/UI/Previews/contrast.txt.
# Needs numpy + Pillow. Deterministic (fixed seed), so re-running gives identical PNGs.
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
EXPORT = os.path.join(HERE, "Export")
PREVIEWS = os.path.join(HERE, "Previews")
RNG = np.random.default_rng(1968)

W, H = 999, 661
SLICE = 12  # px of detail border on every 9-slice piece; the centre beyond it is flat


def hexc(s):
    s = s.lstrip("#")
    return np.array([int(s[i:i + 2], 16) for i in (0, 2, 4)], dtype=np.float64)


# Palette (sRGB), from the brief.
OUTER = hexc("1f1f1f")
SCREEN = hexc("1a1a1a")
PLATE = hexc("5b5b5b")
VENT_PLATE = hexc("5e5e5e")
PLATE_BORDER = hexc("747474")
MAIN_TOP, MAIN_BOT = hexc("363636"), hexc("303030")
NAME_FIELD = hexc("393939")
CARD = hexc("262626")
PANEL = hexc("272520")
TRAY = hexc("2d2d2d")
TRAY_LIP = hexc("060606")
TRAY_EDGE = hexc("282828")


def lin_to_srgb(c):
    c = np.asarray(c, dtype=np.float64)
    return np.where(c <= 0.0031308, 12.92 * c, 1.055 * c ** (1 / 2.4) - 0.055) * 255


WHITE = np.array([255.0, 255.0, 255.0])
ORANGE = lin_to_srgb([0.78, 0.29, 0.05])  # the widget's FLinearColor Orange


# ---------------------------------------------------------------- primitives

def grid(h, w):
    y, x = np.mgrid[0:h, 0:w].astype(np.float64)
    return x + 0.5, y + 0.5


def rrect_sdf(px, py, x, y, w, h, r):
    """Signed distance to a rounded rect (negative inside), in px."""
    cx, cy = x + w / 2, y + h / 2
    qx = np.abs(px - cx) - (w / 2 - r)
    qy = np.abs(py - cy) - (h / 2 - r)
    out = np.hypot(np.maximum(qx, 0), np.maximum(qy, 0))
    return out + np.minimum(np.maximum(qx, qy), 0) - r


def coverage(sdf):
    return np.clip(0.5 - sdf, 0.0, 1.0)


def blend(img, color, alpha):
    """img: HxWx3 float; color: 3 or HxWx3; alpha: HxW."""
    a = alpha[..., None]
    img[:] = img * (1 - a) + np.asarray(color) * a


def brushed(h, w, amp, streak=48):
    """Horizontal brushed-metal grain, zero mean, roughly +-amp levels."""
    n = RNG.normal(size=(h, w + streak))
    c = np.cumsum(n, axis=1)
    streaks = (c[:, streak:] - c[:, :-streak]) / np.sqrt(streak)
    streaks += 0.35 * RNG.normal(size=(h, w))           # fine tooth
    rows = RNG.normal(size=(h, 1)) * 0.4                 # per-row tone drift
    g = streaks + rows
    return g / g.std() * amp


def edge_dists(px, py, x, y, w, h):
    return py - y, (y + h) - py, px - x, (x + w) - px  # top, bottom, left, right


def inset(img, px, py, rect, r, fill, *, grain=0.0, top=0.0, side=0.0, depth=2.0,
          lip=None, lip_px=1.0, rim=None, rim_alpha=1.0, base_alpha=None):
    """Paints a recessed rounded rect: fill, light-from-above inner shadow (dark top/sides),
    a faint lit lower lip, and an optional 1 px outer rim. Returns the coverage mask."""
    x, y, w, h = rect
    sdf = rrect_sdf(px, py, x, y, w, h, r)
    cov = coverage(sdf)
    layer = np.empty_like(img)
    layer[:] = fill
    if grain:
        layer += brushed(img.shape[0], img.shape[1], grain)[..., None]
    dt, db, dl, dr = edge_dists(px, py, x, y, w, h)
    inner = np.maximum(-sdf, 0)
    shade = top * np.exp(-np.maximum(dt, 0) / depth) + side * np.exp(-np.minimum(dl, dr).clip(0) / depth)
    shade = np.clip(shade, 0, 1)
    layer *= (1 - shade)[..., None]
    if lip is not None:
        lit = np.clip(lip_px + 0.5 - db, 0, 1) * (inner > 0.0) * (dt > 3)
        blend(layer, lip, lit * 0.9)
    blend(img, layer, cov)
    if rim is not None:
        ring = np.clip(1.0 - np.abs(sdf + 0.5), 0, 1)
        blend(img, rim, ring * rim_alpha)
    return cov


def bolt(img, px, py, cx, cy, base):
    """Small countersunk screw head, lit from above."""
    d = np.hypot(px - cx, py - cy)
    ring = coverage(d - 4.0)
    blend(img, base * 0.55, ring)
    head = coverage(d - 3.0)
    shade = np.clip((py - cy) / 3.0, -1, 1)          # darker below, lighter above
    col = base[None, None, :] * (1.05 - 0.18 * shade[..., None])
    blend(img, col, head)
    slot = coverage(np.abs((px - cx) - (py - cy)) / 1.41 - 0.6) * head
    blend(img, base * 0.45, slot * 0.8)


def to_png(img, alpha=None):
    out = img + RNG.uniform(-0.5, 0.5, img.shape)    # dither to stop banding in the gradients
    out = np.clip(np.round(out), 0, 255).astype(np.uint8)
    if alpha is None:
        return Image.fromarray(out, "RGB")
    a = np.clip(np.round(alpha * 255), 0, 255).astype(np.uint8)
    return Image.fromarray(np.dstack([out, a]), "RGBA")


# ---------------------------------------------------------------- backdrop

COLUMN = (15, 15, 275, 620)
SCREEN_RECT = (21, 21, 263, 392)       # top ~400 px of the column
MAIN = (310, 0, 689, 520)
NAME = (316, 44, 660, 34)
TRAY_RECT = (310, 520, 689, 141)
VENTS = dict(x0=36, y0=474, n=8, pitch=16, w=7, h=92)   # left of the slot recess at 182,470


def build_backdrop():
    px, py = grid(H, W)
    img = np.empty((H, W, 3))
    # Outer frame: near-black steel, faint grain, slightly lighter towards the top.
    img[:] = OUTER + (1 - py / H)[..., None] * 2.0
    img += brushed(H, W, 0.8)[..., None]

    # Left status column: metal casing.
    x, y, w, h = COLUMN
    casing = coverage(rrect_sdf(px, py, x, y, w, h, 6))
    metal = np.empty_like(img)
    metal[:] = PLATE + ((py - y) / h)[..., None] * -4.0          # a touch darker at the foot
    metal += brushed(H, W, 2.2)[..., None]
    dt, db, dl, dr = edge_dists(px, py, x, y, w, h)
    metal += (np.clip(1.5 - dt, 0, 1) * 18)[..., None]           # top bevel catches light
    metal -= (np.clip(1.5 - db, 0, 1) * 22)[..., None]           # bottom bevel in shadow
    blend(img, metal, casing)
    ring = np.clip(1.0 - np.abs(rrect_sdf(px, py, x + 1, y + 1, w - 2, h - 2, 5) + 0.5), 0, 1)
    blend(img, PLATE_BORDER, ring * 0.85)
    # Dark outline separating casing from the frame.
    blend(img, hexc("111111"), np.clip(1.0 - np.abs(rrect_sdf(px, py, x, y, w, h, 6) - 0.5), 0, 1) * 0.9)

    # Recessed screen in the top of the column.
    sx, sy, sw, sh = SCREEN_RECT
    # Bezel step: a darker groove around the glass, then the glass itself.
    inset(img, px, py, (sx - 2, sy - 2, sw + 4, sh + 4), 7, hexc("3a3a3a"), top=0.5, side=0.25, depth=1.5)
    inset(img, px, py, SCREEN_RECT, 6, SCREEN, grain=0.5, top=0.55, side=0.35, depth=3.0,
          lip=hexc("2a2a2a"), lip_px=1.0, rim=hexc("0b0b0b"), rim_alpha=0.9)
    # Barely-there scan glow at the top of the glass so it reads as a screen, not a hole.
    glow = np.exp(-np.clip(py - sy, 0, None) / 120.0) * coverage(rrect_sdf(px, py, sx + 3, sy + 3, sw - 6, sh - 6, 4))
    img += (glow * 2.0)[..., None]

    # Seam below the screen bezel.
    seam_y = sy + sh + 10
    seam = (np.abs(py - seam_y) < 0.5) * (px > x + 6) * (px < x + w - 6)
    blend(img, hexc("3c3c3c"), seam * 0.9)
    seam_hl = (np.abs(py - (seam_y + 1)) < 0.5) * (px > x + 6) * (px < x + w - 6)
    blend(img, hexc("7a7a7a"), seam_hl * 0.7)

    # Vent grille: a slightly raised sub-plate with eight dark slots.
    v = VENTS
    vp = (v["x0"] - 10, v["y0"] - 10, v["n"] * v["pitch"] - (v["pitch"] - v["w"]) + 20, v["h"] + 20)
    vcov = coverage(rrect_sdf(px, py, *vp, 4))
    sub = np.empty_like(img)
    sub[:] = VENT_PLATE
    sub += brushed(H, W, 1.6)[..., None]
    vdt, vdb, _, _ = edge_dists(px, py, *vp)
    sub += (np.clip(1.5 - vdt, 0, 1) * 14)[..., None]
    sub -= (np.clip(1.5 - vdb, 0, 1) * 20)[..., None]
    blend(img, sub, vcov)
    for i in range(v["n"]):
        cx = v["x0"] + i * v["pitch"]
        inset(img, px, py, (cx, v["y0"], v["w"], v["h"]), v["w"] / 2, hexc("161616"),
              top=0.6, side=0.3, depth=2.0, lip=hexc("858585"), lip_px=1.2)

    # Screws in the casing corners (clear of the screen and the slot recess).
    for bx, by in ((27, seam_y + 14), (278, seam_y + 14), (27, 623), (278, 623)):
        bolt(img, px, py, bx, by, PLATE)

    # Main area: medium-dark brushed metal, lit from above.
    x, y, w, h = MAIN
    mcov = coverage(rrect_sdf(px, py, x, y - 6, w, h + 6, 5))     # square top (frame title sits there)
    main = np.empty_like(img)
    t = np.clip((py - y) / h, 0, 1)[..., None]
    main[:] = MAIN_TOP * (1 - t) + MAIN_BOT * t
    main += brushed(H, W, 1.1)[..., None]
    _, _, dl, dr = edge_dists(px, py, x, y, w, h)
    main += (np.clip(1.5 - dl, 0, 1) * 8)[..., None]               # left bevel lit
    main -= (np.clip(1.5 - dr, 0, 1) * 10)[..., None]              # right bevel shaded
    blend(img, main, mcov)

    # Station-name field strip.
    inset(img, px, py, NAME, 2, NAME_FIELD, grain=0.6, top=0.35, side=0.15, depth=1.5,
          lip=hexc("464646"), lip_px=1.0)

    # Bottom tray: recessed, dark lip on top, soft shadow falling from the lip.
    x, y, w, h = TRAY_RECT
    tcov = coverage(rrect_sdf(px, py, x, y, w, h + 6, 5)) * (py >= y)
    tray = np.empty_like(img)
    tray[:] = TRAY
    tray += brushed(H, W, 0.9)[..., None]
    dt, db, dl, dr = edge_dists(px, py, x, y, w, h)
    tray *= (1 - 0.45 * np.exp(-np.clip(dt - 3, 0, None) / 6.0))[..., None]   # shadow under the lip
    tray *= (1 - 0.18 * np.exp(-np.clip(np.minimum(dl, dr), 0, None) / 3.0))[..., None]
    lip = np.clip(3.0 - dt, 0, 1)
    blend(tray, TRAY_LIP, lip)
    lip_hl = np.clip(1.0 - np.abs(dt - 3.5), 0, 1) * 0.0
    blend(tray, hexc("3a3a3a"), lip_hl)
    blend(tray, TRAY_EDGE, np.clip(2.0 - db, 0, 1))
    blend(img, tray, tcov)
    # Lit edge on the main area just above the lip, so the tray reads as a step down.
    blend(img, hexc("424242"), (np.abs(py - (y - 0.5)) < 0.5) * (px > x + 2) * (px < x + w - 2) * 0.8)
    for bx, by in ((x + 12, y + 16), (x + w - 12, y + 16), (x + 12, y + h - 12), (x + w - 12, y + h - 12)):
        bolt(img, px, py, bx, by, hexc("3b3b3b"))

    return to_png(img)


# ---------------------------------------------------------------- 9-slice pieces

def piece(size, fill, *, r, top, side, depth, lip, lip_px, rim, rim_alpha, deep_rim=None):
    px, py = grid(size, size)
    img = np.zeros((size, size, 3))
    img[:] = fill
    sdf = rrect_sdf(px, py, 0, 0, size, size, r)
    alpha = coverage(sdf)
    dt, db, dl, dr = edge_dists(px, py, 0, 0, size, size)
    fade = lambda d: np.clip((SLICE - 1 - d) / 4.0, 0, 1)   # forces the shadow to 0 before the slice line
    dside = np.minimum(dl, dr)
    shade = (top * np.exp(-np.clip(dt - 1, 0, None) / depth) * fade(dt)
             + side * np.exp(-np.clip(dside - 1, 0, None) / depth) * fade(dside))
    img *= (1 - np.clip(shade, 0, 0.92))[..., None]
    if deep_rim is not None:                       # an extra dark outer ring for the deeper pieces
        ring = np.clip(1.0 - np.abs(sdf + 0.5), 0, 1)
        blend(img, deep_rim, ring)
    lit = np.clip(lip_px + 0.5 - db, 0, 1) * (dt > 4) * (np.minimum(dl, dr) > r * 0.5)
    blend(img, lip, lit)
    # 1 px outer rim, darkest at the top (shadow side), fading towards the lit bottom.
    ring = np.clip(1.0 - np.abs(sdf + 0.5), 0, 1) * (1 - lit)
    k = (1 - py / size)[..., None]
    blend(img, rim * (0.6 + 0.4 * (1 - k)), ring * rim_alpha)
    # Centre must be exactly flat for 9-slice stretching.
    c = img[SLICE:size - SLICE, SLICE:size - SLICE]
    assert np.ptp(c, axis=(0, 1)).max() < 0.5, "detail leaks past the 12 px slice border"
    img[SLICE:size - SLICE, SLICE:size - SLICE] = fill
    return img, alpha


def build_card():
    img, a = piece(64, CARD, r=4, top=0.40, side=0.18, depth=1.0,
                   lip=hexc("333333"), lip_px=1.0, rim=hexc("141414"), rim_alpha=0.85)
    return to_png(img, a)


def build_panel():
    img, a = piece(64, PANEL, r=4, top=0.62, side=0.40, depth=2.2,
                   lip=hexc("38362f"), lip_px=1.0, rim=hexc("0c0b0a"), rim_alpha=1.0,
                   deep_rim=hexc("100f0d"))
    return to_png(img, a)


def build_slot_recess():
    # Sits on the light metal plate, so the rim and lip are tuned against #5b5b5b.
    img, a = piece(96, hexc("1d1d1d"), r=6, top=0.70, side=0.45, depth=3.0,
                   lip=hexc("7c7c7c"), lip_px=1.4, rim=hexc("2a2a2a"), rim_alpha=1.0,
                   deep_rim=hexc("0e0e0e"))
    return to_png(img, a)


def build_divider():
    rgb = np.zeros((64, 4, 3))
    a = np.zeros((64, 4))
    rgb[:, 1] = hexc("121212"); a[:, 1] = 1.0
    rgb[:, 2] = hexc("4a4a4a"); a[:, 2] = 0.55
    return to_png(rgb, a)


# ---------------------------------------------------------------- previews / checks

def nine_slice(tex, w, h, m=SLICE):
    """UMG Box brush with margin m/size at ImageSize = texture size."""
    t = tex.convert("RGBA")
    s = t.size[0]
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))

    def part(box, size, pos):
        if size[0] > 0 and size[1] > 0:
            out.paste(t.crop(box).resize(size, Image.BILINEAR), pos)

    xs = [(0, m, 0, m), (m, s - m, m, w - m), (s - m, s, w - m, w)]
    ys = [(0, m, 0, m), (m, s - m, m, h - m), (s - m, s, h - m, h)]
    for sx0, sx1, dx0, dx1 in xs:
        for sy0, sy1, dy0, dy1 in ys:
            part((sx0, sy0, sx1, sy1), (dx1 - dx0, dy1 - dy0), (dx0, dy0))
    return out


def stretch_divider(tex, h):
    return tex.convert("RGBA").resize((tex.size[0], h), Image.NEAREST)


def font(px):
    for f in ("segoeui.ttf", "arial.ttf"):
        p = os.path.join(os.environ.get("WINDIR", "C:/Windows"), "Fonts", f)
        if os.path.exists(p):
            return ImageFont.truetype(p, px)
    return ImageFont.load_default()


F10 = font(13)   # 10 pt at 96 dpi


def text(canvas, xy, s, color, opacity):
    layer = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    ImageDraw.Draw(layer).text(xy, s, font=F10, fill=tuple(int(round(c)) for c in color) + (int(255 * opacity),))
    canvas.alpha_composite(layer)


def compose(backdrop, pieces, request):
    c = backdrop.convert("RGBA")
    card, panel, slot, div = pieces
    rows = [(330, 118, 640, 46), (330, 172, 640, 46)] if request else [(330, 118, 640, 46)]
    for x, y, w, h in rows:
        c.alpha_composite(nine_slice(card, w, h), (x, y))
    c.alpha_composite(nine_slice(panel, 312, 248), (324, 232))
    c.alpha_composite(nine_slice(panel, 320, 248), (652, 232))
    c.alpha_composite(stretch_divider(div, 244), (646, 234))
    c.alpha_composite(nine_slice(slot, 110, 110, m=SLICE), (182, 470))
    # 10 pt text at 50 % opacity on each surface the code draws text on.
    for op_y, op in ((0, 0.5),):
        for x, y, w, h in rows:
            text(c, (x + 14, y + 6), "Mode:", WHITE, op)
            text(c, (x + 14, y + 24), "Supply: takes anything its input belt brings", ORANGE, op)
        text(c, (338, 244), "Station Inventory:", WHITE, op)
        text(c, (338, 262), "4,200 items", ORANGE, op)
        text(c, (666, 244), "Requested items", WHITE, op)
        text(c, (666, 262), "200/min out", ORANGE, op)
        text(c, (326, 26), "Station Name", WHITE, op)
        text(c, (326, 52), "Cargo Station 968", ORANGE, op)
        text(c, (330, 92), "Main area text", WHITE, op)
        text(c, (450, 92), "Main area value", ORANGE, op)
        text(c, (95, 40), "STATION STATUS:", WHITE, op)
        text(c, (110, 90), "Supplying", ORANGE, op)
        text(c, (340, 590), "Tray text", WHITE, op)
        text(c, (420, 590), "Tray value", ORANGE, op)
    return c


def rel_lum(c):
    c = np.asarray(c, dtype=np.float64) / 255
    c = np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)
    return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]


def contrast(fg, bg, opacity):
    eff = fg * opacity + bg * (1 - opacity)
    a, b = sorted((rel_lum(eff), rel_lum(bg)), reverse=True)
    return (a + 0.05) / (b + 0.05)


def sample(img, x, y, w, h):
    a = np.asarray(img.convert("RGB"), dtype=np.float64)[y:y + h, x:x + w]
    return a.reshape(-1, 3).mean(axis=0)


def main():
    os.makedirs(EXPORT, exist_ok=True)
    os.makedirs(PREVIEWS, exist_ok=True)
    out = {
        "T_CTS_Backdrop.png": build_backdrop(),
        "T_CTS_Card.png": build_card(),
        "T_CTS_Panel.png": build_panel(),
        "T_CTS_SlotRecess.png": build_slot_recess(),
        "T_CTS_Divider.png": build_divider(),
    }
    for name, im in out.items():
        im.save(os.path.join(EXPORT, name), optimize=True)
        print(f"wrote Export/{name} {im.size[0]}x{im.size[1]} {im.mode}")

    pieces = (out["T_CTS_Card.png"], out["T_CTS_Panel.png"], out["T_CTS_SlotRecess.png"], out["T_CTS_Divider.png"])
    req = compose(out["T_CTS_Backdrop.png"], pieces, True)
    sup = compose(out["T_CTS_Backdrop.png"], pieces, False)
    req.convert("RGB").save(os.path.join(PREVIEWS, "preview_layout.png"))
    sup.convert("RGB").save(os.path.join(PREVIEWS, "preview_layout_supply.png"))
    # Pieces on a neutral board at 4x, for inspecting the edges.
    board = Image.new("RGBA", (4 * (64 + 64 + 96 + 4) + 100, 4 * 96 + 40), (31, 31, 31, 255))
    x = 20
    for p in pieces:
        big = p.convert("RGBA").resize((p.size[0] * 4, p.size[1] * 4), Image.NEAREST)
        board.alpha_composite(big, (x, 20))
        x += big.size[0] + 20
    board.convert("RGB").save(os.path.join(PREVIEWS, "preview_pieces.png"))

    # Contrast of 50 %-opacity text against each fill, measured from the rendered backdrop/pieces.
    bd = out["T_CTS_Backdrop.png"]
    surfaces = {
        "card centre": sample(out["T_CTS_Card.png"], 20, 20, 24, 24),
        "panel centre": sample(out["T_CTS_Panel.png"], 20, 20, 24, 24),
        "main area (top)": sample(bd, 330, 90, 600, 20),
        "main area (bottom)": sample(bd, 330, 490, 600, 20),
        "name field": sample(bd, 330, 52, 600, 18),
        "left screen": sample(bd, 40, 40, 220, 340),
        "tray": sample(bd, 340, 560, 600, 60),
    }
    lines = ["10 pt text at 50 % opacity, WCAG contrast ratio (>= 3.0 is readable for UI labels)"]
    worst = 99
    for name, bg in surfaces.items():
        cw, co = contrast(WHITE, bg, 0.5), contrast(ORANGE, bg, 0.5)
        worst = min(worst, cw, co)
        lines.append(f"  {name:20s} #{''.join(f'{int(round(v)):02x}' for v in bg)}  white {cw:4.2f}  orange {co:4.2f}")
    lines.append(f"  worst case {worst:.2f}")
    report = "\n".join(lines)
    open(os.path.join(PREVIEWS, "contrast.txt"), "w").write(report + "\n")
    print(report)


if __name__ == "__main__":
    main()
