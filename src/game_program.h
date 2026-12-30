// ReUnite, GPL-3.0. What every game's program does from main() to the running game: CPU check, the data folder and its
// settings, the launcher, the player's disc image, the runtime's defaults, the game's own hooks, the SDK bindings, the
// test driver's pad-FIFO commands, then the recompiled game from its entry point. Each game's main() describes the game
// (GameProgram) and calls runGameProgram.
#pragma once

#include "game_disc.h"
#include "sdk_bindings.h"

#include <filesystem>
#include <span>
#include <string_view>

class PS2Runtime;

namespace reunite
{
    // An environment variable a game sets for the runtime unless the environment already has it.
    struct EnvDefault
    {
        const char *name;
        const char *value;
    };

    // One default binding of player 1's keyboard and mouse, as a controls.ini line: `key = binding` in [Pad1] (`layer`
    // "") or in [Pad1:<layer>] (a binding layer the game layer switches on). A key on several rows has several bindings,
    // in row order; the layers are written in the order they first appear.
    struct DefaultBinding
    {
        const char *layer;
        const char *key;     // PCSX2's [PadN] key: "Cross", "Start", "LUp", ...
        const char *binding; // "Keyboard/Space", "Pointer-0/LeftButton", ...
    };

    // A game's launcher (src/launcher/launcher.h), shown in the game's window before the game.
    struct GameLauncher
    {
        bool (*shouldShow)();
        bool (*testMode)(); // a scripted test of the launcher: the window stays minimized
        // Runs it: false when the player quit. `iso` in: the disc image found so far; out: the one to play.
        bool (*run)(const std::filesystem::path &dataDir, std::filesystem::path &iso);
    };

    struct GameProgram
    {
        GameDisc disc;
        const char *title;       // "Nicktoons Unite!": PCSX2's GS (PS2X_GAME_TITLE)
        const char *discTitle;   // "Nicktoons Unite! (USA)", in messages
        const char *folder;      // "Unite": the data folder (src/data_dir.h), also the program's name
        const char *windowTitle;
        // The game's own runtime settings (the game's main() says why for each).
        std::span<const EnvDefault> envDefaults;
        // Its gsHWFixes from PCSX2's GameIndex.yaml, PCSX2's key names: autoFlush (PS2X_PCSX2_AUTOFLUSH, config.ini
        // [Video] AutoFlush, may lower it: the one fix with a visible speed cost) and the rest.
        int autoFlush;
        const char *hwFixes;
        std::span<const HleBinding> hleBindings;
        const GameLauncher *launcher;                      // nullptr: none
        void (*installGameLayer)(PS2Runtime &runtime);     // the game's hooks into the runtime; nullptr: none
        bool (*fifoCommand)(std::string_view command);     // the game's own pad-FIFO commands; nullptr: none
        void (*registerVu1Programs)();                     // generated/<game>/vu1; nullptr when none were compiled
        // Player 1's keyboard and mouse by default (controls.ini as written the first time, and when it lacks [Pad1]),
        // which follow the game's own controls, and the game's controls described for controls.ini's header (comment
        // lines, each starting with "#   ").
        std::span<const DefaultBinding> defaultBindings;
        const char *controlsHelp;
        // config.ini's [Gameplay] settings only this game has (settings::GameTexts::gameplaySettings); nullptr: none.
        const char *gameplaySettings;
        // config.ini's [Video] HalfPixelOffset lines for this game (settings::GameTexts::halfPixelOffsetSetting);
        // nullptr: PCSX2's default, off.
        const char *halfPixelOffsetSetting;
        // The game came out on the GameCube too and its fonts keep that version's button symbols, which a GameCube pad
        // then gets (src/button_glyphs.h): config.ini's ButtonPrompts offers them. False: a GameCube pad gets the
        // PlayStation symbols.
        bool gameCubeButtons;
    };

    // The program; returns main()'s exit code (or does not return: the game ends the process).
    int runGameProgram(const GameProgram &game, int argc, char *argv[]);
}
