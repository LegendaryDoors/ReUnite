// Added by ReUnite (2026-10-23): the SIF (SBUS) register file shared by the EE and the virtual IOP.
// Not included by any header in the generated code's precompiled headers.
#pragma once

#include <atomic>
#include <cstdint>

namespace ps2x::iop
{
    // The SIF registers as both processors see them: EE 0x1000F200-0x1000F260 and the kernel's SifSetReg/SifGetReg
    // 1-4, IOP 0x1D000000-0x1D000060 and sifman's Get/Set(MS|SM)Flag, Get/SetSubAddr. MSCOM is written by the EE and
    // SMCOM by the IOP; the flag registers are set by one side and cleared by the other (an EE write sets MSFLG bits
    // and clears SMFLG bits, an IOP write sets SMFLG bits and clears MSFLG bits; PCSX2 HwWrite.cpp / IopMem.cpp,
    // ps2sdk sifman.c). The EE thread and the IOP worker both touch it, so every field is atomic and every update is
    // one atomic operation; there is no deferred path (a flag is visible to the other side at once, as on hardware).
    struct SifRegisters
    {
        static constexpr uint32_t kSifInit = 0x10000u; // SIF_STAT_SIFINIT: sifman initialised (SMFLG), EE kernel up (MSFLG)
        static constexpr uint32_t kCmdInit = 0x20000u; // SIF_STAT_CMDINIT: sifcmd initialised
        static constexpr uint32_t kBootEnd = 0x40000u; // SIF_STAT_BOOTEND: the IOP finished (re)booting (EESYNC)

        std::atomic<uint32_t> mscom{0u};
        std::atomic<uint32_t> smcom{0u};
        std::atomic<uint32_t> msflag{0u};
        std::atomic<uint32_t> smflag{0u};
        std::atomic<uint32_t> ctrl{0u};          // SIF_CTRL (EE 0x1000F240), only bit 8 is kept
        std::atomic<uint32_t> bd6{0x1D000060u};  // EE 0x1000F260; the value PCSX2 gives it at reset (Hw.cpp)

        // EE-side writes.
        void eeWriteMscom(uint32_t value) noexcept { mscom.store(value, std::memory_order_release); }
        void eeWriteMsflag(uint32_t bits) noexcept { msflag.fetch_or(bits, std::memory_order_acq_rel); }
        void eeWriteSmflag(uint32_t bits) noexcept { smflag.fetch_and(~bits, std::memory_order_acq_rel); }

        // IOP-side writes.
        void iopWriteSmcom(uint32_t value) noexcept { smcom.store(value, std::memory_order_release); }
        void iopWriteMsflag(uint32_t bits) noexcept { msflag.fetch_and(~bits, std::memory_order_acq_rel); }
        void iopWriteSmflag(uint32_t bits) noexcept { smflag.fetch_or(bits, std::memory_order_acq_rel); }

        // Power-on state. An IOP reboot does not reset these registers: the EE clears the SMFLG bits it waits for
        // itself (libkernl sceSifResetIop) and the rebooted IOP sets them again.
        void reset() noexcept
        {
            mscom.store(0u, std::memory_order_release);
            smcom.store(0u, std::memory_order_release);
            msflag.store(0u, std::memory_order_release);
            smflag.store(0u, std::memory_order_release);
            ctrl.store(0u, std::memory_order_release);
            bd6.store(0x1D000060u, std::memory_order_release);
        }

        struct Snapshot
        {
            uint32_t mscom = 0u;
            uint32_t smcom = 0u;
            uint32_t msflag = 0u;
            uint32_t smflag = 0u;
            uint32_t ctrl = 0u;
            uint32_t bd6 = 0u;
        };

        [[nodiscard]] Snapshot snapshot() const noexcept
        {
            return {mscom.load(std::memory_order_acquire), smcom.load(std::memory_order_acquire),
                    msflag.load(std::memory_order_acquire), smflag.load(std::memory_order_acquire),
                    ctrl.load(std::memory_order_acquire), bd6.load(std::memory_order_acquire)};
        }

        void restore(const Snapshot &s) noexcept
        {
            mscom.store(s.mscom, std::memory_order_release);
            smcom.store(s.smcom, std::memory_order_release);
            msflag.store(s.msflag, std::memory_order_release);
            smflag.store(s.smflag, std::memory_order_release);
            ctrl.store(s.ctrl, std::memory_order_release);
            bd6.store(s.bd6, std::memory_order_release);
        }
    };
}
