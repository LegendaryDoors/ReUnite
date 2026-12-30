// Modified by ReUnite (2026-10-23): the TTY placeholders now refuse with the reason instead of reporting "unimplemented".
//
#include "Common.h"
#include "TTY.h"
#include "ps2_log.h"

#include <stdexcept>
#include <string>

namespace
{
    // The TTY library keeps its state in the game's own memory (tinfo with its read queue, and libkernl's ttyinit flag,
    // which sceResetttyinit clears and the game's write() reads), so a host-side version of part of it would split that
    // state. Leave the whole library recompiled: it runs as on retail on top of the DECI2 manager model behind syscall
    // 0x7C (Kernel/Syscalls/Deci2.cpp).
    [[noreturn]] void refuseBoundTty(const char *name)
    {
        throw std::runtime_error(std::string(name) +
                                 " was bound to a host handler; leave the TTY library recompiled (Kernel/Stubs/TTY.cpp)");
    }
}

namespace ps2_stubs
{
    void scePrintf(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t format_addr = getRegU32(ctx, 4);
        const std::string formatOwned = readPs2CStringBounded(rdram, runtime, format_addr, 1024);
        if (format_addr == 0)
            return;
        std::string rendered = formatPs2StringWithArgs(rdram, ctx, runtime, formatOwned.c_str(), 1);
        if (rendered.size() > 2048)
            rendered.resize(2048);
        PS2_IF_AGRESSIVE_LOGS({
            const std::string logLine = sanitizeForLog(rendered);
            uint32_t count = 0;
            {
                std::lock_guard<std::mutex> lock(g_printfLogMutex);
                count = ++g_printfLogCount;
            }
            if (count <= kMaxPrintfLogs)
            {
                RUNTIME_LOG("PS2 scePrintf: " << logLine);
                RUNTIME_LOG(std::flush);
            }
            else if (count == kMaxPrintfLogs + 1)
            {
                std::cerr << "PS2 printf logging suppressed after " << kMaxPrintfLogs << " lines" << std::endl;
            }
        });
    }

    void sceResetttyinit(uint8_t *, R5900Context *, PS2Runtime *) { refuseBoundTty("sceResetttyinit"); }

    void sceTtyHandler(uint8_t *, R5900Context *, PS2Runtime *) { refuseBoundTty("sceTtyHandler"); }

    void sceTtyInit(uint8_t *, R5900Context *, PS2Runtime *) { refuseBoundTty("sceTtyInit"); }

    void sceTtyRead(uint8_t *, R5900Context *, PS2Runtime *) { refuseBoundTty("sceTtyRead"); }

    void sceTtyWrite(uint8_t *, R5900Context *, PS2Runtime *) { refuseBoundTty("sceTtyWrite"); }
}
