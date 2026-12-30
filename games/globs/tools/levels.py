"""levels.py <globs image>: the level table the game loads at start (/DATA/LEVELS.TRB, symbol LevelsMain; the
application's +0x14 table, *(0x3D8F34)+0x14), the list its developer level select (ADebugLevelSelectMenu, page 10 of
the main menu) shows. +0 the count, +4 a pointer to the entries, 0x48 bytes each: +0x00 the name, +0x04 the folder,
+0x08 the .lev file, +0x38 listed in the level select (the set-up 0x1470F0 counts and lists those). Prints each entry's
index, row in the list (- when not listed), name, folder and .lev; the words at +0x0C..+0x44 with --words.

The list's Cross (0x147430) looks the name up by the chosen *row* (0x105A70(levels, row)), not by the row's entry, so
a row after an entry not listed would start another level: the output says whether any listed entry follows one that
is not. Run with python -I.
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "launcher"))
import ttl  # noqa: E402

ENTRY = 0x48


def text(c, si, off):
    """The C string a relocated pointer at section si's off points at, or '' for none."""
    p = ttl._pointer(c, si, off, optional=True)
    if p is None:
        return ""
    sec, at = p
    data = c["sections"][sec][1]
    return data[at:data.index(b"\0", at)].decode("latin-1")


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    words = "--words" in sys.argv
    disc = ttl.Disc(sys.argv[1])
    c = ttl.tsfl(disc.read("/DATA/LEVELS.TRB"))
    found = [s for s in ttl.symbols(c) if s[0] == "LevelsMain"]
    if not found:
        sys.exit("no LevelsMain in LEVELS.TRB")
    _, si, off = found[0]
    data = c["sections"][si][1]
    count = struct.unpack_from("<I", data, off)[0]
    esec, eoff = ttl._pointer(c, si, off + 4)
    entries = c["sections"][esec][1]
    row, gap, misplaced = 0, False, []
    print(f"{count} entries")
    for i in range(count):
        at = eoff + i * ENTRY
        listed = struct.unpack_from("<I", entries, at + 0x38)[0] != 0
        name, folder, lev = (text(c, esec, at + o) for o in (0x00, 0x04, 0x08))
        shown = str(row) if listed else "-"
        if listed:
            if gap:
                misplaced.append(name)
            row += 1
        else:
            gap = True
        line = f"{i:3} row {shown:>3}  {name:28} {folder:24} {lev}"
        if words:
            line += "  " + " ".join(f"{struct.unpack_from('<I', entries, at + o)[0]:x}" for o in range(0x0C, ENTRY, 4))
        print(line)
    print(f"{row} listed;", "listed entries after an unlisted one (their rows start another level): " +
          ", ".join(misplaced) if misplaced else "no listed entry follows an unlisted one")


if __name__ == "__main__":
    main()
