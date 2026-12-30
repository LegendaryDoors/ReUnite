// ReUnite, GPL-3.0. Finding and checking the player's disc image of a game. Adapted from urban-reign-recomp's
// src/urban/game_disc (GPL-3.0; see CREDITS.md).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace reunite
{
    // A game's disc as the recompiled code needs it: the executable SYSTEM.CNF boots, and that file's SHA-256 (the
    // recompiled code comes from exactly this executable).
    struct GameDisc
    {
        const char *serial;        // "SLUS-21284"
        const char *bootElfName;   // "SLUS_212.84", in the disc's root
        const char *bootElfSha256; // lower-case hex
    };

    struct DiscCheck
    {
        bool ok = false;
        std::string error;
        std::filesystem::path bootElfPath; // the executable, extracted into the cache folder for the runtime's loader
    };

    // The first .iso in these folders whose SYSTEM.CNF boots the game's executable; empty if none.
    std::filesystem::path findDiscImage(const GameDisc &game, const std::vector<std::filesystem::path> &folders);

    // Mounts the image, checks that it boots the game's executable and that the executable's SHA-256 matches, and
    // extracts it into cacheDir.
    DiscCheck checkDiscAndExtractElf(const GameDisc &game, const std::filesystem::path &image,
                                     const std::filesystem::path &cacheDir);
}
