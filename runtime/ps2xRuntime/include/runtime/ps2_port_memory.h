// Added by ReUnite (2026-12-26): guest memory for a port's own data.
#pragma once

#include <cstdint>

namespace ps2x::port_memory
{
    // A page of the EE kernel's RAM (below the game's program, never the game's) that the runtime leaves to the port, at a
    // fixed place: what a port gives the game to read (names, a list, an object of its own). It is part of the save states
    // like all guest RAM, so a state made without the port's data comes back without it: write it again before each use.
    constexpr uint32_t kBase = 0x000FF000u;
    constexpr uint32_t kBytes = 0x00001000u;
}
