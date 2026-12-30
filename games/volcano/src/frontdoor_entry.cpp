// Battle for Volcano Island in the front door (src/frontdoor/game_entry.h): built into ReUnite.exe with this game's
// program, so its slot shows the logo of the player's disc and PLAY starts Volcano.exe with it.
#include "disc.h"

#include "frontdoor/alpha_logo.h"
#include "frontdoor/game_entry.h"
#include "launcher/disc_art.h"

#include <string>

namespace
{
    // The title's logo, drawn on its own alpha: cut to what is seen.
    bool loadLogo(const std::filesystem::path &image, reunite::frontdoor::LogoImage &logo, std::string &error)
    {
        // "Nicktoons: Battle for Volcano Island (USA, SLUS-21469)" in the reasons a player reads.
        const std::string title = reunite::volcano::kDiscTitle;
        const std::string game = title.substr(0, title.size() - 1) + ", " + reunite::volcano::kDisc.serial + ")";
        reunite::launcher::Image picture;
        if (!reunite::launcher::loadDiscPicture(image, reunite::volcano::kDisc.bootElfName, game, reunite::volcano::kTitleLogoPicture,
                                                picture, error))
            return false;
        logo = reunite::frontdoor::cutAlphaLogo(picture);
        if (logo.width <= 0)
        {
            error = "its title picture shows nothing";
            return false;
        }
        return true;
    }

    const bool kRegistered = reunite::frontdoor::registerGame(
        {1u, "Volcano", "Battle for Volcano Island", &loadLogo});
}
