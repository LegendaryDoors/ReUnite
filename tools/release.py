"""ReUnite's release: the ZIP for a GitHub release, and a playable folder next to it.

Follows the design of urban-reign-recomp's tools/release.py (GPL-3.0; see CREDITS.md).

Usage: python -I tools/release.py [--bin <folder>]
  --bin   the built program's folder (default build/windows/bin, what tools/build.ps1 makes)

Output: build/release/ReUnite-<version>.zip, and the folder build/release/ReUnite-<version>/ updated in place: only the
files the release ships are written, files an earlier release shipped and this one does not are removed (listed in
.release-files), and everything else there (each game's folder with the player's config.ini, controls.ini, memory
cards, states and game_data) is left alone. The version is reunite::kVersion in src/version.h.

Layout:
  ReUnite-<version>/
    ReUnite.exe            the front door: the games, then the chosen game's program
    Unite.exe              Nicktoons Unite!
    Volcano.exe            Nicktoons: Battle for Volcano Island
    Toybots.exe            Nicktoons: Attack of the Toybots
    Globs.exe              SpongeBob SquarePants featuring Nicktoons: Globs of Doom
    *.dll                  the DLLs the programs and pcsx2gs.dll load (their import and delay-load tables, walked),
                           plus dxil.dll, which dxcompiler.dll loads with LoadLibrary
    resources/             PCSX2's GS shaders and OSD font
    Unite/, Volcano/, Toybots/, Globs/  in each, shadercache_pcsx2/: the game's PCSX2 shader cache seed
                           (games/<game>/shadercache: Direct3D 11 bytecode from play), so the first scenes compile
                           less; it is also where each game keeps the player's files when the folder can be written
                           (src/data_dir.h), HD texture packs included (the launcher installs them in
                           Unite/textures/SLUS-21284)
    README.txt, THIRD-PARTY.txt, LICENSE.txt, licenses/
Never shipped: anything a game writes (config.ini, controls.ini, memcards/, game_data/, logs and traces), debug and
link files (.pdb, .ilk, .exp, .lib), anything from the disc (SLUS_*) and generated/. A last check of the staged files
refuses to make the ZIP if one slipped in.
"""
import argparse
import fnmatch
import re
import shutil
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_BIN = ROOT / "build" / "windows" / "bin"
RELEASE = ROOT / "build" / "release"
VERSION_HEADER = ROOT / "src" / "version.h"
MANIFEST = ".release-files"

# The release's public source repository, printed in README.txt (GPL-3.0 section 6: the source must be offered with
# the binaries).
SOURCE_URL = "https://github.com/LegendaryDoors/ReUnite"

# The programs; pcsx2gs.dll is loaded with LoadLibrary, not imported.
ROOTS = ["ReUnite.exe", "Unite.exe", "Volcano.exe", "Toybots.exe", "Globs.exe", "pcsx2gs.dll"]
# DLLs no import table names: dxcompiler.dll (Direct3D 12's shader compiler) loads dxil.dll, the DXIL signer, itself.
LOADED_AT_RUN_TIME = {"dxcompiler.dll": ["dxil.dll"]}
FOLDERS = ["resources"]
# Each game's shader cache seed, from the repository (not the build folder, where the cache grows as one plays):
# (folder in the release, source).
SHADER_SEEDS = [(f"{folder}/shadercache_pcsx2", ROOT / "games" / folder.lower() / "shadercache")
                for folder in ("Unite", "Volcano", "Toybots", "Globs")]
# PCSX2's shader cache: the bytecode caches only. The *_pipelines_* files hold Direct3D 12 pipeline blobs that are
# specific to the GPU and driver that made them (PCSX2 throws them away on any other).
SHADER_CACHE_FILES = ["*_shaders_*.bin", "*_shaders_*.idx"]

# Windows' own DLLs (and API sets) that shipped files may import; anything else outside the folder is an error.
WINDOWS_DLLS = {
    "advapi32.dll", "avrt.dll", "bcrypt.dll", "cfgmgr32.dll", "comctl32.dll", "comdlg32.dll", "crypt32.dll",
    "d3d11.dll", "d3d12.dll", "d3dcompiler_47.dll", "dbghelp.dll", "dinput8.dll", "dwmapi.dll", "dxgi.dll",
    "gdi32.dll", "hid.dll", "imm32.dll", "iphlpapi.dll", "kernel32.dll", "mf.dll", "mfplat.dll", "mfreadwrite.dll",
    "ntdll.dll", "ole32.dll", "oleaut32.dll", "opengl32.dll", "powrprof.dll", "propsys.dll", "psapi.dll", "rpcrt4.dll",
    "secur32.dll", "setupapi.dll", "shcore.dll", "shell32.dll", "shlwapi.dll", "user32.dll", "userenv.dll",
    "uxtheme.dll", "version.dll", "winmm.dll", "ws2_32.dll", "xinput1_4.dll",
}
WINDOWS_API_SET_PREFIXES = ("api-ms-win-", "ext-ms-win-")
# The Microsoft Visual C++ runtime. The build copies it next to ReUnite.exe (CMakeLists.txt,
# InstallRequiredSystemLibraries), so the walk ships it like any other DLL; when a build lacks it, README.txt asks
# the player to install the redistributable instead.
VC_RUNTIME_DLLS = {
    "concrt140.dll", "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll", "msvcp140_atomic_wait.dll",
    "msvcp140_codecvt_ids.dll", "vcomp140.dll", "vcruntime140.dll", "vcruntime140_1.dll",
}
VC_REDIST_URL = "https://aka.ms/vs/17/release/vc_redist.x64.exe"

# THIRD-PARTY.txt: what each shipped DLL is. Every DLL the walk ships must match one entry (the script stops
# otherwise), so a new dependency cannot ship undocumented. (DLL name patterns, text.)
DLL_COMPONENTS = [
    (["pcsx2gs.dll"],
     "- PCSX2's GS renderer (pcsx2gs.dll, with its shader and font files in resources\\ and the shader cache in\n"
     "  each game's shadercache_pcsx2\\), the PCSX2 Dev Team: GPL-3.0-or-later.\n"
     "  https://pcsx2.net, https://github.com/PCSX2/pcsx2\n"
     "  Built into it: {fmt} (Victor Zverovich, MIT), Dear ImGui (Omar Cornut, MIT), cpuinfo (BSD-2-Clause),\n"
     "  Xbyak (MITSUNARI Shigeo, BSD-3-Clause), fast_float (MIT, Apache-2.0 or BSL-1.0), D3D12 Memory Allocator\n"
     "  (AMD, MIT), WIL (Microsoft, MIT), DirectX-Headers (Microsoft, MIT).\n"
     "  The OSD font resources\\fonts\\Roboto-Regular.ttf (Google): Apache-2.0 (resources\\fonts\\Roboto-Regular-copyright)."),
    (["sdl3.dll"],
     "- SDL3 (SDL3.dll; Sam Lantinga and the SDL contributors): zlib licence. https://libsdl.org"),
    (["avcodec-*.dll", "avutil-*.dll", "swresample-*.dll", "swscale-*.dll"],
     "- FFmpeg 7.1 (avcodec-61.dll, avutil-59.dll, swresample-5.dll, swscale-8.dll; the FFmpeg developers):\n"
     "  LGPL-2.1-or-later. This is the LGPL shared build n7.1-241205 of System233/ffmpeg-msvc-prebuilt,\n"
     "  https://github.com/System233/ffmpeg-msvc-prebuilt, built from FFmpeg commit b08d796 (the version the DLLs\n"
     "  report); FFmpeg's source code: https://ffmpeg.org/download.html, https://git.ffmpeg.org/ffmpeg.git.\n"
     "  avcodec-61.dll contains libvpx 1.15.0 (the WebM Project authors): BSD-3-Clause,\n"
     "  https://chromium.googlesource.com/webm/libvpx"),
    (["libwebp*.dll", "libsharpyuv.dll"],
     "- libwebp (libwebp.dll, libwebpmux.dll, libsharpyuv.dll; Google): BSD-3-Clause.\n"
     "  https://chromium.googlesource.com/webm/libwebp"),
    (["jxl*.dll"],
     "- libjxl (jxl.dll, jxl_cms.dll, jxl_threads.dll; the JPEG XL Project Authors): BSD-3-Clause, with Highway\n"
     "  (Google, Apache-2.0 or BSD-3-Clause) and skcms (Google, BSD-3-Clause) built in. https://github.com/libjxl/libjxl"),
    (["brotli*.dll"],
     "- Brotli (brotlicommon.dll, brotlidec.dll, brotlienc.dll; the Brotli Authors): MIT. https://github.com/google/brotli"),
    (["zlib1.dll"],
     "- zlib 1.3.1 (zlib1.dll; Jean-loup Gailly and Mark Adler): zlib licence. https://zlib.net"),
    (["dxcompiler.dll", "dxil.dll"],
     "- DirectX Shader Compiler (dxcompiler.dll, dxil.dll; Microsoft), for the Direct3D 12 renderer, from the\n"
     "  Windows SDK's redistributable Direct3D files. dxcompiler.dll is open source under the University of\n"
     "  Illinois/NCSA Open Source License (the LLVM Release License), https://github.com/microsoft/DirectXShaderCompiler;\n"
     "  dxil.dll (DXIL validation and signing) is Microsoft's binary, redistributed under the Windows SDK's terms for\n"
     "  its distributable code."),
    (["vcruntime140*.dll", "msvcp140*.dll", "concrt140.dll", "vcomp140.dll"],
     "- The Microsoft Visual C++ Runtime (vcruntime140.dll, vcruntime140_1.dll, msvcp140.dll and companions;\n"
     "  Microsoft): the redistributable files of Visual Studio 2022, placed next to the programs under Microsoft's\n"
     "  distribution terms for them (the Visual Studio \"Distributable Code\" list)."),
]


def read_version() -> str:
    """reunite::kVersion from src/version.h (the one place the version is written)."""
    text = VERSION_HEADER.read_text(encoding="utf-8")
    match = re.search(r'\bkVersion\s*=\s*"([^"]+)"', text)
    if not match:
        sys.exit(f"No kVersion in {VERSION_HEADER}")
    return match.group(1)


def pe_imports(path: Path) -> list[str]:
    """DLL names a PE file imports (normal and delay-load import tables). Same reader as urban-reign-recomp's."""
    data = path.read_bytes()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    sections = struct.unpack_from("<H", data, pe + 6)[0]
    optional = pe + 24
    optional_size = struct.unpack_from("<H", data, pe + 20)[0]
    directories = optional + (112 if struct.unpack_from("<H", data, optional)[0] == 0x20B else 96)
    table = []
    for i in range(sections):
        header = optional + optional_size + i * 40
        vsize, va, raw_size, raw_ptr = struct.unpack_from("<IIII", data, header + 8)
        table.append((va, max(vsize, raw_size), raw_ptr))

    def offset(rva):
        return next((rva - va + raw for va, size, raw in table if va <= rva < va + size), None)

    def text(at):
        return data[at:data.index(b"\0", at)].decode("ascii", "replace")

    names = []
    for index, entry_size, name_field in ((1, 20, 12), (13, 32, 4)):  # import directory, delay-load directory
        rva = struct.unpack_from("<I", data, directories + index * 8)[0]
        at = offset(rva) if rva else None
        while at is not None:
            name_rva = struct.unpack_from("<I", data, at + name_field)[0]
            if not name_rva:
                break
            names.append(text(offset(name_rva)))
            at += entry_size
    return names


def program_files(bin_dir: Path) -> tuple[list[Path], set[str]]:
    """The programs, pcsx2gs.dll and every DLL of the folder they load, directly or not; and the DLLs from outside
    the folder they import (lower case)."""
    local = {p.name.lower(): p for p in bin_dir.glob("*.dll")}
    for root in ROOTS:
        if not (bin_dir / root).exists():
            sys.exit(f"{bin_dir / root} is missing: build ReUnite first (powershell -File tools\\build.ps1).")
    pending, found, external = list(ROOTS), {}, set()
    while pending:
        name = pending.pop()
        if name.lower() in found:
            continue
        path = bin_dir / name if (bin_dir / name).exists() else local.get(name.lower())
        if path is None:
            sys.exit(f"{name} is loaded at run time but not in {bin_dir}.")
        found[name.lower()] = path
        for dll in pe_imports(path):
            if dll.lower() in local:
                pending.append(dll)
            else:
                external.add(dll.lower())
        pending += LOADED_AT_RUN_TIME.get(name.lower(), [])
    return sorted(found.values(), key=lambda p: p.name.lower()), external


def check_external(external: set[str]) -> bool:
    """True when the shipped files need the Visual C++ runtime; stops on an import Windows does not provide."""
    unknown = sorted(d for d in external if d not in WINDOWS_DLLS and d not in VC_RUNTIME_DLLS
                     and not d.startswith(WINDOWS_API_SET_PREFIXES))
    if unknown:
        sys.exit("Imported but neither in the program's folder nor part of Windows (add them to the build's output, or\n"
                 "to WINDOWS_DLLS if Windows provides them): " + ", ".join(unknown))
    return any(d in VC_RUNTIME_DLLS for d in external)


def third_party(version: str, shipped_dlls: list[str]) -> str:
    entries = []
    for dll in shipped_dlls:
        if not any(fnmatch.fnmatch(dll.lower(), pattern) for patterns, _ in DLL_COMPONENTS for pattern in patterns):
            sys.exit(f"{dll} ships but THIRD-PARTY.txt does not say what it is: add it to DLL_COMPONENTS.")
    for patterns, text in DLL_COMPONENTS:
        if any(fnmatch.fnmatch(dll.lower(), pattern) for dll in shipped_dlls for pattern in patterns):
            entries.append(text)
    title = f"ReUnite {version}: third-party software"
    return (f"{title}\n{'=' * len(title)}\n"
            "ReUnite is free software under the GNU General Public License version 3 (LICENSE.txt). It contains or\n"
            "comes with the following software by others, each under its own licence; the licence texts are in\n"
            "licenses\\ and the links lead to the source code.\n"
            "\n"
            "Built into the programs (ReUnite.exe, Unite.exe, Volcano.exe, Toybots.exe, Globs.exe)\n"
            "- The PS2Recomp runtime (ran-j) as maintained in urban-reign-recomp (thiagordsfx), with ReUnite's changes:\n"
            "  GPL-3.0. https://github.com/ran-j/PS2Recomp, https://github.com/thiagordsfx/urban-reign-recomp\n"
            "- IPU emulation from the Ace Combat 5 static recompilation (sal063): Apache-2.0.\n"
            "  https://github.com/sal063/Ace-Combat-5-Static-recompilation\n"
            "- raylib (Ramon Santamaria), with the GLFW it bundles: zlib licence; and the single-file libraries raylib\n"
            "  bundles (miniaudio, stb, cgltf, ...: MIT, zlib, public domain or similar, each stated in its file in\n"
            "  raylib's src/external).\n"
            "  https://github.com/raysan5/raylib\n"
            "- Dear ImGui (Omar Cornut): MIT. https://github.com/ocornut/imgui\n"
            "- rlImGui (Jeffery Myers): zlib licence. https://github.com/raylib-extras/rlImGui\n"
            "- nanosvg (Mikko Mononen): zlib licence. https://github.com/memononen/nanosvg\n"
            "- miniz (Rich Geldreich, RAD Game Tools and Valve Software), which opens .zip texture packs: MIT.\n"
            "  https://github.com/richgel999/miniz\n"
            "- Input Prompts 1.5A (Kenney, www.kenney.nl), the keyboard and mouse button art: CC0 (public domain).\n"
            "  https://kenney.nl/assets/input-prompts\n"
            "\n"
            "Libraries next to the programs\n"
            + "\n".join(entries) + "\n")


def readme(version: str, needs_vc_runtime: bool) -> str:
    title = f"ReUnite {version}: four Nicktoons games for PC"
    vc_runtime = (f"- The Microsoft Visual C++ Redistributable for Visual Studio 2015-2022 (x64), the latest one:\n"
                  f"  {VC_REDIST_URL} (many PCs already have it; an older version can make ReUnite\n"
                  f"  crash at start).\n"
                  if needs_vc_runtime else "")
    source = (f"- Source code: {SOURCE_URL}\n" if SOURCE_URL else "")
    return f"""{title}
{'=' * len(title)}
An unofficial PC port of four Nicktoons games for the PlayStation 2 (USA). Not an emulator: the games' own code runs
natively on Windows. Widescreen, high resolutions, up to 240 FPS in gameplay, keyboard and mouse (menus included),
on-screen buttons that match your keyboard or controller, and HD texture packs (Nicktoons Unite!).

YOU NEED YOUR OWN GAMES
- The games are not included. ReUnite runs a disc image (.iso) of your own copy of each game for the PlayStation 2,
  USA version (NTSC-U). It checks the image: other versions do not work. Each game works on its own.
    Nicktoons Unite! (SLUS-21284)
    Nicktoons: Battle for Volcano Island (SLUS-21469)
    Nicktoons: Attack of the Toybots (SLUS-21605)
    SpongeBob SquarePants featuring Nicktoons: Globs of Doom (SLUS-21818)

STARTING
- Start ReUnite.exe. The first time, it asks for the disc image of each game, one after another: pick it or drop the
  .iso on the window. SKIP the games you don't have; you can add them later from the list of games.
- If Windows says "Windows protected your PC": ReUnite isn't signed, so Windows doesn't recognise it. Click "More info",
  then "Run anyway".
- Then choose a game. (Images in a folder called "game" next to ReUnite.exe are found without asking.)
- The settings pages come next: PLAY starts the game. CONTROLS rebinds the keyboard and controllers, PICTURE has the
  graphics options. To go straight into a game next time, set SkipLauncher=1 in its config.ini ([Game]).

CONTROLS (keyboard and mouse; in every game WASD move, Space jump, Escape or Return pause)
- Nicktoons Unite!: left mouse button or J attack, E interact, right mouse button, Left Shift or K shield, Q team move,
  mouse wheel, side buttons, Z or X switch ability, arrow keys or 1-4 change hero.
- Battle for Volcano Island: left mouse button or J attack, right mouse button or K missile, E pick up and talk, Q, the
  mouse wheel or the side buttons switch character, Tab rewards (Q and E turn their pages).
- Attack of the Toybots: left mouse button or J whack, right mouse button or K goo, E use, Control or C duck, F switch
  character. In a mech: hold the left mouse button to shoot goo at the cursor, right mouse button missile.
- Globs of Doom: left mouse button or J attack, right mouse button or K gadget, Q gadget combo, E interact, arrow keys
  switch character. F10 is the photo mode: WASD and the mouse (click first) fly the camera, E and Q up and down. F2 opens
  the Cheats page: nothing on it is saved, and everything is off again the next time you start.
- In menus the mouse points and clicks; Return or Space confirms, Escape, Backspace or the right mouse button goes
  back.
- Controllers (Xbox, PlayStation, Switch and others): the first controller is player 1, the second player 2, and so
  on; the on-screen button symbols follow the controller you use.
- More players in Nicktoons Unite!: more controllers (players 3 and 4 need MultitapPort1=1 in Unite\\controls.ini,
  [Pad]).
- F3 frame rate counter, F11 fullscreen, F5 quick save state, F9 quick load state.

NOT TESTED MUCH YET
- Attack of the Toybots from start to finish: every level runs, but nobody has played the whole story yet. The other
  three games have been finished.
- Multiplayer with three or four players, and real controllers.

YOUR FILES: the Unite, Volcano, Toybots and Globs folders
- Each game keeps everything it writes in its own folder next to ReUnite.exe: config.ini (every setting, explained),
  controls.ini (the controls), memcards\\ (your saves), game_data\\ (the quick save state and caches) and last_run.log
  (send it with a bug report). If the folder cannot be written (for example under Program Files), they go to the same
  folder in %LOCALAPPDATA%\\ReUnite\\ instead.
- To update, extract the newer release and copy the Unite, Volcano, Toybots and Globs folders from the old one into it.
- Cheat files made for PCSX2 (.pnach) work: put the file in the game's folder, open config.ini there and change
  #PS2X_PNACH= to PS2X_PNACH=name-of-the-file.pnach.

LEVEL SELECT AND EXTRAS
What the developers left hidden in the games. Turn it on on each game's PLAY page.
- Nicktoons Unite!: set EXTRAS to ON. The game's own Extras page then has Test World (a test level), Developers' Note,
  Filming Mode and the Cross Save Bonuses without saves from other games.
- Battle for Volcano Island: set EXTRAS to LEVELS for a Level Select entry on the main menu, or to ALL for the developers'
  sound player and test screen on the game's Extras page too, and their text console (the key left of 1 opens and closes
  it).
- Attack of the Toybots: set LEVEL SELECT to ON for a Level Select entry on the main menu.
- Globs of Doom: set EXTRAS to LEVELS for the level select, or to ALL for the developers' whole menu (levels, a model
  viewer, all the movies) and their text console (the key left of 1).
- Played from a level select without loading a saved game first, nothing is saved.

HD TEXTURES (Nicktoons Unite!)
- In the launcher, select HD TEXTURES and press Enter, then choose the pack's .zip file or folder (or drop it on the
  window). Packs made for PCSX2 work; extract a .7z first. The pack is copied into Unite\\textures\\SLUS-21284\\, and
  the same page removes it again.

REQUIREMENTS
- Windows 10 (version 1903 or later) or 11, 64-bit.
{vc_runtime}- A graphics card with Direct3D 11 (Direct3D 12 optional).
- A 64-bit processor with SSE4.1.

LICENCE
- ReUnite is free software under the GNU General Public License version 3 (LICENSE.txt). The software by others it
  contains and its licences: THIRD-PARTY.txt, with the licence texts in licenses\\.
{source}
Fan project, not affiliated with or endorsed by THQ, Nickelodeon or Blue Tongue. No game data is included.
"""


# Licence texts shipped in licenses\ (GPL-3.0 section 6 and the notice requirements of the other licences): each
# component's own file where the repository or the build tree has it; for the rest (the DLLs of the FFmpeg package,
# the DirectX Shader Compiler, Xbyak) the texts fetched once from upstream into docs/licenses, which ships whole.
# (file name in licenses\, candidate sources: "build/..." is relative to the build folder, the rest to the repository.)
LICENSE_FILES = [
    ("SDL3-zlib.txt", ["build/_deps/sdl3-src/LICENSE.txt"]),
    ("raylib-zlib.txt", ["build/_deps/raylib-src/LICENSE"]),
    ("rlImGui-zlib.txt", ["build/_deps/rlimgui-src/LICENSE"]),
    ("nanosvg-zlib.txt", ["thirdparty/nanosvg/LICENSE.txt"]),
    ("miniz-MIT.txt", ["thirdparty/miniz/LICENSE"]),
    ("KenneyInputPrompts-CC0.txt", ["assets/button_prompts/License.txt"]),
    ("DearImGui-MIT.txt", ["thirdparty/pcsx2/3rdparty/imgui/LICENSE.txt", "build/_deps/imgui-src/LICENSE.txt"]),
    ("fmt-MIT.txt", ["thirdparty/pcsx2/3rdparty/fmt/LICENSE"]),
    ("cpuinfo-BSD-2-Clause.txt", ["thirdparty/pcsx2/3rdparty/cpuinfo/LICENSE"]),
    ("D3D12MemoryAllocator-MIT.txt", ["thirdparty/pcsx2/3rdparty/d3d12memalloc/LICENSE.txt"]),
    ("fast_float-MIT.txt", ["thirdparty/pcsx2/3rdparty/fast_float/LICENSE-MIT"]),
    ("WIL-MIT.txt", ["thirdparty/pcsx2/3rdparty/winwil/LICENSE"]),
    ("DirectX-Headers-MIT.txt", ["thirdparty/directx-headers/LICENSE"]),
]
LICENSE_TEXTS_DIR = ROOT / "docs" / "licenses"

# The ZIP's last check (paths relative to the release folder, lower case).
ALLOWED_TEXT_FILES = {"readme.txt", "third-party.txt", "license.txt"}
NEVER_FOLDERS = {"game_data", "memcards", "generated", "game", "states", "profiles", "mods"}
NEVER_FILES = {"config.ini", "controls.ini", "reunite.ini"}
NEVER_SUFFIXES = {".pdb", ".ilk", ".exp", ".lib", ".log", ".iso", ".elf", ".state", ".ps2", ".dmp", ".bmp", ".wav",
                  ".raw", ".pnach"}


def refused(rel: str) -> str:
    """Why a staged file must not ship ("" when it may)."""
    rel = rel.lower()
    parts = rel.split("/")
    name = parts[-1]
    if any(part in NEVER_FOLDERS for part in parts[:-1]):
        return "a folder the game writes or game data"
    if name in NEVER_FILES:
        return "written by the game at run time"
    if Path(name).suffix in NEVER_SUFFIXES:
        return "debug, log or game data file"
    if any(part.startswith("slus") for part in parts):
        return "from the disc"
    if "trace" in name or name.startswith("ram_"):
        return "a trace or memory dump"
    if name.endswith(".txt") and rel not in ALLOWED_TEXT_FILES and parts[0] != "licenses":
        return "a text file the release does not write (a log?)"
    if name.endswith(".bin") and (len(parts) < 2 or parts[-2] != "shadercache_pcsx2"):
        return "a binary dump"
    return ""


def make_release(bin_dir: Path) -> int:
    version = read_version()
    name = f"ReUnite-{version}"
    files, external = program_files(bin_dir)
    needs_vc_runtime = check_external(external)
    dlls = [p.name for p in files if p.suffix.lower() == ".dll"]
    third_party_text = third_party(version, dlls)

    # Put together in a staging folder (the ZIP comes from it, always clean); the playable folder next to the ZIP is
    # then only updated, so what the player has there is kept.
    staging_root = RELEASE / "staging"
    out = staging_root / name
    if staging_root.exists():
        shutil.rmtree(staging_root)
    out.mkdir(parents=True)
    for path in files:
        shutil.copy2(path, out / path.name)
        print("  " + path.name)
    for folder in FOLDERS:
        source = bin_dir / folder
        if not source.is_dir():
            sys.exit(f"{source} is missing: build ReUnite first.")
        shutil.copytree(source, out / folder)
        print(f"  {folder}/")
    for folder, source in SHADER_SEEDS:
        (out / folder).mkdir(parents=True)
        for cache in sorted(source.iterdir()):
            if cache.is_file() and any(fnmatch.fnmatch(cache.name, p) for p in SHADER_CACHE_FILES):
                shutil.copy2(cache, out / folder / cache.name)
        print(f"  {folder}/")
    (out / "README.txt").write_text(readme(version, needs_vc_runtime), encoding="utf-8")
    (out / "THIRD-PARTY.txt").write_text(third_party_text, encoding="utf-8")
    shutil.copy2(ROOT / "LICENSE", out / "LICENSE.txt")
    (out / "licenses").mkdir()
    for target, candidates in LICENSE_FILES:
        # The libraries' sources lie next to the build's bin, also when --bin is another folder of finished programs.
        builds = (bin_dir.parent, DEFAULT_BIN.parent)
        sources = [s for c in candidates for s in ([b / c[len("build/"):] for b in builds] if c.startswith("build/") else [ROOT / c])]
        source = next((s for s in sources if s.is_file()), None)
        if source is None:
            sys.exit(f"licenses/{target}: none of {', '.join(str(s) for s in sources)} exists (build ReUnite first).")
        shutil.copy2(source, out / "licenses" / target)
    for text in sorted(LICENSE_TEXTS_DIR.glob("*.txt")):
        shutil.copy2(text, out / "licenses" / text.name)
    print(f"  licenses/ ({len(list((out / 'licenses').iterdir()))} files)")

    staged = sorted(p.relative_to(out).as_posix() for p in out.rglob("*") if p.is_file())
    bad = [(rel, why) for rel in staged if (why := refused(rel))]
    if bad:
        shutil.rmtree(staging_root)
        print("Refusing to make the release; these must not ship:")
        for rel, why in bad:
            print(f"  {rel}: {why}")
        return 1

    archive = Path(shutil.make_archive(str(RELEASE / name), "zip", staging_root, name))
    size = archive.stat().st_size / (1024 * 1024)
    played = update_folder(out, RELEASE / name)
    shutil.rmtree(staging_root)
    print(f"\nZIP: {archive} ({size:.1f} MB, {len(staged)} files)\nRelease folder (updated, the player's files kept): "
          f"{played}")
    if needs_vc_runtime:
        print("The program needs the Visual C++ runtime (README.txt says so).")
    if not SOURCE_URL:
        print("Warning: SOURCE_URL in tools/release.py is empty; set it to the public repository before publishing.")
    return 0


def update_folder(staged: Path, target: Path) -> Path:
    """Copies the staged release over `target`. Only files the release ships are written; files a previous release
    shipped and this one does not are removed (listed in .release-files); anything else (each game's config.ini,
    controls.ini, memcards, game_data, textures) is left alone. The shader cache files are written only when missing:
    the game adds its own shaders to the cache."""
    shipped = sorted(p.relative_to(staged).as_posix() for p in staged.rglob("*") if p.is_file())
    previous = []
    if (target / MANIFEST).exists():
        previous = (target / MANIFEST).read_text(encoding="utf-8").splitlines()
    for rel in shipped:
        destination = target / rel
        if "/shadercache_pcsx2/" in "/" + rel and destination.exists():
            continue
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(staged / rel, destination)
    for rel in set(previous) - set(shipped):
        stale = target / rel
        if stale.is_file():
            stale.unlink()
            print("  removed old " + rel)
            folder = stale.parent
            while folder != target and folder.is_dir() and not any(folder.iterdir()):
                folder.rmdir()
                folder = folder.parent
    (target / MANIFEST).write_text("\n".join(shipped) + "\n", encoding="utf-8")
    return target


def main() -> int:
    parser = argparse.ArgumentParser(description="Make ReUnite's release ZIP and playable folder.")
    parser.add_argument("--bin", type=Path, default=DEFAULT_BIN,
                        help=f"the built program's folder (default {DEFAULT_BIN.relative_to(ROOT)})")
    args = parser.parse_args()
    return make_release(args.bin.resolve())


if __name__ == "__main__":
    sys.exit(main())
