// ReUnite's enhancements for Nicktoons: Attack of the Toybots (see game_options.h).
#include "game_options.h"

#include "frame_rate.h"
#include "game_state.h"
#include "ps2_runtime.h"
#include "runtime/ps2_input_options.h"
#include "runtime/ps2_pnach.h"

namespace reunite::toybots
{
    // The binding layers of controls.ini's default keyboard and mouse ([Pad1:Menus], [Pad1:Title]): Menus whenever the
    // game is not in gameplay (menus, questions, the pause menu, loading: the game's menus confirm with Cross and go back
    // with Triangle, actions 1 and 0 of its menu map), Title over it from the start to
    // the title, which waits for Start (the logos and the intro movie on the way skip on Start; the questions the start-up
    // card load may ask are menu states of their own, on top). None on a level's movies: the gameplay bindings there, so
    // Escape and Return are Start, which skips them. Mech in a mech level's gameplay: the mouse aims there (mech_aim.h,
    // the left button), so the right button fires the missile (R2) instead of the goo the left button now shoots.
    uint32_t activeInputLayers(const uint8_t *rdram)
    {
        static const uint32_t menus = ps2_host_input::inputLayerBit("Menus");
        static const uint32_t title = ps2_host_input::inputLayerBit("Title");
        static const uint32_t mech = ps2_host_input::inputLayerBit("Mech");
        if (!rdram)
            return 0u;
        if (inGameplay(rdram))
            return inMechLevel(rdram) ? mech : 0u;
        const uint32_t top = topStateVtable(rdram);
        if (top == kMovieStateVtable || top == kLevelMovieStateVtable)
            return 0u;
        const bool waitsForStart = top == kAppInitStateVtable || top == kFrontEndMovieStateVtable ||
                                   top == kSaveLoadStartAppStateVtable || top == kSplashScreenStateVtable;
        return menus | (waitsForStart ? title : 0u);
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
        // The game sets its flip interval to 2 for each movie (MoviePlayer_Open 0x10F668) and to 1 when a movie closes and
        // when the in-game state activates; its time step comes from COP0 Count (GameTimer_Update 0x28E2D0), so its speed
        // stays right at any rate.
        frame_rate::GamePacing pacing;
        pacing.flipInterval = kFlipInterval;
        pacing.inGameplay = &inGameplay;
        pacing.moviePlaying = &moviePlaying;
        pacing.loadingLevel = &loadingLevel;
        // The menus keep the game's own pacing: its menus and questions already come at an even 60 a second.
        pacing.menuInterval = 0u;
        pacing.topStateVtable = &topStateVtable;
        frame_rate::install(runtime, pacing);
    }
}
