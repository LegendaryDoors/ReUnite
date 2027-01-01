// ReUnite, GPL-3.0. See game_program.h. The generic parts (CPU check, executable folder, Linux thread stack, EE FPU
// mode, debug-panel wiring) follow urban-reign-recomp's src/main.cpp (GPL-3.0; see CREDITS.md).
#include "game_program.h"

#include "button_glyphs.h"
#include "crash_dump.h"
#include "data_dir.h"
#include "menu_mouse.h"
#include "native_profile.h"
#include "settings.h"
#include "watchpoint.h"

#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_async_vif.h"
#include "runtime/ps2_display_options.h"
#include "runtime/ps2_input_device.h"
#include "runtime/ps2_input_options.h"
#include "runtime/ps2_keyboard.h"
#include "runtime/ps2_pad_fifo.h"
#include "runtime/ps2_pnach.h"
#include "runtime/ps2_save_state.h"
#include "runtime/gs/gs_gpu_backend.h"
#include "runtime/gs/gs_threaded_backend.h"
#if defined(PS2X_ENABLE_DEBUG_UI)
#include "ps2_debug_panel.h"
#endif

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <xmmintrin.h>
#include <pmmintrin.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>
#else
#include <pthread.h>
#endif

namespace reunite
{
    namespace
    {
        // The game's default keyboard and mouse for the runtime's input (ps2_host_input::setDefaultHostBindings): the
        // [Pad1] rows grouped by key, the layers' rows by layer, each in the order the rows give.
        void setDefaultBindings(std::span<const DefaultBinding> rows)
        {
            std::vector<ps2_host_input::DefaultHostBinding> keys;
            std::vector<ps2_host_input::PadLayerSettings> layers;
            for (const DefaultBinding &row : rows)
            {
                if (!row.layer || !*row.layer)
                {
                    auto key = std::find_if(keys.begin(), keys.end(), [&](const auto &k) { return k.key == row.key; });
                    if (key == keys.end())
                        key = keys.insert(keys.end(), {row.key, {}});
                    key->bindings.emplace_back(row.binding);
                    continue;
                }
                auto layer = std::find_if(layers.begin(), layers.end(), [&](const auto &l) { return l.name == row.layer; });
                if (layer == layers.end())
                    layer = layers.insert(layers.end(), {row.layer, {}});
                layer->settings.emplace_back(row.key, row.binding);
            }
            ps2_host_input::setDefaultHostBindings(std::move(keys), std::move(layers));
        }

        // The pad FIFO's guest address specs, "<hex addr>[:<hex off>...]": each ":off" follows the pointer stored at
        // the current address and adds off ("4854d4:c:9c" is *(*(0x4854d4) + 0xC) + 0x9C). The pointers read are
        // appended to `chain` as " [addr]=value". Throws what PS2Memory::read32 throws for an address outside guest
        // memory.
        uint32_t resolveGuestAddress(PS2Memory &memory, const char *spec, std::string &chain)
        {
            char *cursor = nullptr;
            uint32_t address = static_cast<uint32_t>(std::strtoul(spec, &cursor, 16));
            while (*cursor == ':')
            {
                const uint32_t offset = static_cast<uint32_t>(std::strtoul(cursor + 1, &cursor, 16));
                const uint32_t pointer = memory.read32(address);
                char text[48];
                std::snprintf(text, sizeof(text), " [%08x]=%08x", address, pointer);
                chain += text;
                address = pointer + offset;
            }
            return address;
        }

        // "!poke" writes (below) wait for the next vblank and are made there, on the EE thread.
        std::mutex g_pokeMutex;
        std::vector<std::pair<std::string, uint32_t>> g_pendingPokes;

        // The game's own pad-FIFO commands (GameProgram::fifoCommand), for the handler below.
        bool (*g_gameFifoCommand)(std::string_view) = nullptr;

        // The runtime and the generated code use SSE4.1. Checked before any of that code runs, so an old CPU gets a
        // message instead of an illegal-instruction crash.
        bool checkCpu()
        {
#if defined(_WIN32)
            int regs[4] = {};
            __cpuid(regs, 1);
            const bool sse41 = (regs[2] & (1 << 19)) != 0;
#else
            __builtin_cpu_init();
            const bool sse41 = __builtin_cpu_supports("sse4.1");
#endif
            if (sse41)
                return true;
            std::fprintf(stderr, "This processor does not support SSE4.1, which ReUnite needs.\n");
#if defined(_WIN32)
            MessageBoxW(nullptr, L"This processor does not support SSE4.1, which ReUnite needs.", L"ReUnite", MB_OK | MB_ICONERROR);
#endif
            return false;
        }

#if !defined(_WIN32)
        // Windows links the exe with /STACK:16777216, which is also the default for every thread it creates: deep
        // guest call chains run on the host stack. glibc's default comes from RLIMIT_STACK (usually 8 MB), so set
        // 16 MB here.
        void setDefaultThreadStack()
        {
            pthread_attr_t attributes;
            if (pthread_attr_init(&attributes) != 0)
                return;
            if (pthread_attr_setstacksize(&attributes, 16u * 1024u * 1024u) != 0 || pthread_setattr_default_np(&attributes) != 0)
                std::fprintf(stderr, "[boot] could not set the 16 MB default thread stack\n");
            pthread_attr_destroy(&attributes);
        }
#endif

        void setDefaultEnv(const char *name, const std::string &value)
        {
            const char *current = std::getenv(name);
            if (current && *current)
                return; // a value already in the environment wins
#if defined(_WIN32)
            _putenv_s(name, value.c_str());
#else
            setenv(name, value.c_str(), 0);
#endif
        }

        // The EE FPU truncates (PCSX2's default EE rounding mode is also Chop) and flushes denormals.
        void applyEeFloatingPointMode()
        {
            _MM_SET_ROUNDING_MODE(_MM_ROUND_TOWARD_ZERO);
            _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
            _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
        }

        // The cheat files in use (config.ini [Runtime] PS2X_PNACH, or that variable set outside): names without a folder lie in
        // the data folder, next to config.ini, which is read again each time (ps2x::pnach::watch).
        std::vector<std::string> cheatFiles(const std::filesystem::path &dataDir)
        {
            constexpr const char *kVariable = "PS2X_PNACH";
            std::string value;
            if (settings::overriddenByEnvironment(kVariable))
            {
                const char *set = std::getenv(kVariable);
                value = set ? set : "";
            }
            else if (std::ifstream file(dataDir / "config.ini", std::ios::binary); file)
            {
                const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
                for (const auto &[variable, given] : settings::configVariables(text))
                    if (variable == kVariable && value.empty())
                        value = given;
            }
            std::vector<std::string> files = ps2x::pnach::filesOf(value);
            for (std::string &name : files)
                if (const std::filesystem::path path(name); path.is_relative())
                    name = (dataDir / path).string();
            return files;
        }

        // The guest's entry function, wrapped so the EE FPU mode is set on the thread that runs the game.
        PS2Runtime::RecompiledFunction g_guestEntry = nullptr;

        void guestEntryWithEeFpuMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            applyEeFloatingPointMode();
            g_guestEntry(rdram, ctx, runtime);
        }

        // The window's start options, before it opens (ps2_host_display::openWindow: the launcher's, else the
        // runtime's): config.ini [Video] StartMaximized / StartFullscreen; scripted runs (REUNITE_START_MINIMIZED)
        // minimized, never taking the focus. The launcher's tests always start minimized, without fullscreen (raylib's
        // borderless switch focuses the window).
        void applyWindowStartOptions(bool launcherTest)
        {
            const char *maximized = std::getenv("REUNITE_START_MAXIMIZED");
            ps2_host_display::setStartMaximized(!launcherTest && maximized && *maximized == '1');
            const char *fullscreen = std::getenv("REUNITE_START_FULLSCREEN");
            ps2_host_display::setStartFullscreen(!launcherTest && fullscreen && *fullscreen == '1');
            const char *minimized = std::getenv("REUNITE_START_MINIMIZED");
            ps2_host_display::setStartMinimized(launcherTest || (minimized && *minimized == '1'));
        }

        void printUsage(const GameProgram &game)
        {
            std::printf("Usage: %s [--iso] <your %s disc image>\n"
                        "  The image can also come from REUNITE_ISO, or be any .iso in a game folder next to the program.\n"
                        "  REUNITE_MISSING_FUNCTION=continue keeps running past a call to code that wasn't recompiled.\n"
                        "  REUNITE_HLE_LOG=1 logs every SDK call the runtime serves; REUNITE_HLE_SKIP=name,name leaves those recompiled.\n",
                        game.folder, game.discTitle);
        }

        // The pad FIFO's commands (PS2X_PAD_FIFO): "!profile <seconds> [<ms>]" starts a profile when the
        // driver sees the level on screen, so the window lands on gameplay rather than on a guessed time.
        // "!peek <hex addr>[:<hex off>...] [<bytes>]" prints guest RAM to stderr as 32-bit words; each ":off" follows the
        // pointer stored at the current address and adds off (e.g. "!peek 4854d4:4 64" dumps 64 bytes at *(0x4854d4)+4).
        // The game's own commands come first (GameProgram::fifoCommand).
        bool fifoCommand(std::string_view command, void *user, std::atomic<int> &pendingSignal)
        {
            auto &rt = *static_cast<PS2Runtime *>(user);
            if (g_gameFifoCommand && g_gameFifoCommand(command))
                return true;
            // "!mouse <x> <y> [click|down|up]": the menus' mouse hook sees the mouse moved to (x, y) on the picture (0..1)
            // and, with "click", a left click there, with "down" the left button pressed and held (the moves after it
            // drag), with "up" let go (src/menu_mouse.h), for scripted tests of a minimized window.
            if (command.starts_with("!mouse"))
            {
                float x = -1.0f, y = -1.0f;
                char word[16] = "";
                if (std::sscanf(std::string(command.substr(6)).c_str(), "%f %f %15s", &x, &y, word) >= 2)
                {
                    using menu_mouse::SimulatedButton;
                    const std::string_view button(word);
                    menu_mouse::simulate(x, y,
                                         button == "click" ? SimulatedButton::Click
                                         : button == "down" ? SimulatedButton::Down
                                         : button == "up"   ? SimulatedButton::Up
                                                            : SimulatedButton::None);
                }
                return true;
            }
            // "!type <text>" types into the port's text input, "!key <name>" presses one of its keys (backquote, escape,
            // backspace, tab, enter, up, down, f10; runtime/ps2_keyboard.h).
            if (command.starts_with("!type "))
            {
                for (const char c : command.substr(6))
                    ps2x::keyboard::push(ps2x::keyboard::Key::Character, c);
                return true;
            }
            if (command.starts_with("!key "))
            {
                using ps2x::keyboard::Key;
                static constexpr std::pair<std::string_view, Key> kKeys[] = {
                    {"backquote", Key::Backquote}, {"escape", Key::Escape}, {"backspace", Key::Backspace}, {"tab", Key::Tab},
                    {"enter", Key::Enter}, {"up", Key::Up}, {"down", Key::Down}};
                if (command.substr(5) == "f10")
                    ps2x::keyboard::pressPortKey();
                for (const auto &[name, key] : kKeys)
                    if (command.substr(5) == name)
                        ps2x::keyboard::push(key);
                return true;
            }
            if (command.starts_with("!profile"))
            {
                double seconds = 30.0, intervalMs = 1.0;
                std::sscanf(std::string(command.substr(8)).c_str(), "%lf %lf", &seconds, &intervalMs);
                nativeprofile::startNow(seconds, intervalMs);
                return true;
            }
            // "!dump <file>" writes the whole EE RAM (32 MB) followed by the 16 KB scratchpad to the file, for offline
            // analysis (the scratchpad is the game's 0x70000000).
            if (command.starts_with("!dump"))
            {
                std::string path(command.substr(5));
                while (!path.empty() && path.front() == ' ')
                    path.erase(path.begin());
                if (path.empty())
                    return true;
                if (std::FILE *file = std::fopen(path.c_str(), "wb"))
                {
                    size_t written = std::fwrite(rt.memory().getRDRAM(), 1, PS2_RAM_SIZE, file);
                    if (const uint8_t *scratchpad = ps2GetScratchpadHostPtr())
                        written += std::fwrite(scratchpad, 1, 16u * 1024u, file);
                    std::fclose(file);
                    std::fprintf(stderr, "[dump] %zu bytes of EE RAM and scratchpad to %s\n", written, path.c_str());
                }
                else
                    std::fprintf(stderr, "[dump] cannot open %s\n", path.c_str());
                return true;
            }
            // "!crash": a deliberate access violation on a thread of its own, to check REUNITE_CRASH_DUMP's dump
            // (src/crash_dump.h). The program ends.
            if (command == "!crash")
            {
                std::fprintf(stderr, "[crash] !crash: an access violation on purpose\n");
                crashdump::crashForTest();
                return true;
            }
            // "!watch <hex addr> [<bytes> [<hits>]]": hardware write watchpoint on guest RAM (src/watchpoint.h).
            if (command.starts_with("!watch"))
            {
                unsigned address = 0, bytes = 4, hits = 8;
                if (std::sscanf(std::string(command.substr(6)).c_str(), "%x %u %u", &address, &bytes, &hits) >= 1)
                    watch::set(address, bytes, hits, rt.memory().getRDRAM());
                return true;
            }
            // "!vpad <slot> <input> down|up": presses or releases an input of a virtual controller that
            // PS2X_SDL_VIRTUAL_PADS attached (runtime/ps2_input_device.h), so the controller-type detection is tested
            // through SDL as with a real pad. Hold a press over a few lines' time (the window thread samples it).
            if (command.starts_with("!vpad"))
            {
                int slot = -1;
                char input[32] = {}, state[8] = {};
                if (std::sscanf(std::string(command.substr(5)).c_str(), "%d %31s %7s", &slot, input, state) != 3 ||
                    !ps2x::input::setVirtualPadInput(slot, input, std::string_view(state) == "down"))
                    std::fprintf(stderr, "[input] !vpad <slot> <input> down|up: no virtual pad or input like that\n");
                return true;
            }
            // "!prompts auto|keyboard|controller|playstation|xbox|nintendo|gamecube": the button symbols' setting
            // (REUNITE_BUTTON_PROMPTS) from now on, for scripted tests of a live switch without a controller
            // (src/button_glyphs.h).
            if (command.starts_with("!prompts"))
            {
                if (!prompts::setSetting(std::string(command.substr(8))))
                    std::fprintf(stderr, "[prompts] !prompts takes auto, keyboard, controller, playstation, xbox, nintendo or gamecube\n");
                return true;
            }
            // "!signal <id>": a debugging aid that signals an EE semaphore (at the next vblank, see runGameProgram), e.g.
            // to wake a thread that a lost wakeup left waiting in a state saved at that moment.
            if (command.starts_with("!signal"))
            {
                int id = -1;
                if (std::sscanf(std::string(command.substr(7)).c_str(), "%d", &id) == 1 && id >= 0)
                    pendingSignal.store(id, std::memory_order_release);
                return true;
            }
            // "!threads": the EE kernel's threads (status, what they wait on, pc/ra), semaphores and event flags, as the
            // F1 debugger's Threads tab shows them (that panel cannot open while PCSX2's GS presents).
            if (command == "!threads")
            {
                static constexpr const char *kStatus[] = {"running", "ready", "waiting", "waiting+suspended", "suspended", "dormant"};
                static constexpr const char *kWait[] = {"-", "sleep", "semaphore", "event flag", "vsync", "external", "mpeg"};
                const EeKernelSnapshot snapshot = rt.eeScheduler().snapshot();
                std::fprintf(stderr, "[threads] running %d, %zu threads\n", snapshot.runningThreadId, snapshot.threads.size());
                for (const EeThreadSnapshot &thread : snapshot.threads)
                {
                    const auto status = static_cast<size_t>(thread.status);
                    const auto wait = static_cast<size_t>(thread.waitReason);
                    std::fprintf(stderr, "[threads]   #%d prio %d %s wait %s %d  pc %08x ra %08x sp %08x entry %08x wakeups %u\n",
                                 thread.id, thread.currentPriority, status < std::size(kStatus) ? kStatus[status] : "?",
                                 wait < std::size(kWait) ? kWait[wait] : "?", thread.waitId, thread.pc, thread.ra, thread.sp,
                                 thread.entry, thread.wakeupCount);
                }
                for (const EeSemaphoreSnapshot &sema : snapshot.semaphores)
                    if (sema.waiters != 0u)
                        std::fprintf(stderr, "[threads]   semaphore %d: count %d/%d, %u waiting\n", sema.id, sema.count, sema.maxCount, sema.waiters);
                for (const EeEventFlagSnapshot &flag : snapshot.eventFlags)
                    if (flag.waiters != 0u)
                        std::fprintf(stderr, "[threads]   event flag %d: bits %08x, %u waiting\n", flag.id, flag.bits, flag.waiters);
                return true;
            }
            // "!poke <hex addr>[:<hex off>...] <hex word>": writes a 32-bit word of guest RAM at the next vblank (the
            // spec as "!peek"'s), a debugging aid that puts the game in a state a test needs (e.g. a level's end).
            if (command.starts_with("!poke"))
            {
                char spec[128] = "";
                unsigned value = 0u;
                if (std::sscanf(std::string(command.substr(5)).c_str(), "%127s %x", spec, &value) != 2)
                {
                    std::fprintf(stderr, "[poke] !poke <hex addr>[:<hex off>...] <hex word>\n");
                    return true;
                }
                std::lock_guard<std::mutex> lock(g_pokeMutex);
                g_pendingPokes.emplace_back(spec, value);
                return true;
            }
            if (command.starts_with("!peek"))
            {
                char spec[128] = "";
                unsigned bytes = 64u;
                if (std::sscanf(std::string(command.substr(5)).c_str(), "%127s %u", spec, &bytes) < 1)
                    return true;
                std::string chain;
                try
                {
                    const uint32_t address = resolveGuestAddress(rt.memory(), spec, chain);
                    std::fprintf(stderr, "[peek]%s %08x:", chain.c_str(), address);
                    bytes = std::min(bytes, 1024u) & ~3u;
                    for (uint32_t i = 0; i < bytes; i += 4u)
                        std::fprintf(stderr, "%s%08x", (i % 32u == 0u) ? "\n[peek]   " : " ", rt.memory().read32(address + i));
                    std::fprintf(stderr, "\n");
                }
                catch (const std::exception &e)
                {
                    std::fprintf(stderr, "[peek] %s:%s unreadable (%s)\n", spec, chain.c_str(), e.what());
                }
                return true;
            }
            return false;
        }
    }

    int runGameProgram(const GameProgram &game, int argc, char *argv[])
    {
        if (!checkCpu())
            return 4;
#if !defined(_WIN32)
        setDefaultThreadStack();
#endif

        std::filesystem::path iso;
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view arg = argv[i];
            if ((arg == "--iso" || arg == "-iso") && i + 1 < argc)
                iso = argv[++i];
            else if (arg == "--help" || arg == "-h")
            {
                printUsage(game);
                return 0;
            }
            else if (iso.empty() && !arg.empty() && arg[0] != '-')
                iso = std::string(arg);
        }
        const std::filesystem::path exeDir = executableDirectory();
        // The player's files (src/data_dir.h): <install>\<game>\ when the install folder can be written, else
        // %LOCALAPPDATA%\ReUnite\<game>\ (REUNITE_DATA_DIR overrides). PCSX2's GS keeps its shader cache and texture
        // dumps there too (PS2X_DATA_DIR); a data folder away from the install gets the shader cache the release ships
        // for the game (<install>\<game>\shadercache_pcsx2) where it has none.
        const std::filesystem::path dataDir = gameDataDirectory(exeDir, game.folder);
        logToFileWhenDetached(dataDir / "last_run.log");
        // REUNITE_CRASH_DUMP=1|full: a crash writes a minidump into <data folder>\crashes (src/crash_dump.h).
        crashdump::installFromEnvironment(dataDir / "crashes", game.folder);
        setDefaultEnv("PS2X_DATA_DIR", dataDir.string());
        if (const std::filesystem::path shipped = exeDir / game.folder; dataDir != shipped)
            copyMissingFiles(shipped / "shadercache_pcsx2", dataDir / "shadercache_pcsx2");
        // config.ini (src/settings.h): its settings become environment variables unless already set. The files name the
        // game and, in controls.ini, its controls and default keys.
        settings::setGame({game.title, game.disc.serial, game.controlsHelp ? game.controlsHelp : "", game.gameplaySettings,
                           game.halfPixelOffsetSetting, game.autoFlush, game.gameCubeButtons});
        setDefaultBindings(game.defaultBindings);
        settings::load(dataDir / "config.ini");
        // controls.ini: the controllers in PCSX2's format, read by the runtime's input as PS2X_PAD* variables.
        settings::loadControls(dataDir / "controls.ini");
        if (iso.empty())
        {
            if (const char *env = std::getenv("REUNITE_ISO"); env && *env)
                iso = env;
        }
        if (iso.empty())
            iso = findDiscImage(game.disc, {exeDir / "game", std::filesystem::current_path() / "game"});

        // The game's launcher in its window, unless [Game] SkipLauncher=1 or a scripted run: its first-run page when
        // there is no usable disc image, then PLAY. It applies and saves its settings (the environment the runtime
        // reads), and hands back the disc image (a path, not an environment variable: any characters).
        const bool launcherShown = game.launcher && game.launcher->shouldShow();
        const bool launcherTest = launcherShown && game.launcher->testMode();
        if (launcherShown)
        {
            applyWindowStartOptions(launcherTest);
            ps2_host_display::openWindow(game.windowTitle);
            if (!game.launcher->run(dataDir, iso))
            {
                std::fflush(stdout);
                std::_Exit(0);
            }
        }
        if (iso.empty())
        {
            std::fprintf(stderr, "[boot] no disc image found. Pass your own %s disc image.\n", game.disc.serial);
            printUsage(game);
            return 2;
        }

        // Everything the game writes lives in its data folder.
        const std::filesystem::path cacheDir = dataDir / "game_data";
        std::fprintf(stderr, "[boot] disc image: %s\n", iso.string().c_str());
        const DiscCheck disc = checkDiscAndExtractElf(game.disc, iso, cacheDir);
        if (!disc.ok)
        {
            std::fprintf(stderr, "[boot] %s\n", disc.error.c_str());
#if defined(_WIN32)
            // The launcher's window is open: say it there rather than closing without a word.
            if (launcherShown && !launcherTest)
            {
                const std::string text = "This disc image can't be played: " + disc.error;
                std::wstring wide(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0)), L'\0');
                MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
                MessageBoxW(nullptr, wide.c_str(), L"ReUnite", MB_OK | MB_ICONERROR);
            }
#endif
            return 3;
        }

        PS2Runtime::IoPaths paths;
        paths.elfPath = disc.bootElfPath;
        paths.elfDirectory = cacheDir;
        paths.hostRoot = cacheDir;
        paths.cdRoot = cacheDir;
        paths.cdImage = std::filesystem::absolute(iso); // sector reads, including a nested DATA.ISO, come from the image
        paths.mcRoot = dataDir / "memcards" / "mc0";
        std::error_code error;
        std::filesystem::create_directories(paths.mcRoot, error);
        // Quick save state (F5 / F9, the pad FIFO's !save / !load) next to the other game files.
        ps2x::savestate::setQuickSlotPath(cacheDir / "states" / "quick.state");

        // Runtime defaults shared by the games: renderer architecture and the runtime's own choices; each says why. The
        // game's own come after (GameProgram::envDefaults).
        // - GS on its own thread, drawn on the GPU, presented asynchronously: renderer architecture, not game behaviour.
        GSThreadedBackend::SetEnabledByDefault(true);
        GSThreadedBackend::SetGpuByDefault(true);
        GSGpuBackend::SetAsyncPresentDefault(true);
        // - Emulated time never runs ahead of real time, so the game runs at its real speed.
        EeScheduler::setHostPacingDefault(true);
        // - VIF1/VU1 and the GIF on their own threads (MTVU), as urban-reign-recomp runs: with its scheduler fixes,
        //   Nicktoons Unite! shows one frame per vblank at 60 and 120 Hz and ~140 at 240,
        //   where the single game thread tops out at ~134. PS2X_MTVU=0 (config.ini [Runtime]) keeps everything on the
        //   game thread.
        ps2x::asyncvif::setDefaultEnabled(true);
        // - The shader cache of PCSX2's GS lives with the rest of the game's files.
        setDefaultEnv("PS2X_GS_SHADER_CACHE_DIR", (cacheDir / "gs_shaders").string());
        // - The game for PCSX2's GS: its identity (per-game folders such as textures/<serial>) and its gsHWFixes.
        setDefaultEnv("PS2X_GAME_SERIAL", game.disc.serial);
        setDefaultEnv("PS2X_GAME_TITLE", game.title);
        const int autoFlush = [&game] {
            const char *value = std::getenv("PS2X_PCSX2_AUTOFLUSH");
            const int parsed = value && *value ? std::atoi(value) : game.autoFlush;
            return std::clamp(parsed, 0, 2);
        }();
        std::string hwFixes = "autoFlush=" + std::to_string(autoFlush);
        if (game.hwFixes && *game.hwFixes)
            hwFixes += std::string(";") + game.hwFixes;
        setDefaultEnv("PS2X_PCSX2_HW_FIXES", hwFixes);
        for (const EnvDefault &setting : game.envDefaults)
            setDefaultEnv(setting.name, setting.value);
        try
        {
            PS2Runtime runtime;
#if defined(PS2X_ENABLE_DEBUG_UI)
            // The runtime debugger (threads, kernel, IOP/SIF, RPC, GS, DMA, memory): F1 toggles it.
            static PS2DebugPanel debugPanel;
            runtime.setDebugUiCallbacks(
                [](PS2Runtime &, void *userData) { static_cast<PS2DebugPanel *>(userData)->initialize(); },
                [](PS2Runtime &rt, void *userData) { static_cast<PS2DebugPanel *>(userData)->draw(rt); },
                [](PS2Runtime &, void *userData) { static_cast<PS2DebugPanel *>(userData)->shutdown(); },
                &debugPanel);
#endif
            // The window the launcher opened is kept as it is; without the launcher it opens here.
            applyWindowStartOptions(launcherTest);
            if (!runtime.initialize(game.windowTitle))
            {
                std::fprintf(stderr, "[boot] runtime initialization failed\n");
                return 1;
            }
            if (!runtime.loadELF(disc.bootElfPath.string()))
            {
                std::fprintf(stderr, "[boot] failed to load %s\n", disc.bootElfPath.string().c_str());
                return 1;
            }
            PS2Runtime::setIoPaths(paths);
            // The game's own hooks (frame rate, widescreen, menus by mouse...).
            if (game.installGameLayer)
                game.installGameLayer(runtime);
            // The pad FIFO's "!signal <id>" (below) signals the EE semaphore at the next vblank, on the EE thread, as an
            // interrupt handler's iSignalSema would.
            static std::atomic<int> pendingSignal{-1};
            ps2x::pnach::addFrameHook([&runtime]()
                                      {
                                          const int id = pendingSignal.exchange(-1, std::memory_order_acq_rel);
                                          if (id >= 0)
                                              std::fprintf(stderr, "[signal] semaphore %d: %d\n", id,
                                                           runtime.eeScheduler().signalSemaphore(id, true));
                                      });
            // The pad FIFO's "!poke <spec> <hex word>" (below), made at the next vblank on the EE thread, the pointers of
            // the spec followed then.
            ps2x::pnach::addFrameHook([&runtime]()
                                      {
                                          std::vector<std::pair<std::string, uint32_t>> pokes;
                                          {
                                              std::lock_guard<std::mutex> lock(g_pokeMutex);
                                              pokes.swap(g_pendingPokes);
                                          }
                                          for (const auto &[spec, value] : pokes)
                                          {
                                              std::string chain;
                                              try
                                              {
                                                  const uint32_t address = resolveGuestAddress(runtime.memory(), spec.c_str(), chain);
                                                  const uint32_t old = runtime.memory().read32(address);
                                                  runtime.memory().write32(address, value);
                                                  std::fprintf(stderr, "[poke]%s %08x: %08x -> %08x\n", chain.c_str(), address, old, value);
                                              }
                                              catch (const std::exception &e)
                                              {
                                                  std::fprintf(stderr, "[poke] %s:%s unwritable (%s)\n", spec.c_str(), chain.c_str(), e.what());
                                              }
                                          }
                                      });

            const char *missingPolicy = std::getenv("REUNITE_MISSING_FUNCTION");
            runtime.setMissingFunctionPolicy(missingPolicy && std::string_view(missingPolicy) == "continue"
                                                 ? PS2Runtime::MissingFunctionPolicy::ContinueToTarget
                                                 : PS2Runtime::MissingFunctionPolicy::Stop);

            // The SDK functions the runtime models at the SDK boundary (SIF command/RPC, IOP heap, loadfile, fileio,
            // libcdvd) become the runtime's handlers; see the game's games/<game>/src/hle_bindings.cpp for the list and
            // what stays recompiled.
            if (!installHleBindings(runtime, game.hleBindings))
            {
                std::fprintf(stderr, "[boot] the HLE binding table does not match the recompiled code\n");
                return 1;
            }
            // Before run(): the program registry has no lock.
            if (game.registerVu1Programs)
                game.registerVu1Programs();

            // Cheat files: the lines for the start now, the others at every vblank (EeScheduler); a changed file or list is
            // taken over while the game runs.
            if (ps2x::pnach::load(cheatFiles(dataDir)) != 0u)
                ps2x::pnach::applyOnce(runtime.memory().getRDRAM());
            ps2x::pnach::watch([dataDir]() { return cheatFiles(dataDir); });

            const uint32_t entry = runtime.cpu().pc;
            g_guestEntry = runtime.lookupFunction(entry);
            if (!g_guestEntry || !runtime.replaceFunction(entry, guestEntryWithEeFpuMode))
            {
                std::fprintf(stderr, "[boot] no recompiled function at the entry point 0x%08x\n", entry);
                return 1;
            }
            std::fprintf(stderr, "[boot] starting the guest at 0x%08x\n", entry);
            // Host-thread sampling profiler: REUNITE_NATIVE_PROFILE=<start>:<duration>[:<ms>] to stderr, F6/F7 captures
            // to game_data/profiles (src/native_profile.h).
            nativeprofile::startFromEnvironment();
            nativeprofile::startCaptureHotkey(cacheDir / "profiles");
            g_gameFifoCommand = game.fifoCommand;
            ps2x::padfifo::setCommandHandler([](std::string_view command, void *user) -> bool
                                             { return fifoCommand(command, user, pendingSignal); },
                                             &runtime);
            runtime.run();
            std::fprintf(stderr, "[boot] runtime exited\n");
        }
        catch (const std::exception &e)
        {
            std::fprintf(stderr, "[boot] fatal: %s\n", e.what());
            std::fflush(stdout);
            std::_Exit(1);
        }
        std::fflush(stdout);
        std::_Exit(0);
    }
}
