"""Builds games/<game>/recomp/<game>_functions.csv, the Ghidra function map that games/<game>/recomp/<game>.toml
feeds to ps2_recomp.

Adapted from urban-reign-recomp's tools/ghidra_functions.py (GPL-3.0, like ReUnite).

Differences from UR:
- No analyzeHeadless here. The inputs are written by tools/ghidra/Run-GhidraHeadless.ps1 -Step export -Game <game>
  (or the same Ghidra scripts run through the Ghidra MCP), in build/ghidra (Unite) or build/ghidra/<game>:
    ghidra_functions_raw.csv     PS2Recomp's ExportPS2Functions.java (UR's copy, unmodified):
                                 Name,Start,End,Size of every function plus ~50k code labels
    ghidra_function_entries.csv  tools/ghidra/ExportFunctionEntries.java: every Ghidra function
- A row is a real function when its Start is a Ghidra function entry point. UR keeps rows named FUN_*, which would
  silently drop every SDK function tools/ghidra/LabelSceSymbols.java has named.
- Only starts in executable sections other than .vutext (VU microcode) are kept, and each End is clamped to the end
  of its section (ps2_recomp clamps the same way). Unite's Ghidra has 9 functions in .data at 0x409118-0x40A1A8:
  libkernl kernel-patch code that is copied to kernel memory, never run in place. A game whose game.json names its
  "code_ranges" (a CodeWarrior executable: code, VU microcode and data in one executable section) uses those ranges
  instead of the sections.
- Adds entry points Ghidra has no function for: the game's extra starts (checked by hand) and every entry of its static
  constructor/destructor lists.
- Prints sanity checks (SDK functions kept, overlaps, starts outside .text, largest functions, the expected starts).
Same as UR: drop starts in a branch delay slot (the previous word is a jump or branch) and known bad splits, cut each
End at the next kept start, and name every row sub_XXXXXXXX so generated file names stay stable.

Usage: python -I tools/ghidra_functions.py [--game <game>] [--elf PATH] [--raw PATH] [--entries PATH]
       [--sdk PATH] [--out PATH]
The ELF defaults to build/<game>/<its executable>, else the path Ghidra imported it from (the raw export's TOML
"input").
"""
import argparse
import bisect
import csv
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import games  # noqa: E402

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
# Each game's hand-checked exceptions are in games/<game>/game.json "function_map", every address with its reason:
# - bad_starts: Ghidra starts that are not function starts (a split in the middle of a function, a data word that
#   merely equals a code address).
# - kept_starts: real starts whose previous word is a jump that never runs, kept despite the delay-slot rule.
# - extra_starts: entry points Ghidra has no function for: code pointers passed to SDK registration calls, reached
#   only through the pointer. ps2_recomp's own discovery (ghidra_map_merge) probably finds them too (it follows control
#   flow for pointers passed to calls), but the map should not depend on that; the exporter's 8-instruction heuristic
#   misses short handlers.
# - pointer_tables: GCC's static constructor/destructor lists in .data (count, count pointers, 0). Every entry is called
#   only through the list, and Ghidra has no function for many of them (`lui; j; addiu` stubs). A key "0x<begin>-0x<end>"
#   is a list without a count, every word from begin to end a pointer (CodeWarrior's static initialisers, which its
#   runtime's __initialize_cpp_rts is given as begin and end).
# - expected_starts: starts that must survive.
SHF_EXECINSTR = 4


def is_control_transfer(word):
    op, rs, rt, fn = word >> 26, (word >> 21) & 31, (word >> 16) & 31, word & 63
    return (op in (2, 3) or 4 <= op <= 7 or 0x14 <= op <= 0x17 or (op == 1 and (rt <= 3 or 16 <= rt <= 19)) or
            (op == 0 and fn in (8, 9)) or (op in (0x11, 0x12) and rs == 8))


def default_elf(game, toml_path):
    local = games.extracted_elf(game)
    if os.path.exists(local) or not os.path.exists(toml_path):
        return local
    match = re.search(r'^input\s*=\s*"(.*)"\s*$', open(toml_path, encoding="utf-8").read(), re.M)
    return match.group(1).replace("\\\\", "\\") if match else local


def elf_sections(elf):
    shoff, = struct.unpack_from("<I", elf, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from("<3H", elf, 0x2E)
    headers = [struct.unpack_from("<10I", elf, shoff + i * shentsize) for i in range(shnum)]
    strtab = headers[shstrndx][4]

    def name(offset):
        return elf[strtab + offset:elf.index(b"\0", strtab + offset)].decode()

    # (name, start, end, flags)
    return [(name(h[0]), h[3], h[3] + h[5], h[2]) for h in headers if h[3]]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", choices=sorted(games.GAMES), default="unite")
    ap.add_argument("--raw")
    ap.add_argument("--entries")
    ap.add_argument("--toml")
    ap.add_argument("--sdk")
    ap.add_argument("--elf")
    ap.add_argument("--out")
    args = ap.parse_args()
    out_dir = games.ghidra_out(args.game)
    args.raw = args.raw or os.path.join(out_dir, "ghidra_functions_raw.csv")
    args.entries = args.entries or os.path.join(out_dir, "ghidra_function_entries.csv")
    args.toml = args.toml or os.path.join(out_dir, "ghidra_export.toml")
    args.sdk = args.sdk or games.sdk_map(args.game)
    args.out = args.out or games.function_map(args.game)
    function_map = games.GAMES[args.game]["function_map"]
    data = {name: games.addresses(table) for name, table in function_map.items() if name != "pointer_tables"}
    BAD_STARTS, KEPT_STARTS, EXTRA_STARTS = data["bad_starts"], data["kept_starts"], data["extra_starts"]
    EXPECTED_STARTS = data["expected_starts"]
    # (list,) for a counted list, (begin, end) for a begin/end list
    POINTER_TABLES = {tuple(int(bound, 16) for bound in key.split("-")): what
                      for key, what in function_map["pointer_tables"].items()}
    ranges = games.code_ranges(args.game)
    elf_path = args.elf or default_elf(args.game, args.toml)

    elf = open(elf_path, "rb").read()
    phoff, phnum = struct.unpack_from("<I", elf, 0x1C)[0], struct.unpack_from("<H", elf, 0x2C)[0]
    segments = [struct.unpack_from("<6I", elf, phoff + i * 32) for i in range(phnum)]

    def word_at(address):
        for _, offset, vaddr, _, filesz, _ in segments:
            if vaddr <= address < vaddr + filesz:
                return struct.unpack_from("<I", elf, offset + address - vaddr)[0]
        return None

    rows = list(csv.reader(open(args.raw, newline="")))
    entries = {int(row[0], 0) for row in list(csv.reader(open(args.entries, newline="", encoding="utf-8")))[1:]}
    sections = elf_sections(elf)
    code_sections = ranges or [(a, b) for n, a, b, f in sections if f & SHF_EXECINSTR and n != ".vutext"]

    def section_of(address):
        return next((n for n, a, b, _ in sections if a <= address < b), None)

    def code_section_end(address):
        return next((b for a, b in code_sections if a <= address < b), None)

    def is_function(row):
        return int(row[1], 0) in entries

    def is_dropped(start):
        # The word before a code range's first start is data (0x08080808, a byte table, reads as a jump).
        previous = word_at(start - 4) if code_section_end(start - 4) else None
        return start in BAD_STARTS or (start not in KEPT_STARTS and previous is not None and
                                       is_control_transfer(previous))

    extra_starts = dict(EXTRA_STARTS)
    for bounds, what in POINTER_TABLES.items():
        table = bounds[0]
        if len(bounds) == 2:
            pointers = [word_at(address) for address in range(table, bounds[1], 4)]
            assert pointers and all(code_section_end(p) for p in pointers), f"bad {what}"
        else:
            count = word_at(table)
            pointers = [word_at(table + 4 + 4 * i) for i in range(count)]
            assert word_at(table + 4 + 4 * count) == 0 and all(code_section_end(p) for p in pointers), f"bad {what}"
        for p in pointers:
            extra_starts.setdefault(p, f"{what} 0x{table:08X}")
    for start in extra_starts:
        assert code_section_end(start) and not is_dropped(start), f"bad extra start 0x{start:08X}"
    starts = sorted({int(row[1], 0) for row in rows[1:] if is_function(row) and not is_dropped(int(row[1], 0))
                     and code_section_end(int(row[1], 0))} | set(extra_starts))

    def cut_end(start, end):
        # Ghidra's End is the highest address of the body; a function with a detached chunk (shared tail code far
        # away) would otherwise span ~100 KB and be emitted again for every such function (C1002 in MSVC). Its Size
        # skips holes inside the body, so cut at the next function start instead.
        # Holes after the body (code reached only by jumps, padding) stay with the function, as in the
        # recompiler's own discovery; otherwise they would be covered by nothing.
        following = bisect.bisect_right(starts, start)
        if following < len(starts):
            next_start = starts[following]
            end = next_start if next_start - start <= 0x20000 else min(end, next_start)
        return min(end, code_section_end(start))

    kept, dropped, outside, labels = [], [], [], 0
    extra = dict(extra_starts)  # what is left after the loop is not a Ghidra function
    for row in rows[1:]:
        if not is_function(row):
            labels += 1
            continue
        start = int(row[1], 0)
        extra.pop(start, None)
        if not code_section_end(start):
            outside.append(start)
            continue
        if is_dropped(start):
            dropped.append(start)
            continue
        kept.append((start, cut_end(start, int(row[2], 0))))
    # Entry points Ghidra has no function for: they run to the next start.
    kept += [(start, cut_end(start, code_section_end(start))) for start in extra]
    kept.sort()
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w", newline="") as f:
        out = csv.writer(f)
        out.writerow(rows[0])
        # Same names as the recompiler's own discovery, so generated file names stay stable.
        out.writerows([f"sub_{s:08X}", f"0x{s:08X}", f"0x{e:08X}", str(e - s)] for s, e in kept)

    # ---- report
    raw_starts = {int(row[1], 0) for row in rows[1:]}
    functions = kept
    delay = [s for s in dropped if s not in BAD_STARTS]
    print(f"{args.out}: {len(functions)} functions")
    print(f"  raw export {len(rows) - 1} rows: {len(rows) - 1 - labels} functions, {labels} code labels ignored")
    print(f"  Ghidra functions {len(entries)}, missing from the raw export {len(entries - raw_starts)}")
    print(f"  dropped {len(dropped) + len(outside)}: delay-slot starts {len(delay)} {[hex(s) for s in delay]}, "
          f"bad starts {sorted(hex(s) for s in set(BAD_STARTS) & set(dropped))}, outside code sections {len(outside)} "
          f"{[f'0x{s:08X} ({section_of(s)})' for s in outside]}")
    print(f"  added {len(extra)} starts Ghidra has no function for: "
          f"{[hex(s) for s in extra if s in EXTRA_STARTS]} by hand, "
          f"{sum(s not in EXTRA_STARTS for s in extra)} from the constructor/destructor lists")
    kept_starts = {s for s, _ in functions}
    if os.path.exists(args.sdk):
        sdk = [(int(r[0], 0), r[1]) for r in list(csv.reader(open(args.sdk, newline="", encoding="utf-8")))[1:]]
        lost = [f"0x{a:08X} {n}" for a, n in sdk if a not in kept_starts]
        print(f"  SDK functions kept {len(sdk) - len(lost)} of {len(sdk)}; lost {lost}")
    bad_range = [hex(s) for s, e in functions if e <= s]
    overlaps = [f"0x{a:08X}-0x{b:08X} > 0x{c:08X}" for (a, b), (c, _) in zip(functions, functions[1:]) if b > c]
    print(f"  End <= Start {len(bad_range)} {bad_range}; overlapping {len(overlaps)} {overlaps[:10]}")
    exec_sections = [(n, a, b) for n, a, b, f in sections if f & SHF_EXECINSTR]
    if ranges:
        where, spans = "the code ranges", ranges
    else:
        where, spans = ".text", [next((a, b) for n, a, b, _ in sections if n == ".text")]
    not_text = [f"0x{s:08X} ({section_of(s)})" for s, _ in functions if not any(a <= s < b for a, b in spans)]
    past_text = [f"0x{s:08X}-0x{e:08X}" for s, e in functions if e > next((b for a, b in spans if a <= s < b), e)]
    print(f"  executable sections {[(n, hex(a), hex(b)) for n, a, b in exec_sections]}")
    if ranges:
        print(f"  code ranges {[(hex(a), hex(b)) for a, b in ranges]}")
    print(f"  starts outside {where} {len(not_text)} {not_text[:10]}; ends past {where} {len(past_text)} {past_text}")
    largest = sorted(functions, key=lambda f: f[0] - f[1])[:10]
    print("  largest:", ", ".join(f"0x{s:08X} {e - s}" for s, e in largest))
    missing = [f"0x{a:08X} {what}" for a, what in EXPECTED_STARTS.items() if a not in kept_starts]
    print(f"  expected starts present {len(EXPECTED_STARTS) - len(missing)} of {len(EXPECTED_STARTS)}; missing {missing}")


if __name__ == "__main__":
    main()
