// Reading Nicktoons: Battle for Volcano Island's own state from guest RAM (see game_state.h).
#include "game_state.h"

namespace reunite::volcano
{
    uint32_t topState(const uint8_t *rdram)
    {
        return guest::topState(rdram, kStateManagerPointer);
    }

    uint32_t topStateVtable(const uint8_t *rdram)
    {
        return guest::topStateVtable(rdram, kStateManagerPointer);
    }

    bool moviePlaying(const uint8_t *rdram)
    {
        const uint32_t player = guest::readWord(rdram, kMoviePlayerPointer);
        return player != 0u && guest::readWord(rdram, player + kMoviePlaying) != 0u;
    }

    bool inGameplay(const uint8_t *rdram)
    {
        if (topStateVtable(rdram) != kInGameStateVtable)
            return false;
        if (guest::readWord(rdram, kAppInLevel) == 0u || guest::readWord(rdram, kAppWorldPaused) != 0u)
            return false;
        return !moviePlaying(rdram);
    }

    bool loadingLevel(const uint8_t *rdram)
    {
        const uint32_t top = topStateVtable(rdram);
        return top == kLoadLevelStateVtable || (top == kInGameStateVtable && guest::readWord(rdram, kAppInLevel) == 0u);
    }

    uint32_t localeString(const uint8_t *rdram, uint32_t id)
    {
        constexpr uint32_t kTextSystemPointer = 0x329380u;
        constexpr uint32_t kLocale = 0x148u;
        const uint32_t system = guest::readWord(rdram, kTextSystemPointer);
        const uint32_t locale = system == 0u ? 0u : guest::readWord(rdram, system + kLocale);
        if (locale == 0u || id >= guest::readWord(rdram, locale))
            return 0u;
        const uint32_t pointers = guest::readWord(rdram, locale + 4u);
        return pointers == 0u ? 0u : guest::readWord(rdram, pointers + 4u * id);
    }

    uint32_t guiRoot(const uint8_t *rdram)
    {
        const uint32_t context = guest::readWord(rdram, kGuiContextPointer);
        const uint32_t root = context == 0u ? 0u : guest::readWord(rdram, context + kGuiRoot);
        return root != 0u && guest::inRamRange(root, kWidgetLayout.size) ? root : 0u;
    }
}
