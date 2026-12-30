// ReUnite, GPL-3.0. A minidump of a game's program when it crashes, to read the crash afterwards in a debugger (opt-in,
// for play-throughs and test runs). REUNITE_CRASH_DUMP=1 writes the threads' stacks, the memory they point at and the
// modules' data; REUNITE_CRASH_DUMP=full all of the process's memory (several GB). Windows only.
#pragma once

#include <filesystem>
#include <string_view>

namespace reunite::crashdump
{
    // When REUNITE_CRASH_DUMP is set: an exception no handler takes (on any thread) writes <folder>\<name>-<local
    // time>.dmp and a "[crash]" line to stderr naming the exception, the module and offset it came from and the dump; the
    // process then ends as it would have (Windows Error Reporting still sees the crash). The dump is written by a thread
    // started here, so a crashed thread's broken stack does not stop it. Call it once stderr goes where it will stay.
    void installFromEnvironment(const std::filesystem::path &folder, std::string_view name);

    // A deliberate access violation on a thread of its own, to check the dump: the pad FIFO's "!crash" test command.
    void crashForTest();
}
