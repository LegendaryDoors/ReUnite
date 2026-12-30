"""icon.py <out dir> [concept]: ReUnite's application icon (ReUnite, GPL-3.0). Original art only: the icon ships inside
the exe, so nothing in it comes from the games. Every concept is drawn from shapes at 1024 px and reduced, and must
still read at taskbar size.

Without a concept it writes concepts.png: each concept at 256, 64, 48, 32, 24 and 16 px on a light and a dark
taskbar, with the 32 and 16 px images enlarged 4x (nearest) beside them. With one (swirl, swoosh, rmark, ring) it
writes that concept's PNGs and a multi-size reunite.ico (16-256 px); `icon.py <out> set` writes ReUnite's icon
(reunite.ico and reunite_256.png: ICON_SMALL below ICON_SPLIT px, ICON_LARGE from there). Needs Pillow and numpy (build\\texpack\\venv).
"""
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

N = 1024  # drawing size
PURPLE = (112, 36, 168)
DEEP = (46, 10, 72)
GREEN = (110, 226, 70)
ORANGE = (255, 150, 30)
BLUE = (50, 140, 255)
WHITE = (255, 255, 255)


def blank():
    return Image.new("RGBA", (N, N), (0, 0, 0, 0))


def radial(size, inner, outer):
    """A disc of `size` px filled from `inner` at the centre to `outer` at the edge."""
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    c = (size - 1) / 2
    t = np.clip(np.hypot(xx - c, yy - c) / c, 0, 1)[..., None]
    rgb = np.array(inner, np.float32) * (1 - t) + np.array(outer, np.float32) * t
    a = (np.hypot(xx - c, yy - c) <= c).astype(np.float32) * 255
    return Image.fromarray(np.dstack([rgb, a]).astype(np.uint8), "RGBA")


def arm_polygon(cx, cy, r0, r1, a0, turn, width, steps=120):
    """A tapering spiral arm from radius r0 to r1, starting at angle a0, turning `turn` radians, at most `width` wide."""
    left, right = [], []
    for i in range(steps + 1):
        t = i / steps
        r = r0 + (r1 - r0) * t
        a = a0 + turn * t
        x, y = cx + r * math.cos(a), cy + r * math.sin(a)
        # the direction of travel and its normal
        da = turn / steps
        nx, ny = cx + (r + (r1 - r0) / steps) * math.cos(a + da) - x, cy + (r + (r1 - r0) / steps) * math.sin(a + da) - y
        ln = math.hypot(nx, ny) or 1.0
        px, py = -ny / ln, nx / ln
        w = width * math.sin(math.pi * min(1.0, t * 1.15)) ** 0.8 / 2
        left.append((x + px * w, y + py * w))
        right.append((x - px * w, y - py * w))
    return left + right[::-1]


def swirl():
    """A portal: three bold tapering arms turning around a white core, on a purple disc that stays bright to its edge
    (a near-black rim melted into a dark taskbar and made the icon look small), with a thin
    light rim so the disc's outline holds on dark and light taskbars."""
    im = blank()
    im.alpha_composite(radial(N, (150, 64, 220), (104, 34, 170)))
    d = ImageDraw.Draw(im)
    c = N / 2
    d.ellipse((6, 6, N - 6, N - 6), outline=(200, 150, 255, 255), width=22)
    for k, col in enumerate((GREEN, (220, 170, 255), GREEN)):
        d.polygon(arm_polygon(c, c, 30, N * 0.45, k * 2 * math.pi / 3, 2.7, N * 0.25), fill=col + (255,))
    d.ellipse((c - 95, c - 95, c + 95, c + 95), fill=WHITE + (255,))
    return im


def swoosh():
    """Four colours chasing round a circle: four comets on one ring, each a thin tail growing into a round head."""
    im = blank()
    d = ImageDraw.Draw(im)
    c = N / 2
    ro = N * 0.47  # the ring's outer edge
    for k, col in enumerate((PURPLE, GREEN, ORANGE, BLUE)):
        a0 = k * math.pi / 2 + math.radians(12)
        span = math.radians(74)
        pts_out, pts_in = [], []
        for i in range(81):
            t = i / 80
            a = a0 + t * span
            thick = N * (0.03 + 0.15 * t ** 1.3)
            mid = ro - N * 0.09  # the comets keep one centre line
            pts_out.append((c + (mid + thick / 2) * math.cos(a), c + (mid + thick / 2) * math.sin(a)))
            pts_in.append((c + (mid - thick / 2) * math.cos(a), c + (mid - thick / 2) * math.sin(a)))
        d.polygon(pts_out + pts_in[::-1], fill=col + (255,))
        a = a0 + span
        hx, hy, hr = c + (ro - N * 0.09) * math.cos(a), c + (ro - N * 0.09) * math.sin(a), N * 0.09
        d.ellipse((hx - hr, hy - hr, hx + hr, hy + hr), fill=col + (255,))
    return im


def rmark():
    """A bold geometric R in white on a purple tile (a rounded square filling the canvas, bright purple top-left to a
    mid purple bottom-right: no near-black corner, which melted into a dark taskbar and made the tile look smaller)."""
    yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
    t = ((xx + yy) / (2 * N))[..., None]
    rgb = np.array((172, 84, 240), np.float32) * (1 - t) + np.array((98, 32, 168), np.float32) * t
    tile = Image.fromarray(np.dstack([rgb, np.full((N, N), 255.0)]).astype(np.uint8), "RGBA")
    mask = Image.new("L", (N, N), 0)
    ImageDraw.Draw(mask).rounded_rectangle((4, 4, N - 4, N - 4), radius=200, fill=255)
    im = blank()
    im.paste(tile, (0, 0), mask)
    s = 170  # stroke
    x0, y0, y1 = 270, 150, N - 150  # stem's left, top, bottom
    bh = 430  # the bowl's height
    r_out = bh / 2
    shape = Image.new("L", (N, N), 0)
    d = ImageDraw.Draw(shape)
    d.rectangle((x0, y0, x0 + s, y1), fill=255)  # stem
    # the bowl: a D, straight on the stem's side, round on the right; its counter the same D inset by the stroke
    bx1 = x0 + 260 + r_out
    d.rectangle((x0, y0, bx1 - r_out, y0 + bh), fill=255)
    d.ellipse((bx1 - 2 * r_out, y0, bx1, y0 + bh), fill=255)
    r_in = r_out - s
    d.rectangle((x0 + s, y0 + s, bx1 - r_out, y0 + bh - s), fill=0)
    d.ellipse((bx1 - r_out - r_in, y0 + s, bx1 - r_out + r_in, y0 + bh - s), fill=0)
    # the leg, from the bowl's bottom to the bottom right
    lx = x0 + 150
    d.polygon([(lx, y0 + bh - s), (lx + s + 40, y0 + bh - s), (bx1 + 10, y1), (bx1 - s - 40, y1)], fill=255)
    im.paste(Image.new("RGBA", (N, N), WHITE + (255,)), (0, 0), shape)
    # a green leg: the launcher's green, and something to tell it from any other R
    leg = Image.new("L", (N, N), 0)
    ImageDraw.Draw(leg).polygon([(lx + 60, y0 + bh + 10), (lx + s + 100, y0 + bh + 10), (bx1 + 10, y1),
                                  (bx1 - s - 40, y1)], fill=255)
    im.paste(Image.new("RGBA", (N, N), GREEN + (255,)), (0, 0), leg)
    return im


def ring():
    """A thick ring turning from purple to green around a green core."""
    yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
    c = (N - 1) / 2
    r = np.hypot(xx - c, yy - c)
    ang = (np.arctan2(yy - c, xx - c) + math.pi) / (2 * math.pi)
    t = (0.5 - 0.5 * np.cos(ang * 2 * math.pi))[..., None]
    rgb = np.array(PURPLE, np.float32) * (1 - t) + np.array(GREEN, np.float32) * t
    a = ((r <= N * 0.48) & (r >= N * 0.30)).astype(np.float32) * 255
    im = Image.fromarray(np.dstack([rgb, a]).astype(np.uint8), "RGBA")
    d = ImageDraw.Draw(im)
    d.ellipse((c - N * 0.16, c - N * 0.16, c + N * 0.16, c + N * 0.16), fill=GREEN + (255,))
    return im


# The four heroes' colours, placed as the game's hero switcher places them (up, right, down, left): Timmy's hat pink,
# SpongeBob's yellow, Jimmy's blaster red, Danny's ghost green. Flat, bold shapes with a thick dark outline and a
# two-tone bevel per part (lit side lighter).
HEROES = [(236, 64, 150), (255, 214, 10), (226, 40, 40), (80, 214, 96)]
INK = (24, 18, 34)


def lighter(rgb, k=0.35):
    return tuple(round(c + (255 - c) * k) for c in rgb)


def polar(r, degrees):
    a = math.radians(degrees)
    return (N / 2 + r * math.cos(a), N / 2 + r * math.sin(a))


def pinwheel():
    """Four angular blades swept clockwise around a white hub, one per hero, each lit on its leading half."""
    im = blank()
    d = ImageDraw.Draw(im)
    blades = []
    for k, col in enumerate(HEROES):
        a = -90 + 90 * k
        hub_a, tip, back, hub_b = polar(70, a - 50), polar(480, a), polar(330, a + 42), polar(70, a + 40)
        centre = (N / 2, N / 2)
        blades.append(([hub_a, tip, back, hub_b], [hub_a, tip, centre], col))
    for outline, _, _ in blades:  # the outline under everything, thick
        d.polygon(outline, fill=INK + (255,), outline=INK + (255,), width=60)
    for outline, lit, col in blades:
        d.polygon(outline, fill=col + (255,))
        d.polygon(lit, fill=lighter(col) + (255,))
    d.ellipse((N / 2 - 120, N / 2 - 120, N / 2 + 120, N / 2 + 120), fill=INK + (255,))
    d.ellipse((N / 2 - 82, N / 2 - 82, N / 2 + 82, N / 2 + 82), fill=WHITE + (255,))
    return im


def quarters():
    """A round badge in four quarters pointing up, right, down and left, split by dark spokes, each quarter lit on one
    half, with a white hub."""
    im = blank()
    d = ImageDraw.Draw(im)
    r = N * 0.47
    box = (N / 2 - r, N / 2 - r, N / 2 + r, N / 2 + r)
    d.ellipse((box[0] - 22, box[1] - 22, box[2] + 22, box[3] + 22), fill=INK + (255,))
    for k, col in enumerate(HEROES):
        a = -90 + 90 * k
        d.pieslice(box, a - 45, a, fill=lighter(col) + (255,))
        d.pieslice(box, a, a + 45, fill=col + (255,))
    for k in range(4):
        d.line((polar(0, 45 + 90 * k), polar(r + 10, 45 + 90 * k)), fill=INK + (255,), width=44)
    d.ellipse((N / 2 - 130, N / 2 - 130, N / 2 + 130, N / 2 + 130), fill=INK + (255,))
    d.ellipse((N / 2 - 90, N / 2 - 90, N / 2 + 90, N / 2 + 90), fill=WHITE + (255,))
    return im


def switcher():
    """Four hexagons in a diamond, as the game's hero switcher holds the four portraits, one per hero colour."""
    im = blank()
    d = ImageDraw.Draw(im)
    for k, col in enumerate(HEROES):
        a = -90 + 90 * k
        cx, cy = polar(255, a)
        hexagon = [(cx + 215 * math.cos(math.radians(60 * j)), cy + 215 * math.sin(math.radians(60 * j))) for j in range(6)]
        d.polygon(hexagon, fill=INK + (255,))
        inner = [(cx + 165 * math.cos(math.radians(60 * j)), cy + 165 * math.sin(math.radians(60 * j))) for j in range(6)]
        d.polygon(inner, fill=col + (255,))
        d.polygon([inner[3], inner[4], inner[5], inner[0], (cx, cy)], fill=lighter(col) + (255,))
    return im


# The game's hero switcher (the HUD, bottom left): flat-topped hexagon frames in a honeycomb, each with a double
# chevron (purple outside, green inside) on the side its D-pad direction points: Danny left, Timmy up, Jimmy down,
# SpongeBob right. Our hexagons hold the heroes' colours instead of the game's portraits.
HUD_PURPLE, HUD_GREEN, HUD_FRAME = (150, 40, 220), (150, 235, 40), (26, 44, 54)
SIDE = {"left": (120, 180, 240), "up": (180, 240, 300, 360), "down": (0, 60, 120, 180), "right": (300, 360, 60)}


def hud_hex(d, cx, cy, r, colour, side, chevrons=True):
    def ring(radius, angles):
        return [(cx + radius * math.cos(math.radians(a)), cy + radius * math.sin(math.radians(a))) for a in angles]
    if chevrons:
        d.line(ring(r * 1.34, SIDE[side]), fill=HUD_PURPLE + (255,), width=round(r * 0.16), joint="curve")
        d.line(ring(r * 1.17, SIDE[side]), fill=HUD_GREEN + (255,), width=round(r * 0.13), joint="curve")
    d.polygon(ring(r, range(0, 360, 60)), fill=HUD_FRAME + (255,))
    inner = ring(r * 0.78, range(0, 360, 60))
    d.polygon(inner, fill=colour + (255,))
    d.polygon([inner[3], inner[4], inner[5], inner[0]], fill=lighter(colour) + (255,))


# Second round: pink and red apart in lightness too (Timmy light bubblegum, Jimmy deep red), Danny a cooler ghost green
# than the chevrons'. Order: Danny, Timmy, Jimmy, SpongeBob.
HEROES2 = [(36, 214, 110), (255, 140, 205), (196, 24, 32), (255, 214, 10)]


def hero_symbol(d, cx, cy, r, hero):
    """A simple symbol of our own per hero: Danny a ghost, Timmy his cap, Jimmy an atom, SpongeBob sponge holes."""
    s = r * 0.5
    white = (255, 255, 255, 255)
    if hero == 0:  # ghost: a dome over a wavy hem, two eyes
        d.ellipse((cx - s * 0.7, cy - s * 0.9, cx + s * 0.7, cy + s * 0.5), fill=white)
        d.rectangle((cx - s * 0.7, cy - s * 0.2, cx + s * 0.7, cy + s * 0.55), fill=white)
        for k in range(3):
            x = cx - s * 0.7 + s * 0.467 * (k + 0.5)
            d.ellipse((x - s * 0.24, cy + s * 0.35, x + s * 0.24, cy + s * 0.8), fill=white)
        for ex in (-0.28, 0.28):
            d.ellipse((cx + s * ex - s * 0.15, cy - s * 0.37, cx + s * ex + s * 0.15, cy - s * 0.03), fill=(20, 170, 60, 255))
    elif hero == 1 and WAND:  # a fairy wand: a five-pointed star on a stick, tilted
        tip = (cx + s * 0.25, cy - s * 0.3)
        end = (cx - s * 0.62, cy + s * 0.8)
        for colour, w in ((INK + (255,), s * 0.36), (white, s * 0.2)):  # the stick, outlined like the star, round end
            d.line((end[0], end[1], tip[0], tip[1]), fill=colour, width=max(2, int(w)))
            d.ellipse((end[0] - w / 2, end[1] - w / 2, end[0] + w / 2, end[1] + w / 2), fill=colour)
        star = [(tip[0] + s * (0.82 if k % 2 == 0 else 0.36) * math.cos(math.radians(-90 + 36 * k)),
                 tip[1] + s * (0.82 if k % 2 == 0 else 0.36) * math.sin(math.radians(-90 + 36 * k))) for k in range(10)]
        d.polygon(star, fill=INK + (255,), outline=INK + (255,), width=max(2, int(s * 0.14)))
        d.polygon(star, fill=(255, 214, 10, 255))
        d.line(star + [star[0]], fill=INK + (255,), width=max(2, int(s * 0.1)), joint="curve")
    elif hero == 3 and WAND:  # a face of our own: two big round eyes with three lashes each, two buck teeth
        for ex in (-0.42, 0.42):
            x, y = cx + s * ex, cy - s * 0.22
            for k in (-1, 0, 1):  # lashes
                a = math.radians(-90 + k * 30)
                d.line((x + s * 0.38 * math.cos(a), y + s * 0.38 * math.sin(a),
                        x + s * 0.62 * math.cos(a), y + s * 0.62 * math.sin(a)), fill=INK + (255,), width=max(2, int(s * 0.09)))
            d.ellipse((x - s * 0.4, y - s * 0.4, x + s * 0.4, y + s * 0.4), fill=INK + (255,))
            d.ellipse((x - s * 0.33, y - s * 0.33, x + s * 0.33, y + s * 0.33), fill=white)
            d.ellipse((x - s * 0.17, y - s * 0.12, x + s * 0.17, y + s * 0.22), fill=(40, 140, 230, 255))
            d.ellipse((x - s * 0.08, y - s * 0.02, x + s * 0.08, y + s * 0.14), fill=INK + (255,))
        for tx in (-0.14, 0.14):
            d.rounded_rectangle((cx + s * tx - s * 0.13, cy + s * 0.38, cx + s * tx + s * 0.13, cy + s * 0.75),
                                radius=s * 0.04, fill=white, outline=INK + (255,), width=max(2, int(s * 0.06)))
    elif hero == 1:  # cap: a dome and a brim to one side
        d.pieslice((cx - s * 0.75, cy - s * 0.8, cx + s * 0.75, cy + s * 0.7), 180, 360, fill=white)
        d.rounded_rectangle((cx - s * 0.2, cy - s * 0.08, cx + s * 1.05, cy + s * 0.22), radius=s * 0.12, fill=white)
        d.rectangle((cx - s * 0.75, cy - s * 0.08, cx + s * 0.2, cy + s * 0.05), fill=white)
    elif hero == 2:  # atom: three orbits and a nucleus
        for a in (0, 60, 120):
            orbit = Image.new("L", (int(s * 2.4), int(s * 2.4)), 0)
            ImageDraw.Draw(orbit).ellipse((s * 0.1, s * 0.75, s * 2.3, s * 1.65), outline=255, width=max(2, int(s * 0.13)))
            orbit = orbit.rotate(a, resample=Image.BICUBIC)
            d.bitmap((cx - s * 1.2, cy - s * 1.2), orbit, fill=(255, 200, 40, 255))
        d.ellipse((cx - s * 0.2, cy - s * 0.2, cx + s * 0.2, cy + s * 0.2), fill=(255, 200, 40, 255))
    else:  # sponge: holes of a darker yellow
        hole = (196, 150, 0, 255)
        for hx, hy, hr in ((-0.45, -0.4, 0.22), (0.35, -0.5, 0.15), (0.1, 0.05, 0.27), (-0.5, 0.45, 0.16), (0.55, 0.4, 0.2)):
            d.ellipse((cx + s * hx - s * hr, cy + s * hy - s * hr, cx + s * hx + s * hr, cy + s * hy + s * hr), fill=hole)


def hud_layout(slots, r, colours=None, symbols=False, chevrons=True):
    """Draws the four heroes (Danny, Timmy, Jimmy, SpongeBob) at (column, row) honeycomb slots, centred."""
    im = blank()
    d = ImageDraw.Draw(im)
    xs = [col * 1.5 * r for col, _ in slots]
    ys = [row * math.sqrt(3) / 2 * r for _, row in slots]
    ox, oy = N / 2 - (min(xs) + max(xs)) / 2, N / 2 - (min(ys) + max(ys)) / 2
    colours = colours or [HEROES[3], HEROES[0], HEROES[2], HEROES[1]]
    for hero, ((x, y), colour, side) in enumerate(zip(zip(xs, ys), colours, ["left", "up", "down", "right"])):
        hud_hex(d, ox + x, oy + y, r, colour, side, chevrons)
        if symbols:
            hero_symbol(d, ox + x, oy + y, r, hero)
    return im


def fitted(im, margin=0.01):
    """The drawing scaled up until its visible part fills the canvas's width or height (less `margin` on each side),
    centred: taskbar icons are small, so no room is wasted."""
    box = im.getchannel("A").getbbox()
    art = im.crop(box)
    k = N * (1 - 2 * margin) / max(art.width, art.height)
    art = art.resize((round(art.width * k), round(art.height * k)), Image.LANCZOS)
    out = blank()
    out.alpha_composite(art, ((N - art.width) // 2, (N - art.height) // 2))
    return out


def plate(art, colour=(40, 14, 64), inset=0.06):
    """A rounded square in the launcher's dark purple behind `art` (fitted inside it): a full-size shape on the
    taskbar, as most program icons have."""
    out = blank()
    ImageDraw.Draw(out).rounded_rectangle((0, 0, N - 1, N - 1), radius=N * 0.2, fill=colour + (255,))
    inner = fitted(art, inset)
    out.alpha_composite(inner)
    return out


def symbols2(chevrons=True):
    global WAND
    WAND = True
    try:
        return hud_layout([(0, 1), (1, 0), (1, 2), (2, 1)], 158, HEROES2, symbols=True, chevrons=chevrons)
    finally:
        WAND = False


def hud_fit():
    """hud_symbols2 filling the icon's width."""
    return fitted(symbols2())


def hud_bare():
    """Without the chevrons, so the four hexagons get all the room."""
    return fitted(symbols2(chevrons=False))


def hud_plate():
    """hud_symbols2 on a dark purple rounded square."""
    return plate(symbols2())


def hud_bare_plate():
    """The hexagons without chevrons on the dark purple rounded square."""
    return plate(symbols2(chevrons=False), inset=0.04)


# Small sizes (the taskbar, the title bar): four hexagons of a 30 px icon are 10 px each, so these are one bold shape
# that fills the icon, the switcher's hexagon frame and the four heroes' colours where the D-pad points (Danny left,
# Timmy up, Jimmy down, SpongeBob right).
def hex_quarters(pointy=False, symbols=False):
    im = blank()
    d = ImageDraw.Draw(im)
    c = N / 2
    start = 30 if pointy else 0
    R = N / 2 * 0.99

    def ring(radius):
        return [(c + radius * math.cos(math.radians(start + 60 * j)), c + radius * math.sin(math.radians(start + 60 * j)))
                for j in range(6)]
    d.polygon(ring(R), fill=HUD_FRAME + (255,))
    inner = ring(R * 0.84)
    layer = Image.new("RGBA", (N, N))
    ld = ImageDraw.Draw(layer)
    far = N
    # The four quarters of an X through the centre: right SpongeBob, down Jimmy, left Danny, up Timmy.
    for k, colour in enumerate((HEROES2[3], HEROES2[2], HEROES2[0], HEROES2[1])):
        a0, a1 = math.radians(-45 + 90 * k), math.radians(45 + 90 * k)
        ld.polygon([(c, c), (c + far * math.cos(a0), c + far * math.sin(a0)), (c + far * math.cos(a1), c + far * math.sin(a1))],
                   fill=colour + (255,))
    # The game's lighter top half on each hexagon, over all four.
    gloss = Image.new("RGBA", (N, N))
    ImageDraw.Draw(gloss).rectangle((0, 0, N, c), fill=(255, 255, 255, 60))
    layer.alpha_composite(gloss)
    mask = Image.new("L", (N, N), 0)
    ImageDraw.Draw(mask).polygon(inner, fill=255)
    layer.putalpha(Image.fromarray((np.asarray(layer.getchannel("A")) * (np.asarray(mask) / 255)).astype(np.uint8)))
    im.alpha_composite(layer)
    w = round(N * 0.035)  # the frame's dark between the quarters, ending inside the frame (the edge is 0.9 R away at 45°)
    for a in (45, 135):
        dx, dy = 0.86 * R * math.cos(math.radians(a)), 0.86 * R * math.sin(math.radians(a))
        d.line((c - dx, c - dy, c + dx, c + dy), fill=HUD_FRAME + (255,), width=w)
    if symbols:
        r = R * 0.5
        for hero, a in ((0, 180), (1, 270), (2, 90), (3, 0)):
            hero_symbol(d, c + R * 0.46 * math.cos(math.radians(a)), c + R * 0.46 * math.sin(math.radians(a)), r * 0.62, hero)
    return im


def hex4():
    """One flat-topped hexagon (as the switcher's) in the four heroes' colours."""
    return hex_quarters()


def hex4_pointy():
    """The same, pointy-topped: taller than wide."""
    return hex_quarters(pointy=True)


def hex4_symbols():
    """hex4 with each hero's symbol in their quarter (for 48 px and up)."""
    global WAND
    WAND = True
    try:
        return hex_quarters(symbols=True)
    finally:
        WAND = False


def hud_diamond2():
    """The diamond with pink and red apart (HEROES2)."""
    return hud_layout([(0, 1), (1, 0), (1, 2), (2, 1)], 158, HEROES2)


WAND = False


def hud_symbols():
    """The diamond with HEROES2 and a symbol per hero."""
    return hud_layout([(0, 1), (1, 0), (1, 2), (2, 1)], 158, HEROES2, symbols=True)


def hud_symbols2():
    """As hud_symbols, with Timmy's fairy wand and SpongeBob's spatula instead of the cap and the holes."""
    global WAND
    WAND = True
    try:
        return hud_layout([(0, 1), (1, 0), (1, 2), (2, 1)], 158, HEROES2, symbols=True)
    finally:
        WAND = False


def hud_strip():
    """The switcher as the HUD lays it out: a zig-zag row, Danny low, Timmy high, Jimmy low, SpongeBob high."""
    return hud_layout([(0, 1), (1, 0), (2, 1), (3, 0)], 128)


def hud_diamond():
    """The same four in a diamond: Danny left, Timmy above Jimmy in the middle, SpongeBob right."""
    return hud_layout([(0, 1), (1, 0), (1, 2), (2, 1)], 158)


CONCEPTS = {"hud_symbols2": hud_symbols2, "hud_fit": hud_fit, "hud_bare": hud_bare, "hud_plate": hud_plate,
            "hud_bare_plate": hud_bare_plate, "hex4": hex4, "hex4_pointy": hex4_pointy, "hex4_symbols": hex4_symbols,
            "hud_diamond2": hud_diamond2, "hud_symbols": hud_symbols, "hud_strip": hud_strip, "hud_diamond": hud_diamond,
            "swirl": swirl, "pinwheel": pinwheel, "quarters": quarters, "switcher": switcher,
            "swoosh": swoosh, "rmark": rmark, "ring": ring}
SIZES = (256, 64, 48, 32, 24, 16)


def reduced(im, size):
    return im.resize((size, size), Image.LANCZOS)


def sheet(out, names=None):
    rows = [(name, fn()) for name, fn in CONCEPTS.items() if names is None or name in names]
    row_h = 300
    w = 1700
    img = Image.new("RGB", (w, row_h * len(rows)), (255, 255, 255))
    d = ImageDraw.Draw(img)
    for i, (name, im) in enumerate(rows):
        y = i * row_h
        d.text((10, y + 8), name, fill=(0, 0, 0))
        img.paste(reduced(im, 256), (10, y + 28), reduced(im, 256))
        x = 290
        for bg in ((243, 243, 243), (32, 32, 32)):
            strip = Image.new("RGB", (330, 110), bg)
            sx = 10
            for s in SIZES[1:]:
                icon = reduced(im, s)
                strip.paste(icon, (sx, (110 - s) // 2), icon)
                sx += s + 14
            img.paste(strip, (x, y + 40 + (0 if bg[0] > 100 else 130)))
        x = 650
        for s in (32, 16):
            for bg in ((243, 243, 243), (32, 32, 32)):
                tile = Image.new("RGB", (s, s), bg)
                icon = reduced(im, s)
                tile.paste(icon, (0, 0), icon)
                big = tile.resize((s * 4, s * 4), Image.NEAREST)
                img.paste(big, (x, y + 40 if bg[0] > 100 else y + 40 + s * 4 + 10))
            x += s * 4 + 30
        # in a mock taskbar with the other icons a user would have there (plain squares as stand-ins)
        bar = Image.new("RGB", (560, 60), (32, 32, 32))
        bd = ImageDraw.Draw(bar)
        for k in range(6):
            bx = 20 + k * 90
            if k == 3:
                icon = reduced(im, 32)
                bar.paste(icon, (bx, 14), icon)
                bd.line((bx + 4, 56, bx + 28, 56), fill=(120, 170, 255), width=3)
            else:
                bd.rounded_rectangle((bx + 2, 16, bx + 30, 44), radius=6, fill=(70 + k * 20, 90, 120 - k * 10))
        img.paste(bar, (1060, y + 120))
    img.save(out / "concepts.png")


# ReUnite's icon: hex4 where it is small (the taskbar, the title bar, Alt+Tab: 16-40 px, with the sizes 125 % and 150 %
# displays ask for), hex4_symbols where there is room for the heroes' symbols (48 px and up: Explorer, the desktop).
ICON_SMALL, ICON_LARGE, ICON_SPLIT = "hex4", "hex4_symbols", 48
ICON_SIZES = (16, 20, 24, 30, 32, 40, 48, 64, 128, 256)


def write_set(out):
    """reunite.ico (every size from the drawing meant for it) and reunite_256.png."""
    small, large = CONCEPTS[ICON_SMALL](), CONCEPTS[ICON_LARGE]()
    images = [reduced(small if s < ICON_SPLIT else large, s) for s in ICON_SIZES]
    images[-1].save(out / "reunite.ico", sizes=[(s, s) for s in ICON_SIZES], append_images=images[:-1])
    images[-1].save(out / "reunite_256.png")
    for s, im in zip(ICON_SIZES, images):
        im.save(out / f"set_{s}.png")


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    if len(sys.argv) > 2 and "," in sys.argv[2]:
        sheet(out, sys.argv[2].split(","))
    elif len(sys.argv) > 2 and sys.argv[2] == "set":
        write_set(out)
    elif len(sys.argv) > 2:
        im = CONCEPTS[sys.argv[2]]()
        for s in SIZES:
            reduced(im, s).save(out / f"{sys.argv[2]}_{s}.png")
        im.save(out / "reunite.ico", sizes=[(s, s) for s in (16, 24, 32, 48, 64, 128, 256)])
    else:
        sheet(out)
    print("written to", out)


if __name__ == "__main__":
    main()
