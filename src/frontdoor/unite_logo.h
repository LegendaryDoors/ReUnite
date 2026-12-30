// ReUnite, GPL-3.0. Nicktoons Unite!'s logo for the front door, cut from the splash picture of the player's own disc
// (tools/launcher/mockup.py unite_logo(); nothing of the game's art is shipped). No raylib here.
#pragma once

#include "launcher/disc_art.h"

#include <vector>

namespace reunite::frontdoor
{
    // Premultiplied RGBA, 0..255 floats, rows top to bottom (what launcher_draw.h's resize() takes).
    struct LogoImage
    {
        int width = 0;
        int height = 0;
        std::vector<float> rgba;
        double widthScale = 1.0; // how wide it is shown, for its height, against its texels (a game that squeezes it)
    };

    // mockup.py unite_logo() before its final resize: the splash picture's x 80..430, y 38..178 (of 640x448); the
    // background (the purple, the portal's green glow under the letters) flood-filled from the crop's edges, stopping
    // at the logo's dark outline; of what the fill does not reach, the 8-connected shapes of at least 5% of the largest
    // (specks of hair and machinery dropped); that mask blurred as Pillow's GaussianBlur(0.6) does and made the alpha,
    // the picture cropped to the mask's box (so that centring the logo centres what is seen). Empty when the picture
    // is not 640x448 or nothing is left.
    LogoImage cutUniteLogo(const launcher::Image &splash);
}
