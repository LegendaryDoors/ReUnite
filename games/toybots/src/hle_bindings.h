// ReUnite: SDK functions of SLUS-21605 bound to the runtime's HLE handlers by address (src/sdk_bindings.h).
#pragma once

#include "sdk_bindings.h"

namespace reunite::toybots
{
    // Nicktoons: Attack of the Toybots' table: SIF command and RPC, IOP heap, loadfile, fileio and the libcdvd entry
    // points.
    std::span<const HleBinding> hleBindings();
}
