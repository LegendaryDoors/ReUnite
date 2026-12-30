// The frame-rate option (config.ini [Gameplay] FrameRate = REUNITE_FRAME_RATE, AdaptiveFrameRate =
// PS2X_VBLANK_ADAPTIVE) for games whose vblank handler flips when a counter reaches an interval the game sets, and whose
// time step comes from COP0 Count, so their speed stays right at any rate (Blue Tongue's engine). Each game describes
// where its flip interval is and how to tell its gameplay, movies, level loading and menus apart (GamePacing).
#pragma once

#include <cstdint>

class PS2Runtime;

namespace reunite::frame_rate
{
    struct GamePacing
    {
        // The game's flip interval (a word in guest RAM): its vblank handler flips when its counter reaches it.
        uint32_t flipInterval = 0u;
        // From the game's own state: gameplay (where the option applies), a pre-rendered movie playing, a level loading.
        // Anything else is a menu (the front end, a pause menu, dialogs, cutscenes drawn by the engine).
        bool (*inGameplay)(const uint8_t *rdram) = nullptr;
        bool (*moviePlaying)(const uint8_t *rdram) = nullptr;
        bool (*loadingLevel)(const uint8_t *rdram) = nullptr;
        // The flip interval pinned in menus (2: an even 30, for menus whose frames mostly take two vblanks and so come
        // unevenly at an interval of 1), or 0 to leave them the game's own.
        uint32_t menuInterval = 0u;
        // For REUNITE_PACING_LOG=1: the vtable of the state on top of the game's state stack.
        uint32_t (*topStateVtable)(const uint8_t *rdram) = nullptr;
    };

    // REUNITE_FRAME_RATE=30 or 60..240 (default 60).
    uint32_t frameRate();
    // PS2X_VBLANK_ADAPTIVE (on unless 0).
    bool adaptive();

    // A frame hook (every vblank, on the EE thread) recognises gameplay from the game's own state and only then pins the
    // flip interval to 2 (30) or 1 (60 and above) and, above 60, runs the runtime's emulated vblank at that rate
    // (ps2x::vblank; the game renders one frame per vblank while its work for the previous frame fits in one). The boot
    // screens, the menus and the movies, which count frames, keep the mode's 60 Hz vblank. The game's clock is emulated
    // time, so a rate the machine cannot hold slows the whole game and its sound: the adaptive cap
    // (ps2x::vblank::setAdaptive) lowers the gameplay vblank to what the machine holds. REUNITE_PACING_LOG=1 logs every
    // change of the state the hook reads. Install after the runtime exists and before it runs.
    void install(PS2Runtime &runtime, const GamePacing &game);
}
