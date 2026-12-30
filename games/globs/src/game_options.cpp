// ReUnite's enhancements for SpongeBob SquarePants featuring Nicktoons: Globs of Doom (see game_options.h).
#include "game_options.h"

#include "frame_rate.h"
#include "game_state.h"
#include "ps2_runtime.h"
#include "runtime/ps2_input_options.h"
#include "runtime/ps2_pnach.h"

namespace reunite::globs
{
    // The binding layers of controls.ini's default keyboard and mouse ([Pad1:Menus], [Pad1:Title]), from the action map
    // the game reads now (its input mode, game_state.h): Menus wherever it reads its menu map (the menus confirm with
    // Cross and go back with Triangle, actions 1 and 0 of that map), Title over it on
    // the title and the logos' and attract movies, which wait for Start. None where it reads the map in play, a movie's
    // or a scripted scene's (Escape and Return are Start there, which pauses or skips), and none on the gadget combo's
    // button prompts: they read the menu map's four face buttons, which keep their gameplay keys there (the left button
    // stays Square).
    uint32_t activeInputLayers(const uint8_t *rdram)
    {
        static const uint32_t menus = ps2_host_input::inputLayerBit("Menus");
        static const uint32_t title = ps2_host_input::inputLayerBit("Title");
        if (!rdram)
            return 0u;
        switch (inputMode(rdram))
        {
        case kModeGameplay:
        case kModeMovie:
        case kModeConsole:
            return 0u;
        case kModePressStart:
        case kModeFrontEndMovie:
            return menus | title;
        default:
            return topStateVtable(rdram) == kComboSequenceStateVtable ? 0u : menus;
        }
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
        // The game sets its flip interval to 2 for each movie (MoviePlayer_Open 0x110ED0) and to 1 when a movie closes and
        // when the in-game state activates; its time step comes from COP0 Count (GameTimer_Update 0x295A30), so its speed
        // stays right at any rate.
        frame_rate::GamePacing pacing;
        pacing.flipInterval = kFlipInterval;
        pacing.inGameplay = &inGameplay;
        pacing.moviePlaying = &moviePlaying;
        pacing.loadingLevel = &loadingLevel;
        // The menus keep the game's own pacing.
        pacing.menuInterval = 0u;
        pacing.topStateVtable = &topStateVtable;
        frame_rate::install(runtime, pacing);
    }
}
