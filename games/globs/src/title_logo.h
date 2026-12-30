// SpongeBob SquarePants featuring Nicktoons: Globs of Doom's logo, for its launcher (launcher_look.cpp) and its slot in
// the front door (frontdoor_entry.cpp): the title screen's logo, four tiles of 256 x 256 drawn on their own alpha in
// DATA/GUI/SPLASH_SCREEN.TRB (splash_logo_eng_1-4, lower case on the disc), which the game shows 0.75 as wide as tall
// (the scale of its title scene's logo). No raylib here:
// the front door builds this too.
#pragma once

#include "launcher/disc_art.h"

#include <array>

namespace reunite::globs
{
    // The tiles, left to right then top to bottom, as an ArtList names them.
    inline constexpr std::array<launcher::TextureRef, 4> kLogoTiles{{{"DATA/GUI/SPLASH_SCREEN.TRB", "splash_logo_eng_1.tga"},
                                                                     {"DATA/GUI/SPLASH_SCREEN.TRB", "splash_logo_eng_2.tga"},
                                                                     {"DATA/GUI/SPLASH_SCREEN.TRB", "splash_logo_eng_3.tga"},
                                                                     {"DATA/GUI/SPLASH_SCREEN.TRB", "splash_logo_eng_4.tga"}}};

    // How wide the game shows the logo, for its height, against its texels.
    inline constexpr double kLogoWidthScale = 0.75;

    // The tiles put together (512 x 512, straight RGBA) from art that loaded them; empty when one is missing or not
    // 256 x 256.
    launcher::Image joinTitleLogo(const launcher::DiscArt &art);
}
