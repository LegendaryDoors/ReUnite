// ReUnite (2026-10-23): printf-style formatting for IOP guest calls (stdio printf/fdprintf, sysclib sprintf/vsprintf).
//
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace ps2x::iop::detail
{
    struct IopCpuState;
    class IopMemory;

    // The variadic arguments of a guest printf-style call. The IOP's o32 convention passes arguments 0-3 in a0-a3
    // and the rest at sp+16, sp+20, ...; a va_list is a pointer into that same array (the callee spills a0-a3 to
    // sp+0..12 before taking its address), so both views are one array of 32-bit slots. 64-bit arguments take two
    // slots starting at an even index.
    class GuestVarArgs
    {
    public:
        // The call's own arguments: `firstArgument` is the index of the first variadic one (1 for printf(fmt, ...),
        // 2 for sprintf(buf, fmt, ...) and fdprintf(fd, fmt, ...)).
        [[nodiscard]] static GuestVarArgs fromCall(const IopCpuState &cpu, unsigned firstArgument);
        [[nodiscard]] static GuestVarArgs fromVaList(uint32_t vaList);

        [[nodiscard]] uint32_t next32(const IopMemory &memory);
        [[nodiscard]] uint64_t next64(const IopMemory &memory);

    private:
        std::array<uint32_t, 4> m_registers{};
        uint32_t m_base = 0u; // sp for a call, the va_list pointer otherwise
        unsigned m_index = 0u;
        bool m_call = false;
    };

    // Formats a guest format string with the conversions sysclib's prnt supports: d i u o x X c s p %, the
    // flags - + space # 0, width and precision (numbers or *), the h/l/ll lengths, and e f g (the software double,
    // two slots). An unknown conversion is kept literally.
    [[nodiscard]] std::string formatGuestString(const IopMemory &memory, uint32_t format, GuestVarArgs &args);
}
