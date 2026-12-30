"""Prints a vtable of Globs of Doom slot by slot, or finds the vtables that hold a function.

CodeWarrior's vtables are {0, 0, methods...}; an object with two (an XUI element: the widget's at +0, the XUI
interface's at +0x54) has the second right after the first's methods, at the first + 0x5C for XUI's classes.

    python -I games/globs/tools/vtable_slots.py build/globs/SLUS_218.18 0x3D6090 [--count 90]
    python -I games/globs/tools/vtable_slots.py build/globs/SLUS_218.18 --holding 0x1489A0

--holding lists every word in the data that is the function's address, with the start of the vtable it is in (the
nearest {0, 0} pair before it) and its offset from there.
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from class_names import Image, VTABLE_RANGE  # noqa: E402

CODE = (0x100000, 0x3BD228)


def vtable_start(image, address):
    """The nearest {0, 0} pair at or before `address` (a CodeWarrior vtable's head)."""
    at = address & ~3
    while at >= VTABLE_RANGE[0]:
        if image.word(at) == 0 and image.word(at + 4) == 0:
            return at
        at -= 4
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('elf')
    parser.add_argument('vtable', nargs='?', help='the vtable (hex)')
    parser.add_argument('--count', type=int, default=80, help='slots to print (default 80)')
    parser.add_argument('--holding', help='a function (hex): the vtables that hold it')
    args = parser.parse_args()
    image = Image(args.elf)
    if args.holding:
        target = int(args.holding, 16)
        for at in range(VTABLE_RANGE[0], VTABLE_RANGE[1], 4):
            if image.word(at) == target:
                start = vtable_start(image, at)
                where = f'vtable {start:#08x} +{at - start:#x}' if start is not None else 'no vtable head before it'
                print(f'{at:#08x}: {where}')
        return
    if not args.vtable:
        parser.error('a vtable or --holding')
    base = int(args.vtable, 16)
    for i in range(args.count):
        word = image.word(base + 4 * i)
        if word is None:
            break
        note = ' (code)' if CODE[0] <= word < CODE[1] else ''
        print(f'+{4 * i:#05x} {word:#010x}{note}')


if __name__ == '__main__':
    main()
