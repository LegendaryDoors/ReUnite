# thirdparty/

Reused in ReUnite from [urban-reign-recomp](https://github.com/thiagordsfx/urban-reign-recomp) (UR) by thiagordsfx.
In the table, "this project" means UR, and `docs/...` references point to UR's repository. ReUnite's changes are
marked by a "Modified by ReUnite" line at the top of each changed file; credits are in `../CREDITS.md`.

| folder | what | from | license |
|---|---|---|---|
| `pcsx2/` | PCSX2's GS (hardware renderer), `common/` and the libraries they use (fmt, imgui, cpuinfo, D3D12MA, xbyak, fast_float, WIL, xxhash) | [PCSX2/pcsx2](https://github.com/PCSX2/pcsx2) commit `2954ebe` (2026-10-11) | GPL-3.0 (`pcsx2/COPYING.GPLv3`); each library's license is in its folder |
| `pcsx2-gs/` | ours: builds `pcsx2/` into `pcsx2gs.dll` with a C interface (`include/pcsx2gs_api.h`), the host stubs, the shaders/font and the shader cache. See `docs/GS_PCSX2.md` | this project | GPL-3.0 |
| `directx-headers/` | `include/` of DirectX-Headers (`directx/d3d12.h` and friends, needed by PCSX2's DX12 code) | [microsoft/DirectX-Headers](https://github.com/microsoft/DirectX-Headers) commit `461ef51` | MIT (`directx-headers/LICENSE`) |
| `nanosvg/` | ReUnite (2026-11-05): `nanosvg.h` and `nanosvgrast.h`, unchanged, the SVG parser and rasterizer that draws the keyboard and mouse button prompts (`src/button_glyphs.cpp`) | [memononen/nanosvg](https://github.com/memononen/nanosvg) commit `239e102` (2026-07-09) | zlib (`nanosvg/LICENSE.txt`) |
| `miniz/` | ReUnite: `miniz.c` and `miniz.h` of the release's single-file version, unchanged, which read the .zip files the launcher installs HD texture packs from (`src/launcher/texture_pack.cpp`) | [richgel999/miniz](https://github.com/richgel999/miniz) release 3.1.2 (2026-07-01) | MIT (`miniz/LICENSE`) |

`pcsx2/` holds only the files the build compiles or includes: the sources listed in `pcsx2-gs/CMakeLists.txt` and
the headers from Ninja's dependency log of a full build (`ninja -t deps`), plus the license files and the whole
`3rdparty/cpuinfo` (it is built with its own CMakeLists). The folder layout is PCSX2's, so a newer PCSX2 can be
copied over the same paths. `pcsx2-gs/tools/make_loaders.py` and `extract_config.py` read a full PCSX2 checkout.

For the Linux build (`docs/LINUX.md`) the same commit's Vulkan renderer was added: `pcsx2/GS/Renderers/Vulkan/`,
`common/Linux/LnxHostSys.cpp` and `LnxThreads.cpp`, `3rdparty/vulkan/` (Vulkan headers and VulkanMemoryAllocator, with
their licenses), `pcsx2/BuildVersion.h` and `common/CocoaTools.h` (included by the Vulkan files; the version values are
in `pcsx2-gs/compat/HostStubs.cpp`). `common/Linux/LnxMisc.cpp` is replaced by `pcsx2-gs/compat/LnxMisc.cpp` (no
dbus/XInput2).

One local change in a PCSX2 file: `pcsx2/GS/Renderers/Vulkan/VKShaderCache.cpp` also tries `libshaderc.so.1` when
`libshaderc_shared.so.1` does not load (Debian/Ubuntu's name for shaderc's shared library); marked "Urban Reign port".

ReUnite's changes to `pcsx2/` (each marked "Modified by ReUnite"):
`GS/Renderers/HW/GSHwHack.cpp`/`.h` gain `OI_BlueTongueTiles`, a before-draw function for Blue Tongue's tiled
full-screen pictures, selectable like PCSX2's own through the `beforeDraw` key of the GS options.
`GS/GS.cpp`, `GS/Renderers/HW/GSTextureCache.cpp`/`.h`, `GSRendererHW.cpp` and `GSTextureReplacements.cpp`/`.h` serve
the port's generated replacements (`pcsx2-gs/compat/GSGeneratedReplacements.cpp`).
