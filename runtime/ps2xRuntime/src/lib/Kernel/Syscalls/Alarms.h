// Added by ReUnite (2026-10-23): the EE kernel alarms with the semantics of libkernl's InitAlarm patch.
// Not part of the generated code's precompiled headers.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace ps2x::state
{
    class Writer;
    class Reader;
}

namespace ps2x::alarms
{
    // SetAlarm / iSetAlarm (syscalls 0x18, 0x1E, 0xFC, 0xFE): schedules `handler(id, target, arg)` after `ticks` of
    // timer 3 (H-BLANK). Returns the alarm id (0-63) or -1 when the table is full. `gp` is the caller's gp, which the
    // callback runs with.
    int32_t set(PS2Runtime &runtime, uint32_t ticks, uint32_t handler, uint32_t arg, uint32_t gp);

    // ReleaseAlarm / iReleaseAlarm (0x19, 0x1F, 0xFD, 0xFF): returns the timer-3 ticks elapsed since the SetAlarm, or
    // -1 when the id is unknown or the alarm's compare has already fired.
    int32_t release(PS2Runtime &runtime, uint32_t id);

    // The kernel dispatcher took INTC 12 (timer-3 compare). Runs the service installed at kernel table slot 0x12C:
    // acknowledges INTC_STAT.TIM3, fires the due alarms as guest invocations and re-arms the timer when the last
    // callback has completed. Returns false, leaving the interrupt latched, when the service is still in progress
    // (it runs with interrupts disabled on a console); it is then taken when the service ends. EE executor only.
    bool onTimer3Interrupt(PS2Runtime &runtime);

    void reset();
    void save(ps2x::state::Writer &out);
    void load(ps2x::state::Reader &in);
}
