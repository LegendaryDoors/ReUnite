// Reading Nicktoons: Attack of the Toybots' own state from guest RAM, for ReUnite's enhancements. Every address is the
// game's, evidenced in ("Boot, interrupts and the flip", "Application and game states").
#pragma once

#include "guest_ram.h"
#include "gui_widget.h"

#include <cstdint>

namespace reunite::toybots
{
    // The game's objects (gp = 0x3B17F0):
    constexpr uint32_t kFlipInterval = 0x3AC504u;        // gp-0x52EC: the vblank handler 0x27F648 flips when its counter (0x3AC508) reaches it
    constexpr uint32_t kStateManagerPointer = 0x3AAADCu; // gp-0x6D14 (also the application's +0x24): its state stack at +4 (StateMgr_GetTop 0x13AD18)
    constexpr uint32_t kInGameStateVtable = 0x370CB0u;   // AInGameState (constructor 0x13B780 stores it at +0)
    constexpr uint32_t kLoadLevelStateVtable = 0x370FA8u; // ALoadLevelState (constructors 0x13D528, 0x13D5A8, 0x13D630)
    constexpr uint32_t kMovieStateVtable = 0x371080u;    // AMovieState (constructor 0x13E9A8)
    constexpr uint32_t kLevelMovieStateVtable = 0x371760u; // a level's movie (constructor 0x140FF0, from the in-game state's 0x13CC58; AMovieState's class 0x3D15E0)
    // The boot and the title (each class's name follows its vtable): the autosave notice, the logos and the intro movie,
    // the start-up memory card load, and the title ("Press START button"; its attract movies are AFrontEndMovieState's).
    constexpr uint32_t kAppInitStateVtable = 0x3700A8u;        // AAppInitState
    constexpr uint32_t kFrontEndMovieStateVtable = 0x3732F0u;  // AFrontEndMovieState
    constexpr uint32_t kSaveLoadStartAppStateVtable = 0x371188u; // ASaveLoadStartAppState
    constexpr uint32_t kSplashScreenStateVtable = 0x374FF8u;   // ASplashScreenState (class 0x3D2338, registered by 0x153820)
    constexpr uint32_t kApp = 0x3B0150u;                 // the application object (gp-0x16A0)
    constexpr uint32_t kAppInLevel = kApp + 0x34u;       // App_SetInLevel 0x102BD0: 1 from AInGameState's activate (0x13C4F8)
    constexpr uint32_t kAppWorldPaused = kApp + 0x38u;   // App_SetWorldPaused 0x102BD8: non-zero while something holds the world
    constexpr uint32_t kMoviePlayerPointer = 0x3AA614u;  // the movie player (stored by MoviePlayer_BaseConstruct 0x10F448)
    constexpr uint32_t kMoviePlaying = 0x38u;            // its "playing" flag: MoviePlayer_Open (0x10F668) sets 1, MoviePlayer_Close (0x10F790) clears it

    // The widgets of the GUI tree and of XUI (XUI's elements are the same widgets):
    // Battle for Volcano Island's layout. The vtable is at +8 (a TXUIElement's second one at +0x54).
    constexpr gui::WidgetLayout kWidgetLayout{.nextSibling = 0x04u, .parent = 0x0Cu, .vtable = 0x08u, .matrix = 0x10u,
                                              .children = 0x28u, .firstChild = 0x2Cu, .anchor = 0x34u, .pivot = 0x38u,
                                              .width = 0x3Cu, .height = 0x40u, .flags = 0x48u, .size = 0x54u};

    // XUI: the manager *(0x3AC944); its root +0x138 (910x586, scaled to the screen
    // at start-up, hung at the centre of XUI's top widget, 640x448 with no parent: the frame) and its current scene
    // +0x13C. A scene's focused control +0x144, its transition state +0x9C (4 and 6: moving in or out, no focus change);
    // a control's navigation targets +0xD0, +0xD4, +0xD8, +0xDC (left, right, up, down).
    constexpr uint32_t kXuiManagerPointer = 0x3AC944u;
    constexpr uint32_t kXuiRoot = 0x138u;
    constexpr uint32_t kXuiCurrentScene = 0x13Cu;
    constexpr uint32_t kSceneFocus = 0x144u;
    constexpr uint32_t kSceneTransition = 0x9Cu;
    constexpr uint32_t kControlNavTargets = 0xD0u;

    // The state object on top of the application's state stack, and its vtable (0 before there is one).
    uint32_t topState(const uint8_t *rdram);
    uint32_t topStateVtable(const uint8_t *rdram);

    // A pre-rendered movie is playing (the movie player's own flag).
    bool moviePlaying(const uint8_t *rdram);

    // Gameplay: the in-game state is on top of the application's state stack, the level is in play, nothing holds the
    // world and no movie is playing. Everything else (boot screens, menus, movies, the loading screen) is not.
    bool inGameplay(const uint8_t *rdram);

    // A level is loading: the loading state is on top (it runs the whole loading, then the in-game state replaces it), or
    // the in-game state is and its level is not in play.
    bool loadingLevel(const uint8_t *rdram);

    // The levels: /DATA/LEVELS.TRB's LevelsMain, loaded at start
    // into *(*0x3AA5A0 + 0x14) (0x105318): +0 the count, +4 a pointer to the entries, 0x44 bytes each (+0 the name, +0x3C
    // mech: 1 for A1L5_Amitypark_MECH, A3L2_Retroville_MECH and MP_MECH_01). The level being played is the progress
    // object's +4 (*(0x3AB31C); 0x192800 sets it as a level starts).
    constexpr uint32_t kLevelTablePointer = 0x3AA5A0u;
    constexpr uint32_t kLevelTableData = 0x14u;
    constexpr uint32_t kLevelTableCount = 0x00u;
    constexpr uint32_t kLevelTableEntries = 0x04u;
    constexpr uint32_t kLevelEntrySize = 0x44u;
    constexpr uint32_t kLevelName = 0x00u;
    constexpr uint32_t kLevelMech = 0x3Cu;
    constexpr uint32_t kMaxLevels = 64u;
    constexpr uint32_t kProgressPointer = 0x3AB31Cu;
    constexpr uint32_t kProgressLevel = 0x04u;

    // The current level's LevelsMain entry (0 before the table is loaded or when the index is out of it).
    uint32_t levelEntry(const uint8_t *rdram);
    // The current level is a mech level (the player drives a mech).
    bool inMechLevel(const uint8_t *rdram);
}
