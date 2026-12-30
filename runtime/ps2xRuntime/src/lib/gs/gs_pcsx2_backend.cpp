// Modified by ReUnite (2026-10-24): the game's serial, title and GameIndex hardware fixes come from the game layer
// (PS2X_GAME_SERIAL, PS2X_GAME_TITLE, PS2X_PCSX2_HW_FIXES) and reach pcsx2gs through the options string; the HD texture
// folder is textures/<serial> instead of Urban Reign's. PS2X_GS_SCALE goes up to PCSX2's own limit.
// Modified by ReUnite (2026-10-24): PS2X_GS_FLIP_STATS prints fields and new images per second; NewImages() for the F3 counter;
// PS2X_PCSX2_MIPMAP/DEINTERLACE/TEXTURE_PRELOADING and the upscaling fixes reach PCSX2's GS through its game-database keys;
// PS2X_PCSX2_RENDERER picks PCSX2's renderer.
// Modified by ReUnite (2026-10-28): texture dumping (PS2X_PCSX2_DUMP_TEXTURES/_MIPMAPS/_FMV, the dumps folder) and
// PCSX2's FMV state from the IPU's VDEC commands at each vsync.
// Modified by ReUnite (2026-10-30): WindowToDisplay and DisplaySize through pcsx2gs_window_to_display and
// pcsx2gs_get_display_size, the cursor over the presented picture.
// Modified by ReUnite (2026-11-05): the port's generated replacements (runtime/gs/gs_generated_textures.h), handed to
// pcsx2gs before it opens; the composition's base for the port's drawing, the variant in use.
// Modified by ReUnite (2026-11-26): a game window covering its monitor is handed back to the compositor when the child
// is attached, so a launcher's last frame no longer stays on screen in fullscreen.
// Modified by ReUnite (2026-11-26): setAspectAtNextImage, an aspect applied from the first new image of the fields queued
// after the request, on the GS thread.
#include "runtime/gs/gs_pcsx2_backend.h"
#include "runtime/gs/gs_aspect.h"
#include "runtime/gs/gs_generated_textures.h"
#include "../ipu/ps2_ipu_compat.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#if (defined(_WIN32) || defined(__linux__)) && __has_include("pcsx2gs_api.h")
#include "pcsx2gs_api.h"
#define PS2X_HAS_PCSX2_GS 1
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#define PS2X_PCSX2GS_CALL __cdecl
#else
// Linux (docs/LINUX.md): libpcsx2gs.so (Vulkan) renders into an X11 child window of the game window.
#include <X11/Xlib.h>
#include <dlfcn.h>
#define PS2X_PCSX2GS_CALL
// raylib's GLFW is built with X11; on Linux raylib's GetWindowHandle() is the GLFWwindow*, this gives its X11 window.
extern "C" unsigned long glfwGetX11Window(void *window);
#endif
#endif

#if PS2X_HAS_PCSX2_GS
static_assert(sizeof(GSVSyncRegs) == sizeof(Pcsx2GsPrivRegs), "GSVSyncRegs must match Pcsx2GsPrivRegs");

namespace
{
    const Pcsx2GsApi *g_api = nullptr;
    void(PS2X_PCSX2GS_CALL *g_setAspect)(uint32_t) = nullptr; // pcsx2gs_set_aspect, when the library has it
    void(PS2X_PCSX2GS_CALL *g_setFmv)(uint32_t) = nullptr;    // pcsx2gs_set_fmv, when the library has it
    // pcsx2gs_window_to_display and pcsx2gs_get_display_size, when the library has them; any thread.
    void(PS2X_PCSX2GS_CALL *g_windowToDisplay)(float, float, float *, float *) = nullptr;
    int(PS2X_PCSX2GS_CALL *g_displaySize)(uint32_t *, uint32_t *) = nullptr;
    // pcsx2gs_add_generated_replacement and pcsx2gs_generated_replacement_live, when the library has them, and the
    // port's registrations, handed to the library on the GS thread just before it opens (EnsureOpen).
    Pcsx2GsAddGeneratedReplacementFn g_addGenerated = nullptr;
    Pcsx2GsGeneratedReplacementLiveFn g_generatedLive = nullptr;
    Pcsx2GsSetGeneratedVariantFn g_setGeneratedVariant = nullptr;
    Pcsx2GsGeneratedVariantInUseFn g_generatedVariantInUse = nullptr; // when the library has it
    struct GeneratedTexture
    {
        std::string name;
        std::vector<Pcsx2GsRect> rects;
        uint32_t variants = 1u;
        uint32_t variant = 0u; // asked for (setGeneratedVariant), handed over with the registration
        ps2x::gs::DrawGeneratedRect draw = nullptr;
        void *user = nullptr;
    };
    std::mutex g_generatedMutex;
    std::vector<GeneratedTexture> g_generated; // not resized after the hand-over: the library keeps pointers to them
    bool g_generatedHandedOver = false; // g_generatedMutex

    // The library's drawing callback for every registration (user = its GeneratedTexture): the port's, with the base
    // in the port's terms.
    int DrawGenerated(void *user, uint32_t index, uint32_t variant, uint8_t *rgba, uint32_t width, uint32_t height, uint32_t pitch,
                      uint32_t flags, const Pcsx2GsComposeBase *base)
    {
        const GeneratedTexture &texture = *static_cast<const GeneratedTexture *>(user);
        ps2x::gs::GeneratedBase view;
        if (base)
        {
            view.rgba = base->rgba;
            view.width = base->width;
            view.height = base->height;
            view.pitch = base->pitch;
            view.scaleX = base->scale_x;
            view.scaleY = base->scale_y;
            view.cellX = base->cell_x;
            view.cellY = base->cell_y;
        }
        return texture.draw(texture.user, index, variant, rgba, width, height, pitch, flags, base ? &view : nullptr);
    }

    // PCSX2's FMV state (ReUnite), ported from IPU_MultiISA.cpp ipuVDEC and Counters.cpp DoFMVSwitch: a movie
    // starts once the IPU has run VDEC more than 5 times, and ends when it has run none for 60,000,000 EE cycles
    // (0.2 s of the EE's 294.912 MHz; measured here on the host clock, which the emulated time follows). PCSX2's GS
    // skips texture dumps while a movie plays. GS thread (VSync).
    struct FmvState
    {
        uint32_t lastCount = 0u;
        uint32_t sinceStart = 0u; // VDECs counted while no movie plays
        std::chrono::steady_clock::time_point lastVdec{};
        bool active = false;
    };

    bool updateFmvState(FmvState &state, std::chrono::steady_clock::time_point now)
    {
        const uint32_t count = ps2_ipu_vdec_count();
        const uint32_t added = count - state.lastCount;
        state.lastCount = count;
        if (added != 0u)
        {
            state.lastVdec = now;
            if (!state.active)
            {
                state.sinceStart += added;
                if (state.sinceStart > 5u)
                    state.active = true;
            }
        }
        else if (state.active && now - state.lastVdec > std::chrono::nanoseconds(203450521)) // 60e6 / 294.912 MHz
        {
            state.active = false;
            state.sinceStart = 0u;
        }
        return state.active;
    }
    const std::chrono::steady_clock::time_point g_processStart = std::chrono::steady_clock::now();
#if defined(_WIN32)
    HWND g_parent = nullptr;
    HWND g_child = nullptr;
#else
    // The main thread's own X11 connection (GLFW's stays GLFW's); the library opens another one on the GS thread.
    Display *g_display = nullptr;
    Window g_parent = 0;
    Window g_child = 0;
#endif
    std::atomic<uint64_t> g_presents{0u};
    std::atomic<uint64_t> g_newImages{0u}; // fields that showed a new image (DISPFB moved), ReUnite
    // ps2x::gs::setAspectAtNextImage: the fields queued so far (GSPcsx2Backend::FieldQueued), and the
    // aspect asked for: 0 none, else (fields queued at the time << 2) | (the aspect + 1), one word so the GS thread never
    // reads one request's aspect with another's count.
    std::atomic<uint64_t> g_fieldsQueued{0u};
    std::atomic<uint64_t> g_pendingAspect{0u};
    constexpr uint64_t kAspectLatestFields = 8u; // a game whose display buffer never moves still gets it
    std::atomic<uint32_t> g_clientWidth{0u};
    std::atomic<uint32_t> g_clientHeight{0u};

    std::filesystem::path exeDirectory()
    {
#if defined(_WIN32)
        wchar_t path[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
        return length ? std::filesystem::path(path).parent_path() : std::filesystem::current_path();
#else
        std::error_code error;
        const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", error);
        return error ? std::filesystem::current_path() : self.parent_path();
#endif
    }

    std::string utf8(const std::filesystem::path &path)
    {
        const std::u8string text = path.u8string();
        return std::string(reinterpret_cast<const char *>(text.data()), text.size());
    }

    int envInt(const char *name, int fallback)
    {
        const char *value = std::getenv(name);
        return (value && *value) ? std::atoi(value) : fallback;
    }

#if defined(_WIN32)
    // The child window only shows the GS output: mouse input goes through to the game window (HTTRANSPARENT works
    // because both belong to the main thread, which also pumps this window's messages).
    LRESULT CALLBACK ChildProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
    {
        switch (msg)
        {
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_ERASEBKGND:
            return 1;
        default:
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        }
    }
#else
    // The game window's client size (X11).
    void parentSize(uint32_t &width, uint32_t &height)
    {
        XWindowAttributes attributes{};
        XGetWindowAttributes(g_display, g_parent, &attributes);
        width = static_cast<uint32_t>(std::max(1, attributes.width));
        height = static_cast<uint32_t>(std::max(1, attributes.height));
    }
#endif

    // PS2X_GIF_DUMP=<start seconds>:<fields>:<file>: the GIF stream sent to PCSX2's GS, from the first vsync after
    // <start seconds> of run time, for <fields> fields. Records (little endian): 'M' u32 size + GS local memory at the
    // start, 'G' u32 size + GIF qwords as sent, 'V' u32 size + u64 field + GSVSyncRegs at each vsync.
    // tools/gif_dump.py lists the draws.
    struct GifDump
    {
        double startSeconds = 0.0;
        uint64_t fields = 0u;
        std::FILE *file = nullptr;
        bool active = false;
        bool done = false;
    };

    GifDump &gifDump()
    {
        static GifDump dump = []
        {
            GifDump result;
            const char *value = std::getenv("PS2X_GIF_DUMP");
            unsigned long long fields = 0u;
            char path[512]{};
            if (value && std::sscanf(value, "%lf:%llu:%511[^\n]", &result.startSeconds, &fields, path) == 3)
            {
                result.fields = fields;
                result.file = std::fopen(path, "wb");
            }
            result.done = result.file == nullptr;
            return result;
        }();
        return dump;
    }

    void gifDumpRecord(char type, const void *data, uint32_t size, const void *prefix = nullptr, uint32_t prefixSize = 0u)
    {
        GifDump &dump = gifDump();
        const uint32_t total = size + prefixSize;
        std::fputc(type, dump.file);
        std::fwrite(&total, 4, 1, dump.file);
        if (prefixSize)
            std::fwrite(prefix, 1, prefixSize, dump.file);
        std::fwrite(data, 1, size, dump.file);
    }

    // Bytes per pixel in a host <-> local transfer (PCSX2's trbpp).
    uint32_t transferBits(uint32_t psm)
    {
        switch (psm)
        {
        case 0x00u: case 0x30u: return 32u;
        case 0x01u: case 0x31u: return 24u;
        case 0x02u: case 0x0Au: case 0x32u: case 0x3Au: return 16u;
        case 0x13u: case 0x1Bu: return 8u;
        case 0x14u: case 0x24u: case 0x2Cu: return 4u;
        default: return 32u;
        }
    }
}

// PS2X_FRAME_TIMES with PCSX2's GS: one row per present (vsync), in the columns of the host loop's file (ps2_runtime.cpp)
// so tools/pacing_summary.py and image_cadence.py read it. The image is not hashed (a GPU readback per frame): a field
// counts as a new image when the game sent drawing data (>= 4 KB of GIF) since the previous one.
bool ps2xHostVsync(std::chrono::steady_clock::time_point &lastVblank, std::chrono::nanoseconds &period) noexcept; // Kernel/host_vsync.cpp

void GSPcsx2Backend::WriteFrameTime(std::chrono::steady_clock::time_point presentStart)
{
    static std::FILE *file = []() -> std::FILE *
    {
        const char *path = std::getenv("PS2X_FRAME_TIMES");
        std::FILE *f = (path && *path) ? std::fopen(path, "w") : nullptr;
        if (f)
            std::fputs("seconds,field,source_sequence,render_revision,new_source,interval_ms,submit_ms,swap_ms,shared,hash_valid,image_hash,image_changed,start_phase_ms,end_phase_ms\n", f);
        return f;
    }();
    if (!file)
        return;
    const auto now = std::chrono::steady_clock::now();
    const double seconds = std::chrono::duration<double>(now - g_processStart).count();
    const double interval = m_lastPresent.time_since_epoch().count() ? std::chrono::duration<double, std::milli>(now - m_lastPresent).count() : 0.0;
    const double present = std::chrono::duration<double, std::milli>(now - presentStart).count();
    const uint64_t drawn = m_gifBytes - m_gifBytesAtPresent;
    // Where the present started and ended within the monitor's refresh (ms after its last vblank; -1 = unknown).
    double startPhase = -1.0;
    double endPhase = -1.0;
    std::chrono::steady_clock::time_point lastVblank;
    std::chrono::nanoseconds period{};
    if (ps2xHostVsync(lastVblank, period) && period.count() > 0)
    {
        auto phase = [&](std::chrono::steady_clock::time_point t)
        {
            const int64_t ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t - lastVblank).count() % period.count();
            return static_cast<double>(ns < 0 ? ns + period.count() : ns) / 1e6;
        };
        startPhase = phase(presentStart);
        endPhase = phase(now);
    }
    std::fprintf(file, "%.6f,%llu,%llu,0,-1,%.4f,%.4f,0,0,1,%llu,%d,%.3f,%.3f\n", seconds, static_cast<unsigned long long>(m_fields + 1u),
                 static_cast<unsigned long long>(m_fields + 1u), interval, present, static_cast<unsigned long long>(drawn),
                 drawn >= 4096u ? 1 : 0, startPhase, endPhase);
    m_lastPresent = now;
    m_gifBytesAtPresent = m_gifBytes;
}

bool GSPcsx2Backend::Requested()
{
    static const bool requested = []
    {
        // The default since PROGRESS §85; PS2X_GS_RENDERER=nativo (config.ini Renderizador=nativo) keeps the port's GS.
        const char *value = std::getenv("PS2X_GS_RENDERER");
        std::string name = (value && *value) ? value : "pcsx2";
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (name != "pcsx2")
            return false;
#if defined(_WIN32)
        const std::filesystem::path dll = exeDirectory() / "pcsx2gs.dll";
        HMODULE module = LoadLibraryW(dll.c_str());
        if (!module)
        {
            std::fprintf(stderr, "[gs] PS2X_GS_RENDERER=pcsx2 but %s did not load (error %lu); using the built-in GS\n",
                         dll.string().c_str(), GetLastError());
            return false;
        }
        const auto symbol = [module](const char *name) { return reinterpret_cast<void *>(GetProcAddress(module, name)); };
#else
        const std::filesystem::path dll = exeDirectory() / "libpcsx2gs.so";
        void *module = dlopen(dll.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!module)
        {
            std::fprintf(stderr, "[gs] PS2X_GS_RENDERER=pcsx2 but %s did not load (%s); using the built-in GS\n",
                         dll.string().c_str(), dlerror());
            return false;
        }
        const auto symbol = [module](const char *name) { return dlsym(module, name); };
#endif
        const auto getApi = reinterpret_cast<Pcsx2GsGetApiFn>(symbol("pcsx2gs_get_api"));
        g_api = getApi ? getApi(PCSX2GS_API_VERSION) : nullptr;
        g_setAspect = reinterpret_cast<void(PS2X_PCSX2GS_CALL *)(uint32_t)>(symbol("pcsx2gs_set_aspect"));
        g_setFmv = reinterpret_cast<void(PS2X_PCSX2GS_CALL *)(uint32_t)>(symbol("pcsx2gs_set_fmv"));
        g_windowToDisplay = reinterpret_cast<void(PS2X_PCSX2GS_CALL *)(float, float, float *, float *)>(symbol("pcsx2gs_window_to_display"));
        g_displaySize = reinterpret_cast<int(PS2X_PCSX2GS_CALL *)(uint32_t *, uint32_t *)>(symbol("pcsx2gs_get_display_size"));
        g_addGenerated = reinterpret_cast<Pcsx2GsAddGeneratedReplacementFn>(symbol("pcsx2gs_add_generated_replacement"));
        g_generatedLive = reinterpret_cast<Pcsx2GsGeneratedReplacementLiveFn>(symbol("pcsx2gs_generated_replacement_live"));
        g_setGeneratedVariant = reinterpret_cast<Pcsx2GsSetGeneratedVariantFn>(symbol("pcsx2gs_set_generated_variant"));
        g_generatedVariantInUse = reinterpret_cast<Pcsx2GsGeneratedVariantInUseFn>(symbol("pcsx2gs_generated_variant_in_use"));
        if (!g_api)
        {
            std::fprintf(stderr, "[gs] %s has no matching pcsx2gs_get_api (version %u); using the built-in GS\n",
                         dll.filename().string().c_str(), PCSX2GS_API_VERSION);
            return false;
        }
        std::fprintf(stderr, "[gs] renderer: PCSX2 GS (%s)\n", dll.filename().string().c_str());
        return true;
    }();
    return requested;
}

void GSPcsx2Backend::AttachHostWindow(void *parentHwnd)
{
    if (!Requested() || !parentHwnd || g_child)
        return;
#if defined(_WIN32)
    g_parent = static_cast<HWND>(parentHwnd);
    // The game window must not paint over its child (GLFW already sets WS_CLIPCHILDREN; made sure here).
    SetWindowLongPtrW(g_parent, GWL_STYLE, GetWindowLongPtrW(g_parent, GWL_STYLE) | WS_CLIPCHILDREN);
    WNDCLASSW wc{};
    wc.lpfnWndProc = ChildProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ps2x_pcsx2_gs";
    RegisterClassW(&wc);
    RECT rect{};
    GetClientRect(g_parent, &rect);
    const uint32_t width = static_cast<uint32_t>(std::max<LONG>(1, rect.right - rect.left));
    const uint32_t height = static_cast<uint32_t>(std::max<LONG>(1, rect.bottom - rect.top));
    g_child = CreateWindowExW(WS_EX_NOPARENTNOTIFY, wc.lpszClassName, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0,
                              static_cast<int>(width), static_cast<int>(height), g_parent, nullptr, wc.hInstance, nullptr);
    if (!g_child)
    {
        std::fprintf(stderr, "[gs] PCSX2 GS: child window creation failed (error %lu)\n", GetLastError());
        return;
    }
    g_clientWidth.store(width);
    g_clientHeight.store(height);
    // A program that drew in this window before the game (a launcher) leaves its swap chain flipped straight to the
    // screen when the window covers its monitor (borderless fullscreen): the monitor then keeps showing that swap
    // chain's last frame, black, instead of the compositor's picture with this child on top, until the window changes
    // (Alt-Tab), and a variable-refresh monitor drops to its lowest rate. Changing the window's size by a pixel and back
    // hands the screen back to the compositor; the game window presents nothing of its own while the GS shows, so it is
    // not flipped to the screen again.
    RECT window{};
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetWindowRect(g_parent, &window) && GetMonitorInfoW(MonitorFromWindow(g_parent, MONITOR_DEFAULTTONEAREST), &monitor) &&
        EqualRect(&window, &monitor.rcMonitor))
    {
        const int w = window.right - window.left, h = window.bottom - window.top;
        SetWindowPos(g_parent, nullptr, window.left, window.top, w, h - 1, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(g_parent, nullptr, window.left, window.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        std::fprintf(stderr, "[gs] the game window covers its monitor: handed back to the compositor\n");
    }
#else
    // parentHwnd: raylib's GLFWwindow*. The child selects no input, so the pointer events go on to the game window (X11
    // propagates them to the first ancestor that selected them), and the keyboard focus stays on the game window.
    g_display = XOpenDisplay(nullptr);
    if (!g_display)
    {
        std::fprintf(stderr, "[gs] PCSX2 GS: cannot open the X11 display\n");
        return;
    }
    g_parent = static_cast<Window>(glfwGetX11Window(parentHwnd));
    if (!g_parent)
    {
        std::fprintf(stderr, "[gs] PCSX2 GS: the game window is not an X11 window\n");
        return;
    }
    uint32_t width = 1u, height = 1u;
    parentSize(width, height);
    XSetWindowAttributes attributes{};
    attributes.background_pixel = BlackPixel(g_display, DefaultScreen(g_display));
    g_child = XCreateWindow(g_display, g_parent, 0, 0, width, height, 0, CopyFromParent, InputOutput, CopyFromParent,
                            CWBackPixel, &attributes);
    if (!g_child)
    {
        std::fprintf(stderr, "[gs] PCSX2 GS: child window creation failed\n");
        return;
    }
    XMapWindow(g_display, g_child);
    XSync(g_display, False); // the window exists before the GS thread makes a Vulkan surface for it
    g_clientWidth.store(width);
    g_clientHeight.store(height);
#endif
}

void GSPcsx2Backend::HostTick()
{
    if (!g_child)
        return;
#if defined(_WIN32)
    RECT rect{};
    GetClientRect(g_parent, &rect);
    const uint32_t width = static_cast<uint32_t>(std::max<LONG>(1, rect.right - rect.left));
    const uint32_t height = static_cast<uint32_t>(std::max<LONG>(1, rect.bottom - rect.top));
#else
    uint32_t width = 1u, height = 1u;
    parentSize(width, height);
#endif
    if (width == g_clientWidth.load(std::memory_order_relaxed) && height == g_clientHeight.load(std::memory_order_relaxed))
        return;
#if defined(_WIN32)
    SetWindowPos(g_child, nullptr, 0, 0, static_cast<int>(width), static_cast<int>(height), SWP_NOZORDER | SWP_NOACTIVATE);
#else
    XResizeWindow(g_display, g_child, width, height);
    XFlush(g_display);
#endif
    g_clientWidth.store(width, std::memory_order_relaxed);
    g_clientHeight.store(height, std::memory_order_relaxed);
}

bool GSPcsx2Backend::Active()
{
    return g_child != decltype(g_child){};
}

void GSPcsx2Backend::SetOsd(const char *top, uint32_t topRgba, float topAlpha, const char *bottom)
{
    if (g_api && g_child)
        g_api->set_osd(top, topRgba, topAlpha, bottom);
}

void GSPcsx2Backend::SetMenu(void *draw, void *user)
{
    if (g_api)
        g_api->set_menu(reinterpret_cast<Pcsx2GsMenuFn>(draw), user);
}

void GSPcsx2Backend::SetMenuInput(const void *input)
{
    if (g_api && input)
        g_api->menu_input(static_cast<const Pcsx2GsMenuInput *>(input));
}

uint64_t GSPcsx2Backend::Presents()
{
    return g_presents.load(std::memory_order_relaxed);
}

uint64_t GSPcsx2Backend::NewImages()
{
    return g_newImages.load(std::memory_order_relaxed);
}

// The child window covers the game window's client area from (0, 0) at its size (HostTick), and the GS sizes its swap
// chain to the child (VSync), so the game window's client pixels are the ones PCSX2's draw rectangle is in.
bool GSPcsx2Backend::WindowToDisplay(float windowX, float windowY, float &x, float &y)
{
    if (!g_windowToDisplay || !g_child)
        return false;
    g_windowToDisplay(windowX, windowY, &x, &y);
    return true;
}

bool GSPcsx2Backend::DisplaySize(uint32_t &width, uint32_t &height)
{
    return g_displaySize && g_child && g_displaySize(&width, &height) != 0;
}

namespace
{
    bool g_hostUiVisible = false;
}

void GSPcsx2Backend::SetHostUiVisible(bool visible)
{
    if (!g_child || g_hostUiVisible == visible)
        return;
    g_hostUiVisible = visible;
#if defined(_WIN32)
    ShowWindow(g_child, visible ? SW_HIDE : SW_SHOWNA);
#else
    if (visible)
        XUnmapWindow(g_display, g_child);
    else
        XMapWindow(g_display, g_child);
    XFlush(g_display);
#endif
}

bool GSPcsx2Backend::HostUiVisible()
{
    return g_hostUiVisible;
}

GSPcsx2Backend::GSPcsx2Backend() = default;

GSPcsx2Backend::~GSPcsx2Backend()
{
    if (m_open && g_api)
        g_api->close();
}

// Opened on the GS thread at its first command, not from Initialize: the main thread (which owns the window and
// pumps its messages) is then free while DXGI creates the swap chain.
bool GSPcsx2Backend::EnsureOpen()
{
    if (m_open)
        return true;
    if (m_failed || !g_api || !g_child)
        return false;
    const std::filesystem::path dir = exeDirectory();
    const std::string resources = utf8(dir / "resources");
    // PS2X_DATA_DIR: where the player's files are when the executable's folder is read-only (an installed copy; the
    // port sets it from URBAN_USER_DIR): the shader cache and the HD textures go there.
    const char *dataDirValue = std::getenv("PS2X_DATA_DIR");
    const std::filesystem::path dataDir = (dataDirValue && *dataDirValue) ? std::filesystem::path(dataDirValue) : dir;
    const std::filesystem::path cacheDir = dataDir / "shadercache_pcsx2";
    std::error_code ec;
    std::filesystem::create_directories(cacheDir, ec);
    const std::string cache = utf8(cacheDir);
    m_width = g_clientWidth.load();
    m_height = g_clientHeight.load();
    Pcsx2GsOpenParams params{};
    params.hwnd = reinterpret_cast<void *>(g_child);
    params.width = m_width;
    params.height = m_height;
    // Internal resolution multiplier. PCSX2 clamps it to the GPU's limit itself (GSClampUpscaleMultiplier: the largest
    // texture / 1280, i.e. 12x with D3D11's 16384, 25x with Vulkan's 32768) and says so on screen; 32 is just a sanity
    // bound on the variable.
    params.scale = static_cast<float>(std::clamp(envInt("PS2X_GS_SCALE", 1), 1, 32));
    params.resources = resources.c_str();
    params.cache = cache.c_str();
#if defined(_WIN32)
    constexpr int kDefaultVsync = 2; // mailbox: no tearing, no wait
#else
    // Linux: present without waiting. NVIDIA offers no mailbox for an X11 window under XWayland, so PCSX2 fell back to
    // FIFO, which made the GS thread wait for the compositor: a 4-fighter fight at ~52 frames/s (minimum 30) instead of
    // 59.7 (docs/LINUX.md). The desktop compositor shows the latest image, as mailbox would.
    constexpr int kDefaultVsync = 0;
#endif
    params.vsync = static_cast<uint32_t>(std::clamp(envInt("PS2X_PCSX2_VSYNC", kDefaultVsync), 0, 2));
    params.stretch = envInt("PS2X_PCSX2_STRETCH", 0) != 0 ? 1u : 0u;
    // Image options (pcsx2gs_api.h): PS2X_PCSX2_<KEY> -> key=value. FXAA is on unless PS2X_PCSX2_FXAA=0.
    static constexpr struct
    {
        const char *variable;
        const char *key;
        const char *fallback;
    } kOptions[] = {
        {"PS2X_PCSX2_FXAA", "fxaa", "1"},
        {"PS2X_PCSX2_TEXTURE_FILTERING", "texture_filtering", nullptr},
        {"PS2X_PCSX2_TRILINEAR", "trilinear", nullptr},
        {"PS2X_PCSX2_ANISOTROPY", "anisotropy", nullptr},
        {"PS2X_PCSX2_CAS", "cas", nullptr},
        {"PS2X_PCSX2_CAS_SHARPNESS", "cas_sharpness", nullptr},
        {"PS2X_PCSX2_SHADEBOOST", "shadeboost", nullptr},
        {"PS2X_PCSX2_BRIGHTNESS", "brightness", nullptr},
        {"PS2X_PCSX2_CONTRAST", "contrast", nullptr},
        {"PS2X_PCSX2_SATURATION", "saturation", nullptr},
        {"PS2X_PCSX2_GAMMA", "gamma", nullptr},
        {"PS2X_PCSX2_TV_SHADER", "tv_shader", nullptr},
        {"PS2X_PCSX2_PRESENT_FILTER", "present_filter", nullptr},
        {"PS2X_PCSX2_DITHERING", "dithering", nullptr},
        {"PS2X_PCSX2_BLENDING", "blending", nullptr},
        {"PS2X_PCSX2_TEXTURE_PRECACHE", "texture_precache", nullptr},
        // ReUnite: PCSX2's remaining main graphics settings, through the same keys its game
        // database uses (Bridge.cpp ApplyHwFix): mipmapping, deinterlacing (GSInterlaceMode; applies while the mode is
        // Automatic), texture preloading, and the upscaling fixes (half-pixel offset, round sprite, align sprite,
        // bilinear upscale, native scaling).
        {"PS2X_PCSX2_MIPMAP", "mipmap", nullptr},
        {"PS2X_PCSX2_DEINTERLACE", "deinterlace", nullptr},
        {"PS2X_PCSX2_TEXTURE_PRELOADING", "texturePreloading", nullptr},
        {"PS2X_PCSX2_HALF_PIXEL_OFFSET", "halfPixelOffset", nullptr},
        {"PS2X_PCSX2_ROUND_SPRITE", "roundSprite", nullptr},
        {"PS2X_PCSX2_ALIGN_SPRITE", "alignSprite", nullptr},
        {"PS2X_PCSX2_BILINEAR_UPSCALE", "bilinearUpscale", nullptr},
        {"PS2X_PCSX2_NATIVE_SCALING", "nativeScaling", nullptr},
        // ReUnite: a 16-bit depth buffer with the GPU's precision (0 = the PS2's; 2 = off and on in turn, a test).
        {"PS2X_PCSX2_FINE_DEPTH", "fine_depth", "1"},
        // ReUnite: PCSX2's Renderer setting by name (D3D11 or D3D12 on Windows, Vulkan elsewhere; the bridge
        // keeps its default for a name this build lacks).
        {"PS2X_PCSX2_RENDERER", "renderer", nullptr},
        // ReUnite: PCSX2's texture dumping (Dump Textures, Dump Mipmaps, Dump FMV Textures).
        {"PS2X_PCSX2_DUMP_TEXTURES", "dump_textures", nullptr},
        {"PS2X_PCSX2_DUMP_MIPMAPS", "dump_mipmaps", nullptr},
        {"PS2X_PCSX2_DUMP_FMV", "dump_fmv", nullptr},
    };
    std::string options;
    for (const auto &option : kOptions)
    {
        const char *value = std::getenv(option.variable);
        if (!value || !*value)
            value = option.fallback;
        if (value)
            options += std::string(option.key) + "=" + value + ";";
    }
    // The game's identity (PS2X_GAME_SERIAL, PS2X_GAME_TITLE: set by the game layer) and its gsHWFixes entry of PCSX2's
    // GameIndex.yaml (PS2X_PCSX2_HW_FIXES="autoFlush=2;textureInsideRT=1;..." with PCSX2's key names and values; the
    // GS applies them as PCSX2's game database does). Per-game data lives in the game layer, not here.
    const char *serial = std::getenv("PS2X_GAME_SERIAL");
    if (serial && *serial)
        options += std::string("serial=") + serial + ";";
    if (const char *title = std::getenv("PS2X_GAME_TITLE"); title && *title)
        options += std::string("title=") + title + ";";
    if (const char *fixes = std::getenv("PS2X_PCSX2_HW_FIXES"); fixes && *fixes)
    {
        options += fixes;
        if (options.back() != ';')
            options += ';';
    }
    // HD textures (PS2X_PCSX2_TEXTURES=0 turns them off): PCSX2's replacement packs, from PS2X_PCSX2_TEXTURE_DIR (the
    // folder holding replacements/) or textures/<serial> in PS2X_DATA_DIR, next to the program or up to three folders
    // above it (the repository's textures/ when the program runs from build/<platform>/bin).
    std::filesystem::path textureFolder; // the pack folder in use (holding replacements/), if any
    if (envInt("PS2X_PCSX2_TEXTURES", 1) != 0)
    {
        const char *textureDir = std::getenv("PS2X_PCSX2_TEXTURE_DIR");
        const bool explicitDir = textureDir && *textureDir;
        std::filesystem::path folder;
        if (explicitDir)
            folder = textureDir;
        else if (serial && *serial)
        {
            folder = dataDir / "textures" / serial;
            if (!std::filesystem::is_directory(folder / "replacements", ec))
            {
                std::filesystem::path base = dir;
                for (int up = 0; up < 4; ++up, base = base.parent_path())
                {
                    if (std::filesystem::is_directory(base / "textures" / serial / "replacements", ec))
                    {
                        folder = base / "textures" / serial;
                        break;
                    }
                }
            }
        }
        if (!folder.empty() && std::filesystem::is_directory(folder / "replacements", ec))
        {
            options += "texture_dir=" + utf8(folder) + ";";
            textureFolder = folder;
        }
        else if (explicitDir)
            std::fprintf(stderr, "[gs] PS2X_PCSX2_TEXTURE_DIR: no replacements folder in %s\n", utf8(folder).c_str());
    }
    // Texture dumps (ReUnite) go to <pack folder>/dumps like PCSX2's, beside the replacements in use; without a
    // pack, to textures/<serial>/dumps in PS2X_DATA_DIR (next to the program). PCSX2 creates <serial>, dumps/ and
    // replacements/ but not the textures folder above them, which its host creates at startup (EmuFolders::
    // EnsureFoldersExist); here that is this host's job, or every dump is dropped.
    if (envInt("PS2X_PCSX2_DUMP_TEXTURES", 0) != 0)
    {
        if (textureFolder.empty() && serial && *serial)
            textureFolder = dataDir / "textures" / serial;
        if (textureFolder.empty())
            std::fprintf(stderr, "[gs] PS2X_PCSX2_DUMP_TEXTURES: no game serial (PS2X_GAME_SERIAL), nothing is dumped\n");
        else
        {
            std::filesystem::create_directories(textureFolder.parent_path(), ec);
            if (ec)
                std::fprintf(stderr, "[gs] PS2X_PCSX2_DUMP_TEXTURES: cannot create %s (%s), nothing is dumped\n",
                             utf8(textureFolder.parent_path()).c_str(), ec.message().c_str());
            else
            {
                options += "dump_dir=" + utf8(textureFolder) + ";";
                std::fprintf(stderr, "[gs] dumping textures to %s\n", utf8(textureFolder / "dumps").c_str());
            }
        }
    }
    params.options = options.c_str();
    // The port's generated replacements, before the renderer exists, so the first use of each texture finds them.
    {
        std::lock_guard<std::mutex> lock(g_generatedMutex);
        if (!g_generatedHandedOver && g_addGenerated)
            for (const GeneratedTexture &texture : g_generated)
            {
                if (!g_addGenerated(texture.name.c_str(), texture.rects.data(), static_cast<uint32_t>(texture.rects.size()),
                                    texture.variants, DrawGenerated, const_cast<GeneratedTexture *>(&texture)))
                    std::fprintf(stderr, "[gs] generated texture %s was not accepted\n", texture.name.c_str());
                else if (texture.variant != 0u && g_setGeneratedVariant)
                    g_setGeneratedVariant(texture.name.c_str(), texture.variant);
            }
        g_generatedHandedOver = true;
    }
    m_open = g_api->open(&params) != 0;
    m_failed = !m_open;
    if (m_open && !m_pendingVram.empty())
    {
        g_api->load_vram(m_pendingVram.data(), static_cast<uint32_t>(m_pendingVram.size()));
        m_pendingVram.clear();
    }
    if (m_failed)
        std::fprintf(stderr, "[gs] PCSX2 GS failed to open; nothing will be drawn\n");
    return m_open;
}

// GS::init and save-state loads: the GS local memory as the state has it. Kept until the GS is open.
void GSPcsx2Backend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    if (!vram || vramSize == 0u)
        return;
    m_pendingVram.assign(vram, vram + vramSize);
    m_vramSize = vramSize;
    m_downloadLeft = 0u;
    if (m_open)
    {
        g_api->load_vram(m_pendingVram.data(), static_cast<uint32_t>(m_pendingVram.size()));
        m_pendingVram.clear();
    }
}

void GSPcsx2Backend::Reset()
{
    m_downloadLeft = 0u;
    if (m_open)
        g_api->reset();
}

void GSPcsx2Backend::GsReset()
{
    Reset();
}

void GSPcsx2Backend::BeginTransfer(const GSTransferCommand &command)
{
    if (command.direction != 1u)
    {
        m_downloadLeft = 0u;
        return;
    }
    m_download = command;
    const uint64_t bits = static_cast<uint64_t>(command.trxreg.rrw) * command.trxreg.rrh * transferBits(command.bitbltbuf.spsm);
    m_downloadLeft = static_cast<uint32_t>(std::min<uint64_t>((bits + 7u) / 8u, 4u * 1024u * 1024u));
}

uint32_t GSPcsx2Backend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    const uint32_t count = std::min(maxBytes, m_downloadLeft);
    if (count == 0u || !EnsureOpen())
        return 0u;
    const uint32_t qwc = (count + 15u) / 16u;
    if (dst && qwc * 16u <= maxBytes)
        g_api->read_fifo(dst, qwc);
    else
    {
        static thread_local std::vector<uint8_t> scratch;
        scratch.assign(static_cast<size_t>(qwc) * 16u, 0u);
        g_api->read_fifo(scratch.data(), qwc);
        if (dst)
            std::memcpy(dst, scratch.data(), count);
    }
    m_downloadLeft -= count;
    return count;
}

// Save states: the GS local memory with the render targets written back (the GS is opened lazily, so before its
// first command the memory is still the one Initialize got).
void GSPcsx2Backend::SnapshotVram(std::vector<uint8_t> &out) const
{
    if (!m_open)
    {
        out = m_pendingVram;
        return;
    }
    out.assign(m_vramSize, 0u);
    out.resize(g_api->save_vram(out.data(), static_cast<uint32_t>(out.size())));
}

bool GSPcsx2Backend::ReadTransfer(const GSTransferCommand &command, std::vector<uint8_t> &out)
{
    if (!EnsureOpen())
        return false;
    const GSBitBltBuf &b = command.bitbltbuf;
    const GSTrxPos &p = command.trxpos;
    const uint64_t bitbltbuf = static_cast<uint64_t>(b.sbp & 0x3FFFu) | (static_cast<uint64_t>(b.sbw & 0x3Fu) << 16) |
                               (static_cast<uint64_t>(b.spsm & 0x3Fu) << 24) | (static_cast<uint64_t>(b.dbp & 0x3FFFu) << 32) |
                               (static_cast<uint64_t>(b.dbw & 0x3Fu) << 48) | (static_cast<uint64_t>(b.dpsm & 0x3Fu) << 56);
    const uint64_t trxpos = static_cast<uint64_t>(p.ssax & 0x7FFu) | (static_cast<uint64_t>(p.ssay & 0x7FFu) << 16) |
                            (static_cast<uint64_t>(p.dsax & 0x7FFu) << 32) | (static_cast<uint64_t>(p.dsay & 0x7FFu) << 48) |
                            (static_cast<uint64_t>(p.dir & 3u) << 59);
    const uint64_t trxreg = static_cast<uint64_t>(command.trxreg.rrw & 0xFFFu) | (static_cast<uint64_t>(command.trxreg.rrh & 0xFFFu) << 32);
    const uint64_t bits = static_cast<uint64_t>(command.trxreg.rrw) * command.trxreg.rrh * transferBits(b.spsm);
    out.assign(static_cast<size_t>((bits + 7u) / 8u), 0u);
    if (out.empty())
        return true;
    out.resize(g_api->read_local(out.data(), static_cast<uint32_t>(out.size()), bitbltbuf, trxpos, trxreg));
    return true;
}

GSTransferSnapshot GSPcsx2Backend::GetTransferSnapshot() const
{
    GSTransferSnapshot snapshot;
    snapshot.direction = m_downloadLeft ? 1u : 3u;
    snapshot.localToHostPendingBytes = m_downloadLeft;
    return snapshot;
}

void GSPcsx2Backend::RawGif(const uint8_t *data, uint32_t sizeBytes)
{
    if (sizeBytes >= 16u && EnsureOpen())
    {
        g_api->gif(data, sizeBytes / 16u);
        m_gifBytes += sizeBytes;
        if (gifDump().active)
            gifDumpRecord('G', data, sizeBytes & ~15u);
    }
}

void GSPcsx2Backend::VSync(const GSVSyncRegs &regs)
{
    ++m_vsyncs; // every field queued, counted as FieldQueued counted it
    if (!EnsureOpen())
        return;
    // The image this field shows: DISPFB of each enabled circuit.
    uint64_t shownKey = 0u;
    {
        const uint64_t pmode = regs.regset1[0];
        if (pmode & 1u)
            shownKey ^= (regs.regset1[7] + 1u) * 0x9E3779B97F4A7C15ull; // DISPFB1
        if (pmode & 2u)
            shownKey ^= (regs.regset1[9] + 1u) * 0xC2B2AE3D27D4EB4Full; // DISPFB2
    }
    // An aspect asked for from the next new image: from this field when it was queued after the request
    // and shows a new image (or is the 8th queued since), before PCSX2 presents it.
    if (const uint64_t pending = g_pendingAspect.load(std::memory_order_acquire); pending != 0u)
    {
        const uint64_t after = pending >> 2;
        if (m_vsyncs > after && (shownKey != m_shownKey || m_vsyncs >= after + kAspectLatestFields))
        {
            uint64_t expected = pending;
            if (g_pendingAspect.compare_exchange_strong(expected, 0u, std::memory_order_acq_rel) && g_setAspect)
            {
                const uint32_t aspect = static_cast<uint32_t>((pending & 3u) - 1u);
                g_setAspect(aspect);
                std::fprintf(stderr, "[gs] aspect %s from field %llu (queued %llu, asked for after %llu: %s)\n",
                             aspect == 2u ? "stretch" : aspect == 1u ? "16:9" : "4:3", static_cast<unsigned long long>(m_fields + 1u),
                             static_cast<unsigned long long>(m_vsyncs), static_cast<unsigned long long>(after),
                             shownKey != m_shownKey ? "the first new image since" : "no new image in 8 fields");
            }
        }
    }
    const uint32_t width = g_clientWidth.load(std::memory_order_relaxed);
    const uint32_t height = g_clientHeight.load(std::memory_order_relaxed);
    if (width != m_width || height != m_height)
    {
        m_width = width;
        m_height = height;
        g_api->resize(width, height);
    }
    const auto presentStart = std::chrono::steady_clock::now();
    if (g_setFmv)
    {
        static FmvState fmv;
        const bool wasActive = fmv.active;
        if (updateFmvState(fmv, presentStart) != wasActive)
        {
            g_setFmv(fmv.active ? 1u : 0u);
            static const bool pausesDumps =
                envInt("PS2X_PCSX2_DUMP_TEXTURES", 0) != 0 && envInt("PS2X_PCSX2_DUMP_FMV", 0) == 0;
            if (pausesDumps)
                std::fprintf(stderr, "[gs] movie %s: texture dumps %s\n", fmv.active ? "started" : "ended",
                             fmv.active ? "paused" : "resumed");
        }
    }
    g_api->vsync(reinterpret_cast<const Pcsx2GsPrivRegs *>(&regs));
    WriteFrameTime(presentStart);
    g_presents.fetch_add(1u, std::memory_order_relaxed);
    if (GifDump &dump = gifDump(); !dump.done)
    {
        if (dump.active)
        {
            const uint64_t field = m_fields;
            gifDumpRecord('V', &regs, sizeof(regs), &field, sizeof(field));
            if (dump.fields-- <= 1u)
            {
                dump.active = false;
                dump.done = true;
                std::fclose(dump.file);
                std::fprintf(stderr, "[gs] PS2X_GIF_DUMP written\n");
            }
        }
        else if (std::chrono::duration<double>(presentStart - g_processStart).count() >= dump.startSeconds)
        {
            std::vector<uint8_t> vram;
            SnapshotVram(vram);
            gifDumpRecord('M', vram.data(), static_cast<uint32_t>(vram.size()));
            dump.active = true;
        }
    }
    // PS2X_PCSX2_SNAPSHOT_DIR=<folder>: the GS image every PS2X_PCSX2_SNAPSHOT_EVERY fields (300) as field-<n>.bmp.
    static const char *snapshotDir = std::getenv("PS2X_PCSX2_SNAPSHOT_DIR");
    static const int snapshotEvery = std::max(1, envInt("PS2X_PCSX2_SNAPSHOT_EVERY", 300));
    ++m_fields;
    if (m_fields == 60u || m_fields % 3600u == 0u)
        std::fprintf(stderr, "[gs] PCSX2 GS: %llu fields, %.1f MB of GIF data\n", static_cast<unsigned long long>(m_fields),
                     static_cast<double>(m_gifBytes) / (1024.0 * 1024.0));
    // New images (ReUnite): a field shows a new image when the game moved DISPFB of an
    // enabled circuit since the previous field; a game that rewrites DISPFB with the same buffer every vblank counts
    // none. The count feeds the F3 counter's "Game" when the port reports no game frames, and PS2X_GS_FLIP_STATS=1
    // prints fields and new images per second every 2 s: the game's real frame rate against the emulated vblank rate.
    if (shownKey != m_shownKey)
    {
        m_shownKey = shownKey;
        ++m_newImages;
        g_newImages.fetch_add(1u, std::memory_order_relaxed);
    }
    static const bool flipStats = envInt("PS2X_GS_FLIP_STATS", 0) != 0;
    if (flipStats)
    {
        ++m_statFields;
        if (m_statStart == std::chrono::steady_clock::time_point{})
            m_statStart = presentStart;
        const double window = std::chrono::duration<double>(presentStart - m_statStart).count();
        if (window >= 2.0)
        {
            std::fprintf(stderr, "[gs] %.1f fields/s, %.1f new images/s\n", static_cast<double>(m_statFields) / window,
                         static_cast<double>(m_newImages) / window);
            m_statFields = m_newImages = 0u;
            m_statStart = presentStart;
        }
    }
    if (snapshotDir && *snapshotDir && m_fields % static_cast<uint64_t>(snapshotEvery) == 0u)
    {
        const std::string path = (std::filesystem::path(snapshotDir) / ("field-" + std::to_string(m_fields) + ".bmp")).string();
        g_api->snapshot(path.c_str());
    }
}

namespace
{
    uint32_t aspectCode(ps2x::gs::Aspect aspect)
    {
        return aspect == ps2x::gs::Aspect::Stretch ? 2u : aspect == ps2x::gs::Aspect::R16_9 ? 1u : 0u;
    }
}

void ps2x::gs::setAspect(Aspect aspect)
{
    g_pendingAspect.store(0u, std::memory_order_release);
    if (g_setAspect)
        g_setAspect(aspectCode(aspect));
}

// ReUnite: applied by GSPcsx2Backend::VSync on the GS thread.
void ps2x::gs::setAspectAtNextImage(Aspect aspect)
{
    const uint64_t queued = g_fieldsQueued.load(std::memory_order_acquire);
    g_pendingAspect.store((queued << 2) | (aspectCode(aspect) + 1u), std::memory_order_release);
}

void GSPcsx2Backend::FieldQueued()
{
    g_fieldsQueued.fetch_add(1u, std::memory_order_acq_rel);
}

uint64_t GSPcsx2Backend::FieldsQueued()
{
    return g_fieldsQueued.load(std::memory_order_acquire);
}

// ReUnite: kept until the GS thread opens PCSX2's GS (EnsureOpen hands them over).
static_assert(ps2x::gs::kGeneratedPackBase == PCSX2GS_GENERATED_PACK_BASE && ps2x::gs::kGeneratedLinear == PCSX2GS_GENERATED_LINEAR,
              "the drawing flags are the library's");
bool ps2x::gs::addGeneratedTexture(const std::string &name, const std::vector<GeneratedRect> &rects, uint32_t variants,
                                   DrawGeneratedRect draw, void *user)
{
    if (!GSPcsx2Backend::Requested() || !g_addGenerated || !g_generatedLive || !g_setGeneratedVariant || rects.empty() || !draw)
        return false;
    std::lock_guard<std::mutex> lock(g_generatedMutex);
    if (g_generatedHandedOver)
        return false;
    GeneratedTexture texture;
    texture.name = name;
    for (const GeneratedRect &rect : rects)
        texture.rects.push_back({rect.x, rect.y, rect.width, rect.height});
    texture.variants = std::max(1u, variants);
    texture.draw = draw;
    texture.user = user;
    g_generated.push_back(std::move(texture));
    return true;
}

void ps2x::gs::setGeneratedVariant(const std::string &name, uint32_t variant)
{
    std::lock_guard<std::mutex> lock(g_generatedMutex);
    for (GeneratedTexture &texture : g_generated)
        if (texture.name == name)
            texture.variant = variant;
    if (g_generatedHandedOver && g_setGeneratedVariant)
        g_setGeneratedVariant(name.c_str(), variant);
}

bool ps2x::gs::generatedTextureLive(const std::string &name)
{
    return g_generatedLive && g_generatedLive(name.c_str()) != 0;
}

int ps2x::gs::generatedVariantInUse(const std::string &name)
{
    return g_generatedVariantInUse ? g_generatedVariantInUse(name.c_str()) : -1;
}

#else // no pcsx2gs_api.h: the built-in GS only

void ps2x::gs::setAspect(Aspect) {}
void ps2x::gs::setAspectAtNextImage(Aspect) {}
void GSPcsx2Backend::FieldQueued() {}
uint64_t GSPcsx2Backend::FieldsQueued() { return 0u; }
bool ps2x::gs::addGeneratedTexture(const std::string &, const std::vector<GeneratedRect> &, uint32_t, DrawGeneratedRect, void *) { return false; }
void ps2x::gs::setGeneratedVariant(const std::string &, uint32_t) {}
bool ps2x::gs::generatedTextureLive(const std::string &) { return false; }
int ps2x::gs::generatedVariantInUse(const std::string &) { return -1; }

bool GSPcsx2Backend::Requested() { return false; }
void GSPcsx2Backend::AttachHostWindow(void *) {}
void GSPcsx2Backend::HostTick() {}
bool GSPcsx2Backend::Active() { return false; }
void GSPcsx2Backend::SetOsd(const char *, uint32_t, float, const char *) {}
void GSPcsx2Backend::SetMenu(void *, void *) {}
void GSPcsx2Backend::SetMenuInput(const void *) {}
void GSPcsx2Backend::SetHostUiVisible(bool) {}
bool GSPcsx2Backend::HostUiVisible() { return false; }
uint64_t GSPcsx2Backend::Presents() { return 0u; }
uint64_t GSPcsx2Backend::NewImages() { return 0u; }
bool GSPcsx2Backend::WindowToDisplay(float, float, float &, float &) { return false; }
bool GSPcsx2Backend::DisplaySize(uint32_t &, uint32_t &) { return false; }
GSPcsx2Backend::GSPcsx2Backend() = default;
GSPcsx2Backend::~GSPcsx2Backend() = default;
bool GSPcsx2Backend::EnsureOpen() { return false; }
void GSPcsx2Backend::Initialize(uint8_t *, uint32_t) {}
void GSPcsx2Backend::Reset() {}
void GSPcsx2Backend::GsReset() {}
void GSPcsx2Backend::BeginTransfer(const GSTransferCommand &) {}
uint32_t GSPcsx2Backend::ConsumeLocalToHostBytes(uint8_t *, uint32_t) { return 0u; }
void GSPcsx2Backend::SnapshotVram(std::vector<uint8_t> &out) const { out.clear(); }
bool GSPcsx2Backend::ReadTransfer(const GSTransferCommand &, std::vector<uint8_t> &) { return false; }
GSTransferSnapshot GSPcsx2Backend::GetTransferSnapshot() const { return {}; }
void GSPcsx2Backend::RawGif(const uint8_t *, uint32_t) {}
void GSPcsx2Backend::VSync(const GSVSyncRegs &) {}
void GSPcsx2Backend::WriteFrameTime(std::chrono::steady_clock::time_point) {}

#endif
