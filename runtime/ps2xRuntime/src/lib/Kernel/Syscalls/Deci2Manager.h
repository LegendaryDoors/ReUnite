// Added by ReUnite (2026-10-23): the retail EE DECI2 Manager model behind syscall 0x7C.
#pragma once

#include <cstdint>

namespace ps2x::state
{
    class Writer;
    class Reader;
}

namespace ps2x::deci2
{
    // What one DECI2 manager call leaves in the caller's v0. On retail some calls return through the kernel's saved
    // context and hand the caller's own v0 back (changesV0 = false).
    struct CallResult
    {
        bool changesV0 = false;
        int64_t v0 = 0;
    };

    // One call of the retail manager, as syscall 0x7C makes it: the sign of `code` selects the kernel's return path,
    // |code| the function; `args` are the four words the library passes. `callerV0` is the caller's v0 at entry.
    CallResult call(const uint8_t *rdram, int32_t code, const uint32_t args[4], uint64_t callerV0);

    void save(ps2x::state::Writer &out);
    void load(ps2x::state::Reader &in);
}
