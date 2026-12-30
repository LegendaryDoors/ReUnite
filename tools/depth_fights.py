"""depth_fights.py <run folder> [<out.png>] [--top N] [--min PIXELS]: where the picture changes with the "fine_depth" option
 and nothing else: surfaces nearly on top of each other that a 16-bit depth buffer cannot
tell apart. The run has PS2X_PCSX2_FINE_DEPTH=2 (off and on in turn every 30 fields) and PS2X_PCSX2_SNAPSHOT_EVERY=30, so its
snapshots alternate; in five in a row, a pixel the same in the first, third and fifth, and the same but different in the
second and fourth, is one the option changed. What moves falls out.

Prints the N pictures with the most of them (field, pixels, the densest 64-pixel cells) and writes, for each, the
densest area without and with the option side by side, to be judged by eye (the roughness of the changed places, their mean
Laplacian, is only a hint: a fight is speckled, but a window that was hidden adds detail too). The picture of field n was drawn in the 30 fields before it:
with the option when n / 30 is even.
Run with `uv run --with numpy --with pillow python`."""
import argparse
import os
import re
from concurrent.futures import ThreadPoolExecutor

import numpy as np
from PIL import Image, ImageDraw


def load(path):
    return np.asarray(Image.open(path).convert("RGB"), np.int16)


def score(paths):
    a, b, c, d, e = (load(p) for p in paths)
    if len({x.shape for x in (a, b, c, d, e)}) != 1:
        return 0, None
    still = (np.abs(a - c).max(axis=2) < 6) & (np.abs(c - e).max(axis=2) < 6) & (np.abs(b - d).max(axis=2) < 6)
    if still.mean() < 0.5:  # the camera moved
        return 0, None
    changed = np.abs(a - b).max(axis=2) > 32
    if changed.mean() > 0.05:  # the option changes little of a picture: the view moved between the two
        return 0, None
    hit = still & changed
    # A single line of pixels along an edge is where two surfaces meet, not a fight: count what is two pixels thick.
    thick = hit[1:, 1:] & hit[:-1, 1:] & hit[1:, :-1] & hit[:-1, :-1]
    return int(thick.sum()), thick


def roughness(picture, mask):
    g = picture.mean(axis=2)
    lap = np.abs(4 * g[1:-1, 1:-1] - g[:-2, 1:-1] - g[2:, 1:-1] - g[1:-1, :-2] - g[1:-1, 2:])
    m = mask[:lap.shape[0], :lap.shape[1]]
    return float(lap[m].mean()) if m.any() else 0.0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("run")
    ap.add_argument("out", nargs="?")
    ap.add_argument("--top", type=int, default=4)
    ap.add_argument("--min", type=int, default=60)
    a = ap.parse_args()
    snap = a.run if os.path.basename(a.run) == "snap" else os.path.join(a.run, "snap")
    fields = sorted((int(m.group(1)), os.path.join(snap, f)) for f in os.listdir(snap) if (m := re.fullmatch(r"field-(\d+)\.bmp", f)))
    triples = [fields[i:i + 5] for i in range(len(fields) - 4)]
    with ThreadPoolExecutor(8) as pool:
        results = list(pool.map(lambda t: score([p for _, p in t]), triples))
    order = sorted(range(len(triples)), key=lambda i: -results[i][0])
    chosen = []
    for i in order:  # one of each group of neighbours
        if results[i][0] >= a.min and all(abs(i - j) > 5 for j in chosen):
            chosen.append(i)
        if len(chosen) == a.top:
            break
    print(f"{os.path.basename(os.path.dirname(snap))}: {len(fields)} pictures, "
          f"{sum(r[1] is not None for r in results)} still moments, {sum(r[0] >= a.min for r in results)} with fights")
    tiles = []
    for i in chosen:
        count, mask = results[i]
        h, w = mask.shape
        cell = 64
        grid = mask[:h // cell * cell, :w // cell * cell].reshape(h // cell, cell, w // cell, cell).sum(axis=(1, 3))
        gy, gx = np.unravel_index(int(grid.argmax()), grid.shape)
        first_on = triples[i][0][0] // 30 % 2 == 0
        order_ = (1, 0) if first_on else (0, 1)  # without, with
        rough = [roughness(load(triples[i][k][1]), mask) for k in order_]
        print(f"  field {triples[i][0][0]}: {count} pixels, densest cell {int(grid.max())} at ({gx * cell}, {gy * cell}); "
              f"roughness {rough[0]:.0f} without, {rough[1]:.0f} with")
        x0, y0 = int(np.clip(gx * cell - 224, 0, max(0, w - 512))), int(np.clip(gy * cell - 160, 0, max(0, h - 384)))
        pair = [Image.open(triples[i][k][1]).convert("RGB").crop((x0, y0, x0 + 512, y0 + 384)) for k in order_]
        tiles.append((triples[i][0][0], pair))
    if a.out and tiles:
        sheet = Image.new("RGB", (512 * 2 + 6, (384 + 18) * len(tiles)), (20, 20, 20))
        draw = ImageDraw.Draw(sheet)
        for row, (field, pair) in enumerate(tiles):
            draw.text((4, row * 402 + 3), f"{a.run}  field {field}: without the option  |  with it", fill="white")
            for k, im in enumerate(pair):
                sheet.paste(im, (k * 518, row * 402 + 18))
        sheet.save(a.out)
        print("  ", a.out)


if __name__ == "__main__":
    main()
