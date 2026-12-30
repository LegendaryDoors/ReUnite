"""xui_render.py <globs image> <file in /DATA.ISO> ... <out.png> [--size 1920x1080] [--at <element id>=<frame|named
frame>] [--focus <button id>] [--hide <id>] [--text <id>=<text, \\n a line break>] [--grid]: Globs of Doom's XUI scenes
drawn from the disc (tools/launcher/xui.py's reader) as the game lays them out on a 16:9 screen: the 910x586 canvas
scaled to the width, its middle 512 units shown. Each element's timelines are taken at their "Stop" frame (or --at),
buttons drawn through the skin's visuals (SKIN.TRB) at their Normal or, for --focus, FocusLoop frame; --hide and --text
do what a page's set-up does (CONTROL SETTINGS: --hide WiiControlSettingsMenu, its labels from the string table). The
game's art: write the output outside the repository (build\\). Run with `uv run --with pillow --with numpy python -I`.
Also the mockup's drawing module (launcher_mockup.py).

What it draws: figures (their Bezier paths, solid or radial fills; strokes are not drawn: the game shows none),
images (the scene's own `ttex` textures), texts (FONTS.TRB's fonts laid out as the game's Font_MeasureLine and
Font_DrawText do: layout()). Each element: position, then scale and rotation about its pivot, opacity and Show
inherited.
"""
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools" / "launcher"))
import ttl  # noqa: E402
import xui  # noqa: E402

CANVAS_W, CANVAS_H, SHOWN_H = 910.0, 586.0, 512.0


# ---- 2D affine transforms: (a, b, c, d, e, f) mapping (x, y) to (a x + b y + c, d x + e y + f) ----

def mul(m, n):
    a, b, c, d, e, f = m
    p, q, r, s, t, u = n
    return (a * p + b * s, a * q + b * t, a * r + b * u + c, d * p + e * s, d * q + e * t, d * r + e * u + f)


def apply(m, x, y):
    return m[0] * x + m[1] * y + m[2], m[3] * x + m[4] * y + m[5]


def local(props):
    """An element's transform into its parent: translate(Position) translate(Pivot) rotate scale translate(-Pivot)."""
    px, py = props.get("Position", (0.0, 0.0, 0.0))[:2]
    vx, vy = props.get("Pivot", (0.0, 0.0, 0.0))[:2]
    sx, sy = props.get("Scale", (1.0, 1.0, 1.0))[:2]
    qx, qy, qz, qw = props.get("Rotation", (0.0, 0.0, 0.0, 1.0))
    ang = 2.0 * math.atan2(qz, qw) if (qz or qw) else 0.0  # about z only (2D)
    co, si = math.cos(ang), math.sin(ang)
    m = (1.0, 0.0, px + vx, 0.0, 1.0, py + vy)
    m = mul(m, (co, -si, 0.0, si, co, 0.0))
    m = mul(m, (sx, 0.0, 0.0, 0.0, sy, 0.0))
    return mul(m, (1.0, 0.0, -vx, 0.0, 1.0, -vy))


# ---- timelines ----

def frames_of(e):
    return {name: frame for name, frame, _, _ in e.frames}


def sample(keys, slot, frame):
    """A property's value at a frame: the keyframes' values, linear between them (the game's eases ignored)."""
    if frame <= keys[0][0]:
        return keys[0][5][slot]
    for k0, k1 in zip(keys, keys[1:]):
        if k0[0] <= frame <= k1[0]:
            a, b = k0[5][slot], k1[5][slot]
            if k0[1] == 1 or not isinstance(a, (float, tuple)) or k1[0] == k0[0]:  # 1: held to the next key
                return a if frame < k1[0] else b
            t = (frame - k0[0]) / (k1[0] - k0[0])
            if isinstance(a, float):
                return a + (b - a) * t
            return tuple(x + (y - x) * t for x, y in zip(a, b))
    return keys[-1][5][slot]


def apply_timelines(root, at=None):
    """Every element's timelines evaluated (each owner at --at's frame, else its "Stop" frame, else its last key):
    {id(element): {property: value}} overriding the element's own."""
    at = at or {}
    over = {}
    for owner in root.walk():
        if not owner.timelines:
            continue
        want = at.get(owner.id)
        names = frames_of(owner)
        if isinstance(want, str):
            frame = names.get(want, 0)
        elif want is not None:
            frame = want
        else:
            frame = names.get("Stop", max((k[0] for _, _, keys in owner.timelines for k in keys), default=0))
        for target, props, keys in owner.timelines:
            for i, (name, _, slot) in enumerate(props):
                if "." in name or slot is not None:
                    continue  # compound (fill colour) animation: not needed for the still pictures
                over.setdefault(id(target), {})[name] = sample(keys, i, frame)
    return over


# ---- text layout (the game's Font_MeasureLine 0x2558C0, Font_DrawText 0x254C50) ----

SPACES = " \t\n\v\f\r"  # the C library's isspace (FUN_00298330: its ctype table's bit 8)


def advance(font, c):
    """A character's advance: before + width + after of its glyph (0 without one) + the font's spacing."""
    g = font.glyph(ord(c))
    return (g[4] + g[2] + g[5] if g else 0) + font.hspace


def line_height(font, s, adjust=0):
    """The first character with a glyph: its height + the font's vertical spacing + LineSpacingAdjust (the game's
    texts pass 1 for "from the first glyph"); else the font's line height."""
    for c in s:
        g = font.glyph(ord(c))
        if g:
            return g[3] + font.vspace + adjust
    return font.base + font.vspace + adjust


def layout(font, s, width, wrap, adjust=0):
    """The lines a text box shows, as Font_MeasureLine cuts them: [(characters, measured width)] and the line height.
    '\\r' is skipped, '\\n' ends a line. Without wrapping a line stops before the character that passes the width
    and the rest up to the next '\\n' is dropped. With wrapping a line may end before a space (the break test
    0x255DB0: the next character is a space); past the width it ends at the last such place (its width up to there,
    the spaces after it skipped) or, with none, before the character that passed it (its width then 0, as the game
    measures it)."""
    lines, i, n = [], 0, len(s)
    while True:
        start, cur, brk, brk_w, j = i, 0.0, None, 0.0, i
        over = ended = False
        while j < n:
            c = s[j]
            if c == "\r":
                j += 1
                continue
            if c == "\n":
                j += 1
                ended = True
                brk, brk_w = j, cur
                break
            a = advance(font, c)
            if wrap:
                cur += a
                if cur > width:
                    over = True
                    break
                if j + 1 < n and s[j + 1] in SPACES:
                    brk, brk_w = j + 1, cur
            else:
                if cur + a > width:
                    over = True
                    break
                cur += a
            j += 1
        if not wrap:
            text_end, lw = j, cur
            if not ended:
                while j < n and s[j] != "\n":
                    j += 1
                j = min(j + 1, n) if j < n else n
        elif j >= n and not ended:
            text_end, lw = n, cur
        elif ended:
            text_end, lw = j, brk_w
        elif brk is not None:
            text_end, lw, j = brk, brk_w, brk
        else:
            text_end, lw = j, 0.0
        if wrap and over:
            if text_end == start:
                j = start + 1  # nothing fits: the character is passed over
            else:
                while j < n and s[j] in SPACES and s[j] != "\n":
                    j += 1
        lines.append(("".join(c for c in s[start:text_end] if c not in "\r\n"), lw))
        i = j
        if i >= n:
            break
    return lines, line_height(font, s, adjust)


# ---- drawing ----

class Painter:
    """Draws scenes onto an RGBA image of `size` (16:9), canvas units scaled to its width."""

    def __init__(self, disc, size, supersample=4):
        self.disc, self.size, self.k = disc, size, supersample
        self.unit = size[0] / CANVAS_W
        self.base = (self.unit, 0.0, 0.0, 0.0, self.unit, -(CANVAS_H - SHOWN_H) / 2 * self.unit)
        self.fonts = {f.name.lower(): f for f in ttl.fonts(disc.read("/DATA/GUI/FONTS.TRB")).values()}
        self.atlases = {}
        self.skin = xui.scene_of(disc.read("/DATA/GUI/SKIN.TRB"))
        self.visuals = {v.id: v for v in self.skin.root.walk() if v.cls == "XuiVisual"}
        self.textures = {}

    # -- figures --
    def figure(self, img, e, props, m, opacity):
        path = props.get("Points")
        fill = props.get("Fill", {})
        if path is None or not path.points or fill.get("FillType", 1) == 0:
            return
        sx = props.get("Width", path.width) / path.width if path.width else 1.0
        sy = props.get("Height", path.height) / path.height if path.height else 1.0
        pts = [apply(m, x * sx, y * sy) for x, y in path.polygon(24, props.get("Closed", True))]
        self.fill_polygon(img, pts, fill, opacity, m, (path.width * sx, path.height * sy))

    def fill_polygon(self, img, pts, fill, opacity, m, box):
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        x0, y0 = max(int(math.floor(min(xs))) - 1, 0), max(int(math.floor(min(ys))) - 1, 0)
        x1, y1 = min(int(math.ceil(max(xs))) + 1, img.width), min(int(math.ceil(max(ys))) + 1, img.height)
        if x1 <= x0 or y1 <= y0:
            return
        k = self.k
        mask = Image.new("L", ((x1 - x0) * k, (y1 - y0) * k))
        ImageDraw.Draw(mask).polygon([((x - x0) * k, (y - y0) * k) for x, y in pts], fill=255)
        mask = mask.resize((x1 - x0, y1 - y0), Image.BOX)
        a = np.asarray(mask, np.float32) / 255.0
        kind = fill.get("FillType", 1)
        grad = fill.get("Gradient")
        if kind in (2, 3) and grad and grad.get("StopColor"):
            rgba = self.gradient(kind, grad, (x0, y0, x1, y1), m, box)
        else:
            r, g, b, al = fill.get("FillColor", (255, 255, 255, 255))
            rgba = np.empty((y1 - y0, x1 - x0, 4), np.float32)
            rgba[...] = (r, g, b, al)
        rgba[..., 3] *= a * opacity
        layer = Image.fromarray(rgba.clip(0, 255).astype(np.uint8), "RGBA")
        img.alpha_composite(layer, (x0, y0))

    def gradient(self, kind, grad, rect, m, box):
        """A radial (3) or linear (2) gradient over the figure's box, its stops' colours at their positions."""
        x0, y0, x1, y1 = rect
        cols = np.array([c for c in grad["StopColor"]], np.float32)
        pos = np.array(grad.get("StopPos", list(np.linspace(0, 1, len(cols)))), np.float32)
        yy, xx = np.mgrid[y0:y1, x0:x1].astype(np.float32) + 0.5
        cx, cy = apply(m, box[0] / 2, box[1] / 2)
        rx = max(abs(m[0]) * box[0] / 2, 1.0)
        ry = max(abs(m[4]) * box[1] / 2, 1.0)
        if kind == 3:
            t = np.sqrt(((xx - cx) / rx) ** 2 + ((yy - cy) / ry) ** 2)
        else:
            t = (xx - (cx - rx)) / (2 * rx)
        t = np.clip(t, pos[0], pos[-1])
        out = np.empty(t.shape + (4,), np.float32)
        for ch in range(4):
            out[..., ch] = np.interp(t, pos, cols[:, ch])
        return out

    # -- images --
    def texture(self, scene_file, name):
        key = (scene_file, name.lower())
        if key not in self.textures:
            found = None
            for t in ttl.ttl(self.disc.read(scene_file)):
                if t.fmt and t.name.lower() in (name.lower(), name.lower().rsplit("\\", 1)[-1],
                                                name.lower().rsplit("/", 1)[-1]):
                    found = Image.frombytes("RGBA", (t.w, t.h), ttl.decode(t))
            self.textures[key] = found
        return self.textures[key]

    def image(self, img, props, m, opacity, scene_file):
        tex = self.texture(scene_file, props.get("ImagePath", ""))
        if tex is None:
            return
        w, h = props.get("Width", tex.width), props.get("Height", tex.height)
        self.blit(img, tex, m, w, h, opacity)

    def blit(self, img, tex, m, w, h, opacity):
        """A picture stretched over the element's box (0, 0)-(w, h) through m (axis-aligned: no rotation drawn)."""
        (ax, ay), (bx, by) = apply(m, 0, 0), apply(m, w, h)
        x0, x1, y0, y1 = min(ax, bx), max(ax, bx), min(ay, by), max(ay, by)
        tw, th = max(1, round(x1 - x0)), max(1, round(y1 - y0))
        pic = tex.resize((tw, th), Image.BICUBIC)
        if opacity < 1.0:
            a = np.asarray(pic, np.float32)
            a[..., 3] *= opacity
            pic = Image.fromarray(a.astype(np.uint8), "RGBA")
        img.alpha_composite(pic, (round(x0), round(y0)))

    # -- texts --
    def atlas(self, font):
        if font.name not in self.atlases:
            w, h, rgba = font.atlas
            self.atlases[font.name] = Image.frombytes("RGBA", (w, h), rgba)
        return self.atlases[font.name]

    def font(self, name):
        """A text's font as the game finds it (its loader 0x2D6160: '-' and ' ' made '_', then the registry; the
        default font, Realpolitik_Condensed, when there is none)."""
        key = name.replace("-", "_").replace(" ", "_").lower()
        return self.fonts.get(key) or self.fonts.get("realpolitik_condensed")

    def text(self, img, props, m, opacity, text=None):
        """A text as the game draws it (XuiText 0x2D55A0, XuiTextPresenter 0x2D6550 -> Font_DrawText 0x254C50): the
        font at its own size (PointSize is not used: the element's scale sizes it), TextStyle 0x100 left / 0x400
        centred / 0x200 right, 0x10 no wrapping, 0x1000 the lines' block centred in the box's height, 0x1 the drop
        shadow one unit down and right; layout()'s lines one line height apart, from the box's top."""
        s = props.get("Text", "") if text is None else text
        font = self.font(props.get("Font", ""))
        if not s or font is None:
            return
        style = props.get("TextStyle", 0)
        align = 0 if style & 0x100 else 1 if style & 0x400 else 2 if style & 0x200 else 0
        w, h = props.get("Width", 0.0), props.get("Height", 0.0)
        lines, lh = layout(font, s, w, not style & 0x10, props.get("LineSpacingAdjust", 0))
        y0 = (h - len(lines) * lh) / 2 if style & 0x1000 and len(lines) * lh < h else 0.0
        colours = [(props.get("TextColor", (255, 255, 255, 255)), 0.0)]
        if style & 1:
            colours.insert(0, (props.get("DropShadowColor", (0, 0, 0, 255)), 1.0))
        for k, (line, lw) in enumerate(lines):
            if k and k * lh > h:
                break
            x = (w - lw) / 2 if align == 1 else w - lw if align == 2 else 0.0
            for colour, d in colours:
                self.glyphs(img, font, line, mul(m, (1, 0, x + d, 0, 1, y0 + k * lh + d)), colour, opacity)

    def glyphs(self, img, font, s, m, colour, opacity):
        """One line: each glyph's cell at the line's top + its y offset, tinted; advance() apart."""
        atlas = self.atlas(font)
        x = 0.0
        for c in s:
            g = font.glyph(ord(c))
            if g is not None and g[2] and g[3]:
                gx, gy, gw, gh, before, after, yoff = g
                cell = atlas.crop((gx, gy, gx + gw, gy + gh))
                a = np.asarray(cell, np.float32)
                a[..., :3] = a[..., :3] * np.array(colour[:3], np.float32) / 255.0
                a[..., 3] *= colour[3] / 255.0 * opacity
                self.blit(img, Image.fromarray(a.clip(0, 255).astype(np.uint8), "RGBA"),
                          mul(m, (1, 0, x + before, 0, 1, yoff)), gw, gh, 1.0)
            x += advance(font, c)

    # -- the tree --
    def draw(self, img, e, m, opacity, over, scene_file, focus=None, text=None):
        props = dict(e.props)
        props.update(over.get(id(e), {}))
        if not props.get("Show", True):
            return
        opacity *= props.get("Opacity", 1.0)
        if opacity <= 0.0:
            return
        m = mul(m, local(props))
        if e.cls == "XuiFigure":
            self.figure(img, e, props, m, opacity)
        elif e.cls == "XuiImage":
            self.image(img, props, m, opacity, scene_file)
        elif e.cls == "XuiText":
            self.text(img, props, m, opacity)
        elif e.cls == "XuiTextPresenter":
            self.text(img, props, m, opacity, text)
        elif e.cls in ("XuiButton", "XuiLabel") and props.get("Visual") in self.visuals:
            self.control(img, props, m, opacity, focus == e.id)
            return
        for c in e.children:
            self.draw(img, c, m, opacity, over, scene_file, focus, text)

    def control(self, img, props, m, opacity, focused):
        """A button through its skin visual at Normal or FocusLoop, at the visual's own size from the button's corner
        (as the game shows them: the text's middle where the visual puts it, not squeezed to the button), its Text in
        the visual's text presenters."""
        v = self.visuals[props["Visual"]]
        frame = frames_of(v).get("FocusLoop" if focused else "Normal", 0)
        over = apply_timelines(v, {v.id: frame})
        for c in v.children:
            self.draw(img, c, m, opacity, over, "/DATA/GUI/SKIN.TRB", None, props.get("Text", ""))

    def scene(self, img, path, at=None, focus=None, hide=(), texts=None):
        """A whole scene; `hide`: element ids the game hides at set-up, `texts`: {id: text} the game sets (every
        element of that id)."""
        s = xui.scene_of(self.disc.read(path))
        for e in s.root.walk():
            if e.id in hide:
                e.props["Show"] = False
            if texts and e.id in texts:
                e.props["Text"] = texts[e.id]
        self.draw(img, s.root, self.base, 1.0, apply_timelines(s.root, at), path, focus)
        return s


def main():
    args = sys.argv[1:]
    size, at, focus, grid, hide, texts = (1920, 1080), {}, None, False, set(), {}
    flags = ("--size", "--at", "--focus", "--grid", "--hide", "--text")
    while any(f in args for f in flags):
        for flag in flags:
            if flag in args:
                i = args.index(flag)
                if flag == "--grid":
                    grid = True
                    del args[i]
                    continue
                v = args[i + 1]
                del args[i:i + 2]
                if flag == "--size":
                    size = tuple(int(x) for x in v.lower().split("x"))
                elif flag == "--at":
                    k, _, f = v.partition("=")
                    at[k] = int(f) if f.lstrip("-").isdigit() else f
                elif flag == "--hide":
                    hide.add(v)
                elif flag == "--text":
                    k, _, t = v.partition("=")
                    texts[k] = t.replace("\\n", "\r\n")
                else:
                    focus = v
    disc = ttl.Disc(args[0])
    p = Painter(disc, size)
    img = Image.new("RGBA", size, (40, 40, 48, 255))
    for path in args[1:-1]:
        p.scene(img, path, at, focus, hide, texts)
    if grid:
        d = ImageDraw.Draw(img)
        for gx in range(0, int(CANVAS_W) + 1, 50):
            x = gx * p.unit
            d.line((x, 0, x, size[1]), fill=(255, 255, 255, 40))
    img.convert("RGB").save(args[-1])
    print(f"-> {args[-1]}")


if __name__ == "__main__":
    main()
