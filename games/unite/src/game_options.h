// ReUnite's game-specific enhancements for Nicktoons Unite! (SLUS-21284): data patches and settings applied to the
// recompiled game, never runtime changes. Each one is evidenced in the game's code ("Frame pacing", "Game states",
// "Widescreen").
#pragma once

#include <cstdint>

class PS2Runtime;

namespace reunite::options
{
    // REUNITE_FRAME_RATE=30 or 60..240 (default 60): the frame rate of gameplay (src/frame_rate.h). The game's vblank
    // handler flips when its counter reaches an interval it sets to 2 at boot and to 1 once the first movie has closed;
    // the game's time step comes from COP0 Count, so its speed stays right at any rate. Gameplay is the in-game state on
    // top of the application's state stack, the level running, no menu holding the world, no movie playing; then the
    // flip interval (0x489F0C) is pinned to 2 (30) or 1 (60 and above) and, above 60, the emulated vblank runs at that
    // rate. The menus get an even 30. Install after the runtime exists and before it runs.
    void installFrameRateHook(PS2Runtime &runtime);

    // The keyboard and mouse remap a few keys in menus (controls.ini [Pad1:Menus], [Pad1:Title], [Pad1:Upgrade]; the
    // runtime's binding layers): a frame hook switches "Menus" on whenever the game is not in gameplay (as above),
    // "Title" while a splash state is on top of the state stack (the logos, the attract demo, "Press the START button")
    // and "Upgrade" while Goddard's upgrade page is up, from the game's own state.
    // Install with the frame-rate hook.
    void installInputLayers(PS2Runtime &runtime);

    // The binding layers that apply to the game's state now (the hook above switches them on; the button prompts show
    // the keys of the same layers): bits from ps2_host_input::inputLayerBit.
    uint32_t activeInputLayers(const uint8_t *rdram);

    // REUNITE_WIDESCREEN=1 (src/widescreen.h) with this game's description (games/unite/src/widescreen.cpp). After the
    // recompiled functions are registered and before the runtime runs.
    void installWidescreen(PS2Runtime &runtime);

    // The button symbols (src/button_glyphs.h) with this game's description (games/unite/src/button_glyphs.cpp). After
    // the runtime exists and before it runs.
    void installButtonPrompts(PS2Runtime &runtime);
}
