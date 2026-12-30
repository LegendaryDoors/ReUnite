// Reading SpongeBob SquarePants featuring Nicktoons: Globs of Doom's own state from guest RAM, for ReUnite's
// enhancements. Every address is the game's, evidenced in ("Application and game states").
#pragma once

#include "guest_ram.h"
#include "gui_widget.h"

#include <cstdint>

namespace reunite::globs
{
    // The game's objects (gp = 0x3E08F0):
    constexpr uint32_t kFlipInterval = 0x3D9434u;        // gp-0x74BC: VblankFlipHandler 0x2866F0 flips when its counter (gp-0x74B8) reaches it
    constexpr uint32_t kApp = 0x3D9890u;                 // the application object (a static one, App_Construct 0x102560; vtable 0x3BD7A0)
    constexpr uint32_t kStateManagerPointer = kApp + 0x30u; // its state manager: the stack at +4 (StateMgr_GetTop 0x13AA90)
    constexpr uint32_t kAppInLevel = kApp + 0x40u;       // a byte, App_SetInLevel 0x102EE0: 1 from AInGameState_Activate 0x13C190
    constexpr uint32_t kAppWorldPaused = kApp + 0x41u;   // a byte, App_SetWorldPaused 0x102EF0: non-zero while something holds the world
    constexpr uint32_t kInGameStateVtable = 0x3BE1C0u;   // AInGameState (AInGameState_Construct 0x13B640; class 0x3F8FD0)
    constexpr uint32_t kLoadLevelStateVtable = 0x3BE280u; // ALoadLevelState (class 0x3F9010; constructors 0x13D1A0, 0x13D220, 0x13D2B0)
    constexpr uint32_t kMoviePlayerPointer = 0x3D8F44u;  // gp-0x79AC: the movie player (stored by MoviePlayer_BaseConstruct 0x110BB0)
    constexpr uint32_t kMoviePlaying = 0x28u;            // its "playing" byte: MoviePlayer_Open 0x110ED0 sets 1, MoviePlayer_Close 0x111030 clears it

    // States the input layers and widescreen tell apart (their names from games/globs/tools/class_names.py):
    constexpr uint32_t kComboSequenceStateVtable = 0x3C0540u; // AInGameComboSequenceState: the gadget combo's button prompts
    constexpr uint32_t kFrontEndMovieStateVtable = 0x3BF810u; // AFrontEndMovieState: the legal text, the logos' movies
    constexpr uint32_t kSplashScreenStateVtable = 0x3C12D0u;  // ASplashScreenState: the title (bkg_Splash_NTSC)
    // ACheckMemoryCardState: the title puts it on top for a moment (AGameState's own create: no scene of its own, the
    // screen below stays).
    constexpr uint32_t kCheckMemoryCardStateVtable = 0x3BE880u;
    // AMovieState (constructor 0x13E710) and its subclasses without a class of their own: 0x3BE540 (0x140C00), under it
    // a level's movie 0x3BE220 (0x13D090, from the in-game state) and 0x3BE4E0 (0x140780), and the title's attract
    // movie 0x3BE420 (0x1402E0, from ASplashScreenState's 0x157F20).
    constexpr uint32_t kMovieStateVtables[] = {0x3BE320u, 0x3BE540u, 0x3BE220u, 0x3BE4E0u, 0x3BE420u};

    // The input manager's mode stack: each state pushes the mode
    // whose action map it reads (0x108420; popped by 0x1084A0), and the input object (at the manager's +8) reads the
    // map of the mode on top (0x108450, 0x109210/0x109250): an index at +0x190 (-1: empty), the modes from +0x194.
    constexpr uint32_t kInputManagerPointer = 0x3D8F3Cu; // gp-0x79B4, stored by the manager's constructor 0x107840
    constexpr uint32_t kInputModeTop = 0x190u;
    constexpr uint32_t kInputModes = 0x194u;
    constexpr uint32_t kInputModeCapacity = 10u;
    enum InputMode : uint32_t
    {
        kModeMenus = 0u,         // the menu map (input +4): every menu (ABaseMenuState), the combo's prompts
        kModeConsole = 1u,       // the developer console (+0x20)
        kModeGameplay = 2u,      // the map in play (*(input +0x40), the control scheme's)
        kModeMovie = 3u,         // movies and the level's scripted scenes (+0x48: Start or any face button skips)
        kModePressStart = 4u,    // the title (+0x64: Start)
        kModeFrontEndMovie = 7u, // the logos and attract movies (+0xB8: Cross or Start)
        kModeModelViewer = 10u,  // the developers' model viewer (+0x10C: Cross, Triangle, L1, Circle)
        kModeNone = 0xCu,        // the stack is empty: no map
    };
    // The mode on top of the stack (kModeNone when empty or unreadable).
    uint32_t inputMode(const uint8_t *rdram);

    // The widgets of the engine's GUI, XUI's elements included: Battle for Volcano
    // Island's widget in CodeWarrior's layout, the vtable at +0 and a node's links at +4 (previous) and +8 (next); the
    // children's ring ends at +0x28 and starts at +0x30 (0x253C70 draws them in that order). An XUI element (flags bit 2)
    // keeps its XUI interface at +0x54.
    constexpr gui::WidgetLayout kWidgetLayout{.nextSibling = 0x08u, .parent = 0x0Cu, .vtable = 0x00u, .matrix = 0x10u,
                                              .children = 0x28u, .firstChild = 0x30u, .anchor = 0x34u, .pivot = 0x38u,
                                              .width = 0x3Cu, .height = 0x40u, .flags = 0x48u, .size = 0x54u};

    // XUI's manager *(0x3D951C) (gp-0x73D4, built by 0x2AD2A0 in the application's init 0x105D10): its root +0x134 (a
    // canvas the screen's size, hung on the frame +0x144, a plain 640x448 widget without a parent) and its current scene
    // +0x138. A scene's focused control +0x140, its transition state +0x9C (4 to 7: moving in or out, no focus change);
    // a control's navigation targets +0xD4, +0xD8, +0xDC, +0xE0 (left, right, up, down; their ids at +0xC4..+0xD0).
    constexpr uint32_t kXuiManagerPointer = 0x3D951Cu;
    constexpr uint32_t kXuiRoot = 0x134u;
    constexpr uint32_t kXuiCurrentScene = 0x138u;
    constexpr uint32_t kSceneFocus = 0x140u;
    constexpr uint32_t kSceneTransition = 0x9Cu;
    constexpr uint32_t kControlNavTargets = 0xD4u;

    // The state object on top of the application's state stack, and its vtable (0 before there is one).
    uint32_t topState(const uint8_t *rdram);
    uint32_t topStateVtable(const uint8_t *rdram);
    // The vtable of the state under the top one (0 when there is none).
    uint32_t stateBelowTopVtable(const uint8_t *rdram);

    // A pre-rendered movie is playing (the movie player's own flag).
    bool moviePlaying(const uint8_t *rdram);

    // Gameplay: the in-game state is on top of the application's state stack, the level is in play, nothing holds the
    // world and no movie is playing. Everything else (boot screens, menus, movies, the loading screen) is not.
    bool inGameplay(const uint8_t *rdram);

    // A level is loading: the loading state is on top, or the in-game state is and its level is not in play.
    bool loadingLevel(const uint8_t *rdram);
}
