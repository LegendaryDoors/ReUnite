"""launcher_mockup.py <globs image> <out dir> [rows]: mockups (1920x1080) of SpongeBob SquarePants featuring Nicktoons:
Globs of Doom's launcher pages in the game's own menu style, drawn from the disc: its XUI scenes (tools/launcher/xui.py,
games/globs/tools/xui_render.py: the goo splat, the title splat, the chosen row's olive pill, the audio page's value
capsule and arrows, the main menu's backdrop and heroes), its fonts (Boogers_BB, Realpolitik_Condensed: placed as the
game places its texts, xui_render.layout()) and its logo. Write the output outside the repository (it is the game's
art), e.g. build\\launcher_mock\\globs. Run with `uv run --with pillow --with numpy python -I`.

Pages: g1_play.png (the main menu's look: its heroes at the left, the logo over them), g2_controls.png,
g3_picture.png, g_pages.png (the three on one sheet). With "rows" after the out dir: g1_play_rows.png,
g2_controls_rows.png, g3_picture_rows.png, each page with every row chosen in turn. Each picture is checked: whatever
a page draws on its panel (texts with their shadows, keys, capsules, arrows, the pill) must stay MARGIN pixels inside
the panel's orange and off the title's splat, the title inside its splat; the result in check_pages.txt /
check_rows.txt, the pixels outside in red in <page>_check.png. One folder per round of review
(build\\launcher_mock\\globs\\round<n>), so each round's pictures stay as they were shown.
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import xui_render as xr  # noqa: E402

xui, ttl = xr.xui, xr.ttl

W, H = 1920, 1080
iso, out = sys.argv[1], Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
disc = ttl.Disc(iso)
P = xr.Painter(disc, (W, H))


def scene(name):
    return xui.scene_of(disc.read(f"/DATA/GUI/{name}.TRB"))


START, AUDIO, OPTIONS = scene("FG_START_MENU"), scene("FG_AUDIO_SETTINGS_MENU"), scene("FG_OPTIONS_MENU_PS2")
BACKGROUND = scene("BG_MAIN_MENU_INVADERS")
SKIN = P.skin


# ---- the check: what a page draws on its panel must stay inside it ----
#
# The panel's orange (SplatTop) shrunk by MARGIN pixels, and the title's olive splat by the same, are the places a
# page's content may cover; every piece drawn on them (a text with its shadow, a key, a capsule, an arrow, the pill)
# is drawn on a layer of its own and its pixels outside are counted at save(): the page's report, and a *_check.png
# with them in red when there are any.

MARGIN = 6
PAGE = {"areas": {}, "content": []}


def area(name, layer):
    """A place content may cover: the layer's opaque part shrunk by MARGIN."""
    a = layer.getchannel("A").point(lambda v: 255 if v >= 128 else 0)
    PAGE["areas"][name] = np.asarray(a.filter(ImageFilter.MinFilter(2 * MARGIN + 1))) > 0


def on(img, where, label, draw):
    """draw(layer) on a layer of its own, composited onto img, its pixels kept for the check against area `where`."""
    layer = Image.new("RGBA", img.size)
    draw(layer)
    PAGE["content"].append((where, label, np.asarray(layer.getchannel("A")) > 48))
    img.alpha_composite(layer)


def check(img, name):
    """Every content's pixels outside its area: [(label, count, box)]; writes <name>_check.png when there are any."""
    bad, overlay = [], None
    for where, label, ink in PAGE["content"]:
        out_px = ink & ~PAGE["areas"][where]
        n = int(out_px.sum())
        if n:
            ys, xs = np.nonzero(out_px)
            bad.append((label, n, (int(xs.min()), int(ys.min()), int(xs.max()), int(ys.max()))))
            overlay = out_px if overlay is None else overlay | out_px
    if overlay is not None:
        a = np.asarray(img.convert("RGB")).copy()
        a[overlay] = (255, 0, 0)
        Image.fromarray(a).save(out / name.replace(".png", "_check.png"))
    PAGE["areas"], PAGE["content"] = {}, []
    return bad


def box(img, scene_file, e, rect, at=None):
    """An element's children drawn with its box (0, 0)-(Width, Height) mapped onto rect (pixels), its own position
    and scale ignored; timelines it owns at `at` (a frame or named frame), else their Stop frame."""
    x0, y0, x1, y1 = rect
    sx, sy = (x1 - x0) / e.props["Width"], (y1 - y0) / e.props["Height"]
    over = xr.apply_timelines(e, at)
    for c in e.children:
        P.draw(img, c, (sx, 0.0, x0, 0.0, sy, y0), 1.0, over, scene_file)


# ---- the game's fonts, placed as the game places its texts ----

BOOGERS, REAL = P.font("Boogers BB"), P.font("Realpolitik Condensed")
ORANGE, WHITE, SHADOW = (254, 207, 108, 255), (230, 230, 230, 255), (15, 15, 15, 255)  # the skin's TextGreen/TextWhite
# Screen pixels per font pixel (the game draws its fonts at their own size times the element's scale).
K_TITLE, K_LABEL, K_PROMPT, K_HINT = 2.05, 1.45, 1.7, 1.26


def text_width(font, s, k):
    return sum(xr.advance(font, c) for c in s) * k


def text(img, font, s, x, mid, k, colour, anchor="l", shadow=SHADOW):
    """One line, k screen pixels per font pixel, its glyph cells centred on mid (the game's vertical centring: a
    line is the first glyph's height + the font's spacing), its drop shadow one font pixel down and right (the
    game's, in the text's own units)."""
    w = text_width(font, s, k)
    x -= w / 2 if anchor == "c" else w if anchor == "r" else 0
    top = mid - xr.line_height(font, s) * k / 2
    if shadow:
        P.glyphs(img, font, s, (k, 0, x + k, 0, k, top + k), shadow, 1.0)
    P.glyphs(img, font, s, (k, 0, x, 0, k, top), colour, 1.0)
    return w


def paragraph(img, font, s, cx, top, width, k, colour):
    """Lines centred on cx, wrapped to `width` pixels as the game wraps (xui_render.layout()), from `top`; returns
    the bottom."""
    lines, lh = xr.layout(font, s, width / k, True)
    for i, (line, _) in enumerate(lines):
        on(img, "panel", f"hint line {i + 1}",
           lambda l, line=line, i=i: text(l, font, line, cx, top + (i + 0.5) * lh * k, k, colour, "c"))
    return top + len(lines) * lh * k


# ---- the game's pieces ----

SPLAT = AUDIO.root.find("SplatBG")            # the goo: shadow, yellow, orange-red, two drops (711.6 x 355.1)
TITLE = OPTIONS.root.find("SplatCursor5")     # the olive splat under a page's title (241.4 x 72.47)
PILL = SKIN.root.find("SplatCursor4")         # ButtonMenuLong's focus splat (267.3 x 66.07)
CAPSULE = AUDIO.root.find("BgSoundMode")      # a value's yellow-rimmed black capsule (281.6 x 36)
ARROW = P.visuals["ArrowRightOptions"]        # the value's arrows (56 x 56), the left one mirrored


def backdrop(heroes):
    """The menus' background (BG_MAIN_MENU_INVADERS' BGImage: eight tiles over the 16:9 canvas, without the scene's
    placeholder prompts); with `heroes` the main menu's art without its menu (the glow, the flyers, the globs, the
    heroes: FG_START_MENU's BG_OBJ, FlyerAnimations, MG_OBJ, FG_OBJ)."""
    img = Image.new("RGBA", (W, H), (0, 0, 0, 255))
    P.draw(img, BACKGROUND.root.find("BGImage"), P.base, 1.0, {}, "/DATA/GUI/BG_MAIN_MENU_INVADERS.TRB")
    if heroes:
        over = xr.apply_timelines(START.root)
        for name in ("BG_OBJ", "FlyerAnimations", "MG_OBJ", "FG_OBJ"):
            P.draw(img, START.root.find(name), P.base, 1.0, over, "/DATA/GUI/FG_START_MENU.TRB")
    return img


def logo(img, x, y, width):
    """The title's logo (SPLASH_SCREEN's splash_logo_ENG_1-4, 2 x 2 tiles of 256) at the width the game shows it:
    0.75 of its height."""
    tiles = [P.texture("/DATA/GUI/SPLASH_SCREEN.TRB", f"splash_logo_eng_{i}.tga") for i in range(1, 5)]
    pic = Image.new("RGBA", (512, 512))
    for i, t in enumerate(tiles):
        pic.alpha_composite(t, ((i % 2) * 256, (i // 2) * 256))
    pic = pic.crop(pic.getchannel("A").getbbox())
    h = round(width * pic.height / (pic.width * 0.75))
    img.alpha_composite(pic.resize((round(width), h), Image.LANCZOS), (round(x), round(y)))
    return h


def panel(img, rect, title):
    """The goo splat over rect, the title on its olive splat across its top edge. The check's areas: "panel" (the
    orange, less the title splat's place), "title" (the olive splat)."""
    x0, y0, x1, y1 = rect
    box(img, "/DATA/GUI/FG_AUDIO_SETTINGS_MENU.TRB", SPLAT, rect, at=0)
    top = Image.new("RGBA", img.size)
    sx, sy = (x1 - x0) / SPLAT.props["Width"], (y1 - y0) / SPLAT.props["Height"]
    P.draw(top, SPLAT.find("SplatTop"), (sx, 0.0, x0, 0.0, sy, y0), 1.0, {}, "/DATA/GUI/FG_AUDIO_SETTINGS_MENU.TRB")
    w = max(text_width(BOOGERS, title, K_TITLE) + 150, 520)
    cx, ty = (x0 + x1) / 2, y0 - 62
    splat = Image.new("RGBA", img.size)
    box(splat, "/DATA/GUI/FG_OPTIONS_MENU_PS2.TRB", TITLE, (cx - w / 2, ty, cx + w / 2, ty + 150))
    img.alpha_composite(splat)
    area("title", splat)
    area("panel", top)
    covered = splat.getchannel("A").point(lambda v: 255 if v >= 128 else 0).filter(ImageFilter.MaxFilter(2 * MARGIN + 1))
    PAGE["areas"]["panel"] &= ~(np.asarray(covered) > 0)
    on(img, "title", f"title {title}", lambda l: text(l, BOOGERS, title, cx, ty + 70, K_TITLE, ORANGE, "c",
                                                       shadow=(15, 15, 15, 255)))


def pill(img, x0, x1, mid, h):
    """The chosen row's olive splat from x0 to x1, h tall, centred on mid."""
    box(img, "/DATA/GUI/SKIN.TRB", PILL, (x0, mid - h / 2, x1, mid + h / 2))


def arrow(img, cx, cy, size, left, focused):
    v = ARROW
    frame = xr.frames_of(v).get("FocusLoop" if focused else "Normal", 0)
    over = xr.apply_timelines(v, {v.id: frame})
    s = size / v.props.get("Width", 56.0)
    m = (-s if left else s, 0.0, cx + (size / 2 if left else -size / 2), 0.0, s, cy - size / 2)
    for c in v.children:
        P.draw(img, c, m, 1.0, over, "/DATA/GUI/SKIN.TRB")


CAPSULE_H = 50  # pixels (the capsule's 36 units)
K_VALUE = 0.75 * CAPSULE_H / CAPSULE.props["Height"]  # the audio page's value: the font at 0.75 on the capsule's scale


def chooser(img, x1, mid, value, focused, w):
    """A value as the game's audio page shows one: the left arrow, the capsule with the value centred in it as the
    game centres its texts, the right arrow (the arrows lit on the chosen row); ends at x1."""
    a = 64
    ax1 = x1 - a / 2
    cx1 = x1 - a - 6
    cx0 = cx1 - w
    ax0 = cx0 - 6 - a / 2
    h = CAPSULE_H
    on(img, "panel", f"capsule {value}",
       lambda l: box(l, "/DATA/GUI/FG_AUDIO_SETTINGS_MENU.TRB", CAPSULE, (cx0, mid - h / 2, cx1, mid + h / 2)))
    on(img, "panel", f"arrows {value}", lambda l: (arrow(l, ax0, mid, a, True, focused), arrow(l, ax1, mid, a, False, focused)))
    on(img, "panel", f"value {value}", lambda l: text(l, BOOGERS, value, (cx0 + cx1) / 2, mid, K_VALUE, (235, 235, 235, 255),
                                                     "c", shadow=(0, 0, 0, 255)))


# ---- keys (the launcher draws its own; as the other mockups') ----

KEY = 50
KEY_EDGE, KEY_FILL, KEY_LABEL = (26, 25, 25), (50, 50, 53), (222, 224, 230)


def keycap(dst, x, y, label):
    k, h = 4, KEY
    fnt = ImageFont.truetype("seguibl.ttf", round(h * 0.36 * k))
    icons = ("Enter", "<", ">", "^", "v", "Space", "Backspace", "LMB", "RMB")
    word = "" if label in icons else label.upper()
    w = max(h, (fnt.getlength(word) / k + h * 0.5) if word else h)
    im = Image.new("RGBA", (int(w * k), int(h * k)))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((0, 0, w * k - 1, h * k - 1), radius=0.3 * h * k, fill=KEY_EDGE + (255,))
    d.rounded_rectangle((0.08 * h * k, 0.06 * h * k, w * k - 0.08 * h * k, h * k - 0.1 * h * k), radius=0.24 * h * k,
                        fill=KEY_FILL + (255,))
    cx, cy, u = w * k / 2, h * k * 0.47, h * k / 54
    lab = KEY_LABEL + (255,)
    if label == "Enter":
        d.polygon([(cx + 10 * u, cy - 14 * u), (cx + 16 * u, cy - 14 * u), (cx + 16 * u, cy + 6 * u), (cx - 4 * u, cy + 6 * u),
                   (cx - 4 * u, cy + 13 * u), (cx - 17 * u, cy + 3 * u), (cx - 4 * u, cy - 7 * u), (cx - 4 * u, cy),
                   (cx + 10 * u, cy)], fill=lab)
    elif label in ("<", ">"):
        s = -1 if label == "<" else 1
        d.polygon([(cx - 8 * s * u, cy - 12 * u), (cx + 10 * s * u, cy), (cx - 8 * s * u, cy + 12 * u)], fill=lab)
    elif label in ("^", "v"):
        s = -1 if label == "^" else 1
        d.polygon([(cx - 12 * u, cy - 8 * s * u), (cx, cy + 10 * s * u), (cx + 12 * u, cy - 8 * s * u)], fill=lab)
    elif label == "Space":
        d.line([(cx - 15 * u, cy - 5 * u), (cx - 15 * u, cy + 7 * u), (cx + 15 * u, cy + 7 * u), (cx + 15 * u, cy - 5 * u)],
               fill=lab, width=round(5 * u), joint="curve")
    elif label == "Backspace":
        d.polygon([(cx - 17 * u, cy), (cx - 4 * u, cy - 11 * u), (cx - 4 * u, cy - 4 * u), (cx + 16 * u, cy - 4 * u),
                   (cx + 16 * u, cy + 4 * u), (cx - 4 * u, cy + 4 * u), (cx - 4 * u, cy + 11 * u)], fill=lab)
    elif label in ("LMB", "RMB"):
        d.rounded_rectangle((cx - 11 * u, cy - 17 * u, cx + 11 * u, cy + 17 * u), radius=11 * u, outline=lab, width=round(3 * u))
        d.line([(cx, cy - 16 * u), (cx, cy - 3 * u)], fill=lab, width=round(3 * u))
        d.line([(cx - 10 * u, cy - 3 * u), (cx + 10 * u, cy - 3 * u)], fill=lab, width=round(3 * u))
        side = -1 if label == "LMB" else 1
        d.pieslice((cx - 11 * u, cy - 17 * u, cx + 11 * u, cy + 11 * u), 270 if side < 0 else 180, 360 if side < 0 else 270, fill=lab)
    else:
        d.text((cx, cy), word, fill=lab, font=fnt, anchor="mm")
    key = im.resize((round(w), h), Image.LANCZOS)
    dst.alpha_composite(key, (int(x), int(y)))
    return key.width


SCRATCH = Image.new("RGBA", (400, 100))


def keys_width(keys):
    return sum(keycap(SCRATCH, 0, 0, k) + 8 for k in keys)


def prompts(img, items, x_right, y):
    """The game's prompts at the foot, right of the middle (its "△ BACK  ✕ CONFIRM"): the key, then the word in
    Realpolitik_Condensed, white with its shadow."""
    gap = 70
    widths = [keys_width(keys) + 6 + text_width(REAL, word, K_PROMPT) for keys, word in items]
    x = x_right - sum(widths) - gap * (len(items) - 1)
    for (keys, word), w in zip(items, widths):
        kx = x
        for k in keys:
            kx += keycap(img, kx, y, k) + 8
        text(img, REAL, word, kx + 6, y + KEY / 2, K_PROMPT, (240, 240, 240, 255))
        x += w + gap


def version(img):
    text(img, REAL, "ReUnite 0.2.0", W - 28, 36, 1.33, (250, 240, 220, 255), "r")


# ---- rows ----

def rows_in(img, x0, x1, y, rows, sel, step, value_w=None, pill_from=70):
    """Labels from x0 (orange; the chosen one white on the olive pill, which starts pill_from before them), values in
    choosers ending at x1; y is the first row's middle."""
    values = [v for _, v in rows if v is not None]
    w = value_w or (max(text_width(BOOGERS, v, K_VALUE) for v in values) + 110 if values else 0)
    for i, (label, value) in enumerate(rows):
        mid = y + i * step
        if i == sel:
            end = x1 + 12 if value is not None else x0 + text_width(BOOGERS, label, K_LABEL) + 110
            on(img, "panel", f"pill {label}",
               lambda l, end=end, mid=mid: pill(l, x0 - pill_from, end, mid + 2, min(step + 10, 92)))
        on(img, "panel", f"label {label}",
           lambda l, label=label, mid=mid, i=i: text(l, BOOGERS, label, x0, mid, K_LABEL, WHITE if i == sel else ORANGE))
        if value is not None:
            chooser(img, x1, mid, value, i == sel, w)
    return y + len(rows) * step


REPORT = []


def save(img, name):
    """The page, after the check (its result printed and kept for the report)."""
    bad = check(img, name)
    img.convert("RGB").save(out / name)
    line = f"{name}: " + ("everything inside its panel" if not bad else
                          "; ".join(f"{label} {n} px outside at {box}" for label, n, box in bad))
    REPORT.append(line)
    print("written", out / name, "-", line)
    return img


# ---- the pages ----

PLAY_ROWS = [("PLAY", None), ("RESOLUTION", "1080P"), ("FRAME RATE", "60"), ("WIDESCREEN", "OFF"),
             ("FULLSCREEN", "OFF"), ("BUTTONS", "AUTO"), ("LEVEL SELECT", "OFF"), ("CONTROLS", None), ("PICTURE", None),
             ("QUIT", None)]


def play_page(name="g1_play.png", sel=0):
    """The main menu's look: its heroes and globs at the left, the logo over them."""
    img = backdrop(heroes=True)
    logo(img, 70, 10, 470)
    x0, y0, x1, y1 = 870, 150, 1880, 990
    panel(img, (x0, y0, x1, y1), "REUNITE")
    rows_in(img, x0 + 160, x1 - 110, y0 + 130, PLAY_ROWS, sel, 59, pill_from=50)
    prompts(img, [(["Enter"], "PLAY"), (["<", ">"], "CHANGE"), (["Esc"], "QUIT")], W - 60, H - 78)
    version(img)
    return save(img, name)


ACTIONS = [("MOVE", ["W", "A", "S", "D"]), ("JUMP", ["Space"]), ("ATTACK", ["J", "LMB"]), ("INTERACT", ["E", "Backspace"]),
           ("GADGET ATTACK", ["K", "RMB"]), ("GADGET COMBO", ["Q"]), ("CHARACTER SWAP", ["^", "<", "v", ">"]),
           ("PAUSE", ["Esc", "Enter"])]


def controls_page(name="g2_controls.png", sel=1):
    img = backdrop(heroes=False)
    x0, y0, x1, y1 = 130, 190, 1800, 920
    panel(img, (x0, y0, x1, y1), "CONTROLS")
    y, step = y0 + 150, 100
    columns = [(x0 + 220, ACTIONS[:4]), (x0 + 880, ACTIONS[4:])]
    for c, (cx, acts) in enumerate(columns):
        keys_x = cx + max(text_width(BOOGERS, a, K_LABEL) for a, _ in acts) + 50
        end = keys_x + max(keys_width(keys) for _, keys in acts) + 24
        for j, (label, keys) in enumerate(acts):
            mid = y + j * step
            chosen = c * 4 + j == sel
            if chosen:
                on(img, "panel", f"pill {label}", lambda l, cx=cx, end=end, mid=mid: pill(l, cx - 70, end, mid + 2, 92))
            on(img, "panel", f"label {label}",
               lambda l, cx=cx, label=label, mid=mid, chosen=chosen: text(l, BOOGERS, label, cx, mid, K_LABEL,
                                                                          WHITE if chosen else ORANGE))

            def draw_keys(layer, keys=keys, mid=mid):
                kx = keys_x
                for k in keys:
                    kx += keycap(layer, kx, mid - KEY / 2, k) + 8
            on(img, "panel", f"keys {label}", draw_keys)
    paragraph(img, REAL, f"Press Enter, then the key or controller button you want for {ACTIONS[sel][0].title()}.",
              (x0 + x1) / 2, y + 3 * step + 58, x1 - x0 - 380, K_HINT, (250, 240, 220, 255))
    prompts(img, [(["Enter"], "REBIND"), (["Backspace"], "DEFAULT"), (["Esc"], "BACK")], W - 60, H - 78)
    version(img)
    return save(img, name)


PICTURE_ROWS = [("RENDERER", "DIRECTX 11"), ("TEXTURE FILTER", "16X"), ("SHARPENING", "OFF"), ("TV LOOK", "NONE"),
                ("BRIGHTNESS", "50"), ("FPS COUNTER", "OFF")]


def picture_page(name="g3_picture.png", sel=1):
    img = backdrop(heroes=False)
    x0, y0, x1, y1 = 330, 190, 1590, 920
    panel(img, (x0, y0, x1, y1), "PICTURE")
    y = rows_in(img, x0 + 180, x1 - 140, y0 + 135, PICTURE_ROWS, sel, 68, pill_from=60)
    paragraph(img, REAL, "Keeps floors and walls sharp when you see them at an angle. 16X looks best.",
              (x0 + x1) / 2, y - 20, x1 - x0 - 460, K_HINT, (250, 240, 220, 255))
    prompts(img, [(["<", ">"], "CHANGE"), (["Esc"], "BACK")], W - 60, H - 78)
    version(img)
    return save(img, name)


def every_row(name, page, count, crop):
    crops = []
    for sel in range(count):
        one = f"_{name[:-4]}_{sel}.png"
        img = page(one, sel=sel)
        crops.append(img.convert("RGB").crop(crop))
        (out / one).unlink()
    cols = 3
    w, h = crop[2] - crop[0], crop[3] - crop[1]
    sheet = Image.new("RGB", (cols * w, ((count + cols - 1) // cols) * h))
    for i, c in enumerate(crops):
        sheet.paste(c, ((i % cols) * w, (i // cols) * h))
    sheet.save(out / name)
    print("written", out / name)


if len(sys.argv) > 3 and sys.argv[3] == "rows":
    every_row("g1_play_rows.png", play_page, len(PLAY_ROWS), (860, 80, 1900, 1000))
    every_row("g2_controls_rows.png", controls_page, len(ACTIONS), (130, 280, 1790, 900))
    every_row("g3_picture_rows.png", picture_page, len(PICTURE_ROWS), (310, 300, 1610, 900))
    report = "check_rows.txt"
else:
    pages = [play_page(), controls_page(), picture_page()]
    sheet = Image.new("RGB", (W, H))
    for i, p in enumerate(pages):
        sheet.paste(p.convert("RGB").resize((W // 2, H // 2), Image.LANCZOS),
                    ((i % 2) * W // 2 + (W // 4 if i == 2 else 0), (i // 2) * H // 2))
    sheet.save(out / "g_pages.png")
    print("written", out / "g_pages.png")
    report = "check_pages.txt"
(out / report).write_text("\n".join(REPORT) + "\n", encoding="utf-8")
bad = [r for r in REPORT if "outside" in r]
print(f"check: {len(REPORT) - len(bad)} of {len(REPORT)} pictures with everything inside its panel ->", out / report)
