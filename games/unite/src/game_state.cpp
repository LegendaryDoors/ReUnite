// Reading Nicktoons Unite!'s own state from guest RAM (see game_state.h).
#include "game_state.h"

#include "ps2_runtime.h"

#include <cstring>

namespace reunite::game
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
        const uint32_t player = readWord(rdram, kMoviePlayerPointer);
        return player != 0u && readWord(rdram, player + kMoviePlaying) != 0u;
    }

    bool endingSavePrompt(const uint8_t *rdram)
    {
        constexpr uint32_t kSplashStateMapVtable = 0x4337D0u;
        constexpr uint32_t kSavePromptPending = 0x64u; // FUN_00106288: its second argument != 0
        const uint32_t state = topState(rdram);
        return state != 0u && readWord(rdram, state) == kSplashStateMapVtable && readWord(rdram, state + kSavePromptPending) != 0u;
    }

    bool upgradePageOpen(const uint8_t *rdram)
    {
        constexpr uint32_t kGoddardStateVtable = 0x46F2F0u;
        constexpr uint32_t kGoddardPage = 0x60u;
        constexpr uint32_t kPageVtable = 0x48u;
        constexpr uint32_t kUpgradePageVtable = 0x46EEF8u;
        const uint32_t state = topState(rdram);
        if (state == 0u || readWord(rdram, state) != kGoddardStateVtable)
            return false;
        const uint32_t page = readWord(rdram, state + kGoddardPage);
        return page != 0u && readWord(rdram, page + kPageVtable) == kUpgradePageVtable;
    }

    uint32_t localeString(const uint8_t *rdram, uint32_t id)
    {
        constexpr uint32_t kTextSystemPointer = 0x48A210u; // DAT_0048a210, FUN_003c8988's first argument
        constexpr uint32_t kLocale = 0x1C8u;              // its loaded string table: +0 the count, +4 the pointers
        const uint32_t locale = readWord(rdram, readWord(rdram, kTextSystemPointer) + kLocale);
        if (locale == 0u || id >= readWord(rdram, locale))
            return 0u;
        const uint32_t pointers = readWord(rdram, locale + 4u);
        return pointers == 0u ? 0u : readWord(rdram, pointers + 4u * id);
    }

    bool inGameplay(const uint8_t *rdram)
    {
        if (topStateVtable(rdram) != kInGameStateVtable)
            return false;
        if (readWord(rdram, kAppLevelRunning) == 0u || readWord(rdram, kAppMenuHold) != 0u)
            return false;
        return !moviePlaying(rdram);
    }

    bool loadingLevel(const uint8_t *rdram)
    {
        constexpr uint32_t kLoadingStateVtable = 0x433B10u;
        const uint32_t top = topStateVtable(rdram);
        return top == kLoadingStateVtable || (top == kInGameStateVtable && readWord(rdram, kAppLevelRunning) == 0u);
    }

    bool levelRunning(const uint8_t *rdram)
    {
        return readWord(rdram, kAppLevelRunning) != 0u;
    }
}
