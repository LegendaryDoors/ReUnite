// ReUnite, GPL-3.0. The art ReUnite's own look is drawn from (tools/launcher/mockup.py's
// design: the front door's page and Nicktoons Unite!'s launcher pages, launcher_draw.h's pieces): Nicktoons Unite!'s
// disc.
//   sections  GradientBg, PlasmaCloud (the front end's purple), metalcorner, metalbar, textboxback (the brass frame and
//             the hint box's white panel), MenuKnob, GreenGlow, zap1 (the selection), cut out of their atlases in
//             GUI_HUD.TTL, else GUI_PLASMA.TTL
//   fonts     Rekord_16, CCThatsAllFolks_18, CCThatsAllFolks_28
//   pictures  bkg_Splash_NTU_NTSC_ENG (640x448, the heroes and the logo)
//   the hint box's layout and colours (HUDDATA.TRB)
#pragma once

#include "launcher/disc_art.h"

namespace reunite::launcher
{
    inline constexpr std::string_view kReUniteSectionLibraries[] = {"DATA/MATLIBS/GUI_HUD.TTL", "DATA/MATLIBS/GUI_PLASMA.TTL"};
    inline constexpr std::string_view kReUniteSections[] = {"GradientBg", "PlasmaCloud", "metalcorner", "metalbar",
                                                            "textboxback", "MenuKnob", "GreenGlow", "zap1"};
    inline constexpr std::string_view kReUniteFonts[] = {"Rekord_16", "CCThatsAllFolks_18", "CCThatsAllFolks_28"};
    inline constexpr std::string_view kReUnitePictures[] = {"bkg_Splash_NTU_NTSC_ENG"};

    inline constexpr ArtList kReUniteArt{kReUniteSectionLibraries, kReUniteSections, {}, kReUniteFonts, kReUnitePictures, true};
}
