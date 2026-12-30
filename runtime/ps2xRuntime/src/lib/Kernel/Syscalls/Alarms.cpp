// Added by ReUnite (2026-10-23): the EE kernel alarms with the semantics of libkernl's InitAlarm patch.
//
// Modified by ReUnite (2026-10-30): PS2X_ALARM_LOG traces SetAlarm/ReleaseAlarm/firing with the calling EE thread.
//
// This game's libkernl (SDK 3.0.2) replaces the kernel's alarms: at start-up InitAlarm (0x3428D8) copies its own
// implementation into kernel RAM (0x740 bytes from .data 0x4096F8 to 0x80076000, a callback trampoline to 0x82000)
// and points syscalls 0xFC/0xFE (SetAlarm), 0xFD/0xFF (ReleaseAlarm), the INTC 12 slot (0x12C) and syscall 8 at it.
// That code is not in the ELF's text, so the recompiler never translated it, and the runtime, being the kernel,
// serves the same semantics here. Everything below was read from the blob's bytes ( "Kernel patches
// and alarms"; run addresses 0x80076xxx in the comments). ps2sdk's ee/kernel/src/srcfile/src/alarm.c is a C
// reimplementation of the same code and agrees with it, except that it stores the requested ticks where the blob
// stores the counter value, which changes what ReleaseAlarm returns.
//
// The model drives the emulated timer 3 through its registers exactly as the blob does (COMP = first target,
// MODE = 0x583 to arm, 0x483/0x83 to disarm), so T3_MODE.CMPE, which InitAlarm tests before installing the patch,
// and T3_COMP, which ReleaseAlarm compares, read as on a console.
#include "Common.h"
#include "Alarms.h"
#include "runtime/ee_scheduler.h"
#include "ps2x/state_io.h"

#include <array>
#include <cstdlib>
#include <iostream>
#include <type_traits>
#include <unordered_set>

namespace
{
    constexpr uint32_t kT3Count = 0x10001800u;
    constexpr uint32_t kT3Mode = 0x10001810u;
    constexpr uint32_t kT3Comp = 0x10001820u;
    constexpr uint32_t kIntcStat = 0x1000F000u;
    constexpr uint32_t kIntcTim3 = 1u << 12;

    // T3_MODE values the blob writes: CLKS = 3 (H-BLANK), CUE, and CMPE / EQUF-clear as noted.
    constexpr uint32_t kModeArmed = 0x583u;    // CUE | CMPE, EQUF cleared: SetupTIM3 (0x80076460)
    constexpr uint32_t kModeIdleAcked = 0x483u; // CUE, EQUF cleared: the service found nothing left to arm
    constexpr uint32_t kModeIdle = 0x83u;       // CUE: ReleaseAlarm removed the last alarm

    constexpr int32_t kMaxAlarms = 64;

    // One entry of the blob's table at 0x80076740 (20 bytes).
    struct Entry
    {
        uint16_t target = 0;  // T3_COUNT value the alarm fires at
        uint16_t start = 0;   // T3_COUNT when SetAlarm ran (ReleaseAlarm's return value is measured from it)
        int32_t id = 0;
        uint32_t handler = 0;
        uint32_t arg = 0;
        uint32_t gp = 0;
    };

    struct State
    {
        int32_t count = 0;                        // 0x80076700
        uint64_t inUse = 0;                       // 0x80076708: bit n set while id n is allocated
        std::array<Entry, kMaxAlarms> alarms{};   // 0x80076740, sorted by firing order
        // The service (INTC 12) in progress: the blob runs it with interrupts disabled, so a compare that fires
        // meanwhile stays latched in INTC_STAT and is taken after the service's `ei`.
        bool servicing = false;
        bool interruptWhileServicing = false;
        uint16_t firedTarget = 0; // the target of the entry the service is firing (and of the ones that follow it)
    };
    static_assert(std::is_trivially_copyable_v<State>, "saved as raw bytes");

    State g_alarms; // EE executor thread only

    // PS2X_ALARM_LOG=1: every SetAlarm, ReleaseAlarm and firing, with the EE thread that made the call (diagnostics;
    // the owner thread of each id is kept outside State so savestates keep their layout).
    std::array<int, kMaxAlarms> g_owner{};

    bool alarmLog()
    {
        static const bool enabled = []
        {
            const char *value = std::getenv("PS2X_ALARM_LOG");
            return value && *value == '1';
        }();
        return enabled;
    }

    void ackTim3(PS2Runtime &runtime)
    {
        runtime.memory().writeIORegister(kIntcStat, kIntcTim3); // W1C
    }

    uint32_t readTimer(PS2Runtime &runtime, uint32_t address)
    {
        return runtime.memory().readIORegister(address);
    }

    void writeTimer(PS2Runtime &runtime, uint32_t address, uint32_t value)
    {
        runtime.memory().writeIORegister(address, value);
    }

    // 0x80076460 SetupTIM3(target): T3_COMP = target, then T3_MODE = 0x583.
    void setupTim3(PS2Runtime &runtime, uint16_t target)
    {
        writeTimer(runtime, kT3Comp, target);
        writeTimer(runtime, kT3Mode, kModeArmed);
    }

    // 0x80076038 CalculateTimeDiff(t1, t2): t2 lifted past t1 on the 16-bit wrap.
    uint32_t timeDiff(uint32_t t1, uint32_t t2)
    {
        return t2 < t1 ? (t2 | 0x10000u) : t2;
    }

    // Unlinks alarms[index]: the entries above it move down, the count drops and the id is freed. Nothing is written
    // to the vacated slot, so with index 0 and a count of 1 alarms[0] keeps the removed entry (ReleaseAlarm relies on
    // that, see below).
    Entry removeAt(State &s, int32_t index)
    {
        const Entry removed = s.alarms[static_cast<size_t>(index)];
        for (int32_t i = index + 1; i < s.count; ++i)
        {
            s.alarms[static_cast<size_t>(i - 1)] = s.alarms[static_cast<size_t>(i)];
        }
        --s.count;
        if (removed.id >= 0 && removed.id < kMaxAlarms)
        {
            s.inUse &= ~(1ull << removed.id);
        }
        return removed;
    }

    void warnMissingHandler(uint32_t handler)
    {
        static std::unordered_set<uint32_t> warned;
        if (warned.insert(handler).second)
        {
            std::cerr << "[EE alarm] callback 0x" << std::hex << handler << std::dec
                      << " is not recompiled code; it will not run" << std::endl;
        }
    }

    void fireNext(PS2Runtime &runtime);

    // The end of the service (0x8007660C-0x80076638): disarm when nothing is left, else re-arm on the new first entry,
    // then `ei`, which lets a compare that fired during the service through.
    void endService(PS2Runtime &runtime)
    {
        State &s = g_alarms;
        if (s.count <= 0)
        {
            writeTimer(runtime, kT3Mode, kModeIdleAcked);
        }
        else
        {
            setupTim3(runtime, s.alarms[0].target);
        }
        s.servicing = false;
        if (s.interruptWhileServicing)
        {
            s.interruptWhileServicing = false;
            ps2x::alarms::onTimer3Interrupt(runtime);
        }
    }

    // Phase 2 of the service (0x8007651C-0x80076608), one entry per step: while the first entry has the target that
    // fired, unlink it (count, shift, id bit: all before the callback), restore the SetAlarm caller's gp and call
    // handler(id, target, arg) in user mode. The loop condition is re-read after each callback, so a callback that
    // sets or releases alarms changes what fires next, as on a console.
    void fireNext(PS2Runtime &runtime)
    {
        State &s = g_alarms;
        if (s.count <= 0 || s.alarms[0].target != s.firedTarget)
        {
            endService(runtime);
            return;
        }
        const Entry entry = removeAt(s, 0);
        if (alarmLog())
        {
            std::cerr << "[EE alarm] fire id " << entry.id << " target 0x" << std::hex << entry.target << " handler 0x"
                      << entry.handler << " arg 0x" << entry.arg << std::dec << " (set by thread "
                      << g_owner[static_cast<size_t>(entry.id) % g_owner.size()] << ", "
                      << s.count << " left)" << std::endl;
        }
        if (!runtime.hasFunction(entry.handler))
        {
            warnMissingHandler(entry.handler);
        }
        GuestInvocation invocation{};
        invocation.kind = GuestInvocationKind::Alarm;
        invocation.context.pc = entry.handler;
        SET_GPR_U32(&invocation.context, 4, static_cast<uint32_t>(entry.id));
        SET_GPR_U32(&invocation.context, 5, static_cast<uint32_t>(entry.target));
        SET_GPR_U32(&invocation.context, 6, entry.arg);
        SET_GPR_U32(&invocation.context, 28, entry.gp);
        SET_GPR_U32(&invocation.context, 29, 0u); // the scheduler's callback stack (the blob uses 0x81FC0)
        SET_GPR_U32(&invocation.context, 31, 0u);
        invocation.onComplete = [rt = &runtime](const R5900Context &, R5900Context &)
        {
            fireNext(*rt);
        };
        runtime.eeScheduler().queueInvocation(std::move(invocation));
    }

    // The service at slot 0x12C (0x80076488), entered with INTC_STAT.TIM3 acknowledged.
    void startService(PS2Runtime &runtime)
    {
        State &s = g_alarms;
        s.servicing = true;
        s.interruptWhileServicing = false;
        if (s.count <= 0)
        {
            // The blob does not check: it would drive its count to -1 and call whatever alarms[0] holds. The
            // emulated timer only raises the compare while an alarm is armed, so this is not expected; disarm.
            static bool warned = false;
            if (!warned)
            {
                warned = true;
                std::cerr << "[EE alarm] timer-3 compare with no alarm pending" << std::endl;
            }
            endService(runtime);
            return;
        }
        // Phase 1 (0x800764C0-0x800764F0): arm the timer for the first entry whose target differs from the first
        // entry's, before any callback runs. Nothing is written when every entry shares the target.
        for (int32_t i = 0; i < s.count; ++i)
        {
            if (s.alarms[static_cast<size_t>(i)].target != s.alarms[0].target)
            {
                setupTim3(runtime, s.alarms[static_cast<size_t>(i)].target);
                break;
            }
        }
        s.firedTarget = s.alarms[0].target;
        fireNext(runtime);
    }
}

namespace ps2x::alarms
{
    // 0x80076440 SetAlarm -> 0x80076160 SetAlarmInternal.
    int32_t set(PS2Runtime &runtime, uint32_t ticksArg, uint32_t handler, uint32_t arg, uint32_t gp)
    {
        State &s = g_alarms;
        const uint32_t ticks = ticksArg & 0xFFFFu;                 // 0x8007644C, 0x8007618C
        const uint32_t now = readTimer(runtime, kT3Count) & 0xFFFFu; // 0x800761A4
        if (s.count >= kMaxAlarms)                                 // 0x800761A8
        {
            return -1;
        }
        int32_t id = -1;
        for (int32_t bit = 0; bit < kMaxAlarms; ++bit)             // 0x800761D0: first clear bit
        {
            if ((s.inUse & (1ull << bit)) == 0u)
            {
                id = bit;
                break;
            }
        }
        if (id < 0)
        {
            return -1;
        }
        s.inUse |= 1ull << id;                                     // 0x800761CC, before the insertion
        const uint32_t target32 = ticks + now;                     // 0x800761B0 (not masked; the entry keeps 16 bits)

        // 0x80076058 InsertAlarm: before the first entry farther from `now` than `ticks` (a strict compare, so after
        // the entries at the same distance).
        int32_t position = s.count;
        for (int32_t i = 0; i < s.count; ++i)
        {
            if (target32 < timeDiff(now, s.alarms[static_cast<size_t>(i)].target))
            {
                position = i;
                break;
            }
        }
        for (int32_t i = s.count; i > position; --i)
        {
            s.alarms[static_cast<size_t>(i)] = s.alarms[static_cast<size_t>(i - 1)];
        }
        Entry &entry = s.alarms[static_cast<size_t>(position)];
        entry.target = static_cast<uint16_t>(target32);
        entry.start = static_cast<uint16_t>(now);
        entry.id = id;
        entry.handler = handler;
        entry.arg = arg;
        entry.gp = gp;
        ++s.count;                                                 // 0x80076268
        setupTim3(runtime, s.alarms[0].target);                    // 0x80076258: always, whatever the position
        g_owner[static_cast<size_t>(id)] = runtime.eeScheduler().currentThreadId();
        if (alarmLog())
        {
            std::cerr << "[EE alarm] set id " << id << " by thread " << g_owner[static_cast<size_t>(id)] << ": " << ticks
                      << " ticks, now 0x" << std::hex << now << " target 0x" << entry.target << " handler 0x" << handler
                      << " arg 0x" << arg << std::dec << " (" << s.count << " pending)" << std::endl;
        }
        return id;                                                 // 0x8007626C
    }

    // 0x800762A0 ReleaseAlarm(id).
    int32_t release(PS2Runtime &runtime, uint32_t idArg)
    {
        State &s = g_alarms;
        const int32_t id = static_cast<int32_t>(idArg);
        const int thread = runtime.eeScheduler().currentThreadId();
        if (s.count <= 0)                                          // 0x800762C0
        {
            if (alarmLog())
                std::cerr << "[EE alarm] release id " << id << " by thread " << thread << ": none pending" << std::endl;
            return -1;
        }
        int32_t index = -1;
        for (int32_t i = 0; i < s.count; ++i)                      // 0x800762D8: the first entry with this id
        {
            if (s.alarms[static_cast<size_t>(i)].id == id)
            {
                index = i;
                break;
            }
        }
        if (index < 0)
        {
            if (alarmLog())
                std::cerr << "[EE alarm] release id " << id << " by thread " << thread << ": not pending" << std::endl;
            return -1;
        }
        const Entry entry = s.alarms[static_cast<size_t>(index)];
        if (alarmLog())
        {
            const int owner = g_owner[static_cast<size_t>(id) % g_owner.size()];
            std::cerr << "[EE alarm] release id " << id << " by thread " << thread << ": removes the alarm set by thread "
                      << owner << " (arg 0x" << std::hex << entry.arg << std::dec << ")"
                      << (owner != thread ? " ANOTHER THREAD'S ALARM" : "") << std::endl;
        }
        // 0x800762F0-0x8007631C: firing now, i.e. this entry's compare has fired and the service has not taken it.
        if (entry.target == (readTimer(runtime, kT3Comp) & 0xFFFFu) &&
            (readTimer(runtime, kIntcStat) & kIntcTim3) != 0u)
        {
            return -1;
        }
        removeAt(s, index);                                        // 0x80076350-0x800763D4
        if (index == 0)
        {
            // 0x800763D8: re-arm on the new first entry. With the table now empty alarms[0] still holds the removed
            // entry, so COMP is rewritten with its target before the timer is disarmed below.
            setupTim3(runtime, s.alarms[0].target);
        }
        if (s.count == 0)
        {
            writeTimer(runtime, kT3Mode, kModeIdle);               // 0x800763E8
        }
        const uint32_t now = readTimer(runtime, kT3Count) & 0xFFFFu;
        // 0x800763F8-0x80076410: the ticks elapsed since SetAlarm, (T3_COUNT - start) & 0xFFFF.
        return static_cast<int32_t>(timeDiff(entry.start, now) - entry.start);
    }

    bool onTimer3Interrupt(PS2Runtime &runtime)
    {
        State &s = g_alarms;
        if (s.servicing)
        {
            s.interruptWhileServicing = true;
            return false;
        }
        ackTim3(runtime);
        startService(runtime);
        return true;
    }

    void reset()
    {
        g_alarms = State{};
    }

    void save(ps2x::state::Writer &out)
    {
        ps2x::state::field(out, g_alarms);
    }

    void load(ps2x::state::Reader &in)
    {
        ps2x::state::field(in, g_alarms);
        // Queued guest invocations do not survive a savestate with their completion hooks, so a service that was in
        // progress cannot continue its callback chain; the next compare starts a fresh one.
        g_alarms.servicing = false;
        g_alarms.interruptWhileServicing = false;
    }
}
