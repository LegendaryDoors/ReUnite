// What Nicktoons Unite!'s developers left in it and no retail menu shows, offered on the game's own Extras page with
// [Gameplay] Extras=1.
#pragma once

class PS2Runtime;

namespace reunite::unite
{
    // REUNITE_EXTRAS=1. After the recompiled functions are registered and before the runtime runs.
    void installExtras(PS2Runtime &runtime);
}
