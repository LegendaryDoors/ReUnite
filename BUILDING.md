# Building ReUnite

ReUnite statically recompiles each game's PS2 executable into C++ and links it with a PC runtime and PCSX2's GS
renderer. The recompiled code comes from your own disc images and is never committed.

## Requirements

Windows with Visual Studio 2022 (MSVC, CMake, Ninja), Python 3, and network access for the first configure (it
downloads dependencies). Your own disc image of each game you build (USA versions): Nicktoons Unite! (`SLUS-21284`),
Nicktoons: Battle for Volcano Island (`SLUS-21469`), Nicktoons: Attack of the Toybots (`SLUS-21605`), SpongeBob
SquarePants featuring Nicktoons: Globs of Doom (`SLUS-21818`).

## Steps

1. `powershell -File tools\build.ps1 -Target ps2_recomp` builds the recompiler.
2. `python -I tools/generate.py --iso <your Nicktoons Unite! image>` checks the disc's executable and recompiles it
   into `generated/unite/` (about 19,000 C++ files); with `--game volcano`, `--game toybots` or `--game globs` and that
   game's image it does the same into `generated/<game>/`. A game without its recompiled code is left out of the build.
3. `powershell -File tools\build.ps1` builds `build\windows\bin\ReUnite.exe` (the front door), `Unite.exe`,
   `Volcano.exe`, `Toybots.exe` and `Globs.exe` (the games). The first full build takes about 15 minutes per game on a 16-core PC.
4. `python -I tools/release.py` makes the release ZIP and a playable folder in `build\release\`.

## Repository

| Path | What |
|---|---|
| `src/` | What every program shares (settings files, the launcher, data folders) and the front door `ReUnite.exe` (`src/frontdoor/`) |
| `games/unite/` | Nicktoons Unite!: the recompiler's config and the function and SDK maps from Ghidra (`recomp/`), the game layer (`src/`: start-up, SDK bindings, widescreen, frame rate, mouse menus, button prompts) and its shader cache seed |
| `games/volcano/` | Nicktoons: Battle for Volcano Island, laid out the same way (its game layer also adds the game's developer level select as an option, and the launcher's look) |
| `games/toybots/` | Nicktoons: Attack of the Toybots, laid out the same way |
| `games/globs/` | SpongeBob SquarePants featuring Nicktoons: Globs of Doom, laid out the same way (its game layer also adds a photo mode, a Cheats page and the developers' menu and console); `tools/` reads its files and its executable |
| `runtime/` | The PS2Recomp-based runtime (`ps2xRuntime`), IOP emulation (`ps2xIOP`), the recompiler (`ps2xRecomp`) and offline tools, reused from urban-reign-recomp |
| `thirdparty/` | PCSX2's GS renderer and what it needs, reused from urban-reign-recomp |
| `tools/` | Build, recompile, release, Ghidra scripts, the launcher's mockups and the icon |
| `docs/licenses/` | The licence texts of the third-party software a release ships |
| `CREDITS.md` | The projects ReUnite builds on, what each provides, and their licences |
