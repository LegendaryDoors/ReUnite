"""console_vars.py <ELF> [--unused] [--grep RE]: Globs of Doom's developer variables: the static initialisers make each with its
name and default (0x115A60 bool, 0x115A40 int, 0x115A20 float: an object of +0 the type, +4 the value, +0x24 the name), and which
functions of the game read or write it, from its code: gp-relative loads (gp 0x3E08F0) and lui pairs. A variable nothing reads
does nothing: what it switched was compiled out. The value's address is what a "!poke" writes (a bool is its first byte).

    python -I games/globs/tools/console_vars.py build/globs/SLUS_218.18
"""
import argparse
import bisect
import csv
import os
import re
import struct

BASE = 0x100000 - 0x80  # an address less its place in the file
GP = 0x3E08F0
CODE = ((0x100000, 0x378100), (0x3AE880, 0x3BD228))
KIND = {0x115A60: "bool", 0x115A40: "int", 0x115A20: "float"}
LOADS = {32: "lb", 36: "lbu", 33: "lh", 37: "lhu", 35: "lw", 49: "lwc1", 55: "ld"}
STORES = {40: "sb", 41: "sh", 43: "sw", 57: "swc1", 63: "sd"}


def signed(v):
    return v - 0x10000 if v & 0x8000 else v


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("elf")
    ap.add_argument("--unused", action="store_true", help="only those nothing reads")
    ap.add_argument("--grep", default=".")
    a = ap.parse_args()
    d = open(a.elf, "rb").read()
    word = lambda x: struct.unpack_from("<I", d, x - BASE)[0]
    here = os.path.dirname(os.path.abspath(__file__))
    starts = sorted(int(r[1], 16) for r in csv.reader(open(os.path.join(here, "..", "recomp", "globs_functions.csv"), encoding="utf-8"))
                    if len(r) > 1 and re.fullmatch(r"0x[0-9a-fA-F]+", r[1]))
    owner = lambda x: starts[max(0, bisect.bisect_right(starts, x) - 1)] if starts else 0

    variables = {}
    lo, hi = CODE[1]
    regs, floats = {}, {}

    def step(x):
        w = word(x)
        op, rs, rt, imm = w >> 26, w >> 21 & 31, w >> 16 & 31, w & 0xFFFF
        if op == 15:
            regs[rt] = imm << 16
        elif op in (8, 9, 25):
            regs[rt] = ((GP if rs == 28 else regs.get(rs, 0) if rs else 0) + signed(imm)) & 0xFFFFFFFF
        elif op == 13:
            regs[rt] = (regs.get(rs, 0) if rs else 0) | imm
        elif op == 17 and rs == 4:
            floats[w >> 11 & 31] = regs.get(rt, 0) if rt else 0
        elif op == 0 and rt == 0 and w & 63 in (33, 37, 45):
            regs[w >> 11 & 31] = regs.get(rs, 0) if rs else 0
        return w

    for x in range(lo, hi, 4):
        w = step(x)
        if w >> 26 == 3 and (w & 0x3FFFFFF) << 2 in KIND:
            step(x + 4)  # its delay slot
            kind = KIND[(w & 0x3FFFFFF) << 2]
            o = regs.get(5, 0) - BASE
            name = d[o:d.index(b"\0", o)].decode("latin-1")
            value = regs.get(6, 0)
            if kind == "float":
                value = round(struct.unpack("<f", struct.pack("<I", floats.get(12, 0)))[0], 4)
            elif value & 0x80000000:
                value -= 1 << 32
            variables[regs.get(4, 0) + 4] = [kind, name, value, set(), set()]

    for lo, hi in CODE:
        high = {}
        for x in range(lo, hi, 4):
            w = word(x)
            op, rs, rt, imm = w >> 26, w >> 21 & 31, w >> 16 & 31, w & 0xFFFF
            base = GP if rs == 28 else high.get(rs)
            if op in LOADS or op in STORES:
                if base is not None and (v := variables.get((base + signed(imm)) & 0xFFFFFFFF)):
                    v[4 if op in STORES else 3].add(owner(x))
                if op in LOADS and op != 49:
                    high.pop(rt, None)
            elif op == 15:
                high[rt] = imm << 16
            elif op in (8, 9, 25):
                if base is not None:
                    high[rt] = (base + signed(imm)) & 0xFFFFFFFF
                else:
                    high.pop(rt, None)
            elif op == 0 and w >> 11 & 31:
                high.pop(w >> 11 & 31, None)
            if op == 0 and w & 63 == 8 and rs == 31:  # jr ra: a function's end
                high = {}
    want = re.compile(a.grep, re.I)
    shown = [(addr, v) for addr, v in variables.items() if want.search(v[1]) and not (a.unused and v[3])]
    for addr, (kind, name, value, reads, writes) in sorted(shown, key=lambda i: (not i[1][3], i[1][1])):
        where = " ".join("%x" % f for f in sorted(reads)[:7]) + (" .." if len(reads) > 7 else "")
        print("%-5s %-34s = %-7s @%x  %s%s" % (kind, name, value, addr, "read by " + where if reads else "read by nothing",
                                             "; written by " + " ".join("%x" % f for f in sorted(writes)[:4]) if writes else ""))
    print("%d variables, %d read by the game's code" % (len(variables), sum(bool(v[3]) for v in variables.values())))


if __name__ == "__main__":
    main()
