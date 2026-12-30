"""mockup.py <iso> <out dir> [pages]: launcher mockups (1920x1080) drawn from the disc's own GUI pieces, in the game's
menu style (ReUnite, GPL-3.0); pages = a comma list of firstrun, play, controls, picture (the default: all four),
picker (the front door's game picker, two variants) and pack (installing an HD texture pack). The design reference
for the C++ launcher. Needs Pillow,
numpy and scipy
(build\\texpack\\venv); write the output outside the repo (it is the game's art), e.g. build\\launcher_mock.

- The background is the front end's purple clouds: GUI_PLASMA.TTL's gradient (flipped) and
  cloud layers added, times the tint 0x805E0E48. Fitted to a frame of the game (every pixel is
  the tint times one brightness, R/B 0.76, G/B 0.13; brightness ~ 0.5 x gradient + cloud + cloud, the clouds tiled
  2x and 1x). The launcher animates the clouds (the turn and the scroll of FUN_002F79D0).
- The heroes and the logo are the splash picture (BKG_SPLASH_NTU) keyed out of its own purple.
- Windows are the menus' brass frame (metalcorner, metalbar) on a darkened green version of the clouds that reaches
  the pipes, like the game's dialogs (their inside: the clouds under ~88% black).
- Keycaps are ReUnite's own (charcoal key, soft outline), drawn at the game's resolution and enlarged like the text;
  the first-run page's font is a stand-in (Segoe UI) for an open-licence font the launcher ships."""
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ttl  # noqa: E402

W, H = 1920, 1080
S = 2.4  # GUI units (the game's 640x448) to pixels at 1080p
TS = 1.9  # the menu items' text
TAB_W = 230  # every page's title tab, GUI units
KEYS_X, PAD_X = 310, 590  # the Controls table's columns, px from the action's label

iso, out = sys.argv[1], Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
disc = ttl.Disc(iso)
libs = {}


def lib(p):
    if p not in libs:
        libs[p] = {t.name: t for t in ttl.ttl(disc.read(p))}
    return libs[p]


def tex(p, n):
    t = lib(p)[n]
    return Image.frombytes("RGBA", (t.w, t.h), ttl.decode(t))


secs = ttl.texsec(disc.read("/DATA/GUI/TEXSEC.TRB"))
_atl = {}


def section(n):
    tname, x, y, w, h = secs[n]
    if tname not in _atl:
        for p in ("/DATA/MATLIBS/GUI_HUD.TTL", "/DATA/MATLIBS/GUI_PLASMA.TTL"):
            if tname in lib(p):
                _atl[tname] = tex(p, tname)
    return _atl[tname].crop((x, y, x + w, y + h))


fonts = ttl.fonts(disc.read("/DATA/GUI/FONTS.TRB"))
atlas = {n: tex("/DATA/MATLIBS/GUI_FONTS.TTL", f.texture) for n, f in fonts.items()}
hb = ttl.hud_hint_block(disc.read("/DATA/HUDDATA.TRB"))


def picture(name):
    return Image.frombytes("RGBA", (640, 448), ttl.picture(ttl.ttl(disc.read(f"/DATA/MATLIBS/{name.upper()}.TTL")), name))


def tinted(im, rgb, a=1.0):
    arr = np.asarray(im).astype(np.float32)
    arr[..., :3] *= np.array(rgb, np.float32) / 255.0
    arr[..., 3] *= a
    return Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), "RGBA")


# ---- the clouds ----

GRAD = np.asarray(section("GradientBg").convert("L")).astype(np.float32)
CLOUD = np.asarray(section("PlasmaCloud").convert("L")).astype(np.float32)
PURPLE = (0x48, 0x0E, 0x5E)  # the layers' tint (GS: 0x80 = 1.0)


def sample(img, u, v):
    """Bilinear, wrapped, img (h, w) at texture coordinates u, v (arrays)."""
    h, w = img.shape
    x, y = u * w - 0.5, v * h - 0.5
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
    fx, fy = x - x0, y - y0
    x0, y0 = x0 % w, y0 % h
    x1, y1 = (x0 + 1) % w, (y0 + 1) % h
    return (img[y0, x0] * (1 - fx) * (1 - fy) + img[y0, x1] * fx * (1 - fy) + img[y1, x0] * (1 - fx) * fy
            + img[y1, x1] * fx * fy)


def clouds(w, h, t, tint=PURPLE, gain=1.0):
    """The front end's purple at time t (s), w x h pixels, worked out at the GUI's resolution and enlarged."""
    gw, gh = 427, 240  # half of 853x480: the clouds are soft, the GS draws them at the game's resolution
    yy, xx = np.mgrid[0:gh, 0:gw].astype(np.float32)
    u, v = (xx + 0.5) / gw * (853 / 640), (yy + 0.5) / gh
    g = sample(GRAD, u * 0 + 0.5, 1.0 - v)  # the gradient runs light to dark downwards on screen
    a = 0.1 * t
    ou, ov = -math.sin(a), math.cos(a)
    cu, cv = u * math.cos(a) - v * math.sin(a) + ou, u * math.sin(a) + v * math.cos(a) + ov
    c1 = sample(CLOUD, cu, cv)
    c2 = sample(CLOUD, u + 0.37, v + 0.01 * t + 0.21)
    # Fitted to a frame of the game (band means and 5/95% points within a few levels): a ramp from the gradient
    # times the turning cloud, softly modulated by the scrolling one (the GS blend itself is unverified).
    mu = float(CLOUD.mean())
    val = (112.4 + 0.6 * g) * (c1 / mu) * (0.6 + 0.4 * c2 / mu) * gain
    rgb = np.stack([np.clip(val * tint[i] / 128.0, 0, 255) for i in range(3)], -1)
    im = Image.fromarray(np.dstack([rgb, np.full((gh, gw), 255.0)]).astype(np.uint8), "RGBA")
    return im.resize((w, h), Image.BICUBIC)


def splash_keyed(height):
    """The splash picture's heroes, portal and logo with its purple background keyed out (soft)."""
    sp = picture("bkg_Splash_NTU_NTSC_ENG")
    a = np.asarray(sp).astype(np.float32)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    # Purple background: green far below both red and blue. Keep anything with green in it (skin, yellow, the
    # portal's glow, white), and the near-black of Danny's suit and the outlines.
    gr = g / np.maximum(np.minimum(r, b), 1.0)
    keep = np.clip((gr - 0.5) / 0.25, 0, 1)  # the background's lavender rays reach ~0.45
    dark = np.clip((40.0 - np.maximum(r, b)) / 25.0, 0, 1)
    # Only the heroes, the portal and the logo (x < ~430 of 640): fade out the rest of the picture.
    xs = np.arange(640, dtype=np.float32)
    side = np.clip((450.0 - xs) / 40.0, 0, 1)[None, :]
    alpha = np.maximum(keep, dark) * side
    m = Image.fromarray((alpha * 255).astype(np.uint8), "L").resize(sp.size)
    from PIL import ImageFilter
    m = m.filter(ImageFilter.MaxFilter(3)).filter(ImageFilter.GaussianBlur(1.2))
    sp.putalpha(m)
    k = height / 448
    return sp.resize((round(640 * k), height), Image.BICUBIC)


# ---- drawing ----

def sprite(dst, im, cx, cy, length=None, angle=0.0, scale=S, tint=None):
    """im centred at (cx, cy) px, width stretched to `length` GUI units, rotated (radians, clockwise on screen)."""
    w = (length if length is not None else im.width) * scale
    h = im.height * scale
    s = im.resize((max(1, round(w)), max(1, round(h))), Image.BILINEAR)
    if tint:
        s = tinted(s, tint)
    if angle:
        s = s.rotate(-math.degrees(angle), resample=Image.BICUBIC, expand=True)
    dst.alpha_composite(s, (round(cx - s.width / 2), round(cy - s.height / 2)))


def text_w(font, txt, scale=None):
    scale = scale or (TS if font == "CCThatsAllFolks_18" else S)
    f = fonts[font]
    return sum(f.advance(ord(c)) for c in txt) * scale


def text(dst, font, txt, x, y, colour=(255, 255, 255), scale=None, anchor="l", small=None):
    """The game's glyph placement (FUN_003C7000); (x, y) the line's top-left in px. small: a scale for lower-case
    letters (the font only has capitals: small capitals), bottom-aligned."""
    scale = scale or (TS if font == "CCThatsAllFolks_18" else S)
    f = fonts[font]
    a = atlas[font]
    sizes = [scale * (small if small and ch.islower() else 1.0) for ch in txt]
    w = sum(f.advance(ord(ch)) * s for ch, s in zip(txt, sizes))
    pen = x - (w / 2 if anchor == "c" else w if anchor == "r" else 0)
    for ch, s in zip(txt, sizes):
        g = f.glyph(ord(ch))
        if g is None:
            continue
        gx, gy, gw, gh, before, after, yoff = g
        cell = a.crop((gx, gy, min(a.width, gx + gw + 1), min(a.height, gy + gh + 1)))
        cell = cell.resize((max(1, round(cell.width * s)), max(1, round(cell.height * s))), Image.BILINEAR)
        cell = tinted(cell, colour)
        py = y + (f.base - gh + yoff) * s + f.base * (scale - s)
        dst.alpha_composite(cell, (round(pen + before * s), round(py)))
        pen += f.advance(ord(ch)) * s
    return w


CORNER, BAR, KNOB = section("metalcorner"), section("metalbar"), section("MenuKnob")
GLOW, ZAP = section("GreenGlow"), section("zap1")
GREEN_CLOUD = (0x10, 0x5C, 0x34)


def frame(dst, x0, y0, x1, y1, t=3.0):
    """A brass window (the menus' pieces, FUN_0030E640) with the corners at (x0,y0)-(x1,y1) px: its inside the
    clouds in green, darkened, reaching the pipes."""
    o = hb[0] * S  # the bars lie 10 units outside the corner points
    ix0, iy0, ix1, iy1 = int(x0 - o), int(y0 - o), int(x1 + o), int(y1 + o)
    inside = clouds(ix1 - ix0, iy1 - iy0, t, GREEN_CLOUD, 0.8)
    inside.alpha_composite(Image.new("RGBA", inside.size, (0, 12, 10, 120)))
    mask = Image.new("L", inside.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, inside.width - 1, inside.height - 1), radius=int(12 * S), fill=255)
    inside.putalpha(mask)
    dst.alpha_composite(inside, (ix0, iy0))
    for a, b in (((x0 + o, y0 - o), (x1 - o, y0 - o)), ((x0 + o, y1 + o), (x1 - o, y1 + o)),
                 ((x0 - o, y0 + o), (x0 - o, y1 - o)), ((x1 + o, y0 + o), (x1 + o, y1 - o))):
        ang = math.atan2(b[1] - a[1], b[0] - a[0])
        sprite(dst, BAR, (a[0] + b[0]) / 2, (a[1] + b[1]) / 2, math.hypot(b[0] - a[0], b[1] - a[1]) / S, ang)
    for (x, y), ang in (((x0, y0), -math.pi / 2), ((x1, y0), 0.0), ((x0, y1), math.pi), ((x1, y1), math.pi / 2)):
        sprite(dst, CORNER, x, y, None, ang)


GREEN, WHITE, GREY = (120, 235, 70), (255, 255, 255), (150, 170, 160)


def selected(dst, cx, y, label, font="CCThatsAllFolks_18"):
    w = text_w(font, label)
    zl = w + 70 * S
    sprite(dst, ZAP, cx, y + 11 * S, zl / S, 0.0, S, tint=(140, 255, 120))
    sprite(dst, KNOB, cx - zl / 2 - 4 * S, y + 11 * S, None, 0.0, S * 0.75)
    sprite(dst, KNOB, cx + zl / 2 + 4 * S, y + 11 * S, None, 0.0, S * 0.75)
    text(dst, font, label, cx, y, WHITE, anchor="c")


def keycap(dst, x, y, label, h=19):
    """ReUnite's keycap at the game's resolution (h GUI units), enlarged with the GUI: as soft as the game's text."""
    k = 4  # drawn 4x then reduced to the GUI size, then enlarged by S
    fnt = ImageFont.truetype("seguisb.ttf", 11 * k)
    tw = fnt.getlength(label) / k
    w = max(h, tw + 9)
    im = Image.new("RGBA", (int((w + 2) * k), int((h + 3) * k)))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((k, 2 * k, (w + 1) * k, (h + 2) * k), radius=4 * k, fill=(8, 8, 10, 255))
    d.rounded_rectangle((k, k, (w + 1) * k, (h + 1) * k), radius=4 * k, fill=(46, 46, 52, 255),
                        outline=(196, 196, 202, 255), width=int(1.2 * k))
    d.text(((w + 2) * k / 2, (h + 2) * k / 2), label, fill=(245, 245, 245), font=fnt, anchor="mm")
    gui = im.resize((int(w + 2), int(h + 3)), Image.LANCZOS)
    big = gui.resize((round(gui.width * S), round(gui.height * S)), Image.BILINEAR)
    dst.alpha_composite(big, (int(x), int(y)))
    return big.width


def prompts(dst, items, y, cx):
    """'LABEL [key]' pairs centred on cx, the game's prompt style (white Rekord, the keycap after)."""
    def width(label, keys):
        return text_w("Rekord_16", label) + 10 + sum(keycap(Image.new("RGBA", (400, 100)), 0, 0, k) + 6 for k in keys)
    total = sum(width(lb, ks) for lb, ks in items) + 40 * (len(items) - 1)
    x = cx - total / 2
    for label, keys in items:
        x += text(dst, "Rekord_16", label, x, y, WHITE) + 10
        for k in keys:
            x += keycap(dst, x, y - 3 * S, k) + 6
        x += 40


def background(dim=0.0):
    bg = clouds(W, H, 3.0)
    sp = splash_keyed(H)
    bg.alpha_composite(sp, (0, 0))
    if dim:
        bg.alpha_composite(Image.new("RGBA", (W, H), (16, 0, 24, int(255 * dim))))
    return bg


def window(img, title, x0, y0, x1, y1, small=None, tab=TAB_W):
    frame(img, x0, y0, x1, y1)
    tc = (x0 + x1) / 2
    frame(img, tc - tab * S / 2, y0 - 74 * S, tc + tab * S / 2, y0 - 26 * S)
    text(img, "CCThatsAllFolks_28", title, tc, y0 - 64 * S, (110, 235, 150), anchor="c", small=small)


def row_glow(img, xa, xb, y):
    """The selection of a row that holds a setting: a green glow across it, the game's knobs at its ends."""
    gl = tinted(GLOW.resize((int(xb - xa + 40), int(30 * S)), Image.BILINEAR), (255, 255, 255), 0.85)
    img.alpha_composite(gl, (int(xa - 20), int(y - 6 * S)))
    sprite(img, KNOB, xa - 4 * S, y + ROW_MID, None, 0.0, S * 0.75)
    sprite(img, KNOB, xb + 4 * S, y + ROW_MID, None, 0.0, S * 0.75)


def row(img, x0, x1, y, label, value=None, sel=False, toggle=None, plain=False):
    """plain: a value that cannot be changed (HD TEXTURES without a pack: NONE), without the arrows, grey unless lit."""
    if value is None and toggle is None:  # an action (PLAY, CONTROLS, QUIT): centred, the game's zap when selected
        if sel:
            selected(img, (x0 + x1) / 2, y, label)
        else:
            text(img, "CCThatsAllFolks_18", label, (x0 + x1) / 2, y, GREEN, anchor="c")
        return
    if sel:  # a setting keeps its layout (label left, value right), lit
        row_glow(img, x0 + 22 * S, x1 - 22 * S, y)
    text(img, "CCThatsAllFolks_18", label, x0 + 30 * S, y, WHITE if sel else GREEN)
    if plain:
        text(img, "CCThatsAllFolks_18", value, x1 - 30 * S, y, WHITE if sel else GREY, anchor="r")
    elif toggle is not None:
        text(img, "CCThatsAllFolks_18", "< ON >" if toggle else "< OFF >", x1 - 30 * S, y,
             WHITE if toggle or sel else GREY, anchor="r")
    else:
        text(img, "CCThatsAllFolks_18", f"< {value} >", x1 - 30 * S, y, WHITE, anchor="r")


ROW_MID = 8 * S  # a row's centre line below its top: the keycaps' and the labels' middle


def glyph_centred(dst, ch, cx, cy, scale=2.0):
    """A symbol of the game's font with its visible pixels centred on (cx, cy): glyphs sit on the font's baseline,
    which leaves the round ones above a row's centre line."""
    tmp = Image.new("RGBA", (300, 200))
    text(tmp, "Rekord_16", ch, 50, 50, WHITE, scale=scale)
    box = tmp.getchannel("A").getbbox()
    if not box:
        return 0
    g = tmp.crop(box)
    dst.alpha_composite(g, (round(cx - g.width / 2), round(cy - g.height / 2)))
    return g.width


BLUE = (28, 69, 115)  # the hint panel: its white texture times HUDDATA's vertex colour (0.11, 0.28, 0.46)


def hint_box(dst, cx, top, msg, wrap=560, hs=1.6):
    """The game's hint box (FUN_0030AC58's layout, a trapezoid 0.9 at the bottom) with msg
    in Rekord, white, centred at cx px, its text's top at ty px; the panel kept inside the frame (no square top
    corners past the elbows, which the game shows), drawn at hs px per GUI unit; top: the frame's top edge in px.
    Returns the box's bottom in px."""
    f = fonts["Rekord_16"]
    lines, line = [], ""
    for word in msg.split(" "):
        cand = f"{line} {word}" if line else word
        if line and sum(f.advance(ord(c)) for c in cand) > wrap:
            lines.append(line)
            line = word
        else:
            line = cand
    lines.append(line)
    c = hb
    tw = max(sum(f.advance(ord(ch)) for ch in ln) for ln in lines)
    lh = f.base + f.vspace
    # The text's visible height (the game reserves a whole line advance under the last line, which leaves more
    # room below the text than above it; the launcher centres it).
    th = (len(lines) - 1) * lh + f.base + 3
    ty = top + (c[6] + c[0] + 4) * hs  # the text's top below the frame's top bar
    gx, gy = cx / hs, ty / hs
    TL, TR = (gx - tw / 2 - c[8], gy - c[6]), (gx + tw / 2 + c[9], gy - c[6])
    BL, BR = (gx - (tw / 2 + c[8]) * c[11], gy + th + c[6]), (gx + (tw / 2 + c[9]) * c[11], gy + th + c[6])
    o = c[0]
    panel = [(TL[0] - o, TL[1] - o), (TR[0] + o, TR[1] - o), (BR[0] + o, BR[1] + o), (BL[0] - o, BL[1] + o)]
    layer = Image.new("RGBA", dst.size)
    ImageDraw.Draw(layer).polygon([(x * hs, y * hs) for x, y in panel], fill=BLUE + (255,))
    dst.alpha_composite(layer)
    for a, b in (((TL[0] + o, TL[1] - o), (TR[0] - o, TR[1] - o)), ((BL[0] + o, BL[1] + o), (BR[0] - o, BR[1] + o)),
                 ((TL[0] - o, TL[1] + o), (BL[0] - o, BL[1] - o)), ((TR[0] + o, TR[1] + o), (BR[0] + o, BR[1] - o))):
        ang = math.atan2(b[1] - a[1], b[0] - a[0])
        sprite(dst, BAR, (a[0] + b[0]) / 2 * hs, (a[1] + b[1]) / 2 * hs, math.hypot(b[0] - a[0], b[1] - a[1]), ang,
               hs)
    for (x, y), ang in ((TL, -math.pi / 2), (TR, 0.0), (BL, math.pi), (BR, math.pi / 2)):
        sprite(dst, CORNER, x * hs, y * hs, None, ang, hs)
    for i, ln in enumerate(lines):
        text(dst, "Rekord_16", ln, cx, ty + i * lh * hs, WHITE, anchor="c", scale=hs)
    return (BL[1] + c[0]) * hs + 8 * hs


def padcap(dst, x, y, label, h=19):
    """A controller button the game's font has no symbol for (sticks, L1, Start): a dark pill like its R1 glyph."""
    k = 4
    fnt = ImageFont.truetype("seguisb.ttf", 10 * k)
    w = max(h, fnt.getlength(label) / k + 10)
    im = Image.new("RGBA", (int((w + 2) * k), int((h + 3) * k)))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((k, 2 * k, (w + 1) * k, (h + 2) * k), radius=h * k // 2, fill=(6, 6, 8, 255))
    d.rounded_rectangle((k, k, (w + 1) * k, (h + 1) * k), radius=h * k // 2, fill=(34, 34, 40, 255))
    d.text(((w + 2) * k / 2, (h + 2) * k / 2), label, fill=(235, 235, 235), font=fnt, anchor="mm")
    gui = im.resize((int(w + 2), int(h + 3)), Image.LANCZOS)
    big = gui.resize((round(gui.width * S), round(gui.height * S)), Image.BILINEAR)
    dst.alpha_composite(big, (int(x), int(y)))
    return big.width


def play_page(title, small, name=None, sel=0, hint=None, enter="PLAY", pack=True):
    """The PLAY page; sel: the selected row, hint: the hint box under the heroes, enter: what Enter does there; pack:
    an HD texture pack is installed (without one HD TEXTURES says NONE, which < > cannot change). Saved as name, or
    returned for a window drawn over it."""
    img = background()
    rows = [("PLAY", None, None), ("RESOLUTION", "1080P", None), ("FRAME RATE", "60", None),
            ("WIDESCREEN", None, True), ("FULLSCREEN", None, True), ("HD TEXTURES", None, True),
            ("CONTROLS", None, None), ("PICTURE", None, None), ("QUIT", None, None)]
    step = 27 * S
    x0, x1 = 1150, 1820
    y0 = 270
    y1 = y0 + 30 * S + len(rows) * step + 4 * S
    window(img, title, x0, y0, x1, y1, small)
    y = y0 + 24 * S
    for i, (label, value, tog) in enumerate(rows):
        if label == "HD TEXTURES" and not pack:
            row(img, x0, x1, y, label, "NONE", i == sel, plain=True)
        else:
            row(img, x0, x1, y, label, value, i == sel, tog)
        y += step
    keys = [(enter, ["Enter"]), ("CHANGE", ["<", ">"]), ("QUIT", ["Esc"])]
    if rows[sel][0] == "HD TEXTURES" and not pack:
        keys = [(enter, ["Enter"]), ("QUIT", ["Esc"])]
    prompts(img, keys, y1 + 22 * S, (x0 + x1) / 2)
    text(img, "Rekord_16", "ReUnite 0.1.0", W - 24, H - 40, (200, 180, 220), scale=1.4, anchor="r")
    if hint:  # the launcher's place for it: centred under the heroes, its bottom 14 px above the screen's, clear of
        # the prompts
        height = hint_box(Image.new("RGBA", (W, H)), 560, 0, hint, wrap=440)
        hint_box(img, 560, 1066 - height, hint, wrap=440)
    if name:
        img.convert("RGB").save(out / name)
    return img


PACK_TEXT = 1.8  # the pack window's lines (Rekord), px per GUI unit


def progress_bar(img, x0, x1, y, frac):
    """A progress bar in the launcher's colours: a dark track with a light rim, filled with the rows' green."""
    h = 13 * S
    k = 4
    w = int(x1 - x0)
    im = Image.new("RGBA", (w * k, int(h) * k))
    d = ImageDraw.Draw(im)
    r = int(h * k / 2)
    d.rounded_rectangle((0, 0, w * k - 1, int(h) * k - 1), radius=r, fill=(4, 18, 12, 235), outline=(170, 200, 180, 255),
                        width=int(1.4 * k))
    fw = int((w * k - 6 * k) * frac)
    if fw > 2 * r - 6 * k:
        fill = Image.new("RGBA", (fw, int(h) * k - 6 * k))
        fd = ImageDraw.Draw(fill)
        for yy in range(fill.height):  # lighter at the top, like the game's glow
            t = yy / max(1, fill.height - 1)
            c = (int(170 - 80 * t), int(255 - 45 * t), int(110 - 60 * t), 255)
            fd.line([(0, yy), (fw, yy)], fill=c)
        m = Image.new("L", fill.size, 0)
        ImageDraw.Draw(m).rounded_rectangle((0, 0, fw - 1, fill.height - 1), radius=r - 3 * k, fill=255)
        fill.putalpha(m)
        im.alpha_composite(fill, (3 * k, 3 * k))
    img.alpha_composite(im.resize((w, int(h)), Image.LANCZOS), (int(x0), int(y)))
    return h


def pack_window(name, lines, rows=(), sel=0, bar=None, hint=None, keys=()):
    """The HD TEXTURES page, laid out like PICTURE: one window on the dimmed background. lines: (text, colour) in
    Rekord; bar: (fraction, caption); rows: actions, sel the selected one; hint: the hint box under the window; keys:
    the prompts under it."""
    img = background(dim=0.5)
    f = fonts["Rekord_16"]
    lh = (f.base + f.vspace) * PACK_TEXT
    step = 27 * S
    x0, x1 = 540, 1380
    content = len(lines) * lh + (16 * S + 13 * S + lh if bar else 0) + (8 * S + len(rows) * step if rows else 0)
    y0 = 300
    y1 = y0 + 22 * S + content + 4 * S
    window(img, "HD TEXTURES", x0, y0, x1, y1, tab=260)
    y = y0 + 22 * S
    cx = (x0 + x1) / 2
    for txt, colour in lines:
        text(img, "Rekord_16", txt, cx, y, colour, anchor="c", scale=PACK_TEXT)
        y += lh
    if bar:
        frac, caption = bar
        y += 8 * S
        y += progress_bar(img, x0 + 50 * S, x1 - 50 * S, y, frac) + 8 * S
        text(img, "Rekord_16", caption, cx, y, (200, 225, 205), anchor="c", scale=PACK_TEXT)
        y += lh
    if rows:
        y += 8 * S
        for i, label in enumerate(rows):
            row(img, x0, x1, y, label, sel=i == sel)
            y += step
    bottom = y1 + 26 * S
    if hint:
        bottom = hint_box(img, cx, bottom, hint, wrap=640)
    else:
        bottom = y1 + 16 * S
    if keys:
        prompts(img, keys, bottom + 10 * S, cx)
    img.convert("RGB").save(out / name)


def pack_pages():
    """Installing an HD texture pack: the PLAY page's HD TEXTURES row (Enter opens the window), the window's steps
    (choose, check and confirm, copy with progress, the result) and its messages. A pack dropped on the launcher
    goes straight to the confirmation."""
    white, green, soft = WHITE, (150, 240, 120), (200, 225, 205)
    play_page("ReUnite", 0.78, "6a_play_no_pack.png", sel=5, enter="INSTALL", pack=False,
              hint="No HD texture pack is installed. Press Enter to install one.")
    play_page("ReUnite", 0.78, "6a_play_no_pack_unselected.png", sel=0, pack=False)
    play_page("ReUnite", 0.78, "6b_play_pack.png", sel=5, enter="HD PACK",
              hint="HD texture pack installed: 5,120 textures. Press Enter to change or remove it.")
    pack_window("6c_window_no_pack.png",
                [("No HD texture pack is installed.", white)],
                ["CHOOSE A .ZIP FILE", "CHOOSE A FOLDER", "BACK"], 0,
                hint="You can also drop the pack's .zip file or folder on this window.",
                keys=[("SELECT", ["Enter"]), ("BACK", ["Esc"])])
    pack_window("6d_window_pack.png",
                [("Installed: 5,120 textures, 1.4 GB.", white)],
                ["CHOOSE A .ZIP FILE", "CHOOSE A FOLDER", "REMOVE PACK", "BACK"], 0,
                hint="Installing a new pack replaces this one.",
                keys=[("SELECT", ["Enter"]), ("BACK", ["Esc"])])
    pack_window("6e_confirm.png",
                [("Install this HD texture pack?", white), ("NicktoonsUnite_HD_Pack.zip", green),
                 ("6,034 textures, 1.6 GB", soft)],
                ["INSTALL", "CANCEL"], 0,
                hint="It replaces the pack you have now (5,120 textures).",
                keys=[("SELECT", ["Enter"]), ("CANCEL", ["Esc"])])
    pack_window("6f_progress.png",
                [("Installing the HD texture pack...", white)],
                ["CANCEL"], 0, bar=(0.47, "2,836 of 6,034 textures"),
                keys=[("CANCEL", ["Esc"])])
    pack_window("6g_done.png",
                [("HD texture pack installed: 6,034 textures.", white), ("HD TEXTURES is on.", green)],
                ["OK"], 0,
                keys=[("OK", ["Enter"])])
    pack_window("6h_not_a_pack.png",
                [("That isn't an HD texture pack.", white)],
                ["CHOOSE AGAIN", "BACK"], 0,
                hint="A pack has a folder named replacements with PCSX2 texture files in it. Choose the .zip "
                     "file or the folder that holds it.",
                keys=[("SELECT", ["Enter"]), ("BACK", ["Esc"])])
    pack_window("6i_7z.png",
                [("ReUnite can't open .7z files.", white)],
                ["CHOOSE AGAIN", "BACK"], 0,
                hint="Extract the .7z file first, then choose the folder it made.",
                keys=[("SELECT", ["Enter"]), ("BACK", ["Esc"])])


def controls_page(heads=("KEYS", "PAD"), name="2_controls.png"):
    img = background(dim=0.5)
    # (action, keyboard keys, controller: the game's glyph or a pill label for what its font lacks). The game's map:
    # Move = left stick, Look = right stick, D-pad = switch hero, Team = L1, Start = pause.
    acts = [("MOVE", ["W", "A", "S", "D"], ("cap", "L Stick")), ("LOOK", ["Mouse"], ("cap", "R Stick")),
            ("JUMP", ["Space"], ("glyph", "Ŧ")), ("ATTACK", ["J", "LMB"], ("glyph", "ţ")),
            ("INTERACT", ["E"], ("glyph", "Ť")), ("SHIELD", ["RMB"], ("glyph", "Ÿ")), ("TEAM COMBO", ["Q"], ("cap", "L1")),
            ("NEXT WEAPON", ["C", "Wheel"], ("glyph", "Ų")), ("SWITCH HERO", ["1", "2", "3", "4"], ("glyph", "ű")),
            ("PAUSE", ["Esc"], ("cap", "Start"))]
    step = 28 * S
    x0, x1, y0 = 110, 1810, 220
    head = y0 + 18 * S
    y = head + 22 * S
    y1 = y + 5 * step + 30 * S
    window(img, "CONTROLS", x0, y0, x1, y1)
    colw = (x1 - x0) / 2
    for half in range(2):  # small headings make the two key columns read as a table
        cx = x0 + 45 + half * colw
        text(img, "Rekord_16", heads[0], cx + KEYS_X, head, (170, 210, 170), scale=1.6)
        text(img, "Rekord_16", heads[1], cx + PAD_X, head, (170, 210, 170), scale=1.6)
    for i, (label, keys, pad) in enumerate(acts):
        cx = x0 + 45 + (i // 5) * colw
        yy = y + (i % 5) * step
        kind, what = pad  # the controller's button, centred under its heading
        mid = cx + PAD_X + text_w("Rekord_16", heads[1], scale=1.6) / 2
        if i == 2:  # the knobs the same distance outside the row's content on both sides
            if kind == "glyph":
                sw = glyph_centred(Image.new("RGBA", (10, 10)), what, 0, 0)
            else:
                sw = padcap(Image.new("RGBA", (400, 100)), 0, 0, what)
            row_glow(img, cx - 6 * S, mid + sw / 2 + 6 * S, yy)
        text(img, "CCThatsAllFolks_18", label, cx, yy, WHITE if i == 2 else GREEN)
        kx = cx + KEYS_X
        for k in keys:
            kx += keycap(img, kx, yy - 3 * S, k) + 6
        if kind == "glyph":
            glyph_centred(img, what, mid, yy + ROW_MID)
        else:
            pw = padcap(Image.new("RGBA", (400, 100)), 0, 0, what)
            padcap(img, mid - pw / 2, yy - 3 * S, what)
    y_bp = y + 5 * step + 2 * S
    text(img, "CCThatsAllFolks_18", "BUTTON PROMPTS  < AUTO >", (x0 + x1) / 2, y_bp, WHITE, anchor="c")
    bottom = hint_box(img, (x0 + x1) / 2, y1 + 26 * S, "Press Enter, then the key or controller button you want for Jump.", wrap=760)
    prompts(img, [("REBIND", ["Enter"]), ("DEFAULT", ["Backspace"]), ("BACK", ["Esc"])], bottom + 10 * S,
            (x0 + x1) / 2)
    img.convert("RGB").save(out / name)


def picture_page():
    img = background(dim=0.5)
    rows = [("RENDERER", "DIRECTX 11", True, None), ("TEXTURE FILTER", "16X", False, None),
            ("SHARPENING", "OFF", False, None), ("TV LOOK", "NONE", False, None), ("BRIGHTNESS", "50", False, None),
            ("FPS COUNTER", None, False, False)]
    step = 30 * S
    x0, x1, y0 = 560, 1360, 250
    y1 = y0 + 28 * S + len(rows) * step
    window(img, "PICTURE", x0, y0, x1, y1)
    y = y0 + 26 * S
    for label, value, sel, tog in rows:
        row(img, x0, x1, y, label, value, sel, tog)
        y += step
    # The selected setting's help, in the game's own hint box.
    bottom = hint_box(img, (x0 + x1) / 2, y1 + 26 * S,
                      "Leave this on DirectX 11. Try DirectX 12 only if the game stutters or shows glitches.")
    prompts(img, [("CHANGE", ["<", ">"]), ("BACK", ["Esc"])], bottom + 10 * S, (x0 + x1) / 2)
    img.convert("RGB").save(out / "3_picture.png")


def first_run():
    """Before a disc is chosen there is no game art: our own purple, a shipped open font (stand-in: Segoe UI)."""
    img = Image.new("RGBA", (W, H))
    d = ImageDraw.Draw(img)
    for yy in range(H):
        t = yy / H
        d.line([(0, yy), (W, yy)], fill=(int(70 - 40 * t), int(14 - 8 * t), int(96 - 50 * t), 255))
    big = ImageFont.truetype("seguibl.ttf", 96)
    mid = ImageFont.truetype("seguisb.ttf", 38)
    small = ImageFont.truetype("segoeui.ttf", 24)
    d.text((180, 300), "SELECT YOUR", font=big, fill=(255, 255, 255))
    d.text((180, 410), "DISC IMAGE.", font=big, fill=(140, 240, 90))
    d.text((184, 545), "Your own copy of Nicktoons Unite! (USA, SLUS-21284), as an .iso file.", font=mid,
           fill=(225, 215, 235))
    d.rounded_rectangle((184, 640, 664, 730), radius=45, fill=(120, 220, 60), outline=(255, 255, 255), width=4)
    d.text((424, 685), "CHOOSE .ISO", font=ImageFont.truetype("seguibl.ttf", 40), fill=(30, 10, 45), anchor="mm")
    for i, (lab, on) in enumerate((("YOUR DISC", True), ("PLAY", False))):
        cx, cy = 1420 + i * 280, 250
        d.ellipse((cx - 40, cy - 40, cx + 40, cy + 40), fill=(140, 240, 90) if on else None,
                  outline=(255, 255, 255), width=4)
        d.text((cx, cy), str(i + 1), font=ImageFont.truetype("seguibl.ttf", 44),
               fill=(30, 10, 45) if on else (255, 255, 255), anchor="mm")
        d.text((cx, cy + 75), lab, font=mid, fill=(255, 255, 255), anchor="mm")
    d.line([(1465, 250), (1655, 250)], fill=(200, 190, 215), width=4)
    d.text((184, 980), "ReUnite is not affiliated with Nickelodeon, THQ or Blue Tongue.", font=small,
           fill=(170, 150, 190))
    x = 184
    for lab, key in (("CHOOSE", "Enter"), ("QUIT", "Esc")):
        x += keycap(img, x, 895, key) + 12
        d.text((x, 922), lab, font=mid, fill=(255, 255, 255), anchor="lm")
        x += int(mid.getlength(lab)) + 50
    img.convert("RGB").save(out / "0_first_run.png")


def unite_logo(height):
    """Nicktoons Unite!'s logo, cut from the splash picture (x 80..430, y 38..178 of 640x448). The background (the
    purple, and the portal's green glow under the letters) is flood-filled from the crop's edges and stops at the
    letters and their dark outline. The gaps the outline closes (inside the O's, between letters, the machine behind
    the E) are removed by their colour. Where the portal's light or Danny's hair covers the outline in the art (the
    bottoms of the I and the E, the dot of the !), the outline is drawn in."""
    from PIL import ImageFilter
    from scipy import ndimage
    sp = picture("bkg_Splash_NTU_NTSC_ENG").crop((80, 38, 430, 178))
    a = np.asarray(sp).astype(np.float32)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    # The letters are bright yellow to orange (red high, green not above red, blue low), their outline near black
    # with no purple in it. The background is purple (blue above red), the portal's green (green above red) or what
    # is behind the logo (Jimmy's hair: duller than the letters).
    letters = (r > 175) & (g <= 1.05 * r) & (b < 0.55 * r)
    outline = (np.maximum(np.maximum(r, g), b) < 70) & (r >= b) & (g <= r + 8)
    open_ = ~(letters | outline)
    h, w = open_.shape
    bg = np.zeros_like(open_)
    stack = [(y, x) for y in range(h) for x in (0, w - 1)] + [(y, x) for x in range(w) for y in (0, h - 1)]
    while stack:
        y, x = stack.pop()
        if 0 <= y < h and 0 <= x < w and open_[y, x] and not bg[y, x]:
            bg[y, x] = True
            stack.extend(((y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)))
    # The enclosed gaps: the open regions the fill did not reach (4-connected) that are mostly background colour
    # (green or blue above red, or grey to white), which the letters' yellow to orange never is.
    four = ndimage.generate_binary_structure(2, 1)
    mx, mn = np.maximum(np.maximum(r, g), b), np.minimum(np.minimum(r, g), b)
    background_colour = (g > r) | (b > r) | ((mx - mn) < 0.3 * mx)
    holes, count = ndimage.label(open_ & ~bg, structure=four)
    if count:
        shares = ndimage.mean(background_colour, holes, range(1, count + 1))
        bg |= np.isin(holes, [i + 1 for i, share in enumerate(shares) if share > 0.5])
    # Only the logo itself: the large connected shapes (specks of hair and machinery under the letters dropped).
    labels, count = ndimage.label(~bg, structure=np.ones((3, 3)))
    if count:
        sizes = ndimage.sum(np.ones_like(labels), labels, range(1, count + 1))
        keep = np.isin(labels, [i + 1 for i, s in enumerate(sizes) if s >= 0.05 * sizes.max()])
    else:
        keep = ~bg
    # The outline where the art has none: letter pixels next to the removed background take the outline's colour,
    # and the background pixels next to letter pixels join the logo in it (a 2-pixel line, as thick as the logo's own).
    edge_in = keep & letters & ndimage.binary_dilation(~keep, structure=four)
    edge_out = ~keep & ndimage.binary_dilation(keep & letters, structure=four)
    a[edge_in | edge_out] = (20, 10, 6, 255)
    keep |= edge_out
    sp = Image.fromarray(a.astype(np.uint8), "RGBA")
    m = Image.fromarray((keep * 255).astype(np.uint8), "L").filter(ImageFilter.GaussianBlur(0.6))
    sp.putalpha(m)
    sp = sp.crop(m.getbbox())  # the logo alone, so that centring it centres what is seen
    k = height / sp.height
    return sp.resize((round(sp.width * k), height), Image.LANCZOS)


# The games of the front door (one ReUnite.exe shows the four logos and starts the chosen game's exe): the title, the
# year and whether its logo is read (Nicktoons Unite!'s from the disc above). Another game's logo comes from its own
# disc: REUNITE_MOCKUP_LOGOS="<slot>=<disc image>;<picture>[|...]", the picture a title picture with its own
# transparency (alpha_logo); the others stand as their titles (Toybots and Globs of Doom use asset packs, not read yet).
GAMES = [("NICKTOONS UNITE!", "2005", True, "Nicktoons Unite!"), ("BATTLE FOR|VOLCANO|ISLAND", "2006", False,
         "Battle for Volcano Island"), ("ATTACK OF|THE|TOYBOTS", "2007", False, "Attack of the Toybots"),
         ("GLOBS|OF DOOM", "2008", False, "Globs of Doom")]


def other_logos():
    """{slot: (disc image, picture)} from REUNITE_MOCKUP_LOGOS."""
    import os
    out = {}
    for item in filter(None, (os.environ.get("REUNITE_MOCKUP_LOGOS") or "").split("|")):
        slot, _, rest = item.partition("=")
        image, _, name = rest.partition(";")
        out[int(slot)] = (image, name)
    return out


def alpha_logo(image, name, height):
    """A game's logo drawn on its own alpha (a full-screen title picture with transparency, its 640x448 tiles): the
    picture cut to the box of its visible texels (alpha above 8 of 255), so that centring it centres what is seen."""
    other = ttl.Disc(image)
    pic = Image.frombytes("RGBA", (640, 448), ttl.picture(ttl.ttl(other.read(f"/DATA/MATLIBS/{name.upper()}.TTL")), name))
    pic = pic.crop(pic.getchannel("A").point(lambda v: 255 if v > 8 else 0).getbbox())
    k = height / pic.height
    return pic.resize((round(pic.width * k), height), Image.LANCZOS)


def placeholder(w, h, title):
    """A game whose logo is not read yet: its title in the menu font, stacked, fitted to the tile, and COMING SOON."""
    im = Image.new("RGBA", (w, h))
    lines = title.split("|")
    scale = min(S * 0.8, min((w - 50) / max(1.0, text_w("CCThatsAllFolks_28", ln, 1.0)) for ln in lines))
    lh = 30 * scale
    y = h / 2 - lh * len(lines) / 2 - 8 * S
    for ln in lines:
        text(im, "CCThatsAllFolks_28", ln, w / 2, y, (200, 190, 215), anchor="c", scale=scale)
        y += lh
    text(im, "Rekord_16", "COMING SOON", w / 2, y + 8 * S, (170, 150, 190), anchor="c", scale=1.5)
    return im


def picker_page(variant, sel=0):
    """The front door: the four games side by side, the chosen one lit (A: logos on the clouds; B: in brass frames)."""
    img = clouds(W, H, 3.0)
    logos = other_logos()
    title = "ReUnite"
    tc = W / 2
    frame(img, tc - TAB_W * S / 2, 70, tc + TAB_W * S / 2, 70 + 48 * S)
    text(img, "CCThatsAllFolks_28", title, tc, 70 + 10 * S, (110, 235, 150), anchor="c", small=0.78)
    tile_w, gap = 380, 46
    x_start = (W - (4 * tile_w + 3 * gap)) / 2
    top, bottom = (300, 660) if variant == "B" else (330, 640)
    for i, (name, year, ready, _) in enumerate(GAMES):
        ready = ready or i in logos
        cx = x_start + i * (tile_w + gap) + tile_w / 2
        cy = (top + bottom) / 2
        lit = i == sel
        if variant == "B":
            x0, x1 = cx - tile_w / 2 + 12 * S, cx + tile_w / 2 - 12 * S
            frame(img, x0, top, x1, bottom)
            if not lit:
                shade = Image.new("RGBA", (int(x1 - x0 + 24 * S), int(bottom - top + 24 * S)), (10, 0, 20, 110))
                img.alpha_composite(shade, (int(x0 - 12 * S), int(top - 12 * S)))
        if lit:
            gl = tinted(GLOW.resize((tile_w + 120, int((bottom - top) * 0.9)), Image.BILINEAR), (255, 255, 255),
                        0.55 if variant == "B" else 0.8)
            img.alpha_composite(gl, (int(cx - gl.width / 2), int(cy - gl.height / 2)))
        if ready:
            logo = alpha_logo(*logos[i], 400) if i in logos else unite_logo(400)
            # As wide as the slot, or as tall when that is less (a logo taller than wide).
            fit = min((tile_w - (60 if variant == "B" else 20)) / logo.width, (bottom - top) / logo.height)
            k = fit * (1.0 if lit else 0.92)
            logo = logo.resize((round(logo.width * k), round(logo.height * k)), Image.LANCZOS)
            img.alpha_composite(logo, (round(cx - logo.width / 2), round(cy - logo.height / 2)))
        else:
            ph = placeholder(tile_w - (40 if variant == "B" else 0), bottom - top, name)
            if variant == "A":
                ph = tinted(ph, (255, 255, 255), 0.8)
            img.alpha_composite(ph, (round(cx - ph.width / 2), top))
        if lit:
            selected(img, cx, bottom + 30 * S if variant == "B" else bottom + 14 * S, "PLAY")
    name, year, ready, full = GAMES[sel]
    hint = f"{full} ({year}): " + ("your disc is ready." if ready or sel in logos else "not ported yet.")
    bottom_y = hint_box(img, W / 2, (bottom + 62 * S) if variant == "B" else 790, hint)
    prompts(img, [("PLAY", ["Enter"]), ("CHOOSE", ["<", ">"]), ("QUIT", ["Esc"])], bottom_y + 10 * S, W / 2)
    text(img, "Rekord_16", "ReUnite 0.1.0", W - 24, H - 40, (200, 180, 220), scale=1.4, anchor="r")
    img.convert("RGB").save(out / (f"5_picker_{variant}.png" if sel == 0 else f"5_picker_{variant}_{sel}.png"))


pages = sys.argv[3].split(",") if len(sys.argv) > 3 else ["firstrun", "play", "controls", "picture"]
if "firstrun" in pages:
    first_run()
if "play" in pages:
    play_page("ReUnite", 0.78, "1_play.png")  # small capitals: the font has no lower case
if "controls" in pages:
    controls_page()
if "picture" in pages:
    picture_page()
if "picker" in pages:
    picker_page("A")
    picker_page("B")
    for slot in sorted(other_logos()):
        picker_page("A", sel=slot)
if "pack" in pages:
    pack_pages()
print("written:", sorted(p.name for p in out.glob("*.png")))










