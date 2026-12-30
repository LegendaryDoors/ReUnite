// ReUnite's game-specific enhancements for Nicktoons Unite! (see game_options.h).
#include "game_options.h"

#include "frame_rate.h"
#include "game_state.h"
#include "ps2_runtime.h"
#include "runtime/gs/gs_aspect.h"
#include "runtime/ps2_input_options.h"
#include "runtime/ps2_pnach.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace reunite::options
{
    namespace
    {
        // The game's objects the frame-rate hook reads (gp =
        // 0x48B370); the game's state (gameplay or not: boot screens, menus, movies and the loading screen count frames
        // and keep the game's own pacing) comes from game_state.h, checked with the pad FIFO's "!peek" on every screen.
        constexpr uint32_t kFlipInterval = 0x489F0Cu; // gp-0x1464: the vblank handler 0x3B7830 flips when its counter reaches it
        // The three states whose input map is SplashStateMap (Start; OK = Cross or Start): the logo splashes (FUN_00105c10
        // and FUN_00106288) and the attract demo with "Press the START button" (FUN_00106a00).
        // The ending's save question under FUN_00106288's state is a yes/no dialog (OK = Cross): Menus only there.
        constexpr uint32_t kSplashStateVtables[] = {0x433658u, 0x4337D0u, 0x4338F8u};

        using game::inGameplay;
        using game::topStateVtable;
    }

    void installFrameRateHook(PS2Runtime &runtime)
    {
        frame_rate::GamePacing pacing;
        pacing.flipInterval = kFlipInterval;
        pacing.inGameplay = &game::inGameplay;
        pacing.moviePlaying = &game::moviePlaying;
        pacing.loadingLevel = &game::loadingLevel;
        // The menus (the front end, the pause menu, Goddard, a level's dialog boxes and cutscenes) get an even 30: the game
        // runs them at an interval of 1 from the first movie's end, but most of their frames take
        // two vblanks (EE and VU1 work in series), so they showed an uneven 34-37 images a second.
        pacing.menuInterval = 2u;
        pacing.topStateVtable = &game::topStateVtable;
        frame_rate::install(runtime, pacing);
    }

    uint32_t activeInputLayers(const uint8_t *rdram)
    {
        // The binding layers of controls.ini's default keyboard and mouse ([Pad1:Menus], [Pad1:Title], [Pad1:Upgrade]):
        // Menus whenever the game is not in gameplay (menus, dialogs, the pause menu, movies, loading), Title while one of
        // the splash states is on top (the logos, the attract demo, "Press the START button"), Upgrade while Goddard's
        // upgrade page is up ("Press the START button when ready").
        static const uint32_t menus = ps2_host_input::inputLayerBit("Menus");
        static const uint32_t title = ps2_host_input::inputLayerBit("Title");
        static const uint32_t upgrade = ps2_host_input::inputLayerBit("Upgrade");
        if (!rdram || inGameplay(rdram))
            return 0u;
        uint32_t layers = menus;
        const uint32_t top = topStateVtable(rdram);
        if (!game::endingSavePrompt(rdram))
            for (const uint32_t splash : kSplashStateVtables)
                if (top == splash)
                    layers |= title;
        if (game::upgradePageOpen(rdram))
            layers |= upgrade;
        return layers;
    }

    void installInputLayers(PS2Runtime &runtime)
    {
        ps2x::pnach::addFrameHook([&runtime]()
                                  {
                                      const uint8_t *rdram = runtime.memory().getRDRAM();
                                      if (!rdram)
                                          return;
                                      ps2_host_input::setActiveInputLayers(activeInputLayers(rdram));
                                  });
    }
}
