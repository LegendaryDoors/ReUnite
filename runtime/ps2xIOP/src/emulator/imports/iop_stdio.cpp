// Modified by ReUnite (2026-10-23): printf, fdprintf and vfdprintf format their arguments.
#include "iop_stdio.h"

#include "../core/iop_cpu.h"
#include "../core/iop_memory.h"
#include "iop_format.h"
#include "ps2x/iop/iop_host.h"

#include <string>

namespace ps2x::iop::detail
{
    IopStdio::IopStdio(IopHost &host, IopMemory &memory) noexcept
        : m_host(host), m_memory(memory)
    {
    }

    bool IopStdio::dispatchImport(uint16_t ordinal, IopCpuState &cpu)
    {
        const uint32_t a0 = cpu.gpr[4];
        const uint32_t a1 = cpu.gpr[5];
        const uint32_t a2 = cpu.gpr[6];
        const auto setV0 = [&](uint32_t value)
        {
            cpu.gpr[2] = value;
        };
        const auto logString = [&](std::string_view prefix, uint32_t address, uint32_t resultBias = 0u)
        {
            const std::string text = m_memory.readString(address, 2048u);
            m_host.log(LogLevel::Info, std::string(prefix) + text);
            setV0(static_cast<uint32_t>(text.size()) + resultBias);
        };
        // The console's stdio prints to the TTY; the formatted text goes to the host log and the length is returned.
        const auto logFormatted = [&](std::string_view prefix, uint32_t format, GuestVarArgs args)
        {
            std::string text = formatGuestString(m_memory, format, args);
            const auto length = static_cast<uint32_t>(text.size());
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
                text.pop_back();
            m_host.log(LogLevel::Info, std::string(prefix) + text);
            setV0(length);
        };

        switch (ordinal)
        {
        case 4: // printf(format, ...)
            logFormatted("[IOP printf] ", a0, GuestVarArgs::fromCall(cpu, 1u));
            return true;
        case 5: // getchar
        case 10:
            setV0(0xFFFFFFFFu);
            return true;
        case 6: // putchar
            m_host.log(LogLevel::Info, std::string("[IOP putchar] ") + static_cast<char>(a0 & 0xFFu));
            setV0(a0 & 0xFFu);
            return true;
        case 7: // puts
            logString("[IOP puts] ", a0, 1u);
            return true;
        case 8: // gets
        case 13:
            setV0(0u);
            return true;
        case 9: // fdprintf(fd, format, ...)
            logFormatted("[IOP fdprintf] ", a1, GuestVarArgs::fromCall(cpu, 2u));
            return true;
        case 11:
            setV0(a0 & 0xFFu);
            return true;
        case 12: // fdputs
            logString("[IOP fdputs] ", a0);
            return true;
        case 14: // vfdprintf(fd, format, va_list)
            logFormatted("[IOP vfdprintf] ", a1, GuestVarArgs::fromVaList(a2));
            return true;
        default:
            return false;
        }
    }
}
