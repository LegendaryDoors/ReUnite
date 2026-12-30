// Added by ReUnite (2026-10-23): the CRT mode selected by SetGsCrt and the EE timer H-BLANK clock derived from it.
// Not part of the generated code's precompiled headers.
#pragma once

#include <cstdint>

class PS2Memory;

namespace ps2x::state
{
    class Writer;
    class Reader;
}

namespace ps2x::crt
{
    // SetGsCrt(interlace, mode, field) as the kernel receives it. `mode` uses the kernel's numbering: 0/2 NTSC,
    // 1/3 PAL, 0x1A-0x4B VESA, 0x50 480p, 0x51 1080i, 0x52 720p, 0x53 576p, 0x54 1080p, 0x72/0x82 DVD NTSC,
    // 0x73/0x83 DVD PAL (the table PCSX2 decodes in R5900OpcodeImpl.cpp). Before the game's first SetGsCrt the
    // runtime assumes interlaced NTSC, as PCSX2 does for a fast boot.
    struct Mode
    {
        uint32_t interlace = 1;
        uint32_t mode = 2;
        uint32_t field = 0;
    };

    // A timer clock: `ticks` timer ticks per `cycles` EE cycles (reduced).
    struct TimerClock
    {
        uint64_t ticks = 1;
        uint64_t cycles = 1;
    };

    // The vertical (field) frequency the mode implies, in centihertz (5994 = 59.94 Hz), PCSX2's GetVerticalFrequency.
    [[nodiscard]] uint32_t verticalCentihertz(const Mode &mode) noexcept;

    // The H-BLANK timer clock (timer CLKS = 3) for the mode, as PCSX2 counts it (Counters.cpp vSyncInfoCalc and
    // rcntStartGate): one tick per scanline, scanlines per frame by mode (NTSC 525/526, PAL 625/628, 1080 1125,
    // the others 525) at the mode's frame rate, and twice that in the video modes PCSX2 does not treat as
    // interlaced (VESA, 480p, 576p, 720p, 1080p). Interlaced NTSC: 15,734.25 Hz.
    [[nodiscard]] TimerClock hblankClock(const Mode &mode) noexcept;

    // Records the mode for `memory` and switches its H-BLANK timer clock. The caller sets the emulated vblank period.
    void set(PS2Memory &memory, const Mode &mode) noexcept;
    [[nodiscard]] Mode current(const PS2Memory &memory) noexcept;

    void save(const PS2Memory &memory, ps2x::state::Writer &out);
    void load(PS2Memory &memory, ps2x::state::Reader &in);
}
