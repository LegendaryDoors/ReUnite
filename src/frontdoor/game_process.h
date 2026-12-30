// ReUnite, GPL-3.0. Starting a game's own program from the front door (ReUnite.exe), and telling the player when it
// cannot. Kept apart from the picker: <windows.h> and raylib.h cannot share a file (CloseWindow, ShowCursor...).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace reunite::frontdoor
{
    // Starts `exe` with `arguments` (UTF-8, each quoted as Windows' command-line rules need) in the exe's folder, and
    // returns without waiting; the program may take the focus from the front door. False (with `error` set) when it
    // cannot be started.
    bool startProgram(const std::filesystem::path &exe, const std::vector<std::string> &arguments, std::string &error);

    // The command line startProgram gives the program (UTF-8), for a dry run's log.
    std::string commandLine(const std::filesystem::path &exe, const std::vector<std::string> &arguments);

    // A message box with `text` (UTF-8) over `owner` (the picker's window handle, or nullptr), titled ReUnite; also on
    // stderr. Elsewhere than Windows: stderr only.
    void showError(const std::string &text, void *owner);
}
