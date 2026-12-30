"""disc_art_check.py: the launcher's C++ disc art decoder (src/launcher) against ttl.py, pixel for pixel.

ReUnite, GPL-3.0. Standard library only, run with python -I. Everything it reads or
writes is the game's art: keep it outside the repository (a temporary folder) or in build\\.

  python -I tools/launcher/disc_art_check.py compare <image> <dir>
      <dir>: what `disc_art_check <image> <dir>` wrote (tools\\build.ps1 -BuildDir build\\tools -Tools -Target
      disc_art_check). Compares every image DiscArt loads, every TEXSEC record, every font table (and atlas, when the
      font file holds it), the hint block, and every texture of every .TTL (and of every .TRB of `ttex` records, a
      later game's) and every BKG_ picture on the disc (SHA-256 of the RGBA) with ttl.py's, and every XUI scene (a
      .TRB's `txui` record: scenes.txt, the whole tree as text) with xui.py's. Another game's disc: the format layer
      only.
  python -I tools/launcher/disc_art_check.py fixtures <image> <dir>
      Small test discs for the error paths and `disc_art_check --fuzz`: the launcher's seven files on a minimal disc
      (ok.iso: it must load like the real one), a file that is no disc image, another game's disc, and copies with a
      file missing or cut short. Then `disc_art_check --load <dir>\\*.iso <dir>\\*.bin`: ok.iso loads, the rest fail.
"""
import hashlib
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ttl  # noqa: E402
import xui  # noqa: E402

HUD, PLASMA, FONTS_TTL = "/DATA/MATLIBS/GUI_HUD.TTL", "/DATA/MATLIBS/GUI_PLASMA.TTL", "/DATA/MATLIBS/GUI_FONTS.TTL"
LAUNCHER_FILES = ("/DATA/GUI/TEXSEC.TRB", "/DATA/GUI/FONTS.TRB", "/DATA/HUDDATA.TRB", HUD, PLASMA, FONTS_TTL,
                  "/DATA/MATLIBS/BKG_SPLASH_NTU_NTSC_ENG.TTL")


# ---- compare ----

def read_raw(path):
    b = path.read_bytes()
    w, h = struct.unpack_from("<II", b, 0)
    return w, h, b[8:]


def font_lines(f, atlas=True):
    """disc_art_check.cpp writeFont(), from ttl.py's Font."""
    out = []
    if atlas and f.atlas is not None:  # a later game's font file holds its atlas
        w, h, rgba = f.atlas
        out.append(f"atlas\t{f.name}\t{w}\t{h}\t{hashlib.sha256(rgba).hexdigest()}\t{1 if f.from_top else 0}")
    out += [f"font\t{f.name}\t{f.texture}\t{f.hspace}\t{f.vspace}\t{f.base}\t{f.first}\t{f.last}\t{len(f.index)}\t"
            f"{len(f.recs)}", "index" + "".join(f"\t{i}" for i in f.index)]
    out += [f"glyph\t{x}\t{y}\t{w}\t{h}\t{b}\t{a}\t{yo}" for x, y, w, h, b, a, yo in f.recs]
    return out


def lines_of(path):
    return path.read_bytes().decode("latin-1").splitlines()


# ---- XUI scenes as text (disc_art_check.cpp sceneText()) ----

def _hex(v):
    return struct.pack(">f", v).hex()


def _esc(s):
    out = []
    for ch in s:
        c = ord(ch)
        out.append("\\\\" if ch == "\\" else "\\t" if ch == "\t" else "\\n" if ch == "\n" else "\\r" if ch == "\r"
                   else f"\\x{c:02x}" if c < 0x20 or c == 0x7F else ch)
    return "".join(out)


def _value(v, path_offsets):
    if isinstance(v, bool):
        return "b1" if v else "b0"
    if isinstance(v, int):
        return f"n{v}"
    if isinstance(v, str):
        return "s" + _esc(v)
    if isinstance(v, float):
        return "f" + _hex(v)
    if isinstance(v, list):
        return "[" + "|".join(_value(x, path_offsets) for x in v) + "]"
    if isinstance(v, dict):
        return "o{" + ";".join(f"{k}={_value(x, path_offsets)}" for k, x in v.items()) + "}"
    if isinstance(v, xui.Path):
        return f"x{path_offsets[id(v)]}"
    if isinstance(v, tuple) and v and isinstance(v[0], float):  # a vector or a quaternion
        return "v" + ",".join(_hex(x) for x in v)
    if isinstance(v, tuple):  # a colour (r, g, b, a)
        return "c" + ",".join(str(x) for x in v)
    raise TypeError(f"value {v!r}")


def scene_lines(s):
    """xui.py's Scene as the C++ writes its own: header, strings, vectors, quaternions, paths, then the tree."""
    offsets = {id(p): off for off, p in s.paths.items()}
    out = [f"h\t{s.version}\t{s.flags}\t{s.tool}\t{len(s.strings)}\t{len(s.vectors)}\t{len(s.quats)}\t{len(s.paths)}"]
    out += [f"str\t{_esc(x)}" for x in s.strings]
    out += ["vec\t" + "\t".join(_hex(x) for x in v) for v in s.vectors]
    out += ["quat\t" + "\t".join(_hex(x) for x in q) for q in s.quats]
    for off in sorted(s.paths):
        p = s.paths[off]
        out.append(f"path\t{off}\t{_hex(p.width)}\t{_hex(p.height)}\t{len(p.points)}" +
                   "".join("\t" + ",".join(_hex(c) for pt in pts for c in pt) for pts in p.points))

    def element(e, depth):
        out.append(f"e\t{depth}\t{_esc(e.cls)}")
        out.extend(f"p\t{k}\t{_value(v, offsets)}" for k, v in e.props.items())
        out.extend(f"f\t{_esc(name)}\t{frame}\t{command}\t{_esc(target)}" for name, frame, command, target in e.frames)
        for c in e.children:
            element(c, depth + 1)
        for target, props, keys in e.timelines:
            out.append(f"t\t{_esc(target.id)}\t{_esc(target.cls)}")
            out.extend(f"tp\t{path}\t{kind}\t{'-' if slot is None else slot}" for path, kind, slot in props)
            out.extend(f"k\t{frame}\t{a}\t{b}\t{c}\t{d}" + "".join("\t" + _value(v, offsets) for v in values)
                       for frame, a, b, c, d, values in keys)
    element(s.root, 0)
    return out


def scene_of(data):
    """The .TRB's scene lines (["ERROR"] when xui.py refuses it), or None for a file without a `txui` record (the
    C++ hasScene())."""
    try:
        c = ttl.tsfl(data)
        if not any(name == "txui" for name, _, _ in ttl.symbols(c)):
            return None
    except Exception:  # noqa: BLE001 (not a container: no scene, as in the C++)
        return None
    try:
        return scene_lines(xui.scene_of(data))
    except Exception:  # noqa: BLE001 (refused: compared as such)
        return ["ERROR"]


class Tally:
    def __init__(self):
        self.counts = {}
        self.bad = []

    def check(self, what, ok, detail=""):
        n = self.counts.setdefault(what, [0, 0])
        n[0 if ok else 1] += 1
        if not ok:
            self.bad.append(f"{what}: {detail}")


def first_difference(a, b, w):
    for i in range(min(len(a), len(b))):
        if a[i] != b[i]:
            p = i // 4
            return f"first difference at pixel ({p % w}, {p // w}) channel {i % 4}: C++ {a[i]}, Python {b[i]}"
    return f"sizes {len(a)} / {len(b)}"


def compare(iso, out):
    disc = ttl.Disc(iso)
    libs = {}

    def lib(path):
        if path not in libs:
            libs[path] = {t.name: t for t in ttl.ttl(disc.read(path))}
        return libs[path]

    tally = Tally()

    def same_image(what, raw_path, w, h, px):
        cw, ch, cpx = read_raw(raw_path)
        ok = (cw, ch) == (w, h) and cpx == px
        tally.check(what, ok, f"{raw_path.name}: C++ {cw}x{ch}, Python {w}x{h}; " + ("" if ok else first_difference(cpx, px, w)))

    art = out / "art"
    # A later game has no TEXSEC.TRB: an empty list.
    secs = ttl.texsec(disc.read("/DATA/GUI/TEXSEC.TRB")) if "/DATA/GUI/TEXSEC.TRB" in disc.files else {}
    fonts = ttl.fonts(disc.read("/DATA/GUI/FONTS.TRB"))
    # 1. What DiscArt loads (nothing on another game's disc: the C++ side then wrote only the format layer).
    if (out / "fonts_discart.txt").exists():
        compare_disc_art(disc, out, art, secs, fonts, lib, same_image, tally)

    # 2. The format layer on everything.
    format_layer(disc, out, secs, fonts, tally)
    for what, (good, bad) in tally.counts.items():
        print(f"{what}: {good} match, {bad} differ")
    for line in tally.bad[:30]:
        print("  MISMATCH", line)
    return 1 if tally.bad else 0


def compare_disc_art(disc, out, art, secs, fonts, lib, same_image, tally):
    for p in sorted(art.glob("section_*.rgba")):
        name = p.stem[len("section_"):]
        tname, x, y, w, h = secs[name]
        t = lib(HUD)[tname] if tname in lib(HUD) else lib(PLASMA)[tname]  # mockup.py's order
        same_image("DiscArt sections", p, w, h, ttl.crop(ttl.decode(t), t.w, x, y, w, h))
    for p in sorted(art.glob("font_*.rgba")):
        f = fonts[p.stem[len("font_"):]]
        t = lib(FONTS_TTL)[f.texture]
        same_image("DiscArt font atlases", p, t.w, t.h, ttl.decode(t))
    for p in sorted(art.glob("picture_*.rgba")):
        name = p.stem[len("picture_"):]
        same_image("DiscArt pictures", p, 640, 448,
                   ttl.picture(ttl.ttl(disc.read(f"/DATA/MATLIBS/{name.upper()}.TTL")), name))
    cpp = lines_of(out / "fonts_discart.txt")
    py = [ln for name in [ln.split("\t")[1] for ln in cpp if ln.startswith("font\t")]
          for ln in font_lines(fonts[name], atlas=False)]
    tally.check("DiscArt font table lines", cpp == py, "differ")
    hint = ["%08x" % struct.unpack("<I", struct.pack("<f", v))[0]
            for v in ttl.hud_hint_block(disc.read("/DATA/HUDDATA.TRB"))]
    cpp_hint = lines_of(out / "hint.txt")
    for i, (a, b) in enumerate(zip(cpp_hint, hint)):
        tally.check("hint block floats", a == b, f"[{i}] C++ {a}, Python {b}")
    tally.check("hint block length", len(cpp_hint) == len(hint) == 23, f"{len(cpp_hint)} / {len(hint)}")


def texture_records(data):
    """The container of a .TRB the format layer lists (disc_art_check.cpp hasTextureRecords()), or None: one ttl.tsfl()
    reads whose symbols name a `ttex` record."""
    try:
        c = ttl.tsfl(data)
        return c if any(name == "ttex" for name, _, _ in ttl.symbols(c)) else None
    except Exception:  # noqa: BLE001 (not a container the launcher reads: not listed, as in the C++)
        return None


def format_layer(disc, out, secs, fonts, tally):
    cpp_sec = dict((ln.split("\t", 1)[0], ln) for ln in lines_of(out / "texsec.txt"))
    for name, (tname, x, y, w, h) in secs.items():
        tally.check("TEXSEC records", cpp_sec.get(name) == f"{name}\t{tname}\t{x}\t{y}\t{w}\t{h}", name)
    tally.check("TEXSEC record count", len(cpp_sec) == len(secs), f"{len(cpp_sec)} / {len(secs)}")
    cpp_fonts = lines_of(out / "fonts_all.txt")
    py_fonts = [ln for name in sorted(fonts) for ln in font_lines(fonts[name])]
    tally.check("font tables (all fonts)", cpp_fonts == py_fonts, "differ")
    glyphs = sum(len(f.recs) for f in fonts.values())

    py_list, py_scenes = [], {}
    for path in sorted(p for p in disc.files if p.endswith((".TTL", ".TRB"))):
        key = path.lstrip("/")
        data = disc.read(path)
        if path.endswith(".TRB"):
            lines = scene_of(data)
            if lines is not None:
                py_scenes[key] = lines
        records = texture_records(data) if path.endswith(".TRB") else None
        if path.endswith(".TRB") and records is None:
            continue
        try:
            texs = ttl.textures_of(records) if records is not None else ttl.ttl(data)
        except Exception:
            py_list.append(f"{key}\tERROR")
            continue
        for i, t in enumerate(texs):
            try:
                sha = hashlib.sha256(ttl.decode(t)).hexdigest()
            except Exception:
                sha = "ERROR"
            py_list.append(f"{key}\t{i}\t{t.name}\t0x{t.fmt:x}\t{t.w}\t{t.h}\t{sha}")
        if key.startswith("DATA/MATLIBS/BKG_"):
            base = next((t.name[:-6] for t in texs if t.name.lower().endswith("_1.tga")), "")
            try:
                sha = hashlib.sha256(ttl.picture(texs, base)).hexdigest() if base else "ERROR"
            except Exception:
                sha = "ERROR"
            py_list.append(f"picture\t{key}\t{base}\t{sha}")
    cpp_list = lines_of(out / "textures.txt")
    tally.check("texture list length", len(cpp_list) == len(py_list), f"{len(cpp_list)} / {len(py_list)}")
    kinds = {"decoded": 0, "both fail": 0, "pictures": 0, "libraries not parsed by either": 0}
    for a, b in zip(cpp_list, py_list):
        ok = a == b
        if b.startswith("picture\t"):
            what = "BKG_ pictures (SHA-256)"
            kinds["pictures"] += ok
        elif b.endswith("\tERROR") and b.count("\t") == 1:
            what = "libraries ttl.py cannot parse"
            kinds["libraries not parsed by either"] += ok
        else:
            what = "textures of every .TTL and .TRB of records (SHA-256)"
            kinds["both fail" if b.endswith("\tERROR") else "decoded"] += ok
        tally.check(what, ok, f"C++ {a!r} / Python {b!r}")
    print(f"({len(fonts)} fonts, {glyphs} glyph records; textures: {kinds})")
    compare_scenes(out, py_scenes, tally)


def compare_scenes(out, py_scenes, tally):
    """Every XUI scene of the disc: the C++ reader's text (scenes.txt) against xui.py's, scene by scene."""
    cpp_scenes, current = {}, None
    for ln in (out / "scenes.txt").read_bytes().decode("utf-8").splitlines():
        if ln.startswith("scene\t"):
            parts = ln.split("\t")
            current = parts[1]
            cpp_scenes[current] = ["ERROR"] if len(parts) > 2 and parts[2] == "ERROR" else []
        else:
            cpp_scenes[current].append(ln)
    tally.check("XUI scene list", sorted(cpp_scenes) == sorted(py_scenes),
                f"C++ {len(cpp_scenes)} scenes, Python {len(py_scenes)}: only C++ "
                f"{sorted(set(cpp_scenes) - set(py_scenes))[:5]}, only Python {sorted(set(py_scenes) - set(cpp_scenes))[:5]}")
    counts = {"read": 0, "refused by both": 0, "lines": 0}
    for name in sorted(set(cpp_scenes) & set(py_scenes)):
        a, b = cpp_scenes[name], py_scenes[name]
        ok = a == b
        if ok:
            counts["refused by both" if a == ["ERROR"] else "read"] += 1
            counts["lines"] += len(a)
        detail = ""
        if not ok:
            i = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
            detail = (f"{name}: {len(a)} / {len(b)} lines, first difference at line {i}: C++ "
                      f"{a[i] if i < len(a) else None!r} / Python {b[i] if i < len(b) else None!r}")
        tally.check("XUI scenes (every element, property, path, frame and timeline)", ok, detail)
    print(f"(XUI scenes: {counts})")


# ---- fixtures ----

def _both16(v):
    return struct.pack("<H", v) + struct.pack(">H", v)


def _both32(v):
    return struct.pack("<I", v) + struct.pack(">I", v)


def _record(name, lba, size, is_dir):
    n = len(name)
    ln = 33 + n + (1 - n % 2)  # padded to an even length
    r = bytearray(ln)
    r[0] = ln
    r[2:10] = _both32(lba)
    r[10:18] = _both32(size)
    r[18:25] = bytes((106, 1, 1, 0, 0, 0, 0))  # 2006-01-01
    r[25] = 2 if is_dir else 0
    r[28:32] = _both16(1)
    r[32] = n
    r[33:33 + n] = name
    return bytes(r)


def make_iso(files):
    """A minimal ISO 9660 image of {"/DIR/NAME.EXT": bytes}: the primary descriptor, the terminator, the directories,
    then the files (what ttl.Disc and src/iso9660.cpp read; no path tables)."""
    tree = {"": {}}
    for path, data in files.items():
        parts = path.strip("/").split("/")
        node = tree[""]
        for d in parts[:-1]:
            node = node.setdefault(d, {})
        node[parts[-1]] = data

    def dirs(node, path, out):
        out.append((path, node))
        for name in sorted(node):
            if isinstance(node[name], dict):
                dirs(node[name], f"{path}/{name}", out)
        return out
    order = dirs(tree[""], "", [])

    def entries(node):
        return [(name.encode() if isinstance(child, dict) else (name + ";1").encode(), child)
                for name, child in sorted(node.items())]

    def sectors(node):  # records of ".", "..", then the children; none crosses a sector
        used, count = 0, 1
        for ln in [34, 34] + [len(_record(nm, 0, 0, False)) for nm, _ in entries(node)]:
            if used + ln > 2048:
                count, used = count + 1, 0
            used += ln
        return count
    lba, where = 18, {}
    for path, node in order:
        where[path] = (lba, sectors(node))
        lba += sectors(node)
    file_at = {}
    for path, node in order:
        for name, child in sorted(node.items()):
            if not isinstance(child, dict):
                file_at[f"{path}/{name}"] = lba
                lba += (len(child) + 2047) // 2048
    image = bytearray(lba * 2048)

    def put(offset, b):
        image[offset:offset + len(b)] = b
    for path, node in order:
        dl, dn = where[path]
        parent = where[path.rsplit("/", 1)[0]] if path else where[""]
        recs = [_record(b"\0", dl, dn * 2048, True), _record(b"\1", parent[0], parent[1] * 2048, True)]
        for nm, child in entries(node):
            if isinstance(child, dict):
                cl, cn = where[f"{path}/{nm.decode()}"]
                recs.append(_record(nm, cl, cn * 2048, True))
            else:
                name = nm.decode()[:-2]
                recs.append(_record(nm, file_at[f"{path}/{name}"], len(child), False))
        pos = dl * 2048
        for r in recs:
            if pos % 2048 + len(r) > 2048:
                pos = (pos // 2048 + 1) * 2048
            put(pos, r)
            pos += len(r)
        for name, child in node.items():
            if not isinstance(child, dict):
                put(file_at[f"{path}/{name}"] * 2048, child)
    pvd = bytearray(2048)
    pvd[0], pvd[1:6], pvd[6] = 1, b"CD001", 1
    pvd[8:40] = b"PLAYSTATION".ljust(32)
    pvd[40:72] = b"REUNITE_TEST".ljust(32)
    pvd[80:88] = _both32(lba)
    pvd[120:124], pvd[124:128], pvd[128:132] = _both16(1), _both16(1), _both16(2048)
    pvd[156:190] = _record(b"\0", where[""][0], where[""][1] * 2048, True)
    pvd[881] = 1
    put(16 * 2048, pvd)
    put(17 * 2048, b"\xffCD001\x01")
    return bytes(image)


def fixtures(iso, out):
    out.mkdir(parents=True, exist_ok=True)
    disc = ttl.Disc(iso)
    inner = {p: disc.read(p) for p in LAUNCHER_FILES}
    cnf = b"BOOT2 = cdrom0:\\SLUS_212.84;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n"
    elf = b"\x7fELF" + bytes(2044)  # a stand-in: the launcher only checks it is there

    def disc_of(inner_files, cnf=cnf, extra=None):
        files = {"/SYSTEM.CNF": cnf, "/SLUS_212.84": elf, "/DATA.ISO": make_iso(inner_files)}
        files.update(extra or {})
        return make_iso(files)
    written = {}

    def save(name, data):
        (out / name).write_bytes(data)
        written[name] = len(data)
    ok = disc_of(inner)
    save("ok.iso", ok)
    save("not_a_disc.bin", b"this is not a disc image\n" * 4000)
    save("other_game.iso", make_iso({"/SYSTEM.CNF": b"BOOT2 = cdrom0:\\SLUS_999.99;1\r\n", "/SLUS_999.99": elf,
                                     "/DATA.ISO": make_iso(inner)}))
    save("no_system_cnf.iso", make_iso({"/SLUS_212.84": elf, "/DATA.ISO": make_iso(inner)}))
    save("no_data_iso.iso", make_iso({"/SYSTEM.CNF": cnf, "/SLUS_212.84": elf}))
    save("data_iso_not_iso.iso", make_iso({"/SYSTEM.CNF": cnf, "/SLUS_212.84": elf, "/DATA.ISO": bytes(200000)}))
    save("cut_in_data_iso.iso", ok[:len(ok) * 3 // 5])
    save("cut_in_file_list.iso", ok[:17 * 2048 + 100])
    for path in LAUNCHER_FILES:
        stem = Path(path).name.replace(".", "_").lower()
        data = inner[path]
        save(f"missing_{stem}.iso", disc_of({p: d for p, d in inner.items() if p != path}))
        for tag, cut in (("empty", b""), ("cut64", data[:64]), ("cuthalf", data[:len(data) // 2]),
                         ("cutlast", data[:-1])):
            save(f"{tag}_{stem}.iso", disc_of({**inner, path: cut}))
    print(f"{len(written)} test discs in {out} ({sum(written.values()) / 1e6:.0f} MB)")


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "compare":
        sys.exit(compare(sys.argv[2], Path(sys.argv[3])))
    if len(sys.argv) == 4 and sys.argv[1] == "fixtures":
        sys.exit(fixtures(sys.argv[2], Path(sys.argv[3])))
    sys.exit(__doc__)
