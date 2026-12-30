// Modified by ReUnite (2026-10-23): SifSetReg/SifGetReg and the IOP-state stubs work on the SIF register file shared with the virtual IOP and the kernel's software table; sceSifSendCmd delivers EE commands to the IOP and SET_SREG from the IOP is handled.
// Modified by ReUnite (2026-10-30): PS2X_SIF_CMD_LOG logs the SIF commands both ways.
// Modified by ReUnite (2026-11-25): sceSifInitRpc does sceSifInitCmd's part first, as libkernl's does.
#include "Common.h"
#include "SIF.h"
#include "ps2x/state_io.h"
#include "../Syscalls/RPC.h"
#include "../../ps2_iop_transport.h"
#include "../../ps2_sif_registers.h"
#include "runtime/ps2_address.h"
#include "runtime/ee_scheduler.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace ps2_stubs
{
    void sceSifCmdIntrHdlr(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSifCmdIntrHdlr", rdram, ctx, runtime);
    }

    void sceSifLoadModule(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2_syscalls::SifLoadModule(rdram, ctx, runtime);
    }

    namespace
    {
        struct Ps2SifDmaTransfer
        {
            uint32_t src = 0;
            uint32_t dest = 0;
            int32_t size = 0;
            int32_t attr = 0;
        };
        static_assert(sizeof(Ps2SifDmaTransfer) == 16u, "Unexpected SIF DMA descriptor size");

        std::mutex g_sifDmaTransferMutex;
        uint32_t g_nextSifDmaTransferId = 1u;
        std::mutex g_sifCmdStateMutex;
        // The kernel's SIF software registers: SifSetReg/SifGetReg with bit 31 set index a 32-word table in the kernel
        // (scph39001 0x80006c08/0x80006cc0). The SDK keeps the IOP's command receive buffer
        // in 0, the EE's sifcmd data in 1 and "RPC initialised" in 2 (this game: 0x343FB8, 0x33FB00, 0x342108).
        // Registers 1-4 are the SIF hardware registers, shared with the virtual IOP (ps2_sif_registers.h).
        constexpr uint32_t kSifSoftRegCount = 32u;
        constexpr uint32_t kSifSoftRegSubAddr = 0u;
        constexpr uint32_t kSifSoftRegRpcInit = 2u;
        std::array<uint32_t, kSifSoftRegCount> g_sifSoftRegs{};
        std::unordered_map<uint32_t, uint32_t> g_sifSregs;
        struct SifCmdHandler
        {
            uint32_t function = 0u;
            uint32_t argument = 0u;
        };

        // PS2X_SIF_CMD_LOG=1 logs every SIF command between the EE and the IOP: id, packet size and the payload words
        // after the 16-byte header (FMOD's channel carries its command code at +0x14).
        bool sifCmdLogEnabled()
        {
            static const bool enabled = []
            {
                const char *value = std::getenv("PS2X_SIF_CMD_LOG");
                return value && *value && *value != '0';
            }();
            return enabled;
        }

        void logSifCmd(const char *direction, uint32_t cid, const uint8_t *packet, size_t size, const char *note)
        {
            char line[512];
            int len = std::snprintf(line, sizeof(line), "[sif-cmd] %s cid=0x%08x size=0x%02zx%s:", direction, cid, size, note);
            for (size_t offset = 0x10u; offset + 4u <= size && offset < 0x60u && len > 0 && len < 480; offset += 4u)
            {
                uint32_t word = 0u;
                std::memcpy(&word, packet + offset, sizeof(word));
                len += std::snprintf(line + len, sizeof(line) - static_cast<size_t>(len), " %08x", word);
            }
            std::fprintf(stderr, "%s\n", line);
        }

        std::unordered_map<uint32_t, SifCmdHandler> g_sifCmdHandlers;
        uint32_t g_sifCmdBuffer = 0u;
        uint32_t g_sifSysCmdBuffer = 0u;
        bool g_sifCmdInitialized = false;
        uint32_t g_sifGetRegLogCount = 0u;
        uint32_t g_sifSetRegLogCount = 0u;

        void resetSifCmdStateLocked()
        {
            g_sifSoftRegs.fill(0u);
            g_sifSregs.clear();
            g_sifCmdHandlers.clear();
            g_sifCmdBuffer = 0u;
            g_sifSysCmdBuffer = 0u;
            g_sifCmdInitialized = false;
            g_sifGetRegLogCount = 0u;
            g_sifSetRegLogCount = 0u;
        }

        bool softRegisterIndex(uint32_t reg, uint32_t &index)
        {
            if ((reg & 0x80000000u) == 0u)
                return false;
            index = reg & 0x7FFFFFFFu;
            return index < kSifSoftRegCount;
        }

        // SifGetReg: 1 MSCOM, 2 SMCOM, 3 MSFLG, 4 SMFLG, 0x80000000|n the software table; other ids read 0 (retail's
        // result for them is unverified). The table needs g_sifCmdStateMutex.
        uint32_t readSifRegisterLocked(uint32_t reg)
        {
            uint32_t index = 0u;
            if (softRegisterIndex(reg, index))
                return g_sifSoftRegs[index];
            const ps2x::iop::SifRegisters *sif = ps2xSifRegisters();
            if (!sif)
                return 0u;
            switch (reg)
            {
            case 1u:
                return sif->mscom.load(std::memory_order_acquire);
            case 2u:
                return sif->smcom.load(std::memory_order_acquire);
            case 3u:
                return sif->msflag.load(std::memory_order_acquire);
            case 4u:
                return sif->smflag.load(std::memory_order_acquire);
            default:
                return 0u;
            }
        }

        // SifSetReg: 1 stores MSCOM, 2 is refused (SMCOM is the IOP's), 3 sets MSFLG bits, 4 clears SMFLG bits (the
        // retail kernel writes the hardware registers; the set/clear semantics are the SIF's). Returns the previous
        // value, as before (retail's return value is unverified; this game never uses it).
        uint32_t writeSifRegisterLocked(uint32_t reg, uint32_t value)
        {
            uint32_t index = 0u;
            if (softRegisterIndex(reg, index))
            {
                const uint32_t previous = g_sifSoftRegs[index];
                g_sifSoftRegs[index] = value;
                return previous;
            }
            ps2x::iop::SifRegisters *sif = ps2xSifRegisters();
            if (!sif)
                return 0u;
            switch (reg)
            {
            case 1u:
                return sif->mscom.exchange(value, std::memory_order_acq_rel);
            case 2u:
                return sif->smcom.load(std::memory_order_acquire);
            case 3u:
                return sif->msflag.fetch_or(value, std::memory_order_acq_rel);
            case 4u:
                return sif->smflag.fetch_and(~value, std::memory_order_acq_rel);
            default:
                return 0u;
            }
        }

        // libkernl sceSifResetIop (0x342108; ps2sdk iopcontrol.c SifIopReset): BOOTEND is cleared, the RESET_CMD packet
        // sent, then SIFINIT and CMDINIT and the RPCINIT/SUBADDR software registers cleared. Here the reboot completes
        // synchronously, so the clears come first and the rebooted IOP's flags (IopRpcBridge::bootSif) are what the
        // game sees next; its sceSifSyncIop passes at once.
        void resetIopFromEe(PS2Runtime *runtime)
        {
            if (ps2x::iop::SifRegisters *sif = ps2xSifRegisters())
            {
                sif->eeWriteSmflag(ps2x::iop::SifRegisters::kBootEnd | ps2x::iop::SifRegisters::kSifInit |
                                   ps2x::iop::SifRegisters::kCmdInit);
            }
            {
                std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
                g_sifSoftRegs[kSifSoftRegRpcInit] = 0u;
                g_sifSoftRegs[kSifSoftRegSubAddr] = 0u;
            }
            PS2IopTransport::reset(runtime);
        }

        bool shouldTraceSifReg(uint32_t reg)
        {
            switch (reg)
            {
            case 0x2u:
            case 0x4u:
            case 0x80000000u:
            case 0x80000001u:
            case 0x80000002u:
                return true;
            default:
                return false;
            }
        }

        struct SifStateInitializer
        {
            SifStateInitializer()
            {
                std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
                resetSifCmdStateLocked();
            }
        } g_sifStateInitializer;

        uint32_t allocateSifDmaTransferId()
        {
            std::lock_guard<std::mutex> lock(g_sifDmaTransferMutex);
            uint32_t id = g_nextSifDmaTransferId++;
            if (id == 0u)
            {
                id = g_nextSifDmaTransferId++;
            }
            return id;
        }

        bool isCopyableGuestAddress(uint32_t addr)
        {
            if (Ps2AddressInRange(addr, PS2_SCRATCHPAD_BASE, PS2_SCRATCHPAD_SIZE))
            {
                return true;
            }

            if (addr < PS2_EE_UNCACHED_RAM_MIRROR_BASE)
            {
                return true;
            }

            if (Ps2IsUncachedRamMirrorAddress(addr))
            {
                return true;
            }

            if (Ps2IsKseg01Address(addr))
            {
                return true;
            }

            return false;
        }

        bool canAccessEeRange(const uint8_t *rdram, uint32_t address, uint32_t sizeBytes)
        {
            if (!rdram)
            {
                return false;
            }
            if (sizeBytes == 0u)
            {
                return true;
            }
            if (sizeBytes - 1u > std::numeric_limits<uint32_t>::max() - address)
            {
                return false;
            }
            for (uint32_t i = 0u; i < sizeBytes; ++i)
            {
                const uint32_t byteAddress = address + i;
                if (!isCopyableGuestAddress(byteAddress) || getConstMemPtr(rdram, byteAddress) == nullptr)
                {
                    return false;
                }
            }
            return true;
        }

        bool readEeRange(const uint8_t *rdram, uint32_t address, void *destination, uint32_t sizeBytes)
        {
            if ((!destination && sizeBytes != 0u) || !canAccessEeRange(rdram, address, sizeBytes))
                return false;
            auto *bytes = static_cast<uint8_t *>(destination);
            for (uint32_t i = 0u; i < sizeBytes; ++i)
            {
                const uint8_t *source = getConstMemPtr(rdram, address + i);
                if (!source)
                    return false;
                bytes[i] = *source;
            }
            return true;
        }

        bool writeEeRange(uint8_t *rdram, uint32_t address, const void *source, uint32_t sizeBytes)
        {
            if ((!source && sizeBytes != 0u) || !canAccessEeRange(rdram, address, sizeBytes))
                return false;
            ps2TraceGuestRangeWrite(rdram, address, sizeBytes, "SIF IOP-to-EE DMA", nullptr);
            const auto *bytes = static_cast<const uint8_t *>(source);
            for (uint32_t i = 0u; i < sizeBytes; ++i)
            {
                uint8_t *destination = getMemPtr(rdram, address + i);
                if (!destination)
                    return false;
                *destination = bytes[i];
            }
            return true;
        }
    }

    // Power-on (PS2Runtime::run, before the IOP boots): the kernel's SIF state is clear and the EE kernel announces
    // itself with SIFINIT in MSFLG, which the IOP's sifman waits for before setting its own flags (ps2sdk
    // sifman.c:138-147; the kernel's write is implied by that wait, not read from the BIOS).
    void resetSifState()
    {
        std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
        resetSifCmdStateLocked();
        if (ps2x::iop::SifRegisters *sif = ps2xSifRegisters())
        {
            sif->reset();
            sif->eeWriteMsflag(ps2x::iop::SifRegisters::kSifInit);
        }
    }

    // sceSifSendCmd(cid, packet, psize, src, dest, size) as libkernl's sceSifSendCmd -> _sceSifSendCmd (0x344488 ->
    // 0x344350). The SDK 3.0 EE ABI passes the fifth and sixth arguments in
    // t0/t1 (the old stub read them from the stack and dropped the packet). The data block, if any, is DMA'd to `dest`
    // in IOP RAM; the packet gets its header (byte 0 psize, bits 8-31 dsize, +4 dest, +8 cid) and is DMA'd to the
    // IOP's command receive buffer (the kernel's software register 0, recorded by sceSifInitCmd from SMCOM), where
    // the IOP's sifcmd dispatches it (IopRpcBridge::dispatchEeCommand). Returns the DMA id, 0 on failure.
    void sceSifSendCmd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t cid = getRegU32(ctx, 4);
        const uint32_t packet = getRegU32(ctx, 5);
        const uint32_t psize = getRegU32(ctx, 6);
        const uint32_t source = getRegU32(ctx, 7);
        const uint32_t dest = getRegU32(ctx, 8); // t0
        const int32_t size = static_cast<int32_t>(getRegU32(ctx, 9)); // t1
        if (!runtime || psize < 0x10u || psize > 0x70u || !canAccessEeRange(rdram, packet, psize))
        {
            setReturnS32(ctx, 0);
            return;
        }
        uint32_t iopBuffer = 0u;
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            iopBuffer = g_sifSoftRegs[kSifSoftRegSubAddr];
        }
        if (iopBuffer == 0u)
        {
            static bool warned = false;
            if (!warned)
            {
                warned = true;
                std::cerr << "[sceSifSendCmd] before sceSifInitCmd: no IOP command buffer, command 0x" << std::hex << cid
                          << std::dec << " dropped" << std::endl;
            }
            setReturnS32(ctx, 0);
            return;
        }

        uint32_t dataSize = 0u;
        if (size > 0)
        {
            dataSize = static_cast<uint32_t>(size);
            if (source == 0u || dest == 0u || !canAccessEeRange(rdram, source, dataSize) || !runtime->isIopMemoryRange(dest, dataSize))
            {
                setReturnS32(ctx, 0);
                return;
            }
            std::vector<uint8_t> data(dataSize);
            PS2IopTransport::notifyTransfer(runtime, rdram, {ps2x::iop::SifTransferKind::SetDma, ps2x::iop::SifTransferPhase::BeforeCopy, source, dest, dataSize});
            if (!readEeRange(rdram, source, data.data(), dataSize) || !runtime->writeIopMemory(dest, data.data(), data.size()))
            {
                setReturnS32(ctx, 0);
                return;
            }
            PS2IopTransport::notifyTransfer(runtime, rdram, {ps2x::iop::SifTransferKind::SetDma, ps2x::iop::SifTransferPhase::AfterCopy, source, dest, dataSize});
        }

        // The header, written into the caller's packet as the library does.
        const uint32_t word0 = (psize & 0xFFu) | (dataSize << 8u);
        const uint32_t destWord = dataSize != 0u ? dest : 0u;
        std::memcpy(getMemPtr(rdram, packet), &word0, sizeof(word0));
        std::memcpy(getMemPtr(rdram, packet + 4u), &destWord, sizeof(destWord));
        std::memcpy(getMemPtr(rdram, packet + 8u), &cid, sizeof(cid));

        std::vector<uint8_t> bytes(psize);
        PS2IopTransport::notifyTransfer(runtime, rdram, {ps2x::iop::SifTransferKind::SetDma, ps2x::iop::SifTransferPhase::BeforeCopy, packet, iopBuffer, psize});
        if (!readEeRange(rdram, packet, bytes.data(), psize) || !runtime->writeIopMemory(iopBuffer, bytes.data(), bytes.size()))
        {
            setReturnS32(ctx, 0);
            return;
        }
        if (sifCmdLogEnabled())
            logSifCmd("ee->iop", cid, bytes.data(), bytes.size(), "");
        PS2IopTransport::notifyTransfer(runtime, rdram, {ps2x::iop::SifTransferKind::SetDma, ps2x::iop::SifTransferPhase::AfterCopy, packet, iopBuffer, psize});
        setReturnS32(ctx, static_cast<int32_t>(allocateSifDmaTransferId()));
    }

    bool dispatchSifCommand(uint8_t *rdram,
                            PS2Runtime *runtime,
                            uint32_t commandId,
                            const void *packet,
                            size_t packetSize) noexcept
    {
        if (!rdram || !runtime || !packet || packetSize < 16u || packetSize > 112u)
            return false;

        // The sifcmd system commands the kernel library handles itself (this game: 0x343F60 SET_SREG, 0x343F80
        // CHANGE_SADDR): SET_SREG writes the EE's software register; CHANGE_SADDR records the IOP's receive buffer,
        // which the HLE does not need.
        if (commandId == 0x80000001u)
        {
            if (packetSize >= 0x18u)
            {
                uint32_t index = 0u, value = 0u;
                std::memcpy(&index, static_cast<const uint8_t *>(packet) + 0x10u, sizeof(index));
                std::memcpy(&value, static_cast<const uint8_t *>(packet) + 0x14u, sizeof(value));
                std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
                g_sifSregs[index] = value;
            }
            return true;
        }
        if (commandId == 0x80000000u)
            return true;

        SifCmdHandler registered{};
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            const auto handler = g_sifCmdHandlers.find(commandId);
            if (handler == g_sifCmdHandlers.end() || handler->second.function == 0u)
            {
                if (sifCmdLogEnabled())
                    logSifCmd("iop->ee", commandId, static_cast<const uint8_t *>(packet), packetSize, " (no handler)");
                return false;
            }
            registered = handler->second;
        }
        if (sifCmdLogEnabled())
            logSifCmd("iop->ee", commandId, static_cast<const uint8_t *>(packet), packetSize, "");

        if (!runtime->hasFunction(registered.function))
            return false;

        const uint32_t packetAddress = runtime->guestMalloc(static_cast<uint32_t>(packetSize), 16u);
        if (packetAddress == 0u)
            return false;

        uint8_t *const first = getMemPtr(rdram, packetAddress);
        uint8_t *const last = getMemPtr(rdram, packetAddress + static_cast<uint32_t>(packetSize - 1u));
        if (!first || !last || last < first || static_cast<size_t>(last - first) != packetSize - 1u)
        {
            runtime->guestFree(packetAddress);
            return false;
        }

        ps2TraceGuestRangeWrite(rdram, packetAddress, static_cast<uint32_t>(packetSize), "SIF command packet", nullptr);
        std::memcpy(first, packet, packetSize);

        try
        {
            GuestInvocation invocation{};
            invocation.kind = GuestInvocationKind::SifCommand;
            invocation.tag = commandId;
            invocation.context = runtime->cpu();
            invocation.context.pc = registered.function;
            SET_GPR_U32(&invocation.context, 4, packetAddress);
            SET_GPR_U32(&invocation.context, 5, registered.argument);
            SET_GPR_U32(&invocation.context, 6, 0u);
            SET_GPR_U32(&invocation.context, 7, 0u);
            SET_GPR_U32(&invocation.context, 29, 0u);
            SET_GPR_U32(&invocation.context, 31, 0u);
            invocation.onComplete = [runtime, packetAddress](const R5900Context &, R5900Context &)
            {
                runtime->guestFree(packetAddress);
            };
            runtime->eeScheduler().queueInvocation(std::move(invocation));
            return true;
        }
        catch (...)
        {
            runtime->guestFree(packetAddress);
            return false;
        }
    }

    void sceSifAddCmdHandler(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t cid = getRegU32(ctx, 4);
        const uint32_t handler = getRegU32(ctx, 5);
        const uint32_t argument = getRegU32(ctx, 6);
        std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
        g_sifCmdHandlers[cid] = SifCmdHandler{handler, argument};
        setReturnS32(ctx, 0);
    }

    void sceSifAllocIopHeap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t reqSize = getRegU32(ctx, 4);
        setReturnU32(ctx, runtime ? runtime->allocateIopMemory(reqSize, 64u) : 0u);
    }

    void sceSifAllocSysMemory(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t size = getRegU32(ctx, 5);
        setReturnU32(ctx, runtime ? runtime->allocateIopMemory(size, 64u) : 0u);
    }

    void sceSifBindRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2_syscalls::SifBindRpc(rdram, ctx, runtime);
    }

    void sceSifCheckStatRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2_syscalls::SifCheckStatRpc(rdram, ctx, runtime);
    }

    void sceSifDmaStat(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        (void)getRegU32(ctx, 4); // trid

        // Transfers are applied immediately by sceSifSetDma in this runtime.
        setReturnS32(ctx, -1);
    }

    void sceSifExecRequest(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void sceSifExitCmd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // libkernl sceSifExitCmd (0x344238): disables the SIF0 DMAC interrupt, removes its handler and clears the
        // init flag. The command handlers and the kernel's registers stay (the old stub wiped them all).
        std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
        g_sifCmdInitialized = false;
        setReturnS32(ctx, 0);
    }

    void sceSifExitRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void sceSifFreeIopHeap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t addr = getRegU32(ctx, 4);
        setReturnS32(ctx, runtime && runtime->freeIopMemory(addr) ? 0 : -1);
    }

    void sceSifFreeSysMemory(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t addr = getRegU32(ctx, 4);
        setReturnS32(ctx, runtime && runtime->freeIopMemory(addr) ? 0 : -1);
    }

    void sceSifGetDataTable(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
        setReturnU32(ctx, g_sifCmdBuffer);
    }

    void sceSifGetIopAddr(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnU32(ctx, getRegU32(ctx, 4));
    }

    void sceSifGetNextRequest(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void sceSifGetOtherData(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t rdAddr = getRegU32(ctx, 4);
        const uint32_t srcAddr = getRegU32(ctx, 5);
        const uint32_t dstAddr = getRegU32(ctx, 6);
        const int32_t sizeSigned = static_cast<int32_t>(getRegU32(ctx, 7));

        if (sizeSigned <= 0)
        {
            setReturnS32(ctx, 0);
            return;
        }

        const uint32_t size = static_cast<uint32_t>(sizeSigned);
        if (size > PS2_RAM_SIZE)
        {
            static uint32_t warnCount = 0;
            if (warnCount < 32u)
            {
                std::cerr << "sceSifGetOtherData rejected oversized transfer size=0x"
                          << std::hex << size << std::dec << std::endl;
                ++warnCount;
            }
            setReturnS32(ctx, -1);
            return;
        }

        if (runtime)
        {
            PS2IopTransport::notifyTransfer(runtime, rdram, {
                                                                ps2x::iop::SifTransferKind::GetOtherData,
                                                                ps2x::iop::SifTransferPhase::BeforeCopy,
                                                                srcAddr,
                                                                dstAddr,
                                                                size,
                                                            });
        }

        std::vector<uint8_t> payload(size);
        if (!runtime || !runtime->isIopMemoryRange(srcAddr, size) ||
            !canAccessEeRange(rdram, dstAddr, size) ||
            !runtime->readIopMemory(srcAddr, payload.data(), payload.size()) ||
            !writeEeRange(rdram, dstAddr, payload.data(), size))
        {
            static uint32_t warnCount = 0;
            if (warnCount < 32u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    std::cerr << "sceSifGetOtherData copy failed src=0x" << std::hex << srcAddr
                              << " dst=0x" << dstAddr
                              << " size=0x" << size
                              << std::dec << std::endl;
                });
                ++warnCount;
            }
            setReturnS32(ctx, -1);
            return;
        }

        // SifRpcReceiveData_t keeps src/dest/size at offsets 0x10/0x14/0x18.
        if (uint8_t *rd = getMemPtr(rdram, rdAddr))
        {
            std::memcpy(rd + 0x10u, &srcAddr, sizeof(srcAddr));
            std::memcpy(rd + 0x14u, &dstAddr, sizeof(dstAddr));
            std::memcpy(rd + 0x18u, &size, sizeof(size));
        }

        if (runtime)
        {
            PS2IopTransport::notifyTransfer(runtime, rdram, {
                                                                ps2x::iop::SifTransferKind::GetOtherData,
                                                                ps2x::iop::SifTransferPhase::AfterCopy,
                                                                srcAddr,
                                                                dstAddr,
                                                                size,
                                                            });
        }

        setReturnS32(ctx, 0);
    }

    void sceSifGetReg(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t reg = getRegU32(ctx, 4);
        uint32_t value = 0u;
        bool shouldLog = false;
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            value = readSifRegisterLocked(reg);
            shouldLog = shouldTraceSifReg(reg) && g_sifGetRegLogCount < 128u;
            if (shouldLog)
            {
                ++g_sifGetRegLogCount;
            }
        }
        if (shouldLog)
        {
            PS2_IF_AGRESSIVE_LOGS({
                auto flags = std::cerr.flags();
                std::cerr << "[sceSifGetReg] reg=0x" << std::hex << reg
                          << " value=0x" << value
                          << " pc=0x" << (ctx ? ctx->pc : 0u)
                          << " ra=0x" << (ctx ? getRegU32(ctx, 31) : 0u)
                          << std::dec << std::endl;
                std::cerr.flags(flags);
            });
        }
        setReturnU32(ctx, value);
    }

    void sceSifGetSreg(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t reg = getRegU32(ctx, 4);
        uint32_t value = 0u;
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            auto it = g_sifSregs.find(reg);
            if (it != g_sifSregs.end())
            {
                value = it->second;
            }
        }
        setReturnU32(ctx, value);
    }

    namespace
    {
        // libkernl sceSifInitCmd (Nicktoons Unite! 0x343FB8; ps2sdk sifcmd.c SifInitCmd): with no IOP buffer recorded,
        // wait for the IOP's CMDINIT, read its command receive buffer from SMCOM and record it in software register 0.
        // The INIT_CMD it then sends the IOP belongs to the command channel.
        void initSifCmd()
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            if (g_sifSoftRegs[kSifSoftRegSubAddr] == 0u)
            {
                if (const ps2x::iop::SifRegisters *sif = ps2xSifRegisters())
                {
                    if ((sif->smflag.load(std::memory_order_acquire) & ps2x::iop::SifRegisters::kCmdInit) == 0u)
                    {
                        std::cerr << "[sceSifInitCmd] the IOP's sifcmd is not initialised (SMFLG lacks CMDINIT)" << std::endl;
                    }
                    g_sifSoftRegs[kSifSoftRegSubAddr] = sif->smcom.load(std::memory_order_acquire);
                }
            }
            g_sifCmdInitialized = true;
        }
    }

    void sceSifInitCmd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        initSifCmd();
        setReturnS32(ctx, 0);
    }

    void sceSifInitIopHeap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // The physical IOP allocator is initialized by IopSubsystem::reset().
        setReturnS32(ctx, 0);
    }

    void sceSifInitRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // libkernl's sceSifInitRpc starts with sceSifInitCmd (ps2sdk ee/kernel/src/sifrpc.c), so a game that brings up
        // the command channel only through it (an FMOD library whose init calls sceSifInitCmd only when asked to, and
        // is not) still has the IOP's command buffer recorded.
        initSifCmd();
        ps2_syscalls::SifInitRpc(rdram, ctx, runtime);
    }

    void sceSifIsAliveIop(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // ps2sdk iopcontrol.c SifIopIsAlive: SIFINIT in SMFLG.
        const ps2x::iop::SifRegisters *sif = ps2xSifRegisters();
        const bool alive = sif && (sif->smflag.load(std::memory_order_acquire) & ps2x::iop::SifRegisters::kSifInit) != 0u;
        setReturnS32(ctx, alive ? 1 : 0);
    }

    void sceSifLoadElf(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2_syscalls::sceSifLoadElf(rdram, ctx, runtime);
    }

    void sceSifLoadElfPart(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2_syscalls::sceSifLoadElfPart(rdram, ctx, runtime);
    }

    void sceSifLoadFileReset(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void sceSifLoadIopHeap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void sceSifLoadModuleBuffer(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2_syscalls::sceSifLoadModuleBuffer(rdram, ctx, runtime);
    }

    void sceSifRebootIop(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // libkernl sceSifRebootIop(image) (0x3422B0): sceSifInitRpc, sceSifExitRpc, then sceSifResetIop("rom0:UDNL "
        // + image, 0). The virtual IOP keeps its own kernel whatever IOPRP image is named.
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            g_sifCmdInitialized = false;
        }
        resetIopFromEe(runtime);
        setReturnS32(ctx, 1);
    }

    void sceSifRegisterRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2_syscalls::SifRegisterRpc(rdram, ctx, runtime);
    }

    void sceSifRemoveCmdHandler(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t cid = getRegU32(ctx, 4);
        std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
        g_sifCmdHandlers.erase(cid);
        setReturnS32(ctx, 0);
    }

    void sceSifRemoveRpc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2_syscalls::SifRemoveRpc(rdram, ctx, runtime);
    }

    void sceSifRemoveRpcQueue(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2_syscalls::SifRemoveRpcQueue(rdram, ctx, runtime);
    }

    void sceSifResetIop(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        resetIopFromEe(runtime);
        setReturnS32(ctx, 1);
    }

    void sceSifRpcLoop(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void sceSifSetCmdBuffer(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t newBuffer = getRegU32(ctx, 4);
        uint32_t prev = 0u;
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            prev = g_sifCmdBuffer;
            g_sifCmdBuffer = newBuffer;
        }
        setReturnU32(ctx, prev);
    }

    void isceSifSetDChain(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        sceSifSetDChain(rdram, ctx, runtime);
    }

    void isceSifSetDma(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        sceSifSetDma(rdram, ctx, runtime);
    }

    void sceSifSetDChain(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        setReturnS32(ctx, 0);
    }

    void sceSifSetDma(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t dmatAddr = getRegU32(ctx, 4);
        const uint32_t count = getRegU32(ctx, 5);

        const uint32_t listAddr = getRegU32(ctx, 4);
        PS2_IF_AGRESSIVE_LOGS({
            std::cerr << "[sceSifSetDma:CALL] pc=0x" << std::hex << ctx->pc
                      << " ra=0x" << getRegU32(ctx, 31)
                      << " list=0x" << listAddr
                      << " count=" << std::dec << count
                      << std::endl;

            for (uint32_t i = 0; i < count; ++i)
            {
                const uint32_t desc = listAddr + i * 16;
                const uint32_t src = READ32(desc + 0);
                const uint32_t dst = READ32(desc + 4);
                const uint32_t size = READ32(desc + 8);
                const uint32_t attr = READ32(desc + 12);

                std::cerr << "[sceSifSetDma:DESC] i=" << i
                          << " src=0x" << std::hex << src
                          << " dst=0x" << dst
                          << " size=0x" << size
                          << " attr=0x" << attr
                          << " pc=0x" << ctx->pc
                          << " ra=0x" << getRegU32(ctx, 31)
                          << std::dec << std::endl;
            }
        });

        // PS2X_EE_SIFDMA_LOG=1: one line per EE -> IOP sceSifSetDma descriptor (source, IOP destination, size, attr).
        static const bool logEeSifDma = [] { const char *v = std::getenv("PS2X_EE_SIFDMA_LOG"); return v && *v == '1'; }();
        if (logEeSifDma && dmatAddr && count != 0u && count <= 32u)
        {
            for (uint32_t i = 0; i < count; ++i)
            {
                const uint32_t desc = listAddr + i * 16;
                std::fprintf(stderr, "[ee-sifdma] ee 0x%08x -> iop 0x%06x size=%u attr=0x%x ra=0x%x\n", READ32(desc + 0),
                             READ32(desc + 4), READ32(desc + 8), READ32(desc + 12), getRegU32(ctx, 31));
            }
        }

        if (!dmatAddr || count == 0u || count > 32u)
        {
            setReturnS32(ctx, 0);
            return;
        }

        std::array<Ps2SifDmaTransfer, 32u> pending{};
        uint32_t pendingCount = 0u;
        bool ok = true;
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t entryAddr = dmatAddr + (i * static_cast<uint32_t>(sizeof(Ps2SifDmaTransfer)));
            const uint8_t *entry = getConstMemPtr(rdram, entryAddr);
            if (!entry)
            {
                ok = false;
                break;
            }

            Ps2SifDmaTransfer xfer{};
            std::memcpy(&xfer, entry, sizeof(xfer));
            if (xfer.size <= 0)
            {
                continue;
            }

            const uint32_t sizeBytes = static_cast<uint32_t>(xfer.size);
            if (sizeBytes > PS2_RAM_SIZE)
            {
                ok = false;
                break;
            }
            if (!runtime || !canAccessEeRange(rdram, xfer.src, sizeBytes) || !runtime->isIopMemoryRange(xfer.dest, sizeBytes))
            {
                ok = false;
                break;
            }

            pending[pendingCount++] = xfer;
        }

        if (ok)
        {
            for (uint32_t i = 0; i < pendingCount; ++i)
            {
                const Ps2SifDmaTransfer &xfer = pending[i];
                if (runtime)
                {
                    PS2IopTransport::notifyTransfer(runtime, rdram, {
                                                                        ps2x::iop::SifTransferKind::SetDma,
                                                                        ps2x::iop::SifTransferPhase::BeforeCopy,
                                                                        xfer.src,
                                                                        xfer.dest,
                                                                        static_cast<uint32_t>(xfer.size),
                                                                    });
                }
                const uint32_t sizeBytes = static_cast<uint32_t>(xfer.size);
                std::vector<uint8_t> payload(sizeBytes);
                if (!readEeRange(rdram, xfer.src, payload.data(), sizeBytes) || !runtime->writeIopMemory(xfer.dest, payload.data(), payload.size()))
                {
                    ok = false;
                    break;
                }
                // PS2X_EE_SIFDMA_DUMP=<iop address hex>: the first 0x100 bytes of every EE -> IOP transfer to that address.
                static const uint32_t dumpDest = [] { const char *v = std::getenv("PS2X_EE_SIFDMA_DUMP"); return v ? static_cast<uint32_t>(std::strtoul(v, nullptr, 16)) : ~0u; }();
                if (xfer.dest == dumpDest)
                {
                    std::fprintf(stderr, "[ee-sifdma-dump] iop 0x%x size=%u:", xfer.dest, sizeBytes);
                    for (uint32_t i = 0; i + 4u <= sizeBytes && i < 0x100u; i += 4u)
                    {
                        uint32_t word;
                        std::memcpy(&word, payload.data() + i, 4u);
                        std::fprintf(stderr, " %08x", word);
                    }
                    std::fputc('\n', stderr);
                }
                if (runtime)
                {
                    PS2IopTransport::notifyTransfer(runtime, rdram, {
                                                                        ps2x::iop::SifTransferKind::SetDma,
                                                                        ps2x::iop::SifTransferPhase::AfterCopy,
                                                                        xfer.src,
                                                                        xfer.dest,
                                                                        static_cast<uint32_t>(xfer.size),
                                                                    });
                }
            }
        }

        if (!ok)
        {
            static uint32_t warnCount = 0;
            if (warnCount < 32u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    std::cerr << "sceSifSetDma failed dmat=0x" << std::hex << dmatAddr
                              << " count=0x" << count
                              << std::dec << std::endl;
                });
                ++warnCount;
            }
            setReturnS32(ctx, 0);
            return;
        }

        ps2_syscalls::dispatchDmacHandlersForCause(rdram, runtime, 5u);

        setReturnS32(ctx, static_cast<int32_t>(allocateSifDmaTransferId()));
    }

    void sceSifSetIopAddr(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnU32(ctx, getRegU32(ctx, 5));
    }

    void sceSifSetReg(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t reg = getRegU32(ctx, 4);
        const uint32_t value = getRegU32(ctx, 5);
        uint32_t prev = 0u;
        bool shouldLog = false;
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            prev = writeSifRegisterLocked(reg, value);
            shouldLog = shouldTraceSifReg(reg) && g_sifSetRegLogCount < 128u;
            if (shouldLog)
            {
                ++g_sifSetRegLogCount;
            }
        }
        if (shouldLog)
        {
            PS2_IF_AGRESSIVE_LOGS({
                auto flags = std::cerr.flags();
                std::cerr << "[sceSifSetReg] reg=0x" << std::hex << reg
                          << " prev=0x" << prev
                          << " value=0x" << value
                          << " pc=0x" << (ctx ? ctx->pc : 0u)
                          << " ra=0x" << (ctx ? getRegU32(ctx, 31) : 0u)
                          << std::dec << std::endl;
                std::cerr.flags(flags);
            });
        }
        setReturnU32(ctx, prev);
    }

    void sceSifSetRpcQueue(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2_syscalls::SifSetRpcQueue(rdram, ctx, runtime);
    }

    void sceSifSetSreg(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t reg = getRegU32(ctx, 4);
        const uint32_t value = getRegU32(ctx, 5);
        uint32_t prev = 0u;
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            auto it = g_sifSregs.find(reg);
            if (it != g_sifSregs.end())
            {
                prev = it->second;
            }
            g_sifSregs[reg] = value;
        }
        setReturnU32(ctx, prev);
    }

    void sceSifSetSysCmdBuffer(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t newBuffer = getRegU32(ctx, 4);
        uint32_t prev = 0u;
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            prev = g_sifSysCmdBuffer;
            g_sifSysCmdBuffer = newBuffer;
        }
        setReturnU32(ctx, prev);
    }

    void sceSifStopDma(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void sceSifSyncIop(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // ps2sdk iopcontrol.c SifIopSync: BOOTEND in SMFLG. libkernl's version (0x342260) also resets the TTY-init
        // flag in game memory when it passes (sceResetttyinit); that is lost when this stub is bound, so prefer leaving
        // the game's own sceSifSyncIop recompiled: it is this test plus that reset.
        const ps2x::iop::SifRegisters *sif = ps2xSifRegisters();
        const bool booted = sif && (sif->smflag.load(std::memory_order_acquire) & ps2x::iop::SifRegisters::kBootEnd) != 0u;
        setReturnS32(ctx, booted ? 1 : 0);
    }

    void sceSifWriteBackDCache(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    template <typename Ar>
    static void serializeSifStubState(Ar &ar)
    {
        std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
        ps2x::state::fields(ar, g_sifSoftRegs, g_sifSregs, g_sifCmdHandlers, g_sifCmdBuffer, g_sifSysCmdBuffer, g_sifCmdInitialized);
        std::lock_guard<std::mutex> dmaLock(g_sifDmaTransferMutex);
        ps2x::state::field(ar, g_nextSifDmaTransferId);
    }

    void saveSifStubState(ps2x::state::Writer &out)
    {
        serializeSifStubState(out);
    }

    void loadSifStubState(ps2x::state::Reader &in)
    {
        serializeSifStubState(in);
    }
}
