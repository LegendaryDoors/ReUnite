// ReUnite: SDK functions of SLUS-21284 bound to the runtime's HLE handlers by address (src/sdk_bindings.h).
#pragma once

#include "sdk_bindings.h"

namespace reunite::unite
{
    // Nicktoons Unite!'s table: SIF command and RPC, IOP heap, loadfile, fileio and the libcdvd entry points.
    std::span<const HleBinding> hleBindings();
}
