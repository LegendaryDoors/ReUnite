// ReUnite, GPL-3.0. The front door's window: first each game's disc, asked for one after another (the games whose disc is
// not known yet and was not skipped before), then the picker, the four Nicktoons games side by side.
//
// The disc pages have no game's art but each its own colours and the game's name as its title (Segoe UI): CHOOSE .ISO opens
// Windows' Open dialog, SKIP goes on to the next game, and an image dropped on the window goes to the game it is of,
// whichever page is shown. A disc taken is shown for a moment (a tick, the game's logo, the next game's name), then the next
// page slides in; a key or a click goes on at once. Escape or the window's close button quits (the games not answered yet
// are asked for again next time).
//
// The picker shows the chosen game lit, drawn as tools/launcher/mockup.py picker_page("A") (each logo centred in its slot)
// with the launcher's painter (src/launcher/launcher_draw.h) and the art of the player's Nicktoons Unite! disc; without that
// disc it is drawn plainly, in the disc pages' style. Nicktoons Unite!'s slot shows its logo, cut from the disc's splash
// picture (unite_logo.h); another game built with the front door shows the logo of its own disc (game_entry.h); a game
// without its disc its title and SELECT DISC, which leads to its disc page; a game whose program is not here its title and
// NOT INSTALLED.
//
// Left / right (A / D, a controller's D-pad or stick) choose, Enter / Space (a controller's Cross / A or Start) plays,
// Escape or the window's close button quits; the mouse over a game chooses it, a click on it plays it (or asks for its
// disc), a click elsewhere does nothing.
//
// Tests that never show a window (it stays hidden and unfocused; no controllers, no file dialog):
//   REUNITE_FRONTDOOR_SNAPSHOT=<dir>   renders the states of REUNITE_FRONTDOOR_STATES (default "0,1,2,3": the picker with
//                                      that game of kGames chosen; "disc:<game>": that game's disc page; "ready:<game>": its disc just taken) at every size of
//                                      REUNITE_FRONTDOOR_SIZES (default "1920x1080"), the clouds at t = 3 s as the mockup,
//                                      into <dir>/picker_<game>_<w>x<h>.png (disc_..., ready_...), then exits.
//   REUNITE_FRONTDOOR_SCRIPT=<events>  input at times, "|"-separated "<seconds> <command> [<argument>]": left, right,
//                                      enter, esc, mouse <x> <y>, click <x> <y> (design px: the 1920x1080 picture), drop
//                                      <file> (dropped on the window), shot <name> (a PNG into REUNITE_FRONTDOOR_SNAPSHOT's
//                                      folder), close (the window's close button). Drawn at the first size of
//                                      REUNITE_FRONTDOOR_SIZES. 30 s after the last event it quits by itself.
// A test never starts a game's program: frontdoor.cpp prints the command instead (as REUNITE_FRONTDOOR_DRYRUN=1).
#pragma once

#include "frontdoor/unite_logo.h"
#include "launcher/disc_art.h"

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace reunite::frontdoor
{
    struct Game
    {
        const char *title;   // the placeholder's title in capitals, its lines split by '|' (mockup.py GAMES)
        const char *name;    // in a sentence, with its year: "Globs of Doom (2008)"
        const char *step;    // under its number on the disc pages
        const char *disc;    // the disc it needs, on its page
        const char *program; // its program's name without ".exe", also its data folder's (data_dir.h)
    };

    // mockup.py GAMES: the four games in their order of release.
    inline constexpr std::array<Game, 4> kGames{{
        {"NICKTOONS UNITE!", "Nicktoons Unite! (2005)", "UNITE!", "Nicktoons Unite! (USA, SLUS-21284)", "Unite"},
        {"BATTLE FOR|VOLCANO|ISLAND", "Battle for Volcano Island (2006)", "VOLCANO ISLAND",
         "Nicktoons: Battle for Volcano Island (USA, SLUS-21469)", "Volcano"},
        {"ATTACK OF|THE|TOYBOTS", "Attack of the Toybots (2007)", "TOYBOTS", "Nicktoons: Attack of the Toybots (USA, SLUS-21605)",
         "Toybots"},
        {"GLOBS|OF DOOM", "Globs of Doom (2008)", "GLOBS OF DOOM",
         "SpongeBob SquarePants featuring Nicktoons: Globs of Doom (USA, SLUS-21818)", "Globs"},
    }};

    // A slot's game as the front door found it (frontdoor.cpp).
    struct SlotGame
    {
        bool installed = false; // its program is here
        bool playable = false;  // and its disc is known
        LogoImage logo;         // its disc's (slot 0: empty, cut from the splash of the art the picker is drawn with)
    };
    using Slots = std::array<SlotGame, kGames.size()>;

    struct PickerOptions
    {
        bool startMaximized = false;  // Nicktoons Unite!'s [Video] StartMaximized, as its window starts
        bool startFullscreen = false; // [Video] StartFullscreen: borderless, as F11
        std::vector<size_t> ask;      // the games to ask the disc of before the picker, in this order
        size_t chosen = 0u;           // the game the picker starts on, when it can be played
    };

    enum class PickerResult
    {
        Closed,     // QUIT, the window's close button, or a test ended
        Started,    // a game's program was started (the window is closed)
        Unavailable // nothing shown: no window (the caller starts Nicktoons Unite! itself)
    };

    // True when REUNITE_FRONTDOOR_SNAPSHOT or REUNITE_FRONTDOOR_SCRIPT is set.
    bool pickerTestMode();

    // What the window asks of the front door.
    struct Actions
    {
        // Starts the program of the game in slot `slot` while the window is still open (so the game's window may take the
        // focus); false with `error` set (a sentence without its full stop) when it cannot be started.
        std::function<bool(size_t slot, std::string &error)> start;
        // Makes a disc image the game's and remembers it: its slot (and, for slot 0, the art) filled. False with a short
        // reason when the image is not this game's or cannot be read.
        std::function<bool(size_t slot, const std::filesystem::path &image, std::string &error)> useDisc;
        // Remembers that the game's disc was skipped: it is not asked for at the next start.
        std::function<void(size_t slot)> skipDisc;
    };

    // The front door's window. `art` (Nicktoons Unite!'s, loaded when slot 0 is playable) and `slots` change as discs are
    // chosen. The window opens hidden and shows once everything it draws is ready; a failed start is shown in a message box
    // and the picker stays.
    PickerResult runPicker(const launcher::DiscArt &art, const Slots &slots, const PickerOptions &options, const Actions &actions);
}
