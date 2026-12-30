// Reading Nicktoons: Attack of the Toybots' own state from guest RAM (see game_state.h).
#include "game_state.h"

namespace reunite::toybots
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

    uint32_t levelEntry(const uint8_t *rdram)
    {
        const uint32_t levels = guest::readWord(rdram, kLevelTablePointer);
        const uint32_t progress = guest::readWord(rdram, kProgressPointer);
        if (!guest::inRamRange(levels, kLevelTableData + 4u) || !guest::inRamRange(progress, kProgressLevel + 4u))
            return 0u;
        const uint32_t table = guest::readWord(rdram, levels + kLevelTableData);
        const uint32_t index = guest::readWord(rdram, progress + kProgressLevel);
        if (!guest::inRamRange(table, kLevelTableEntries + 4u) || index >= guest::readWord(rdram, table + kLevelTableCount) ||
            index >= kMaxLevels)
            return 0u;
        const uint32_t entry = guest::readWord(rdram, table + kLevelTableEntries) + index * kLevelEntrySize;
        return guest::inRamRange(entry, kLevelEntrySize) ? entry : 0u;
    }

    bool inMechLevel(const uint8_t *rdram)
    {
        const uint32_t entry = levelEntry(rdram);
        return entry != 0u && guest::readWord(rdram, entry + kLevelMech) != 0u;
    }
}
