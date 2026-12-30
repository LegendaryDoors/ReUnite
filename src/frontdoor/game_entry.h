// ReUnite, GPL-3.0. The games whose programs are built with the front door, beyond Nicktoons Unite! (slot 0, whose disc
// also draws the picker): each game's folder adds a source to ReUnite.exe (the CMake property
// REUNITE_FRONTDOOR_GAME_SOURCES) that registers its entry before main(). A game without an entry stands as its title and
// NOT INSTALLED (picker.h kGames).
#pragma once

#include "frontdoor/unite_logo.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace reunite::frontdoor
{
    struct GameEntry
    {
        size_t slot;           // its place among kGames (picker.h)
        const char *program;   // its program's name without ".exe", also its data folder's (data_dir.h)
        const char *title;     // for the log
        // Its logo from a disc image: false with a short reason when the image is not this game's or cannot be read.
        bool (*loadLogo)(const std::filesystem::path &image, LogoImage &logo, std::string &error);
    };

    // Called by a game's source at static initialisation.
    bool registerGame(const GameEntry &entry);
    const std::vector<GameEntry> &registeredGames();
}
