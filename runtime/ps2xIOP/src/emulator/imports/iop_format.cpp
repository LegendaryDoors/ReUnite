// ReUnite (2026-10-23): printf-style formatting for IOP guest calls.
#include "iop_format.h"

#include "../core/iop_cpu.h"
#include "../core/iop_memory.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <vector>

namespace ps2x::iop::detail
{
    GuestVarArgs GuestVarArgs::fromCall(const IopCpuState &cpu, unsigned firstArgument)
    {
        GuestVarArgs args;
        args.m_registers = {cpu.gpr[4], cpu.gpr[5], cpu.gpr[6], cpu.gpr[7]};
        args.m_base = cpu.gpr[29];
        args.m_index = firstArgument;
        args.m_call = true;
        return args;
    }

    GuestVarArgs GuestVarArgs::fromVaList(uint32_t vaList)
    {
        GuestVarArgs args;
        args.m_base = vaList;
        args.m_index = 0u;
        args.m_call = false;
        return args;
    }

    uint32_t GuestVarArgs::next32(const IopMemory &memory)
    {
        const unsigned index = m_index++;
        if (m_call && index < m_registers.size())
            return m_registers[index];
        return memory.read32(m_base + 4u * index);
    }

    uint64_t GuestVarArgs::next64(const IopMemory &memory)
    {
        if ((m_index & 1u) != 0u)
            ++m_index;
        const uint64_t low = next32(memory);
        const uint64_t high = next32(memory);
        return low | (high << 32);
    }

    namespace
    {
        template <typename... Values>
        void appendFormatted(std::string &out, const std::string &spec, Values... values)
        {
            char small[256];
            const int needed = std::snprintf(small, sizeof(small), spec.c_str(), values...);
            if (needed < 0)
                return;
            if (static_cast<size_t>(needed) < sizeof(small))
            {
                out.append(small, static_cast<size_t>(needed));
                return;
            }
            std::vector<char> large(static_cast<size_t>(needed) + 1u);
            std::snprintf(large.data(), large.size(), spec.c_str(), values...);
            out.append(large.data(), static_cast<size_t>(needed));
        }
    }

    std::string formatGuestString(const IopMemory &memory, uint32_t format, GuestVarArgs &args)
    {
        const std::string fmt = memory.readString(format, 4096u);
        std::string out;
        out.reserve(fmt.size() + 32u);
        for (size_t i = 0; i < fmt.size(); ++i)
        {
            if (fmt[i] != '%')
            {
                out += fmt[i];
                continue;
            }

            std::string spec = "%";
            ++i;
            while (i < fmt.size() && std::strchr("-+ #0", fmt[i]) != nullptr)
                spec += fmt[i++];
            if (i < fmt.size() && fmt[i] == '*')
            {
                spec += std::to_string(static_cast<int32_t>(args.next32(memory)));
                ++i;
            }
            else
            {
                while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i])) != 0)
                    spec += fmt[i++];
            }
            if (i < fmt.size() && fmt[i] == '.')
            {
                spec += fmt[i++];
                if (i < fmt.size() && fmt[i] == '*')
                {
                    spec += std::to_string(static_cast<int32_t>(args.next32(memory)));
                    ++i;
                }
                else
                {
                    while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i])) != 0)
                        spec += fmt[i++];
                }
            }
            unsigned longs = 0u;
            bool half = false;
            while (i < fmt.size() && std::strchr("hlLjzt", fmt[i]) != nullptr)
            {
                if (fmt[i] == 'l')
                    ++longs;
                else if (fmt[i] == 'h')
                    half = true;
                ++i;
            }
            if (i >= fmt.size())
            {
                out += spec;
                break;
            }

            const char conversion = fmt[i];
            switch (conversion)
            {
            case 'd':
            case 'i':
            {
                long long value = longs >= 2u ? static_cast<long long>(args.next64(memory))
                                              : static_cast<long long>(static_cast<int32_t>(args.next32(memory)));
                if (half)
                    value = static_cast<int16_t>(value);
                appendFormatted(out, spec + "lld", value);
                break;
            }
            case 'u':
            case 'o':
            case 'x':
            case 'X':
            {
                unsigned long long value = longs >= 2u ? args.next64(memory) : args.next32(memory);
                if (half)
                    value &= 0xFFFFu;
                appendFormatted(out, spec + "ll" + conversion, value);
                break;
            }
            case 'c':
                appendFormatted(out, spec + 'c', static_cast<int>(args.next32(memory) & 0xFFu));
                break;
            case 's':
            {
                const uint32_t pointer = args.next32(memory);
                const std::string text = pointer != 0u ? memory.readString(pointer, 4096u) : std::string("(null)");
                appendFormatted(out, spec + 's', text.c_str());
                break;
            }
            case 'p':
                appendFormatted(out, std::string("0x%08x"), args.next32(memory));
                break;
            case 'e':
            case 'E':
            case 'f':
            case 'F':
            case 'g':
            case 'G':
            {
                const uint64_t bits = args.next64(memory);
                double value = 0.0;
                std::memcpy(&value, &bits, sizeof(value));
                appendFormatted(out, spec + conversion, value);
                break;
            }
            case 'n':
                (void)args.next32(memory); // the count is not stored
                break;
            case '%':
                out += '%';
                break;
            default:
                out += spec;
                out += conversion;
                break;
            }
        }
        return out;
    }
}
