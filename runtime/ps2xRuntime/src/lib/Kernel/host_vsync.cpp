// Modified by ReUnite (2026-10-24): variable-refresh detection (one-second periods and the monitor's mode rate) for the vblank lock.
// Host display timing for EeScheduler's vblank lock (PS2X_VSYNC_LOCK, docs/PROGRESS.md §67). Kept out of
// EeScheduler.cpp so <windows.h> stays out of it.
//
// A small thread waits for the vertical blank of the monitor the game window is on (D3DKMTWaitForVerticalBlankEvent,
// per display source) and records when it happened and the measured refresh period. DwmGetCompositionTimingInfo is no
// use with monitors of different rates: with a 60 Hz and a 75 Hz monitor it reports the 75 Hz one.
//
// On a variable-refresh display (G-Sync / FreeSync) the vertical blank follows whatever is being presented, so the
// measured period wanders (239, 183, 176, 122 Hz within one run on a 240 Hz G-Sync monitor) and a lock to it would
// chase its own presents. The thread also measures the period over one-second windows and reads the monitor's mode
// rate (EnumDisplaySettings): a fixed-refresh panel scans at its mode rate with the one-second periods within 0.1%,
// a variable one is off its mode rate or spreads (ps2xHostVsyncVariable).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace
{
    std::atomic<void *> g_window{nullptr};
    std::atomic<int64_t> g_lastVblankNs{0};   // steady_clock time since epoch
    std::atomic<int64_t> g_periodNs{0};       // measured refresh period (smoothed)
    std::atomic<bool> g_threadStarted{false};
    // Variable-refresh detection: the shortest and longest of the last kWindows one-second periods (each the span of a
    // window divided by its vblank count, so a timestamp's jitter is averaged away), the monitor's mode rate, and when
    // the windows last disagreed (ps2xHostVsyncVariable stays true for a while after that).
    constexpr size_t kWindows = 6;
    std::atomic<int64_t> g_windowMinNs{0};
    std::atomic<int64_t> g_windowMaxNs{0};
    std::atomic<uint32_t> g_modeHz{0};        // dmDisplayFrequency of the monitor's current mode, 0 = unknown
    std::atomic<int64_t> g_lastVariationNs{0};

    int64_t steadyNs()
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

#if defined(_WIN32)
    // d3dkmthk.h (user-mode subset), resolved from gdi32 at run time.
    using D3DKMT_HANDLE = UINT;
    struct D3DKMT_OPENADAPTERFROMHDC
    {
        HDC hDc;
        D3DKMT_HANDLE hAdapter;
        LUID AdapterLuid;
        UINT VidPnSourceId;
    };
    struct D3DKMT_WAITFORVERTICALBLANKEVENT
    {
        D3DKMT_HANDLE hAdapter;
        D3DKMT_HANDLE hDevice;
        UINT VidPnSourceId;
    };
    struct D3DKMT_CLOSEADAPTER
    {
        D3DKMT_HANDLE hAdapter;
    };
    using OpenAdapterFromHdcFn = LONG(APIENTRY *)(D3DKMT_OPENADAPTERFROMHDC *);
    using WaitForVerticalBlankEventFn = LONG(APIENTRY *)(const D3DKMT_WAITFORVERTICALBLANKEVENT *);
    using CloseAdapterFn = LONG(APIENTRY *)(const D3DKMT_CLOSEADAPTER *);

    void vblankThread()
    {
        SetThreadDescription(GetCurrentThread(), L"VsyncThread");
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
        auto openAdapter = gdi ? reinterpret_cast<OpenAdapterFromHdcFn>(GetProcAddress(gdi, "D3DKMTOpenAdapterFromHdc")) : nullptr;
        auto waitVblank = gdi ? reinterpret_cast<WaitForVerticalBlankEventFn>(GetProcAddress(gdi, "D3DKMTWaitForVerticalBlankEvent")) : nullptr;
        auto closeAdapter = gdi ? reinterpret_cast<CloseAdapterFn>(GetProcAddress(gdi, "D3DKMTCloseAdapter")) : nullptr;
        if (!openAdapter || !waitVblank || !closeAdapter)
        {
            std::fprintf(stderr, "[vsync-lock] D3DKMT vblank API unavailable; not locked\n");
            return;
        }
        HMONITOR monitor = nullptr;
        D3DKMT_OPENADAPTERFROMHDC adapter{};
        bool open = false;
        int64_t previous = 0;
        uint32_t sinceCheck = 0u;
        // One-second windows of the measured period (see the header).
        int64_t windowFirst = 0;
        uint32_t windowCount = 0u;
        int64_t windows[kWindows] = {};
        size_t windowNext = 0u;
        size_t windowsFilled = 0u;
        for (;;)
        {
            // Follow the window to whichever monitor it is on (checked about once a second).
            if (!open || ++sinceCheck >= 60u)
            {
                sinceCheck = 0u;
                HWND window = static_cast<HWND>(g_window.load(std::memory_order_acquire));
                HMONITOR current = window ? MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY)
                                          : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
                if (current != monitor || !open)
                {
                    if (open)
                    {
                        const D3DKMT_CLOSEADAPTER close{adapter.hAdapter};
                        closeAdapter(&close);
                        open = false;
                    }
                    MONITORINFOEXW info{};
                    info.cbSize = sizeof(info);
                    uint32_t modeHz = 0u;
                    if (GetMonitorInfoW(current, &info))
                    {
                        adapter = {};
                        adapter.hDc = CreateDCW(info.szDevice, nullptr, nullptr, nullptr);
                        if (adapter.hDc)
                        {
                            open = openAdapter(&adapter) >= 0;
                            DeleteDC(adapter.hDc);
                        }
                        DEVMODEW mode{};
                        mode.dmSize = sizeof(mode);
                        if (EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1u)
                            modeHz = mode.dmDisplayFrequency; // 0 or 1 mean "hardware default"
                    }
                    monitor = current;
                    previous = 0;
                    g_periodNs.store(0, std::memory_order_release);
                    windowFirst = 0;
                    windowCount = 0u;
                    windowsFilled = 0u;
                    windowNext = 0u;
                    g_windowMinNs.store(0, std::memory_order_release);
                    g_windowMaxNs.store(0, std::memory_order_release);
                    g_modeHz.store(modeHz, std::memory_order_release);
                }
            }
            if (!open)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }
            const D3DKMT_WAITFORVERTICALBLANKEVENT wait{adapter.hAdapter, 0u, adapter.VidPnSourceId};
            if (waitVblank(&wait) < 0)
            {
                const D3DKMT_CLOSEADAPTER close{adapter.hAdapter};
                closeAdapter(&close);
                open = false;
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }
            const int64_t now = steadyNs();
            g_lastVblankNs.store(now, std::memory_order_release);
            if (previous != 0)
            {
                const int64_t interval = now - previous;
                const int64_t period = g_periodNs.load(std::memory_order_relaxed);
                // Smoothed period; intervals off by more than 25% (a missed wakeup) are ignored.
                if (period == 0)
                    g_periodNs.store(interval, std::memory_order_release);
                else if (interval > period * 3 / 4 && interval < period * 5 / 4)
                    g_periodNs.store(period + (interval - period) / 32, std::memory_order_release);
            }
            previous = now;
            // The one-second windows.
            if (windowFirst == 0)
            {
                windowFirst = now;
                windowCount = 1u;
            }
            else if (++windowCount >= 2u && now - windowFirst >= 1000000000)
            {
                windows[windowNext] = (now - windowFirst) / (windowCount - 1u);
                windowNext = (windowNext + 1u) % kWindows;
                windowsFilled = std::min(windowsFilled + 1u, kWindows);
                if (windowsFilled >= 3u) // published once three windows can be compared
                {
                    int64_t lo = windows[0], hi = windows[0];
                    for (size_t i = 1; i < windowsFilled; ++i)
                    {
                        lo = std::min(lo, windows[i]);
                        hi = std::max(hi, windows[i]);
                    }
                    g_windowMinNs.store(lo, std::memory_order_release);
                    g_windowMaxNs.store(hi, std::memory_order_release);
                }
                windowFirst = now;
                windowCount = 1u;
            }
        }
    }
#endif
}

// Whether the game window's monitor is running at a variable refresh rate: its one-second periods spread by more than
// 0.5%, or the measured rate is more than 2.5% off the mode's rate (a fixed panel scans at its mode rate). Stays true
// for 15 s after the last such observation, so a rate that settles for a moment does not re-engage the lock. Reports
// the slowest and fastest one-second rates and the mode rate (0 = unknown) for the message. Until three one-second
// windows exist it returns false with *minHz = *maxHz = 0 ("not measured yet").
bool ps2xHostVsyncVariable(double *minHz, double *maxHz, uint32_t *modeHz) noexcept
{
    const int64_t lo = g_windowMinNs.load(std::memory_order_acquire);
    const int64_t hi = g_windowMaxNs.load(std::memory_order_acquire);
    const uint32_t mode = g_modeHz.load(std::memory_order_acquire);
    if (modeHz)
        *modeHz = mode;
    if (lo <= 0 || hi <= 0)
    {
        if (minHz)
            *minHz = 0.0;
        if (maxHz)
            *maxHz = 0.0;
        return false;
    }
    if (minHz)
        *minHz = 1e9 / static_cast<double>(hi);
    if (maxHz)
        *maxHz = 1e9 / static_cast<double>(lo);
    bool variable = (hi - lo) * 1000 > lo * 5; // spread above 0.5%
    if (mode != 0u)
    {
        const double measuredHz = 2e9 / static_cast<double>(lo + hi);
        if (std::abs(measuredHz - static_cast<double>(mode)) > static_cast<double>(mode) * 0.025)
            variable = true;
    }
    const int64_t now = steadyNs();
    if (variable)
        g_lastVariationNs.store(now, std::memory_order_release);
    else
    {
        const int64_t last = g_lastVariationNs.load(std::memory_order_acquire);
        variable = last != 0 && now - last < 15000000000;
    }
    return variable;
}

// The game window, so the vblank thread follows the monitor it is on (ps2_runtime.cpp, after InitWindow).
void ps2xHostVsyncSetWindow(void *window) noexcept
{
    g_window.store(window, std::memory_order_release);
}

// The last vblank of the game window's monitor and its refresh period, on the steady_clock time base. Returns false
// while there is no recent measurement (thread starting, monitor switch, no D3DKMT).
bool ps2xHostVsync(std::chrono::steady_clock::time_point &lastVblank, std::chrono::nanoseconds &period) noexcept
{
#if defined(_WIN32)
    if (!g_threadStarted.exchange(true))
        std::thread(vblankThread).detach();
    const int64_t last = g_lastVblankNs.load(std::memory_order_acquire);
    const int64_t periodNs = g_periodNs.load(std::memory_order_acquire);
    if (last == 0 || periodNs == 0 || steadyNs() - last > 100000000)
        return false;
    lastVblank = std::chrono::steady_clock::time_point(std::chrono::nanoseconds(last));
    period = std::chrono::nanoseconds(periodNs);
    // PS2X_VSYNC_TEST_MULTIPLY=<n> (tests): report an n times faster display (60 Hz -> 120/240 Hz) with vblanks between
    // the real ones, to exercise the lock's multiple-of-60 path on a 60 Hz monitor.
    static const int64_t multiply = []
    {
        const char *value = std::getenv("PS2X_VSYNC_TEST_MULTIPLY");
        return value ? std::max<int64_t>(1, std::atoll(value)) : 1;
    }();
    if (multiply > 1)
    {
        period = std::chrono::nanoseconds(periodNs / multiply);
        lastVblank += period * ((steadyNs() - last) / period.count());
    }
    return true;
#else
    (void)lastVblank;
    (void)period;
    return false;
#endif
}
