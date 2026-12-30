"""The games ReUnite recompiles, for the tools: every games/<key>/game.json (the disc's boot executable and its SHA-256,
the Ghidra project's names, the function map's hand-checked exceptions). Everything else a tool needs follows from the
key: games/<key>/recomp/<key>.toml, <key>_functions.csv and <key>_sdk.csv, build/<key>/<elf>, generated/<key>.

Part of ReUnite (GPL-3.0).
"""
import json
import os

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


def _load():
    found = {}
    games_dir = os.path.join(ROOT, "games")
    for key in sorted(os.listdir(games_dir)):
        path = os.path.join(games_dir, key, "game.json")
        if os.path.isfile(path):
            with open(path, encoding="utf-8") as f:
                found[key] = json.load(f)
    return found


GAMES = _load()


def addresses(table):
    """A game.json address table ({"0x1234": "why", ...}) as {int: why}."""
    return {int(address, 16): why for address, why in table.items()}


def code_ranges(key):
    """The executable's EE code as sorted [(start, end), ...], from game.json's "code_ranges" ({"0x100000-0x378100":
    "why", ...}); None when the game names none. A GCC executable needs none (its .text is the code, the data follows
    it); a CodeWarrior one keeps code, VU microcode and data in one section, and only the code is recompiled."""
    table = GAMES[key].get("code_ranges")
    if not table:
        return None
    return sorted(tuple(int(bound, 16) for bound in span.split("-")) for span in table)


def recomp_dir(key):
    return os.path.join(ROOT, "games", key, "recomp")


def sdk_map(key):
    return os.path.join(recomp_dir(key), f"{key}_sdk.csv")


def function_map(key):
    return os.path.join(recomp_dir(key), f"{key}_functions.csv")


def extracted_elf(key):
    """The boot executable tools/generate.py extracts from the disc."""
    return os.path.join(ROOT, "build", key, GAMES[key]["elf"])


def ghidra_out(key):
    """Where tools/ghidra/Run-GhidraHeadless.ps1 -Step export writes its files: build/ghidra for Unite (the first game,
    whose paths the documentation names), build/ghidra/<key> for the others."""
    base = os.path.join(ROOT, "build", "ghidra")
    return base if key == "unite" else os.path.join(base, key)
