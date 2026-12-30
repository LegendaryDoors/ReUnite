// ReUnite's settings file: config.ini next to ReUnite.exe, what a user (or a launcher) edits. Friendly keys in
// sections ([Game], [Gameplay], [Video], [Runtime]) become the environment variables the runtime and the game layer
// read; a variable already set in the environment wins. The file is written with its defaults and comments when
// missing, and settings added by later versions are appended to an older file with their defaults. The design follows
// urban-reign-recomp's config.ini (see CREDITS.md); the keys, defaults and code are ReUnite's.
//
// controls.ini next to it: the controllers in PCSX2's format ([InputSources], [Pad], [Pad1]-[Pad8], as in PCSX2.ini,
// so those sections can be pasted from there). Written with the runtime's default bindings when missing; its lines
// become the variables the runtime's input reads (runtime/ps2xRuntime/src/lib/ps2_host_input.cpp):
//   [InputSources] SDL          -> PS2X_SDL_INPUT (1, or 0 for false)
//   [Pad] MultitapPort1/2       -> PS2X_MULTITAP (the ports with a multitap: "", "1", "2", "12"; "0" for none)
//   [PadN] (N = 1..8)           -> PS2X_PADN=1 (the section exists: only its bindings count)
//   [PadN] <Key> = <binding>    -> PS2X_PADN_<KEY>=<binding>;<binding>... (a key on several lines = several bindings)
//   [PadN:<Layer>]              -> PS2X_PADN_LAYERS=<layer>,<layer>... (ReUnite's binding layers, in file order)
//   [PadN:<Layer>] <Key> = ...  -> PS2X_PADN_LAYER_<LAYER>_<KEY>=<binding>;<binding>...
// As with config.ini, a variable already set in the environment wins. Same design as urban-reign-recomp's controls.ini.
// The default bindings are the game's (src/game_program.h GameProgram::defaultBindings, given to the runtime's input);
// the layers are switched by the game layer (games/<game>/src/game_options.cpp installInputLayers).
//
// The launcher (src/launcher/launcher_settings.h) edits both files before the game starts and then exports them again
// (reapplyConfig, reapplyControls): every variable load / loadControls set from a file takes the file's new value or is
// removed when the file no longer gives it; a variable that was already in the environment before (set outside these
// files) is never touched.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace reunite::settings
{
    // The game the files are for: its name and serial in both files' texts, its controls described in controls.ini's
    // header (comment lines, each starting with "#   "), the [Gameplay] settings only it has (config.ini lines:
    // comments and "Key=value", each ending in a newline; nullptr or "" for none) and its [Video] HalfPixelOffset lines
    // (the upscaling fix its pictures need: comments and the key, each ending in a newline; nullptr: PCSX2's default,
    // off), its PCSX2 GameIndex auto flush (0..2), config.ini's [Video] AutoFlush default, and whether it has GameCube
    // button symbols (config.ini's ButtonPrompts offers them). Call before anything below.
    struct GameTexts
    {
        const char *title;        // "Nicktoons Unite!"
        const char *serial;       // "SLUS-21284"
        const char *controlsHelp;
        const char *gameplaySettings = nullptr;
        const char *halfPixelOffsetSetting = nullptr;
        int autoFlush = 2;
        bool gameCubeButtons = true;
    };
    void setGame(const GameTexts &game);
    // Whether that game has GameCube button symbols (the launcher's BUTTON PROMPTS offers GAMECUBE; without them the
    // game shows a GameCube pad, or the GameCube setting, the PlayStation symbols).
    bool gameCubeButtons();

    // Reads (creating or completing) the file and exports its settings to the environment. Returns the number of
    // settings applied; logs what it did to stderr.
    size_t load(const std::filesystem::path &path);

    // Reads controls.ini (written with the default bindings when missing) and exports it to the environment. Returns
    // the number of variables set; logs what it did to stderr.
    size_t loadControls(const std::filesystem::path &path);

    // The variable a friendly key maps to ("" when the key is unknown): for tools and tests.
    std::string variableFor(const std::string &section, const std::string &key);

    // The files as written when missing (config.ini with its comments and defaults; controls.ini with the runtime's
    // default bindings and layers).
    std::string defaultConfig();
    std::string defaultControls();

    // What a config.ini text exports, as load does it: (variable, value) in the order load sets them (a variable's
    // first non-empty value wins), the template's defaults for settings the text lacks at the end.
    std::vector<std::pair<std::string, std::string>> configVariables(const std::string &text);
    // What a controls.ini text exports, as loadControls does it.
    std::map<std::string, std::string> controlsVariables(const std::string &text);

    // Exports an edited config.ini / controls.ini text again: a variable load (loadControls) or an earlier reapply set
    // from that file gets the new value, or is removed when the text no longer gives one; a variable the text now gives
    // for the first time is set unless the environment already has it (set outside the files, or by the other file). Call
    // before the runtime starts (it reads the variables once). Returns the number of variables set or removed.
    size_t reapplyConfig(const std::string &text);
    size_t reapplyControls(const std::string &text);

    // The variable is set in the environment and not by these files, so it wins over them.
    bool overriddenByEnvironment(const std::string &variable);
}
