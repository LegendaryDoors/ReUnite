// pcsx2gs.dll / libpcsx2gs.so: the C interface of include/pcsx2gs_api.h over PCSX2's GS (docs/GS_PCSX2.md, phase 2).
// DX11 into a Win32 window on Windows; Vulkan into an X11 window elsewhere (docs/LINUX.md).
// Modified by ReUnite (2026-10-24): the GameIndex hardware fixes, serial and title come through the options string
// (PCSX2's own gsHWFixes key names) instead of Urban Reign's values fixed here.
// Modified by ReUnite (2026-10-24): the renderer is the "renderer" option (Direct3D 11 or 12 on Windows);
// Direct3D 12 needs dxcompiler.dll next to the library and falls back to 11 without it.
// Modified by ReUnite (2026-10-28): texture dumping options (dump_textures, dump_mipmaps, dump_fmv, dump_dir) and
// pcsx2gs_set_fmv, the port's FMV state for PCSX2's "no dumps while a movie plays".
// Modified by ReUnite (2026-10-30): pcsx2gs_window_to_display and pcsx2gs_get_display_size, the cursor over the presented
// picture for the port's mouse menus.
// Modified by ReUnite (2026-11-05): pcsx2gs_add_generated_replacement and pcsx2gs_generated_replacement_live, the port's
// generated replacements; pcsx2gs_generated_variant_in_use.
// Modified by ReUnite (2026-11-13): an aspect ratio set before the GS opens is kept by Open.
#include "pcsx2gs_api.h"
#include "pcsx2gs_host.h"

#include "Config.h"
#include "GS/GS.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "GSGeneratedReplacements.h"
#if defined(_WIN32)
#include "GS/Renderers/DX11/GSDevice11.h"
#define PCSX2GS_EXPORT extern "C" __declspec(dllexport)
#else
#include <X11/Xlib.h>
#define PCSX2GS_EXPORT extern "C" __attribute__((visibility("default")))
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

extern Pcsx2Config EmuConfig;

namespace
{
    // The GS reads its privileged registers (PMODE, DISPFBn, CSR...) from this block, in the PS2 layout.
    alignas(16) u8 g_regs[0x2000] = {};
    bool g_open = false;
    WindowInfo g_window;
    // ReUnite: the PS2 display resolution of the last vsync's picture (height << 32 | width; 0 = none yet), for
    // pcsx2gs_get_display_size on any thread.
    std::atomic<uint64_t> g_displaySize{0u};
    // ReUnite: the aspect ratio the port asked for with pcsx2gs_set_aspect (-1 = none yet), kept for Open: the port
    // may ask before the GS thread opens the GS, and Open sets the current aspect ratio from the options.
    std::atomic<int> g_aspectRequest{-1};

    AspectRatioType AspectFromMode(uint32_t mode)
    {
        return mode == 2u ? AspectRatioType::Stretch : mode == 1u ? AspectRatioType::R16_9 : AspectRatioType::R4_3;
    }

#if defined(_WIN32)
    constexpr GSRendererType kDefaultRenderer = GSRendererType::DX11;
#else
    constexpr GSRendererType kDefaultRenderer = GSRendererType::VK;
    // The X11 connection the Vulkan surface is created on: the library's own, opened on the GS thread, so that it is
    // never shared with the game window's (GLFW, main thread). The window itself is the port's child window (its XID).
    Display *g_display = nullptr;
#endif

    // ReUnite: the "renderer" option, PCSX2's Renderer setting, by name. This build carries
    // Direct3D 11 and 12 on Windows and Vulkan elsewhere; any other name keeps `fallback`.
    GSRendererType RendererFromName(std::string_view name, GSRendererType fallback)
    {
        std::string lower(name);
        for (char &c : lower)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const auto oneOf = [&lower](std::initializer_list<const char *> names) {
            for (const char *candidate : names)
                if (lower == candidate)
                    return true;
            return false;
        };
#if defined(_WIN32)
        if (oneOf({"d3d11", "dx11", "direct3d 11", "11"}))
            return GSRendererType::DX11;
        if (oneOf({"d3d12", "dx12", "direct3d 12", "12"}))
            return GSRendererType::DX12;
#else
        if (oneOf({"vulkan", "vk"}))
            return GSRendererType::VK;
#endif
        if (!lower.empty())
            std::fprintf(stderr, "[pcsx2-gs] renderer \"%s\" is not in this build; using %s\n", lower.c_str(),
                         Pcsx2Config::GSOptions::GetRendererName(fallback));
        return fallback;
    }

    // A game's gsHWFixes entry of PCSX2's GameIndex.yaml, key by key under the names used there, applied the way
    // PCSX2's GameDatabase.cpp applyGSHardwareFixes does (the game database itself is not part of this build; the game
    // layer passes its entry through Pcsx2GsOpenParams::options). The "recommended*" keys are advice PCSX2 shows the
    // user and change nothing. Returns false for a key that is not a hardware fix.
    bool ApplyHwFix(Pcsx2Config::GSOptions &o, std::string_view key, int value, const std::string &text)
    {
        const auto inRange = [value](int lo, int hi) { return value >= lo && value <= hi; };
        if (key == "autoFlush")
        {
            if (inRange(0, static_cast<int>(GSHWAutoFlushLevel::Enabled)))
                o.UserHacks_AutoFlush = static_cast<GSHWAutoFlushLevel>(value);
        }
        else if (key == "cpuFramebufferConversion")
            o.UserHacks_CPUFBConversion = value > 0;
        else if (key == "readTCOnClose")
            o.UserHacks_ReadTCOnClose = value > 0;
        else if (key == "disableDepthSupport")
            o.UserHacks_DisableDepthSupport = value > 0;
        else if (key == "preloadFrameData")
            o.PreloadFrameWithGSData = value > 0;
        else if (key == "disablePartialInvalidation")
            o.UserHacks_DisablePartialInvalidation = value > 0;
        else if (key == "textureInsideRT")
        {
            if (inRange(0, static_cast<int>(GSTextureInRtMode::MergeTargets)))
                o.UserHacks_TextureInsideRt = static_cast<GSTextureInRtMode>(value);
        }
        else if (key == "limit24BitDepth")
        {
            if (inRange(0, static_cast<int>(GSLimit24BitDepth::PrioritizeLower)))
                o.UserHacks_Limit24BitDepth = static_cast<GSLimit24BitDepth>(value);
        }
        else if (key == "alignSprite")
            o.UserHacks_AlignSpriteX = value > 0;
        else if (key == "mergeSprite")
            o.UserHacks_MergePPSprite = value > 0;
        else if (key == "mipmap")
            o.HWMipmap = value > 0;
        else if (key == "accurateAlphaTest")
            o.HWAccurateAlphaTest = value > 0;
        else if (key == "forceEvenSpritePosition")
            o.UserHacks_ForceEvenSpritePosition = value > 0;
        else if (key == "bilinearUpscale")
        {
            if (inRange(0, static_cast<int>(GSBilinearDirtyMode::MaxCount) - 1))
                o.UserHacks_BilinearHack = static_cast<GSBilinearDirtyMode>(value);
        }
        else if (key == "nativePaletteDraw")
            o.UserHacks_NativePaletteDraw = value > 0;
        else if (key == "estimateTextureRegion")
            o.UserHacks_EstimateTextureRegion = value > 0;
        else if (key == "drawBuffering")
            o.UserHacks_DrawBuffering = value > 0;
        else if (key == "rewriteLargeSTCoords")
            o.UserHacks_RewriteLargeSTCoords = value > 0;
        else if (key == "targetPageRearranging")
            o.UserHacks_TargetPageRearranging = value > 0;
        else if (key == "PCRTCOffsets")
            o.PCRTCOffsets = value > 0;
        else if (key == "PCRTCOverscan")
            o.PCRTCOverscan = value > 0;
        else if (key == "trilinearFiltering")
        {
            if (inRange(0, static_cast<int>(TriFiltering::Forced)) && o.TriFilter == TriFiltering::Automatic)
                o.TriFilter = static_cast<TriFiltering>(value);
        }
        else if (key == "skipDrawStart")
            o.SkipDrawStart = value;
        else if (key == "skipDrawEnd")
            o.SkipDrawEnd = value;
        else if (key == "halfPixelOffset")
        {
            if (inRange(0, static_cast<int>(GSHalfPixelOffset::MaxCount) - 1))
                o.UserHacks_HalfPixelOffset = static_cast<GSHalfPixelOffset>(value);
        }
        else if (key == "roundSprite")
            o.UserHacks_RoundSprite = static_cast<s8>(std::clamp(value, 0, 2));
        else if (key == "nativeScaling")
        {
            if (inRange(0, static_cast<int>(GSNativeScaling::MaxCount) - 1))
                o.UserHacks_NativeScaling = static_cast<GSNativeScaling>(value);
        }
        else if (key == "texturePreloading")
        {
            if (inRange(0, static_cast<int>(TexturePreloadingLevel::Full)))
                o.TexturePreloading = std::min(o.TexturePreloading, static_cast<TexturePreloadingLevel>(value));
        }
        else if (key == "deinterlace")
        {
            if (inRange(static_cast<int>(GSInterlaceMode::Automatic), static_cast<int>(GSInterlaceMode::Count) - 1) &&
                o.InterlaceMode == GSInterlaceMode::Automatic)
                o.InterlaceMode = static_cast<GSInterlaceMode>(value);
        }
        else if (key == "cpuSpriteRenderBW")
            o.UserHacks_CPUSpriteRenderBW = static_cast<u8>(std::clamp(value, 0, 255));
        else if (key == "cpuSpriteRenderLevel")
            o.UserHacks_CPUSpriteRenderLevel = static_cast<u8>(std::clamp(value, 0, 255));
        else if (key == "cpuCLUTRender")
            o.UserHacks_CPUCLUTRender = static_cast<u8>(std::clamp(value, 0, 255));
        else if (key == "gpuTargetCLUT")
        {
            if (inRange(0, static_cast<int>(GSGPUTargetCLUTMode::InsideTarget)))
                o.UserHacks_GPUTargetCLUTMode = static_cast<GSGPUTargetCLUTMode>(value);
        }
        else if (key == "gpuPaletteConversion")
        {
            // 2: palette textures only when preloading is full, as the game database does.
            if (value > 1)
                o.GPUPaletteConversion = o.TexturePreloading == TexturePreloadingLevel::Full ? true : o.GPUPaletteConversion;
            else
                o.GPUPaletteConversion = value != 0;
        }
        else if (key == "minimumBlendingLevel")
        {
            if (inRange(0, static_cast<int>(AccBlendLevel::Maximum)))
                o.AccurateBlendingUnit = std::max(o.AccurateBlendingUnit, static_cast<AccBlendLevel>(value));
        }
        else if (key == "maximumBlendingLevel")
        {
            if (inRange(0, static_cast<int>(AccBlendLevel::Maximum)))
                o.AccurateBlendingUnit = std::min(o.AccurateBlendingUnit, static_cast<AccBlendLevel>(value));
        }
        else if (key == "recommendedBlendingLevel" || key == "recommendedAccurateAlphaTest" || key == "recommendedHWAA1")
        {
            // Advice PCSX2 puts on screen; nothing to apply.
        }
        else if (key == "getSkipCount" || key == "beforeDraw" || key == "moveHandler")
        {
            const s16 id = key == "getSkipCount"  ? GSLookupGetSkipCountFunctionId(text)
                           : key == "beforeDraw" ? GSLookupBeforeDrawFunctionId(text)
                                                 : GSLookupMoveHandlerFunctionId(text);
            if (id < 0)
                std::fprintf(stderr, "[pcsx2-gs] %.*s: no function named %s in this PCSX2\n", static_cast<int>(key.size()),
                             key.data(), text.c_str());
            else if (key == "getSkipCount")
                o.GetSkipCountFunctionId = id;
            else if (key == "beforeDraw")
                o.BeforeDrawFunctionId = id;
            else
                o.MoveHandlerFunctionId = id;
        }
        else
            return false;
        return true;
    }

    // The "fine_depth" option's test value: Vsync switches GSConfig.FineDepth every 30 fields.
    bool g_fineDepthInTurn = false;

    // Pcsx2GsOpenParams::options: "key=value;key=value".
    void ApplyOptions(Pcsx2Config::GSOptions &options, const char *text)
    {
        if (!text)
            return;
        std::string_view rest(text);
        while (!rest.empty())
        {
            const size_t end = rest.find(';');
            const std::string_view item = rest.substr(0, end);
            rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
            const size_t eq = item.find('=');
            if (eq == std::string_view::npos)
                continue;
            const std::string_view key = item.substr(0, eq);
            const std::string text = std::string(item.substr(eq + 1));
            const int value = std::atoi(text.c_str());
            if (key == "texture_dir")
            {
                // Replacement textures (PNG/DDS in <dir>/replacements), loaded as the game uses them.
                pcsx2gs::SetTextureFolder(text);
                options.LoadTextureReplacements = !text.empty();
                options.LoadTextureReplacementsAsync = true;
                continue;
            }
            if (key == "dump_dir")
            {
                // ReUnite: where texture dumps go without a replacement pack: <textures>/<serial> as texture_dir
                // names it (dumps/ beside replacements/), without turning replacement loading on.
                pcsx2gs::SetTextureFolder(text);
                continue;
            }
            if (key == "serial" || key == "title")
            {
                // The game's identity, for PCSX2's per-game folders and dumps (VMManager::GetDiscSerial/GetTitle).
                pcsx2gs::SetGameIdentity(key == "serial" ? text : std::string(), key == "title" ? text : std::string());
                continue;
            }
            if (key == "renderer")
            {
                options.Renderer = RendererFromName(text, options.Renderer);
                continue;
            }
            const auto clampU8 = [](int v, int lo, int hi) { return static_cast<u8>(std::clamp(v, lo, hi)); };
            if (ApplyHwFix(options, key, value, text))
                continue;
            if (key == "fxaa")
                options.FXAA = value != 0;
            else if (key == "fine_depth") // ReUnite; 2: off and on in turn every 30 fields, to compare the two
            {
                options.FineDepth = value != 0;
                g_fineDepthInTurn = value == 2;
            }
            else if (key == "texture_filtering")
                options.TextureFiltering = static_cast<BiFiltering>(std::clamp(value, 0, 3));
            else if (key == "trilinear")
                options.TriFilter = static_cast<TriFiltering>(std::clamp(value, -1, 2));
            else if (key == "anisotropy")
                options.MaxAnisotropy = clampU8(value, 0, 16);
            else if (key == "cas")
                options.CASMode = static_cast<GSCASMode>(std::clamp(value, 0, 2));
            else if (key == "cas_sharpness")
                options.CAS_Sharpness = clampU8(value, 0, 100);
            else if (key == "shadeboost")
                options.ShadeBoost = value != 0;
            else if (key == "brightness")
                options.ShadeBoost_Brightness = clampU8(value, 1, 100);
            else if (key == "contrast")
                options.ShadeBoost_Contrast = clampU8(value, 1, 100);
            else if (key == "saturation")
                options.ShadeBoost_Saturation = clampU8(value, 1, 100);
            else if (key == "gamma")
                options.ShadeBoost_Gamma = clampU8(value, 1, 100);
            else if (key == "tv_shader")
                options.TVShader = clampU8(value, 0, 7);
            else if (key == "present_filter")
                options.LinearPresent = static_cast<GSPostBilinearMode>(std::clamp(value, 0, 2));
            else if (key == "dithering")
                options.Dithering = clampU8(value, 0, 3);
            else if (key == "texture_precache")
                options.PrecacheTextureReplacements = value != 0;
            else if (key == "blending")
                options.AccurateBlendingUnit = static_cast<AccBlendLevel>(std::clamp(value, 0, 5));
            // ReUnite: PCSX2's texture dumping settings (Dump Textures, Dump Mipmaps, Dump FMV Textures).
            else if (key == "dump_textures")
                options.DumpReplaceableTextures = value != 0;
            else if (key == "dump_mipmaps")
                options.DumpReplaceableMipmaps = value != 0;
            else if (key == "dump_fmv")
                options.DumpTexturesWithFMVActive = value != 0;
            else
                std::fprintf(stderr, "[pcsx2-gs] unknown option %.*s=%s\n", static_cast<int>(key.size()), key.data(), text.c_str());
        }
    }

    int Open(const Pcsx2GsOpenParams *params)
    {
        if (g_open || !params || !params->hwnd)
            return 0;
        g_window = {};
#if defined(_WIN32)
        g_window.type = WindowInfo::Type::Win32;
        g_window.window_handle = params->hwnd;
#else
        if (!g_display)
            g_display = XOpenDisplay(nullptr);
        if (!g_display)
        {
            std::fprintf(stderr, "[pcsx2-gs] cannot open the X11 display\n");
            return 0;
        }
        g_window.type = WindowInfo::Type::X11;
        g_window.display_connection = g_display;
        g_window.window_handle = params->hwnd;
#endif
        g_window.surface_width = std::max(1u, params->width);
        g_window.surface_height = std::max(1u, params->height);
        pcsx2gs::SetRenderWindow(g_window);
        pcsx2gs::SetFolders(params->resources ? params->resources : "", params->cache ? params->cache : "");

        Pcsx2Config::GSOptions options;
        options.Renderer = kDefaultRenderer;
        options.UpscaleMultiplier = std::max(1.0f, params->scale);
        options.AspectRatio = params->stretch ? AspectRatioType::Stretch : AspectRatioType::R4_3;
        ApplyOptions(options, params->options);
#if defined(_WIN32)
        // Direct3D 12 compiles its shaders as DXIL (shader model 6.5 on today's GPUs) through dxcompiler.dll, a
        // delay-loaded import: without the library next to pcsx2gs.dll the first shader would fault, so fall back.
        if (options.Renderer == GSRendererType::DX12 && !LoadLibraryW(L"dxcompiler.dll"))
        {
            std::fprintf(stderr, "[pcsx2-gs] dxcompiler.dll is missing; Direct3D 12 needs it, using Direct3D 11\n");
            options.Renderer = GSRendererType::DX11;
        }
#endif
        EmuConfig.GS = options;
        // The presentation reads the current aspect ratio (PCSX2's VMManager copies it from GS.AspectRatio at boot);
        // without it [Video] Stretch=1 still drew 4:3 (PROGRESS §100). An aspect ratio the port asked for already wins
        // (ReUnite: the widescreen asks for 16:9 at the first vblank, before this runs).
        const int aspectRequest = g_aspectRequest.load();
        EmuConfig.CurrentAspectRatio = aspectRequest >= 0 ? AspectFromMode(static_cast<uint32_t>(aspectRequest)) : options.AspectRatio;
        if (aspectRequest >= 0)
            std::fprintf(stderr, "[pcsx2-gs] aspect ratio %s, as the port asked before the GS opened\n",
                         aspectRequest == 2 ? "stretched" : aspectRequest == 1 ? "16:9" : "4:3");

        const GSVSyncMode vsync = params->vsync == 1u ? GSVSyncMode::FIFO
                                  : params->vsync == 2u ? GSVSyncMode::Mailbox
                                                        : GSVSyncMode::Disabled;
        if (!GSopen(options, options.Renderer, g_regs, vsync, false))
        {
            std::fprintf(stderr, "[pcsx2-gs] GSopen failed (%s)\n", Pcsx2Config::GSOptions::GetRendererName(options.Renderer));
            return 0;
        }
        g_open = true;
        int w = 0, h = 0;
        GSgetInternalResolution(&w, &h);
        std::fprintf(stderr, "[pcsx2-gs] %s, scale %.0f (%dx%d), window %ux%u, options: %s\n",
                     Pcsx2Config::GSOptions::GetRendererName(options.Renderer), options.UpscaleMultiplier, w, h,
                     g_window.surface_width, g_window.surface_height, params->options ? params->options : "");
        return 1;
    }

    void Close()
    {
        if (!g_open)
            return;
        GSclose();
        g_open = false;
#if !defined(_WIN32)
        if (g_display)
        {
            XCloseDisplay(g_display);
            g_display = nullptr;
        }
#endif
    }

    void Gif(const uint8_t *data, uint32_t qwc)
    {
        if (g_open && data && qwc)
            GSgifTransfer(data, qwc);
    }

    // PS2X_PRESENT_STATS=<file>: after each present, the swap chain's frame statistics (which present is on screen
    // and since which monitor refresh): what the monitor really showed, which the present times alone cannot tell
    // with mailbox vsync (tools/present_stats.py).
    void WritePresentStats()
    {
#if defined(_WIN32)
        static std::FILE *file = []() -> std::FILE *
        {
            const char *path = std::getenv("PS2X_PRESENT_STATS");
            std::FILE *f = (path && *path) ? std::fopen(path, "w") : nullptr;
            if (f)
                std::fputs("qpc,last_present,shown_present,shown_refresh,sync_refresh,sync_qpc\n", f);
            return f;
        }();
        GSDevice11 *device = file ? GSDevice11::GetInstance() : nullptr;
        IDXGISwapChain1 *swapChain = device ? device->GetSwapChain() : nullptr;
        if (!swapChain)
            return;
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        UINT last = 0;
        swapChain->GetLastPresentCount(&last);
        DXGI_FRAME_STATISTICS stats{};
        if (FAILED(swapChain->GetFrameStatistics(&stats)))
            stats = {};
        std::fprintf(file, "%lld,%u,%u,%u,%u,%lld\n", static_cast<long long>(now.QuadPart), last, stats.PresentCount,
                     stats.PresentRefreshCount, stats.SyncRefreshCount, static_cast<long long>(stats.SyncQPCTime.QuadPart));
#endif
    }

    void Vsync(const Pcsx2GsPrivRegs *regs)
    {
        if (!g_open || !regs)
            return;
        for (u32 i = 0; i < 15u; ++i)
            std::memcpy(g_regs + i * 0x10u, &regs->regset1[i], 8);
        std::memcpy(g_regs + 0x1000, &regs->csr, 8);
        std::memcpy(g_regs + 0x1010, &regs->imr, 8);
        std::memcpy(g_regs + 0x1040, &regs->busdir, 8);
        std::memcpy(g_regs + 0x1080, &regs->siglblid, 8);
        // As PCSX2's MTGS: CSR.FIELD (bit 13) picks the field.
        if (static uint32_t s_field = 0u; g_fineDepthInTurn)
            GSConfig.FineDepth = (s_field++ / 30u) % 2u != 0u;
        GSvsync((regs->csr & 0x2000u) ? 0u : 1u, true);
        WritePresentStats();
        // ReUnite: the resolution Merge just scaled the picture from (the PCRTC's display rectangle, before the
        // upscale), read here on the GS thread that owns the PCRTC state.
        if (g_gs_renderer)
        {
            const GSVector2i resolution = g_gs_renderer->PCRTCDisplays.GetResolution();
            if (resolution.x > 0 && resolution.y > 0)
                g_displaySize.store((static_cast<uint64_t>(static_cast<u32>(resolution.y)) << 32) | static_cast<u32>(resolution.x),
                                    std::memory_order_relaxed);
        }
    }

    void Reset()
    {
        if (g_open)
            GSreset(false);
    }

    void ReadFifo(uint8_t *dst, uint32_t qwc)
    {
        if (g_open && dst && qwc)
            GSInitAndReadFIFO(dst, qwc);
    }

    void Resize(uint32_t width, uint32_t height)
    {
        if (!g_open || width == 0u || height == 0u)
            return;
        g_window.surface_width = width;
        g_window.surface_height = height;
        pcsx2gs::SetRenderWindow(g_window);
        GSResizeDisplayWindow(width, height, 1.0f);
    }

    void SetScale(float scale)
    {
        if (!g_open)
            return;
        Pcsx2Config::GSOptions options = GSConfig;
        options.UpscaleMultiplier = std::max(1.0f, scale);
        EmuConfig.GS = options;
        GSUpdateConfig(options);
    }

    // As GSState::Defrost: a hardware reset (the HW renderer empties its texture cache and targets), then the memory.
    void LoadVram(const uint8_t *data, uint32_t size)
    {
        if (!g_open || !data || !g_gs_renderer)
            return;
        g_gs_renderer->Reset(true);
        std::memcpy(g_gs_renderer->m_mem.m_vm8, data, std::min<size_t>(size, g_gs_renderer->m_mem.m_vmsize));
    }

    uint32_t SaveVram(uint8_t *dst, uint32_t size)
    {
        if (!g_open || !dst || !g_gs_renderer)
            return 0;
        g_gs_renderer->Flush(GSState::GSFlushReason::SAVESTATE);
        g_gs_renderer->ReadbackTextureCache();
        const uint32_t bytes = std::min<uint32_t>(size, g_gs_renderer->m_mem.m_vmsize);
        std::memcpy(dst, g_gs_renderer->m_mem.m_vm8, bytes);
        return bytes;
    }

    // As GSState::InitReadFIFO, for an arbitrary transfer and leaving m_env/m_tr alone.
    uint32_t ReadLocal(uint8_t *dst, uint32_t size, uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg)
    {
        if (!g_open || !dst || !size || !g_gs_renderer)
            return 0;
        GIFRegBITBLTBUF blit{bitbltbuf};
        GIFRegTRXPOS pos{trxpos};
        GIFRegTRXREG reg{trxreg};
        g_gs_renderer->Flush(GSState::DOWNLOADFIFO);
        const GSVector4i rect(pos.SSAX, pos.SSAY, pos.SSAX + reg.RRW, pos.SSAY + reg.RRH);
        g_gs_renderer->InvalidateLocalMem(blit, rect);
        int x = pos.SSAX, y = pos.SSAY;
        g_gs_renderer->m_mem.ReadImageX(x, y, dst, static_cast<int>(size), blit, pos, reg);
        return size;
    }

    int Snapshot(const char *path)
    {
        u32 width = 0, height = 0;
        std::vector<u32> pixels;
        if (!g_open || !path || !GSSaveSnapshotToMemory(0, 0, false, false, &width, &height, &pixels) || !width || !height)
            return 0;
        std::FILE *file = std::fopen(path, "wb");
        if (!file)
            return 0;
        const u32 rowBytes = (width * 3u + 3u) & ~3u;
        const u32 imageBytes = rowBytes * height;
        u8 header[54] = {'B', 'M'};
        const auto put32 = [&](u32 offset, u32 value) { std::memcpy(header + offset, &value, 4); };
        put32(2, 54u + imageBytes);
        put32(10, 54u);
        put32(14, 40u);
        put32(18, width);
        put32(22, height);
        header[26] = 1;
        header[28] = 24;
        put32(34, imageBytes);
        std::fwrite(header, 1, sizeof(header), file);
        std::vector<u8> row(rowBytes, 0);
        for (u32 y = height; y-- > 0;)
        {
            for (u32 x = 0; x < width; ++x)
            {
                const u32 c = pixels[static_cast<size_t>(y) * width + x];
                row[x * 3 + 0] = static_cast<u8>(c >> 16);
                row[x * 3 + 1] = static_cast<u8>(c >> 8);
                row[x * 3 + 2] = static_cast<u8>(c);
            }
            std::fwrite(row.data(), 1, rowBytes, file);
        }
        std::fclose(file);
        return 1;
    }

    const Pcsx2GsApi g_api = {PCSX2GS_API_VERSION, Open, Close, Gif, Vsync, Reset, ReadFifo, Resize, SetScale, LoadVram, SaveVram, ReadLocal, pcsx2gs::SetOsd, Snapshot, pcsx2gs::SetMenu, pcsx2gs::MenuInput};
}

PCSX2GS_EXPORT const Pcsx2GsApi *pcsx2gs_get_api(uint32_t version)
{
    return version == PCSX2GS_API_VERSION ? &g_api : nullptr;
}

// The aspect ratio while the game runs (0 = 4:3, 1 = 16:9, 2 = fill the window), read at every present: the port uses
// it to follow the game's own 4:3 / 16:9 option. Exported on its own so that the API table above stays the same.
PCSX2GS_EXPORT void pcsx2gs_set_aspect(uint32_t mode)
{
    // ReUnite: kept for Open as well (a request made before the GS opens).
    g_aspectRequest.store(static_cast<int>(mode > 2u ? 0u : mode));
    EmuConfig.CurrentAspectRatio = AspectFromMode(mode);
}

// ReUnite: whether a movie plays (1) or not (0), as PCSX2's FMVstarted (IPU.cpp; set from the IPU's VDEC commands,
// cleared by Counters.cpp DoFMVSwitch). The port computes it from its own IPU and sets it before each vsync; the texture
// cache reads it to skip dumps while a movie plays (DumpTexturesWithFMVActive). GS thread, like the API table's calls.
extern bool FMVstarted; // HostStubs.cpp
PCSX2GS_EXPORT void pcsx2gs_set_fmv(uint32_t active)
{
    FMVstarted = active != 0u;
}

// ReUnite: a point of the window (client pixels) as a fraction of the picture the last present drew there, 0..1
// from its left / top edge to its right / bottom edge, -1 for both when the point is not on it. This is PCSX2's
// GSTranslateWindowToDisplayCoordinates over the rectangle its present got from CalculateDrawDstRect (aspect ratio,
// stretch, integer scaling, crop, alignment, window size), the way PCSX2's GunCon2 turns the pointer into display
// coordinates. PCSX2 calls it on its CPU thread while the GS thread presents; any thread may call it here too.
PCSX2GS_EXPORT void pcsx2gs_window_to_display(float window_x, float window_y, float *display_x, float *display_y)
{
    float x = -1.0f, y = -1.0f;
    GSTranslateWindowToDisplayCoordinates(window_x, window_y, &x, &y);
    if (display_x)
        *display_x = x;
    if (display_y)
        *display_y = y;
}

// ReUnite: generated replacements (include/pcsx2gs_api.h, compat/GSGeneratedReplacements.h): the port's
// rectangles drawn over a texture, composed once. GS thread, before open.
PCSX2GS_EXPORT int pcsx2gs_add_generated_replacement(const char *name, const Pcsx2GsRect *rects, uint32_t count, uint32_t variants,
                                                     Pcsx2GsDrawRectFn draw, void *user)
{
    return GSGeneratedReplacements::Add(name, rects, count, variants, draw, user) ? 1 : 0;
}

// ReUnite: which composition of a generated replacement the GS draws with, from the next vsync. Any thread.
PCSX2GS_EXPORT void pcsx2gs_set_generated_variant(const char *name, uint32_t variant)
{
    GSGeneratedReplacements::SetVariant(name, variant);
}

// ReUnite: 1 once the GS draws with the named generated replacement. Any thread.
PCSX2GS_EXPORT int pcsx2gs_generated_replacement_live(const char *name)
{
    return GSGeneratedReplacements::IsLive(name) ? 1 : 0;
}

// ReUnite: the variant the GS draws the named generated replacement with, -1 before it is composed. Any thread.
PCSX2GS_EXPORT int pcsx2gs_generated_variant_in_use(const char *name)
{
    return GSGeneratedReplacements::VariantInUse(name);
}

// ReUnite: the PS2 display resolution the picture shows (PCSX2's PCRTC resolution, in PS2 pixels before the
// upscale) as of the last vsync. Returns 0 before the first one. Any thread.
PCSX2GS_EXPORT int pcsx2gs_get_display_size(uint32_t *width, uint32_t *height)
{
    const uint64_t size = g_displaySize.load(std::memory_order_relaxed);
    if (width)
        *width = static_cast<uint32_t>(size);
    if (height)
        *height = static_cast<uint32_t>(size >> 32);
    return size != 0u ? 1 : 0;
}
