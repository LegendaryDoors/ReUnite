# Credits

ReUnite builds on the work of these projects. Their code in this repository keeps its original licence and notices;
ReUnite's changes to it are marked by a "Modified by ReUnite" line at the top of each changed file.

## Code in this repository

| Project | Repository | What ReUnite uses | Licence |
|---|---|---|---|
| urban-reign-recomp, by thiagordsfx | https://github.com/thiagordsfx/urban-reign-recomp | The runtime, IOP emulation and recompiler (`runtime/`) and the PCSX2 GS integration (`thirdparty/`); start-up helpers adapted in `src/` (disc check, SHA-256, the generic parts of `main.cpp`, the native sampling profiler `native_profile.cpp`; `settings.cpp` follows its config.ini and controls.ini design with ReUnite's own keys and code) and in `tools/` (`generate.py`, `ghidra_functions.py`, the generated-code build settings; `tools/release.py` follows its design, with its PE import reader); also our main guide for how a PS2Recomp port is put together | GPL-3.0 |
| PS2Recomp, by ran-j | https://github.com/ran-j/PS2Recomp | The static recompiler and runtime that urban-reign-recomp's `runtime/` is based on, including the Ghidra exporter `ExportPS2Functions.java`; upstream fixes ported by hand, and the `MiniTest` harness and EE float semantics test in `runtime/ps2xTest/` (commit `eb8688b`, #272) | GPL-3.0 |
| ps2autotests, by unknownbrackets | https://github.com/unknownbrackets/ps2autotests | The 174 EE FPU hardware result rows in `runtime/ps2xTest/src/ps2_float_hw_vectors.inc` (`tests/cpu/ee_fpu`), as redistributed by PS2Recomp | See the repository (the rows are measured hardware results) |
| PS2Recomp `sotc-port` fork, by TaylorNAlbarnaz, for the Shadow of the Colossus PC port by LightVelox | https://github.com/TaylorNAlbarnaz/PS2Recomp, https://github.com/LightVelox/sotc-vibe-pc | The fork of PS2Recomp that urban-reign-recomp's runtime started from | GPL-3.0 (PS2Recomp's) |
| Ace Combat 5 static recompilation, by sal063 | https://github.com/sal063/Ace-Combat-5-Static-recompilation | IPU emulation (`runtime/ps2xRuntime/src/lib/ipu/`): the registers, FIFOs and DMA side, the bit reader and the self-test (the MPEG decoding in it is now PCSX2's) | Apache-2.0 (`docs/licenses/AC5-Recomp-APACHE-2.0.txt`) |
| PCSX2 | https://github.com/PCSX2/pcsx2 | The GS hardware renderer and the libraries it bundles (`thirdparty/pcsx2/`); ported by hand: the IPU's MPEG decoding (`pcsx2/IPU/`: `IPU_MultiISA.cpp`, `mpeg2_vlc.h`, `IPU.cpp`, `yuv2rgb.cpp`, `IPUdither.cpp`, parts based on the mpeg2dec library by Michel Lespinasse and Aaron Holtzman) in `runtime/ps2xRuntime/src/lib/ipu/ps2_ipu.c` and `ps2_ipu_vlc.h`, and the SPU2 interrupt and volume slides (`pcsx2/SPU2/`) in `runtime/ps2xIOP/src/emulator/devices/iop_spu2.cpp` | GPL-3.0 (`IPU_MultiISA.cpp` and `mpeg2_vlc.h`: GPL-2.0+); each bundled library's licence is in its folder |
| DirectX-Headers, by Microsoft | https://github.com/microsoft/DirectX-Headers | D3D12 headers for PCSX2's DX12 renderer (`thirdparty/directx-headers/`) | MIT |
| nanosvg, by Mikko Mononen | https://github.com/memononen/nanosvg | The SVG parser and rasterizer that draws the keyboard and mouse button prompts (`thirdparty/nanosvg/`, commit `239e102`, unchanged; `src/button_glyphs.cpp`) | zlib (`thirdparty/nanosvg/LICENSE.txt`) |
| miniz, by Rich Geldreich, RAD Game Tools and Valve Software | https://github.com/richgel999/miniz | Reads the .zip files the launcher installs HD texture packs from (`thirdparty/miniz/`, release 3.1.2, unchanged; `src/launcher/texture_pack.cpp`) | MIT (`thirdparty/miniz/LICENSE`) |
| Input Prompts, by Kenney | https://kenney.nl/assets/input-prompts | The keyboard and mouse art of the button prompts: 90 SVGs of version 1.5A in `assets/button_prompts/`, drawn as keycaps in the game's font atlases (`src/button_glyphs.cpp`) | CC0 (`assets/button_prompts/License.txt`) |
| DirectX Shader Compiler, by Microsoft | https://github.com/microsoft/DirectXShaderCompiler | `dxcompiler.dll` and `dxil.dll`, copied at build time from the Windows SDK's redistributable Direct3D files (`Redist\D3D\x64`) next to `pcsx2gs.dll` for the Direct3D 12 renderer's shaders (not stored here) | `dxcompiler.dll`: LLVM Release License (NCSA); `dxil.dll`: Microsoft's binary under the Windows SDK's distributable-code terms |

Fetched at build time, not stored here: raylib, SDL3, Dear ImGui, rlImGui, FFmpeg (LGPL, prebuilt), ELFIO, toml11,
fmt, libdwarf and rabbitizer.

## Tools used for the analysis

- [Ghidra](https://github.com/NationalSecurityAgency/ghidra) with
  [ghidra-emotionengine-reloaded](https://github.com/chaoticgd/ghidra-emotionengine-reloaded) (chaoticgd)
- [sce-symbol-scanner](https://github.com/LostTemplarRH/sce-symbol-scanner) (LostTemplarRH), which found the Sony SDK
  functions in `data/sce_symbols.csv`
- [GhidraMCP](https://github.com/bethington/ghidra-mcp) (bethington)
- Same-engine PCSX2 patches that showed the widescreen method: Arapapa (widescreen), PeterDelta and Gabominated
  (60 FPS), in [pcsx2_patches](https://github.com/PCSX2/pcsx2_patches)
