// SpongeBob SquarePants featuring Nicktoons: Globs of Doom in the front door (src/frontdoor/game_entry.h): built into
// ReUnite.exe with this game's program, so its slot shows the logo of the player's disc and PLAY starts Globs.exe with it.
#include "disc.h"
#include "title_logo.h"

#include "frontdoor/alpha_logo.h"
#include "frontdoor/game_entry.h"
#include "launcher/disc_art.h"

#include <string>

namespace
{
    constexpr reunite::launcher::ArtList kLogoArt{{}, {}, reunite::globs::kLogoTiles};

    // The title screen's logo (title_logo.h): its tiles put together, cut to what is seen, as narrow as the game shows it.
    bool loadLogo(const std::filesystem::path &image, reunite::frontdoor::LogoImage &logo, std::string &error)
    {
        // "Nickelodeon SpongeBob SquarePants featuring Nicktoons: Globs of Doom (USA, SLUS-21818)" in the reasons a
        // player reads.
        const std::string title = reunite::globs::kDiscTitle;
        const std::string game = title.substr(0, title.size() - 1) + ", " + reunite::globs::kDisc.serial + ")";
        reunite::launcher::DiscArt art;
        if (!art.load(image, reunite::globs::kDisc.bootElfName, game, kLogoArt, error))
            return false;
        logo = reunite::frontdoor::cutAlphaLogo(reunite::globs::joinTitleLogo(art));
        if (logo.width <= 0)
        {
            error = "its title logo shows nothing";
            return false;
        }
        logo.widthScale = reunite::globs::kLogoWidthScale;
        return true;
    }

    const bool kRegistered = reunite::frontdoor::registerGame(
        {3u, "Globs", "Globs of Doom", &loadLogo});
}
