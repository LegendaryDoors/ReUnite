"""Lists the places where Globs of Doom's code reads a field of a global object.

CodeWarrior loads a global object's pointer from small data (`lw rX, <offset>(gp)`) and then a field through it
(`lw/lb/lbu/lh/lhu/lwc1 rY, <field>(rX)`, or a store). This finds every such pair within a few instructions, the
register unchanged between them, and prints the function (from the map) and the access.

    python -I games/globs/tools/field_readers.py build/globs/SLUS_218.18 --gp-offset -0x7500 --field 0x14
"""
import argparse
import bisect
import csv
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from class_names import Image  # noqa: E402

LOADS = {0x20: 'lb', 0x24: 'lbu', 0x21: 'lh', 0x25: 'lhu', 0x23: 'lw', 0x31: 'lwc1', 0x37: 'ld',
         0x28: 'sb', 0x29: 'sh', 0x2B: 'sw', 0x39: 'swc1', 0x3F: 'sd'}
CODE = [(0x100000, 0x378100), (0x3AE880, 0x3BD228)]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('elf')
    parser.add_argument('--gp-offset', required=True, help='the global pointer\'s offset from gp (e.g. -0x7500)')
    parser.add_argument('--field', required=True, help='the field\'s offset (e.g. 0x14)')
    parser.add_argument('--vcall', action='store_true',
                        help='the field is a vtable slot: find `lw v, 0(ptr)` then `lw t, <field>(v)` (a virtual call)')
    parser.add_argument('--window', type=int, default=8, help='instructions after the pointer load to look at')
    parser.add_argument('--map', default=os.path.join('games', 'globs', 'recomp', 'globs_functions.csv'))
    args = parser.parse_args()
    image = Image(args.elf)
    gp_offset = int(args.gp_offset, 16) & 0xFFFF
    field = int(args.field, 16)

    starts = []
    with open(args.map, newline='') as f:
        for row in csv.DictReader(f):
            starts.append((int(row['Start'], 16), row['Name']))
    starts.sort()
    keys = [s for s, _ in starts]

    def owner(pc):
        i = bisect.bisect_right(keys, pc) - 1
        return f'{starts[i][1]}' if i >= 0 else '?'

    hits = 0
    for lo, hi in CODE:
        for pc in range(lo, hi, 4):
            insn = image.word(pc)
            if insn is None or insn >> 26 != 0x23 or (insn >> 21) & 31 != 28 or insn & 0xFFFF != gp_offset:
                continue
            reg = (insn >> 16) & 31
            vreg = None  # --vcall: the register holding the vtable
            for k in range(1, args.window + 1):
                nxt = image.word(pc + 4 * k)
                if nxt is None:
                    break
                op, rs, rt = nxt >> 26, (nxt >> 21) & 31, (nxt >> 16) & 31
                if args.vcall and op == 0x23 and rs == reg and nxt & 0xFFFF == 0:
                    vreg = rt
                    continue
                if args.vcall and vreg is not None and op == 0x23 and rs == vreg and nxt & 0xFFFF == field:
                    print(f'{pc + 4 * k:#08x} vcall {owner(pc)}')
                    hits += 1
                    break
                if not args.vcall and op in LOADS and rs == reg and nxt & 0xFFFF == field:
                    print(f'{pc + 4 * k:#08x} {LOADS[op]:4} {owner(pc)}')
                    hits += 1
                    break
                # the pointer register overwritten: stop
                writes = rt if op not in (0, 0x2B, 0x28, 0x29, 0x39, 0x3F, 0x04, 0x05) else ((nxt >> 11) & 31 if op == 0 else None)
                if writes == reg:
                    break
    print(f'# {hits} accesses')


if __name__ == '__main__':
    main()
