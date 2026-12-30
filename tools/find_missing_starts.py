#!/usr/bin/env python3
"""Function starts the function map lacks: code reached only through function pointers.

The recompiler can only call code that starts a function in its table. Ghidra finds functions from direct calls, and
the exporter's gap filling attaches anything else to the function before it, so a routine that is only ever reached
through a pointer (a vtable entry, a callback table, an address built with lui/addiu) ends up inside another
function and an indirect call to it fails at run time ("[guest-branch:missing-target] kind=IndirectCall").

This scans the ELF for "stranded" blocks: code that follows an unconditional transfer (jr, or a j that tail-calls
another function) plus its delay slot and any nop padding, is not a function start in generated/<game> and is not the
target of any branch or call. Such a block is reported as a missing function start when something refers to it: a
word in the data part of the image (vtables, jump tables) or an address built in code with lui + addiu/ori. Blocks
nothing refers to are counted but not listed (dead code; use --all to list them too).

It also reports "pointed-at" starts: a code address held in a data table or built in code that is not a function
start and is not the target of any branch or call, when it begins with a stack-frame prologue (addiu sp, sp, -n), or
lies in no function at all (a gap: 0x11D6A8, AFreeCamera's three-instruction GetClass, was folded into neither
neighbour; unless it is a case label of a switch in the gap, or padding, or code the instruction before runs into),
or sits in a pointer table that is a vtable rather than a switch's jump table. The two kinds of table look
alike; a jump table is addressed by the function that owns the case labels (lui + lw/addiu of the table's address
inside that function) and every entry lies inside it, whereas a vtable's entries are starts of many functions and no
function addresses the table that way. --tables lists the jump-table entries too, for a look by hand. The stranded
rule alone misses pointed-at starts when the function before them ends in something other than jr/j + delay slot
(such as the destructor 0x2D91C0, vtable entry at 0x46FC00, after an epilogue fragment "addiu sp,sp,0x20; nop").

The code is the image from 0x100000 to the map's last function end, the data everything after it (a GCC executable's
.text, then its data), unless the game's game.json names its "code_ranges": a CodeWarrior executable keeps code, VU
microcode and data in one section, and then only those ranges are read as instructions and everything else in the
image as data. --from-ghidra takes the function starts and ends from the Ghidra export
(ghidra_function_entries.csv) instead of generated/<game>, for a game not yet recompiled; --align 16 lists only the
starts on 16 bytes (CodeWarrior's functions).

Usage: python -I tools/find_missing_starts.py [--game <game>] [--elf <ELF>] [--out <list file>] [--all] [--from-ghidra]
[--align N]
Then: tools\\ghidra\\Run-GhidraHeadless.ps1 -Step functions -List <list file> -Game <game>; -Step export -Game <game>;
tools/ghidra_functions.py --game <game>; tools/generate.py --game <game>. The ELF defaults to the one tools/generate.py
extracted (build/<game>/<its executable>), the list to build/ghidra/missing_starts.txt (build/ghidra/<game>/ for a game
other than Unite).
"""
from __future__ import annotations

import argparse
import bisect
import csv
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import games  # noqa: E402


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--game", choices=sorted(games.GAMES), default="unite")
    parser.add_argument("--elf", type=Path)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--all", action="store_true", help="also list stranded blocks nothing refers to")
    parser.add_argument("--tables", action="store_true",
                        help="also list the switch jump-table entries (case labels, not function starts), separately")
    parser.add_argument("--case-label-starts", action="store_true",
                        help="list the map's function starts that are switch case labels instead (for -Step unfunctions)")
    parser.add_argument("--explain", type=lambda s: int(s, 16), default=None, metavar="HEX",
                        help="print how this code address is classified (sets it belongs to, its table, the decision)")
    parser.add_argument("--from-ghidra", action="store_true",
                        help="function starts and ends from the Ghidra export (ghidra_function_entries.csv), not generated/")
    parser.add_argument("--align", type=int, default=4, metavar="N",
                        help="list only starts on N bytes (CodeWarrior starts functions on 16: in code Ghidra never "
                             "disassembled, the case labels of a switch whose function is missing too are not on 16)")
    args = parser.parse_args()
    args.elf = args.elf or Path(games.extracted_elf(args.game))
    args.out = args.out or Path(games.ghidra_out(args.game)) / "missing_starts.txt"

    elf = args.elf.read_bytes()
    e_phoff = struct.unpack_from("<I", elf, 0x1C)[0]
    e_phentsize, e_phnum = struct.unpack_from("<HH", elf, 0x2A)
    image = None
    for i in range(e_phnum):
        p_type, p_offset, p_vaddr, _p_paddr, p_filesz = struct.unpack_from("<IIIII", elf, e_phoff + i * e_phentsize)
        if p_type == 1 and p_vaddr == 0x100000:
            image = (p_offset, p_filesz)
    if image is None:
        print("no PT_LOAD segment at 0x100000", file=sys.stderr)
        return 1
    file_offset, file_size = image
    file_lo, file_hi = 0x100000, 0x100000 + file_size

    ends: dict[int, int] = {}
    if args.from_ghidra:
        # Ghidra's own function list: Start, End (exclusive), Size, Block, Name.
        with (Path(games.ghidra_out(args.game)) / "ghidra_function_entries.csv").open(newline="", encoding="utf-8-sig") as handle:
            for row in csv.reader(handle):
                try:
                    ends[int(row[0], 16)] = int(row[1], 16)
                except (ValueError, IndexError):
                    continue
        all_starts = set(ends)
    else:
        header = (ROOT / "generated" / args.game / "ps2_recompiled_functions.h").read_text(encoding="utf-8")
        all_starts = set(int(m, 16) for m in re.findall(r"void sub_([0-9A-Fa-f]{8})_0x", header))
        with Path(games.function_map(args.game)).open(newline="", encoding="utf-8-sig") as handle:
            for row in csv.reader(handle):
                try:
                    ends[int(row[1], 16)] = int(row[2], 16)
                except (ValueError, IndexError):
                    continue
    code_ranges = games.code_ranges(args.game) or [(0x100000, max(ends.values()))]
    # The image outside the code: what is scanned for code addresses (vtables, jump tables, callback lists).
    data_ranges = []
    cursor = file_lo
    for lo, hi in code_ranges + [(file_hi, file_hi)]:
        if lo > cursor:
            data_ranges.append((cursor, lo))
        cursor = max(cursor, hi)

    def in_code(address: int) -> bool:
        return any(lo <= address < hi for lo, hi in code_ranges)

    starts = sorted(s for s in all_starts if in_code(s))
    start_set = set(starts)
    text_lo, text_hi = code_ranges[0][0], code_ranges[-1][1]
    count = (text_hi - text_lo) // 4
    words = struct.unpack_from(f"<{count}I", elf, file_offset + text_lo - file_lo)
    # Each code range as [first, last) indexes into words.
    code_spans = [((lo - text_lo) // 4, (hi - text_lo) // 4) for lo, hi in code_ranges]

    def read32(address: int) -> int:
        return struct.unpack_from("<I", elf, file_offset + address - file_lo)[0]

    def owner(pc: int) -> int | None:
        i = bisect.bisect_right(starts, pc) - 1
        return starts[i] if i >= 0 else None

    # Every branch, call and in-function jump target in the text. A j from another function is a tail call: its target
    # starts a function, and is not counted (a thunk's "j <method>" into a method a vtable also holds: Ghidra can take
    # the j for a jump inside the thunk, and the method into the thunk's body).
    targets: set[int] = set()
    jumps: dict[int, list[int]] = {}
    calls: dict[int, list[int]] = {}
    for i in (i for first, last in code_spans for i in range(first, last)):
        ins = words[i]
        pc = text_lo + i * 4
        op = ins >> 26
        if op == 2:
            jumps.setdefault(((pc + 4) & 0xF0000000) | ((ins & 0x3FFFFFF) << 2), []).append(pc)
        elif op == 3:
            t = ((pc + 4) & 0xF0000000) | ((ins & 0x3FFFFFF) << 2)
            targets.add(t)
            calls.setdefault(t, []).append(pc)
        elif op in (1, 4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) or (op in (0x11, 0x12) and ((ins >> 21) & 31) == 8):
            off = ins & 0xFFFF
            off = off - 0x10000 if off & 0x8000 else off
            targets.add(pc + 4 + off * 4)
    for target, pcs in jumps.items():
        if any(owner(pc) == owner(target) for pc in pcs):
            targets.add(target)

    # Code addresses held in the data part of the image, and built in code with lui + addiu/ori.
    data_refs: dict[int, list[int]] = {}
    for lo, hi in data_ranges:
        for address in range(lo & ~3, hi - 3, 4):
            w = read32(address)
            if (w & 3) == 0 and in_code(w):
                data_refs.setdefault(w, []).append(address)
    built_refs: dict[int, list[int]] = {}
    # Addresses of data built in code, by the pc of the lui: materialized with lui + addiu/ori (a vtable pointer about
    # to be stored into an object), or loaded through the register as a switch reads its jump table (lui v0,
    # %hi(table); addu v0, v0, index; lw v0, %lo(table)(v0)); only the latter is evidence of a jump table.
    built_data_refs: dict[int, list[int]] = {}
    loaded_data_refs: dict[int, list[int]] = {}
    load_ops = (0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x37, 0x1E)
    store_ops = (0x28, 0x29, 0x2A, 0x2B, 0x2E, 0x3F, 0x1F)
    def in_data(address: int) -> bool:
        return file_lo <= address < file_hi and not in_code(address)

    for i, last in ((i, last) for first, last in code_spans for i in range(first, last)):
        ins = words[i]
        if (ins >> 26) != 0x0F:
            continue
        reg = (ins >> 16) & 31
        hi = ins & 0xFFFF
        materialized = None  # the address once addiu/ori completed it (a later load through the register reads it)
        for k in range(1, 14):
            if i + k >= last:
                break
            n = words[i + k]
            op = n >> 26
            base = (n >> 21) & 31
            rt = (n >> 16) & 31
            if op in (9, 0x0D) and base == reg and materialized is None:
                lo = n & 0xFFFF
                if op == 9:
                    lo = lo - 0x10000 if lo & 0x8000 else lo
                    a = ((hi << 16) + lo) & 0xFFFFFFFF
                else:
                    a = (hi << 16) | lo
                if (a & 3) == 0 and in_code(a):
                    built_refs.setdefault(a, []).append(text_lo + i * 4)
                    break
                if in_data(a):
                    built_data_refs.setdefault(a, []).append(text_lo + i * 4)
                    materialized = a
                    reg = rt
                    continue
                break
            if op in load_ops and base == reg:
                lo = n & 0xFFFF
                lo = lo - 0x10000 if lo & 0x8000 else lo
                a = ((materialized if materialized is not None else (hi << 16)) + lo) & 0xFFFFFFFF
                if in_data(a):
                    built_data_refs.setdefault(a, []).append(text_lo + i * 4)
                    loaded_data_refs.setdefault(a, []).append(text_lo + i * 4)
                break
            if op in store_ops and base == reg:
                break
            # addu rd, index, reg (either order) keeps the address in rd (a jump table: the index is added, the %lo
            # comes with the load or was added already)
            if op == 0 and (n & 0x3F) in (0x21, 0x2D) and (base == reg or rt == reg):
                reg = (n >> 11) & 31
                continue
            if (rt == reg and op in (0x0F, 9, 0x0D, 0x23, 0x24, 0x25, 0x27, 0x37, 0x1E)) or (op == 0 and ((n >> 11) & 31) == reg):
                break  # the register is overwritten first

    # Stranded blocks.
    stranded: dict[int, str] = {}
    for first, last in code_spans:
        i = first
        while i < last - 2:
            ins = words[i]
            pc = text_lo + i * 4
            is_jr = (ins >> 26) == 0 and (ins & 0x3F) == 8
            tail = False
            if (ins >> 26) == 2:
                # A j to another function's start, or into another function (a tail call whose target Ghidra took into
                # the calling function's body).
                t = ((pc + 4) & 0xF0000000) | ((ins & 0x3FFFFFF) << 2)
                tail = (t in start_set or owner(t) != owner(pc)) and owner(pc) != t
            if is_jr or tail:
                j = i + 2
                while j < last and words[j] == 0:
                    j += 1
                a = text_lo + j * 4
                # A block that begins by popping a stack frame (addiu sp, sp, +n) is a dead epilogue fragment, never a
                # function start, even when a data word equals its address (a pair of 16-bit values such as
                # 0x00180010).
                epilogue = j < last and (words[j] >> 16) == 0x27BD and not words[j] & 0x8000
                if j < last and a not in start_set and a not in targets and not epilogue:
                    stranded[a] = "jr-ra" if ins == 0x03E00008 else ("jr-reg" if is_jr else "j-tail")
                i = j
            else:
                i += 1

    # Pointed-at starts: code addresses in data tables or built in code that are not starts, not branch targets, and
    # look like a function (stack-frame prologue) or sit in a table of code pointers.
    def is_code_word(address: int) -> bool:
        if not in_data(address) or address + 4 > file_hi:
            return False
        w = read32(address)
        return (w & 3) == 0 and in_code(w)

    def ends_block(w: int) -> bool:
        op = w >> 26
        return (op == 0 and (w & 0x3F) == 8) or op == 2 or (op == 4 and (w >> 16) & 0x3FF == 0)  # jr, j, b

    def after_block_end(a: int) -> bool:
        # Nothing runs into a: before it (past any nop padding) is the start of a code range, an unconditional jump
        # or branch, or the delay slot of one.
        q = a - 4
        while in_code(q) and read32(q) == 0:
            q -= 4
        if not in_code(q):
            return True
        return ends_block(read32(q)) or (in_code(q - 4) and ends_block(read32(q - 4)))

    def inside_function(pc: int) -> bool:
        start = owner(pc)
        return start is not None and pc < ends.get(start, start)

    def table_bounds(holder: int) -> tuple[int, int]:
        # The run of code pointers around the holder, cut at every address a switch loads from: two switches' tables
        # often sit back to back (0x442990 and 0x442C40, three functions between them).
        lo = holder
        while is_code_word(lo - 4):
            lo -= 4
        hi = holder + 4
        while is_code_word(hi):
            hi += 4
        cuts = [address for address in range(lo + 4, hi, 4) if address in loaded_data_refs]
        for cut in cuts:
            if cut <= holder:
                lo = cut
            elif cut > holder:
                hi = cut
                break
        return lo, hi

    def table_is_jump_table(lo: int, hi: int, function: int) -> bool:
        # A switch loads its table through a register (lui + addu + lw); its case labels lie in the function that
        # does the loading or in the few map functions right after it, when the map split the switch's body
        # (0x188EA8 dispatches into 0x188F08; a 59-case switch at 0x1021BC has labels in 0x1021D8 and 0x102288).
        entries = [read32(address) for address in range(lo, hi, 4)]
        owners = sorted(set(owner(e) or 0 for e in entries))
        if owners and function not in owners:
            return False
        for address in range(lo, hi, 4):
            for pc in loaded_data_refs.get(address, []):
                loader = owner(pc)
                if loader is None:
                    continue
                first = bisect.bisect_left(starts, loader)
                last = bisect.bisect_right(starts, owners[-1]) - 1
                if loader <= owners[0] and 0 <= last - first <= 4:
                    return True
        return False

    def only_in_jump_tables(a: int, function: int) -> bool:
        # A switch's case label right after its `jr reg` is a stranded block too, and the switch's jump table refers to
        # it: a case label, not a function start. (Where Ghidra did not recover the switch, the function's body ends
        # at the jr, and such blocks can number in the hundreds.)
        holders = data_refs.get(a, [])
        return bool(holders) and a not in built_refs and all(
            table_is_jump_table(*table_bounds(h), function) for h in holders)

    referenced = [a for a in sorted(stranded)
                  if (a in data_refs or a in built_refs) and not only_in_jump_tables(a, owner(a) or 0)]
    case_labels = [a for a in sorted(stranded) if a in data_refs and only_in_jump_tables(a, owner(a) or 0)]
    unreferenced = [a for a in sorted(stranded) if a not in data_refs and a not in built_refs]

    if args.case_label_starts:
        # Function starts of the map that only a switch's jump table refers to (no call, branch or lui/addiu reaches
        # them): case labels a pass of this tool once made starts. Listed for tools\ghidra\Run-GhidraHeadless.ps1
        # -Step unfunctions, which deletes them.
        wrong = [s for s in starts if s not in targets and s in data_refs and only_in_jump_tables(s, s)]
        args.out.parent.mkdir(parents=True, exist_ok=True)
        with args.out.open("w", encoding="utf-8") as out:
            out.write(f"# function starts of {args.elf.name} that are switch case labels (only jump tables refer to them)\n")
            for s in wrong:
                out.write(f"0x{s:08X} case-label refs={len(data_refs[s])} first=0x{read32(s):08X}\n")
        print(f"case-label starts: {len(wrong)}; wrote {args.out}")
        return 0

    if args.explain is not None:
        a = args.explain
        holders = data_refs.get(a, [])
        print(f"0x{a:08X}: start={a in start_set} branch-target={a in targets} stranded={stranded.get(a)} "
              f"owner=0x{owner(a) or 0:08X} inside={inside_function(a)} data holders={[hex(h) for h in holders]} "
              f"built-refs={[hex(p) for p in built_refs.get(a, [])]}")
        for h in holders:
            lo, hi = table_bounds(h)
            entries = [read32(x) for x in range(lo, hi, 4)]
            loads = {hex(x): [hex(p) for p in loaded_data_refs.get(x, [])] for x in range(lo, hi, 4) if x in loaded_data_refs}
            print(f"  table 0x{lo:08X}-0x{hi:08X} ({len(entries)} entries, owners {sorted(set(hex(owner(e) or 0) for e in entries))}) "
                  f"loaded from {loads} -> jump table: {table_is_jump_table(lo, hi, owner(a) or 0)}")
        return 0

    pointed: dict[int, str] = {}
    for a, holders in data_refs.items():
        if a in start_set or a in targets or a in stranded or not in_code(a):
            continue
        first = read32(a)
        prologue = (first >> 16) == 0x27BD and (first & 0x8000) != 0
        in_table = any(is_code_word(h - 4) or is_code_word(h + 4) for h in holders)
        if prologue:
            pointed[a] = "data-prologue"
        elif not inside_function(a):
            # In no function, but maybe a case label all the same: where the map lacks the function holding a switch,
            # its case labels lie in the gap after the map function before it, which owner() returns and which then
            # also owns the lui of the table's load (a CodeWarrior executable's gaps hold whole switches).
            if in_table and all(table_is_jump_table(*table_bounds(h), owner(a) or 0) for h in holders):
                if args.tables:
                    pointed[a] = "jump-table"
            elif first == 0 or not after_block_end(a):
                # Padding, or code the instruction before runs into: a data value that equals the address (a size
                # such as 0x1A0000 in a record), not a function start.
                pointed[a] = "data-lookalike"
            else:
                pointed[a] = "data-gap"
        elif in_table:
            function = owner(a)
            jump_table = all(table_is_jump_table(*table_bounds(h), function) for h in holders)
            if not jump_table:
                # A vtable's other entries are function starts; a run of data values that merely look like code
                # addresses (0x00140000, 0x00200000...) has none, and is reported separately.
                others_are_starts = False
                for h in holders:
                    lo, hi = table_bounds(h)
                    if any(read32(x) in start_set for x in range(lo, hi, 4) if x != h):
                        others_are_starts = True
                        break
                pointed[a] = "data-vtable" if others_are_starts else "data-lookalike"
            elif args.tables:
                # Switch jump tables are runs of code pointers too, and their entries are case labels inside the
                # function that owns the table, not function starts: listed only on request, for a look by hand.
                pointed[a] = "jump-table"
    for a in built_refs:
        if a in start_set or a in targets or a in stranded or a in pointed or not in_code(a):
            continue
        first = read32(a)
        if (first >> 16) == 0x27BD and (first & 0x8000) != 0:
            pointed[a] = "built-prologue"
    # Call targets that are not starts: Ghidra's analysis makes a function at every call it disassembles, but not at
    # the calls in code disassembled later without it (Run-GhidraHeadless.ps1 -Step functions).
    for a in calls:
        if a not in start_set and a not in pointed and in_code(a):
            pointed[a] = "call"
    # Tail-call targets that are not starts: a block after a jump and its padding that only another function's j
    # reaches, or one that opens a stack frame after a call that never returns (which Ghidra runs on into). A j into
    # code the instruction before runs into is a jump into another function's middle, listed with --tables for a look
    # by hand.
    for a, pcs in jumps.items():
        if a in start_set or a in pointed or not in_code(a) or any(owner(pc) == owner(a) for pc in pcs):
            continue
        first = read32(a)
        opens_frame = (first >> 16) == 0x27BD and (first & 0x8000) != 0
        pointed[a] = "tail-call" if first != 0 and (after_block_end(a) or opens_frame) else "tail-call-into"

    unlisted = ("jump-table", "data-lookalike", "tail-call-into")
    off_align = sum(1 for a in referenced if a % args.align) + sum(
        1 for a, kind in pointed.items() if a % args.align and kind not in unlisted)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with args.out.open("w", encoding="utf-8") as out:
        out.write(f"# missing function starts from {args.elf.name}: stranded blocks referenced by data or built in code\n")
        for a in referenced:
            if a % args.align:
                continue
            refs = data_refs.get(a, []) + built_refs.get(a, [])
            out.write(f"0x{a:08X} {stranded[a]} owner=0x{owner(a) or 0:08X} refs={len(refs)} first=0x{read32(a):08X}\n")
        out.write("# pointed-at starts: code addresses in data tables or built in code, with a prologue, in no function, or in a vtable\n")
        for a in sorted(pointed):
            if pointed[a] in unlisted or a % args.align:
                continue
            refs = data_refs.get(a, []) + built_refs.get(a, []) + calls.get(a, []) + jumps.get(a, [])
            out.write(f"0x{a:08X} {pointed[a]} owner=0x{owner(a) or 0:08X} refs={len(refs)} first=0x{read32(a):08X}\n")
        if args.tables:
            out.write("# data words that look like code addresses but sit in no vtable or jump table (not starts; for a look by hand)\n")
            for a in sorted(pointed):
                if pointed[a] == "data-lookalike":
                    out.write(f"0x{a:08X} {pointed[a]} owner=0x{owner(a) or 0:08X} first=0x{read32(a):08X}\n")
            out.write("# jumps from one function into the middle of another's code (not starts; for a look by hand)\n")
            for a in sorted(pointed):
                if pointed[a] == "tail-call-into":
                    out.write(f"0x{a:08X} {pointed[a]} owner=0x{owner(a) or 0:08X} from={','.join(hex(p) for p in jumps[a][:4])} "
                              f"first=0x{read32(a):08X}\n")
            out.write("# switch jump-table entries (case labels, not starts; for a look by hand)\n")
            for a in sorted(pointed):
                if pointed[a] == "jump-table":
                    out.write(f"0x{a:08X} {pointed[a]} owner=0x{owner(a) or 0:08X} first=0x{read32(a):08X}\n")
            for a in case_labels:
                out.write(f"0x{a:08X} {stranded[a]}-case-label owner=0x{owner(a) or 0:08X} first=0x{read32(a):08X}\n")
        if args.all:
            out.write("# stranded blocks nothing refers to\n")
            for a in unreferenced:
                out.write(f"0x{a:08X} {stranded[a]} owner=0x{owner(a) or 0:08X} refs=0 first=0x{read32(a):08X}\n")
    print(f"code {', '.join(f'0x{lo:X}-0x{hi:X}' for lo, hi in code_ranges)}, {len(starts)} functions "
          f"({'Ghidra' if args.from_ghidra else 'recompiled'})")
    print(f"code addresses in data: {len(data_refs)} ({sum(1 for a in data_refs if a not in start_set)} not starts); "
          f"built with lui/addiu: {len(built_refs)} ({sum(1 for a in built_refs if a not in start_set)} not starts)")
    print(f"stranded blocks: {len(stranded)}; referenced (missing starts, listed): {len(referenced)}; switch case labels "
          f"(not listed): {len(case_labels)}; unreferenced: {len(unreferenced)}")
    kinds = {}
    for kind in pointed.values():
        kinds[kind] = kinds.get(kind, 0) + 1
    print(f"pointed-at starts (listed): {len(pointed)} {kinds}")
    if args.align > 4:
        print(f"not on {args.align} bytes (not listed): {off_align}")
    print(f"wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
