// The frame-rate option (see frame_rate.h).
#include "frame_rate.h"

#include "ps2_runtime.h"
#include "runtime/ee_crt_mode.h"
#include "runtime/ee_vblank_rate.h"
#include "runtime/ps2_pnach.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace reunite::frame_rate
{
    namespace
    {
        uint32_t readFrameRate()
        {
            const char *value = std::getenv("REUNITE_FRAME_RATE");
            const int parsed = value && *value ? std::atoi(value) : 60;
            if (parsed == 30 || (parsed >= 60 && parsed <= 240))
                return static_cast<uint32_t>(parsed);
            std::fprintf(stderr, "[options] REUNITE_FRAME_RATE=%s is not 30 or 60..240: using 60\n", value);
            return 60u;
        }

        bool pacingLog()
        {
            const char *value = std::getenv("REUNITE_PACING_LOG");
            return value && *value == '1';
        }

        enum class Pacing
        {
            None,
            Gameplay,
            Menus,
            Own
        };
    }

    uint32_t frameRate()
    {
        static const uint32_t rate = readFrameRate();
        return rate;
    }

    bool adaptive()
    {
        const char *value = std::getenv("PS2X_VBLANK_ADAPTIVE"); // config.ini [Gameplay] AdaptiveFrameRate
        return !(value && *value == '0');                        // ReUnite's default: on
    }

    void install(PS2Runtime &runtime, const GamePacing &game)
    {
        if (game.flipInterval == 0u || !game.inGameplay || !game.moviePlaying || !game.loadingLevel)
        {
            std::fprintf(stderr, "[options] frame rate: the game's pacing is not described; the game keeps its own\n");
            return;
        }
        const uint32_t rate = frameRate();
        const uint32_t interval = rate == 30u ? 2u : 1u; // flips per vblank
        // Above 60 the adaptive cap lowers the gameplay vblank to what the machine holds: the game's clock is emulated
        // time, so a vblank the renderer cannot keep up with slows the whole game and its sound (measured in Nicktoons
        // Unite!: 240 asked, ~141 delivered = 59% speed in Jimmy's Lab).
        ps2x::vblank::setAdaptive(adaptive());
        std::fprintf(stderr, "[options] frame rate %u: in gameplay the flip interval is %u and the vblank runs at %s%s\n", rate, interval,
                     rate > 60u ? "that rate" : "the mode's rate",
                     rate > 60u && ps2x::vblank::adaptive() ? " (lowered when the machine cannot hold it)" : "");
        // Menus with a pinned interval (GamePacing::menuInterval) get it from the vblank they appear on; the interval
        // they found is put back for the loading screen after them (not for a movie: the movie player sets its own when it
        // opens one). Without one, the interval the game had when gameplay began is put back when gameplay ends (again
        // not for a movie). A longer interval does not slow the game: its time step is COP0 Count.
        const bool log = pacingLog();
        ps2x::pnach::addFrameHook([&runtime, game, rate, interval, log, pacing = Pacing::None, gameInterval = 1u,
                                   gameplayInterval = 1u, logged = ~0ull]() mutable
                                  {
                                      uint8_t *rdram = runtime.memory().getRDRAM();
                                      if (!rdram)
                                          return;
                                      const bool gameplay = game.inGameplay(rdram);
                                      const bool movie = !gameplay && game.moviePlaying(rdram);
                                      const bool loading = !gameplay && !movie && game.loadingLevel(rdram);
                                      const Pacing now = gameplay ? Pacing::Gameplay : (movie || loading) ? Pacing::Own : Pacing::Menus;
                                      if (log)
                                      {
                                          const uint32_t top = game.topStateVtable ? game.topStateVtable(rdram) : 0u;
                                          const unsigned long long state = (static_cast<unsigned long long>(top) << 8) |
                                                                           (gameplay ? 1u : 0u) | (movie ? 2u : 0u) | (loading ? 4u : 0u);
                                          if (state != logged)
                                          {
                                              uint32_t current = 0u;
                                              std::memcpy(&current, rdram + game.flipInterval, sizeof(current));
                                              std::fprintf(stderr, "[pacing] top state 0x%06X: gameplay %d, movie %d, loading %d; flip interval %u\n",
                                                           top, gameplay ? 1 : 0, movie ? 1 : 0, loading ? 1 : 0, current);
                                              logged = state;
                                          }
                                      }
                                      if (now != pacing)
                                      {
                                          if (game.menuInterval != 0u)
                                          {
                                              if (now == Pacing::Menus)
                                                  std::memcpy(&gameInterval, rdram + game.flipInterval, sizeof(gameInterval));
                                              else if (pacing == Pacing::Menus && now == Pacing::Own && !movie)
                                                  std::memcpy(rdram + game.flipInterval, &gameInterval, sizeof(gameInterval));
                                          }
                                          else if (now == Pacing::Gameplay)
                                              std::memcpy(&gameplayInterval, rdram + game.flipInterval, sizeof(gameplayInterval));
                                          else if (pacing == Pacing::Gameplay && !movie)
                                              std::memcpy(rdram + game.flipInterval, &gameplayInterval, sizeof(gameplayInterval));
                                          pacing = now;
                                          std::fprintf(stderr, "[options] %s\n",
                                                       now == Pacing::Gameplay ? "gameplay: frame rate option in effect"
                                                       : now == Pacing::Menus  ? (game.menuInterval == 2u ? "menu: an even 30 (flip interval 2)"
                                                                                                          : "menu: the game's own pacing")
                                                                               : "movie or loading: the game's own pacing");
                                      }
                                      if (now == Pacing::Menus && game.menuInterval != 0u)
                                          std::memcpy(rdram + game.flipInterval, &game.menuInterval, sizeof(game.menuInterval));
                                      // The emulated vblank at the requested rate (over the CRT mode's own: NTSC 59.94 Hz) in gameplay,
                                      // the mode's rate elsewhere; 60 keeps the mode's rate (a flip every vblank is already 60).
                                      double multiplier = 1.0;
                                      if (gameplay && rate > 60u)
                                      {
                                          const uint32_t centihertz = ps2x::crt::verticalCentihertz(ps2x::crt::current(runtime.memory()));
                                          multiplier = centihertz != 0u ? static_cast<double>(rate) * 100.0 / static_cast<double>(centihertz) : 1.0;
                                      }
                                      ps2x::vblank::setMultiplier(runtime, multiplier);
                                      if (gameplay)
                                          std::memcpy(rdram + game.flipInterval, &interval, sizeof(interval));
                                  });
    }
}
