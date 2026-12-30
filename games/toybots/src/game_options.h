// ReUnite's enhancements for Nicktoons: Attack of the Toybots (SLUS-21605): the game's descriptions for the shared
// options (src/frame_rate.h) and its keyboard's menu layers, every address evidenced in.
#pragma once

#include <cstddef>
#include <cstdint>

class PS2Runtime;

namespace reunite::toybots
{
    // REUNITE_FRAME_RATE (src/frame_rate.h) with this game's pacing. Install after the runtime exists and before it runs.
    void installFrameRateHook(PS2Runtime &runtime);

    // The keyboard and mouse's menu bindings (controls.ini [Pad1:Menus], [Pad1:Title]; the runtime's binding layers):
    // a frame hook switches Menus on outside gameplay and Title on the boot screens and the title, from the game's state.
    void installInputLayers(PS2Runtime &runtime);
    // The binding layers that apply to the game's state now (bits from ps2_host_input::inputLayerBit).
    uint32_t activeInputLayers(const uint8_t *rdram);

    // REUNITE_WIDESCREEN=1 (games/toybots/src/widescreen.cpp). After the recompiled functions are registered and before
    // the runtime runs.
    void installWidescreen(PS2Runtime &runtime);

    // The mouse in the menus (src/menu_mouse.h; games/toybots/src/menu_pointer.cpp): hovering a button focuses it, a left
    // click on it presses it. Install before the runtime runs.
    void installMenuPointer(PS2Runtime &runtime);

    // The button symbols of the device in use (src/button_glyphs.h; games/toybots/src/button_glyphs.cpp), the CONTROL
    // SETTINGS diagram's too (installControllerDiagrams). After the runtime exists and before it runs.
    void installButtonPrompts(PS2Runtime &runtime);
    // The CONTROL SETTINGS diagram rebuilt with those symbols as the game loads it (games/toybots/src/controller_picture.cpp).
    void installControllerDiagrams(PS2Runtime &runtime);
    // The symbols' binding context of a mech level's gameplay (the Mech layer; the MECH diagram shows its bindings).
    constexpr size_t kMechPromptContext = 3u;

    // REUNITE_LEVEL_SELECT=1 (games/toybots/src/level_select.cpp): the game's developer level select as a sixth entry
    // of the main menu. Install before the runtime runs.
    void installLevelSelect(PS2Runtime &runtime);
}
