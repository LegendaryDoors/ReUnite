// ReUnite's enhancements for Nicktoons: Battle for Volcano Island (see game_options.h).
#include "game_options.h"

#include "frame_rate.h"
#include "game_state.h"
#include "ps2_runtime.h"
#include "runtime/ps2_input_options.h"
#include "runtime/ps2_pnach.h"

namespace reunite::volcano
{
    // The binding layers of controls.ini's default keyboard and mouse ([Pad1:Menus], [Pad1:Title]): Menus whenever the
    // game is not in gameplay (menus, the questions, the pause menu, movies, loading: the game's menus confirm with Cross
    // and go back with Triangle, action 1 and 0 of its menu map), Title over
    // it on the boot sequence and the title, which wait for Start, Pages over it on the rewards' pages, turned with L2 and
    // R2 (no other screen pages with them, and dialogue boxes, also menus here, keep E for Triangle). None on a level's
    // story movies and its flyover, which skip on Start: the gameplay bindings there, so Escape and Return are Start, not
    // the menus' back and OK.
    uint32_t activeInputLayers(const uint8_t *rdram)
    {
        static const uint32_t menus = ps2_host_input::inputLayerBit("Menus");
        static const uint32_t title = ps2_host_input::inputLayerBit("Title");
        static const uint32_t pages = ps2_host_input::inputLayerBit("Pages");
        if (!rdram || inGameplay(rdram))
            return 0u;
        const uint32_t top = topStateVtable(rdram);
        if (top == kMovieStateVtable || top == kFlythroughStateVtable)
            return 0u;
        if (top == kTrophyViewerStateVtable)
            return menus | pages;
        return menus | (top == kBootSequenceStateVtable || top == kTitleStateVtable ? title : 0u);
    }

    void installInputLayers(PS2Runtime &runtime)
    {
        ps2x::pnach::addFrameHook([&runtime]()
                                  {
                                      const uint8_t *rdram = runtime.memory().getRDRAM();
                                      if (rdram)
                                          ps2_host_input::setActiveInputLayers(activeInputLayers(rdram));
                                  });
    }

    void installFrameRateHook(PS2Runtime &runtime)
    {
        // The game sets its flip interval to 2 at boot and for each movie, and to 1 when the subsystems are up, when a
        // movie closes and when the in-game state activates; its time step comes from COP0 Count (GameTimer_Update
        // 0x270FA8), so its speed stays right at any rate.
        frame_rate::GamePacing pacing;
        pacing.flipInterval = kFlipInterval;
        pacing.inGameplay = &inGameplay;
        pacing.moviePlaying = &moviePlaying;
        pacing.loadingLevel = &loadingLevel;
        // The menus (the front end, the pause menu, the save steps, cutscenes drawn by the engine) get an even 30: at the
        // game's interval of 1 most of their frames take two vblanks, so they came at an uneven 34-40 a second.
        pacing.menuInterval = 2u;
        pacing.topStateVtable = &topStateVtable;
        frame_rate::install(runtime, pacing);
    }
}
