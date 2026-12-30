// ReUnite, GPL-3.0. See game_disc.h. Adapted from urban-reign-recomp's src/urban/game_disc.cpp (GPL-3.0; see
// CREDITS.md).
#include "game_disc.h"
#include "iso9660.h"
#include "sha256.h"
#include "runtime/ps2_cd_image.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace reunite
{
    namespace
    {
        bool readWholeFile(const PS2CdImage &image, std::string_view ps2Path, std::vector<uint8_t> &out)
        {
            PS2CdImage::Entry entry{};
            if (!image.find(ps2Path, entry) || entry.directory)
                return false;
            out.resize(static_cast<size_t>(entry.size));
            return image.read(static_cast<uint64_t>(entry.lba) * PS2CdImage::kSectorSize, out.data(), out.size());
        }

        std::string lower(std::string s)
        {
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s;
        }

        bool systemCnfBoots(const GameDisc &game, const std::vector<uint8_t> &systemCnf)
        {
            return std::string(systemCnf.begin(), systemCnf.end()).find(game.bootElfName) != std::string::npos;
        }

        // Any image whose SYSTEM.CNF boots the game's executable counts; the executable's hash is checked afterwards.
        bool bootsGame(const GameDisc &game, const std::filesystem::path &path)
        {
            // A reader of its own (iso9660.h), so probing leaves the runtime's PS2CdImage mount alone; a real SYSTEM.CNF
            // is a few dozen bytes.
            Iso9660 probe;
            std::string error;
            std::vector<uint8_t> cnf;
            return probe.open(path, error) && probe.readFile("SYSTEM.CNF", cnf, 64u << 10) && systemCnfBoots(game, cnf);
        }
    }

    std::filesystem::path findDiscImage(const GameDisc &game, const std::vector<std::filesystem::path> &folders)
    {
        for (const auto &folder : folders)
        {
            std::error_code error;
            if (!std::filesystem::is_directory(folder, error))
                continue;
            for (const auto &entry : std::filesystem::directory_iterator(folder, error))
            {
                if (entry.is_regular_file(error) && lower(entry.path().extension().string()) == ".iso" &&
                    bootsGame(game, entry.path()))
                    return entry.path();
            }
        }
        return {};
    }

    DiscCheck checkDiscAndExtractElf(const GameDisc &game, const std::filesystem::path &imagePath,
                                     const std::filesystem::path &cacheDir)
    {
        DiscCheck result;
        PS2CdImage &image = PS2CdImage::instance();
        if (!image.open(imagePath))
        {
            result.error = "cannot mount " + imagePath.string() + " as an ISO9660 disc image";
            return result;
        }
        std::vector<uint8_t> systemCnf;
        if (!readWholeFile(image, "SYSTEM.CNF", systemCnf))
        {
            result.error = "SYSTEM.CNF not found: this is not a PS2 game disc";
            return result;
        }
        if (!systemCnfBoots(game, systemCnf))
        {
            result.error = std::string("SYSTEM.CNF does not boot ") + game.bootElfName + ": this is not " + game.serial;
            return result;
        }
        std::vector<uint8_t> bootElf;
        if (!readWholeFile(image, game.bootElfName, bootElf))
        {
            result.error = std::string("the disc has no ") + game.bootElfName;
            return result;
        }
        const std::string hash = Sha256::hex(bootElf.data(), bootElf.size());
        if (hash != game.bootElfSha256)
        {
            result.error = std::string(game.bootElfName) + " SHA-256 is " + hash + "; the recompiled code was built from " +
                           game.serial + " with " + game.bootElfSha256;
            return result;
        }

        std::error_code error;
        std::filesystem::create_directories(cacheDir, error);
        result.bootElfPath = cacheDir / game.bootElfName;
        std::ofstream out(result.bootElfPath, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char *>(bootElf.data()), static_cast<std::streamsize>(bootElf.size()));
        if (!out)
        {
            result.error = "cannot write " + result.bootElfPath.string();
            return result;
        }
        result.ok = true;
        return result;
    }
}
