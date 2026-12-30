// ReUnite, GPL-3.0. SDK functions of a game bound to the runtime's HLE handlers by address (each game's table:
// games/<game>/src/hle_bindings.cpp).
#pragma once

#include <cstdint>
#include <span>
#include <string_view>

class PS2Runtime;

namespace reunite
{
    // One SDK function of the game's executable, replaced by a runtime handler. Every address must be a `verified` row
    // of the game's SDK map with the same name (games/<game>/recomp/<game>_sdk.csv; tools/check_hle_bindings.py).
    struct HleBinding
    {
        uint32_t address;
        std::string_view name;    // the SDK function at that address
        std::string_view handler; // the runtime handler, a name from the runtime's syscall or stub list
        std::string_view why;
    };

    // Replaces the game's SDK library functions the runtime models at the SDK boundary (SIF command and RPC, IOP heap,
    // loadfile, fileio, the libcdvd entry points) with the runtime's handlers. Everything below them (the kernel
    // syscalls) and everything else in the SDK stays recompiled. Returns false when the table and the recompiled code
    // disagree (an address with no recompiled function, or a handler the runtime does not have): that is a bug in the
    // table, not something to run past. The table must outlive the runtime.
    //
    // REUNITE_HLE_SKIP=name,name leaves those functions recompiled (debugging); REUNITE_HLE_LOG=1 logs every bound call.
    bool installHleBindings(PS2Runtime &runtime, std::span<const HleBinding> bindings);
}
