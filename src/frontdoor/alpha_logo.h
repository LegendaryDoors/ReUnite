// ReUnite, GPL-3.0. A game's logo for the front door when its disc has one drawn on its own alpha (a title picture with
// transparency; tools/launcher/mockup.py alpha_logo()). No raylib here.
#pragma once

#include "frontdoor/unite_logo.h"
#include "launcher/disc_art.h"

namespace reunite::frontdoor
{
    // The picture cut to the box of its visible texels (alpha above 8 of 255), so that centring it centres what is seen,
    // premultiplied. Empty when nothing is visible.
    LogoImage cutAlphaLogo(const launcher::Image &picture);
}
