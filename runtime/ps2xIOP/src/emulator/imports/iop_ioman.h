// Modified by ReUnite (2026-10-23): IOMAN's file calls (open/close/read/write/lseek/ioctl and the name and directory calls) with
// a file table, the tty handles, a host-backed `cdrom` device and dispatch to AddDrv'd guest drivers.
#pragma once

#include <array>
#include <cstdint>
#include "ps2x/state_io.h"
#include <string>
#include <vector>

namespace ps2x::iop
{
    class IopHost;
}

namespace ps2x::iop::detail
{
    struct IopCpuState;
    class IopGuestExecutor;
    class IopMemory;

    // The IOP's IOMAN (IOPRP300 ioman 1.4), after ps2sdk iop/system/ioman/src/ioman.c: a 16-entry file table whose
    // fds index iop_io_file_t records in IOP RAM, `dev[unit]:path` parsing, and dispatch to the device's operation
    // table. Devices are the guest drivers registered with AddDrv (mcman's `mc`), plus the two a console gets from
    // HLE'd modules: IOMAN's own `tty` (fds 0 and 1 are opened on it at start) and CDVDMAN's `cdrom`, which reads
    // the disc image through the host (ps2sdk iop/cdvd/cdvdman/src/cdvdman.c cdrom_open/read/lseek/close).
    class IopIoman
    {
    public:
        IopIoman(IopHost &host, IopMemory &memory) noexcept;

        void reset();
        [[nodiscard]] bool dispatchImport(uint16_t ordinal, IopCpuState &cpu, IopGuestExecutor &executor);

        template <typename Ar>
        void serialize(Ar &ar)
        {
            ps2x::state::fields(ar, m_devices, m_files, m_tables);
        }

    private:
        static constexpr uint32_t kMaxDevices = 16u;
        static constexpr uint32_t kMaxFiles = 16u;

        enum class Native : uint32_t
        {
            None = 0, // a guest driver
            Tty = 1,
            Cdrom = 2,
        };

        struct Device
        {
            uint32_t address = 0u; // iop_io_device_t in IOP RAM
            uint32_t gp = 0u;      // the registering module's gp (guest drivers)
            std::string name;
            Native native = Native::None;

            template <typename Ar>
            void serialize(Ar &ar)
            {
                ps2x::state::fields(ar, address, gp, name, native);
            }
        };

        struct File
        {
            bool used = false;
            Native native = Native::None;
            uint32_t device = 0u; // iop_io_device_t
            uint32_t gp = 0u;
            // cdrom: the host file behind the fd (reopened from `path` after a state load), its size, read position
            // and, for a raw "sce_cdvd_lsn" open, the byte offset of the data in the disc image
            uint64_t hostHandle = 0u;
            uint64_t size = 0u;
            uint64_t position = 0u;
            uint64_t baseOffset = 0u;
            std::string path;

            template <typename Ar>
            void serialize(Ar &ar)
            {
                ps2x::state::fields(ar, used, native, device, gp, size, position, baseOffset, path);
            }
        };

        [[nodiscard]] bool ensureTables();
        [[nodiscard]] uint32_t fileRecord(uint32_t fd) const noexcept { return m_tables + fd * 16u; }
        [[nodiscard]] uint32_t scratchRecord() const noexcept { return m_tables + kMaxFiles * 16u; }
        [[nodiscard]] int32_t allocateFd() const noexcept;
        [[nodiscard]] File *file(uint32_t fd) noexcept;
        [[nodiscard]] const Device *findDevice(uint32_t nameAddress, int32_t &unit, uint32_t &filenameAddress);
        [[nodiscard]] uint32_t deviceOperation(const Device &device, uint32_t index) const;
        [[nodiscard]] int32_t callDevice(const Device &device, uint32_t index, uint32_t record, uint32_t a1, uint32_t a2, uint32_t a3,
                                         IopGuestExecutor &executor);
        void releaseFile(File &entry);

        [[nodiscard]] int32_t open(uint32_t nameAddress, int32_t mode, bool directory, IopGuestExecutor &executor);
        [[nodiscard]] int32_t close(uint32_t fd, bool directory, IopGuestExecutor &executor);
        [[nodiscard]] int32_t read(uint32_t fd, uint32_t buffer, int32_t size, IopGuestExecutor &executor);
        [[nodiscard]] int32_t write(uint32_t fd, uint32_t buffer, int32_t size, IopGuestExecutor &executor);
        [[nodiscard]] int32_t lseek(uint32_t fd, int32_t offset, int32_t whence, IopGuestExecutor &executor);
        [[nodiscard]] int32_t nameOperation(uint32_t operation, uint32_t nameAddress, uint32_t a2, uint32_t a3, IopGuestExecutor &executor);

        [[nodiscard]] int32_t cdromOpen(File &entry, int32_t unit, const std::string &filename, int32_t mode);
        [[nodiscard]] bool cdromReopen(File &entry);
        [[nodiscard]] int32_t cdromRead(File &entry, uint32_t buffer, int32_t size);
        [[nodiscard]] int32_t cdromGetstat(uint32_t statAddress, int32_t unit, const std::string &filename);
        void warnOnce(const std::string &key, const std::string &message);

        IopHost &m_host;
        IopMemory &m_memory;
        std::vector<Device> m_devices;
        std::array<File, kMaxFiles> m_files{};
        uint32_t m_tables = 0u; // IOP RAM: the file table, a scratch record, the tty and cdrom device records
        std::vector<std::string> m_warned;
    };
}
