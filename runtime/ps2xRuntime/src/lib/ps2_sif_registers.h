// Added by ReUnite (2026-10-23): the EE side's handle on the SIF register file the virtual IOP owns.
// Not part of the generated code's precompiled headers.
#pragma once

#include "ps2x/iop/iop_sif_registers.h"

// The SIF (SBUS) registers of the IOP subsystem the running PS2Runtime owns, bound by its constructor and unbound by
// its destructor; nullptr when there is none (offline tools). PS2Memory has no pointer to the runtime, hence the
// free function, like ps2xRaiseIntcStat.
[[nodiscard]] ps2x::iop::SifRegisters *ps2xSifRegisters() noexcept;
void ps2xBindSifRegisters(ps2x::iop::SifRegisters *registers) noexcept;
