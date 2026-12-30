// ReUnite's enhancements for SpongeBob SquarePants featuring Nicktoons: Globs of Doom (SLUS-21818): the game's
// descriptions for the shared options (src/frame_rate.h) and its keyboard's menu layers, every address evidenced in
//
#pragma once

#include <cstdint>

class PS2Runtime;

namespace reunite::globs
{
    // REUNITE_FRAME_RATE (src/frame_rate.h) with this game's pacing. Install after the runtime exists and before it runs.
    void installFrameRateHook(PS2Runtime &runtime);

    // The keyboard and mouse's menu bindings (controls.ini [Pad1:Menus], [Pad1:Title]; the runtime's binding layers):
    // a frame hook switches them from the game's own input mode.
    void installInputLayers(PS2Runtime &runtime);
    // The binding layers that apply to the game's state now (bits from ps2_host_input::inputLayerBit).
    uint32_t activeInputLayers(const uint8_t *rdram);

    // 16:9 (games/globs/src/widescreen.cpp): the picture follows the game's own DISPLAY SETTINGS, which
    // REUNITE_WIDESCREEN=1 sets to 16:9 at the start; the title, movies and logos stay 4:3. After the recompiled
    // functions are registered and before the runtime runs.
    void installWidescreen(PS2Runtime &runtime);

    // The mouse in the menus (games/globs/src/menu_pointer.cpp, src/menu_mouse.h): hovering a button of an XUI scene
    // focuses it, a click presses it. After the recompiled functions are registered and before the runtime runs.
    void installMenuPointer(PS2Runtime &runtime);

    // The button symbols of the device in use (games/globs/src/button_glyphs.cpp, src/button_glyphs.h; config.ini
    // [Gameplay] ButtonPrompts). After the runtime exists and before it runs.
    void installButtonPrompts(PS2Runtime &runtime);

    // REUNITE_LEVEL_SELECT=1 (games/globs/src/level_select.cpp): the game's developer level select as a fifth entry of
    // the main menu. After the recompiled functions are registered and before the runtime runs.
    void installLevelSelect(PS2Runtime &runtime);
}
