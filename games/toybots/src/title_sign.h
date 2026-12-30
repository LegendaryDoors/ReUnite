// Nicktoons: Attack of the Toybots' logo, for its launcher (launcher_look.cpp) and its slot in the front door
// (frontdoor_entry.cpp): the sign of the title splash (NICKTOONS over ATTACK OF THE TOYBOTS), cut along its tilted edges.
// The splash is a full picture without transparency (DATA/MATLIBS/BKG_SPLASH_NTSC.TRB, 640x448
// "Disc art"). No raylib here: the front door builds this too.
#pragma once

#include "launcher/disc_art.h"

#include <string_view>

namespace reunite::toybots
{
    // The splash, as DiscArt and launcher::loadDiscPicture name pictures.
    inline constexpr std::string_view kTitlePicture = "bkg_splash_ntsc";

    // The sign cut from the splash: the box round its corners and a texel more, straight RGBA, the alpha the splash's
    // times how much of each texel lies inside the sign (exact area). Empty when the splash is too small to hold it.
    launcher::Image cutTitleSign(const launcher::Image &splash);
}
