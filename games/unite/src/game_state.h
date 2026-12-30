// Reading Nicktoons Unite!'s own state from guest RAM, for ReUnite's enhancements (game_options.cpp, menu_pointer.cpp).
// Every address is the game's, evidenced in the game's code ("Game states", "Menus").
#pragma once

#include "guest_ram.h"
#include "gui_widget.h"

#include <cstdint>

namespace reunite::game
{
    // A GUI widget of the engine (FUN_003c5850): the next sibling +4, the parent +8 (0 while
    // detached), the 2x3 matrix of its place in the parent from +0x0C (x' = m0 x + m2 y + m4, y' = m1 x + m3 y + m5:
    // FUN_003c8640; the translation +0x1C), the children's ring end +0x24 and first child +0x28, where it hangs on its
    // parent +0x2C and its own pivot +0x30 (0..8, top-left to bottom-right: FUN_003c5a88), the size +0x34/+0x38, flags
    // +0x40 (bit 0: drawn), the class +0x48.
    constexpr gui::WidgetLayout kWidgetLayout{.nextSibling = 0x04u, .parent = 0x08u, .vtable = 0x48u, .matrix = 0x0Cu,
                                              .children = 0x24u, .firstChild = 0x28u, .anchor = 0x2Cu, .pivot = 0x30u,
                                              .width = 0x34u, .height = 0x38u, .flags = 0x40u, .size = 0x4Cu};

    // The game's objects (gp = 0x48B370):
    constexpr uint32_t kStateManagerPointer = 0x4854D4u; // DAT_004854d4: the application's state machine, its state stack at +4
    constexpr uint32_t kInGameStateVtable = 0x440D68u;   // FUN_0018a908, the in-game state's constructor, stores it at +0
    constexpr uint32_t kAppLevelRunning = 0x48E6D0u + 0x74u; // FUN_001038f0: 1 from the end of a level's loading (FUN_0018aa48) until it is left
    constexpr uint32_t kAppMenuHold = 0x48E6D0u + 0x78u;     // FUN_001038f8: non-zero while a menu holds the world (FUN_00103088 skips the world update)
    constexpr uint32_t kMoviePlayerPointer = 0x4861ECu;      // gp-0x5184: the movie player (FUN_0016b4b8)
    constexpr uint32_t kMoviePlaying = 0x38u;            // its "playing" flag: FUN_0016b6c8 (open) sets 1, FUN_0016b7c8 clears it

    // Guest RAM access (src/guest_ram.h).
    using guest::inRamRange;
    using guest::readByte;
    using guest::readFloat;
    using guest::readHalf;
    using guest::readWord;
    using guest::writeByte;
    using guest::writeFloat;
    using guest::writeHalf;
    using guest::writeWord;

    // The state object on top of the application's state stack, and its vtable (0 before there is one).
    uint32_t topState(const uint8_t *rdram);
    uint32_t topStateVtable(const uint8_t *rdram);

    // A pre-rendered movie is playing (the movie player's own flag).
    bool moviePlaying(const uint8_t *rdram);

    // The ending's save question is up: the movie state on top (SplashStateMap, vtable 0x4337D0, FUN_00106288) was
    // pushed by the end of the last level (FUN_0018b1a0 → FUN_0010e0a8(0x12, 1)) with its +0x64 set, so its activate
    // (FUN_00106668) shows "save your progress before you continue?" (string 0x125, the yes/no dialog FUN_00112f00)
    // over the front end's purple (class 0x474110, gui_plasma.ttl, sized to the root) instead of starting its first
    // movie; its update (FUN_001063e8) clears +0x64 with the answer. A menu, not one
    // of the splash screens (a movie or a full-screen picture) that state otherwise shows.
    bool endingSavePrompt(const uint8_t *rdram);

    // Goddard's upgrade page is on screen: Goddard's interface (AWeaponUpgradeState, vtable 0x46F2F0) is on top and
    // shows the upgrade page (FUN_002cd2a0, vtable 0x46EEF8 at the page's +0x48) at its +0x60.
    bool upgradePageOpen(const uint8_t *rdram);

    // The text of a localised string (DATA/LOCALE/ENG.TRB, UTF-16) as the game fetches it (FUN_003c8988:
    // *(*(*(0x48A210) + 0x1C8) + 4)[id]); 0 before the table is loaded or for an id past its count. The strings lie
    // back to back: a text written in its place must not be longer than the game's.
    uint32_t localeString(const uint8_t *rdram, uint32_t id);

    // Gameplay: the in-game state is on top of the application's state stack, the level has finished loading (the
    // in-game state itself shows the loading screen while it loads), no menu holds the world and no movie is
    // playing. Everything else (boot screens, menus, movies, the loading screen) is not.
    bool inGameplay(const uint8_t *rdram);

    // A level is loading: the loading state (vtable 0x433B10, FUN_00107390) is on top, or the in-game state is and its
    // level is not running (by the code, the loading state runs the whole loading and the in-game state is on top with
    // the level not running only while leaving it or while something cleared the flag).
    bool loadingLevel(const uint8_t *rdram);

    // A level is running (app+0x74, FUN_001038f0: from the end of its loading until it is left), whatever is on top of
    // it (the pause menu, Goddard, a dialog box, an in-engine cutscene).
    bool levelRunning(const uint8_t *rdram);
}
