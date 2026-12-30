// Modified by ReUnite (2026-10-23): IOMAN's file calls (open/close/read/write/lseek/ioctl and the name and directory calls) with
// a file table, the tty handles, a host-backed `cdrom` device and dispatch to AddDrv'd guest drivers.
#include "iop_ioman.h"

#include "../core/iop_cpu.h"
#include "../core/iop_memory.h"
#include "../services/iop_rpc.h"
#include "ps2x/iop/iop_host.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace ps2x::iop::detail
{
    namespace
    {
        // IOP errno (ps2sdk common/include/errno.h); ioman returns them negated.
        constexpr int32_t kEPERM = 1;
        constexpr int32_t kENOENT = 2;
        constexpr int32_t kEIO = 5;
        constexpr int32_t kEBADF = 9;
        constexpr int32_t kENODEV = 19;
        constexpr int32_t kEINVAL = 22;
        constexpr int32_t kEMFILE = 24;

        constexpr int32_t kModeRead = 1;  // FIO_O_RDONLY
        constexpr int32_t kModeWrite = 2; // FIO_O_WRONLY

        // iop_io_device_ops_t indices (ioman_mod.h); iomanX tables share the first 17 entries.
        constexpr uint32_t kOpInit = 0;
        constexpr uint32_t kOpDeinit = 1;
        constexpr uint32_t kOpFormat = 2;
        constexpr uint32_t kOpOpen = 3;
        constexpr uint32_t kOpClose = 4;
        constexpr uint32_t kOpRead = 5;
        constexpr uint32_t kOpWrite = 6;
        constexpr uint32_t kOpLseek = 7;
        constexpr uint32_t kOpIoctl = 8;
        constexpr uint32_t kOpRemove = 9;
        constexpr uint32_t kOpMkdir = 10;
        constexpr uint32_t kOpRmdir = 11;
        constexpr uint32_t kOpDopen = 12;
        constexpr uint32_t kOpDclose = 13;
        constexpr uint32_t kOpDread = 14;
        constexpr uint32_t kOpGetstat = 15;
        constexpr uint32_t kOpChstat = 16;

        // iop_io_file_t: mode, unit, device, privdata.
        constexpr uint32_t kRecordMode = 0u;
        constexpr uint32_t kRecordUnit = 4u;
        constexpr uint32_t kRecordDevice = 8u;
        constexpr uint32_t kRecordPrivate = 12u;

        // The block of IOP RAM for IOMAN's tables: 16 file records, a scratch record for the name calls, the tty
        // and cdrom iop_io_device_t records and their strings.
        constexpr uint32_t kTablesBytes = 0x180u;
        constexpr uint32_t kTtyDeviceOffset = 0x110u;
        constexpr uint32_t kCdromDeviceOffset = 0x124u;
        constexpr uint32_t kStringsOffset = 0x140u;
        constexpr uint32_t kDeviceTypeChar = 0x01u; // IOP_DT_CHAR
        constexpr uint32_t kDeviceTypeFs = 0x10u;   // IOP_DT_FS

        constexpr uint32_t kCdromSectorBytes = 2048u;
        constexpr uint32_t kCdromModeStream = 0x40000000u; // cdvdman: sceCdStStart-backed stream open
        constexpr uint32_t kCdromModeCache = 0x10000000u;  // cdvdman: on-disc cache (cdvd_odcinit)

        std::string toHex(uint32_t value)
        {
            char text[16];
            std::snprintf(text, sizeof(text), "%x", value);
            return text;
        }
    }

    IopIoman::IopIoman(IopHost &host, IopMemory &memory) noexcept
        : m_host(host), m_memory(memory)
    {
    }

    void IopIoman::reset()
    {
        for (File &entry : m_files)
        {
            if (entry.used && entry.hostHandle != 0u)
                m_host.closeHostFile(entry.hostHandle);
            entry = File{};
        }
        m_devices.clear();
        m_tables = 0u; // IOP RAM was reset
        m_warned.clear();
    }

    void IopIoman::warnOnce(const std::string &key, const std::string &message)
    {
        if (std::find(m_warned.begin(), m_warned.end(), key) != m_warned.end())
            return;
        m_warned.push_back(key);
        m_host.log(LogLevel::Warning, message);
    }

    // ioman's _start: the file table, then setup_tty_device opens "tty00:" twice (fds 0 and 1; ioman.c:90-102).
    bool IopIoman::ensureTables()
    {
        if (m_tables != 0u && m_memory.ownsRamRange(m_tables, kTablesBytes))
            return true;
        m_tables = m_memory.allocate(kTablesBytes, 16u);
        if (m_tables == 0u)
        {
            m_host.log(LogLevel::Error, "[IOP] no IOP RAM for IOMAN's file table");
            return false;
        }
        (void)m_memory.zeroRam(m_tables, kTablesBytes);

        const char strings[] = "tty\0CONSOLE\0cdrom\0CD-ROM \0";
        (void)m_memory.writeRam(m_tables + kStringsOffset, strings, sizeof(strings));
        const uint32_t ttyName = m_tables + kStringsOffset;
        const uint32_t ttyDesc = ttyName + 4u;
        const uint32_t cdromName = ttyDesc + 8u;
        const uint32_t cdromDesc = cdromName + 6u;

        const uint32_t tty = m_tables + kTtyDeviceOffset;
        m_memory.write32(tty, ttyName);
        m_memory.write32(tty + 4u, kDeviceTypeChar);
        m_memory.write32(tty + 8u, 1u);
        m_memory.write32(tty + 12u, ttyDesc);
        m_memory.write32(tty + 16u, 0u);
        const uint32_t cdrom = m_tables + kCdromDeviceOffset;
        m_memory.write32(cdrom, cdromName);
        m_memory.write32(cdrom + 4u, kDeviceTypeFs);
        m_memory.write32(cdrom + 8u, 1u);
        m_memory.write32(cdrom + 12u, cdromDesc);
        m_memory.write32(cdrom + 16u, 0u);

        m_devices.clear();
        m_devices.push_back({tty, 0u, "tty", Native::Tty});
        m_devices.push_back({cdrom, 0u, "cdrom", Native::Cdrom});

        for (File &entry : m_files)
            entry = File{};
        const auto openTty = [&](uint32_t fd, int32_t mode)
        {
            File &entry = m_files[fd];
            entry.used = true;
            entry.native = Native::Tty;
            entry.device = tty;
            m_memory.write32(fileRecord(fd) + kRecordMode, static_cast<uint32_t>(mode));
            m_memory.write32(fileRecord(fd) + kRecordUnit, 0u);
            m_memory.write32(fileRecord(fd) + kRecordDevice, tty);
        };
        openTty(0u, kModeRead | kModeWrite);
        openTty(1u, kModeWrite);
        return true;
    }

    int32_t IopIoman::allocateFd() const noexcept
    {
        for (uint32_t fd = 0; fd < kMaxFiles; ++fd)
        {
            if (!m_files[fd].used)
                return static_cast<int32_t>(fd);
        }
        return -1;
    }

    IopIoman::File *IopIoman::file(uint32_t fd) noexcept
    {
        if (fd >= kMaxFiles || !m_files[fd].used)
            return nullptr;
        return &m_files[fd];
    }

    // find_iop_device (ioman.c:221-268): leading spaces skipped, the device name is everything before the colon
    // with trailing digits split off as the unit, and the filename is what follows the colon.
    const IopIoman::Device *IopIoman::findDevice(uint32_t nameAddress, int32_t &unit, uint32_t &filenameAddress)
    {
        unit = 0;
        filenameAddress = 0u;
        if (nameAddress == 0u)
            return nullptr;
        const std::string name = m_memory.readString(nameAddress, 1024u);
        size_t start = 0u;
        while (start < name.size() && name[start] == ' ')
            ++start;
        const size_t colon = name.find(':', start);
        if (colon == std::string::npos)
            return nullptr;
        std::string canon = name.substr(start, colon - start);
        size_t digits = canon.size();
        while (digits > 0u && std::isdigit(static_cast<unsigned char>(canon[digits - 1u])) != 0)
            --digits;
        if (digits < canon.size())
            unit = static_cast<int32_t>(std::strtol(canon.c_str() + digits, nullptr, 10));
        canon.resize(digits);
        filenameAddress = nameAddress + static_cast<uint32_t>(colon + 1u);

        for (const Device &device : m_devices)
        {
            if (device.name == canon)
                return &device;
        }
        warnOnce("device:" + canon, "[IOP] IOMAN: unknown device '" + canon + "' (" + name + ")");
        return nullptr;
    }

    uint32_t IopIoman::deviceOperation(const Device &device, uint32_t index) const
    {
        const uint32_t operations = m_memory.read32(device.address + 16u);
        return operations != 0u ? m_memory.read32(operations + index * 4u) : 0u;
    }

    int32_t IopIoman::callDevice(const Device &device, uint32_t index, uint32_t record, uint32_t a1, uint32_t a2, uint32_t a3,
                                 IopGuestExecutor &executor)
    {
        const uint32_t function = deviceOperation(device, index);
        if (function == 0u)
            return -kEIO;
        return static_cast<int32_t>(executor.executeGuestFunction(function, record, a1, a2, a3, device.gp));
    }

    void IopIoman::releaseFile(File &entry)
    {
        if (entry.hostHandle != 0u)
            m_host.closeHostFile(entry.hostHandle);
        const auto index = static_cast<uint32_t>(&entry - m_files.data());
        (void)m_memory.zeroRam(fileRecord(index), 16u);
        entry = File{};
    }

    bool IopIoman::dispatchImport(uint16_t ordinal, IopCpuState &cpu, IopGuestExecutor &executor)
    {
        const uint32_t a0 = cpu.gpr[4];
        const uint32_t a1 = cpu.gpr[5];
        const uint32_t a2 = cpu.gpr[6];
        const uint32_t a3 = cpu.gpr[7];
        const auto setV0 = [&](int32_t value)
        {
            cpu.gpr[2] = static_cast<uint32_t>(value);
        };

        // PS2X_IOP_IO_LOG=1: every IOMAN file call with its result.
        static const bool ioLog = [] { const char *v = std::getenv("PS2X_IOP_IO_LOG"); return v && *v == '1'; }();
        const auto logCall = [&](const char *what, const std::string &detail, int32_t result)
        {
            if (ioLog)
                m_host.log(LogLevel::Info, std::string("[IOP io] ") + what + " " + detail + " -> " + std::to_string(result));
        };

        switch (ordinal)
        {
        case 4: // open(name, mode)
        {
            const int32_t result = open(a0, static_cast<int32_t>(a1), false, executor);
            logCall("open", "'" + m_memory.readString(a0, 256u) + "' mode=0x" + toHex(a1), result);
            setV0(result);
            return true;
        }
        case 5: // close(fd)
        {
            const int32_t result = close(a0, false, executor);
            logCall("close", "fd=" + std::to_string(a0), result);
            setV0(result);
            return true;
        }
        case 6: // read(fd, buffer, size)
        {
            const int32_t result = read(a0, a1, static_cast<int32_t>(a2), executor);
            logCall("read", "fd=" + std::to_string(a0) + " buf=0x" + toHex(a1) + " size=" + std::to_string(a2), result);
            setV0(result);
            return true;
        }
        case 7: // write(fd, buffer, size)
        {
            const int32_t result = write(a0, a1, static_cast<int32_t>(a2), executor);
            logCall("write", "fd=" + std::to_string(a0) + " size=" + std::to_string(a2), result);
            setV0(result);
            return true;
        }
        case 8: // lseek(fd, offset, whence)
        {
            const int32_t result = lseek(a0, static_cast<int32_t>(a1), static_cast<int32_t>(a2), executor);
            logCall("lseek", "fd=" + std::to_string(a0) + " offset=" + std::to_string(static_cast<int32_t>(a1)) + " whence=" + std::to_string(a2),
                    result);
            setV0(result);
            return true;
        }
        case 9: // ioctl(fd, cmd, param)
        {
            File *entry = file(a0);
            if (!entry)
            {
                setV0(-kEBADF);
                return true;
            }
            if (entry->native == Native::Tty)
                setV0(0);
            else if (entry->native == Native::Cdrom)
            {
                // cdvdman's cdrom_ioctl answers only its own commands (CdSetDiskCheck 0x10000 family) with -EINVAL for
                // the rest; none of this game's modules issue any.
                warnOnce("cdrom-ioctl", "[IOP] IOMAN: ioctl on cdrom is not supported by this runtime");
                setV0(-kEINVAL);
            }
            else
            {
                const Device *device = nullptr;
                for (const Device &candidate : m_devices)
                    if (candidate.address == entry->device)
                        device = &candidate;
                setV0(device ? callDevice(*device, kOpIoctl, fileRecord(a0), a1, a2, 0u, executor) : -kEBADF);
            }
            return true;
        }
        case 10: // remove(name)
        case 11: // mkdir(name)
        case 12: // rmdir(name)
        case 16: // getstat(name, stat)
        case 17: // chstat(name, stat, mask)
        case 18: // format(dev)
            setV0(nameOperation(ordinal, a0, a1, a2, executor));
            return true;
        case 13: // dopen(name)
            setV0(open(a0, 0, true, executor));
            return true;
        case 14: // dclose(fd)
            setV0(close(a0, true, executor));
            return true;
        case 15: // dread(fd, dirent)
        {
            File *entry = file(a0);
            if (!entry)
            {
                setV0(-kEBADF);
                return true;
            }
            if (entry->native != Native::None)
            {
                // The host has no directory listing for the disc image; nothing this game loads reads directories.
                warnOnce("cdrom-dread", "[IOP] IOMAN: dread on a host device is not supported by this runtime");
                setV0(-kEIO);
                return true;
            }
            const Device *device = nullptr;
            for (const Device &candidate : m_devices)
                if (candidate.address == entry->device)
                    device = &candidate;
            setV0(device ? callDevice(*device, kOpDread, fileRecord(a0), a1, 0u, 0u, executor) : -kEBADF);
            return true;
        }
        case 20: // AddDrv(device)
        {
            if (!ensureTables() || a0 == 0u || m_devices.size() >= kMaxDevices)
            {
                setV0(-1);
                return true;
            }
            const uint32_t nameAddress = m_memory.read32(a0);
            const uint32_t operations = m_memory.read32(a0 + 16u);
            const std::string name = m_memory.readString(nameAddress, 64u);
            if (nameAddress == 0u || operations == 0u || name.empty())
            {
                setV0(-1);
                return true;
            }
            // io_AddDrv (ioman.c:154-184): a device of the same name replaces nothing; the slot is taken only if init
            // succeeds.
            m_devices.push_back({a0, cpu.gpr[28], name, Native::None});
            const uint32_t init = m_memory.read32(operations + kOpInit * 4u);
            if (init != 0u)
            {
                const int32_t result = static_cast<int32_t>(executor.executeGuestFunction(init, a0, 0u, 0u, 0u, cpu.gpr[28]));
                if (result < 0)
                {
                    m_devices.pop_back();
                    setV0(-1);
                    return true;
                }
            }
            setV0(0);
            return true;
        }
        case 21: // DelDrv(name)
        {
            const std::string name = m_memory.readString(a0, 64u);
            const auto device = std::find_if(m_devices.begin(), m_devices.end(),
                                             [&](const Device &candidate) { return candidate.name == name; });
            if (device == m_devices.end() || device->native != Native::None)
            {
                setV0(-1);
                return true;
            }
            const uint32_t deinit = deviceOperation(*device, kOpDeinit);
            if (deinit != 0u)
                (void)executor.executeGuestFunction(deinit, device->address, 0u, 0u, 0u, device->gp);
            m_devices.erase(device);
            setV0(0);
            return true;
        }
        default:
            return false;
        }
    }

    // io_open / io_dopen (ioman.c:312-341, 483-510): a free record, the device, then the device's open with the
    // record, the filename after the colon and the mode; the fd is the record's index.
    int32_t IopIoman::open(uint32_t nameAddress, int32_t mode, bool directory, IopGuestExecutor &executor)
    {
        if (!ensureTables())
            return -kEMFILE;
        const int32_t fd = allocateFd();
        if (fd < 0)
            return -kEMFILE;
        int32_t unit = 0;
        uint32_t filenameAddress = 0u;
        const Device *device = findDevice(nameAddress, unit, filenameAddress);
        if (!device)
            return -kENODEV;

        File &entry = m_files[static_cast<size_t>(fd)];
        entry.used = true;
        entry.native = device->native;
        entry.device = device->address;
        entry.gp = device->gp;
        const uint32_t record = fileRecord(static_cast<uint32_t>(fd));
        m_memory.write32(record + kRecordMode, static_cast<uint32_t>(mode));
        m_memory.write32(record + kRecordUnit, static_cast<uint32_t>(unit));
        m_memory.write32(record + kRecordDevice, device->address);
        m_memory.write32(record + kRecordPrivate, 0u);

        int32_t result = 0;
        switch (device->native)
        {
        case Native::Tty:
            result = 0;
            break;
        case Native::Cdrom:
            if (directory)
            {
                warnOnce("cdrom-dopen", "[IOP] IOMAN: dopen on cdrom is not supported by this runtime");
                result = -kENOENT;
            }
            else
            {
                result = cdromOpen(entry, unit, m_memory.readString(filenameAddress, 1024u), mode);
            }
            break;
        case Native::None:
            result = callDevice(*device, directory ? kOpDopen : kOpOpen, record, filenameAddress, static_cast<uint32_t>(mode), 0u,
                                executor);
            break;
        }
        if (result < 0)
        {
            releaseFile(entry);
            return result;
        }
        return fd;
    }

    int32_t IopIoman::close(uint32_t fd, bool directory, IopGuestExecutor &executor)
    {
        File *entry = file(fd);
        if (!entry)
            return -kEBADF;
        int32_t result = 0;
        if (entry->native == Native::None)
        {
            for (const Device &candidate : m_devices)
            {
                if (candidate.address == entry->device)
                {
                    result = callDevice(candidate, directory ? kOpDclose : kOpClose, fileRecord(fd), 0u, 0u, 0u, executor);
                    break;
                }
            }
        }
        releaseFile(*entry);
        return result;
    }

    int32_t IopIoman::read(uint32_t fd, uint32_t buffer, int32_t size, IopGuestExecutor &executor)
    {
        File *entry = file(fd);
        if (!entry || (static_cast<int32_t>(m_memory.read32(fileRecord(fd) + kRecordMode)) & kModeRead) == 0)
            return -kEBADF;
        switch (entry->native)
        {
        case Native::Tty:
            return 0; // nothing to read from the console
        case Native::Cdrom:
            return cdromRead(*entry, buffer, size);
        case Native::None:
            break;
        }
        for (const Device &candidate : m_devices)
        {
            if (candidate.address == entry->device)
                return callDevice(candidate, kOpRead, fileRecord(fd), buffer, static_cast<uint32_t>(size), 0u, executor);
        }
        return -kEBADF;
    }

    int32_t IopIoman::write(uint32_t fd, uint32_t buffer, int32_t size, IopGuestExecutor &executor)
    {
        File *entry = file(fd);
        if (!entry || (static_cast<int32_t>(m_memory.read32(fileRecord(fd) + kRecordMode)) & kModeWrite) == 0)
            return -kEBADF;
        switch (entry->native)
        {
        case Native::Tty:
        {
            if (size <= 0)
                return 0;
            std::string text(static_cast<size_t>(size), '\0');
            if (!m_memory.readRam(buffer, text.data(), text.size()))
                return -kEINVAL;
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == '\0'))
                text.pop_back();
            m_host.log(LogLevel::Info, "[IOP tty] " + text);
            return size;
        }
        case Native::Cdrom:
            return -kEIO; // cdvdman's write op is IOMANX_RETURN_VALUE(EIO)
        case Native::None:
            break;
        }
        for (const Device &candidate : m_devices)
        {
            if (candidate.address == entry->device)
                return callDevice(candidate, kOpWrite, fileRecord(fd), buffer, static_cast<uint32_t>(size), 0u, executor);
        }
        return -kEBADF;
    }

    int32_t IopIoman::lseek(uint32_t fd, int32_t offset, int32_t whence, IopGuestExecutor &executor)
    {
        File *entry = file(fd);
        if (!entry)
            return -kEBADF;
        if (whence < 0 || whence > 2)
        {
            m_host.log(LogLevel::Info, "[IOP tty] invalid lseek arg"); // ioman writes this to fd 1 (ioman.c:387-394)
            return -kEINVAL;
        }
        switch (entry->native)
        {
        case Native::Tty:
            return 0;
        case Native::Cdrom:
        {
            // cdrom_lseek (cdvdman.c:2016-2055): SEEK_END takes size - offset; a result past the end is clamped to
            // the size. A negative result is clamped to 0 here (cdvdman keeps it and the next read misbehaves).
            int64_t position = -kEPERM;
            switch (whence)
            {
            case 0:
                position = offset;
                break;
            case 1:
                position = static_cast<int64_t>(entry->position) + offset;
                break;
            default:
                position = static_cast<int64_t>(entry->size) - offset;
                break;
            }
            if (position > static_cast<int64_t>(entry->size))
                position = static_cast<int64_t>(entry->size);
            if (position < 0)
                position = 0;
            entry->position = static_cast<uint64_t>(position);
            return static_cast<int32_t>(position);
        }
        case Native::None:
            break;
        }
        for (const Device &candidate : m_devices)
        {
            if (candidate.address == entry->device)
                return callDevice(candidate, kOpLseek, fileRecord(fd), static_cast<uint32_t>(offset), static_cast<uint32_t>(whence), 0u,
                                  executor);
        }
        return -kEBADF;
    }

    // remove/mkdir/rmdir/getstat/chstat/format (ioman.c:409-610): a temporary record with the device and unit, then
    // the device's operation with the filename.
    int32_t IopIoman::nameOperation(uint32_t operation, uint32_t nameAddress, uint32_t a2, uint32_t a3, IopGuestExecutor &executor)
    {
        if (!ensureTables())
            return -kENODEV;
        int32_t unit = 0;
        uint32_t filenameAddress = 0u;
        const Device *device = findDevice(nameAddress, unit, filenameAddress);
        if (!device)
            return -kENODEV;
        const uint32_t record = scratchRecord();
        (void)m_memory.zeroRam(record, 16u);
        m_memory.write32(record + kRecordUnit, static_cast<uint32_t>(unit));
        m_memory.write32(record + kRecordDevice, device->address);

        if (device->native == Native::Tty)
            return 0; // tty_dev_operations all return 0
        if (device->native == Native::Cdrom)
        {
            if (operation == 16u)
                return cdromGetstat(a2, unit, m_memory.readString(filenameAddress, 1024u));
            return -kEIO; // cdvdman: remove/mkdir/rmdir/chstat/format are IOMANX_RETURN_VALUE(EIO)
        }
        switch (operation)
        {
        case 10u:
            return callDevice(*device, kOpRemove, record, filenameAddress, 0u, 0u, executor);
        case 11u:
            return callDevice(*device, kOpMkdir, record, filenameAddress, 0u, 0u, executor);
        case 12u:
            return callDevice(*device, kOpRmdir, record, filenameAddress, 0u, 0u, executor);
        case 16u:
            return callDevice(*device, kOpGetstat, record, filenameAddress, a2, 0u, executor);
        case 17u:
            return callDevice(*device, kOpChstat, record, filenameAddress, a2, a3, executor);
        case 18u:
            return callDevice(*device, kOpFormat, record, 0u, 0u, 0u, executor);
        default:
            return -kEINVAL;
        }
    }

    // cdrom_open (cdvdman.c:1226-1383): units 0 and 1 are the disc layers; "sce_cdvd_lsn<lsn>_size<size>" opens a
    // raw extent; anything else is searched on the disc (";1" implied). The stream (0x40000000) and on-disc cache
    // (0x10000000) modes change how cdvdman reads, not what; the file's mode becomes O_RDONLY whatever was asked.
    int32_t IopIoman::cdromOpen(File &entry, int32_t unit, const std::string &filename, int32_t mode)
    {
        if (unit < 0 || unit >= 2)
            return -kENOENT;
        if ((static_cast<uint32_t>(mode) & kCdromModeStream) != 0u)
            warnOnce("cdrom-stream", "[IOP] IOMAN: cdrom stream open of '" + filename + "' served as a plain file");
        (void)kCdromModeCache;

        if (filename.rfind("sce_cdvd_lsn", 0u) == 0u)
        {
            const size_t sizeTag = filename.find("_size");
            if (sizeTag == std::string::npos)
                return -kENOENT;
            const uint32_t lsn = static_cast<uint32_t>(std::strtoul(filename.c_str() + 12, nullptr, 10));
            const uint32_t size = static_cast<uint32_t>(std::strtoul(filename.c_str() + sizeTag + 5u, nullptr, 10));
            const std::string image = m_host.hostPath(HostPathKind::CdImage);
            if (image.empty())
                return -kENOENT;
            entry.path = image;
            entry.baseOffset = static_cast<uint64_t>(lsn) * kCdromSectorBytes;
            entry.size = size;
        }
        else
        {
            entry.path = "cdrom0:" + filename;
            entry.baseOffset = 0u;
            entry.size = 0u;
        }
        entry.position = 0u;
        if (!cdromReopen(entry))
        {
            m_host.log(LogLevel::Info, "[IOP] IOMAN: cdrom open of '" + filename + "' failed: not on the disc");
            return -kENOENT;
        }
        const auto index = static_cast<uint32_t>(&entry - m_files.data());
        m_memory.write32(fileRecord(index) + kRecordMode, static_cast<uint32_t>(kModeRead));
        return 0;
    }

    bool IopIoman::cdromReopen(File &entry)
    {
        if (entry.hostHandle != 0u)
            return true;
        if (entry.baseOffset != 0u || entry.path.rfind("cdrom0:", 0u) != 0u)
        {
            entry.hostHandle = m_host.openHostFile(entry.path); // the disc image itself
            return entry.hostHandle != 0u;
        }
        const std::string translated = m_host.translateGuestPath(entry.path);
        if (translated.empty())
            return false;
        entry.hostHandle = m_host.openHostFile(translated);
        if (entry.hostHandle == 0u)
            return false;
        uint64_t size = 0u;
        if (!m_host.hostFileSize(entry.hostHandle, size))
        {
            m_host.closeHostFile(entry.hostHandle);
            entry.hostHandle = 0u;
            return false;
        }
        entry.size = size;
        return true;
    }

    // cdrom_internal_read (cdvdman.c:1419-1451): a negative count is -EINVAL, the count is clamped to what is left
    // of the file, and the read position advances by what was read.
    int32_t IopIoman::cdromRead(File &entry, uint32_t buffer, int32_t size)
    {
        if (size < 0)
            return -kEINVAL;
        if (!cdromReopen(entry))
            return -kEIO;
        const uint64_t remaining = entry.position < entry.size ? entry.size - entry.position : 0u;
        const size_t count = static_cast<size_t>(std::min<uint64_t>(static_cast<uint64_t>(size), remaining));
        if (count == 0u)
            return 0;
        if (!m_memory.isRamRange(buffer, count))
            return -kEINVAL;
        std::vector<uint8_t> bytes(count);
        size_t bytesRead = 0u;
        if (!m_host.readHostFile(entry.hostHandle, entry.baseOffset + entry.position, bytes.data(), count, bytesRead))
            return -kEIO;
        if (!m_memory.writeRam(buffer, bytes.data(), bytesRead))
            return -kEIO;
        entry.position += bytesRead;
        return static_cast<int32_t>(bytesRead);
    }

    // cdrom_getstat (cdvdman.c:734-777): io_stat_t {mode, attr, size, ctime[8], atime[8], mtime[8], hisize}; the
    // mode is the ISO record's type with read permission. The dates stay zero here (the host does not expose
    // the ISO record's timestamp), and the exact permission bits cdvdman sets are unverified.
    int32_t IopIoman::cdromGetstat(uint32_t statAddress, int32_t unit, const std::string &filename)
    {
        if (unit < 0 || unit >= 2)
            return -kENOENT;
        if (statAddress == 0u || !m_memory.isRamRange(statAddress, 40u))
            return -kEINVAL;
        File probe;
        probe.path = "cdrom0:" + filename;
        if (!cdromReopen(probe))
            return -kENOENT;
        m_host.closeHostFile(probe.hostHandle);
        (void)m_memory.zeroRam(statAddress, 40u);
        m_memory.write32(statAddress, 0x10u | 0x4u); // FIO_SO_IFREG | FIO_SO_IROTH
        m_memory.write32(statAddress + 8u, static_cast<uint32_t>(probe.size));
        m_memory.write32(statAddress + 36u, static_cast<uint32_t>(probe.size >> 32));
        return 0;
    }
}
