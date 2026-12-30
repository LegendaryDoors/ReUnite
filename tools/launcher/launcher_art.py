"""launcher_art.py <disc image> <out dir>: the launcher's art, built from the player's own Nicktoons Unite! disc.

The reference model of the launcher's disc art (ReUnite, GPL-3.0): the C++ decoder
is checked against it. Write its output only outside the repo (it is the game's art). Standard library only, run with
python -I. Everything comes from /DATA.ISO inside the disc image; nothing is compressed (no .NTA archive is read):
  /DATA/MATLIBS/GUI_FONTS.TTL      font atlases          /DATA/GUI/FONTS.TRB    glyph tables (what the game draws)
  /DATA/MATLIBS/GUI_HUD.TTL        HUD/menu atlases      /DATA/GUI/TEXSEC.TRB   named rectangles in those atlases
  /DATA/MATLIBS/GUI_PLASMA.TTL     the front end's purple /DATA/HUDDATA.TRB     the hint box's layout and colours
  /DATA/MATLIBS/GUI_*SS.TTL        dialog portraits      /DATA/MATLIBS/BKG_*.TTL 640x448 pictures (6 tiles each)
"""
import math
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import ttl  # noqa: E402

HUD = "/DATA/MATLIBS/GUI_HUD.TTL"


class Img:
    """RGBA8 canvas with straight alpha."""

    def __init__(self, w, h, px=None):
        self.w, self.h = w, h
        self.px = bytearray(px) if px is not None else bytearray(w * h * 4)

    def save(self, path):
        ttl.write_png(str(path), self.w, self.h, bytes(self.px))

    def get(self, x, y):
        o = 4 * (y * self.w + x)
        return self.px[o:o + 4]

    def sample(self, u, v):
        """Bilinear, clamped, premultiplied: (r, g, b, a) floats 0..1."""
        u, v = min(max(u - 0.5, 0.0), self.w - 1.0), min(max(v - 0.5, 0.0), self.h - 1.0)
        x0, y0 = int(u), int(v)
        x1, y1 = min(x0 + 1, self.w - 1), min(y0 + 1, self.h - 1)
        fx, fy = u - x0, v - y0
        acc = [0.0] * 4
        for x, y, wt in ((x0, y0, (1 - fx) * (1 - fy)), (x1, y0, fx * (1 - fy)), (x0, y1, (1 - fx) * fy),
                         (x1, y1, fx * fy)):
            o = 4 * (y * self.w + x)
            a = self.px[o + 3] / 255.0
            acc[0] += self.px[o] / 255.0 * a * wt
            acc[1] += self.px[o + 1] / 255.0 * a * wt
            acc[2] += self.px[o + 2] / 255.0 * a * wt
            acc[3] += a * wt
        return acc

    def over(self, x, y, r, g, b, a):
        """Composite premultiplied (r, g, b, a) 0..1 over the pixel."""
        if a <= 0.0 or not (0 <= x < self.w and 0 <= y < self.h):
            return
        o = 4 * (y * self.w + x)
        da = self.px[o + 3] / 255.0
        oa = a + da * (1 - a)
        if oa <= 0:
            return
        for c, s in enumerate((r, g, b)):
            d = self.px[o + c] / 255.0 * da
            self.px[o + c] = min(255, int(round((s + d * (1 - a)) / oa * 255)))
        self.px[o + 3] = min(255, int(round(oa * 255)))


def crop(src, x, y, w, h):
    return Img(w, h, ttl.crop(bytes(src.px), src.w, x, y, w, h))


def sprite(dst, tex, cx, cy, length, angle, scale, tint=(1.0, 1.0, 1.0, 1.0)):
    """Draw `tex` centred at (cx, cy) (destination pixels), its width stretched to `length` (or kept when None),
    rotated by `angle` (y-down screen: positive turns clockwise), everything times `scale`. GS modulate: tint 1.0 =
    the GS's 0x80."""
    sx = (length if length is not None else tex.w) / tex.w * scale
    sy = scale
    c, s = math.cos(angle), math.sin(angle)
    hw, hh = tex.w * sx / 2, tex.h * sy / 2
    xs = [cx + c * px - s * py for px in (-hw, hw) for py in (-hh, hh)]
    ys = [cy + s * px + c * py for px in (-hw, hw) for py in (-hh, hh)]
    for y in range(max(0, int(min(ys)) - 1), min(dst.h, int(max(ys)) + 2)):
        for x in range(max(0, int(min(xs)) - 1), min(dst.w, int(max(xs)) + 2)):
            dx, dy = x + 0.5 - cx, y + 0.5 - cy
            lx, ly = c * dx + s * dy, -s * dx + c * dy  # inverse rotation
            u, v = lx / sx + tex.w / 2, ly / sy + tex.h / 2
            if not (0 <= u < tex.w and 0 <= v < tex.h):
                continue
            r, g, b, a = tex.sample(u, v)
            dst.over(x, y, r * tint[0], g * tint[1], b * tint[2], a * tint[3])


def fill_quad(dst, pts, rgba, ss=4):
    """A convex quad (pts in order around it) in a flat premultiplied colour, ss x ss supersampled edges."""
    edges = [(pts[i], pts[(i + 1) % 4]) for i in range(4)]
    sign = 1 if sum((b[0] - a[0]) * (b[1] + a[1]) for a, b in edges) < 0 else -1

    def inside(px, py):
        return all(sign * ((b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0])) >= 0 for a, b in edges)
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    for y in range(max(0, int(min(ys))), min(dst.h, int(max(ys)) + 1)):
        for x in range(max(0, int(min(xs))), min(dst.w, int(max(xs)) + 1)):
            cov = sum(inside(x + (i + 0.5) / ss, y + (j + 0.5) / ss) for i in range(ss) for j in range(ss)) / ss / ss
            if cov:
                dst.over(x, y, rgba[0] * rgba[3] * cov, rgba[1] * rgba[3] * cov, rgba[2] * rgba[3] * cov,
                         rgba[3] * cov)


# ---- text ----

def text_lines(font, text, wrap):
    """Greedy word wrap with the game's advance (FUN_003C7000); returns the lines."""
    lines, line = [], ""
    for word in text.split(" "):
        cand = (line + " " + word) if line else word
        if line and sum(font.advance(ord(ch)) for ch in cand) > wrap:
            lines.append(line)
            line = word
        else:
            line = cand
    return lines + [line]


def draw_text(dst, font, atlas, text, x0, y0, scale, wrap=10 ** 6, centre=True):
    """The game's glyph placement: pen += before; the cell (w+1)x(h+1) at top = base - h +
    y offset; pen += w + after + the font's spacing. Line advance base + vertical spacing (approximation of
    FUN_003C6A18). Returns (width, height) in unscaled units."""
    lines = text_lines(font, text, wrap)
    lh = font.base + font.vspace
    width = max(sum(font.advance(ord(ch)) for ch in ln) for ln in lines)
    for i, ln in enumerate(lines):
        lw = sum(font.advance(ord(ch)) for ch in ln)
        pen = x0 + ((width - lw) / 2 if centre else 0)
        top = y0 + i * lh
        for ch in ln:
            g = font.glyph(ord(ch))
            if g is None:
                continue
            gx, gy, gw, gh, before, after, yoff = g
            cell = crop(atlas, gx, gy, min(gw + 1, atlas.w - gx), min(gh + 1, atlas.h - gy))
            px = pen + before
            py = top + font.base - gh + yoff + 10  # +10: keep the tallest cells (h 29, base 15) inside the box
            sprite(dst, cell, (px + cell.w / 2) * scale, (py + cell.h / 2) * scale, None, 0.0, scale)
            pen += font.advance(ord(ch))
    return width, len(lines) * lh + 10


# ---- pieces ----

def main():
    iso, out = sys.argv[1], Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    t0 = time.perf_counter()
    disc = ttl.Disc(iso)
    if "/SLUS_212.84" not in disc.outer:
        raise SystemExit("not Nicktoons Unite! NTSC-U (no /SLUS_212.84)")
    libs = {}

    def lib(path):
        if path not in libs:
            libs[path] = {t.name: t for t in ttl.ttl(disc.read(path))}
        return libs[path]

    def tex(path, name):
        t = lib(path)[name]
        return Img(t.w, t.h, ttl.decode(t))

    secs = ttl.texsec(disc.read("/DATA/GUI/TEXSEC.TRB"))
    atlas_cache = {}

    def section(name):
        tname, x, y, w, h = secs[name]
        if tname not in atlas_cache:
            atlas_cache[tname] = tex(HUD if tname not in ("HUD\\bg_cloud.tga", "HUD\\bg_gradient.tga")
                                     else "/DATA/MATLIBS/GUI_PLASMA.TTL", tname)
        return crop(atlas_cache[tname], x, y, w, h)

    written = []

    def save(img, name):
        img.save(out / name)
        written.append(name)

    # 1. Fonts: the atlases and the glyph tables the game draws from.
    fonts = ttl.fonts(disc.read("/DATA/GUI/FONTS.TRB"))
    atlases = {}
    for f in fonts.values():
        atlases[f.name] = tex("/DATA/MATLIBS/GUI_FONTS.TTL", f.texture)
        save(atlases[f.name], f"font_{f.name}.png")
    sample = Img(900, 250)
    y = 0
    for name, text in (("Rekord_16", "Rekord_16: PLAY  Controls  Picture  ţ Ť ť Ŧ ű Ÿ"),
                       ("CCThatsAllFolks_18", "CCThatsAllFolks_18: CONFIRM ţ  BACK ť"),
                       ("CCThatsAllFolks_28", "CCThatsAllFolks_28: Nicktoons ReUnite"),
                       ("Elektron", "ELEKTRON: 1080P 60 FPS")):
        f = fonts[name]
        w, h = draw_text(sample, f, atlases[name], text, 8, y, 1.0, centre=False)
        y += h + 6
    save(sample, "font_sample_text.png")

    # 2. The hint box: textboxback (white, tinted), metalbar x4 (stretched, rotated), metalcorner x4 (rotated).
    corner, bar, back = section("metalcorner"), section("metalbar"), section("textboxback")
    save(corner, "frame_metalcorner.png")
    save(bar, "frame_metalbar.png")
    save(back, "frame_textboxback.png")
    hb = ttl.hud_hint_block(disc.read("/DATA/HUDDATA.TRB"))
    c = hb  # c[0..1] bar offsets, c[2..5] panel overhangs, c[6..9] margins, c[11] bottom factor, c[12..14] blue
    S = 2.0
    rek = fonts["Rekord_16"]
    msg = "Press ţ to play. Your own disc's fonts, frame and art, drawn the way the game draws its hints."
    lines = text_lines(rek, msg, 400)
    tw = max(sum(rek.advance(ord(ch)) for ch in ln) for ln in lines)
    th = len(lines) * (rek.base + rek.vspace) + 10
    cx, ty = c[8] + tw / 2 + 30, c[6] + c[3] + 25
    TL = (cx - (tw / 2 + c[8]), ty - c[6])
    TR = (cx + tw / 2 + c[9], ty - c[6])
    BL = (cx + (-tw / 2 - c[8]) * c[11], ty + th + c[7])
    BR = (cx + (tw / 2 + c[9]) * c[11], ty + th + c[7])
    W, H = int((TR[0] + 40) * S), int((BL[1] + 40) * S)
    box = Img(W, H)
    panel = [(TL[0] - c[2], TL[1] - c[3]), (TR[0] + c[2], TR[1] - c[3]), (BR[0] + c[4], BR[1] + c[5]),
             (BL[0] - c[4], BL[1] + c[5])]
    texel = back.get(back.w // 2, back.h // 2)
    blue = (c[12] * texel[0] / 255, c[13] * texel[1] / 255, c[14] * texel[2] / 255, 1.0)
    fill_quad(box, [(x * S, y * S) for x, y in panel], blue)
    for a, b in (((TL[0] + c[0], TL[1] - c[1]), (TR[0] - c[0], TR[1] - c[1])),      # top
                 ((BL[0] + c[0], BL[1] + c[1]), (BR[0] - c[0], BR[1] + c[1])),      # bottom
                 ((TL[0] - c[0], TL[1] + c[1]), (BL[0] - c[0], BL[1] - c[1])),      # left
                 ((TR[0] + c[0], TR[1] + c[1]), (BR[0] + c[0], BR[1] - c[1]))):     # right
        ang = math.atan2(b[1] - a[1], b[0] - a[0])
        sprite(box, bar, (a[0] + b[0]) / 2 * S, (a[1] + b[1]) / 2 * S, math.hypot(b[0] - a[0], b[1] - a[1]), ang, S)
    for (x, y), ang in ((TL, -math.pi / 2), (TR, 0.0), (BL, math.pi), (BR, math.pi / 2)):
        sprite(box, corner, x * S, y * S, None, ang, S)
    draw_text(box, rek, atlases["Rekord_16"], msg, cx - tw / 2, ty, S, wrap=400)
    save(box, "frame_hint_box.png")

    # 3. Portraits: the HUD heads and hexagon, the dialog portraits.
    for name in ("Danny", "Timmy", "Bob", "Jimmy", "DannyBad", "TimmyBad", "BobBad", "JimmyBad", "SelectArrow",
                 "SelectArrowBack", "LivesBit"):
        save(section(name), f"portrait_hud_{name}.png")
    hexagon = section("SelectArrow")
    for name in ("Danny", "Timmy", "Jimmy", "Bob"):
        head = section(name)
        k = 3.0
        canvas = Img(int(max(hexagon.w, head.w) * k) + 8, int(max(hexagon.h, head.h) * k) + 8)
        mx, my = canvas.w / 2, canvas.h / 2
        sprite(canvas, hexagon, mx, my, None, 0.0, k, (0.36, 0.40, 0.44, 0.85))  # tint: unverified, from a screenshot
        sprite(canvas, head, mx, my, None, 0.0, k * 0.9)
        save(canvas, f"portrait_hex_{name}.png")
    for path, nm in (("/DATA/MATLIBS/GUI_DANNYNORMALSS.TTL", "HUD\\Icons_Danny_Normal.tga"),
                     ("/DATA/MATLIBS/GUI_TIMMYHAPPYSS.TTL", "HUD\\Icons_Timmy_Happy.tga"),
                     ("/DATA/MATLIBS/GUI_BOBHAPPYSS.TTL", "HUD\\Icons_Bob_Happy.tga"),
                     ("/DATA/MATLIBS/GUI_JIMMYNORMALSS.TTL", "HUD\\Icons_Jimmy_Normal.tga"),
                     ("/DATA/MATLIBS/GUI_JIMMYNORMALSS.TTL", "HUD\\Icons_Jimmy_Hair.tga")):
        save(tex(path, nm), "portrait_dialog_" + nm.split("\\")[1][:-4] + ".png")

    # 4 + 5. Full-screen pictures (the title is the only logo art) and a logo crop of the title.
    pictures = {}
    for name in ("bkg_NTU_startscreen_NTSC", "bkg_Splash_NTU_NTSC_ENG", "bkg_Legal_NTU_NTSC_ENG", "bkg_BTE_Logo_NTSC",
                 "bkg_FMOD_NTSC", "bkg_Load_DP_NTSC", "bkg_Load_SB_NTSC", "bkg_Load_TT_NTSC", "bkg_Load_JN_NTSC",
                 "bkg_Concept01_NTSC"):
        pictures[name] = Img(640, 448, ttl.picture(ttl.ttl(disc.read(f"/DATA/MATLIBS/{name.upper()}.TTL")), name))
        save(pictures[name], f"picture_{name}.png")
    save(crop(pictures["bkg_NTU_startscreen_NTSC"], 196, 0, 252, 166), "logo_title_crop.png")
    save(crop(pictures["bkg_Splash_NTU_NTSC_ENG"], 70, 40, 300, 150), "logo_splash_crop.png")

    # 6. The front end's purple: GradientBg, PlasmaCloud (2x tiled, turning), PlasmaCloudAdditive (scrolling V), all
    # tinted 0x805E0E48. Static frame; the layer blend is an approximation.
    grad, cloud = section("GradientBg"), section("PlasmaCloud")
    save(grad, "purple_layer_bg_gradient.png")
    save(cloud, "purple_layer_bg_cloud.png")
    tint = (0x48 / 128.0, 0x0E / 128.0, 0x5E / 128.0)
    pw, ph = 640, 480
    purple = Img(pw, ph)
    t = 0.0
    ou, ov = -math.sin(0.1 * t), math.cos(0.1 * t)  # layer 1's UV origin: (0, 1) turned by 0.1 rad/s
    sv = (0.01 * t) % 1.0                             # layer 2's V scroll
    for y in range(ph):
        for x in range(pw):
            u, v = (x + 0.5) / pw, (y + 0.5) / ph
            g = grad.get(min(grad.w - 1, int(u * grad.w)), min(grad.h - 1, int(v * grad.h)))[0] / 255
            c1 = cloud.get(int(((ou + 2 * u) % 1) * cloud.w), int(((ov + 2 * v) % 1) * cloud.h))[0] / 255
            c2 = cloud.get(int(u * cloud.w) % cloud.w, int(((sv + v) % 1) * cloud.h))[0] / 255
            # NOT the game's blend (unverified): fitted to a ReUnite screenshot's row means (B 172 at the top, 85 at
            # the bottom); the decoded gradient runs dark to light downwards, the screen light to dark.
            lum = 0.6 * (0.75 - g) / 0.75 * 0.75 + 0.5 * c1 + 0.5 * c2 + 0.2
            o = 4 * (y * pw + x)
            purple.px[o:o + 4] = bytes((min(255, int(lum * tint[0] * 255)), min(255, int(lum * tint[1] * 255)),
                                        min(255, int(lum * tint[2] * 255)), 255))
    save(purple, "purple_frontend_approx.png")

    print(f"{len(written)} PNGs in {time.perf_counter() - t0:.1f} s -> {out}")


if __name__ == "__main__":
    main()
