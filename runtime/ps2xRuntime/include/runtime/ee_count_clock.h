// ReUnite (2026-10-23): the EE's COP0 Count register from the host clock.
#pragma once

#include <cstdint>
#include <mutex>

namespace ps2x
{
    // COP0 Count: on the EE it advances once per CPU cycle at 294.912 MHz, wraps at 2^32, and `mtc0 Count` rebases it.
    // Here it is derived from the host's monotonic clock, as on hardware it is wall time in EE cycles: a slow frame
    // simply yields a bigger delta. The scheduler's own cycle count (`m_eeCycle`) would not do: it moves in steps and
    // tracks real time only to within a field. The game's delta time (`0x395AB0`) and FMOD's microsecond clock
    // (`0x3D3F08`) read Count; with the deltas being signed 32-bit the VBLANK_S accumulator (`0x395B30`) must run at
    // least once per 2^31 ticks (7.28 s), so whoever stops the EE (pause, debugger) must call pause()/resume().
    // One clock for the machine, not per thread. Callable from the EE executor and the debug UI thread.
    class EeCountClock
    {
    public:
        static constexpr uint64_t kTicksPerSecond = 294912000ull;

        EeCountClock();

        // Count = 0 now (power-on; the BIOS-elapsed value a retail game sees is arbitrary, only deltas matter).
        void reset() noexcept;
        [[nodiscard]] uint32_t read() const noexcept;
        void write(uint32_t value) noexcept; // mtc0 Count
        void pause() noexcept;
        void resume() noexcept;
        [[nodiscard]] bool paused() const noexcept;

        // ticks(ns) at exactly 294912000 / 1e9 = 4608 / 15625, in integers without overflow.
        [[nodiscard]] static uint64_t ticksFromNanoseconds(int64_t ns) noexcept;

    private:
        [[nodiscard]] static int64_t nowNanoseconds() noexcept;
        [[nodiscard]] uint32_t readLocked(int64_t now) const noexcept;

        mutable std::mutex m_mutex;
        int64_t m_originNs = 0;     // host time not counted: the start plus every completed pause
        int64_t m_pauseStartNs = 0; // while paused: when the pause began
        uint32_t m_bias = 0u;       // added to the tick count (mtc0 rebases through it)
        bool m_paused = false;
    };
}
