// ReUnite, GPL-3.0. Windows' own Open dialog: the first-run page's "CHOOSE .ISO" and the HD texture pack's .zip file or
// folder. A file of its own because windows.h and raylib.h cannot share one (CloseWindow, Rectangle, ShowCursor...).
#pragma once

#include <filesystem>
#include <string_view>

namespace reunite::launcher
{
    // Each shows the dialog over `owner` (the window's HWND) and returns what the player chose, or an empty path when
    // they cancel (or on another system).
    std::filesystem::path chooseDiscImage(void *owner, std::string_view game); // *.iso first; "Your <game> disc image"
    std::filesystem::path chooseTexturePackZip(void *owner);  // *.zip first
    std::filesystem::path chooseTexturePackFolder(void *owner); // a folder
}
