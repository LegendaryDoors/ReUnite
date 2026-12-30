// Reading SpongeBob SquarePants featuring Nicktoons: Globs of Doom's own state from guest RAM (see game_state.h).
#include "game_state.h"

namespace reunite::globs
{
    uint32_t topState(const uint8_t *rdram)
    {
        return guest::topState(rdram, kStateManagerPointer);
    }

    uint32_t topStateVtable(const uint8_t *rdram)
    {
        return guest::topStateVtable(rdram, kStateManagerPointer);
    }

    uint32_t stateBelowTopVtable(const uint8_t *rdram)
    {
        // The stack as guest::topState reads it: the depth at the manager's +4, then the states, the top one last.
        constexpr uint32_t kMaxDepth = 64u;
        const uint32_t manager = guest::readWord(rdram, kStateManagerPointer);
        if (!guest::inRamRange(manager, 8u))
            return 0u;
        const uint32_t depth = guest::readWord(rdram, manager + 4u);
        if (depth < 2u || depth > kMaxDepth)
            return 0u;
        const uint32_t state = guest::readWord(rdram, manager + 4u + 4u * (depth - 1u));
        return guest::inRamRange(state, 4u) ? guest::readWord(rdram, state) : 0u;
    }

    uint32_t inputMode(const uint8_t *rdram)
    {
        const uint32_t manager = guest::readWord(rdram, kInputManagerPointer);
        if (!guest::inRamRange(manager, kInputModes + 4u * kInputModeCapacity))
            return kModeNone;
        const int32_t top = static_cast<int32_t>(guest::readWord(rdram, manager + kInputModeTop));
        if (top < 0 || top >= static_cast<int32_t>(kInputModeCapacity))
            return kModeNone;
        return guest::readWord(rdram, manager + kInputModes + 4u * static_cast<uint32_t>(top));
    }

    bool moviePlaying(const uint8_t *rdram)
    {
        const uint32_t player = guest::readWord(rdram, kMoviePlayerPointer);
        return player != 0u && guest::readByte(rdram, player + kMoviePlaying) != 0u;
    }

    bool inGameplay(const uint8_t *rdram)
    {
        if (topStateVtable(rdram) != kInGameStateVtable)
            return false;
        if (guest::readByte(rdram, kAppInLevel) == 0u || guest::readByte(rdram, kAppWorldPaused) != 0u)
            return false;
        return !moviePlaying(rdram);
    }

    bool loadingLevel(const uint8_t *rdram)
    {
        const uint32_t top = topStateVtable(rdram);
        return top == kLoadLevelStateVtable || (top == kInGameStateVtable && guest::readByte(rdram, kAppInLevel) == 0u);
    }
}
