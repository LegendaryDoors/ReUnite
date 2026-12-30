// Modified by ReUnite (2026-10-23): sifman's flag/address exports and sifcmd's start-up drive the shared SIF registers; EE commands DMA'd into the sifcmd buffer are dispatched to the system handlers and the modules' handlers.
#pragma once

#include <functional>

#include "ps2x/iop/iop_sif_registers.h"
#include "ps2x/iop/iop_types.h"
#include "ps2x/state_io.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>

namespace ps2x::iop
{
    class IopHost;
}

namespace ps2x::iop::detail
{
    struct IopCpuState;
    class IopKernel;
    class IopMemory;

    class IopGuestExecutor
    {
    public:
        virtual ~IopGuestExecutor() = default;

        [[nodiscard]] virtual uint32_t executeGuestFunction(uint32_t address,
                                                            uint32_t a0,
                                                            uint32_t a1,
                                                            uint32_t a2,
                                                            uint32_t a3,
                                                            uint32_t gp) = 0;
        [[nodiscard]] virtual uint32_t executeGuestFunctionWithBudget(uint32_t address,
                                                                      uint32_t a0,
                                                                      uint32_t a1,
                                                                      uint32_t a2,
                                                                      uint32_t a3,
                                                                      uint32_t gp,
                                                                      uint32_t instructionBudget)
        {
            return executeGuestFunction(address, a0, a1, a2, a3, gp);
        }
        [[nodiscard]] virtual uint32_t executeServerFunction(uint32_t address,
                                                             uint32_t a0,
                                                             uint32_t a1,
                                                             uint32_t a2,
                                                             uint32_t a3,
                                                             uint32_t gp,
                                                             uint32_t priority)
        {
            (void)priority;
            return executeGuestFunction(address, a0, a1, a2, a3, gp);
        }
        // Like executeServerFunction, for a NOWAIT call: when the server blocks, returns false and leaves it running
        // as an IOP thread; later(result) runs when it returns. Returns true with result set when it finished now.
        [[nodiscard]] virtual bool executeServerFunctionAsync(uint32_t address,
                                                              uint32_t a0,
                                                              uint32_t a1,
                                                              uint32_t a2,
                                                              uint32_t a3,
                                                              uint32_t gp,
                                                              uint32_t priority,
                                                              std::function<void(uint32_t)> later,
                                                              uint32_t &result)
        {
            (void)later;
            result = executeServerFunction(address, a0, a1, a2, a3, gp, priority);
            return true;
        }
        // PS2X_IOP_NOWAIT_DEFER: start a NOWAIT server call as a ready IOP thread without running any of it here; the
        // IOP scheduler runs it with the rest of the IOP (on the IOP worker thread) and later(result) runs when it
        // returns. Returns false when it cannot (no free slot, nested call): the caller then runs it as before.
        [[nodiscard]] virtual bool startServerFunctionAsync(uint32_t address,
                                                            uint32_t a0,
                                                            uint32_t a1,
                                                            uint32_t a2,
                                                            uint32_t a3,
                                                            uint32_t gp,
                                                            uint32_t priority,
                                                            std::function<void(uint32_t)> later)
        {
            (void)address, (void)a0, (void)a1, (void)a2, (void)a3, (void)gp, (void)priority, (void)later;
            return false;
        }
    };

    class IopRpcBridge
    {
    public:
        struct DmaCallback
        {
            uint32_t function = 0;
            uint32_t argument = 0;
            uint32_t gp = 0;
            uint32_t bytes = 0;
        };

        IopRpcBridge(IopHost &host, IopMemory &memory, IopKernel &kernel, SifRegisters &sif) noexcept;

        void reset();
        // The SIF start-up of sifman and sifcmd at IOP (re)boot: SIFINIT, the command receive buffer in SMCOM, CMDINIT.
        void bootSif();
        // The IOP sifcmd's packet receive buffer (IOP address): where EE commands are DMA'd to. 0 before bootSif.
        [[nodiscard]] uint32_t commandBuffer() const noexcept { return m_cmdBuffer; }
        [[nodiscard]] bool dispatchSifManImport(uint16_t ordinal, IopCpuState &cpu);
        [[nodiscard]] bool dispatchSifCmdImport(uint16_t ordinal, IopCpuState &cpu);
        [[nodiscard]] RpcResult handleRpc(const RpcRequest &request, IopGuestExecutor &executor);
        // An EE SIF DMA completed. A packet that landed in the sifcmd receive buffer is a command: the IOP's sifcmd
        // dispatches it (interrupt handler on a console), the system ones natively, the rest to the handler a module
        // registered. `executor` runs that handler as guest code.
        void onSifTransfer(const SifTransfer &transfer, IopGuestExecutor &executor);
        void removeServersInRange(uint32_t base, uint32_t size);
        // A RESET_CMD arrived: the IOP reboots (IopSubsystem does it, on the IOP's time). Cleared by the call.
        [[nodiscard]] bool takeRebootRequest() noexcept;

        [[nodiscard]] bool hasServer(uint32_t sid) const noexcept;
        [[nodiscard]] size_t serverCount() const noexcept { return m_servers.size(); }
        [[nodiscard]] std::optional<DmaCallback> takeDmaCallback() noexcept;

        template <typename Ar>
        void serialize(Ar &ar)
        {
            ps2x::state::fields(ar, m_servers, m_nextDmaId, m_dmaCallback, m_sifInitialized, m_cmdBuffer, m_cmdScratch,
                                m_eeCmdBuffer, m_userCmdTable, m_userCmdCount, m_sysCmdTable, m_sysCmdCount, m_sregs,
                                m_cmdHandlers);
        }

    private:
        [[nodiscard]] uint32_t setDma(uint32_t descriptorAddress, uint32_t descriptorCount, uint32_t &bytes);
        void addCmdHandler(uint32_t cid, uint32_t handler, uint32_t harg, uint32_t gp);
        void removeCmdHandler(uint32_t cid);
        void sendSetSreg(uint32_t index, uint32_t value);
        void dispatchEeCommand(IopGuestExecutor &executor);

        // sceSifAddCmdHandler's entry: the handler and its argument, and the registering module's gp.
        struct CmdHandler
        {
            uint32_t handler = 0;
            uint32_t harg = 0;
            uint32_t gp = 0;
        };

        struct RpcServer
        {
            uint32_t sid = 0;
            uint32_t serverData = 0;
            uint32_t function = 0;
            uint32_t gp = 0;
            uint32_t buffer = 0;
            uint32_t callback = 0;
            uint32_t callbackBuffer = 0;
            uint32_t queue = 0;
        };

        void initSifman();

        IopHost &m_host;
        IopMemory &m_memory;
        IopKernel &m_kernel;
        SifRegisters &m_sif;
        std::unordered_map<uint32_t, RpcServer> m_servers;
        uint32_t m_nextDmaId = 1u;
        std::optional<DmaCallback> m_dmaCallback;
        bool m_sifInitialized = false; // sifman's g_sif_inited
        uint32_t m_cmdBuffer = 0u;     // sifcmd's packet receive buffer in IOP RAM (0x80 bytes), published in SMCOM
        uint32_t m_cmdScratch = 0u;    // the copy of the packet a handler gets (the dispatcher re-arms the buffer first)
        uint32_t m_eeCmdBuffer = 0u;   // the EE's receive buffer, from INIT_CMD / CHANGE_SADDR
        uint32_t m_userCmdTable = 0u;  // sceSifSetCmdBuffer: the module's user handler table (IOP address) and its size
        uint32_t m_userCmdCount = 0u;
        uint32_t m_sysCmdTable = 0u;   // sceSifSetSysCmdBuffer
        uint32_t m_sysCmdCount = 0u;
        std::array<uint32_t, 32> m_sregs{}; // the IOP sifcmd's software registers (SET_SREG from the EE, sceSifSetSreg)
        std::unordered_map<uint32_t, CmdHandler> m_cmdHandlers; // by command id (bit 31 set: system)
        bool m_rebootRequested = false;
    };
}
