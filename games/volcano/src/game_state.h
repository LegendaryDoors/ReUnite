// Reading Nicktoons: Battle for Volcano Island's own state from guest RAM, for ReUnite's enhancements. Every address is
// the game's, evidenced in ("Interrupts, vblank and the flip", "Application, main loop and
// game states").
#pragma once

#include "guest_ram.h"
#include "gui_widget.h"

#include <cstdint>

namespace reunite::volcano
{
    // The game's objects (gp = 0x32DDF0):
    constexpr uint32_t kFlipInterval = 0x329084u;        // gp-0x4D6C: the vblank handler 0x28FFA0 flips when its counter (0x329088) reaches it
    constexpr uint32_t kStateManagerPointer = 0x327414u; // gp-0x69DC (also the application's +0x24): its state stack at +4
    constexpr uint32_t kInGameStateVtable = 0x303BE8u;   // AInGameState (constructor 0x148AD8 stores it at +0)
    constexpr uint32_t kLoadLevelStateVtable = 0x304170u; // ALoadLevelState (constructor 0x149C48): loads a level, then the in-game state follows
    constexpr uint32_t kRootStateVtable = 0x304778u;     // the application's root state, slot 1: on top alone only between two states
    constexpr uint32_t kBootSequenceStateVtable = 0x305608u; // the boot sequence (0x156B70): the legal text, the logos and their movies
    constexpr uint32_t kTitleStateVtable = 0x305F60u;    // the title: the logo over the vortex, "Press START button"
    constexpr uint32_t kArtMenuStateVtable = 0x304810u;  // AArtMenuState: the Extras' concept art (bkg_Concept01..20)
    // The level's story movies (AMovieState) and its camera flyover (AFlythroughState): both set the input context 3, whose
    // only action is Start (0x20), and skip on it (their activate 0x14C740 / 0x147D20 register the listener).
    constexpr uint32_t kMovieStateVtable = 0x3042A8u;
    constexpr uint32_t kFlythroughStateVtable = 0x303690u;
    // ATrophyViewerState: the rewards' pages (Select in a level: "Medals!" and the others), turned with L2 and R2 (the menu
    // map's actions 9 and 8; its activate 0x15B7A8).
    constexpr uint32_t kTrophyViewerStateVtable = 0x3061C0u;
    constexpr uint32_t kApp = 0x32D6F0u;                 // the application object (gp-0x700)
    constexpr uint32_t kAppInLevel = kApp + 0x34u;       // App_SetInLevel 0x102EE8: 1 from AInGameState's activate (0x1494D8), 0 from ALoadLevelState's create (0x14AE18)
    constexpr uint32_t kAppWorldPaused = kApp + 0x38u;   // App_SetWorldPaused 0x102EF0: non-zero while a pause menu, dialog or cutscene holds the world
    constexpr uint32_t kMoviePlayerPointer = 0x326C14u;  // gp-0x71DC: the movie player (stored by 0x10F3C8)
    constexpr uint32_t kMoviePlaying = 0x38u;            // its "playing" flag: MoviePlayer_Open (0x10F5F0) sets 1, MoviePlayer_Close (0x10F730) clears it

    // The GUI: the context *(0x329360) (gp-0x4A90, built by 0x29D010) and its
    // root (+4, 0x29D1C8: 640x480, anchor and pivot the centre, translation 0: the root's space has its origin at the
    // screen's centre). A widget: previous/next sibling +0/+4, the class +0x08, the parent +0x0C, the matrix
    // +0x10..+0x24 (x scale +0x10, translation +0x20/+0x24), the children's ring end +0x28 and first child +0x2C, anchor
    // +0x34, pivot +0x38, the size +0x3C/+0x40 (set by 0x29DA78), colour +0x44, flags +0x48 (bit 0 drawn); the root is
    // 0x54 bytes.
    constexpr uint32_t kGuiContextPointer = 0x329360u;
    constexpr uint32_t kGuiRoot = 0x04u;
    constexpr gui::WidgetLayout kWidgetLayout{.nextSibling = 0x04u, .parent = 0x0Cu, .vtable = 0x08u, .matrix = 0x10u,
                                              .children = 0x28u, .firstChild = 0x2Cu, .anchor = 0x34u, .pivot = 0x38u,
                                              .width = 0x3Cu, .height = 0x40u, .flags = 0x48u, .size = 0x54u};

    // The GUI's root widget (0 before the GUI exists).
    uint32_t guiRoot(const uint8_t *rdram);

    // The text of a localised string (DATA/LOCALE/ENG.TRB, UTF-16) as the game fetches it (0x2A0568(text system, id):
    // *(*(*(0x329380) + 0x148) + 4)[id], the text system at gp-0x4A70; the table's +0 is its count, 861); 0 before the
    // table is loaded or for an id past its count. The strings lie back to back: a text written in its place must not be
    // longer than the game's.
    uint32_t localeString(const uint8_t *rdram, uint32_t id);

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
}
