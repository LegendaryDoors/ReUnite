// ReUnite, GPL-3.0. A read-only ISO 9660 directory reader for ReUnite's own looks at a disc image: findDiscImage's probe
// (disc.cpp) and the launcher's art (launcher/disc_art.cpp, which also opens the nested /DATA.ISO
// "Launcher art"). The runtime reads the game's files through its PS2CdImage singleton; this leaves that mount alone.
// Same directory rules as PS2CdImage (the first primary volume descriptor from sector 16, at most 16 levels,
// directories of at most 64 MB), every read checked against the volume's extent. Not thread-safe: one reader per
// thread (a nested volume shares its outer volume's file).
#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace reunite
{
    class Iso9660
    {
    public:
        static constexpr uint32_t kSectorSize = 2048u;

        struct Entry
        {
            uint32_t lba = 0u; // sectors from the start of the volume
            uint32_t size = 0u;
            bool directory = false;
        };

        // The volume at the start of an image file. False with a short reason (no path in it) otherwise.
        bool open(const std::filesystem::path &image, std::string &error);
        // A volume stored as a file of `outer` (Nicktoons Unite!'s /DATA.ISO); reads stay inside that file's extent.
        bool openNested(const Iso9660 &outer, std::string_view path, std::string &error);

        // Paths as PS2CdImage::normalizeKey takes them: any case, '/' or '\\', with or without a leading separator, a
        // "cdrom0:" prefix or a ";1" version. Nullptr when absent.
        const Entry *find(std::string_view path) const;
        // A whole file, if it is one, lies inside the volume and has at most maxBytes (no allocation from a damaged size).
        bool readFile(std::string_view path, std::vector<uint8_t> &out, uint32_t maxBytes) const;
        bool read(const Entry &entry, std::vector<uint8_t> &out, uint32_t maxBytes) const;

        // Every file and directory, by normalized path ("DATA/GUI/FONTS.TRB").
        const std::unordered_map<std::string, Entry> &entries() const { return m_entries; }
        // Where an entry's bytes start in the image file.
        uint64_t fileOffset(const Entry &entry) const { return m_base + uint64_t(entry.lba) * kSectorSize; }

        static std::string normalize(std::string_view path);

    private:
        bool mount(std::string &error);
        bool walk(uint32_t lba, uint32_t size, const std::string &prefix, int depth, std::vector<uint32_t> &visited);
        bool readBytes(uint64_t offset, void *destination, size_t size) const;

        std::shared_ptr<std::FILE> m_file;
        uint64_t m_base = 0u; // the volume's first byte in the file
        uint64_t m_size = 0u; // its length in bytes
        std::unordered_map<std::string, Entry> m_entries;
    };
}
