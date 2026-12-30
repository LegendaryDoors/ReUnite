// ReUnite, GPL-3.0. Where the programs are and where each game keeps the player's files.
//
// An install holds ReUnite.exe (the front door), one exe per game and the shared libraries. Each game's files, the
// ones it writes (config.ini, controls.ini, memcards/, game_data/, its shader cache, texture dumps), live in a folder
// of its own, named after the game ("Unite"):
//   - REUNITE_DATA_DIR when set (tests, a player's own choice);
//   - else <install>\<game>\ when the install folder can be written (the ZIP extracted anywhere: everything stays in
//     one place, and an update copied over it keeps the player's files);
//   - else %LOCALAPPDATA%\ReUnite\<game>\ (an install in a read-only folder such as Program Files).
// <install>\<game>\ also carries what a release ships for the game (its shader cache seed, shadercache_pcsx2\), which
// the game copies into a data folder elsewhere when that one lacks it.
#pragma once

#include <filesystem>
#include <string_view>

namespace reunite
{
    // The folder of the running program.
    std::filesystem::path executableDirectory();

    // The game's data folder, created when missing (see above). Never empty: when nothing can be created it is the
    // install's <game> folder, and the writes there fail as they would have.
    std::filesystem::path gameDataDirectory(const std::filesystem::path &installDir, std::string_view game);

    // The game's data folder if it exists already, without creating anything (the front door reading a game's
    // config.ini); empty when the game has never run.
    std::filesystem::path existingGameDataDirectory(const std::filesystem::path &installDir, std::string_view game);

    // Copies the files of `from` (not its subfolders) into `to` where `to` has no file of that name. Returns how many.
    int copyMissingFiles(const std::filesystem::path &from, const std::filesystem::path &to);

    // The programs are Windows programs (no console window). Started with redirected output they
    // keep writing there; started from Explorer or the front door they have no stdout/stderr, and this sends both to
    // `file` (written anew each run) so a player has a log to send with a bug report. Does nothing elsewhere.
    void logToFileWhenDetached(const std::filesystem::path &file);
}
