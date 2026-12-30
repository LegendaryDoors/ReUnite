#!/usr/bin/env python3
"""Checks games/<game>/src/hle_bindings.cpp against games/<game>/recomp/<game>_sdk.csv, for every game (or the ones
named).

Every bound address must be a row of the SDK map with the same name and status `verified`: the bindings replace game
code by address, so a guessed row would silently replace the wrong function. Run with
`python -I tools/check_hle_bindings.py [game ...]`.

`--mark-verified <game>` records, once each binding has been checked by hand (its code against a verified one, its
callers), the bound rows of that game's SDK map as `verified`; a row missing or named otherwise stops it.
"""
from __future__ import annotations

import csv
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from games import GAMES  # noqa: E402

ENTRY = re.compile(r'\{0x([0-9A-Fa-f]+)u?,\s*"([A-Za-z0-9_]+)",\s*"([A-Za-z0-9_]+)"')


def mark_verified(game: str) -> int:
    table = ROOT / "games" / game / "src" / "hle_bindings.cpp"
    sdk_map = ROOT / "games" / game / "recomp" / f"{game}_sdk.csv"
    bound = {int(m.group(1), 16): m.group(2) for m in ENTRY.finditer(table.read_text(encoding="utf-8"))}
    with sdk_map.open(newline="", encoding="utf-8") as handle:
        rows = list(csv.reader(handle))
    marked = 0
    for row in rows:
        if not row or row[0].startswith("#") or row[0] == "address":
            continue
        address = int(row[0], 16)
        if address in bound:
            if row[1] != bound[address]:
                print(f"0x{address:08X}: bound as {bound[address]}, the SDK map calls it {row[1]}: nothing written")
                return 1
            row[3:4] = ["verified"]
            marked += 1
    if marked != len(bound):
        print(f"{len(bound) - marked} bound address(es) have no row in {sdk_map.name}: nothing written")
        return 1
    with sdk_map.open("w", newline="", encoding="utf-8") as handle:
        csv.writer(handle, lineterminator="\n").writerows(rows)
    print(f"{game}: {marked} rows marked verified")
    return 0


def main() -> int:
    if sys.argv[1:2] == ["--mark-verified"]:
        if len(sys.argv) != 3 or sys.argv[2] not in GAMES:
            print("usage: check_hle_bindings.py --mark-verified <game>")
            return 2
        return mark_verified(sys.argv[2])
    failed = 0
    for game in sys.argv[1:] or sorted(GAMES):
        table = ROOT / "games" / game / "src" / "hle_bindings.cpp"
        if not table.exists():
            print(f"{game}: no {table.relative_to(ROOT)}")
            continue
        print(f"{game}:")
        failed += check(table, ROOT / "games" / game / "recomp" / f"{game}_sdk.csv")
    return 1 if failed else 0


def check(TABLE: Path, SDK_MAP: Path) -> int:
    rows: dict[int, tuple[str, str, str]] = {}
    with SDK_MAP.open(newline="", encoding="utf-8-sig") as handle:
        for row in csv.reader(handle):
            if not row or row[0].startswith("#") or row[0] == "address":
                continue
            address, name, lib, status = (row + ["", "", "", ""])[:4]
            rows[int(address, 16)] = (name, lib, status)

    problems: list[str] = []
    bound = 0
    for match in ENTRY.finditer(TABLE.read_text(encoding="utf-8")):
        address = int(match.group(1), 16)
        name = match.group(2)
        bound += 1
        row = rows.get(address)
        if row is None:
            problems.append(f"0x{address:08X} {name}: not in {SDK_MAP.name}")
            continue
        map_name, _lib, status = row
        if map_name != name:
            problems.append(f"0x{address:08X} {name}: the SDK map calls it {map_name}")
        if status != "verified":
            problems.append(f"0x{address:08X} {name}: status is '{status}', not 'verified'")

    for problem in problems:
        print(problem)
    print(f"{bound} bindings checked, {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
