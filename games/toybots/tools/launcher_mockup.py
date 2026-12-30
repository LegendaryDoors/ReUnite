"""launcher_mockup.py <toybots image> <out dir>: mockups (1920x1080) of Nicktoons: Attack of the Toybots' launcher pages
in the game's own menu style, drawn from the disc's art (tools/launcher/ttl.py's readers: the BTEC sections, `ttex`,
`tfnt`, which the launcher's C++ ports). Write the output outside the repository (it is the game's art), e.g.
build\\launcher_mock\\toybots. Run with `uv run --with pillow --with numpy python -I`.

The game's menus are XUI scenes whose shapes are vector figures; the launcher draws those shapes itself in the game's
colours (measured on the 16:9 options page and main menu, toy55), with the game's own fonts and textures:
- The background: the menus' backdrop, a light blue to purple gradient with a big tilted panel of diagonal stripes,
  dark gears at the bottom and the orange bubbles (MAIN_MENU.TRB g01-g07).
- The window: the options page's machine (a light frame, dark bars above and below, screwed plates, hex nuts at the
  sides) round its blue-to-teal screen; the title in CgBetonExtraBold_26 on the striped tag (tag.tga) over the white
  checker ribbon, the white arrow pointing down at the rows.
- Rows in Faktos_14, white with the XUI text's dark shadow; the chosen one dark on the green pill with the hex nut at
  its left end. A setting's value in the game's chooser (CONTROL SETTINGS' "[ SCHEME A ]" with its arrow).
- The prompts on the striped bar at the bottom: the keycap, then the word (Faktos_14), as the game's "↵ CONFIRM".
- The logo: the title splash's sign (BKG_SPLASH_NTSC.TRB, six tiles).
Pages: t1_play.png, t2_controls.png, t3_picture.png, t_pages.png (the three on one sheet). With "rows" after the out
dir: t1_play_rows.png, t2_controls_rows.png, t3_picture_rows.png, each page with every row chosen in turn.
"""
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools" / "launcher"))
import ttl  # noqa: E402

W, H = 1920, 1080
S = 2.4  # GUI units (the game's 640x448) to pixels at 1080p

iso, out = sys.argv[1], Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
disc = ttl.Disc(iso)


def textures(path):
    """{name: image} of a GUI file's `ttex` records."""
    return {t.name.lower(): Image.frombytes("RGBA", (t.w, t.h), ttl.decode(t)) for t in ttl.ttl(disc.read(path)) if t.fmt}


# ---- the game's fonts (FONTS.TRB: `tfnt` records, their atlases `ttex` records of the same file) ----

class Font:
    def __init__(self, font):
        w, h, rgba = font.atlas
        self.atlas = Image.frombytes("RGBA", (w, h), rgba)
        self.spacing = font.hspace
        self.base = font.base
        self.glyphs = {code: font.glyph(code) for code in range(0x20, 0x180) if font.glyph(code) is not None}

    def advance(self, c):
        g = self.glyphs.get(ord(c))
        if not g:
            return 0
        x, y, w, h, before, after, yoff = g
        return before + w + after + self.spacing


_fonts = ttl.fonts(disc.read("/DATA/GUI/FONTS.TRB"))
FONTS = {"vag": Font(_fonts["VAGRounded_12"]), "faktos": Font(_fonts["Faktos_14"]), "beton": Font(_fonts["CgBetonExtraBold_26"])}


def text_width(font, s, scale):
    return sum(FONTS[font].advance(c) for c in s) * scale


def glyph_run(font, s, scale, rgb):
    """The text drawn at 1:1 (each glyph's cell (w + 1) x (h + 1) from the atlas at its y offset from the line's top,
    as the game's draw 0x2523F0), tinted, then scaled: (image, x origin offset)."""
    f = FONTS[font]
    width = int(sum(f.advance(c) for c in s)) + 8
    layer = Image.new("RGBA", (width, f.base + 16))
    x = 2
    for c in s:
        g = f.glyphs.get(ord(c))
        if g is None:
            continue
        gx, gy, gw, gh, before, after, yoff = g
        cell = f.atlas.crop((gx, gy, gx + gw + 1, gy + gh + 1))
        a = np.asarray(cell).astype(np.float32)
        a[..., :3] *= np.array(rgb, np.float32) / 255.0
        layer.alpha_composite(Image.fromarray(a.clip(0, 255).astype(np.uint8), "RGBA"), (x + before, 4 + yoff))
        x += before + gw + after + f.spacing
    return layer.resize((max(1, round(layer.width * scale)), max(1, round(layer.height * scale))), Image.BICUBIC)


def text(dst, font, s, x, y, rgb, scale, anchor="l", shadow=(20, 34, 40), rotate=0.0):
    """Text with the XUI text's shadow (a dark copy one GUI unit down and right); y is the line's top."""
    w = text_width(font, s, scale)
    if anchor == "c":
        x -= w / 2
    elif anchor == "r":
        x -= w
    for colour, d in (((shadow, S * 0.9) if shadow else (None, 0)), (rgb, 0.0)):
        if colour is None:
            continue
        run = glyph_run(font, s, scale, colour)
        if rotate:
            run = run.rotate(rotate, resample=Image.BICUBIC, expand=True)
        dst.alpha_composite(run, (round(x - 2 * scale + d), round(y - 4 * scale + d)))


def ink_height(font, scale):
    """The capitals' top and bottom below the line's top."""
    run = glyph_run(font, "HE", scale, (255, 255, 255))
    box = run.getchannel("A").point(lambda v: 255 if v > 64 else 0).getbbox()
    return box[1] - 4 * scale, box[3] - 4 * scale


# ---- the game's art ----

MAIN = textures("/DATA/GUI/MAIN_MENU.TRB")
SKIN = textures("/DATA/GUI/SKIN.TRB")
STRIPES = MAIN["stripe_bgd2.tga"]
TAG = MAIN["tag.tga"]
BUBBLES = [MAIN[f"g0{i}.tga"] for i in range(1, 8)]


def splash():
    """The title splash: six tiles, 256 + 256 + 128 wide, two rows of 256."""
    tiles = [Image.frombytes("RGBA", (t.w, t.h), ttl.decode(t)) for t in ttl.ttl(disc.read("/DATA/MATLIBS/BKG_SPLASH_NTSC.TRB"))]
    pic = Image.new("RGBA", (640, 512))
    x = y = 0
    for t in tiles:
        pic.alpha_composite(t, (x, y))
        x += t.width
        if x >= 640:
            x, y = 0, y + 256
    return pic


# The sign's corners in the splash (640x512): it leans about 4.2 degrees, its edges rising 0.073 per texel to the right
# (measured along its orange top and its plate's bottom edge).
SIGN = ((73, 167), (558, 133), (571, 316), (86, 352))


def logo(width):
    """The sign (NICKTOONS over ATTACK OF THE TOYBOTS) cut from the splash along its edges, as tilted as the title shows
    it."""
    pic = splash()
    k = 4
    mask = Image.new("L", (pic.width * k, pic.height * k))
    ImageDraw.Draw(mask).polygon([(x * k, y * k) for x, y in SIGN], fill=255)
    pic.putalpha(mask.resize(pic.size, Image.LANCZOS))
    xs, ys = [p[0] for p in SIGN], [p[1] for p in SIGN]
    sign = pic.crop((min(xs) - 1, min(ys) - 1, max(xs) + 2, max(ys) + 2))
    s = width / sign.width
    return sign.resize((width, round(sign.height * s)), Image.LANCZOS)


# ---- colours measured on the menus (toy55, 16:9) ----

BG_TOP, BG_MID, BG_BOTTOM = (141, 168, 235), (94, 88, 171), (88, 70, 120)
PANEL = (123, 104, 145)
GEAR = (87, 77, 100)
FRAME, BAR, PLATE, SCREW = (139, 157, 171), (85, 101, 103), (111, 125, 127), (191, 215, 215)
SCREEN_L, SCREEN_R = (43, 96, 166), (113, 183, 201)
PILL, PILL_SHADOW, PILL_TEXT = (97, 251, 183), (68, 190, 150), (24, 64, 58)
WHITE = (253, 253, 253)


def supersampled(size, draw, k=4):
    """A layer drawn at k times the size with ImageDraw and reduced: smooth edges."""
    big = Image.new("RGBA", (size[0] * k, size[1] * k))
    draw(ImageDraw.Draw(big), k)
    return big.resize(size, Image.LANCZOS)


def polygon(dst, points, fill, outline=None, width=0):
    layer = supersampled(dst.size, lambda d, k: d.polygon([(x * k, y * k) for x, y in points], fill=fill,
                                                           outline=outline, width=width * k))
    dst.alpha_composite(layer)


def gear(dst, cx, cy, r, teeth=10, colour=GEAR, hole=True):
    def draw(d, k):
        pts = []
        for i in range(teeth * 4):
            a = 2 * math.pi * i / (teeth * 4)
            rr = r * (1.0 if (i % 4) in (1, 2) else 0.8)
            pts.append(((cx + rr * math.cos(a)) * k, (cy + rr * math.sin(a)) * k))
        d.polygon(pts, fill=colour + (255,))
        if hole:
            d.ellipse(((cx - r * 0.32) * k, (cy - r * 0.32) * k, (cx + r * 0.32) * k, (cy + r * 0.32) * k), fill=(70, 62, 84, 255))
    dst.alpha_composite(supersampled(dst.size, draw))


def background():
    """The backdrop: the gradient, the tilted panel of stripes, gears, bubbles."""
    ys = np.linspace(0.0, 1.0, H)[:, None]
    top, mid, bottom = (np.array(c, np.float32) for c in (BG_TOP, BG_MID, BG_BOTTOM))
    col = np.where(ys < 0.45, top + (mid - top) * (ys / 0.45), mid + (bottom - mid) * ((ys - 0.45) / 0.55))
    img = Image.fromarray(np.repeat(col[:, None, :], W, 1).astype(np.uint8), "RGB").convert("RGBA")
    # the tilted panel: diagonal lines (as the stripes textures', stripe_bgd*) in blue over its purple, half transparent
    def panel_shape(d, k):
        d.rounded_rectangle((0, 0, 1500 * k, 1000 * k), radius=60 * k, fill=PANEL + (150,))
        for i in range(-12, 30):
            x = i * 95 * k
            d.line((x, 0, x + 1000 * k, 1000 * k), fill=(72, 82, 172, 130), width=7 * k)
    panel = supersampled((1500, 1000), panel_shape, k=2)
    mask = supersampled((1500, 1000), lambda d, k: d.rounded_rectangle((0, 0, 1500 * k, 1000 * k), radius=60 * k, fill=(255, 255, 255, 255)), k=2)
    panel.putalpha(Image.fromarray((np.asarray(panel.getchannel("A")).astype(np.float32) * np.asarray(mask.getchannel("A")) / 255).astype(np.uint8)))
    panel = panel.rotate(-8, resample=Image.BICUBIC, expand=True)
    img.alpha_composite(panel, (180, 240))
    for cx, cy, r in ((150, 1010, 150), (380, 1080, 120), (1640, 980, 140), (1850, 860, 110), (1500, 1100, 120)):
        gear(img, cx, cy, r)
    for i, (x, y, k) in enumerate(((80, 160, 2.6), (150, 250, 2.0), (60, 330, 1.6), (210, 120, 1.4), (120, 420, 2.2),
                                   (1800, 140, 1.8), (1720, 230, 1.3))):
        b = BUBBLES[i % len(BUBBLES)]
        img.alpha_composite(b.resize((round(b.width * k), round(b.height * k)), Image.BICUBIC), (x, y))
    return img


def hex_nut(dst, cx, cy, r):
    def draw(d, k):
        pts = [((cx + r * math.cos(math.pi / 6 + i * math.pi / 3)) * k, (cy + r * math.sin(math.pi / 6 + i * math.pi / 3)) * k) for i in range(6)]
        d.polygon(pts, fill=(118, 134, 146, 255), outline=(70, 84, 92, 255), width=max(1, int(0.12 * r * k)))
        d.ellipse(((cx - r * 0.45) * k, (cy - r * 0.45) * k, (cx + r * 0.45) * k, (cy + r * 0.45) * k), fill=(160, 176, 186, 255),
                  outline=(80, 94, 102, 255), width=max(1, int(0.08 * r * k)))
    dst.alpha_composite(supersampled(dst.size, draw))


def screw(dst, cx, cy, r):
    def draw(d, k):
        d.ellipse(((cx - r) * k, (cy - r) * k, (cx + r) * k, (cy + r) * k), fill=SCREW + (255,), outline=(120, 140, 140, 255), width=int(0.14 * r * k))
        a = math.radians(70)
        d.line(((cx - r * 0.8 * math.cos(a)) * k, (cy + r * 0.8 * math.sin(a)) * k, (cx + r * 0.8 * math.cos(a)) * k, (cy - r * 0.8 * math.sin(a)) * k),
               fill=(110, 128, 130, 255), width=int(0.22 * r * k))
    dst.alpha_composite(supersampled(dst.size, draw))


def inset(quad, d):
    """A convex quad (clockwise on screen) with each edge moved d pixels inwards: the new corners where the moved edges
    meet."""
    lines = []
    for i in range(4):
        (ax, ay), (bx, by) = quad[i], quad[(i + 1) % 4]
        ex, ey = bx - ax, by - ay
        n = math.hypot(ex, ey)
        nx, ny = -ey / n, ex / n  # the inward normal of a clockwise quad (y down)
        lines.append(((ax + nx * d, ay + ny * d), (ex, ey)))
    corners = []
    for i in range(4):
        (p, r), (q, s) = lines[i - 1], lines[i]
        cross = r[0] * s[1] - r[1] * s[0]
        t = ((q[0] - p[0]) * s[1] - (q[1] - p[1]) * s[0]) / cross
        corners.append((p[0] + r[0] * t, p[1] + r[1] * t))
    return corners


def window(img, title, x0, y0, x1, y1):
    """The options page's machine round its screen, the title on the tag over the checker ribbon."""
    cx = (x0 + x1) / 2
    half = (x1 - x0) / 2
    # the plates above and below, screwed on
    for py0, py1 in ((y0 - 150, y0 - 30), (y1 + 30, y1 + 110)):
        polygon(img, [(cx - half * 0.62, py0), (cx + half * 0.62, py0 + 6), (cx + half * 0.6, py1), (cx - half * 0.6, py1 - 4)], PLATE + (255,))
        for sx in (cx - half * 0.45, cx + half * 0.45):
            screw(img, sx, (py0 + py1) / 2, 22)
    # the dark bars, the light frame (a little crooked, as the game's), the screen
    polygon(img, [(cx - half * 0.72, y0 - 60), (cx + half * 0.72, y0 - 52), (cx + half * 0.7, y1 + 60), (cx - half * 0.7, y1 + 54)], BAR + (255,))
    # The frame: a slightly crooked quad round the screen's place; the screen is that quad shrunk by an even border (the
    # game's options page: the same tilt, about 32 pixels of frame all round at 1080p), its corners rounded.
    frame = [(x0 - 52, y0 - 30), (x1 + 44, y0 - 14), (x1 + 52, y1 + 26), (x0 - 40, y1 + 38)]
    polygon(img, frame, FRAME + (255,))
    for sx, sy in ((frame[0][0] + 8, (y0 + y1) / 2 + 40), (frame[1][0] + 4, (y0 + y1) / 2 - 60)):
        hex_nut(img, sx, sy, 56)
    border, corner = 32, 44
    # rounded corners: the quad shrunk by the radius more, grown back by it with round joins (its fill, its edges
    # drawn 2 radii thick, a disc at each corner)
    k = 3
    inner = [(x * k, y * k) for x, y in inset(frame, border + corner)]
    mask = Image.new("L", (W * k, H * k))
    d = ImageDraw.Draw(mask)
    d.polygon(inner, fill=255)
    r = corner * k
    for i in range(4):
        d.line([inner[i], inner[(i + 1) % 4]], fill=255, width=2 * r)
        d.ellipse((inner[i][0] - r, inner[i][1] - r, inner[i][0] + r, inner[i][1] + r), fill=255)
    mask = mask.resize((W, H), Image.LANCZOS)
    xs = np.linspace(0.0, 1.0, W)[None, :, None]
    sx0, sx1 = min(p[0] for p in frame) + border, max(p[0] for p in frame) - border
    t = np.clip((xs - sx0 / W) / ((sx1 - sx0) / W), 0, 1)
    left, right = np.array(SCREEN_L, np.float32), np.array(SCREEN_R, np.float32)
    grad = left + (right - left) * np.clip((t - 0.12) / 0.6, 0, 1)
    rgb = np.repeat(grad, H, 0)
    screen = Image.fromarray(np.concatenate([rgb, np.asarray(mask, np.float32)[..., None]], 2).astype(np.uint8), "RGBA")
    img.alpha_composite(screen)
    # the title on the striped tag across the screen's top (drawn crisp: a dark band, its right end cut on the slant,
    # light diagonal stripes, as the game's tag), the checker ribbon under it, the arrow from the ribbon's left end down
    # at the rows
    tx0, tx1, ty0, ty1 = x0 + 120, x1 - 30, y0 + 22, y0 + 112

    def tag_shape(d, k):
        band = [(tx0 * k, ty0 * k), (tx1 * k, (ty0 + 4) * k), ((tx1 - 26) * k, (ty1 + 2) * k), (tx0 * k, ty1 * k)]
        d.polygon(band, fill=(52, 82, 98, 215))
    img.alpha_composite(supersampled(img.size, tag_shape))
    stripes = supersampled(img.size, lambda d, k: [d.line(((tx0 + i * 34) * k, ty1 * k, (tx0 + i * 34 + 60) * k, ty0 * k),
                                                          fill=(150, 186, 204, 120), width=6 * k) for i in range(int((tx1 - tx0) / 34) + 2)])
    band = Image.new("L", img.size)
    ImageDraw.Draw(band).polygon([(tx0, ty0), (tx1, ty0 + 4), (tx1 - 26, ty1 + 2), (tx0, ty1)], fill=255)
    stripes.putalpha(Image.fromarray(np.minimum(np.asarray(stripes.getchannel("A")), np.asarray(band)).astype(np.uint8)))
    img.alpha_composite(stripes)
    ribbon_y = y0 + 122
    for i in range(int((x1 - x0 - 250) / 26)):
        bx = x0 + 170 + i * 26
        polygon(img, [(bx, ribbon_y), (bx + 14, ribbon_y), (bx + 28, ribbon_y + 24), (bx + 14, ribbon_y + 24)], (250, 250, 252, 255))
    ax = x0 + 118
    polygon(img, [(ax, ribbon_y), (ax + 52, ribbon_y), (ax + 52, ribbon_y + 22), (ax + 26, ribbon_y + 22), (ax + 26, ribbon_y + 50),
                  (ax + 50, ribbon_y + 50), (ax + 13, ribbon_y + 88), (ax - 24, ribbon_y + 50), (ax, ribbon_y + 50)], (250, 250, 252, 255))
    text(img, "beton", title, cx + 30, y0 + 4, WHITE, 2.3, "c", shadow=(30, 40, 46), rotate=-1.5)


TILT = 1.5  # degrees: the chosen row's slant, as the game's pill (its right end higher)


def pill(img, label_x, y, x1, label, scale, room=None, extra=None):
    """The chosen row: the green pill (its darker underside showing below it) with the hex nut at its left end, the label
    dark, and whatever else the row shows (`extra(layer)`: a setting's value), all drawn level on one layer and turned
    together by TILT about the row's middle, so the slanted pill keeps covering the whole row to its end (x1). The label
    stays where the row's label is (label_x), the pill starting before it with the nut, as the game's. 1.7 times the
    row's capitals tall, but no taller than `room` (the row spacing less a few pixels: the launcher's rows can be closer
    together than the game's menus', and the pill must not reach the rows above and below)."""
    t, b = ink_height("faktos", scale)
    mid = y + (t + b) / 2
    h = 1.7 * (b - t) if room is None else min(1.7 * (b - t), room)
    x0 = label_x - 1.15 * h
    row = Image.new("RGBA", img.size)
    # its darker underside: the same rounded shape, a little lower and to the right (the game's pill shows it below)
    for colour, dx, dy in ((PILL_SHADOW, 0.06 * h, 0.09 * h), (PILL, 0, 0)):
        row.alpha_composite(supersampled(img.size, lambda d, k: d.rounded_rectangle(((x0 + dx) * k, (mid - h / 2 + dy) * k, (x1 + dx) * k,
                                                                                     (mid + h / 2 + dy) * k), radius=h / 2 * k,
                                                                                    fill=colour + (255,))))
    hex_nut(row, x0 + 0.56 * h, mid + 1, 0.36 * h)
    text(row, "faktos", label, label_x, y, PILL_TEXT, scale, shadow=None)
    if extra:
        extra(row)
    img.alpha_composite(row.rotate(TILT, center=((x0 + x1) / 2, mid), resample=Image.BICUBIC))


def chooser(img, x_right, y, value, scale, sel, w=None):
    """A setting's value as the game's chooser: [ VALUE ] and the arrow after it."""
    t, b = ink_height("faktos", scale)
    mid = y + (t + b) / 2
    w = w or max(230, text_width("faktos", value, scale) + 60)  # a page's boxes all as wide as its widest value's
    x0 = x_right - 70 - w
    colour = (40, 70, 80, 255)
    half = (b - t) / 2 + 6  # the brackets a little taller than the value's capitals
    for bx, flip in ((x0, 1), (x0 + w, -1)):
        polygon(img, [(bx, mid - half), (bx + 14 * flip, mid - half), (bx + 14 * flip, mid - half + 7), (bx + 6 * flip, mid - half + 7),
                      (bx + 6 * flip, mid + half - 7), (bx + 14 * flip, mid + half - 7), (bx + 14 * flip, mid + half), (bx, mid + half)], colour)
    # on the chosen row's pill: dark, as its label
    text(img, "faktos", value, x0 + w / 2, y, PILL_TEXT if sel else WHITE, scale, "c", shadow=None if sel else (20, 34, 40))
    ax = x0 + w + 18
    polygon(img, [(ax, mid - 8), (ax + 30, mid - 8), (ax + 30, mid - 20), (ax + 54, mid), (ax + 30, mid + 20), (ax + 30, mid + 8),
                  (ax, mid + 8)], (40, 70, 80, 255))


KEY = 54  # a key's height in pixels: the game's keys in its prompts at 1080p
KEY_EDGE, KEY_FILL, KEY_LABEL = (26, 25, 25), (50, 50, 53), (222, 224, 230)  # the in-game keys' colours (src/button_glyphs.cpp)


def keycap(dst, x, y, label):
    """A key as the game's prompts draw the player's keys (a charcoal key with a soft dark outline and a light label;
    Return as its arrow, the arrow keys as triangles, the rest in capitals). Returns its width."""
    k = 4
    h = KEY
    fnt = ImageFont.truetype("seguibl.ttf", round(h * 0.36 * k))
    icons = ("Enter", "<", ">", "Space", "Backspace", "LMB", "RMB")
    word = "" if label in icons else label.upper()
    w = max(h, (fnt.getlength(word) / k + h * 0.5) if word else h)
    im = Image.new("RGBA", (int(w * k), int(h * k)))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((0, 0, w * k - 1, h * k - 1), radius=0.3 * h * k, fill=KEY_EDGE + (255,))
    d.rounded_rectangle((0.08 * h * k, 0.06 * h * k, w * k - 0.08 * h * k, h * k - 0.1 * h * k), radius=0.24 * h * k, fill=KEY_FILL + (255,))
    cx, cy = w * k / 2, h * k * 0.47
    u = h * k / 54  # 1 at the key's 54 pixels
    if label == "Enter":  # the return arrow: down from the top right, then left to the head
        d.polygon([(cx + 10 * u, cy - 14 * u), (cx + 16 * u, cy - 14 * u), (cx + 16 * u, cy + 6 * u), (cx - 4 * u, cy + 6 * u),
                   (cx - 4 * u, cy + 13 * u), (cx - 17 * u, cy + 3 * u), (cx - 4 * u, cy - 7 * u), (cx - 4 * u, cy), (cx + 10 * u, cy)],
                  fill=KEY_LABEL + (255,))
    elif label in ("<", ">"):
        s = -1 if label == "<" else 1
        d.polygon([(cx - 8 * s * u, cy - 12 * u), (cx + 10 * s * u, cy), (cx - 8 * s * u, cy + 12 * u)], fill=KEY_LABEL + (255,))
    elif label == "Space":  # the space bar's bracket
        d.line([(cx - 15 * u, cy - 5 * u), (cx - 15 * u, cy + 7 * u), (cx + 15 * u, cy + 7 * u), (cx + 15 * u, cy - 5 * u)],
               fill=KEY_LABEL + (255,), width=round(5 * u), joint="curve")
    elif label == "Backspace":  # the arrow left
        d.polygon([(cx - 17 * u, cy), (cx - 4 * u, cy - 11 * u), (cx - 4 * u, cy - 4 * u), (cx + 16 * u, cy - 4 * u), (cx + 16 * u, cy + 4 * u),
                   (cx - 4 * u, cy + 4 * u), (cx - 4 * u, cy + 11 * u)], fill=KEY_LABEL + (255,))
    elif label in ("LMB", "RMB"):  # a mouse, the button pressed lit
        d.rounded_rectangle((cx - 11 * u, cy - 17 * u, cx + 11 * u, cy + 17 * u), radius=11 * u, outline=KEY_LABEL + (255,), width=round(3 * u))
        d.line([(cx, cy - 16 * u), (cx, cy - 3 * u)], fill=KEY_LABEL + (255,), width=round(3 * u))
        d.line([(cx - 10 * u, cy - 3 * u), (cx + 10 * u, cy - 3 * u)], fill=KEY_LABEL + (255,), width=round(3 * u))
        side = -1 if label == "LMB" else 1
        d.pieslice((cx - 11 * u, cy - 17 * u, cx + 11 * u, cy + 11 * u), 270 if side < 0 else 180, 360 if side < 0 else 270, fill=KEY_LABEL + (255,))
    else:
        d.text((cx, cy), word, fill=KEY_LABEL + (255,), font=fnt, anchor="mm")
    key = im.resize((round(w), h), Image.LANCZOS)
    dst.alpha_composite(key, (int(x), int(y)))
    return key.width


SCRATCH = Image.new("RGBA", (800, 200))
SCRATCH_PAGE = Image.new("RGBA", (W, H))  # for measuring where a row's pieces end


def prompts(img, items, cx, y, scale=1.9):
    """The game's prompt strip at the bottom (a light, see-through band with diagonal stripes, as under the options page)
    with the keys and what they do on it: the key, then the word."""
    t, b = ink_height("faktos", scale)

    def width(keys, label):
        return sum(keycap(SCRATCH, 0, 0, k) + 8 for k in keys) + 12 + text_width("faktos", label, scale)
    gap = 110
    total = sum(width(k, lb) for k, lb in items) + gap * (len(items) - 1)
    bx0, bx1, by0, by1 = cx - total / 2 - 120, cx + total / 2 + 120, y - 18, y + KEY + 18
    strip = supersampled(img.size, lambda d, k: d.polygon([(bx0 * k, (by0 + 6) * k), (bx1 * k, by0 * k), (bx1 * k, (by1 - 4) * k),
                                                           (bx0 * k, (by1 + 2) * k)], fill=(176, 186, 198, 110)))
    img.alpha_composite(strip)
    lines = supersampled(img.size, lambda d, k: [d.line(((bx0 + i * 40) * k, by1 * k, (bx0 + i * 40 + 50) * k, by0 * k),
                                                        fill=(214, 220, 228, 70), width=5 * k) for i in range(int((bx1 - bx0) / 40) + 1)])
    mask = Image.new("L", img.size)
    ImageDraw.Draw(mask).polygon([(bx0, by0 + 6), (bx1, by0), (bx1, by1 - 4), (bx0, by1 + 2)], fill=255)
    lines.putalpha(Image.fromarray(np.minimum(np.asarray(lines.getchannel("A")), np.asarray(mask)).astype(np.uint8)))
    img.alpha_composite(lines)
    x = cx - total / 2
    for keys, label in items:
        for k in keys:
            x += keycap(img, x, y, k) + 8
        x += 12
        text(img, "faktos", label, x, y + KEY * 0.47 - (t + b) / 2, WHITE, scale)
        x += text_width("faktos", label, scale) + gap


# ---- the pages ----

ROW = 2.0  # Faktos_14's scale for the rows


def rows_in(img, x0, x1, y, rows, sel, step=76, first_scale=None):
    values = [v for _, v in rows if v is not None]
    box = max(text_width("faktos", v, ROW * 0.9) for v in values) + 70 if values else None
    for i, (label, value) in enumerate(rows):
        scale = first_scale if i == 0 and first_scale else ROW
        if i == sel:
            # the room: the spacing to the nearer neighbour, less 6 pixels; the pill past the value's arrow, the value on it
            gaps = [step + (30 if j == 0 and first_scale else 0) for j in (i - 1, i) if 0 <= j < len(rows) - (1 if j == i else 0)]
            extra = (lambda layer, y=y, value=value: chooser(layer, x1 - 44, y, value, ROW * 0.9, True, box)) if value is not None else None
            pill(img, x0 + 140, y, x1 - 22, label, scale, room=min(gaps) - 6 if gaps else None, extra=extra)
        else:
            text(img, "faktos", label, x0 + 140, y, WHITE, scale)
            if value is not None:
                chooser(img, x1 - 44, y, value, ROW * 0.9, False, box)
        y += step + (30 if i == 0 and first_scale else 0)
    return y


def play_page(name, layout, sel=0):
    img = background()
    rows = [("PLAY", None), ("RESOLUTION", "1080P"), ("FRAME RATE", "60"), ("WIDESCREEN", "ON"), ("FULLSCREEN", "ON"),
            ("BUTTONS", "AUTO"), ("CONTROLS", None), ("PICTURE", None), ("QUIT", None)]
    # the logo on the left, the window on the right, its screen as tall as its rows
    pic = logo(780)
    img.alpha_composite(pic, (80, 300))
    x0, y0, x1, step, first, top = 1020, 100, 1790, 64, 2.6, 205
    _, bottom = ink_height("faktos", ROW)
    y1 = y0 + top + (step + 30) + (len(rows) - 2) * step + bottom + 40
    window(img, "REUNITE", x0, y0, x1, y1)
    rows_in(img, x0, x1, y0 + top, rows, sel, step=step, first_scale=first)
    prompts(img, [(["Enter"], "PLAY"), (["<", ">"], "CHANGE"), (["Esc"], "QUIT")], W / 2, H - 82)
    text(img, "vag", "ReUnite 0.1.0", W - 24, 16, (230, 230, 250), 1.3, "r", shadow=None)
    img.convert("RGB").save(out / name)
    print("written", out / name)
    return img


def screen_bottom(y0, top, rows, step):
    """The screen's bottom for `rows` rows `step` apart from y0 + top: 40 pixels under the last row's capitals."""
    _, bottom = ink_height("faktos", ROW)
    return y0 + top + (rows - 1) * step + bottom + 40


def controls_page(name="t2_controls.png", sel=1):
    img = background()
    x0, y0, x1 = 260, 200, 1660
    y1 = screen_bottom(y0, 232, 4, 110)
    window(img, "CONTROLS", x0, y0, x1, y1)
    actions = [("MOVE", ["W", "A", "S", "D"]), ("JUMP", ["Space"]), ("WHACK", ["J", "LMB"]), ("FIRE GOO", ["K", "RMB"]),
               ("USE", ["E"]), ("DUCK", ["Ctrl", "C"]), ("SWITCH CHARACTER", ["F"]), ("PAUSE", ["Esc"])]
    y = y0 + 232
    t, b = ink_height("faktos", ROW)
    # two columns of four, each its keys after its longest action
    columns = [(x0 + 150, actions[:4]), (x0 + 760, actions[4:])]
    for c, (cx, acts) in enumerate(columns):
        keys_x = cx + max(text_width("faktos", a, ROW) for a, _ in acts) + 50
        # the column's chosen pill ends a little after its longest row of keys, whichever row is chosen
        column_end = keys_x + max(sum(keycap(SCRATCH, 0, 0, k) + 8 for k in keys) for _, keys in acts) + 30
        for j, (label, keys) in enumerate(acts):
            yy = y + j * 110

            def draw_keys(dst, keys=keys, yy=yy):
                kx = keys_x
                for k in keys:
                    kx += keycap(dst, kx, yy + (t + b) / 2 - KEY * 0.47, k) + 8
                return kx
            if c * 4 + j == sel:
                # its keys on the pill, slanted with it; the pill ends a little after the last key
                pill(img, cx, yy, column_end, label, ROW, extra=draw_keys)
            else:
                text(img, "faktos", label, cx, yy, WHITE, ROW)
                draw_keys(img)
    prompts(img, [(["Enter"], "REBIND"), (["Backspace"], "DEFAULT"), (["Esc"], "BACK")], W / 2, H - 82)
    img.convert("RGB").save(out / name)
    print("written", out / name)
    return img


def picture_page(name="t3_picture.png", sel=1):
    img = background()
    rows = [("RENDERER", "DIRECTX 11"), ("TEXTURE FILTER", "16X"), ("SHARPENING", "OFF"), ("TV LOOK", "NONE"),
            ("BRIGHTNESS", "50"), ("FPS COUNTER", "OFF")]
    x0, y0, x1 = 480, 200, 1440
    y1 = screen_bottom(y0, 222, len(rows), 80)
    window(img, "PICTURE", x0, y0, x1, y1)
    rows_in(img, x0, x1, y0 + 222, rows, sel, step=80)
    prompts(img, [(["<", ">"], "CHANGE"), (["Esc"], "BACK")], W / 2, H - 82)
    img.convert("RGB").save(out / name)
    print("written", out / name)
    return img


def every_row(name, page, count, box):
    """Each row chosen in turn (the page drawn once per row), the window's part of each side by side in a sheet: for
    checking the chosen row's look on every row."""
    crops = []
    for sel in range(count):
        img = page(f"_row{sel}.png", sel=sel)
        crops.append(img.convert("RGB").crop(box))
        (out / f"_row{sel}.png").unlink()
    cols = 3
    w, h = box[2] - box[0], box[3] - box[1]
    sheet = Image.new("RGB", (cols * w, ((count + cols - 1) // cols) * h))
    for i, c in enumerate(crops):
        sheet.paste(c, ((i % cols) * w, (i // cols) * h))
    sheet.save(out / name)
    print("written", out / name)


if len(sys.argv) > 3 and sys.argv[3] == "rows":
    every_row("t1_play_rows.png", lambda name, sel: play_page(name, "A", sel), 9, (980, 80, 1880, 1000))
    every_row("t2_controls_rows.png", controls_page, 8, (220, 380, 1700, 900))
    every_row("t3_picture_rows.png", picture_page, 6, (440, 380, 1480, 960))
    sys.exit(0)
pages = [play_page("t1_play.png", "A"), controls_page(), picture_page()]
sheet = Image.new("RGB", (W, H))
for i, p in enumerate(pages):
    sheet.paste(p.convert("RGB").resize((W // 2, H // 2), Image.LANCZOS), ((i % 2) * W // 2 + (W // 4 if i == 2 else 0), (i // 2) * H // 2))
sheet.save(out / "t_pages.png")
print("written", out / "t_pages.png")
