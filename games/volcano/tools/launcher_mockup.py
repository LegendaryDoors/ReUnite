"""launcher_mockup.py <volcano image> <out dir> [playsize]: mockups (1920x1080) of Battle for Volcano Island's launcher
pages in the game's own menu style, drawn from the disc's art (tools/launcher/ttl.py; Pillow and numpy:
build\\texpack\\venv). Write the output outside the repository (it is the game's art), e.g. build\\launcher_mock.

Pages: v0_first_run.png (no disc yet, so no game art), v1_play.png, v2_controls.png, v3_picture.png, and v_pages.png (the
four side by side). playsize: the ways tried to make PLAY stand out (v1_play_sizes.png, v1_play_A/B/C/E.png).

- The background is the menus' purple vortex: in the game a 3D model (data/gui/vortex.trb) in front of the camera;
  here GUI.TTL's VortexStreak (format 0x105) along a spiralling tunnel, tinted to the game's main menu (vortex()).
- The logo is the title's (BKG_NBFVI_HASALPHA_ENG, its own alpha).
- The windows are the menus' bamboo frame (Dialogs\\UI_Icons04.tga: bamboo_corner1, bamboo_edgehorz1) on their blue
  panel (Background01, white, tinted as the game's: measured on a menu screen); the title inside at the top, as the
  game's option pages have it.
- Text: Rekord_16 (the entries: olive-yellow, the chosen one white; a setting's value light grey between the game's
  white triangles, Scroll_Left / Scroll_Right) and CCThatsAllFolks_18 (the titles, orange), the glyphs from FONTS.TRB
  and GUI_FONTS.TTL; the pad's symbols are the font atlas's own (games/volcano/src/button_glyphs.cpp has the cells).
- Keycaps are the launcher's own (as on Unite's pages: Segoe UI on a dark key), the prompts the game's way round (the
  key, then what it does, as its "X Confirm").
"""
import functools
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "launcher"))
import ttl  # noqa: E402

W, H = 1920, 1080
S = 2.4  # GUI units (the game's 640x448) to pixels at 1080p

iso, out = sys.argv[1], Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
disc = ttl.Disc(iso)


def library(path):
    return {t.name: t for t in ttl.ttl(disc.read(path))}


def texture(path, name):
    t = library(path)[name]
    return Image.frombytes("RGBA", (t.w, t.h), ttl.decode(t))


secs = ttl.texsec(disc.read("/DATA/GUI/TEXSEC.TRB"))
icons = texture("/DATA/MATLIBS/GUI_DIALOGS.TTL", "Dialogs\\UI_Icons04.tga")


def section(name):
    _, x, y, w, h = secs[name]
    return icons.crop((x, y, x + w, y + h))


fonts = ttl.fonts(disc.read("/DATA/GUI/FONTS.TRB"))
atlases = {n: texture("/DATA/MATLIBS/GUI_FONTS.TTL", f.texture) for n, f in fonts.items()}


def text_width(font, s, scale):
    f = fonts[font]
    return sum(f.advance(ord(c)) for c in s) * scale


def text(dst, font, s, x, y, rgb, scale, anchor="l"):
    """The glyphs, each cell (w + 1) x (h + 1) from the atlas, tinted (the atlas is white with a dark outline: its colour
    times the tint), their tops at base - h + y offset."""
    f, atlas = fonts[font], atlases[font]
    if anchor == "c":
        x -= text_width(font, s, scale) / 2
    elif anchor == "r":
        x -= text_width(font, s, scale)
    for c in s:
        g = f.glyph(ord(c))
        if g is None:
            continue
        gx, gy, gw, gh, before, after, yoff = g
        cell = atlas.crop((gx, gy, gx + gw + 1, gy + gh + 1))
        a = np.asarray(cell).astype(np.float32)
        a[..., :3] *= np.array(rgb, np.float32) / 255.0
        cell = Image.fromarray(a.clip(0, 255).astype(np.uint8), "RGBA")
        cell = cell.resize((max(1, round(cell.width * scale)), max(1, round(cell.height * scale))), Image.BILINEAR)
        dst.alpha_composite(cell, (round(x + before * scale), round(y + (f.base - gh + yoff) * scale)))
        x += (before + gw + after + f.hspace) * scale


@functools.lru_cache(maxsize=None)
def ink(font, s, scale):
    """The top and bottom of s's visible pixels (alpha above 64), below the y text() is given."""
    layer = Image.new("RGBA", (int(text_width(font, s, scale)) + 40, int(60 * scale) + 40))
    text(layer, font, s, 20, 20, (255, 255, 255), scale)
    box = layer.getchannel("A").point(lambda v: 255 if v > 64 else 0).getbbox()
    return box[1] - 20, box[3] - 20


# ---- the background ----

GAME_VORTEX_MEAN = np.array((58.0, 22.0, 97.0))  # the main menu's vortex, its mean colour outside the window (vol28)


def bilinear(img, u, v):
    """img (h, w, c) sampled at (u, v) in texels, wrapping, filtered as the GS's bilinear does."""
    h, w = img.shape[:2]
    x0, y0 = np.floor(u).astype(int), np.floor(v).astype(int)
    fx, fy = (u - x0)[..., None], (v - y0)[..., None]
    x0, y0 = x0 % w, y0 % h
    x1, y1 = (x0 + 1) % w, (y0 + 1) % h
    top = img[y0, x0] * (1 - fx) + img[y0, x1] * fx
    bottom = img[y1, x0] * (1 - fx) + img[y1, x1] * fx
    return top * (1 - fy) + bottom * fy


def vortex(t=0.0, around=1.0, twist=0.35, along=0.25, aspect=1.3, ss=2):
    """GUI.TTL's VortexStreak (format 0x105) along a spiralling tunnel: once round it, and along it with the log of the
    distance from the centre (twisted by it), a little wider than tall, darker towards the middle (the far end), drawn
    at ss times the size and scaled down, then tinted so its mean is the game's (picked against the game's main menu
    with vortex_try: the model itself, data/gui/vortex.trb, is not read). t turns and draws it in."""
    tex = np.asarray(texture("/DATA/GUI/GUI.TTL", "VortexStreak.tga").convert("RGB")).astype(np.float32)
    th, tw = tex.shape[:2]
    rows = []
    for y in range(0, H * ss, 270):  # bands of rows: the whole picture at 2x is too many floats at once
        ys, xs = np.mgrid[y:min(y + 270, H * ss), 0:W * ss].astype(np.float32)
        dx, dy = (xs + 0.5) / ss - W * 0.5, ((ys + 0.5) / ss - H * 0.5) * aspect
        r = np.hypot(dx, dy) + 1.0
        lr = np.log(r / H)
        theta = np.arctan2(dy, dx) / (2 * math.pi)
        u = (theta * around + lr * twist + t) * tw
        v = (lr * along - t * 0.5) * th
        shade = np.clip(0.55 + 0.45 * (r / (H * 0.6)), 0.0, 1.0)[..., None]
        rows.append(bilinear(tex, u, v) * shade)
    big = Image.fromarray(np.clip(np.concatenate(rows), 0, 255).astype(np.uint8), "RGB")
    rgb = np.asarray(big.resize((W, H), Image.BOX)).astype(np.float32)
    gain = GAME_VORTEX_MEAN / rgb.reshape(-1, 3).mean(0)
    print("vortex tint (x the shaded texture):", gain.round(3))
    return Image.fromarray(np.clip(rgb * gain, 0, 255).astype(np.uint8), "RGB").convert("RGBA")


def alpha_logo(width):
    pic = Image.frombytes("RGBA", (640, 448), ttl.picture(ttl.ttl(disc.read("/DATA/MATLIBS/BKG_NBFVI_HASALPHA_ENG.TTL")),
                                                             "bkg_NBFVI_HASALPHA_ENG"))
    pic = pic.crop(pic.getchannel("A").point(lambda v: 255 if v > 8 else 0).getbbox())
    k = width / pic.width
    return pic.resize((width, round(pic.height * k)), Image.LANCZOS)


_background = {}


def background(logo=True):
    """The vortex, and the logo on the PLAY page. The other pages show the vortex alone behind their window, as the
    game's option pages do (the logo, dimmed as Unite's pages keep their art, showed through the panel)."""
    if "vortex" not in _background:
        _background["vortex"] = vortex(0.2)
        img = _background["vortex"].copy()
        pic = alpha_logo(860)
        img.alpha_composite(pic, (round(500 - pic.width / 2), round(470 - pic.height / 2)))
        _background["logo"] = img
    return _background["logo" if logo else "vortex"].copy()


# ---- the game's pieces ----

def scaled(im, k=S):
    return im.resize((max(1, round(im.width * k)), max(1, round(im.height * k))), Image.LANCZOS)


def tinted(im, k):
    """im with its colours times k (its alpha kept)."""
    a = np.asarray(im).astype(np.float32)
    a[..., :3] *= k
    return Image.fromarray(a.clip(0, 255).astype(np.uint8), "RGBA")


def paste_centred(dst, im, x, cy):
    """im with its left edge at x and its middle at cy."""
    dst.alpha_composite(im, (round(x), round(cy - im.height / 2)))


def opaque_middle(mask):
    """The middle of the True entries of a 1D mask (first + last + 1) / 2."""
    i = np.nonzero(mask)[0]
    return (i.min() + i.max() + 1) / 2


def bamboo_window(dst, x0, y0, x1, y1, fill=(78, 104, 150, 215), k=S):
    """The menus' window: the blue panel, the bamboo edges stretched along each side with the pole's middle on the
    panel's edge, the lashed corners on top; the pieces drawn k px per texel. bamboo_corner1 is the top-right corner
    (its long arms run left and down, the short ends stick out); the others are it mirrored, as the game's menus show
    them. Each is placed by where its poles cross, so its poles, and the soft shadow round them, continue the edges'."""
    panel = Image.new("RGBA", (int(x1 - x0), int(y1 - y0)), fill)
    dst.alpha_composite(panel, (int(x0), int(y0)))
    corner = scaled(section("bamboo_corner1"), k)
    horz = section("bamboo_edgehorz1")
    # TEXSEC's bamboo_edgevert1 covers the scroll arrows in this atlas: the sides are the pole turned upright, as the
    # game's menus show them.
    vert = horz.rotate(90, expand=True)
    edge_h = round(horz.height * k)
    edge_w = round(vert.width * k)
    bar_h = horz.resize((int(x1 - x0), edge_h), Image.LANCZOS)
    bar_v = vert.resize((edge_w, int(y1 - y0)), Image.LANCZOS)
    mid_h = opaque_middle((np.asarray(bar_h.getchannel("A")) > 100).any(1))  # the pole's middle across the bar
    mid_v = opaque_middle((np.asarray(bar_v.getchannel("A")) > 100).any(0))
    for y in (y0, y1):
        dst.alpha_composite(bar_h, (int(x0), round(y - mid_h)))
    for x in (x0, x1):
        dst.alpha_composite(bar_v, (round(x - mid_v), int(y0)))
    # Where the corner's poles cross: the vertical arm alone in its bottom quarter, the horizontal arm alone in its left.
    a = np.asarray(corner.getchannel("A")) > 100
    cx = opaque_middle(a[a.shape[0] * 3 // 4:].any(0))
    cy = opaque_middle(a[:, :a.shape[1] // 4].any(1))
    cw, ch = corner.width, corner.height
    for px, py, mirror_x, mirror_y in ((x1, y0, False, False), (x0, y0, True, False), (x1, y1, False, True),
                                       (x0, y1, True, True)):
        piece = corner
        if mirror_x:
            piece = piece.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        if mirror_y:
            piece = piece.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        ox = cw - cx if mirror_x else cx
        oy = ch - cy if mirror_y else cy
        dst.alpha_composite(piece, (round(px - ox), round(py - oy)))


def triangles(k=1.8):
    """The game's white choice triangles (TEXSEC Scroll_Right, Scroll_Left), pointing in at an entry between them."""
    return scaled(section("Scroll_Right"), k), scaled(section("Scroll_Left"), k)


# The pad's symbols in Rekord_16's atlas (Fonts\Rekord-Black_16.tga; the cells of games/volcano/src/button_glyphs.cpp).
PAD_SYMBOLS = {"cross": (355, 157, 29, 30), "circle": (390, 157, 29, 30), "square": (423, 157, 29, 30),
               "triangle": (457, 157, 29, 30), "dpad": (88, 191, 29, 25), "r2": (202, 194, 29, 24),
               "select": (269, 228, 48, 31)}


def pad_symbol(name, k=1.6):
    x, y, w, h = PAD_SYMBOLS[name]
    cell = atlases["Rekord_16"].crop((x, y, x + w, y + h))
    return scaled(cell.crop(cell.getchannel("A").point(lambda v: 255 if v > 8 else 0).getbbox()), k)


# ---- ReUnite's own pieces (as on Unite's pages) ----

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


def padcap(dst, x, y, label, h=19):
    """A controller button the game's font has no symbol for (a stick, Start): a dark pill."""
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


SCRATCH = Image.new("RGBA", (800, 200))
CAP_H = round(22 * S)  # a keycap's height (19 + 3 GUI units)
CAP_MID = 10 * S  # its key face's middle below its top


# ---- rows, windows, hints, prompts ----

LABEL, LIT, VALUE = (222, 205, 70), (255, 255, 255), (205, 205, 215)  # an entry, the chosen one, a setting's value
TITLE_RGB = (255, 150, 40)
ROW, TITLE = 2.3, 3.6  # Rekord_16's scale for the rows, CCThatsAllFolks_18's for the titles


def row_middle(y, scale=ROW):
    """A row's centre line: the middle of its capitals."""
    top, bottom = ink("Rekord_16", "RESOLUTION", scale)
    return y + (top + bottom) / 2


def window(img, title, x0, y0, x1, y1):
    """A page's window: the bamboo frame, its title inside at the top."""
    bamboo_window(img, x0, y0, x1, y1)
    text(img, "CCThatsAllFolks_18", title, (x0 + x1) / 2, y0 + 35, TITLE_RGB, TITLE, "c")


def action(img, cx, y, label, sel):
    """An entry that does something (a page, QUIT): centred, white when chosen."""
    text(img, "Rekord_16", label, cx, y, LIT if sel else LABEL, ROW, "c")


def setting(img, x0, x1, y, label, value, sel):
    """A setting the way the game's option pages show one: its name on the left, its value between the game's triangles
    on the right, pointing out (white when chosen, else dimmed, as the game's)."""
    text(img, "Rekord_16", label, x0 + 70, y, LIT if sel else LABEL, ROW)
    right, left = scaled(section("Scroll_Right"), 1.0), scaled(section("Scroll_Left"), 1.0)
    if not sel:
        left, right = tinted(left, 0.8), tinted(right, 0.8)
    mid = row_middle(y)
    x = x1 - 70 - right.width
    paste_centred(img, right, x, mid)
    x -= 16
    text(img, "Rekord_16", value, x, y, LIT if sel else VALUE, ROW, "r")
    x -= text_width("Rekord_16", value, ROW) + 16 + left.width
    paste_centred(img, left, x, mid)


def wrap(msg, width, scale):
    lines, line = [], ""
    for word in msg.split(" "):
        cand = f"{line} {word}" if line else word
        if line and text_width("Rekord_16", cand, scale) > width:
            lines.append(line)
            line = word
        else:
            line = cand
    return lines + [line]


def hint(img, cx, top, msg, width=1000, scale=1.9):
    """The chosen entry's help under the window, white Rekord in a small bamboo window (the game's Hint_ pieces in
    TEXSEC do not line up on this atlas). Returns its bottom."""
    lines = wrap(msg, width, scale)
    f = fonts["Rekord_16"]
    lh = (f.base + f.vspace) * scale
    t, b = ink("Rekord_16", "Press", scale)
    tw = max(text_width("Rekord_16", ln, scale) for ln in lines)
    pad_x, pad_y = 56, 30
    y1 = top + 2 * pad_y + (len(lines) - 1) * lh + (b - t)
    bamboo_window(img, cx - tw / 2 - pad_x, top, cx + tw / 2 + pad_x, y1, k=1.5)
    for i, ln in enumerate(lines):
        text(img, "Rekord_16", ln, cx, top + pad_y - t + i * lh, LIT, scale, "c")
    return y1


def prompts(img, items, cx, y, scale=2.1):
    """The keys and what they do, centred on cx with the keycaps' tops at y: the game's way round (the key, then the
    word, as its "X Confirm"), the words in its prompts' olive-yellow."""
    def width(keys, label):
        return sum(keycap(SCRATCH, 0, 0, k) + 6 for k in keys) + 10 + text_width("Rekord_16", label, scale)
    gap = 56
    total = sum(width(k, lb) for k, lb in items) + gap * (len(items) - 1)
    x = cx - total / 2
    t, b = ink("Rekord_16", "QUIT", scale)
    for keys, label in items:
        for k in keys:
            x += keycap(img, x, y, k) + 6
        x += 10
        text(img, "Rekord_16", label, x, y + CAP_MID - (t + b) / 2, LABEL, scale)
        x += text_width("Rekord_16", label, scale) + gap


# ---- the pages ----

def play_page(name="v1_play.png", sel=0, title_scale=TITLE, play_scale=3.4, marks="triangles"):
    """PLAY stands out by its size (the title still the biggest) and the game's triangles pointing at it (playsize()
    has the other ways tried)."""
    if marks == "triangles":
        marks = triangles()
    img = background()
    x0, y0, x1, y1 = 1150, 120, 1810, 900
    bamboo_window(img, x0, y0, x1, y1)
    cx = (x0 + x1) / 2
    # The title the biggest text, as the game's menus have it ("MAIN MENU" about 1.5 times the entries' height).
    text(img, "CCThatsAllFolks_18", "REUNITE", cx, y0 + 35, TITLE_RGB, title_scale, "c")
    # PLAY, the page's first entry, between the title and the rows in size, just under the title; the settings and the
    # other pages under it, the last one well clear of the bottom pole.
    rows = [("PLAY", None), ("RESOLUTION", "1080P"), ("FRAME RATE", "60"), ("WIDESCREEN", "ON"), ("FULLSCREEN", "ON"),
            ("BUTTONS", "AUTO"), ("CONTROLS", None), ("PICTURE", None), ("QUIT", None)]
    y = y0 + 135
    for i, (label, value) in enumerate(rows):
        if i == 0:
            layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
            text(layer, "Rekord_16", label, cx, y, LIT if sel == 0 else LABEL, play_scale, "c")
            img.alpha_composite(layer)
            if marks is not None:
                bx0, by0, bx1, by1 = layer.getchannel("A").point(lambda v: 255 if v > 64 else 0).getbbox()
                flank(img, marks[0], marks[1], cx, (by0 + by1) / 2, (bx1 - bx0) / 2)
            y += 85
            continue
        if value is None:
            action(img, cx, y, label, i == sel)
        else:
            setting(img, x0, x1, y, label, value, i == sel)
        y += 66
    prompts(img, [(["Enter"], "PLAY"), (["<", ">"], "CHANGE"), (["Esc"], "QUIT")], cx, y1 + 62)
    text(img, "Rekord_16", "ReUnite 0.1.0", W - 24, H - 40, (200, 180, 220), 1.4, "r")
    img.convert("RGB").save(out / name)
    print("written", out / name)
    return img


def flank(dst, left, right, cx, cy, half_width, gap=24):
    """Pieces either side of a centred entry, their middles at its height."""
    dst.alpha_composite(left, (round(cx - half_width - gap - left.width), round(cy - left.height / 2)))
    dst.alpha_composite(right, (round(cx + half_width + gap), round(cy - right.height / 2)))


# Volcano's actions, the default keyboard and mouse (GameProgram::defaultBindings in games/volcano/src/main.cpp: the
# first keys of each), and the pad's button (the game's action map:).
ACTIONS = [("MOVE", ["W", "A", "S", "D"], ("cap", "L Stick")), ("JUMP", ["Space"], ("sym", "cross")),
           ("MELEE", ["J", "LMB"], ("sym", "circle")), ("MISSILE", ["K", "RMB"], ("sym", "square")),
           ("PICK UP / TALK", ["E"], ("sym", "triangle")), ("SWITCH CHARACTER", ["Q", "Wheel"], ("sym", "r2")),
           ("PAUSE", ["Esc"], ("cap", "Start")), ("REWARDS", ["Tab"], ("sym", "select"))]


def pad_width(pad):
    kind, what = pad
    return pad_symbol(what).width if kind == "sym" else padcap(SCRATCH, 0, 0, what)


def controls_page(name="v2_controls.png", sel=1):
    img = background(logo=False)
    # Two halves of four actions, each with its own columns (its longest name, its widest keys, its widest button):
    # (keys column, pad column, pad column's width, the half's width) from the half's left edge.
    halves = []
    for acts in (ACTIONS[:4], ACTIONS[4:]):
        label_w = max(text_width("Rekord_16", a, ROW) for a, _, _ in acts)
        keys_w = max(sum(keycap(SCRATCH, 0, 0, k) + 6 for k in keys) for _, keys, _ in acts)
        pad_w = max(pad_width(p) for _, _, p in acts)
        keys_x = label_w + 40
        pad_x = keys_x + keys_w + 30
        halves.append((keys_x, pad_x, pad_w, pad_x + pad_w))
    margin, between = 70, 120
    width = halves[0][3] + between + halves[1][3] + 2 * margin
    x0, x1 = W / 2 - width / 2, W / 2 + width / 2
    lefts = (x0 + margin, x0 + margin + halves[0][3] + between)
    y0 = 110
    head = y0 + 130
    first = head + 62
    step = 76
    y1 = first + 4 * step + 10
    window(img, "CONTROLS", x0, y0, x1, y1)
    for (keys_x, pad_x, pad_w, _), hx in zip(halves, lefts):  # small headings make the key columns read as a table
        text(img, "Rekord_16", "KEYS", hx + keys_x, head, (190, 205, 230), 1.7)
        text(img, "Rekord_16", "PAD", hx + pad_x + pad_w / 2, head, (190, 205, 230), 1.7, "c")
    for i, (label, keys, pad) in enumerate(ACTIONS):
        keys_x, pad_x, pad_w, _ = halves[i // 4]
        hx = lefts[i // 4]
        y = first + (i % 4) * step
        mid = row_middle(y)
        text(img, "Rekord_16", label, hx, y, LIT if i == sel else LABEL, ROW)
        kx = hx + keys_x
        for k in keys:
            kx += keycap(img, kx, mid - CAP_MID, k) + 6
        kind, what = pad
        pc = hx + pad_x + pad_w / 2  # the button centred under its heading
        if kind == "sym":
            sym = pad_symbol(what)
            paste_centred(img, sym, pc - sym.width / 2, mid)
        else:
            padcap(img, pc - padcap(SCRATCH, 0, 0, what) / 2, mid - CAP_MID, what)
    bottom = hint(img, W / 2, y1 + 95, "Press Enter, then the key or controller button you want for Jump.")
    prompts(img, [(["Enter"], "REBIND"), (["Backspace"], "DEFAULT"), (["Esc"], "BACK")], W / 2, bottom + 62)
    img.convert("RGB").save(out / name)
    print("written", out / name)
    return img


def picture_page(name="v3_picture.png", sel=0):
    img = background(logo=False)
    rows = [("RENDERER", "DIRECTX 11"), ("TEXTURE FILTER", "16X"), ("SHARPENING", "OFF"), ("TV LOOK", "NONE"),
            ("BRIGHTNESS", "50"), ("FPS COUNTER", "OFF")]
    x0, x1, y0 = 520, 1400, 110
    first, step = y0 + 135, 66
    y1 = first + len(rows) * step + 30
    window(img, "PICTURE", x0, y0, x1, y1)
    for i, (label, value) in enumerate(rows):
        setting(img, x0, x1, first + i * step, label, value, i == sel)
    # The chosen setting's help.
    bottom = hint(img, W / 2, y1 + 95,
                  "Leave this on DirectX 11. Try DirectX 12 only if the game stutters or shows glitches.", width=900)
    prompts(img, [(["<", ">"], "CHANGE"), (["Esc"], "BACK")], W / 2, bottom + 62)
    img.convert("RGB").save(out / name)
    print("written", out / name)
    return img


def first_run(name="v0_first_run.png"):
    """Before a disc is chosen there is no game art: Unite's first-run page (ReUnite's own purple, a shipped open
    font; stand-in: Segoe UI) in this game's orange (its title's) instead of Unite's green."""
    orange, ink_dark = (255, 150, 40), (45, 18, 8)
    img = Image.new("RGBA", (W, H))
    d = ImageDraw.Draw(img)
    for yy in range(H):
        t = yy / H
        d.line([(0, yy), (W, yy)], fill=(int(70 - 40 * t), int(14 - 8 * t), int(96 - 50 * t), 255))
    big = ImageFont.truetype("seguibl.ttf", 96)
    mid = ImageFont.truetype("seguisb.ttf", 38)
    small = ImageFont.truetype("segoeui.ttf", 24)
    d.text((180, 300), "SELECT YOUR", font=big, fill=(255, 255, 255))
    d.text((180, 410), "DISC IMAGE.", font=big, fill=orange)
    d.text((184, 545), "Your own copy of Nicktoons: Battle for Volcano Island (USA, SLUS-21469), as an .iso file.",
           font=mid, fill=(225, 215, 235))
    d.rounded_rectangle((184, 640, 664, 730), radius=45, fill=orange, outline=(255, 255, 255), width=4)
    d.text((424, 685), "CHOOSE .ISO", font=ImageFont.truetype("seguibl.ttf", 40), fill=ink_dark, anchor="mm")
    for i, (lab, on) in enumerate((("YOUR DISC", True), ("PLAY", False))):
        cx, cy = 1420 + i * 280, 250
        d.ellipse((cx - 40, cy - 40, cx + 40, cy + 40), fill=orange if on else None, outline=(255, 255, 255), width=4)
        d.text((cx, cy), str(i + 1), font=ImageFont.truetype("seguibl.ttf", 44),
               fill=ink_dark if on else (255, 255, 255), anchor="mm")
        d.text((cx, cy + 75), lab, font=mid, fill=(255, 255, 255), anchor="mm")
    d.line([(1465, 250), (1655, 250)], fill=(200, 190, 215), width=4)
    d.text((184, 980), "ReUnite is not affiliated with Nickelodeon, THQ or Blue Tongue.", font=small,
           fill=(170, 150, 190))
    x = 184
    for lab, key in (("CHOOSE", "Enter"), ("QUIT", "Esc")):
        x += keycap(img, x, 895, key) + 12
        d.text((x, 922), lab, font=mid, fill=(255, 255, 255), anchor="lm")
        x += int(mid.getlength(lab)) + 50
    img.convert("RGB").save(out / name)
    print("written", out / name)
    return img


def sheet(pages, name="v_pages.png"):
    """The pages side by side at half size."""
    w, h = W // 2, H // 2
    im = Image.new("RGB", (2 * w, ((len(pages) + 1) // 2) * h))
    for i, p in enumerate(pages):
        im.paste(p.convert("RGB").resize((w, h), Image.LANCZOS), ((i % 2) * w, (i // 2) * h))
    im.save(out / name)
    print("written", out / name)


def playsize():
    """Ways to make PLAY stand out, side by side (the window's top): as before; bigger with the title; flanked by the
    game's choice triangles pointing at it; both. (The rope-tied stone, Arrow1, turned to point at it was too small to
    read: dropped; in the game it is the volume bars' knob.)"""
    variants = [
        ("A", "title 3.2, PLAY 3.0", dict(title_scale=3.2, play_scale=3.0, marks=None)),
        ("B", "bigger: title 3.6, PLAY 3.4", dict(marks=None)),
        ("C", "A between the game's triangles", dict(title_scale=3.2, play_scale=3.0)),
        ("E", "B between the game's triangles (the page's default)", dict()),
    ]
    crops = []
    for key, label, kw in variants:
        img = play_page("v1_play_" + key + ".png", **kw)
        crop = Image.new("RGBA", (840, 470), (20, 10, 30, 255))
        crop.alpha_composite(img.crop((1060, 30, 1900, 450)), (0, 50))
        text(crop, "Rekord_16", key + "  " + label, 16, 10, (255, 255, 255), 1.6)
        crops.append(crop.convert("RGB"))
    im = Image.new("RGB", (2 * crops[0].width, 2 * crops[0].height))
    for i, c in enumerate(crops):
        im.paste(c, ((i % 2) * c.width, (i // 2) * c.height))
    im.save(out / "v1_play_sizes.png")
    print("written", out / "v1_play_sizes.png")


if len(sys.argv) > 3 and sys.argv[3] == "playsize":
    playsize()
else:
    sheet([first_run(), play_page(), controls_page(), picture_page()])
