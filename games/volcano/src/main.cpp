// ReUnite: Nicktoons: Battle for Volcano Island (PS2, SLUS-21469) on the recompiled-code runtime. The program's
// start-up is every game's (src/game_program.h); this file says which game it is and adds its own layer: the launcher in
// the game's look (games/volcano/src/launcher_look.h), the frame-rate and widescreen options, the mouse in the menus and
// the button prompts (games/volcano/src/game_options.h).
#include "disc.h"
#include "extras.h"
#include "game_options.h"
#include "game_program.h"
#include "hle_bindings.h"
#include "launcher/launcher.h"
#include "launcher_look.h"
#include "menu_mouse.h"

#include <filesystem>

#if defined(REUNITE_HAS_VU1_PROGRAMS)
// generated/volcano/vu1/vu1_programs.cpp (vu1_recomp): this game's ahead-of-time compiled VU1/VU0 microprograms by the
// hash of their code image; images it does not know stay interpreted.
void registerGeneratedVu1Programs();
#endif

namespace
{
    // This game's runtime settings (a value already in the environment wins).
    constexpr reunite::EnvDefault kEnvDefaults[] = {
        // The game loads its own MCMAN/MCSERV (its IOP module list, 0x326BE0), byte for byte Nicktoons Unite!'s. The
        // runtime's MCSERV HLE speaks the newer XMCSERV protocol and reads a folder card, so use the game's modules over
        // the emulated SIO2 card (Mcd001.ps2), as for Unite.
        {"PS2X_IOP_HLE_MCSERV", "0"},
        // Its PADMAN is Unite's byte for byte too, which reads both pad ports in one SIO2 transfer; with port 2 empty a
        // sticky "no response" made it drop port 1. Report RECV1 as connected when any command was answered.
        {"PS2X_SIO2_RECV1", "2"},
        // EE cycles per loop of the game's code: Unite's 16 (urban-reign-recomp's measured value), the same engine. The
        // game's clock is the host's (COP0 Count), so this only sets how much real time the game's code takes per frame
        // under host pacing.
        {"PS2X_EE_LOOP_CYCLES", "16"},
    };

    // Player 1's keyboard and mouse by default, from the game's own action maps (Input_BuildActionMaps 0x109D58;
    //): in game Cross jumps, Circle and Square are melee and missile (the
    // default control scheme; the Controls page swaps them), Triangle picks up, talks and enters, R2 switches character,
    // Start pauses, Select opens the rewards. So: WASD moves, Space jumps, the left button or J is melee, the right button
    // or K missile, E or Backspace Triangle, Q, the wheel or the side buttons switch character, Escape or Return pause,
    // Tab is Select, the arrow keys the D-pad.
    // The layers (games/volcano/src/game_options.cpp switches them on): the menus (OK = Cross, back = Triangle: actions 1
    // and 0 of the menu map) the way PC menus work: Return or Space confirms, Escape or the right button goes back,
    // Delete is Circle, the wheel moves the selection, the left button is Cross (where the mouse hook does not take the
    // click itself: a message without entries). "Title" over it on the boot sequence and the title, which wait for Start:
    // Return, Space and the left button are Start there. "Pages" over it on the rewards' pages: Q and E turn them (L2 and
    // R2). A level's story movies and flyover take the gameplay bindings: Escape or Return (Start) skips them.
    constexpr reunite::DefaultBinding kDefaultBindings[] = {
        {"", "Up", "Keyboard/Up"},
        {"", "Right", "Keyboard/Right"},
        {"", "Down", "Keyboard/Down"},
        {"", "Left", "Keyboard/Left"},
        {"", "Triangle", "Keyboard/E"}, {"", "Triangle", "Keyboard/Backspace"},
        {"", "Circle", "Pointer-0/LeftButton"}, {"", "Circle", "Keyboard/J"},
        {"", "Cross", "Keyboard/Space"},
        {"", "Square", "Pointer-0/RightButton"}, {"", "Square", "Keyboard/K"},
        {"", "Select", "Keyboard/Tab"},
        {"", "Start", "Keyboard/Escape"}, {"", "Start", "Keyboard/Return"},
        {"", "R2", "Keyboard/Q"}, {"", "R2", "Pointer-0/WheelY+"}, {"", "R2", "Pointer-0/WheelY-"},
        {"", "R2", "Pointer-0/Button4"}, {"", "R2", "Pointer-0/Button5"},
        {"", "LUp", "Keyboard/W"}, {"", "LRight", "Keyboard/D"}, {"", "LDown", "Keyboard/S"}, {"", "LLeft", "Keyboard/A"},
        {"Menus", "Cross", "Keyboard/Return"}, {"Menus", "Cross", "Keyboard/Keypad+Enter"}, {"Menus", "Cross", "Keyboard/Space"},
        {"Menus", "Cross", "Pointer-0/LeftButton"},
        {"Menus", "Triangle", "Keyboard/Escape"}, {"Menus", "Triangle", "Pointer-0/RightButton"},
        {"Menus", "Circle", "Keyboard/Delete"}, {"Menus", "Up", "Pointer-0/WheelY+"}, {"Menus", "Down", "Pointer-0/WheelY-"},
        {"Title", "Start", "Keyboard/Return"}, {"Title", "Start", "Keyboard/Keypad+Enter"}, {"Title", "Start", "Keyboard/Space"},
        {"Title", "Start", "Pointer-0/LeftButton"},
        {"Pages", "L2", "Keyboard/Q"}, {"Pages", "R2", "Keyboard/E"},
    };

    // The game's controls and those defaults, for controls.ini's header.
    constexpr const char *kControlsHelp =
        "#   The game's controls: left stick = move, Cross = jump, Circle = melee, Square = missile (the Control Scheme\n"
        "#   option swaps Circle and Square), Triangle = pick up / talk / enter, R2 = switch character, Start = pause,\n"
        "#   Select = rewards. Menus: Cross = OK, Triangle = back.\n"
        "#   Default keyboard and mouse (player 1):\n"
        "#     WASD move, Space jump, left button or J melee, right button or K missile, E or Backspace pick up / talk,\n"
        "#     Q, the wheel or the side buttons switch character, Escape or Return pause, Tab rewards. In menus: Return or\n"
        "#     Space OK, Escape, Backspace or the right button back, Delete = Circle, arrow keys or WASD move, the wheel\n"
        "#     scrolls, the left button picks. On the title: Return, Space or the left button = Start. On the rewards'\n"
        "#     pages: Q and E turn the pages. Escape or Return skips a level's movies and flyover.\n";

    // config.ini's [Gameplay] settings only this game has (games/volcano/src/level_select.cpp).
    constexpr const char *kGameplaySettings =
        "# Level select: 1 = the main menu has Level Select (the game's own developer level select: every act's levels\n"
        "# and the bonus levels, started straight away; without a loaded game, the game asks whether to continue without\n"
        "# saving where it would autosave). 2 = that, and what else the developers left in the game: their sound player and\n"
        "# test screen in the game's own Extras menu, and their console on the key left of 1. 0 = the original menus (default).\n"
        "LevelSelect=0\n";

    // config.ini's half-pixel offset: off, PCSX2's default (its GameIndex lists none for this game). The game's
    // full-screen pictures and cutscene bars cover the whole frame at every scale with 0 or 2; align to native (4)
    // leaves their top row and left column undrawn above 1x, where the previous screen shows through (the legal text's
    // edge in the vortex's purple, a line of the scene over the cutscene bars).
    constexpr const char *kHalfPixelOffsetSetting =
        "# Half-pixel offset: 0 = off (default for this game: its pictures and cutscene bars cover the whole frame at\n"
        "# every scale), 1 = normal (vertex), 2 = special (texture), 3 = special (texture, aggressive), 4 = align to native\n"
        "# (leaves the top row and left column of this game's pictures undrawn above 1x), 5 = align to native with texture\n"
        "# offset.\n"
        "HalfPixelOffset=0\n";

    void installGameLayer(PS2Runtime &runtime)
    {
        reunite::volcano::installFrameRateHook(runtime);
        reunite::volcano::installInputLayers(runtime);
        reunite::volcano::installWidescreen(runtime);
        reunite::volcano::installMenuPointer(runtime);
        reunite::volcano::installButtonPrompts(runtime);
        reunite::volcano::installLevelSelect(runtime);
        reunite::volcano::installExtras(runtime);
        reunite::volcano::installConsole(runtime);
        reunite::volcano::installUpscaleFixes(runtime);
    }

    // The launcher (src/launcher/launcher.h): the pages in the game's window, in its look.
    bool runLauncher(const std::filesystem::path &dataDir, std::filesystem::path &iso)
    {
        const reunite::launcher::Outcome outcome = reunite::launcher::run(dataDir, iso, reunite::volcano::launcherGame());
        if (outcome.play)
            iso = outcome.iso;
        return outcome.play;
    }

    constexpr reunite::GameLauncher kLauncher{&reunite::launcher::shouldShow, &reunite::launcher::testMode, &runLauncher};
}

int main(int argc, char *argv[])
{
    reunite::GameProgram game{};
    game.disc = reunite::volcano::kDisc;
    game.title = "Nicktoons: Battle for Volcano Island";
    game.discTitle = reunite::volcano::kDiscTitle;
    game.folder = "Volcano";
    game.windowTitle = "ReUnite - Nicktoons: Battle for Volcano Island";
    game.envDefaults = kEnvDefaults;
    // PCSX2's GameIndex.yaml gsHWFixes for SLUS-21469, verbatim: autoFlush 2 "Fixes texture corruptions",
    // getSkipCount GSC_BlueTongueGames "Render mipmaps on the CPU".
    game.autoFlush = 2;
    game.hwFixes = "getSkipCount=GSC_BlueTongueGames";
    game.hleBindings = reunite::volcano::hleBindings();
    game.launcher = &kLauncher;
    game.installGameLayer = &installGameLayer;
    game.defaultBindings = kDefaultBindings;
    game.controlsHelp = kControlsHelp;
    game.gameplaySettings = kGameplaySettings;
    game.halfPixelOffsetSetting = kHalfPixelOffsetSetting;
    // Its fonts keep the GameCube version's button symbols (games/volcano/src/button_glyphs.cpp).
    game.gameCubeButtons = true;
#if defined(REUNITE_HAS_VU1_PROGRAMS)
    game.registerVu1Programs = &registerGeneratedVu1Programs;
#endif
    return reunite::runGameProgram(game, argc, argv);
}
