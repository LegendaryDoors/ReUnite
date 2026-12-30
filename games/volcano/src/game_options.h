// ReUnite's enhancements for Nicktoons: Battle for Volcano Island (SLUS-21469): the game's descriptions for the shared
// options (src/frame_rate.h, src/widescreen.h), every address evidenced in.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace reunite::volcano
{
    // REUNITE_FRAME_RATE (src/frame_rate.h) with this game's pacing. Install after the runtime exists and before it runs.
    void installFrameRateHook(PS2Runtime &runtime);

    // The keyboard and mouse's menu bindings (controls.ini [Pad1:Menus], [Pad1:Title]; the runtime's binding layers):
    // a frame hook switches Menus on outside gameplay and Title on the boot sequence and the title, from the game's state.
    void installInputLayers(PS2Runtime &runtime);
    // The binding layers that apply to the game's state now (bits from ps2_host_input::inputLayerBit).
    uint32_t activeInputLayers(const uint8_t *rdram);

    // The button symbols (src/button_glyphs.h) with this game's description (games/volcano/src/button_glyphs.cpp). After
    // the runtime exists and before it runs.
    void installButtonPrompts(PS2Runtime &runtime);

    // REUNITE_WIDESCREEN=1 (src/widescreen.h) with this game's description (games/volcano/src/widescreen.cpp). After the
    // recompiled functions are registered and before the runtime runs.
    void installWidescreen(PS2Runtime &runtime);

    // The mouse in the menus (src/menu_mouse.h; games/volcano/src/menu_pointer.cpp): hovering an entry of a menu list
    // selects it, a left click on it confirms it. Install before the runtime runs.
    void installMenuPointer(PS2Runtime &runtime);

    // REUNITE_LEVEL_SELECT=1 (games/volcano/src/level_select.cpp): the game's developer level select as a sixth entry
    // of the main menu. Install before the runtime runs.
    void installLevelSelect(PS2Runtime &runtime);

    // Above the PS2's resolution (PS2X_GS_SCALE > 1; games/volcano/src/upscale_fixes.cpp): the popup boxes' pieces sample
    // only their own sub-images, so no seam shows between them. Install before the runtime runs.
    void installUpscaleFixes(PS2Runtime &runtime);
}
