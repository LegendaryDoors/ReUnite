// Modified by ReUnite (2026-10-23): sifman's flag/address exports and sifcmd's start-up drive the shared SIF registers; EE commands DMA'd into the sifcmd buffer are dispatched to the system handlers and the modules' handlers; IOP->EE DMA accepts any IOP RAM source and logs rejections.
#include "iop_rpc.h"

#include <cstdio>
#include <cstdlib>

#include "../core/iop_cpu.h"
#include "../core/iop_kernel.h"
#include "../core/iop_memory.h"
#include "ps2x/iop/iop_host.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <vector>

namespace ps2x::iop::detail
{
    namespace
    {
        constexpr uint32_t kDefaultServerPriority = 0x40u;
        constexpr uint32_t kSifCmdBufferBytes = 0x80u; // sifcmd's g_sif_pckt_buffer (ps2sdk iop/system/sifcmd/src/sifcmd.c:45)
    }

    IopRpcBridge::IopRpcBridge(IopHost &host, IopMemory &memory, IopKernel &kernel, SifRegisters &sif) noexcept
        : m_host(host), m_memory(memory), m_kernel(kernel), m_sif(sif)
    {
    }

    void IopRpcBridge::reset()
    {
        m_servers.clear();
        m_nextDmaId = 1u;
        m_sifInitialized = false;
        m_cmdBuffer = 0u; // IOP RAM was reset with it
        m_cmdScratch = 0u;
        m_eeCmdBuffer = 0u;
        m_userCmdTable = 0u;
        m_userCmdCount = 0u;
        m_sysCmdTable = 0u;
        m_sysCmdCount = 0u;
        m_sregs.fill(0u);
        m_cmdHandlers.clear();
        m_rebootRequested = false;
        m_dmaCallback.reset();
    }

    // sifman sceSifInit (ps2sdk sifman.c:121-149), run by the SIFINIT module at boot and again by any module that
    // calls it: once only. It waits for the EE kernel's SIFINIT in MSFLG, clears SMCOM and sets SIFINIT in SMFLG.
    void IopRpcBridge::initSifman()
    {
        if (m_sifInitialized)
            return;
        m_sif.iopWriteSmcom(0u);
        m_sif.iopWriteSmflag(SifRegisters::kSifInit);
        m_sifInitialized = true;
    }

    // The SIF start-up of the IOPRP modules, in boot order (ps2sdk's ports of the SDK modules): sifman sceSifInit;
    // sifcmd _start, which publishes its 0x80-byte packet receive buffer in SMCOM (sifcmd.c:145) so the EE's
    // sceSifInitCmd can read it with SifGetReg(2); then LOADFILE's sceSifInitRpc calls the IOP sceSifInitCmd, which
    // sets CMDINIT in SMFLG (sifcmd.c:159-162). EESYNC's BOOTEND follows in the caller.
    void IopRpcBridge::bootSif()
    {
        initSifman();
        if (m_cmdBuffer == 0u || !m_memory.ownsRamRange(m_cmdBuffer, kSifCmdBufferBytes))
            m_cmdBuffer = m_memory.allocate(kSifCmdBufferBytes, 64u);
        if (m_cmdBuffer == 0u)
        {
            m_host.log(LogLevel::Error, "[IOP] no IOP RAM for the sifcmd packet buffer; SMCOM stays 0");
        }
        else
        {
            (void)m_memory.zeroRam(m_cmdBuffer, kSifCmdBufferBytes);
        }
        if (m_cmdScratch == 0u || !m_memory.ownsRamRange(m_cmdScratch, kSifCmdBufferBytes))
            m_cmdScratch = m_memory.allocate(kSifCmdBufferBytes, 16u);
        m_sif.iopWriteSmcom(m_cmdBuffer);
        m_sif.iopWriteSmflag(SifRegisters::kCmdInit);
    }

    // sceSifAddCmdHandler (ps2sdk sifcmd.c:185-191): the entry {handler, harg} goes into the module's table, the
    // system one for a cid with bit 31 set, and the dispatcher's map keeps it with the module's gp.
    void IopRpcBridge::addCmdHandler(uint32_t cid, uint32_t handler, uint32_t harg, uint32_t gp)
    {
        const bool system = (cid & 0x80000000u) != 0u;
        const uint32_t index = cid & 0x7FFFFFFFu;
        const uint32_t table = system ? m_sysCmdTable : m_userCmdTable;
        const uint32_t count = system ? m_sysCmdCount : m_userCmdCount;
        if (table != 0u && index < count && m_memory.isRamRange(table + index * 8u, 8u))
        {
            m_memory.write32(table + index * 8u, handler);
            m_memory.write32(table + index * 8u + 4u, harg);
        }
        if (handler == 0u)
            m_cmdHandlers.erase(cid);
        else
            m_cmdHandlers[cid] = CmdHandler{handler, harg, gp};
    }

    void IopRpcBridge::removeCmdHandler(uint32_t cid)
    {
        addCmdHandler(cid, 0u, 0u, 0u);
    }

    // SET_SREG to the EE (iop sifrpc.c sends {0, 1} once the EE's command buffer is known: "RPC initialised").
    void IopRpcBridge::sendSetSreg(uint32_t index, uint32_t value)
    {
        std::array<uint32_t, 6> packet{0x18u, 0u, 0x80000001u, 0u, index, value};
        (void)m_host.sendSifCommand(0x80000001u, packet.data(), sizeof(packet));
    }

    bool IopRpcBridge::takeRebootRequest() noexcept
    {
        const bool requested = m_rebootRequested;
        m_rebootRequested = false;
        return requested;
    }

    // The IOP sifcmd's dispatcher (_sceSifCmdIntrHdlr, the SIF1 DMA interrupt on a console): the packet in the receive
    // buffer is copied out (the buffer is free again for the next DMA), then handled by command id. The header:
    // byte 0 psize, bits 8-31 dsize, +4 the data block's IOP address, +8 cid, +0xC opt.
    void IopRpcBridge::dispatchEeCommand(IopGuestExecutor &executor)
    {
        const uint32_t word0 = m_memory.read32(m_cmdBuffer);
        const uint32_t psize = word0 & 0xFFu;
        const uint32_t cid = m_memory.read32(m_cmdBuffer + 8u);
        const uint32_t opt = m_memory.read32(m_cmdBuffer + 0xCu);
        if (psize < 16u || psize > kSifCmdBufferBytes - 16u)
        {
            char message[96];
            std::snprintf(message, sizeof(message), "[IOP] SIF command 0x%08x with a bad packet size %u ignored", cid, psize);
            m_host.log(LogLevel::Warning, message);
            return;
        }
        uint32_t packet = m_cmdBuffer;
        if (m_cmdScratch != 0u)
        {
            std::array<uint8_t, kSifCmdBufferBytes> bytes{};
            if (m_memory.readRam(m_cmdBuffer, bytes.data(), psize) && m_memory.writeRam(m_cmdScratch, bytes.data(), psize))
                packet = m_cmdScratch;
        }
        (void)m_memory.zeroRam(m_cmdBuffer, 4u); // the psize byte: the buffer is empty again

        switch (cid)
        {
        case 0x80000000u: // CHANGE_SADDR: the EE moved its receive buffer (sifcmd.c _change_addr)
            m_eeCmdBuffer = m_memory.read32(packet + 0x10u);
            return;
        case 0x80000001u: // SET_SREG (sifcmd.c _set_sreg)
        {
            const uint32_t index = m_memory.read32(packet + 0x10u);
            if (index < m_sregs.size())
                m_sregs[index] = m_memory.read32(packet + 0x14u);
            return;
        }
        case 0x80000002u: // INIT_CMD (sifcmd.c sif_sys_cmd_handler_init_from_ee)
            if (opt == 0u)
            {
                // The EE's sceSifInitCmd: its receive buffer, CMDINIT in MSFLG, and LOADFILE's sceSifInitRpc, which
                // waited for this, tells the EE its RPC side is up (SET_SREG 0 = 1; iop sifrpc.c:84-87).
                m_eeCmdBuffer = m_memory.read32(packet + 0x10u);
                m_sif.iopWriteMsflag(SifRegisters::kCmdInit);
                sendSetSreg(0u, 1u);
            }
            // opt 1: the EE's sceSifInitRpc ping; the IOP's init has nothing left to wait for.
            return;
        case 0x80000003u: // RESET_CMD (SDK 3.0 layout: +0x10 arglen, +0x14 mode, +0x18 the UDNL argument)
        {
            const std::string argument = m_memory.readString(packet + 0x18u, 0x50u);
            m_sif.iopWriteMsflag(SifRegisters::kCmdInit); // iop reboot.c, before the reboot
            m_rebootRequested = true;
            m_host.log(LogLevel::Info, "[IOP] RESET_CMD from the EE: '" + argument + "'; rebooting");
            return;
        }
        default:
            break;
        }

        const auto handler = m_cmdHandlers.find(cid);
        if (handler == m_cmdHandlers.end() || handler->second.handler == 0u)
        {
            static std::unordered_map<uint32_t, bool> warned;
            if (!warned[cid])
            {
                warned[cid] = true;
                char message[96];
                std::snprintf(message, sizeof(message), "[IOP] SIF command 0x%08x from the EE: no handler registered", cid);
                m_host.log(LogLevel::Warning, message);
            }
            return;
        }
        (void)executor.executeGuestFunction(handler->second.handler, packet, handler->second.harg, 0u, 0u, handler->second.gp);
    }

    uint32_t IopRpcBridge::setDma(uint32_t descriptorAddress, uint32_t descriptorCount, uint32_t &bytes)
    {
        constexpr uint32_t kDescriptorSize = 16u;
        constexpr uint32_t kMaxDescriptors = 32u;
        bytes = 0u;
        if (descriptorAddress == 0u || descriptorCount == 0u || descriptorCount > kMaxDescriptors)
            return 0u;

        struct PendingTransfer
        {
            uint32_t source = 0u;
            uint32_t destination = 0u;
            uint32_t size = 0u;
        };

        static const bool logDma = []
        {
            const char *value = std::getenv("PS2X_SIF_DMA_LOG");
            return value && *value && *value != '0';
        }();
        std::array<uint32_t, kMaxDescriptors * 4u> descriptorWords{};
        const size_t descriptorBytes = static_cast<size_t>(descriptorCount) * kDescriptorSize;
        if (!m_memory.readRam(descriptorAddress, descriptorWords.data(), descriptorBytes))
        {
            if (logDma)
                std::fprintf(stderr, "[sif-dma] rejected: descriptor table 0x%08x (%u entries) is outside IOP RAM\n", descriptorAddress,
                             descriptorCount);
            return 0u;
        }

        std::array<PendingTransfer, kMaxDescriptors> pending{};
        uint32_t pendingCount = 0u;
        uint32_t largestTransfer = 0u;
        for (uint32_t i = 0u; i < descriptorCount; ++i)
        {
            const uint32_t source = descriptorWords[i * 4u + 0u];
            const uint32_t destination = descriptorWords[i * 4u + 1u];
            const int32_t signedSize = static_cast<int32_t>(descriptorWords[i * 4u + 2u]);
            if (signedSize <= 0)
                continue;

            // Any IOP RAM is a valid source (mcserv DMAs its GetInfo result from a stack variable); only the bounds
            // matter, not whether sysmem owns the bytes.
            const uint32_t size = static_cast<uint32_t>(signedSize);
            if (!m_memory.isRamRange(source, size))
            {
                if (logDma)
                    std::fprintf(stderr, "[sif-dma] rejected: iop 0x%08x size=%u is outside IOP RAM (-> ee 0x%08x)\n", source, size,
                                 destination);
                return 0u;
            }
            pending[pendingCount++] = {source, destination, size};
            largestTransfer = std::max(largestTransfer, size);
            if (logDma)
            {
                // PS2X_SIF_DMA_LOG=1 logs every IOP->EE sceSifSetDma; =2 adds the first 128 bytes.
                char line[512];
                int len = std::snprintf(line, sizeof(line), "[sif-dma] iop 0x%06x -> ee 0x%08x size=%u", source, destination, size);
                static const bool withData = std::getenv("PS2X_SIF_DMA_LOG")[0] == '2';
                for (uint32_t b = 0u; withData && b < std::min<uint32_t>(size, 128u) && len < 500; ++b)
                    len += std::snprintf(line + len, sizeof(line) - len, "%s%02x", (b % 16u) == 0u ? " |" : " ", m_memory.read8(source + b));
                std::fprintf(stderr, "%s\n", line);
            }
        }

        std::vector<uint8_t> scratch(largestTransfer);
        for (uint32_t i = 0u; i < pendingCount; ++i)
        {
            if (!m_host.readGuest(pending[i].destination, scratch.data(), pending[i].size))
            {
                if (logDma)
                    std::fprintf(stderr, "[sif-dma] rejected: ee 0x%08x size=%u is not EE RAM\n", pending[i].destination, pending[i].size);
                return 0u;
            }
        }

        for (uint32_t i = 0u; i < pendingCount; ++i)
        {
            const PendingTransfer &transfer = pending[i];
            if (!m_memory.readRam(transfer.source, scratch.data(), transfer.size) ||
                !m_host.writeGuest(transfer.destination, scratch.data(), transfer.size))
                return 0u;
            bytes += transfer.size;
        }

        const uint32_t dmaId = m_nextDmaId++;
        if (m_nextDmaId == 0u || m_nextDmaId > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
            m_nextDmaId = 1u;
        return dmaId;
    }

    std::optional<IopRpcBridge::DmaCallback> IopRpcBridge::takeDmaCallback() noexcept
    {
        std::optional<DmaCallback> result = m_dmaCallback;
        m_dmaCallback.reset();
        return result;
    }

    bool IopRpcBridge::dispatchSifManImport(uint16_t ordinal, IopCpuState &cpu)
    {
        const auto setV0 = [&](uint32_t value)
        {
            cpu.gpr[2] = value;
        };
        switch (ordinal)
        {
        case 4: // sceSifDma2Init
            setV0(0u);
            return true;
        case 5: // sceSifInit
            initSifman();
            setV0(0u);
            return true;
        case 7: // sceSifSetDma
        {
            uint32_t bytes = 0u;
            setV0(setDma(cpu.gpr[4], cpu.gpr[5], bytes));
            return true;
        }
        case 8: // sceSifDmaStat
            setV0(0xFFFFFFFFu);
            return true;
        // The flag and address registers (ps2sdk sifman.c:464-509): the IOP's writes clear MSFLG bits and set SMFLG
        // bits; each Set returns the register after the write.
        case 21: // sceSifGetMSFlag
            setV0(m_sif.msflag.load(std::memory_order_acquire));
            return true;
        case 22: // sceSifSetMSFlag
            m_sif.iopWriteMsflag(cpu.gpr[4]);
            setV0(m_sif.msflag.load(std::memory_order_acquire));
            return true;
        case 23: // sceSifGetSMFlag
            setV0(m_sif.smflag.load(std::memory_order_acquire));
            return true;
        case 24: // sceSifSetSMFlag
            m_sif.iopWriteSmflag(cpu.gpr[4]);
            setV0(m_sif.smflag.load(std::memory_order_acquire));
            return true;
        case 25: // sceSifGetMainAddr
            setV0(m_sif.mscom.load(std::memory_order_acquire));
            return true;
        case 26: // sceSifGetSubAddr
            setV0(m_sif.smcom.load(std::memory_order_acquire));
            return true;
        case 27: // sceSifSetSubAddr
            m_sif.iopWriteSmcom(cpu.gpr[4]);
            setV0(m_sif.smcom.load(std::memory_order_acquire));
            return true;
        case 29: // sceSifCheckInit
            setV0(m_sifInitialized ? 1u : 0u);
            return true;
        case 32:
        {
            uint32_t bytes = 0u;
            const uint32_t dmaId = setDma(cpu.gpr[4], cpu.gpr[5], bytes);
            if (dmaId != 0u && cpu.gpr[6] != 0u)
                m_dmaCallback = DmaCallback{cpu.gpr[6], cpu.gpr[7], cpu.gpr[28], bytes};
            setV0(dmaId);
            return true;
        }
        default:
        {
            static std::array<bool, 64> warned{};
            if (ordinal < warned.size() && !warned[ordinal])
            {
                warned[ordinal] = true;
                char message[96];
                std::snprintf(message, sizeof(message), "[IOP] sifman import #%u is not implemented; returning 0", ordinal);
                m_host.log(LogLevel::Warning, message);
            }
            setV0(0u);
            return true;
        }
        }
    }

    bool IopRpcBridge::dispatchSifCmdImport(uint16_t ordinal, IopCpuState &cpu)
    {
        const auto setV0 = [&](uint32_t value)
        {
            cpu.gpr[2] = value;
        };
        switch (ordinal)
        {
        case 4: // sceSifInitCmd: CMDINIT in SMFLG (sifcmd.c:159-162); already set at boot (bootSif), idempotent
            m_sif.iopWriteSmflag(SifRegisters::kCmdInit);
            setV0(0);
            return true;
        case 5: // sceSifExitCmd
            setV0(0);
            return true;
        case 6: // sceSifGetSreg(index)
            setV0(cpu.gpr[4] < m_sregs.size() ? m_sregs[cpu.gpr[4]] : 0u);
            return true;
        case 7: // sceSifSetSreg(index, value)
            if (cpu.gpr[4] < m_sregs.size())
                m_sregs[cpu.gpr[4]] = cpu.gpr[5];
            setV0(0);
            return true;
        case 8: // sceSifSetCmdBuffer(table, count): the module's user command handlers; returns the previous table
        {
            const uint32_t previous = m_userCmdTable;
            m_userCmdTable = cpu.gpr[4];
            m_userCmdCount = cpu.gpr[5];
            setV0(previous);
            return true;
        }
        case 9: // sceSifSetSysCmdBuffer(table, count)
        {
            const uint32_t previous = m_sysCmdTable;
            m_sysCmdTable = cpu.gpr[4];
            m_sysCmdCount = cpu.gpr[5];
            setV0(previous);
            return true;
        }
        case 10: // sceSifAddCmdHandler(cid, handler, harg)
            addCmdHandler(cpu.gpr[4], cpu.gpr[5], cpu.gpr[6], cpu.gpr[28]);
            setV0(0);
            return true;
        case 11: // sceSifRemoveCmdHandler(cid)
            removeCmdHandler(cpu.gpr[4]);
            setV0(0);
            return true;
        case 14: // sceSifInitRpc: the boot's instance already did the CMDINIT / SET_SREG handshake (bootSif, INIT_CMD)
        case 15:
        case 16:
            setV0(0);
            return true;
        case 12: // sceSifSendCmd
        case 13: // isceSifSendCmd
        {
            constexpr uint32_t kHeaderSize = 16u;
            constexpr uint32_t kMaxPacketSize = 112u;
            const uint32_t commandId = cpu.gpr[4];
            const uint32_t packetAddress = cpu.gpr[5];
            const uint32_t packetSize = cpu.gpr[6];
            const uint32_t extraSource = cpu.gpr[7];
            const uint32_t stackPointer = cpu.gpr[29];
            const uint32_t extraDestination = m_memory.read32(stackPointer + 16u);
            const int32_t signedExtraSize = static_cast<int32_t>(m_memory.read32(stackPointer + 20u));

            if (packetAddress == 0u || packetSize < kHeaderSize || packetSize > kMaxPacketSize ||
                !m_memory.isRamRange(packetAddress, packetSize))
            {
                setV0(0u);
                return true;
            }

            std::array<uint8_t, kMaxPacketSize> packet{};
            if (!m_memory.readRam(packetAddress, packet.data(), packetSize))
            {
                setV0(0u);
                return true;
            }

            uint32_t extraSize = 0u;
            if (signedExtraSize > 0)
            {
                extraSize = static_cast<uint32_t>(signedExtraSize);
                if (extraSource == 0u || extraDestination == 0u ||
                    !m_memory.isRamRange(extraSource, extraSize) ||
                    !m_host.writeGuest(extraDestination, m_memory.ram().data() + IopMemory::physicalAddress(extraSource), extraSize))
                {
                    setV0(0u);
                    return true;
                }
            }

            const uint32_t sizeWord = packetSize | (extraSize << 8u);
            std::memcpy(packet.data() + 0u, &sizeWord, sizeof(sizeWord));
            std::memcpy(packet.data() + 4u, &extraDestination, sizeof(extraDestination));
            std::memcpy(packet.data() + 8u, &commandId, sizeof(commandId));

            if (!m_host.sendSifCommand(commandId, packet.data(), packetSize))
            {
                // A command without an EE handler is still a completed DMA on  real hardware. Only malformed packets fail above.
            }

            const uint32_t dmaId = m_nextDmaId++;
            if (m_nextDmaId == 0u || m_nextDmaId > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
                m_nextDmaId = 1u;
            setV0(dmaId);
            return true;
        }
        case 17: // sceSifRegisterRpc
        {
            RpcServer server;
            server.serverData = cpu.gpr[4];
            server.sid = cpu.gpr[5];
            server.function = cpu.gpr[6];
            server.gp = cpu.gpr[28];
            server.buffer = cpu.gpr[7];
            const uint32_t stackPointer = cpu.gpr[29];
            server.callback = m_memory.read32(stackPointer + 16u);
            server.callbackBuffer = m_memory.read32(stackPointer + 20u);
            server.queue = m_memory.read32(stackPointer + 24u);
            m_servers[server.sid] = server;
            if (server.serverData != 0u)
            {
                m_memory.write32(server.serverData + 0x20u, server.sid);
                m_memory.write32(server.serverData + 0x28u, server.function);
                m_memory.write32(server.serverData + 0x2Cu, server.buffer);
            }
            setV0(server.serverData);
            return true;
        }
        case 18:
            setV0(0);
            return true;
        case 19: // SetRpcQueue
            if (cpu.gpr[4] != 0u && m_memory.isRamRange(cpu.gpr[4], 4u))
                m_memory.write32(cpu.gpr[4], cpu.gpr[5]);
            setV0(cpu.gpr[4]);
            return true;
        case 20:
        case 21:
            setV0(0);
            return true;
        case 22: // RpcLoop
            m_kernel.sleepCurrent(cpu);
            setV0(0);
            return true;
        case 23: // sceSifGetOtherData(rd, eeSource, iopDest, size, mode): the IOP pulls data from EE memory
        {
            // MCSERV gets the data of a memory card write this way (libmc sends only the unaligned head and tail in the
            // RPC). This was a stub: every save got the stale IOP buffer, zeros or the icon.sys written just before,
            // and the game reported its saves as corrupted.
            const uint32_t source = cpu.gpr[5];
            const uint32_t dest = cpu.gpr[6];
            const uint32_t size = cpu.gpr[7];
            int32_t result = 0;
            if (size != 0u)
            {
                std::vector<uint8_t> data(size);
                if (!m_host.readGuest(source, data.data(), data.size()) || !m_memory.writeRam(dest, data.data(), data.size()))
                    result = -1;
            }
            setV0(static_cast<uint32_t>(result));
            return true;
        }
        case 24: // RemoveRpc
        {
            const uint32_t serverData = cpu.gpr[4];
            for (auto server = m_servers.begin(); server != m_servers.end(); ++server)
            {
                if (server->second.serverData == serverData)
                {
                    m_servers.erase(server);
                    break;
                }
            }
            setV0(0);
            return true;
        }
        case 25:
        case 26:
        case 27:
        case 28:
        case 29:
            setV0(0);
            return true;
        default:
            return false;
        }
    }

    RpcResult IopRpcBridge::handleRpc(const RpcRequest &request, IopGuestExecutor &executor)
    {
        RpcResult result{};
        const auto serverIt = m_servers.find(request.sid);
        if (serverIt == m_servers.end() || serverIt->second.function == 0u)
            return result;

        RpcServer &server = serverIt->second;
        if (request.send.size != 0u && server.buffer != 0u)
        {
            const uint32_t copySize = std::min<uint32_t>(request.send.size, IopMemory::RamSize - std::min(server.buffer, IopMemory::RamSize));
            if (copySize != 0u)
            {
                std::vector<uint8_t> payload(copySize);
                if (m_host.readGuest(request.send.address, payload.data(), payload.size()))
                    (void)m_memory.writeRam(server.buffer, payload.data(), payload.size());
            }
        }

        uint32_t priority = kDefaultServerPriority;
        if (server.queue != 0u && m_memory.isRamRange(server.queue, 4u))
            priority = m_kernel.threadPriority(static_cast<int>(m_memory.read32(server.queue)), kDefaultServerPriority);
        const uint32_t serverBuffer = server.buffer;
        auto copyReceive = [this, receive = request.receive, serverBuffer](uint32_t returnPointer)
        {
            if (returnPointer == 0u)
                returnPointer = serverBuffer;
            if (receive.address == 0u || receive.size == 0u || returnPointer == 0u)
                return;
            const uint32_t physical = IopMemory::physicalAddress(returnPointer);
            if (physical >= IopMemory::RamSize)
                return;
            const uint32_t copySize = std::min<uint32_t>(receive.size, IopMemory::RamSize - physical);
            (void)m_host.writeGuest(receive.address, m_memory.ram().data() + physical, copySize);
            if (copySize < receive.size)
                (void)m_host.zeroGuest(receive.address + copySize, receive.size - copySize);
        };

        // NOWAIT calls (libmc: every memory card operation) may outlive the request: a card write or format takes
        // seconds of IOP time. Running them to the end here froze the EE meanwhile; the IOP then ran ahead of it,
        // the music stream starved and came back distorted and too loud, and input stopped (PROGRESS §55).
        if ((request.mode & 0x01u) != 0u && request.callToken != 0u)
        {
            uint32_t returnPointer = 0u;
            const uint64_t token = request.callToken;
            // PS2X_IOP_NOWAIT_DEFER (default on): the EE does not wait for a NOWAIT call, so the server need not run
            // inside it. On the PS2 the IOP serves it in parallel. Urban Reign's per-frame sound call (sid 0x81000201,
            // ~1 ms of interpreted IOP each) ran on the game thread: 6.3% of it with 8 fighters (PROGRESS §66).
            static const bool defer = [] { const char *v = std::getenv("PS2X_IOP_NOWAIT_DEFER"); return !(v && *v == '0'); }();
            if (defer && executor.startServerFunctionAsync(server.function, request.function, server.buffer, request.send.size,
                                                           0u, server.gp, priority,
                                                           [this, copyReceive, token](uint32_t later)
                                                           {
                                                               copyReceive(later);
                                                               m_host.completeRpc(token);
                                                           }))
            {
                result.handled = true;
                result.pending = true;
                result.resultAddress = request.receive.address;
                result.serverDispatchPolicy = ServerDispatchPolicy::Suppress;
                return result;
            }
            const bool finished = executor.executeServerFunctionAsync(
                server.function, request.function, server.buffer, request.send.size, 0u, server.gp, priority,
                [this, copyReceive, token](uint32_t later)
                {
                    copyReceive(later);
                    m_host.completeRpc(token);
                },
                returnPointer);
            if (!finished)
            {
                result.handled = true;
                result.pending = true;
                result.resultAddress = request.receive.address;
                result.serverDispatchPolicy = ServerDispatchPolicy::Suppress;
                return result;
            }
            copyReceive(returnPointer);
        }
        else
        {
            copyReceive(executor.executeServerFunction(server.function,
                                                       request.function,
                                                       server.buffer,
                                                       request.send.size,
                                                       0u,
                                                       server.gp,
                                                       priority));
        }

        result.handled = true;
        result.resultAddress = request.receive.address;
        result.serverDispatchPolicy = ServerDispatchPolicy::Suppress;
        result.signalNowaitCompletion = true;
        result.signalCompletion = true;
        return result;
    }

    void IopRpcBridge::onSifTransfer(const SifTransfer &transfer, IopGuestExecutor &executor)
    {
        // The EE SIF transport owns the memory movement; what matters here is where it landed. A packet DMA'd into
        // the sifcmd receive buffer (the EE's sceSifSendCmd and sceSifResetIop send there) is a command to dispatch.
        if (transfer.kind == SifTransferKind::SetDma && transfer.phase == SifTransferPhase::AfterCopy &&
            m_cmdBuffer != 0u && transfer.destinationAddress == m_cmdBuffer && transfer.size >= 16u)
        {
            dispatchEeCommand(executor);
        }
    }

    void IopRpcBridge::removeServersInRange(uint32_t base, uint32_t size)
    {
        for (auto server = m_servers.begin(); server != m_servers.end();)
        {
            const uint32_t function = IopMemory::physicalAddress(server->second.function);
            if (function >= base && function < base + size)
                server = m_servers.erase(server);
            else
                ++server;
        }
    }

    bool IopRpcBridge::hasServer(uint32_t sid) const noexcept
    {
        const auto server = m_servers.find(sid);
        return server != m_servers.end() && server->second.function != 0u;
    }
}
