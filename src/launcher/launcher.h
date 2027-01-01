// ReUnite, GPL-3.0. The launcher: pages drawn in the game's window before the game
// boots, in the game's own look with the player's own disc (launcher_look.h): PLAY (Play, the game's settings, e.g.
// Resolution, Frame rate, Widescreen, Fullscreen, HD textures; Controls, Picture, Quit), CONTROLS (the game's action
// table, rebinding, its settings under it), PICTURE (Renderer, Texture filter, Sharpening, TV look, Brightness, FPS
// counter), HD TEXTURES for a game with packs (Enter on the PLAY page's HD TEXTURES row, or a pack folder or .zip
// dropped on the window: checks a pack and installs it in the data folder, or removes it; texture_pack.h), and a
// first-run page that asks for the disc image when there is none (or it cannot be used). Settings go to config.ini /
// controls.ini in the game's data folder (launcher_settings.h). Each game describes its launcher in a Game.
//
// The game's program (src/game_program.h, GameProgram::launcher): after settings::load / loadControls and the disc
// lookup, when shouldShow(): the window's start options, ps2_host_display::openWindow, then run(). PLAY returns the disc
// image to play with every setting applied (exported to the environment) and saved, the controllers closed
// (pad_input.h) and every launcher texture, font and shader freed; the runtime then starts in the same window. QUIT or
// the window's close button: the window is closed, the program exits with 0.
//
// Tests that never show a window (the window starts minimized and unfocused; no live fullscreen switch, no file dialog):
//   REUNITE_LAUNCHER_SNAPSHOT=<dir>   renders states into PNGs and exits: REUNITE_LAUNCHER_STATES (default
//                                     "play:0,controls:2,picture:0,firstrun": the four mockups) at every size of
//                                     REUNITE_LAUNCHER_SIZES (default "1920x1080"), the clouds at t = 3 s as the
//                                     mockups; <dir>/<page>_<row>[_capture]_<w>x<h>.png. A state is
//                                     <page>[:<row>[:capture]] (play, controls, picture, firstrun; firstrun:error shows
//                                     a sample error line; play:<row>:pack / :nopack the mockups' sample pack or none)
//                                     or pack:<step>[:<row>] (none, installed, checking, confirm, progress, remove,
//                                     done, notapack, 7z: the HD TEXTURES page with mockup.py's sample pack).
//   REUNITE_LAUNCHER_SCRIPT=<events>  input at times, "|"-separated "<seconds> <command> [<argument>]": up, down, left,
//                                     right, enter, esc, backspace, f11, padback (a controller's back), bind <binding>
//                                     (a captured key / mouse / controller binding, e.g. Keyboard/Q, SDL-0/FaceSouth),
//                                     mouse <x> <y>, click <x> <y>, rclick <x> <y> (design px: the 1920x1080 picture),
//                                     wheel <dy>, drop <file> (a file or folder dropped on the window: a folder or
//                                     .zip / .7z / .rar is an HD texture pack, anything else a disc image), shot <name> (a PNG into
//                                     REUNITE_LAUNCHER_SNAPSHOT's folder), close (the window's close button). Drawn at
//                                     the first size of REUNITE_LAUNCHER_SIZES while the window is minimized. Ends with
//                                     PLAY or QUIT as the events say; 30 s after the last event it quits by itself.
#pragma once

#include "game_disc.h"
#include "launcher/launcher_settings.h"

#include <filesystem>
#include <memory>
#include <span>

namespace reunite::launcher
{
    class Look;

    // A game's launcher.
    struct Game
    {
        GameDisc disc;                               // its serial (the HD packs' folder) and executable (the disc check)
        const char *name = "";                       // "Nicktoons Unite! (USA)": the first-run page, the Open dialog
        std::span<const SettingId> playSettings;     // the PLAY page's, between PLAY and CONTROLS
        std::span<const SettingId> controlsSettings; // under the Controls table (BUTTON PROMPTS)
        std::span<const ActionSpec> actions;         // the Controls table: the left column the first (n + 1) / 2
        bool texturePacks = false;                   // HD texture packs (its look draws the HD TEXTURES page)
        std::unique_ptr<Look> (*makeLook)() = nullptr;
        const char *extrasHelp = nullptr;            // the hint on the PLAY page's EXTRAS row; nullptr: none
    };

    struct Outcome
    {
        bool play = false;         // start the game with `iso`; false: QUIT, the window closed, or a snapshot run ended
        std::filesystem::path iso; // the disc image to play
    };

    // REUNITE_LAUNCHER_SNAPSHOT or REUNITE_LAUNCHER_SCRIPT is set.
    bool testMode();

    // The launcher shows unless [Game] SkipLauncher=1 (REUNITE_SKIP_LAUNCHER=1) or the run is scripted
    // (REUNITE_START_MINIMIZED=1) and not one of the launcher's own tests.
    bool shouldShow();

    // The pages, in the window ps2_host_display::openWindow opened. `dataDir`: the game's data folder, holding
    // config.ini and controls.ini (src/data_dir.h). `iso`: the disc image the program found (empty: none).
    Outcome run(const std::filesystem::path &dataDir, const std::filesystem::path &iso, const Game &game);
}
