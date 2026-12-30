// What the game's developers left in it and its retail menus never show,
// offered with [Gameplay] LevelSelect=2: the developers' menu behind the main menu's EXTRAS (extras.cpp), the text console
// (console.cpp); and the photo mode (photo_mode.cpp), which every setting has.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace reunite::globs
{
    // The port's page of guest memory (ps2x::port_memory), shared out: the console's keyboard device, the model viewer's
    // name, the movie list.
    constexpr uint32_t kPortConsole = 0x000u; // 0x300 bytes
    constexpr uint32_t kPortModelName = 0x300u; // 0x80 bytes: the file's name, the model's
    constexpr uint32_t kPortMovieList = 0x400u; // 0x300 bytes

    // REUNITE_LEVEL_SELECT is 2: the fifth entry of the main menu is EXTRAS.
    bool extrasOn();
    // The next opening of CREDITS opens the developers' menu instead (the EXTRAS entry was pressed), or not any more.
    void askForExtras(bool asked);

    void installExtras(PS2Runtime &runtime);
    void installConsole(PS2Runtime &runtime);
    void installPhotoMode(PS2Runtime &runtime);
}
