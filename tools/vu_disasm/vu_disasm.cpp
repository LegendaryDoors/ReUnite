// VU1/VU0 microcode disassembler (ReUnite, GPL-3.0). The decoding tables are PCSX2's
// (thirdparty/pcsx2/pcsx2/DebugTools/DisVUmicro.h and DisVUops.h, GPL-3.0+, PCSX2 Dev Team); the helper macros they
// need are reproduced below as in PCSX2's DisVU1Micro.cpp, with the live-register output off (this reads an image
// file, not a running VU).
//
//   vu_disasm <image.bin> [first_pc_hex [last_pc_hex]]
//
// Each 8-byte instruction pair holds the lower word at +0 and the upper at +4. The upper's I bit makes the lower word
// a 32-bit float immediate (LOI); E/M/D/T are the end/mode/debug/trap bits. Branch targets are printed as pc values.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

using u32 = uint32_t;
using s16 = int16_t;

namespace
{
    struct VecStub
    {
        union
        {
            float F[4];
            struct
            {
                float x, y, z, w;
            } f;
            uint32_t UL[4];
        };
    };
    struct ViStub
    {
        union
        {
            uint32_t UL;
            float F;
        };
    };
    struct VuStub
    {
        VecStub VF[32];
        VecStub ACC;
        ViStub VI[32];
    };
    struct CpuStub
    {
        bool IsInterpreter = false;
    };
    VuStub VU1{};
    CpuStub s_cpu;
    CpuStub *CpuVU1 = &s_cpu;

    enum
    {
        REG_STATUS_FLAG = 16,
        REG_MAC_FLAG = 17,
        REG_CLIP_FLAG = 18,
        REG_R = 20,
        REG_I = 21,
        REG_Q = 22,
        REG_P = 23
    };
}

namespace R5900
{
    const char *COP2_REG_FP[32] = {"vf00", "vf01", "vf02", "vf03", "vf04", "vf05", "vf06", "vf07", "vf08", "vf09", "vf10",
                                   "vf11", "vf12", "vf13", "vf14", "vf15", "vf16", "vf17", "vf18", "vf19", "vf20", "vf21",
                                   "vf22", "vf23", "vf24", "vf25", "vf26", "vf27", "vf28", "vf29", "vf30", "vf31"};
    const char *COP2_REG_CTL[32] = {"vi00", "vi01", "vi02", "vi03", "vi04", "vi05", "vi06", "vi07", "vi08", "vi09", "vi10",
                                    "vi11", "vi12", "vi13", "vi14", "vi15", "Status", "MACflag", "ClipFlag", "c19", "R", "I",
                                    "Q", "P", "c24", "c25", "TPC", "CMSAR0", "FBRST", "VPU-STAT", "c30", "CMSAR1"};
    const char *COP2_VFnames[4] = {"x", "y", "z", "w"};
}

// --- as in PCSX2's DisVU1Micro.cpp -----------------------------------------------------------------------------------
static char ostr[1024];
#define ostrA (ostr + std::strlen(ostr))
#define ostrAL (std::size(ostr) - std::strlen(ostr))
#define DisFInterface (u32 code, u32 pc)
#define DisFInterfaceT (u32, u32)
#define DisFInterfaceN (code, pc)
typedef char *(*TdisR5900F) DisFInterface;
#define MakeDisF(fn, b)                                                                     \
    char *fn DisFInterface                                                                  \
    {                                                                                       \
        if (!!CpuVU1->IsInterpreter)                                                        \
            std::snprintf(ostr, std::size(ostr), "%8.8x %8.8x:", pc, code);                 \
        else                                                                                \
            ostr[0] = 0;                                                                    \
        b;                                                                                  \
        return ostr;                                                                        \
    }
#define _Ft_ ((code >> 16) & 0x1F)
#define _Fs_ ((code >> 11) & 0x1F)
#define _Fd_ ((code >> 6) & 0x1F)
#define _It_ (_Ft_ & 15)
#define _Is_ (_Fs_ & 15)
#define _Id_ (_Fd_ & 15)
#define dName(i) std::snprintf(ostrA, ostrAL, " %-12s", i);
#define dNameU(i)                                                                                                          \
    {                                                                                                                      \
        char op[256];                                                                                                      \
        std::snprintf(op, std::size(op), "%s.%s%s%s%s", i, _X ? "x" : "", _Y ? "y" : "", _Z ? "z" : "", _W ? "w" : "");    \
        std::snprintf(ostrA, ostrAL, " %-12s", op);                                                                        \
    }
#define dCP2128f(i)                                                                                                        \
    {                                                                                                                      \
        if (!CpuVU1->IsInterpreter)                                                                                        \
            std::snprintf(ostrA, ostrAL, " %s,", R5900::COP2_REG_FP[i]);                                                   \
        else                                                                                                               \
            std::snprintf(ostrA, ostrAL, " w=%f (%8.8x) z=%f (%8.8x) y=%f (%8.8x) x=%f (%8.8x) (%s),", VU1.VF[i].f.w,         \
                          VU1.VF[i].UL[3], VU1.VF[i].f.z, VU1.VF[i].UL[2], VU1.VF[i].f.y, VU1.VF[i].UL[1], VU1.VF[i].f.x,    \
                          VU1.VF[i].UL[0], R5900::COP2_REG_FP[i]);                                                         \
    }
#define dCP232x(i)                                                                                                         \
    {                                                                                                                      \
        if (!CpuVU1->IsInterpreter)                                                                                        \
            std::snprintf(ostrA, ostrAL, " %s,", R5900::COP2_REG_FP[i]);                                                   \
        else                                                                                                               \
            std::snprintf(ostrA, ostrAL, " x=%f (%s),", VU1.VF[i].f.x, R5900::COP2_REG_FP[i]);                             \
    }
#define dCP232y(i)                                                                                                         \
    {                                                                                                                      \
        if (!CpuVU1->IsInterpreter)                                                                                        \
            std::snprintf(ostrA, ostrAL, " %s,", R5900::COP2_REG_FP[i]);                                                   \
        else                                                                                                               \
            std::snprintf(ostrA, ostrAL, " y=%f (%s),", VU1.VF[i].f.y, R5900::COP2_REG_FP[i]);                             \
    }
#define dCP232z(i)                                                                                                         \
    {                                                                                                                      \
        if (!CpuVU1->IsInterpreter)                                                                                        \
            std::snprintf(ostrA, ostrAL, " %s,", R5900::COP2_REG_FP[i]);                                                   \
        else                                                                                                               \
            std::snprintf(ostrA, ostrAL, " z=%f (%s),", VU1.VF[i].f.z, R5900::COP2_REG_FP[i]);                             \
    }
#define dCP232w(i)                                                                                                         \
    {                                                                                                                      \
        if (!CpuVU1->IsInterpreter)                                                                                        \
            std::snprintf(ostrA, ostrAL, " %s,", R5900::COP2_REG_FP[i]);                                                   \
        else                                                                                                               \
            std::snprintf(ostrA, ostrAL, " w=%f (%s),", VU1.VF[i].f.w, R5900::COP2_REG_FP[i]);                             \
    }
#define dCP2ACCf()                                                                                                         \
    {                                                                                                                      \
        if (!CpuVU1->IsInterpreter)                                                                                        \
            std::snprintf(ostrA, ostrAL, " ACC,");                                                                         \
        else                                                                                                               \
            std::snprintf(ostrA, ostrAL, " w=%f z=%f y=%f x=%f (ACC),", VU1.ACC.f.w, VU1.ACC.f.z, VU1.ACC.f.y, VU1.ACC.f.x); \
    }
#define dCP232i(i)                                                                                                         \
    {                                                                                                                      \
        if (!CpuVU1->IsInterpreter)                                                                                        \
            std::snprintf(ostrA, ostrAL, " %s,", R5900::COP2_REG_CTL[i]);                                                  \
        else                                                                                                               \
            std::snprintf(ostrA, ostrAL, " %8.8x (%s),", VU1.VI[i].UL, R5900::COP2_REG_CTL[i]);                            \
    }
#define dCP232iF(i)                                                                                                        \
    {                                                                                                                      \
        if (!CpuVU1->IsInterpreter)                                                                                        \
            std::snprintf(ostrA, ostrAL, " %s,", R5900::COP2_REG_CTL[i]);                                                  \
        else                                                                                                               \
            std::snprintf(ostrA, ostrAL, " %f (%s),", VU1.VI[i].F, R5900::COP2_REG_CTL[i]);                                \
    }
#define dCP232f(i, j)                                                                                                      \
    {                                                                                                                      \
        if (!CpuVU1->IsInterpreter)                                                                                        \
            std::snprintf(ostrA, ostrAL, " %s%s,", R5900::COP2_REG_FP[i], R5900::COP2_VFnames[j]);                         \
        else                                                                                                               \
            std::snprintf(ostrA, ostrAL, " %s=%f (%s),", R5900::COP2_VFnames[j], VU1.VF[i].F[j], R5900::COP2_REG_FP[i]);   \
    }
#define dImm5() std::snprintf(ostrA, ostrAL, " %d,", (s16)((code >> 6) & 0x10 ? 0xfff0 | ((code >> 6) & 0xf) : (code >> 6) & 0xf))
#define dImm11() std::snprintf(ostrA, ostrAL, " %d,", (s16)(code & 0x400 ? 0xfc00 | (code & 0x3ff) : code & 0x3ff))
#define dImm15() std::snprintf(ostrA, ostrAL, " %d,", ((code >> 10) & 0x7800) | (code & 0x7ff))
#define _X ((code >> 24) & 0x1)
#define _Y ((code >> 23) & 0x1)
#define _Z ((code >> 22) & 0x1)
#define _W ((code >> 21) & 0x1)
#define _Fsf_ ((code >> 21) & 0x03)
#define _Ftf_ ((code >> 23) & 0x03)

static MakeDisF(disNULL, dName("*** Bad OP ***");)

#include "DisVUmicro.h"
#include "DisVUops.h"

_disVUOpcodes(VU1);
_disVUTables(VU1);
// --------------------------------------------------------------------------------------------------------------------

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: vu_disasm <image.bin> [first_pc_hex [last_pc_hex]]\n");
        return 2;
    }
    std::FILE *file = std::fopen(argv[1], "rb");
    if (!file)
    {
        std::fprintf(stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    std::vector<uint8_t> image;
    uint8_t buffer[4096];
    for (size_t n; (n = std::fread(buffer, 1, sizeof(buffer), file)) > 0;)
        image.insert(image.end(), buffer, buffer + n);
    std::fclose(file);
    const u32 first = argc > 2 ? static_cast<u32>(std::strtoul(argv[2], nullptr, 16)) & ~7u : 0u;
    const u32 last = argc > 3 ? static_cast<u32>(std::strtoul(argv[3], nullptr, 16)) : static_cast<u32>(image.size());
    for (u32 pc = first; pc + 8 <= image.size() && pc <= last; pc += 8)
    {
        u32 lower, upper;
        std::memcpy(&lower, image.data() + pc, 4);
        std::memcpy(&upper, image.data() + pc + 4, 4);
        const bool iBit = (upper >> 31) & 1u;
        char flags[8] = "";
        if ((upper >> 30) & 1u)
            std::strcat(flags, "E");
        if ((upper >> 29) & 1u)
            std::strcat(flags, "M");
        if ((upper >> 28) & 1u)
            std::strcat(flags, "D");
        if ((upper >> 27) & 1u)
            std::strcat(flags, "T");
        const std::string up = disVU1MicroUF(upper & 0x07FFFFFFu, pc);
        std::string lo;
        if (iBit)
        {
            float value;
            std::memcpy(&value, &lower, 4);
            char text[64];
            std::snprintf(text, sizeof(text), " LOI          %g (%08x)", value, lower);
            lo = text;
        }
        else
        {
            lo = disVU1MicroLF(lower, pc);
            const u32 op = lower >> 25;
            if (op == 0x20 || op == 0x21 || (op >= 0x28 && op <= 0x2D) || op == 0x2E || op == 0x2F)
            {
                const int32_t imm = (lower & 0x400) ? static_cast<int32_t>(lower & 0x3FF) - 0x400 : static_cast<int32_t>(lower & 0x3FF);
                char text[32];
                std::snprintf(text, sizeof(text), " -> %04x", static_cast<u32>(pc + 8 + imm * 8) & 0x3FFFu);
                lo += text;
            }
        }
        std::printf("%04x: %08x %08x %-3s %-44s|%s\n", pc, upper, lower, flags, up.c_str(), lo.c_str());
    }
    return 0;
}
