// Added by ReUnite (2026-10-24): the emulated vblank at a multiple of the CRT mode's field rate, changeable while the
// game runs. Not part of the generated code's precompiled headers.
// Modified by ReUnite (2026-11-21): the adaptive cap (setAdaptive, fieldStarted) keeps a raised rate at real-time speed.
#pragma once

#include <chrono>

class PS2Runtime;

namespace ps2x::vblank
{
    // The emulated vblank runs at `multiplier` (1 to 4.5, fractions allowed) times the field rate of the CRT mode the
    // game selected with SetGsCrt: 2 and 4 give 120 and 240 vblanks a second for NTSC, 2.5 gives 150. The INTC
    // VBON/VBOF interrupts, the GS CSR vsync bit, the kernel's vsync counters and the host present follow it; the
    // H-BLANK timer clock and the IOP's own vblank keep the mode's rate. Takes effect at the next vblank (the scheduler
    // reads the period when it schedules one). PS2X_VBLANK_MULTIPLIER=<1..4.5> is the initial value (default 1).
    // Callable from any thread; a port's frame hook (ps2x::pnach::addFrameHook) can switch it per game state.
    void setMultiplier(PS2Runtime &runtime, double multiplier) noexcept;
    [[nodiscard]] double multiplier() noexcept;

    // Adaptive cap. A vblank that comes later than its deadline because the EE or the
    // VU/GIF/GS workers have not finished the frame (MTVU: the vblank waits for them) re-anchors after a short catch-up,
    // so emulated time, the game's clock and the IOP's sound with it, falls behind real time: a 240 Hz vblank the
    // renderer can only finish 140 times a second runs the whole game at 58% speed. With the cap on, a multiplier
    // above 1 is held to what the machine sustains: when more than 1% of two seconds' real time (of one second's when
    // more than 3%, of half a second's when more than 10%) is lost to late vblanks, the rate goes back to the highest
    // one that held in the last 30 s, or else down by the share lost (more than 10%) or by 10%; after four seconds
    // without loss it tries 2% higher (not above 99% of a rate that failed in the last 30 s) up to the requested one.
    // Hitches (a vblank more than a field late: a shader compile, a disc read) do not count. Never below the mode's
    // rate. PS2X_VBLANK_ADAPTIVE=1 is the initial state (default off); PS2X_VBLANK_ADAPTIVE_LOG=1 also logs every
    // step up.
    void setAdaptive(bool enabled) noexcept;
    [[nodiscard]] bool adaptive() noexcept;
    // The multiplier in effect: multiplier() under the cap.
    [[nodiscard]] double effectiveMultiplier() noexcept;
    // The scheduler, at each vblank (EE thread): when it fires and how much real time it lost (lateness past the
    // catch-up the scheduler allows). May change the period of the next vblank.
    void fieldStarted(PS2Runtime &runtime, std::chrono::steady_clock::time_point start,
                      std::chrono::steady_clock::duration lost) noexcept;
}
