// Modified by ReUnite (2026-10-23): SetGsCrt decodes the kernel's mode numbers and sets the vblank period and the timers' H-BLANK clock from them; SetupHeap/EndOfHeap follow the EE kernel and no longer feed the runtime's HLE allocator.
// Modified by ReUnite (2026-10-24): PS2X_VBLANK_MULTIPLIER / ps2x::vblank::setMultiplier run the emulated vblank at 2x/4x the mode's rate, changeable live.
// Modified by ReUnite (2026-11-21): the adaptive cap holds a raised vblank rate to what the machine sustains, so the game keeps real-time speed.
#include "Common.h"
#include "runtime/ee_crt_mode.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ee_vblank_rate.h"
#include "System.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace
{
    // ps2x::vblank (ReUnite): the emulated vblank at 1 to 4.5 times the mode's field rate
    // (a fraction gives any rate: 2.5 = 150 Hz for NTSC), for a game whose frame loop runs once per vblank and whose
    // time step comes from COP0 Count. The mode's own period is kept so the multiplier can change while the game runs;
    // the H-BLANK timer clock (ps2x::crt::set) and the IOP's own vblank stay at the mode's rate.
    double clampMultiplier(double value) noexcept
    {
        return !(value >= 1.0) ? 1.0 : value > 4.5 ? 4.5 : value;
    }

    std::atomic<double> g_vblankMultiplier{[]
                                           {
                                               const char *value = std::getenv("PS2X_VBLANK_MULTIPLIER");
                                               return clampMultiplier(value && *value ? std::strtod(value, nullptr) : 1.0);
                                           }()};
    std::atomic<uint32_t> g_modePeriodMicroseconds{0u}; // 0 until the game's first SetGsCrt

    // The adaptive cap (ps2x::vblank::setAdaptive): the highest multiplier in effect, 4.5 =
    // none. Written by fieldStarted (EE thread), read wherever the period is applied.
    constexpr double kNoCap = 4.5;
    std::atomic<bool> g_adaptive{[]
                                 {
                                     const char *value = std::getenv("PS2X_VBLANK_ADAPTIVE");
                                     return value && *value == '1';
                                 }()};
    std::atomic<double> g_cap{kNoCap};

    double effective() noexcept
    {
        const double wanted = g_vblankMultiplier.load(std::memory_order_relaxed);
        if (!g_adaptive.load(std::memory_order_relaxed))
            return wanted;
        const double cap = g_cap.load(std::memory_order_relaxed);
        return clampMultiplier(cap < wanted ? cap : wanted);
    }

    // Sets the scheduler's vblank period to the mode's over the multiplier in effect when it differs (a loaded save
    // state brings its own period; a frame hook may call setMultiplier every vblank). The adaptive cap's own steps log
    // themselves (quiet).
    void applyVBlankPeriod(PS2Runtime &runtime, bool quiet = false) noexcept
    {
        const uint32_t period = g_modePeriodMicroseconds.load(std::memory_order_relaxed);
        if (period == 0u)
            return;
        const double multiplier = effective();
        const uint32_t wanted = static_cast<uint32_t>(static_cast<double>(period) / multiplier + 0.5);
        if (static_cast<uint32_t>(runtime.eeScheduler().vblankPeriod().count()) == wanted)
            return;
        runtime.eeScheduler().setVBlankPeriodMicroseconds(wanted);
        if (!quiet)
            std::fprintf(stderr, "[crt] emulated vblank at %.3f x the mode's rate: %u us per field\n", multiplier, wanted);
    }

    // fieldStarted's measurement window (EE thread only): one multiplier, at least a second of real time.
    struct AdaptiveWindow
    {
        std::chrono::steady_clock::time_point start{};
        double multiplier = 0.0;
        uint32_t fields = 0u;
        std::chrono::steady_clock::duration lost{};   // real time lost to late vblanks (emulated time behind)
        std::chrono::steady_clock::duration hitches{}; // the same from isolated hitches, not counted as load
        uint32_t hitchFields = 0u;
        uint32_t goodWindows = 0u;                     // consecutive windows without loss
        double failedHz = 0.0;                         // the last rate that could not be held, and when
        std::chrono::steady_clock::time_point failedAt{};
        double goodHz = 0.0;                           // the highest rate that held lately, and when
        std::chrono::steady_clock::time_point goodAt{};
    };
    AdaptiveWindow g_window;

    void restartWindow(std::chrono::steady_clock::time_point now, double multiplier) noexcept
    {
        g_window.start = now;
        g_window.multiplier = multiplier;
        g_window.fields = 0u;
        g_window.lost = {};
        g_window.hitches = {};
        g_window.hitchFields = 0u;
    }

    bool adaptiveLog() noexcept
    {
        static const bool log = []
        {
            const char *value = std::getenv("PS2X_VBLANK_ADAPTIVE_LOG");
            return value && *value == '1';
        }();
        return log;
    }
}

void ps2x::vblank::setMultiplier(PS2Runtime &runtime, double multiplier) noexcept
{
    g_vblankMultiplier.store(clampMultiplier(multiplier), std::memory_order_relaxed);
    applyVBlankPeriod(runtime);
}

double ps2x::vblank::multiplier() noexcept
{
    return g_vblankMultiplier.load(std::memory_order_relaxed);
}

void ps2x::vblank::setAdaptive(bool enabled) noexcept
{
    g_adaptive.store(enabled, std::memory_order_relaxed);
}

bool ps2x::vblank::adaptive() noexcept
{
    return g_adaptive.load(std::memory_order_relaxed);
}

double ps2x::vblank::effectiveMultiplier() noexcept
{
    return effective();
}

void ps2x::vblank::fieldStarted(PS2Runtime &runtime, std::chrono::steady_clock::time_point start,
                                std::chrono::steady_clock::duration lost) noexcept
{
    using namespace std::chrono;
    const uint32_t modePeriod = g_modePeriodMicroseconds.load(std::memory_order_relaxed);
    const double wanted = g_vblankMultiplier.load(std::memory_order_relaxed);
    if (!g_adaptive.load(std::memory_order_relaxed) || modePeriod == 0u || wanted <= 1.0)
    {
        g_window.multiplier = 0.0; // at the mode's rate (menus, movies): nothing to measure; the cap stays for later
        return;
    }
    const double current = effective();
    if (g_window.multiplier != current)
    {
        restartWindow(start, current);
        return;
    }
    const auto field = microseconds(static_cast<int64_t>(static_cast<double>(modePeriod) / current + 0.5));
    ++g_window.fields;
    // A machine that cannot hold the rate is late on most fields by a fraction of one (each re-anchors and the next
    // follows); a vblank more than a field late is a hitch, unless a quarter of them are (a machine far too slow).
    if (lost > field)
    {
        g_window.hitches += lost;
        ++g_window.hitchFields;
    }
    else
        g_window.lost += lost;
    const double elapsed = duration<double>(start - g_window.start).count();
    if (elapsed < 0.5)
        return;
    if (g_window.hitchFields * 4u > g_window.fields)
    {
        g_window.lost += g_window.hitches;
        g_window.hitches = {};
        g_window.hitchFields = 0u;
    }

    const double modeHz = 1e6 / static_cast<double>(modePeriod);
    const double rateHz = current * modeHz;
    const double measured = elapsed - duration<double>(g_window.hitches).count();
    const double speed = measured > 0.0 ? 1.0 - duration<double>(g_window.lost).count() / measured : 1.0;
    const double achievedHz = measured > 0.0 ? static_cast<double>(g_window.fields) / measured : rateHz;
    // Two seconds to judge, one when clearly too slow, half of one when far too slow (the first gameplay at a rate the
    // machine is far from). The sound tolerates little: the audio output's rate control covers 0.5% and its
    // time-stretch starts below 97% (ps2_audio.cpp), so a 1-3% loss means gaps.
    if (elapsed < 2.0 && !(speed < 0.9) && !(elapsed >= 1.0 && speed < 0.97))
        return;
    const bool goodValid = g_window.goodHz > 0.0 && start - g_window.goodAt < seconds(30);
    // A window that kept 99% held its rate: the rate to go back to after a probe that fails.
    if (speed >= 0.99 && (!goodValid || rateHz >= g_window.goodHz))
    {
        g_window.goodHz = rateHz;
        g_window.goodAt = start;
    }
    if (speed < 0.99)
    {
        // Not held: back to the highest rate that held in the last 30 s when it was lower, else down by what was lost
        // (far too slow) or by 10%: the loss is not proportional to the excess (in Jimmy's Lab 185 Hz lost 1.6% and
        // 144 Hz 6.7%; only ~110-120 held), so a step by the loss alone took a dozen windows.
        const double byLoss = rateHz * std::max(0.5, speed - 0.01);
        double capHz = speed < 0.9 ? byLoss : rateHz * 0.9;
        if (goodValid && g_window.goodHz < rateHz)
            capHz = std::max(capHz, g_window.goodHz);
        else if (goodValid)
        {
            // The rate that held no longer does (a heavier scene, or it held only just): down by what was lost.
            g_window.goodHz = 0.0;
            capHz = byLoss;
        }
        capHz = std::max(modeHz, capHz);
        g_cap.store(capHz / modeHz, std::memory_order_relaxed);
        g_window.goodWindows = 0u;
        g_window.failedHz = rateHz;
        g_window.failedAt = start;
        applyVBlankPeriod(runtime, true);
        if (effective() != current) // at the mode's rate already: the machine is slower than the game's own pacing
            std::fprintf(stderr, "[vblank] adaptive: %.1f Hz ran at %.1f%% speed (%.1f fields/s): %.1f Hz\n", rateHz,
                         speed * 100.0, achievedHz, effective() * modeHz);
    }
    else if (speed >= 0.997 && current < wanted)
    {
        if (++g_window.goodWindows >= 2u)
        {
            g_window.goodWindows = 0u;
            double probeHz = std::max(rateHz * 1.02, rateHz + 1.0);
            if (g_window.failedHz > 0.0 && start - g_window.failedAt < seconds(30))
                probeHz = std::min(probeHz, g_window.failedHz * 0.99);
            if (probeHz > rateHz + 0.5)
            {
                g_cap.store(probeHz >= wanted * modeHz ? kNoCap : probeHz / modeHz, std::memory_order_relaxed);
                applyVBlankPeriod(runtime, true);
                if (adaptiveLog())
                    std::fprintf(stderr, "[vblank] adaptive: held %.1f Hz, trying %.1f Hz\n", rateHz, effective() * modeHz);
            }
        }
    }
    else
    {
        g_window.goodWindows = 0u;
    }
    restartWindow(start, effective());
}

namespace ps2_syscalls
{
    void applyGsCrt(PS2Runtime *runtime, uint32_t interlace, uint32_t mode, uint32_t field)
    {
        if (!runtime)
        {
            return;
        }
        auto &gs = runtime->memory().gs();
        gs.smode2 = (static_cast<uint64_t>(interlace) & 0x1ull) | ((static_cast<uint64_t>(field) & 0x1ull) << 1);

        // The mode selects the field rate (NTSC 59.94 Hz, PAL 50 Hz, the VESA/HD modes 60 Hz, PCSX2's values) and the
        // H-BLANK clock of the timers; the kernel's mode numbers are decoded in ps2x::crt (2 = NTSC, 3 = PAL, ...).
        const ps2x::crt::Mode crt{interlace & 0x1u, mode & 0xFFu, field & 0x1u};
        ps2x::crt::set(runtime->memory(), crt);
        const uint32_t centihertz = ps2x::crt::verticalCentihertz(crt);
        const uint32_t periodMicroseconds = static_cast<uint32_t>((100000000ull + centihertz / 2u) / centihertz); // 5994 -> 16,683 us, 5000 -> 20,000 us
        g_modePeriodMicroseconds.store(periodMicroseconds, std::memory_order_relaxed);
        applyVBlankPeriod(*runtime); // the mode's period over the current multiplier (ps2x::vblank)

        // Keep CRT1 enabled after the BIOS syscall selects a display mode.
        if ((gs.pmode & 0x3ull) == 0ull)
        {
            gs.pmode |= 0x1ull;
        }
    }

    void GsSetCrt(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t interlaced = getRegU32(ctx, 4); // $a0 - 0 = non-interlaced, 1 = interlaced
        const uint32_t videoMode = getRegU32(ctx, 5);  // $a1 - the kernel's mode number: 2 NTSC, 3 PAL, 0x50 480p, ...
        const uint32_t frameMode = getRegU32(ctx, 6);  // $a2 - 0 = field, 1 = frame

        applyGsCrt(runtime, interlaced, videoMode, frameMode);

        RUNTIME_LOG("PS2 GsSetCrt: interlaced=" << interlaced
                                                << ", videoMode=0x" << std::hex << videoMode << std::dec
                                                << ", frameMode=" << frameMode << std::endl);

        setReturnS32(ctx, 0);
    }

    void SetGsCrt(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        GsSetCrt(rdram, ctx, runtime);
    }

    void GsGetIMR(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint64_t imr = 0;
        if (runtime)
        {
            imr = runtime->memory().gs().imr;
        }

        setReturnU64(ctx, imr); // Return in $v0/$v1
    }

    void iGsGetIMR(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        GsGetIMR(rdram, ctx, runtime);
    }

    void GsPutIMR(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint64_t newImr = GPR_U64(ctx, 4);
        uint64_t oldImr = 0;
        if (runtime)
        {
            oldImr = runtime->memory().gs().imr;
            runtime->memory().gs().imr = newImr;
        }
        setReturnU64(ctx, oldImr);
    }

    void iGsPutIMR(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        GsPutIMR(rdram, ctx, runtime);
    }

    void GsSetVideoMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        int mode = getRegU32(ctx, 4); // $a0 - video mode (various flags)

        RUNTIME_LOG("PS2 GsSetVideoMode: mode=0x" << std::hex << mode << std::dec);

        // Do nothing for now.
    }

    void GetOsdConfigParam(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t paramAddr = getRegU32(ctx, 4); // $a0 - pointer to parameter structure

        if (!getMemPtr(rdram, paramAddr))
        {
            std::cerr << "PS2 GetOsdConfigParam error: Invalid parameter address: 0x"
                      << std::hex << paramAddr << std::dec << std::endl;
            setReturnS32(ctx, -1);
            return;
        }

        uint32_t *param = reinterpret_cast<uint32_t *>(getMemPtr(rdram, paramAddr));

        ensureOsdConfigInitialized();
        uint32_t raw;
        {
            std::lock_guard<std::mutex> lock(g_osd_mutex);
            raw = g_osd_config_raw;
        }

        *param = raw;

        setReturnS32(ctx, 0);
    }

    void SetOsdConfigParam(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t paramAddr = getRegU32(ctx, 4); // $a0 - pointer to parameter structure

        if (!getConstMemPtr(rdram, paramAddr))
        {
            std::cerr << "PS2 SetOsdConfigParam error: Invalid parameter address: 0x"
                      << std::hex << paramAddr << std::dec << std::endl;
            setReturnS32(ctx, -1);
            return;
        }

        const uint32_t *param = reinterpret_cast<const uint32_t *>(getConstMemPtr(rdram, paramAddr));
        uint32_t raw = param ? *param : 0;
        raw = sanitizeOsdConfigRaw(raw);
        {
            std::lock_guard<std::mutex> lock(g_osd_mutex);
            g_osd_config_raw = raw;
            g_osd_config2_raw = makeReadableOsdConfig2RawLocked();
            g_osd_config_initialized = true;
        }

        setReturnS32(ctx, 0);
    }

    void SetOsdConfigParam2(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t paramAddr = getRegU32(ctx, 4); // $a0 - Config2Param*
        const uint32_t size = getRegU32(ctx, 5);      // $a1 - sizeof(Config2Param), normally 4

        ensureOsdConfigInitialized();

        if (size == 0u)
        {
            setReturnS32(ctx, 0);
            return;
        }

        uint32_t raw = 0;
        {
            std::lock_guard<std::mutex> lock(g_osd_mutex);
            raw = makeReadableOsdConfig2RawLocked();
        }

        const uint32_t copyBytes = std::min<uint32_t>(size, 4u);
        uint8_t rawBytes[4] = {
            static_cast<uint8_t>(raw & 0xFFu),
            static_cast<uint8_t>((raw >> 8) & 0xFFu),
            static_cast<uint8_t>((raw >> 16) & 0xFFu),
            static_cast<uint8_t>((raw >> 24) & 0xFFu),
        };

        for (uint32_t i = 0; i < copyBytes; ++i)
        {
            const uint8_t *src = getConstMemPtr(rdram, paramAddr + i);
            if (!src)
            {
                std::cerr << "PS2 SetOsdConfigParam2 error: Invalid parameter address: 0x"
                          << std::hex << (paramAddr + i) << std::dec << std::endl;
                setReturnS32(ctx, -1);
                return;
            }
            rawBytes[i] = *src;
        }

        raw = static_cast<uint32_t>(rawBytes[0]) |
              (static_cast<uint32_t>(rawBytes[1]) << 8) |
              (static_cast<uint32_t>(rawBytes[2]) << 16) |
              (static_cast<uint32_t>(rawBytes[3]) << 24);
        raw = sanitizeOsdConfig2Raw(raw);

        {
            std::lock_guard<std::mutex> lock(g_osd_mutex);
            g_osd_config2_raw = raw;

            uint32_t version = (g_osd_config_raw >> 13) & 0x7u;
            uint32_t language = (g_osd_config_raw >> 16) & 0x1Fu;
            if (copyBytes >= 3u)
                version = (raw >> 16) & 0xFFu;
            if (copyBytes >= 4u)
                language = (raw >> 24) & 0xFFu;
            g_osd_config_raw = syncOsdConfigRawVersionLanguage(g_osd_config_raw, version, language);
            g_osd_config_initialized = true;
        }

        setReturnS32(ctx, 0);
    }

    void GetOsdConfigParam2(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t paramAddr = getRegU32(ctx, 4); // $a0 - Config2Param*
        const uint32_t size = getRegU32(ctx, 5);      // $a1 - sizeof(Config2Param), normally 4

        ensureOsdConfigInitialized();

        if (size == 0u)
        {
            setReturnS32(ctx, 0);
            return;
        }

        uint32_t raw = 0;
        {
            std::lock_guard<std::mutex> lock(g_osd_mutex);
            raw = makeReadableOsdConfig2RawLocked();
        }

        const uint8_t rawBytes[4] = {
            static_cast<uint8_t>(raw & 0xFFu),
            static_cast<uint8_t>((raw >> 8) & 0xFFu),
            static_cast<uint8_t>((raw >> 16) & 0xFFu),
            static_cast<uint8_t>((raw >> 24) & 0xFFu),
        };
        const uint32_t copyBytes = std::min<uint32_t>(size, 4u);

        for (uint32_t i = 0; i < copyBytes; ++i)
        {
            uint8_t *dst = getMemPtr(rdram, paramAddr + i);
            if (!dst)
            {
                std::cerr << "PS2 GetOsdConfigParam2 error: Invalid parameter address: 0x"
                          << std::hex << (paramAddr + i) << std::dec << std::endl;
                setReturnS32(ctx, -1);
                return;
            }
            *dst = rawBytes[i];
        }

        setReturnS32(ctx, 0);
    }

    void SifLoadElfPart(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t pathAddr = getRegU32(ctx, 4);     // $a0 - path
        const uint32_t secNameAddr = getRegU32(ctx, 5);  // $a1 - section name ("all" typically)
        const uint32_t execDataAddr = getRegU32(ctx, 6); // $a2 - t_ExecData*

        std::string secName = readGuestCStringBounded(rdram, secNameAddr, kLoadfileArgMaxBytes);
        if (secName.empty())
        {
            secName = "all";
        }

        const int32_t ret = runSifLoadElfPart(rdram, ctx, runtime, pathAddr, secName, execDataAddr);
        setReturnS32(ctx, ret);
    }

    void sceSifLoadElf(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t pathAddr = getRegU32(ctx, 4);     // $a0 - path
        const uint32_t execDataAddr = getRegU32(ctx, 5); // $a1 - t_ExecData*
        const int32_t ret = runSifLoadElfPart(rdram, ctx, runtime, pathAddr, "all", execDataAddr);
        setReturnS32(ctx, ret);
    }

    void sceSifLoadElfPart(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        SifLoadElfPart(rdram, ctx, runtime);
    }

    void sceSifLoadModule(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // Use the same tracker as SifLoadModule so both APIs return the same module IDs.
        SifLoadModule(rdram, ctx, runtime);
    }

    void sceSifLoadModuleBuffer(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t bufferAddr = getRegU32(ctx, 4);   // $a0
        const uint32_t argumentSize = getRegU32(ctx, 5); // $a1
        const uint32_t argumentAddr = getRegU32(ctx, 6); // $a2
        if (!rdram || bufferAddr == 0u)
        {
            setReturnS32(ctx, -1);
            return;
        }

        const std::string moduleTag = makeSifModuleBufferTag(rdram, bufferAddr);
        std::vector<uint8_t> arguments;
        constexpr uint32_t kMaxIopModuleArguments = 64u * 1024u;
        if (!copyGuestBytesBounded(rdram, argumentAddr, argumentSize, kMaxIopModuleArguments, arguments))
        {
            setReturnS32(ctx, -1);
            return;
        }

        if (!runtime)
        {
            setReturnS32(ctx, -1);
            return;
        }

        const auto loaded = runtime->loadIopModuleBuffer(bufferAddr, arguments.empty() ? nullptr : arguments.data(), static_cast<uint32_t>(arguments.size()));
        if (!loaded.handled || loaded.moduleId <= 0)
        {
            setReturnS32(ctx, -1);
            return;
        }

        trackSifModuleLoadExternal(moduleTag, loaded.moduleId);
        logSifModuleAction("load-buffer-emulated", loaded.moduleId, moduleTag, 1u);
        setReturnS32(ctx, loaded.moduleId);
    }

    void TODO(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t encodedSyscallId)
    {
        // a bit more detail mayber reomve old logic, lets get it more raw
        std::cerr << "[Syscall TODO]"
                  << " encoded=0x" << std::hex << encodedSyscallId
                  << " v1=0x" << getRegU32(ctx, 3)
                  << " v0=0x" << getRegU32(ctx, 2)
                  << " a0=0x" << getRegU32(ctx, 4)
                  << " a1=0x" << getRegU32(ctx, 5)
                  << " a2=0x" << getRegU32(ctx, 6)
                  << " a3=0x" << getRegU32(ctx, 7)
                  << " pc=0x" << ctx->pc
                  << std::dec << std::endl;

        const uint32_t v0 = getRegU32(ctx, 2);
        const uint32_t v1 = getRegU32(ctx, 3);
        const uint32_t caller_ra = getRegU32(ctx, 31);
        uint32_t syscallId = encodedSyscallId;
        if (syscallId == 0u)
        {
            syscallId = v1;
        }

        std::cerr << "Warning: Unimplemented PS2 syscall called. PC=0x" << std::hex << ctx->pc
                  << ", RA=0x" << caller_ra
                  << ", Encoded=0x" << encodedSyscallId
                  << ", v0=0x" << v0
                  << ", v1=0x" << v1
                  << ", Chosen=0x" << syscallId
                  << std::dec << std::endl;

        std::cerr << "  Args: $a0=0x" << std::hex << getRegU32(ctx, 4)
                  << ", $a1=0x" << getRegU32(ctx, 5)
                  << ", $a2=0x" << getRegU32(ctx, 6)
                  << ", $a3=0x" << getRegU32(ctx, 7) << std::dec << std::endl;

        // Common syscalls:
        // 0x04: Exit
        // 0x06: LoadExecPS2
        // 0x07: ExecPS2
        if (syscallId == 0x04u)
        {
            std::cerr << "  -> Syscall is Exit(), calling ExitThread stub." << std::endl;
            ExitThread(rdram, ctx, runtime);
            return;
        }

        static std::mutex s_unknownMutex;
        static std::unordered_map<uint32_t, uint64_t> s_unknownCounts;
        {
            std::lock_guard<std::mutex> lock(s_unknownMutex);
            const uint64_t count = ++s_unknownCounts[syscallId];
            if (count == 1 || (count % 5000u) == 0u)
            {
                std::cerr << "  -> Unknown syscallId=0x" << std::hex << syscallId
                          << " hits=" << std::dec << count << std::endl;
            }
        }

        // Bootstrap default: avoid hard-failing loops that probe syscall availability.
        setReturnS32(ctx, 0);
    }

    bool dispatchSyscallOverride(uint32_t syscallNumber, uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t handler = 0u;
        if (!runtime || !ctx ||
            !runtime->findEeSyscallOverride(syscallNumber, handler) ||
            handler == 0u)
        {
            return false;
        }

        EeScheduler &scheduler = runtime->eeScheduler();
        scheduler.bindMainContextForSyscall(*ctx, rdram);
        if (scheduler.hasInvocation(GuestInvocationKind::SyscallOverride, syscallNumber))
        {
            return false;
        }

        if (!runtime->hasFunction(handler))
        {
            setReturnS32(ctx, KE_ERROR);
            return true;
        }

        GuestInvocation invocation{};
        invocation.kind = GuestInvocationKind::SyscallOverride;
        invocation.tag = syscallNumber;
        invocation.context = *ctx;
        invocation.context.pc = handler;
        SET_GPR_U32(&invocation.context, 29, scheduler.invocationStackTop());
        SET_GPR_U32(&invocation.context, 31, 0u);
        invocation.onComplete = [](const R5900Context &completed, R5900Context &parent)
        {
            parent.r[2] = completed.r[2];
        };
        scheduler.invokeCurrent(std::move(invocation));
    }

    static bool tryResolveGuestSyscallMirrorAddr(uint32_t syscallIndex, uint32_t &guestAddr)
    {
        const int64_t offsetBytes =
            static_cast<int64_t>(static_cast<int32_t>(syscallIndex)) * static_cast<int64_t>(sizeof(uint32_t));
        const int64_t guestAddr64 = static_cast<int64_t>(kGuestSyscallTablePhysBase) + offsetBytes;
        if (guestAddr64 < 0 || (guestAddr64 + static_cast<int64_t>(sizeof(uint32_t))) > static_cast<int64_t>(kGuestSyscallMirrorLimit))
        {
            return false;
        }

        guestAddr = static_cast<uint32_t>(guestAddr64);
        return true;
    }

    static void writeGuestKernelWord(uint8_t *rdram, uint32_t guestAddr, uint32_t value)
    {
        if (!rdram)
        {
            return;
        }

        if (uint8_t *ptr = getMemPtr(rdram, guestAddr))
        {
            std::memcpy(ptr, &value, sizeof(value));
        }
    }

    void initializeGuestKernelState(uint8_t *rdram, PS2Runtime *runtime)
    {
        if (!runtime)
        {
            return;
        }
        runtime->initializeEeKernelState(rdram);
    }

    void SetSyscall(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t syscallIndex = getRegU32(ctx, 4);
        const uint32_t handler = getRegU32(ctx, 5);
        runtime->setEeSyscallOverride(rdram, syscallIndex, handler);

        setReturnS32(ctx, 0);
    }

    // 0x3C SetupThread
    // args: $a0 = gp, $a1 = stack, $a2 = stack_size, $a3 = args, $t0 = root_func
    // Records the main thread's stack base in g_mainThreadStackBase (Helpers/State.h) for SetupHeap.
    void SetupThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t gp = getRegU32(ctx, 4);
        const uint32_t stack = getRegU32(ctx, 5);
        const int32_t stackSizeSigned = static_cast<int32_t>(getRegU32(ctx, 6));
        const uint32_t currentSp = getRegU32(ctx, 29);
        EeScheduler &scheduler = runtime->eeScheduler();
        scheduler.bindMainContextForSyscall(*ctx, rdram);

        if (gp != 0u)
        {
            setRegU32(ctx, 28, gp);
        }

        uint32_t sp = currentSp;
        uint32_t initialStack = 0u;
        const uint32_t stackSize = stackSizeSigned > 0
                                       ? static_cast<uint32_t>(stackSizeSigned)
                                       : 0u;
        if (stack == 0xFFFFFFFFu)
        {
            if (stackSizeSigned > 0)
            {
                const uint32_t requestedSize = static_cast<uint32_t>(stackSizeSigned);
                if (requestedSize < PS2_RAM_SIZE)
                {
                    sp = PS2_RAM_SIZE - requestedSize;
                }
                else
                {
                    sp = PS2_RAM_SIZE;
                }
            }
            else
            {
                sp = PS2_RAM_SIZE;
            }
        }
        else if (stack != 0u)
        {
            if (stackSizeSigned > 0)
            {
                sp = stack + static_cast<uint32_t>(stackSizeSigned);
            }
            else
            {
                sp = stack;
            }
        }

        sp &= ~0xFu;
        if (stack == 0xFFFFFFFFu)
        {
            initialStack = sp;
        }
        else if (stack != 0u)
        {
            initialStack = stack;
        }

        scheduler.setupCurrentThread(initialStack, stackSize, getRegU32(ctx, 28));
        g_mainThreadStackBase = (stack == 0xFFFFFFFFu) ? (stackSize != 0u ? sp - stackSize : 0u) : initialStack;
        setReturnU32(ctx, sp);
    }

    // 0x3D SetupHeap(base, size): the EE kernel's heap for the program. Returns the 16-byte-aligned start; EndOfHeap
    // then returns the end. With an explicit size the end is base + size (crt0 here: 0x4D6ED0 + 0x1B11130 = 0x1FE8000,
    // right below the main thread's stack); with size -1 (or 0) the heap runs up to the main thread's stack, as the
    // kernel does (the stack base comes from SetupThread). The runtime's own HLE allocations do not come from this
    // region (ps2x::kernel_memory::kHleHeapBase): the game's recompiled malloc/sbrk owns it.
    //
    // The old code clamped the end to 0x1F00000 whatever the game asked for, and gave the same region to the runtime's
    // guest allocator. This game's engine then failed to allocate its memory blocks ("Out of Toshi Memory").
    void SetupHeap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        const uint32_t heapBaseRaw = getRegU32(ctx, 4); // $a0
        const uint32_t heapSize = getRegU32(ctx, 5);    // $a1

        const uint32_t heapBase = (heapBaseRaw + 0xFu) & ~0xFu;
        uint32_t heapEnd = PS2_RAM_SIZE;
        if (heapSize == 0xFFFFFFFFu || heapSize == 0u)
        {
            if (g_mainThreadStackBase > heapBase && g_mainThreadStackBase <= PS2_RAM_SIZE)
                heapEnd = g_mainThreadStackBase & ~0xFu;
        }
        else
        {
            const uint64_t candidate = static_cast<uint64_t>(heapBase) + static_cast<uint64_t>(heapSize);
            heapEnd = static_cast<uint32_t>(std::min<uint64_t>(candidate, PS2_RAM_SIZE));
        }
        if (heapEnd < heapBase)
            heapEnd = heapBase;

        g_gameHeapBase = heapBase;
        g_gameHeapEnd = heapEnd;

        PS2_IF_AGRESSIVE_LOGS({
            std::cerr << "[SetupHeap]"
                      << " base=0x" << std::hex << heapBaseRaw
                      << " alignedBase=0x" << heapBase
                      << " size=0x" << heapSize
                      << " end=0x" << heapEnd
                      << std::dec << std::endl;
        });

        setReturnU32(ctx, heapBase);
    }

    // 0x3E EndOfHeap: the end SetupHeap established. The game's sbrk (libkernl 0x33DDF0) compares against it.
    void EndOfHeap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        // Before SetupHeap: what the kernel reports then is unverified; the end of RAM is the least surprising answer.
        setReturnU32(ctx, g_gameHeapEnd != 0u ? g_gameHeapEnd : PS2_RAM_SIZE);
    }

    void GetMemorySize(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        setReturnU32(ctx, PS2_RAM_SIZE);
    }

    void InitTLB(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        // TODO I`m 99% sure we dont need this we could just return ok and should be fine.
        auto &memory = runtime->memory();

        const uint32_t entryCount = static_cast<uint32_t>(memory.tlbEntryCount());
        for (uint32_t entryIndex = 0; entryIndex < entryCount; ++entryIndex)
        {
            memory.tlbWrite(entryIndex, 0u, 0u, 0u, false);
        }

        // Reset basic COP0 TLB bookkeeping to sane post-init values.
        ctx->cop0_index = 0u;
        ctx->cop0_random = entryCount > 0u ? (entryCount - 1u) : 0u;
        ctx->cop0_entrylo0 = 0u;
        ctx->cop0_entrylo1 = 0u;
        ctx->cop0_context = 0u;
        ctx->cop0_pagemask = 0u;
        ctx->cop0_entryhi = 0u;

        setReturnS32(ctx, KE_OK);
    }

    static inline uint32_t normalizeKernelAlias(uint32_t addr)
    {
        if (addr >= 0x80000000u && addr < 0xC0000000u)
        {
            return addr & 0x1FFFFFFFu;
        }
        return addr;
    }

    static uint32_t computeBuiltinFindAddressResult(uint8_t *rdram,
                                                    uint32_t originalStart,
                                                    uint32_t originalEnd,
                                                    uint32_t target)
    {
        uint32_t start = (originalStart + 3u) & ~0x3u;
        uint32_t end = originalEnd & ~0x3u;
        if (start >= end)
        {
            return 0u;
        }

        const uint32_t targetNorm = normalizeKernelAlias(target);
        for (uint32_t addr = start; addr < end; addr += sizeof(uint32_t))
        {
            const uint8_t *entryPtr = getConstMemPtr(rdram, addr);
            if (!entryPtr)
            {
                break;
            }

            uint32_t entry = 0u;
            std::memcpy(&entry, entryPtr, sizeof(entry));
            if (entry == target || normalizeKernelAlias(entry) == targetNorm)
            {
                return addr;
            }
        }

        return 0u;
    }

    struct FindAddressWordSample
    {
        uint32_t addr = 0u;
        uint32_t value = 0u;
    };

    struct FindAddressMatchSample
    {
        uint32_t addr = 0u;
        uint32_t value = 0u;
        bool aliasOnly = false;
    };

    static void logFindAddressDiagnostics(uint32_t callerPc,
                                          uint32_t originalStart,
                                          uint32_t originalEnd,
                                          uint32_t alignedStart,
                                          uint32_t alignedEnd,
                                          uint32_t target,
                                          uint32_t targetNorm,
                                          bool found,
                                          uint32_t resultAddr,
                                          uint32_t scannedWords,
                                          bool allZero,
                                          bool aborted,
                                          uint32_t abortedAddr,
                                          const FindAddressWordSample *firstWords,
                                          uint32_t firstWordCount,
                                          const FindAddressWordSample *nonZeroWords,
                                          uint32_t nonZeroWordCount,
                                          const FindAddressMatchSample *matches,
                                          uint32_t matchCount)
    {
#if !AGRESSIVE_LOGS
        return;
#else
        static std::atomic<uint32_t> s_findAddressHitLogs{0u};
        static std::atomic<uint32_t> s_findAddressMissLogs{0u};
        constexpr uint32_t kMaxFindAddressHitLogs = 16u;
        constexpr uint32_t kMaxFindAddressMissLogs = 128u;

        std::atomic<uint32_t> &counter = found ? s_findAddressHitLogs : s_findAddressMissLogs;
        const uint32_t logIndex = counter.fetch_add(1u, std::memory_order_relaxed);
        const uint32_t logLimit = found ? kMaxFindAddressHitLogs : kMaxFindAddressMissLogs;
        if (logIndex >= logLimit)
        {
            return;
        }

        std::cerr << "[FindAddress:" << (found ? "hit" : "miss") << "]"
                  << " pc=0x" << std::hex << callerPc
                  << " start=0x" << originalStart
                  << " end=0x" << originalEnd
                  << " alignedStart=0x" << alignedStart
                  << " alignedEnd=0x" << alignedEnd
                  << " target=0x" << target
                  << " targetNorm=0x" << targetNorm
                  << " result=0x" << resultAddr
                  << std::dec
                  << " scannedWords=" << scannedWords
                  << " allZero=" << (allZero ? "true" : "false")
                  << " aborted=" << (aborted ? "true" : "false");
        if (aborted)
        {
            std::cerr << " abortedAddr=0x" << std::hex << abortedAddr << std::dec;
        }
        std::cerr << std::endl;

        std::cerr << "  firstWords:";
        if (firstWordCount == 0u)
        {
            std::cerr << " none";
        }
        else
        {
            for (uint32_t i = 0; i < firstWordCount; ++i)
            {
                std::cerr << " [0x" << std::hex << firstWords[i].addr
                          << "]=0x" << firstWords[i].value;
            }
            std::cerr << std::dec;
        }
        std::cerr << std::endl;

        std::cerr << "  nonZeroSample:";
        if (nonZeroWordCount == 0u)
        {
            std::cerr << " none";
        }
        else
        {
            for (uint32_t i = 0; i < nonZeroWordCount; ++i)
            {
                std::cerr << " [0x" << std::hex << nonZeroWords[i].addr
                          << "]=0x" << nonZeroWords[i].value;
            }
            std::cerr << std::dec;
        }
        std::cerr << std::endl;

        std::cerr << "  matches:";
        if (matchCount == 0u)
        {
            std::cerr << " none";
        }
        else
        {
            for (uint32_t i = 0; i < matchCount; ++i)
            {
                std::cerr << " [0x" << std::hex << matches[i].addr
                          << "]=0x" << matches[i].value
                          << (matches[i].aliasOnly ? "(alias)" : "(exact)");
            }
            std::cerr << std::dec;
        }
        std::cerr << std::endl;
#endif
    }

    // 0x83 FindAddress:
    // - a0: table start (inclusive)
    // - a1: table end (exclusive)
    // - a2: target address to locate inside the table (word entries)
    // Returns the guest address of the matching word entry, or 0 if not found.
    void FindAddress(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;

        constexpr uint32_t kFindAddressWordSamples = 8u;
        constexpr uint32_t kFindAddressMatchSamples = 4u;

        const uint32_t originalStart = getRegU32(ctx, 4);
        const uint32_t originalEnd = getRegU32(ctx, 5);
        const uint32_t target = getRegU32(ctx, 6);
        const uint32_t targetNorm = normalizeKernelAlias(target);
        const uint32_t callerPc = ctx->pc;

        uint32_t start = originalStart;
        uint32_t end = originalEnd;

        // Word-scan semantics: align the search window to uint32 boundaries.
        start = (start + 3u) & ~0x3u;
        end &= ~0x3u;

        if (start >= end)
        {
            logFindAddressDiagnostics(callerPc,
                                      originalStart,
                                      originalEnd,
                                      start,
                                      end,
                                      target,
                                      targetNorm,
                                      false,
                                      0u,
                                      0u,
                                      true,
                                      false,
                                      0u,
                                      nullptr,
                                      0u,
                                      nullptr,
                                      0u,
                                      nullptr,
                                      0u);
            setReturnU32(ctx, 0u);
            return;
        }

        FindAddressWordSample firstWords[kFindAddressWordSamples]{};
        FindAddressWordSample nonZeroWords[kFindAddressWordSamples]{};
        FindAddressMatchSample matches[kFindAddressMatchSamples]{};
        uint32_t firstWordCount = 0u;
        uint32_t nonZeroWordCount = 0u;
        uint32_t matchCount = 0u;
        uint32_t scannedWords = 0u;
        uint32_t resultAddr = 0u;
        uint32_t abortedAddr = 0u;
        bool aborted = false;
        bool allZero = true;
        bool foundMatch = false;

        for (uint32_t addr = start; addr < end; addr += sizeof(uint32_t))
        {
            const uint8_t *entryPtr = getConstMemPtr(rdram, addr);
            if (!entryPtr)
            {
                aborted = true;
                abortedAddr = addr;
                break;
            }

            uint32_t entry = 0;
            std::memcpy(&entry, entryPtr, sizeof(entry));
            ++scannedWords;

            if (firstWordCount < kFindAddressWordSamples)
            {
                firstWords[firstWordCount++] = {addr, entry};
            }

            if (entry != 0u)
            {
                allZero = false;
                if (nonZeroWordCount < kFindAddressWordSamples)
                {
                    nonZeroWords[nonZeroWordCount++] = {addr, entry};
                }
            }

            const bool exactMatch = (entry == target);
            const bool aliasMatch = !exactMatch && (normalizeKernelAlias(entry) == targetNorm);
            if (exactMatch || aliasMatch)
            {
                if (!foundMatch)
                {
                    resultAddr = addr;
                    foundMatch = true;
                }
                if (matchCount < kFindAddressMatchSamples)
                {
                    matches[matchCount++] = {addr, entry, aliasMatch};
                }
            }
        }

        logFindAddressDiagnostics(callerPc,
                                  originalStart,
                                  originalEnd,
                                  start,
                                  end,
                                  target,
                                  targetNorm,
                                  foundMatch,
                                  resultAddr,
                                  scannedWords,
                                  allZero,
                                  aborted,
                                  abortedAddr,
                                  firstWords,
                                  firstWordCount,
                                  nonZeroWords,
                                  nonZeroWordCount,
                                  matches,
                                  matchCount);

        setReturnU32(ctx, resultAddr);
    }

    // QueryBootMode (stub): return 0 for now
    void QueryBootMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t mode = getRegU32(ctx, 4);
        ensureBootModeTable(rdram);
        uint32_t addr = 0;
        {
            std::lock_guard<std::mutex> lock(g_bootmode_mutex);
            auto it = g_bootmode_addresses.find(static_cast<uint8_t>(mode));
            if (it != g_bootmode_addresses.end())
                addr = it->second;
        }
        setReturnU32(ctx, addr);
    }

    // GetThreadTLS (stub): return 0
    void GetThreadTLS(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        EeScheduler &ee = runtime->eeScheduler();
        ee.bindMainContextForSyscall(*ctx, rdram);
        GuestThread *info = ee.currentThread();
        if (!info)
        {
            setReturnU32(ctx, 0);
            return;
        }

        if (info->tlsBase == 0)
        {
            info->tlsBase = allocTlsAddr(rdram);
        }

        setReturnU32(ctx, info->tlsBase);
    }

    void Copy(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t dest = getRegU32(ctx, 4);
        const uint32_t src = getRegU32(ctx, 5);
        const uint32_t size = getRegU32(ctx, 6);

        if (rdram && size > 0)
        {
            uint8_t *destPtr = getMemPtr(rdram, dest);
            const uint8_t *srcPtr = getConstMemPtr(rdram, src);
            if (destPtr && srcPtr)
            {
                ps2TraceGuestRangeWrite(rdram, dest, size, "syscallCopy", ctx);
                std::memcpy(destPtr, srcPtr, size);
            }
        }
        setReturnS32(ctx, 0);
    }

    void GetEntryAddress(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t syscallNum = getRegU32(ctx, 4);

        const uint32_t entryAddr = kGuestSyscallTableGuestBase + (syscallNum * 4u);
        uint32_t handler = 0;
        if (const uint8_t *ptr = getConstMemPtr(rdram, entryAddr))
        {
            std::memcpy(&handler, ptr, sizeof(handler));
        }
        setReturnU32(ctx, handler);
    }

    // 0x74 RegisterExitHandler (stub): return 0
    void RegisterExitHandler(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t func = getRegU32(ctx, 4);
        uint32_t arg = getRegU32(ctx, 5);
        if (func == 0)
        {
            setReturnS32(ctx, -1);
            return;
        }

        EeScheduler &ee = runtime->eeScheduler();
        ee.bindMainContextForSyscall(*ctx, rdram);
        const int tid = ee.currentThreadId();
        runtime->addEeExitHandler(tid, func, arg);

        setReturnS32(ctx, 0);
    }
}
