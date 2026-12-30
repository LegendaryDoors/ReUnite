// ReUnite, GPL-3.0. See game_entry.h.
#include "frontdoor/game_entry.h"

namespace reunite::frontdoor
{
    namespace
    {
        // Built on first use: the games' sources register from their own static initialisers, in any order.
        std::vector<GameEntry> &entries()
        {
            static std::vector<GameEntry> list;
            return list;
        }
    }

    bool registerGame(const GameEntry &entry)
    {
        entries().push_back(entry);
        return true;
    }

    const std::vector<GameEntry> &registeredGames()
    {
        return entries();
    }
}
