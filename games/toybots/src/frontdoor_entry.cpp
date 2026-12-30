// Attack of the Toybots in the front door (src/frontdoor/game_entry.h): built into ReUnite.exe with this game's
// program, so its slot shows the logo of the player's disc and PLAY starts Toybots.exe with it.
#include "disc.h"
#include "title_sign.h"

#include "frontdoor/alpha_logo.h"
#include "frontdoor/game_entry.h"
#include "launcher/disc_art.h"

#include <string>

namespace
{
    // The sign of the title splash, as the launcher shows it (title_sign.h).
    bool loadLogo(const std::filesystem::path &image, reunite::frontdoor::LogoImage &logo, std::string &error)
    {
        // "Nicktoons: Attack of the Toybots (USA, SLUS-21605)" in the reasons a player reads.
        const std::string title = reunite::toybots::kDiscTitle;
        const std::string game = title.substr(0, title.size() - 1) + ", " + reunite::toybots::kDisc.serial + ")";
        reunite::launcher::Image splash;
        if (!reunite::launcher::loadDiscPicture(image, reunite::toybots::kDisc.bootElfName, game, reunite::toybots::kTitlePicture,
                                                splash, error))
            return false;
        logo = reunite::frontdoor::cutAlphaLogo(reunite::toybots::cutTitleSign(splash));
        if (logo.width <= 0)
        {
            error = "its title picture does not hold the sign";
            return false;
        }
        return true;
    }

    const bool kRegistered = reunite::frontdoor::registerGame(
        {2u, "Toybots", "Attack of the Toybots", &loadLogo});
}
