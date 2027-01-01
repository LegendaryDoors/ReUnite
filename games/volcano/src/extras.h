// What Battle for Volcano Island's developers left in it and no retail menu shows ( "Cut and hidden
// content"), offered with [Gameplay] LevelSelect=2: their sound player and test screen on the game's own Extras menu
// (extras.cpp) and their console on the keyboard (console.cpp), besides the level select of 1 (level_select.cpp).
#pragma once

#include <cstdint>

class PS2Runtime;

namespace reunite::volcano
{
    // The port's page of guest memory (ps2x::port_memory), shared out.
    constexpr uint32_t kPortConsole = 0x000u; // 0x300 bytes: the console's keyboard
    constexpr uint32_t kPortExtras = 0x300u;  // 0x100 bytes: the rows' texts, the test screen's widgets

    // REUNITE_LEVEL_SELECT is 2.
    bool extrasOn();

    // After installLevelSelect.
    void installExtras(PS2Runtime &runtime);
    void installConsole(PS2Runtime &runtime);
}
