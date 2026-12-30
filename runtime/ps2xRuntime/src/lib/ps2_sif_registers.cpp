// Added by ReUnite (2026-10-23): the EE side's handle on the SIF register file the virtual IOP owns.
//
#include "ps2_sif_registers.h"

#include <atomic>

namespace
{
    std::atomic<ps2x::iop::SifRegisters *> g_sifRegisters{nullptr};
}

ps2x::iop::SifRegisters *ps2xSifRegisters() noexcept
{
    return g_sifRegisters.load(std::memory_order_acquire);
}

void ps2xBindSifRegisters(ps2x::iop::SifRegisters *registers) noexcept
{
    g_sifRegisters.store(registers, std::memory_order_release);
}
