"""Read Nicktoons Unite!'s GUI texture libraries (.TTL) straight from your disc image and decode them to RGBA.

Standard library only (no numpy/PIL), as a model of the C++ the launcher needs (ReUnite, GPL-3.0
"Launcher art").

Layers:
  Disc      ISO 9660 of the disc -> /DATA.ISO (a nested ISO 9660 image) -> file bytes.
  tsfl()    Blue Tongue Toshi "TSFL"/"TRBF" container: HDRX or HEAD (section table), SECT (the sections; one in
            every .TTL), RELC (pointer fixups), SYMB (symbols: "TTL" at section offset 0). Uncompressed in every
            MATLIBS/COMMON .TTL; a later game's files compress each section (SECC).
  ttl()     The texture library: section +0 count, +4 pointer to `count` entries (44 bytes; 40 in the one stale
            BKG_BLUETONGUE.TTL, derived from RELC), pointers section-relative. A later game's TRB of typed records:
            its `ttex` records (ttex()).
  decode()  RGBA8 (alpha rescaled from the GS's 0..0x80 to 0..255).
"""
import struct
import zlib

SECTOR = 2048


# ---- disc ----

class Disc:
    """Files of /DATA.ISO inside the disc image."""

    def __init__(self, path):
        self.f = open(path, "rb")
        outer = self.outer = self._dir(0)
        hit = outer.get("/DATA.ISO")
        if hit is None:
            raise ValueError("no /DATA.ISO: not Nicktoons Unite!'s disc")
        self.base = hit[0]
        self.files = self._dir(self.base)

    def _read(self, lba, n):
        self.f.seek(lba * SECTOR)
        return self.f.read(n)

    def _dir(self, base):
        pvd = self._read(base + 16, SECTOR)
        if pvd[1:6] != b"CD001":
            raise ValueError("not ISO 9660")
        root_lba, root_size = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0]
        out = {}

        def walk(lba, size, prefix):
            data = self._read(base + lba, (size + SECTOR - 1) // SECTOR * SECTOR)
            pos = 0
            while pos + 33 <= len(data):
                ln = data[pos]
                if ln == 0:
                    pos = (pos // SECTOR + 1) * SECTOR
                    continue
                ext, fsize = struct.unpack_from("<I", data, pos + 2)[0], struct.unpack_from("<I", data, pos + 10)[0]
                flags, nlen = data[pos + 25], data[pos + 32]
                name = data[pos + 33:pos + 33 + nlen].decode("ascii", "replace")
                pos += ln
                if name in ("\x00", "\x01"):
                    continue
                full = prefix + "/" + name.split(";")[0].upper()
                if flags & 2:
                    walk(ext, fsize, full)
                else:
                    out[full] = (ext, fsize)
        walk(root_lba, root_size, "")
        return out

    def read(self, path):
        lba, size = self.files[path.upper()]
        return self._read(self.base + lba, size)


# ---- TSFL container ----

def btec(data, pos, size):
    """One compressed section (later games' SECC chunks; the loader's SECC case reads each section through a "BTEC"
    block): a header ("BTEC", version, compressed size, expanded size), 16 bytes for version 0x10002, 20 for 0x10003,
    whose last word is a key: its low byte XORs every literal byte (that game's loader reads 0x10002 as 0x10003 with
    key 0). Then tokens. A token's first byte: bit 7 set = a run of literal bytes, clear = a copy of earlier output;
    bit 6 set = a 14-bit length (with the next byte), clear = 6 bits; length + 1. A copy then gives its distance back:
    one byte (bit 7 clear, 7 bits) or two (15 bits), + 1, and copies byte by byte (it may overlap what it writes).
    Returns (bytes, the block's end)."""
    magic, version, packed, unpacked = struct.unpack_from("<4sIII", data, pos)
    if magic != b"BTEC" or version not in (0x10002, 0x10003) or unpacked > size:
        raise ValueError("damaged compressed section")
    head = 20 if version == 0x10003 else 16
    key = data[pos + 16] if version == 0x10003 else 0
    xor = bytes(i ^ key for i in range(256))
    src, end = pos + head, pos + head + packed
    out = bytearray()
    while src < end:
        b0 = data[src]
        src += 1
        if b0 & 0x40:
            length = (((b0 & 0x3F) << 8) | data[src]) + 1
            src += 1
        else:
            length = (b0 & 0x3F) + 1
        if b0 & 0x80:
            out += data[src:src + length].translate(xor)
            src += length
            continue
        c0 = data[src]
        src += 1
        if c0 & 0x80:
            distance = (((c0 & 0x7F) << 8) | data[src]) + 1
            src += 1
        else:
            distance = (c0 & 0x7F) + 1
        start = len(out) - distance
        if start < 0:
            raise ValueError("damaged compressed section")
        for i in range(length):
            out.append(out[start + i])
    if len(out) != unpacked:
        raise ValueError("damaged compressed section")
    return bytes(out), end


def tsfl(data):
    """{tag: payload} plus 'sections' ([(HDRX flags, bytes)]), 'section' (the first one's bytes), 'relocations'
    ([(section holding the pointer, section it points into, offset)]) and 'relocs' (their offsets). Chunks start 4-byte
    aligned. The section table (HDRX): +4 the count, 16 bytes a section from +8, +0 flags (0x800000 on a texture's
    pixels), +4 size. SECT holds the sections back to back, each 4-byte aligned (a file of one section, every .TTL:
    the whole chunk); a SECC chunk (a later game's files) holds each section compressed (btec), the blocks back to
    back, expanded to at most the size the table gives."""
    if data[:4] != b"TSFL" or data[8:12] != b"TRBF":
        raise ValueError("not a TSFL/TRBF file")
    end = 8 + struct.unpack_from("<I", data, 4)[0]
    pos, chunks = 12, {}
    while pos + 8 <= min(end, len(data)):
        tag = data[pos:pos + 4].decode("latin-1")
        size = struct.unpack_from("<I", data, pos + 4)[0]
        chunks[tag] = data[pos + 8:pos + 8 + size]
        pos += 8 + ((size + 3) & ~3)
    header = chunks.get("HDRX", b"")
    table = []
    if len(header) >= 8:
        count = struct.unpack_from("<I", header, 4)[0]
        if len(header) >= 16 + 16 * (count - 1):  # every entry's flags and size inside the table
            table = [struct.unpack_from("<II", header, 8 + 16 * i) for i in range(count)]
    if "SECC" in chunks:
        if not table:
            raise ValueError("damaged compressed file")
        sections, pos = [], 0
        for flags, size in table:
            sec, pos = btec(chunks["SECC"], pos, size)
            sections.append((flags, sec))
    elif len(table) > 1:
        sections, pos, sect = [], 0, chunks["SECT"]
        for flags, size in table:
            if pos + size > len(sect):
                raise ValueError("a section runs past the end of the file")
            sections.append((flags, sect[pos:pos + size]))
            pos += (size + 3) & ~3
    else:
        sections = [(table[0][0] if table else 0, chunks["SECT"])]
    relc = chunks.get("RELC", b"\0\0\0\0")
    n = struct.unpack_from("<I", relc, 0)[0]
    chunks["relocations"] = [struct.unpack_from("<HHI", relc, 4 + 8 * i) for i in range(n)]
    chunks["relocs"] = [r[2] for r in chunks["relocations"]]
    chunks["sections"] = sections
    chunks["section"] = sections[0][1]
    return chunks


def symbols(c):
    """[(name, section, offset)] of the SYMB chunk: a count, 12-byte entries (u16 section, u16 name offset, u16, u16,
    u32 offset in the section), then the names."""
    sy = c.get("SYMB")
    if not sy:
        return []
    n = struct.unpack_from("<I", sy, 0)[0]
    names = 4 + 12 * n
    out = []
    for i in range(n):
        sec, noff, _, _, off = struct.unpack_from("<HHHHI", sy, 4 + 12 * i)
        out.append((_cstr(sy, names + noff), sec, off))
    return out


def _pointer(c, si, off, optional=False):
    """(section, offset) a relocated pointer at section si's offset points at; None for a slot that holds no pointer
    (0 and no relocation) when optional."""
    targets = c.setdefault("_targets", {(a, o): b for a, b, o in c["relocations"]})
    value = struct.unpack_from("<I", c["sections"][si][1], off)[0]
    to = targets.get((si, off))
    if to is None:
        if optional and value == 0:
            return None
        raise ValueError("damaged record")
    if to >= len(c["sections"]):
        raise ValueError("damaged record")
    return to, value


# ---- texture library ----

class Texture:
    __slots__ = ("name", "fmt", "w", "h", "flags10", "data", "pal", "pal_count", "pal_entry", "ttex_fmt", "ttex_kind")

    def __repr__(self):
        return f"<{self.name} fmt {self.fmt:#x} {self.w}x{self.h} pal {self.pal_count}x{self.pal_entry}>"


def _cstr(b, off):
    return b[off:b.index(b"\0", off)].decode("latin-1")


def ttex(c, si, off=0):
    """The Texture of a `ttex` record (a later game's TRB of typed records) at section si's offset, as that game's
    texture set-up reads it: +4 the name, +8 format, +0xC width, +0x10 height, +0x1C the palette's entry kind (0
    RGBA32, 1 RGB24), +0x20 palette entries, +0xF8 the palette, +0xFC the pixels (both in the pixel section the
    relocations name, the record's next; the pixels run to its end). Format 4 = 4-bit indices + RGBA32 colours (fmt
    0x07 here), 3 = 8-bit indices + 256 RGBA32 colours, both linear (0x04; the GS's dumps of the fonts' atlases match),
    7 = one byte per 2x2 block + a codebook of 2x2 blocks (0x0E); others are listed with fmt 0 and not decoded."""
    rec = c["sections"][si][1]
    ns, name = _pointer(c, si, off + 4)
    fmt, w, h = struct.unpack_from("<3I", rec, off + 8)
    kind, count = struct.unpack_from("<II", rec, off + 0x1C)
    t = Texture()
    t.name, t.w, t.h, t.flags10 = _cstr(c["sections"][ns][1], name), w, h, 0
    t.ttex_fmt, t.ttex_kind = fmt, kind
    t.fmt, t.data, t.pal, t.pal_count, t.pal_entry = 0, b"", b"", 0, 0
    if fmt == 4 and kind == 0:
        t.fmt, entry = 0x07, 4
    elif fmt == 3 and kind == 0:
        t.fmt, entry = 0x04, 4
    elif fmt == 7 and kind in (0, 1):
        t.fmt, entry = 0x0E, 16 if kind == 0 else 12
    else:
        return t
    ps, pptr = _pointer(c, si, off + 0xF8)
    ds, dptr = _pointer(c, si, off + 0xFC)
    t.pal_count, t.pal_entry = count, entry
    t.pal = c["sections"][ps][1][pptr:pptr + count * entry]
    t.data = c["sections"][ds][1][dptr:]
    return t


def ttl(data):
    """[Texture] of a GUI/background .TTL, or of every `ttex` record of a later game's TRB."""
    return textures_of(tsfl(data))


def textures_of(c):
    """ttl() of a container tsfl() has read."""
    records = [(si, off) for name, si, off in symbols(c) if name == "ttex"]
    if records:
        return [ttex(c, si, off) for si, off in records]
    sec, rel = c["section"], c["relocs"]
    if len(sec) < 8:
        return []
    count, table = struct.unpack_from("<II", sec, 0)
    # The entry stride: 44 everywhere but BKG_BLUETONGUE.TTL (40, an older tool's file the game never loads).
    # Relocations list each entry's three pointers (name +4, data +0x14, palette +0x1C) in order.
    stride = rel[4] - rel[1] if count > 1 and len(rel) >= 5 else 44
    out = []
    for i in range(count):
        e = table + stride * i
        fmt, name, w, h, f10, dptr, dsize, pptr, pcount, pentry = struct.unpack_from("<10I", sec, e)
        t = Texture()
        t.name, t.fmt, t.w, t.h, t.flags10 = _cstr(sec, name), fmt, w, h, f10
        t.ttex_fmt = t.ttex_kind = None
        t.data = sec[dptr:dptr + dsize]
        t.pal = sec[pptr:pptr + pcount * pentry]
        t.pal_count, t.pal_entry = pcount, pentry
        out.append(t)
    return out


# ---- pixel formats ----

def _a(x):
    """GS alpha 0..0x80 -> 0..255."""
    return 255 if x >= 0x80 else (x * 255 + 64) // 128


def _clut32(pal, n, csm1):
    """n RGBA32 entries -> list of 4-byte RGBA (alpha rescaled). csm1: undo the GS CSM1 order (bits 3 and 4 of the
    index swapped), for 256-colour palettes stored the way the GS reads them."""
    cols = [bytes((pal[4 * i], pal[4 * i + 1], pal[4 * i + 2], _a(pal[4 * i + 3]))) for i in range(n)]
    if csm1 and n == 256:
        cols = [cols[(i & ~0x18) | ((i & 0x08) << 1) | ((i & 0x10) >> 1)] for i in range(256)]
    return cols


def _rgba16(v):
    """PSMCT16: A1 B5 G5 R5 -> RGBA8 (A=1 -> opaque)."""
    r, g, b = (v & 31), (v >> 5) & 31, (v >> 10) & 31
    return bytes(((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), 255 if v & 0x8000 else 0))


def decode(t, csm1=False):
    """RGBA8 bytes (w*h*4, rows top to bottom) of a Texture. The palettes are stored in linear order: csm1=True
    (the GS's CSM1 swizzle) gives wrong colours; it is kept only for the comparison in check_dumps.py."""
    w, h, d = t.w, t.h, t.data
    low = t.fmt & 0xFF
    out = bytearray(w * h * 4)
    if low == 0x01:  # RGBA32 (R, G, B, A on the GS scale), linear rows: a later game's pictures with alpha
        n = w * h
        out[:] = d[:4 * n]
        out[3::4] = bytes(_a(a) for a in d[3:4 * n:4])
    elif low == 0x02:  # RGB24 (PSMCT24 order R, G, B), linear rows
        n = w * h
        out[0::4], out[1::4], out[2::4] = d[0:3 * n:3], d[1:3 * n:3], d[2:3 * n:3]
        out[3::4] = b"\xff" * n
    elif low == 0x04:  # 8-bit indices, linear rows + 256 x RGBA32 palette, linear order (no CSM1 swizzle)
        cl = _clut32(t.pal, t.pal_count, csm1)
        cl += [b"\0\0\0\0"] * (256 - len(cl))
        idx = d[:w * h]
        for c in range(4):
            out[c::4] = idx.translate(bytes(e[c] for e in cl))
    elif low == 0x05:  # 8-bit indices, linear rows + RGB24 palette (R, G, B), linear order: no alpha, opaque
        cl = [bytes((t.pal[3 * i], t.pal[3 * i + 1], t.pal[3 * i + 2], 255)) for i in range(t.pal_count)]
        cl += [b"\0\0\0\0"] * (256 - len(cl))
        idx = d[:w * h]
        for c in range(4):
            out[c::4] = idx.translate(bytes(e[c] for e in cl))
    elif low == 0x07:  # 4-bit indices (low nibble = left pixel) + 16 x RGBA32
        cl = _clut32(t.pal, t.pal_count, False)
        for i in range(w * h):
            v = d[i >> 1]
            out[4 * i:4 * i + 4] = cl[(v >> 4) if i & 1 else (v & 15)]
    elif low in (0x0E, 0x0F, 0x10):  # vector quantised: one byte per 2x2 block, codebook of 2x2 blocks
        bpp = t.pal_entry // 4
        book = []
        for k in range(t.pal_count):
            e = t.pal[k * t.pal_entry:(k + 1) * t.pal_entry]
            px = []
            for j in range(4):
                p = e[j * bpp:(j + 1) * bpp]
                if bpp == 4:
                    px.append(bytes((p[0], p[1], p[2], _a(p[3]))))
                elif bpp == 3:
                    px.append(bytes((p[0], p[1], p[2], 255)))
                else:
                    px.append(_rgba16(p[0] | (p[1] << 8)))
            book.append(px)
        bw = w // 2
        for by in range(h // 2):
            for bx in range(bw):
                px = book[d[by * bw + bx]]
                for j in range(4):  # block order: top-left, top-right, bottom-left, bottom-right (checked visually)
                    x, y = 2 * bx + (j & 1), 2 * by + (j >> 1)
                    o = 4 * (y * w + x)
                    out[o:o + 4] = px[j]
    elif t.ttex_fmt is not None:
        raise ValueError(f"{t.name}: ttex format {t.ttex_fmt} (palette kind {t.ttex_kind}) not handled")
    else:
        raise ValueError(f"{t.name}: format {t.fmt:#x} not handled")
    return bytes(out)


# ---- other GUI data the launcher needs ----

def texsec(data):
    """/DATA/GUI/TEXSEC.TRB (symbol "texturesections"): {name: (texture name, x, y, w, h)} in texels. The runtime
    table FUN_003C80F0 searches (records of 0x3C bytes: +0 name, +4 texture, +8 x0, +0xC y0, +0x10 x1, +0x14 y1;
    +0x18 the texture and +0x1C.. the UVs are filled at load)."""
    sec = tsfl(data)["section"]
    recs, count = struct.unpack_from("<II", sec, 0)
    out = {}
    for i in range(count):
        nm, tx, x0, y0, x1, y1 = struct.unpack_from("<II4i", sec, recs + 0x3C * i)
        out[_cstr(sec, nm)] = (_cstr(sec, tx), x0, y0, x1 - x0, y1 - y0)
    return out


class Font:
    __slots__ = ("name", "texture", "hspace", "vspace", "base", "first", "last", "index", "recs", "from_top", "atlas")

    def glyph(self, code):
        """(x, y, w, h, before, after, yoff) or None."""
        if not self.first <= code <= self.last:
            return None
        i = self.index[code - self.first]
        return self.recs[i] if i >= 0 else None

    def advance(self, code):
        g = self.glyph(code)
        return 0 if g is None else g[4] + g[2] + g[5] + self.hspace  # FUN_003C7000


def fonts(data):
    """/DATA/GUI/FONTS.TRB: {font name: Font}, the glyph data the game draws from (+8 s8
    horizontal spacing, +9 s8 vertical spacing, +0xA u8 base, +0xC/+0xE u16 last/first code, +0x10 glyph count,
    +0x14 s32 index per code, +0x18 12-byte records: u16 code, u16 x, u16 y, u8 w, u8 h, s8 before, s8 after,
    s8 y offset, pad). A later game's: `tfnt` records (tfnt()), their atlases decoded."""
    c = tsfl(data)
    records = [(si, off) for name, si, off in symbols(c) if name == "tfnt"]
    if records:
        textures = [ttex(c, si, off) for name, si, off in symbols(c) if name == "ttex"]
        found = [tfnt(c, si, off, textures) for si, off in records]
        return {f.name: f for f in found}
    sec, sy = c["section"], c["SYMB"]
    n = struct.unpack_from("<I", sy, 0)[0]
    names = 4 + 12 * n
    out = {}
    for i in range(n):
        _, noff, _, _, off = struct.unpack_from("<HHHHI", sy, 4 + 12 * i)
        f = Font()
        f.name = sy[names + noff:sy.index(b"\0", names + noff)].decode("latin-1")
        nm, tex = struct.unpack_from("<II", sec, off)
        f.texture = _cstr(sec, tex)
        f.hspace, f.vspace, f.base = struct.unpack_from("<bbB", sec, off + 8)
        f.last, f.first, count, iptr, rptr = struct.unpack_from("<HHIII", sec, off + 0xC)
        f.index = list(struct.unpack_from(f"<{f.last - f.first + 1}i", sec, iptr))
        f.recs = []
        for k in range(count):
            code, x, y, w, h, before, after, yoff = struct.unpack_from("<HHHBBbbb", sec, rptr + 12 * k)
            f.recs.append((x, y, w, h, before, after, yoff))
        f.from_top, f.atlas = False, None
        out[f.name] = f
    return out


def tfnt(c, si, off, textures):
    """A later game's `tfnt` record (as that game's font set-up 0x251710 and glyph lookup 0x252AE0 read it): +4.. the
    glyph header, Unite's +0 name, +4 the atlas names (+0xB of them; one handled), +8 s8 horizontal and +9 s8 vertical
    spacing, +0xA u8 base (the line height); then +0xC 256 code ranges (u16 first, u16 last per high byte), +0x14 256
    pages (per high byte: an s32 glyph number per code from the range's first, -1 none), +0x18 12-byte records (+0xB
    the atlas). The paged index is flattened to Unite's first/last/index. The atlas: the `ttex` named as the texture
    lookup 0x2503D8 names it (lowercased, after the last backslash), decoded into f.atlas = (w, h, RGBA). Its glyphs'
    tops are the line's top + y offset (that game's draw 0x2523F0; Unite's: base - h + y offset): f.from_top."""
    rec = c["sections"][si][1]
    sec_of = lambda p: c["sections"][p[0]][1]  # noqa: E731
    f = Font()
    p = _pointer(c, si, off + 4)
    f.name = _cstr(sec_of(p), p[1])
    p = _pointer(c, si, off + 8)
    atlas = _cstr(sec_of(p), p[1])
    f.hspace, f.vspace, f.base, atlases = struct.unpack_from("<bbBB", rec, off + 0xC)
    if atlases > 1:
        raise ValueError(f"font {f.name}: a font of several atlases is not handled")
    f.texture = atlas[atlas.rfind("\\") + 1:].lower()
    ranges, pages, records = _pointer(c, si, off + 0x10), _pointer(c, si, off + 0x18), _pointer(c, si, off + 0x1C)
    used = []
    for high in range(256):
        page = _pointer(c, pages[0], pages[1] + 4 * high, optional=True)
        if page is None:
            continue
        first, last = struct.unpack_from("<HH", sec_of(ranges), ranges[1] + 4 * high)
        lo, hi = max(first, high << 8), min(last, (high << 8) | 0xFF)
        if lo <= hi:
            used.append((first, lo, hi, page))
    f.from_top, f.recs, f.index, f.first, f.last = True, [], [], 0, 0
    if used:
        f.first, f.last = min(u[1] for u in used), max(u[2] for u in used)
        f.index = [-1] * (f.last - f.first + 1)
    for first, lo, hi, page in used:
        for code in range(lo, hi + 1):
            v = struct.unpack_from("<i", sec_of(page), page[1] + 4 * (code - first))[0]
            f.index[code - f.first] = v if v >= 0 else -1
    most = max(f.index, default=-1)
    recs = sec_of(records)
    if records[1] + 12 * (most + 1) > len(recs):
        raise ValueError(f"font {f.name}: damaged glyph records")
    for k in range(most + 1):
        code, x, y, w, h, before, after, yoff = struct.unpack_from("<HHHBBbbb", recs, records[1] + 12 * k)
        f.recs.append((x, y, w, h, before, after, yoff))
    if any(recs[records[1] + 12 * i + 11] for i in f.index if i >= 0):
        raise ValueError(f"font {f.name}: a glyph on another atlas")
    named = [t for t in textures if t.name == f.texture]  # the last of that name, as the C++ findTexture
    if not named:
        raise ValueError(f"font {f.name}: no texture {f.texture}")
    f.atlas = (named[-1].w, named[-1].h, decode(named[-1]))
    return f


def hud_hint_block(data):
    """/DATA/HUDDATA.TRB, symbol "Main" (+0x30, the 13th pointer): the hint box's layout and colours, read by
    FUN_0030AC58 (layout) and FUN_0030B6F8 (colour)."""
    c = tsfl(data)
    sec, sy = c["section"], c["SYMB"]
    off = struct.unpack_from("<I", sy, 4 + 8)[0]  # the only symbol, "Main"
    blk = struct.unpack_from("<I", sec, off + 0x30)[0]
    return struct.unpack_from("<23f", sec, blk)


# ---- images ----

def write_png(path, w, h, rgba):
    raw = b"".join(b"\0" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))

    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))
    with open(path, "wb") as f:
        f.write(png)


def picture(texs, name):
    """A full-screen background: tiles <name>_1.._6 (256, 256, 128 wide; 256 high) in two rows, cut to 640x448
    (the bottom row's last 64 lines are unused:, the 0..0.7 T range)."""
    by = {t.name.lower(): t for t in texs}
    out = bytearray(640 * 448 * 4)
    for i in range(6):
        t = by[f"{name}_{i + 1}.tga".lower()]
        px = decode(t)
        x0, y0 = (0, 256, 512)[i % 3], 256 * (i // 3)
        if t.w > 640 - x0:  # another layout (a wider picture of more tiles): not this one
            raise ValueError(f"{t.name}: a tile wider than the picture")
        rows = min(t.h, 448 - y0)
        blit(out, 640, px[:rows * t.w * 4], t.w, rows, x0, y0)
    return bytes(out)


def crop(rgba, w, x, y, cw, ch):
    return b"".join(rgba[((y + r) * w + x) * 4:((y + r) * w + x + cw) * 4] for r in range(ch))


def blit(dst, dw, src, sw, sh, x, y):
    for r in range(sh):
        o = ((y + r) * dw + x) * 4
        dst[o:o + sw * 4] = src[r * sw * 4:(r + 1) * sw * 4]
