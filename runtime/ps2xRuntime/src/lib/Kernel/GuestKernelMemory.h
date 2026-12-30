// Modified by ReUnite (2026-10-23): the runtime's HLE heap gets its own region in kernel RAM.
// Modified by ReUnite (2026-12-26): its last page is the port's (runtime/ps2_port_memory.h).
#pragma once

#include "runtime/ps2_port_memory.h"

#include <cstdint>

// The runtime's reservations in the EE kernel's RAM (0x00000000-0x000FFFFF, below where an ELF loads). Games know only
// the kernel's own uses of it (libkernl patches kernel code at 0x75000-0x76C58 and 0x82000, the kernel stack is below
// 0x82000), so the runtime keeps to 0x40000-0x74000 and 0x90000-0xFFFFF.
namespace ps2x::kernel_memory
{
    constexpr uint32_t kRpcPacketPoolBase = 0x00040000u;
    constexpr uint32_t kRpcPacketPoolBytes = 0x00001000u;
    constexpr uint32_t kRpcServerPoolBase = 0x00041000u;
    constexpr uint32_t kRpcServerPoolBytes = 0x00002000u;
    constexpr uint32_t kTlsPoolBase = 0x00043000u;
    constexpr uint32_t kTlsPoolBytes = 0x00004000u;
    constexpr uint32_t kBootModePoolBase = 0x00047000u;
    constexpr uint32_t kBootModePoolBytes = 0x00001000u;

    constexpr uint32_t kCallbackStackFloor = 0x00048000u;
    constexpr uint32_t kCallbackStackTop = 0x00074000u;
    constexpr uint32_t kCallbackStackSize = 0x00002000u;

    // The heap the runtime's HLE allocates guest memory from (PS2Runtime::guestMalloc: SIF command packets handed to
    // guest handlers, HLE library buffers, stacks for threads created without one). It used to be the game's own heap
    // region (SetupHeap's), which the game's recompiled malloc/sbrk hands out independently, so the two overwrote each
    // other's data.
    constexpr uint32_t kHleHeapBase = 0x00090000u;
    constexpr uint32_t kHleHeapBytes = 0x0006F000u;
    static_assert(kHleHeapBase + kHleHeapBytes == ps2x::port_memory::kBase);

    constexpr uint32_t kLegacyRpcServerPoolBase = 0x01F10000u;
    constexpr uint32_t kLegacyTlsPoolBase = 0x01F20000u;
    constexpr uint32_t kLegacyBootModePoolBase = 0x01F30000u;
    constexpr uint32_t kLegacyPoolBytes = 0x00010000u;

    constexpr bool inLegacyPool(uint32_t address, uint32_t poolBase) noexcept
    {
        const uint32_t physical = address & 0x1FFFFFFFu;
        return physical >= poolBase && physical < poolBase + kLegacyPoolBytes;
    }
}
