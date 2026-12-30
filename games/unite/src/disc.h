// Nicktoons Unite! (USA)'s disc: what the program, its launcher and the front door check it by (src/game_disc.h).
#pragma once

#include "game_disc.h"
#include "version.h"

namespace reunite
{
    // Nicktoons Unite! (USA), SLUS-21284. The recompiled code in generated/unite comes from exactly this executable.
    inline constexpr const char *kSerial = "SLUS-21284";
    // The game's folder name: its data folder (src/data_dir.h) and what a release ships for it.
    inline constexpr const char *kGameFolder = "Unite";
    inline constexpr const char *kBootElfName = "SLUS_212.84";
    inline constexpr const char *kBootElfSha256 = "709358a4650ad40b0ba1102bda09ced1f81f1b7e6bd078056b0b2ca412a4f9c1";
    inline constexpr GameDisc kUniteDisc{kSerial, kBootElfName, kBootElfSha256};
}
