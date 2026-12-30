// ReUnite, GPL-3.0. See iso9660.h.
#include "iso9660.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <limits>

namespace reunite
{
    namespace
    {
        // PS2CdImage's limits (runtime/ps2xRuntime/src/lib/ps2_cd_image.cpp): deeper or bigger means a damaged image.
        constexpr int kMaxDepth = 16;
        constexpr uint32_t kMaxDirectoryBytes = 64u << 20;
        // Volume descriptors looked at from sector 16 for the primary one (a real disc has it first).
        constexpr uint32_t kMaxDescriptors = 64u;

        uint32_t le32(const uint8_t *p)
        {
            return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
        }

        bool seekFile(std::FILE *file, uint64_t offset)
        {
#if defined(_WIN32)
            return offset <= uint64_t(std::numeric_limits<int64_t>::max()) &&
                   _fseeki64(file, int64_t(offset), SEEK_SET) == 0;
#else
            return offset <= uint64_t(std::numeric_limits<off_t>::max()) && fseeko(file, off_t(offset), SEEK_SET) == 0;
#endif
        }
    }

    std::string Iso9660::normalize(std::string_view path)
    {
        // PS2CdImage::normalizeKey's rules, so both readers name a file the same way.
        const size_t colon = path.find(':');
        if (colon != std::string_view::npos && colon < 8)
            path.remove_prefix(colon + 1);
        const size_t version = path.rfind(';');
        if (version != std::string_view::npos)
            path = path.substr(0, version);
        std::string key;
        key.reserve(path.size());
        for (char c : path)
        {
            if (c == '\\')
                c = '/';
            if (c == '/' && (key.empty() || key.back() == '/'))
                continue;
            key.push_back(char(std::toupper(static_cast<unsigned char>(c))));
        }
        while (!key.empty() && (key.back() == '/' || key.back() == '.'))
            key.pop_back();
        return key;
    }

    bool Iso9660::open(const std::filesystem::path &image, std::string &error)
    {
        Iso9660 volume;
#if defined(_WIN32)
        std::FILE *file = ::_wfopen(image.c_str(), L"rb");
#else
        std::FILE *file = std::fopen(image.c_str(), "rb");
#endif
        if (!file)
        {
            error = "the file cannot be opened";
            return false;
        }
        volume.m_file.reset(file, [](std::FILE *f) { std::fclose(f); });
        std::error_code sizeError;
        volume.m_size = std::filesystem::file_size(image, sizeError);
        if (sizeError)
        {
            error = "the file cannot be read";
            return false;
        }
        if (!volume.mount(error))
            return false;
        *this = std::move(volume);
        return true;
    }

    bool Iso9660::openNested(const Iso9660 &outer, std::string_view path, std::string &error)
    {
        const Entry *entry = outer.find(path);
        if (!entry || entry->directory)
        {
            error = "the disc has no " + normalize(path);
            return false;
        }
        const uint64_t start = uint64_t(entry->lba) * kSectorSize;
        if (start > outer.m_size || entry->size > outer.m_size - start)
        {
            error = normalize(path) + " runs past the end of the disc image (a cut-short copy?)";
            return false;
        }
        Iso9660 volume; // built aside: `outer` may be *this
        volume.m_file = outer.m_file;
        volume.m_base = outer.m_base + start;
        volume.m_size = entry->size;
        if (!volume.mount(error))
        {
            error = normalize(path) + ": " + error;
            return false;
        }
        *this = std::move(volume);
        return true;
    }

    const Iso9660::Entry *Iso9660::find(std::string_view path) const
    {
        const auto it = m_entries.find(normalize(path));
        return it == m_entries.end() ? nullptr : &it->second;
    }

    bool Iso9660::read(const Entry &entry, std::vector<uint8_t> &out, uint32_t maxBytes) const
    {
        const uint64_t start = uint64_t(entry.lba) * kSectorSize;
        if (entry.directory || entry.size > maxBytes || start > m_size || entry.size > m_size - start)
            return false;
        out.resize(entry.size);
        return readBytes(start, out.data(), out.size());
    }

    bool Iso9660::readFile(std::string_view path, std::vector<uint8_t> &out, uint32_t maxBytes) const
    {
        const Entry *entry = find(path);
        return entry && read(*entry, out, maxBytes);
    }

    bool Iso9660::readBytes(uint64_t offset, void *destination, size_t size) const
    {
        if (!m_file || offset > m_size || size > m_size - offset || !seekFile(m_file.get(), m_base + offset))
            return false;
        return size == 0u || std::fread(destination, 1u, size, m_file.get()) == size;
    }

    bool Iso9660::mount(std::string &error)
    {
        std::vector<uint8_t> sector(kSectorSize);
        for (uint32_t i = 0u;; ++i)
        {
            // Type 1 is the primary descriptor; 255 ends the set.
            if (i == kMaxDescriptors || !readBytes(uint64_t(16u + i) * kSectorSize, sector.data(), kSectorSize) ||
                std::memcmp(sector.data() + 1, "CD001", 5) != 0 || sector[0] == 255u)
            {
                error = "this file is not a disc image (ISO 9660)";
                return false;
            }
            if (sector[0] == 1u)
                break;
        }
        const uint8_t *root = sector.data() + 156; // the root directory's record
        std::vector<uint32_t> visited;
        m_entries.clear();
        if (!walk(le32(root + 2), le32(root + 10), std::string(), 0, visited))
        {
            m_entries.clear();
            error = "the disc image's file list is damaged";
            return false;
        }
        return true;
    }

    bool Iso9660::walk(uint32_t lba, uint32_t size, const std::string &prefix, int depth, std::vector<uint32_t> &visited)
    {
        // A directory seen before can only be damage (ISO 9660 has no directory links); walking it again could loop.
        if (depth > kMaxDepth || size > kMaxDirectoryBytes || std::find(visited.begin(), visited.end(), lba) != visited.end())
            return false;
        visited.push_back(lba);
        std::vector<uint8_t> data(size);
        if (!readBytes(uint64_t(lba) * kSectorSize, data.data(), data.size()))
            return false;
        size_t offset = 0u;
        while (offset < data.size())
        {
            const uint8_t length = data[offset];
            if (length == 0u)
            {
                // Records never cross a sector: the rest of this one is padding.
                offset = (offset / kSectorSize + 1u) * kSectorSize;
                continue;
            }
            if (length < 34u || offset + length > data.size())
                return false;
            const uint8_t *record = data.data() + offset;
            const uint8_t nameLength = record[32];
            if (33u + nameLength > length)
                return false;
            offset += length;
            if (nameLength == 1u && (record[33] == 0u || record[33] == 1u))
                continue; // "." and ".."
            const Entry entry{le32(record + 2), le32(record + 10), (record[25] & 2u) != 0u};
            const std::string key = normalize(prefix + "/" + std::string(reinterpret_cast<const char *>(record + 33), nameLength));
            m_entries[key] = entry;
            if (entry.directory && !walk(entry.lba, entry.size, key, depth + 1, visited))
                return false;
        }
        return true;
    }
}
