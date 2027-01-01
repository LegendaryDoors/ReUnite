"""cheat_codes.py <globs image>: the codes of the Hub's CHEATS page (Upgrade Machine), from the disc: /DATA/CHEATS/CHEATS.TRB,
symbol CheatGlobal (+0 the entries, 0x20 bytes each, +4 their count): five digits as words, +0x14 a number of the cheat's (the
concept art it unlocks; -1: none), +0x18 the string shown when it is accepted (/DATA/LOCALE/ENG.TRB). The page shows no digits but five wheels of faces: --faces prints those,
as a player dials them. Run with python -I."""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "launcher"))
import ttl  # noqa: E402

# The faces of the page's wheels, by digit.
FACES = ("SpongeBob", "Plankton", "Jimmy", "Beautiful Gorgeous", "Tak", "Traloc", "Zim", "Dib", "Danny", "Technus")


def strings(disc, path="/DATA/LOCALE/ENG.TRB"):
    c = ttl.tsfl(disc.read(path))
    _, si, off = next(s for s in ttl.symbols(c) if s[0] == "LocaleStrings")
    count = struct.unpack_from("<I", c["sections"][si][1], off)[0]
    ts, table = ttl._pointer(c, si, off + 4)
    out = []
    for i in range(count):
        s, at = ttl._pointer(c, ts, table + 4 * i)
        data = c["sections"][s][1]
        end = at
        while data[end:end + 2] != b"\0\0":
            end += 2
        out.append(data[at:end].decode("utf-16le", "replace"))
    return out


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    disc = ttl.Disc(sys.argv[1])
    text = strings(disc)
    c = ttl.tsfl(disc.read("/DATA/CHEATS/CHEATS.TRB"))
    _, si, off = next(s for s in ttl.symbols(c) if s[0] == "CheatGlobal")
    es, entries = ttl._pointer(c, si, off)
    count = struct.unpack_from("<I", c["sections"][si][1], off + 4)[0]
    for i in range(count):
        *digits, art, said, last = struct.unpack_from("<5I i 2I", c["sections"][es][1], entries + 0x20 * i)
        if "--faces" in sys.argv:
            print("%-62s %s" % (", ".join(FACES[d] for d in digits), text[said] if said < len(text) else said))
            continue
        print("%2d  %s  %3d %d  %s" % (i, "".join(map(str, digits)), art, last, text[said] if said < len(text) else said))


if __name__ == "__main__":
    main()
