"""Names Globs of Doom's vtables by their Toshi class.

The game has no RTTI. Its classes are Toshi's own class objects: a static initialiser (the begin/end list at
0x3BD230-0x3BD79C) calls TClass_Register 0x295D10(class, name, parent, create, ...) for each, and a class's vtable
({0, 0, methods...}) holds at +8 a getter `lui v0,hi; jr ra; addiu v0,v0,lo` that returns the class object. This reads
both from the ELF and prints one line per vtable: its address, the class object, the class name and its parents. An XUI
class's getter sits in its second vtable (the XUI interface's, at the object's +0x54) behind a thunk: such a class is
listed by its first vtable, the one at the object's +0 (what a run's log shows), with the second named after it.

    python -I games/globs/tools/class_names.py build/globs/SLUS_218.18 [--grep State] [--vtable 0x3BE1C0 ...]
    python -I games/globs/tools/class_names.py build/globs/SLUS_218.18 --log <run>/stderr.log

--log prints a run's REUNITE_PACING_LOG=1 lines ("[pacing] top state 0x... ...") with the class of each top state, and
the "[options]" lines between them.
"""
import argparse
import re
import struct
import sys

REGISTER = 0x295D10
INIT_LIST = (0x3BD230, 0x3BD79C)
GP = 0x3E08F0
VTABLE_RANGE = (0x378100, 0x3D8F00)  # the data after the EE code (the vtables lie in it)


class Image:
    def __init__(self, path):
        data = open(path, 'rb').read()
        if data[:4] != b'\x7fELF':
            sys.exit(f'{path}: not an ELF')
        phoff, = struct.unpack_from('<I', data, 0x1C)
        phentsize, phnum = struct.unpack_from('<HH', data, 0x2A)
        self.segments = []
        for i in range(phnum):
            p_type, p_offset, p_vaddr, _, p_filesz, _, _, _ = struct.unpack_from('<8I', data, phoff + i * phentsize)
            if p_type == 1 and p_filesz:
                self.segments.append((p_vaddr, p_vaddr + p_filesz, p_offset))
        self.data = data

    def word(self, address):
        for start, end, offset in self.segments:
            if start <= address and address + 4 <= end:
                return struct.unpack_from('<I', self.data, offset + address - start)[0]
        return None

    def cstring(self, address, limit=96):
        out = bytearray()
        for start, end, offset in self.segments:
            if start <= address < end:
                at = offset + address - start
                while len(out) < limit and at < len(self.data) and self.data[at]:
                    out.append(self.data[at])
                    at += 1
                return out.decode('latin-1') if 0 < len(out) < limit else None
        return None


def sext16(value):
    return value - 0x10000 if value & 0x8000 else value


def registrations(image):
    """(class, name pointer, parent) for every TClass_Register call in the static initialisers."""
    found = []
    for entry in range(INIT_LIST[0], INIT_LIST[1], 4):
        pc = image.word(entry)
        if pc is None:
            continue
        regs = {0: 0, 28: GP}
        pending = None  # a jal whose delay slot is still to run
        for _ in range(4096):
            insn = image.word(pc)
            if insn is None:
                break
            op, rs, rt, rd = insn >> 26, (insn >> 21) & 31, (insn >> 16) & 31, (insn >> 11) & 31
            imm = insn & 0xFFFF
            funct = insn & 0x3F
            if op == 0x0F:
                regs[rt] = (imm << 16) & 0xFFFFFFFF
            elif op == 0x09:
                regs[rt] = (regs[rs] + sext16(imm)) & 0xFFFFFFFF if regs.get(rs) is not None else None
            elif op == 0x0D:
                regs[rt] = regs[rs] | imm if regs.get(rs) is not None else None
            elif op == 0 and funct in (0x21, 0x25, 0x2D) and (rt == 0 or rs == 0):  # move
                source = rs if rt == 0 else rt
                regs[rd] = regs.get(source)
            elif op == 0 and funct == 0x08:  # jr: the initialiser's end (after its delay slot)
                if pending:
                    break
                pending = 'end'
                pc += 4
                continue
            elif op == 0x03:
                pending = ('call', ((pc & 0xF0000000) | ((insn & 0x3FFFFFF) << 2)))
                pc += 4
                continue
            else:
                # anything else that writes a register forgets it (loads, arithmetic)
                if op == 0:
                    regs.pop(rd, None)
                elif op not in (0x2B, 0x3F, 0x29, 0x28, 0x39, 0x1F, 0x04, 0x05):
                    regs.pop(rt, None)
            regs[0] = 0
            if pending == 'end':
                break
            if pending:
                _, target = pending
                if target == REGISTER:
                    found.append((regs.get(4), regs.get(5), regs.get(6)))
                for r in (2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 31):
                    regs.pop(r, None)
                pending = None
            pc += 4
    return found


def class_getter(image, address):
    """The class object a `lui v0,hi; jr ra; addiu v0,v0,lo` getter returns (None for anything else). An XUI class's
    getter is reached through its second vtable (the XUI interface's, at the object's +0x54), whose slot is a thunk
    `j getter; addiu a0,a0,-0x54`: followed."""
    a, b = image.word(address), image.word(address + 4)
    if a is not None and b is not None and a >> 26 == 0x02 and b >> 16 == 0x2484:
        address = (address & 0xF0000000) | ((a & 0x3FFFFFF) << 2)
    a, b, c = image.word(address), image.word(address + 4), image.word(address + 8)
    if None in (a, b, c):
        return None
    if a >> 16 != 0x3C02 or b != 0x03E00008 or c >> 16 != 0x2442:
        return None
    return ((a & 0xFFFF) << 16) + sext16(c & 0xFFFF) & 0xFFFFFFFF


# An XUI element's first vtable (the widget's, at the object's +0) is 0x5C bytes, its second right after it.
XUI_INTERFACE_VTABLE = 0x5C


def is_thunk(image, address):
    a, b = image.word(address), image.word(address + 4)
    return a is not None and b is not None and a >> 26 == 0x02 and b >> 16 == 0x2484


def primary_vtable(image, address):
    """For a second (XUI interface) vtable, whose class getter is a thunk: the object's first vtable before it (what
    the object's +0 holds); else the vtable itself."""
    getter = image.word(address + 8)
    if getter is not None and is_thunk(image, getter):
        first = address - XUI_INTERFACE_VTABLE
        if image.word(first) == 0 and image.word(first + 4) == 0:
            return first
    return address


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('elf')
    parser.add_argument('--grep', help='only classes whose name matches this regular expression')
    parser.add_argument('--vtable', nargs='*', default=[], help='only these vtables (hex)')
    parser.add_argument('--log', help="a run's stderr.log: its [pacing] lines with each top state's class")
    parser.add_argument('--slot', action='append', default=[],
                        help='also print the method at this vtable offset (hex, e.g. 0x28: a state\'s create)')
    args = parser.parse_args()
    image = Image(args.elf)

    classes = {}
    for cls, name_ptr, parent in registrations(image):
        if cls is None or name_ptr is None:
            continue
        classes[cls] = (image.cstring(name_ptr) or f'?{name_ptr:#x}', parent)

    def lineage(cls):
        names = []
        seen = set()
        while cls in classes and cls not in seen:
            seen.add(cls)
            names.append(classes[cls][0])
            cls = classes[cls][1]
        return names

    if args.log:
        named = {}
        for address in range(VTABLE_RANGE[0], VTABLE_RANGE[1] - 8, 4):
            if image.word(address) == 0 and image.word(address + 4) == 0:
                getter = image.word(address + 8)
                if getter is not None and 0x100000 <= getter < 0x378100:
                    cls = class_getter(image, getter)
                    if cls in classes:
                        named[primary_vtable(image, address)] = classes[cls][0]
        # PS2X_GS_FLIP_STATS=1 prints a rate line every 2 s: its count dates each state (seconds since the first) and the
        # new images/s seen while it was on top are summarised under it.
        pacing = re.compile(r'\[pacing\] top state 0x([0-9A-Fa-f]+)')
        flip = re.compile(r'\[gs\] ([\d.]+) fields/s, ([\d.]+) new images/s')
        stats = 0
        rates = []

        def summary():
            if rates:
                ordered = sorted(rates)
                print(f'      new images/s {ordered[0]:.1f}..{ordered[-1]:.1f} (median {ordered[len(ordered) // 2]:.1f}, '
                      f'{len(rates)} samples)')
            rates.clear()

        for line in open(args.log, 'rb').read().decode('utf-8', 'replace').splitlines():
            m = pacing.search(line)
            f = flip.search(line)
            if m:
                summary()
                vtable = int(m.group(1), 16)
                name = named.get(vtable, '(none)' if vtable == 0 else '?')
                print(f'~{stats * 2:4d} s {line.strip()[len("[pacing] "):]}  {name}')
            elif f:
                stats += 1
                rates.append(float(f.group(2)))
            elif line.startswith('[options]'):
                print('    ' + line.strip())
        summary()
        return

    wanted = {int(v, 16) for v in args.vtable}
    rows = []
    for address in range(VTABLE_RANGE[0], VTABLE_RANGE[1] - 8, 4):
        if image.word(address) != 0 or image.word(address + 4) != 0:
            continue
        getter = image.word(address + 8)
        if getter is None or not 0x100000 <= getter < 0x378100:
            continue
        cls = class_getter(image, getter)
        if cls is None or cls not in classes:
            continue
        primary = primary_vtable(image, address)
        if wanted and address not in wanted and primary not in wanted:
            continue
        names = lineage(cls)
        if args.grep and not re.search(args.grep, names[0]):
            continue
        rows.append((primary, address, cls, names))
    print(f'# {len(classes)} classes registered, {len(rows)} vtables listed')
    slots = [int(s, 16) for s in args.slot]
    for primary, address, cls, names in rows:
        # A slot's offset is from the object's vtable (+0), as the game's calls take it.
        methods = ''.join(f' +{s:#x}={image.word(primary + s) or 0:#08x}' for s in slots)
        second = f' (XUI interface vtable {address:#08x})' if primary != address else ''
        print(f'{primary:#08x} class {cls:#08x}{methods} {" < ".join(names)}{second}')


if __name__ == '__main__':
    main()
