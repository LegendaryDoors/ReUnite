// Modified by ReUnite (2026-10-23): the throwing placeholders replaced by the libkernl DECI2 wrappers over the retail
// DECI2 manager model (Kernel/Syscalls/Deci2Manager.h). Codes and signs are libkernl's, as
// in ps2sdk ee/kernel/src/deci2.c. ReUnite leaves these functions recompiled; the wrappers keep binding them equivalent.
#include "Common.h"
#include "Deci2.h"
#include "../Syscalls/Deci2Manager.h"

namespace
{
    // Runs the library function's Deci2Call(code, args) with the caller's arguments in a0-a2.
    void callManager(uint8_t *rdram, R5900Context *ctx, int32_t code, uint32_t arg0, uint32_t arg1, uint32_t arg2,
                     uint32_t arg3 = 0)
    {
        const uint32_t args[4] = {arg0, arg1, arg2, arg3};
        const ps2x::deci2::CallResult r = ps2x::deci2::call(rdram, code, args, GPR_U64(ctx, 2));
        if (r.changesV0)
            SET_GPR_U64(ctx, 2, r.v0);
    }

    uint32_t a(const R5900Context *ctx, int reg) { return getRegU32(ctx, reg); }
}

namespace ps2_stubs
{
    // sceDeci2Open(protocol, opt, handler). The library also passes its own uncached userarea buffer as args[3]; a
    // bound wrapper has no such buffer and passes 0 (the manager only uses it for CHSTATUS/ERROR events, which never
    // occur without a DECI2 host).
    void sceDeci2Open(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        callManager(rdram, ctx, 1, a(ctx, 4) & 0xFFFFu, a(ctx, 5), a(ctx, 6));
    }

    void sceDeci2Close(uint8_t *rdram, R5900Context *ctx, PS2Runtime *) { callManager(rdram, ctx, 2, a(ctx, 4), 0, 0); }

    // sceDeci2ReqSend(s, char dest)
    void sceDeci2ReqSend(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        callManager(rdram, ctx, 3, a(ctx, 4), a(ctx, 5) & 0xFFu, 0);
    }

    void sceDeci2Poll(uint8_t *rdram, R5900Context *ctx, PS2Runtime *) { callManager(rdram, ctx, 4, a(ctx, 4), 0, 0); }

    // sceDeci2ExRecv(s, buf, unsigned short len)
    void sceDeci2ExRecv(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        callManager(rdram, ctx, -5, a(ctx, 4), a(ctx, 5), a(ctx, 6) & 0xFFFFu);
    }

    // sceDeci2ExSend(s, buf, unsigned short len)
    void sceDeci2ExSend(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        callManager(rdram, ctx, -6, a(ctx, 4), a(ctx, 5), a(ctx, 6) & 0xFFFFu);
    }

    // sceDeci2ExReqSend(s, char dest)
    void sceDeci2ExReqSend(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        callManager(rdram, ctx, -7, a(ctx, 4), a(ctx, 5) & 0xFFu, 0);
    }

    void sceDeci2ExLock(uint8_t *rdram, R5900Context *ctx, PS2Runtime *) { callManager(rdram, ctx, -8, a(ctx, 4), 0, 0); }

    void sceDeci2ExUnLock(uint8_t *rdram, R5900Context *ctx, PS2Runtime *) { callManager(rdram, ctx, -9, a(ctx, 4), 0, 0); }
}
