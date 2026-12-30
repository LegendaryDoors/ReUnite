// Nicktoons: Battle for Volcano Island (USA), SLUS-21469: the disc the recompiled code in generated/volcano comes from,
// and its title picture (the logo the front door shows).
#pragma once

#include "game_disc.h"

namespace reunite::volcano
{
    inline constexpr reunite::GameDisc kDisc{"SLUS-21469", "SLUS_214.69",
                                             "87ab8d7ce9339f78bfe48c19d1a6ac5a246dd310fa5cff43c86728b8f233b236"};
    inline constexpr const char *kDiscTitle = "Nicktoons: Battle for Volcano Island (USA)";

    // The title's logo, drawn on its own alpha over the vortex (DATA/MATLIBS/BKG_NBFVI_HASALPHA_ENG.TTL, a compressed
    // library of six RGBA32 tiles; the title's set-up 0x15AD68).
    inline constexpr const char *kTitleLogoPicture = "bkg_NBFVI_HASALPHA_ENG";
}
