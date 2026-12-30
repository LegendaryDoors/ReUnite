// Aiming the mech with the mouse in Nicktoons: Attack of the Toybots' mech levels ( "Game
// layer: the button symbols"). The mech is twin-stick: its right stick held in a direction fires goo that way across the
// screen. With the left mouse button held, player 1's right stick is held pointing from the mech to the ground under the
// cursor (the game's own camera and projection: the cursor's ray through the camera meets the ground at the mech's
// height), so the goo lands where the cursor points; let go, the stick is the bindings' again. Driven by the menu
// mouse's frame hook (menu_pointer.cpp), which shows the cursor there and holds back the left button's own binding.
#pragma once

#include "runtime/ps2_pointer.h"

#include <cstdint>

namespace reunite::toybots::mech_aim
{
    // The mouse aims now: a mech level's gameplay.
    bool active(const uint8_t *rdram);

    // Each vblank while active(), with that vblank's mouse.
    void aim(const uint8_t *rdram, const ps2x::pointer::Frame &mouse, bool log);

    // Not active: the stick is let go (once).
    void release();
}
