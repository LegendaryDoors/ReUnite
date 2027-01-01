// The Cheats page of Globs of Doom (F2): the game's own cheats and the developers' switches that still work.
#pragma once

#include <string_view>

class PS2Runtime;

namespace reunite::globs
{
    void installCheats(PS2Runtime &runtime);
    // The pad FIFO's "!cheat <entry> <value>": an entry of the page (from the top, 0 on) set, for tests.
    bool cheatCommand(std::string_view command);
}
