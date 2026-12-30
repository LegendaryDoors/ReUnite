"""Regenerate a game's recompiled C++ from your own disc image.

Adapted from urban-reign-recomp's tools/generate.py (GPL-3.0).

1. Finds the ISO (--iso, REUNITE_ISO or game/*.iso), extracts the game's executable (tools/games.py: SLUS_212.84 for
   Nicktoons Unite!) into build/<game>/ and checks its SHA-256.
2. Runs ps2_recomp with games/<game>/recomp/<game>.toml into a staging directory (paths made absolute; the game's
   code_ranges from game.json, when it names them, added to [general]).
3. Copies only changed files into generated/<game>/, so an incremental build recompiles only what changed.

Usage: python -I tools/generate.py [--game <game>] [--iso <path>] [--recomp <ps2_recomp.exe>] [--no-ghidra]
       [--out <dir>]
The games are games/<game>/game.json (tools/games.py); unite is the default.
"""
import argparse
import glob
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from games import GAMES  # noqa: E402  the games: boot executable and its SHA-256

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
# The recompiler built from this repository's runtime/ps2xRecomp (target ps2_recomp; tools/build.ps1 on Windows):
# build/windows on Windows, build/linux on Linux.
DEFAULT_RECOMP = (os.path.join(ROOT, "build", "windows", "runtime", "ps2xRecomp", "ps2_recomp.exe") if os.name == "nt"
                  else os.path.join(ROOT, "build", "linux", "runtime", "ps2xRecomp", "ps2_recomp"))


def iso_read_file(iso_path, name):
    """Read one file from the ISO9660 root directory."""
    with open(iso_path, "rb") as f:
        f.seek(16 * 2048)
        pvd = f.read(2048)
        if pvd[1:6] != b"CD001":
            return None
        root = pvd[156:156 + 34]
        lba, size = struct.unpack("<I", root[2:6])[0], struct.unpack("<I", root[10:14])[0]
        f.seek(lba * 2048)
        data = f.read(size)
        i = 0
        while i < len(data):
            length = data[i]
            if length == 0:
                i = (i // 2048 + 1) * 2048
                continue
            entry = data[i:i + length]
            entry_name = entry[33:33 + entry[32]].decode("ascii", "replace").split(";")[0]
            if entry_name.upper() == name.upper():
                f.seek(struct.unpack("<I", entry[2:6])[0] * 2048)
                return f.read(struct.unpack("<I", entry[10:14])[0])
            i += length
    return None


def find_iso(arg, game):
    if arg:
        return arg
    if os.environ.get("REUNITE_ISO"):
        return os.environ["REUNITE_ISO"]
    for path in glob.glob(os.path.join(ROOT, "game", "*.iso")):
        cnf = iso_read_file(path, "SYSTEM.CNF")
        if cnf and game["elf"].encode() in cnf:
            return path
    sys.exit(f"No disc image found. Put your own {game['title']} image in game/, set REUNITE_ISO or pass --iso.")


def sync_tree(src, dst):
    os.makedirs(dst, exist_ok=True)
    changed = removed = 0
    wanted = set(os.listdir(src))
    for name in wanted:
        a, b = os.path.join(src, name), os.path.join(dst, name)
        new = open(a, "rb").read()
        if os.path.exists(b) and open(b, "rb").read() == new:
            continue
        open(b, "wb").write(new)
        changed += 1
    for name in os.listdir(dst):
        if name not in wanted and os.path.isfile(os.path.join(dst, name)):
            os.remove(os.path.join(dst, name))
            removed += 1
    print(f"generated sources: {len(wanted)} total, {changed} written, {removed} removed")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--game", choices=sorted(GAMES), default="unite")
    parser.add_argument("--iso")
    parser.add_argument("--recomp", default=os.environ.get("REUNITE_RECOMP", DEFAULT_RECOMP))
    parser.add_argument("--no-ghidra", action="store_true", help="ignore the game's Ghidra function map")
    parser.add_argument("--out", help="default generated/<game>")
    args = parser.parse_args()
    game = GAMES[args.game]
    boot_elf = game["elf"]
    recomp_dir = os.path.join(ROOT, "games", args.game, "recomp")
    out = args.out or os.path.join(ROOT, "generated", args.game)

    iso = find_iso(args.iso, game)
    print(f"disc image: {iso}")
    elf = iso_read_file(iso, boot_elf)
    if elf is None:
        sys.exit(f"{boot_elf} not found on the disc")
    digest = hashlib.sha256(elf).hexdigest()
    if digest.lower() != game["sha256"].lower():
        sys.exit(f"{boot_elf} hash mismatch ({digest}); expected {game['sha256']}")
    build = os.path.join(ROOT, "build", args.game)
    os.makedirs(build, exist_ok=True)
    elf_path = os.path.join(build, boot_elf)
    with open(elf_path, "wb") as f:
        f.write(elf)

    staging = os.path.join(build, "generated_staging")
    shutil.rmtree(staging, ignore_errors=True)
    os.makedirs(staging)
    toml = open(os.path.join(recomp_dir, f"{args.game}.toml"), encoding="utf-8").read()
    toml = re.sub(r'(?m)^input\s*=.*$', f'input = "{elf_path.replace(os.sep, "/")}"', toml)
    toml = re.sub(r'(?m)^output\s*=.*$', f'output = "{staging.replace(os.sep, "/")}"', toml)

    def absolute_ghidra(m):
        path = os.path.normpath(os.path.join(recomp_dir, m.group(1)))
        if args.no_ghidra or not os.path.exists(path):
            return "# ghidra map not used: " + m.group(1)
        return f'ghidra_output = "{path.replace(os.sep, "/")}"'
    toml = re.sub(r'(?m)^ghidra_output\s*=\s*"([^"]+)"', absolute_ghidra, toml)
    # The EE code of an executable whose one section also holds data comes from game.json only.
    if re.search(r'(?m)^\s*code_ranges\s*=', toml):
        sys.exit(f"{args.game}.toml names code_ranges: they belong in games/{args.game}/game.json")
    if game.get("code_ranges"):
        ranges = ", ".join(f'"{span}"' for span in game["code_ranges"])
        toml, n = re.subn(r'(?m)^\[general\]\s*$', lambda m: f"[general]\ncode_ranges = [{ranges}]", toml, count=1)
        if n != 1:
            sys.exit(f"{args.game}.toml has no [general] table for code_ranges")
    staged_toml = os.path.join(build, f"{args.game}.staging.toml")
    open(staged_toml, "w", encoding="utf-8").write(toml)

    if not os.path.exists(args.recomp):
        sys.exit(f"ps2_recomp not found at {args.recomp}: build it first "
                 "(Windows: powershell -File tools\\build.ps1 -Target ps2_recomp)")
    cmd = [os.path.abspath(args.recomp), staged_toml]
    print("+", " ".join(cmd), flush=True)
    with open(os.path.join(build, "recomp.log"), "w", encoding="utf-8") as log:
        r = subprocess.run(cmd, cwd=build, stdout=log, stderr=subprocess.STDOUT)
    if r.returncode:
        sys.exit(f"ps2_recomp failed ({r.returncode}); see build/{args.game}/recomp.log")
    sync_tree(staging, os.path.abspath(out))


if __name__ == "__main__":
    main()
