// Hardware write watchpoints on guest RAM (Windows): the test driver's "!watch <hex addr> [<bytes> [<hits>]]" pad FIFO
// command. Each write to the range by the game thread raises a single-step trap; the handler logs the host call
// stack, whose recompiled function names carry the guest addresses (sub_XXXXXXXX), so the writer and its callers are
// known without changing the generated code. Up to 32 bytes (four 8-byte debug registers).
#pragma once

#include <cstdint>

namespace reunite::watch
{
    // Watches [guestAddress, guestAddress + bytes) on the thread named GameThread and logs the first `hits` writes to
    // stderr. hostBase is the host pointer of guest RAM address 0. Returns false when it could not be set.
    bool set(uint32_t guestAddress, uint32_t bytes, unsigned hits, uint8_t *hostBase);
    void clear();
}
