// ReUnite: Nicktoons: Attack of the Toybots (PS2, SLUS-21605) on the recompiled-code runtime. The program's start-up is
// every game's (src/game_program.h); this file says which game it is, gives its default keyboard and mouse and adds its
// own layer (games/toybots/src/game_options.h): the frame-rate option, the keyboard's menu layers, the widescreen option,
// the mouse in the menus, the button symbols of the device in use and the level select; and its launcher
// (launcher_look.h).
#include "disc.h"
#include "game_options.h"
#include "game_program.h"
#include "hle_bindings.h"
#include "launcher_look.h"

#include <filesystem>

#if defined(REUNITE_HAS_VU1_PROGRAMS)
// generated/toybots/vu1/vu1_programs.cpp (vu1_recomp): this game's ahead-of-time compiled VU1/VU0 microprograms by the
// hash of their code image; images it does not know stay interpreted.
void registerGeneratedVu1Programs();
#endif

namespace
{
    // This game's runtime settings (a value already in the environment wins).
    constexpr reunite::EnvDefault kEnvDefaults[] = {
        // The game loads its own MCMAN/MCSERV (its IOP module list, the names at 0x3AC6F0), byte for byte Nicktoons
        // Unite!'s and Battle for Volcano Island's. The runtime's MCSERV HLE speaks the newer XMCSERV protocol and reads a
        // folder card, so use the game's modules over the emulated SIO2 card (Mcd001.ps2), as for those games.
        {"PS2X_IOP_HLE_MCSERV", "0"},
        // Its PADMAN is theirs byte for byte too, which reads both pad ports in one SIO2 transfer; with port 2 empty a
        // sticky "no response" made it drop port 1. Report RECV1 as connected when any command was answered.
        {"PS2X_SIO2_RECV1", "2"},
        // EE cycles per loop of the game's code: Unite's and Volcano's 16 (urban-reign-recomp's measured value), the same
        // engine. The game's clock is the host's (COP0 Count), so this only sets how much real time the game's code takes
        // per frame under host pacing.
        {"PS2X_EE_LOOP_CYCLES", "16"},
    };

    // Player 1's keyboard and mouse by default, from the game's own action maps (Input_BuildActionMaps 0x109098;
    //): in game Cross jumps, Square fires goo and Circle whacks (the default control
    // scheme; the other swaps them), Triangle uses what is in front, R2 held ducks, Start pauses; menus take Cross to
    // confirm and Triangle to go back. Without a keyboard or mouse binding (or a controller) port 1 is empty and the game
    // asks for a controller. So: WASD moves, Space jumps, the left button or J whacks, the right button or K fires goo,
    // E or Backspace is Triangle, Control or C ducks, Escape or Return pause, Tab is Select (it hides and shows the HUD),
    // the arrow keys the D-pad, and Q, R, F, Z, X are L1, R1, L2, L3, R3 (F, L2, switches character; L1, L3 and R3 show
    // nothing in play, and the menus' pages turn with L1 and R1).
    // The layers (games/toybots/src/game_options.cpp switches them on): the menus (OK = Cross, back = Triangle: actions 1
    // and 0 of the menu map) the way PC menus work: Return or Space confirms, Escape or the right button goes back,
    // Delete is Circle, the wheel moves the selection, the left button is Cross. "Title" over it from the start to the
    // title, which waits for Start: Return, Space and the left button are Start there. A level's movies take the gameplay
    // bindings: Escape or Return (Start) skips them. "Mech" in a mech level's gameplay, where the left button aims and
    // shoots goo towards the cursor (mech_aim.h, which holds back the left button's Circle there): the right button
    // fires the missile (R2), and Circle is J (so the symbols name J, not the left button).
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
        {"", "R2", "Keyboard/Control"}, {"", "R2", "Keyboard/C"},
        {"", "L1", "Keyboard/Q"}, {"", "R1", "Keyboard/R"}, {"", "L2", "Keyboard/F"},
        {"", "L3", "Keyboard/Z"}, {"", "R3", "Keyboard/X"},
        {"", "LUp", "Keyboard/W"}, {"", "LRight", "Keyboard/D"}, {"", "LDown", "Keyboard/S"}, {"", "LLeft", "Keyboard/A"},
        {"Menus", "Cross", "Keyboard/Return"}, {"Menus", "Cross", "Keyboard/Keypad+Enter"}, {"Menus", "Cross", "Keyboard/Space"},
        {"Menus", "Cross", "Pointer-0/LeftButton"},
        {"Menus", "Triangle", "Keyboard/Escape"}, {"Menus", "Triangle", "Pointer-0/RightButton"},
        {"Menus", "Circle", "Keyboard/Delete"}, {"Menus", "Up", "Pointer-0/WheelY+"}, {"Menus", "Down", "Pointer-0/WheelY-"},
        {"Title", "Start", "Keyboard/Return"}, {"Title", "Start", "Keyboard/Keypad+Enter"}, {"Title", "Start", "Keyboard/Space"},
        {"Title", "Start", "Pointer-0/LeftButton"},
        {"Mech", "R2", "Pointer-0/RightButton"}, {"Mech", "Circle", "Keyboard/J"},
    };

    // The game's controls and those defaults, for controls.ini's header.
    constexpr const char *kControlsHelp =
        "#   The game's controls: left stick = move, Cross = jump, Square = fire goo, Circle = whack (the other control\n"
        "#   scheme swaps Square and Circle), Triangle = use, hold R2 = duck, Start = pause. Menus: Cross = OK,\n"
        "#   Triangle = back, L1/R1 = previous/next page.\n"
        "#   Default keyboard and mouse (player 1):\n"
        "#     WASD move, Space jump, right button or K fire goo, left button or J whack, E or Backspace use (Triangle),\n"
        "#     Control or C duck, Escape or Return pause, Tab hide/show the HUD (Select), arrow keys the D-pad, Q L1, R R1,\n"
        "#     F switch character (L2), Z L3, X R3.\n"
        "#     In menus: Return or Space OK, Escape, Backspace or the right button back, Delete = Circle, arrow keys or\n"
        "#     WASD move, the wheel scrolls, Q and R turn pages; the mouse points and clicks (a volume bar: click or drag,\n"
        "#     a choice: its arrows; BACK and CONFIRM at the foot are buttons too). On the title: Return, Space or the left\n"
        "#     button = Start.\n"
        "#     Escape or Return skips a level's movies. In a mech: WASD steer, hold the left button to shoot goo towards\n"
        "#     the cursor (the right stick, aimed by the game layer), the right button, Control or C fire a missile (R2).\n";

    // config.ini's [Gameplay] settings only this game has (games/toybots/src/level_select.cpp).
    constexpr const char *kGameplaySettings =
        "# Level select: 1 = the main menu has Level Select (the game's own developer level select: the story's levels,\n"
        "# the bonus levels, the hero zones and the multiplayer arenas, by their developer names; without a saved game,\n"
        "# the game asks whether to continue without saving where it would autosave), 0 = the original main menu\n"
        "# (default).\n"
        "LevelSelect=0\n";

    // config.ini's half-pixel offset: PCSX2's GameIndex value for this game.
    constexpr const char *kHalfPixelOffsetSetting =
        "# Half-pixel offset: 0 = off, 1 = normal (vertex), 2 = special (texture) (default for this game, PCSX2's: it\n"
        "# corrects most vertical lines), 3 = special (texture, aggressive), 4 = align to native, 5 = align to native\n"
        "# with texture offset.\n"
        "HalfPixelOffset=2\n";

    void installGameLayer(PS2Runtime &runtime)
    {
        reunite::toybots::installFrameRateHook(runtime);
        reunite::toybots::installInputLayers(runtime);
        reunite::toybots::installWidescreen(runtime);
        reunite::toybots::installMenuPointer(runtime);
        reunite::toybots::installButtonPrompts(runtime);
        reunite::toybots::installLevelSelect(runtime);
    }

    // The launcher (src/launcher/launcher.h): the pages in the game's window, in its look.
    bool runLauncher(const std::filesystem::path &dataDir, std::filesystem::path &iso)
    {
        const reunite::launcher::Outcome outcome = reunite::launcher::run(dataDir, iso, reunite::toybots::launcherGame());
        if (outcome.play)
            iso = outcome.iso;
        return outcome.play;
    }

    constexpr reunite::GameLauncher kLauncher{&reunite::launcher::shouldShow, &reunite::launcher::testMode, &runLauncher};
}

int main(int argc, char *argv[])
{
    reunite::GameProgram game{};
    game.disc = reunite::toybots::kDisc;
    game.title = "Nicktoons: Attack of the Toybots";
    game.discTitle = reunite::toybots::kDiscTitle;
    game.folder = "Toybots";
    game.windowTitle = "ReUnite - Nicktoons: Attack of the Toybots";
    game.envDefaults = kEnvDefaults;
    // PCSX2's GameIndex.yaml gsHWFixes for SLUS-21605, verbatim: halfPixelOffset 2 "Corrects most vertical lines" (the
    // config.ini setting above), getSkipCount GSC_BlueTongueGames "Mipmap rendering on CPU"; no autoFlush.
    game.autoFlush = 0;
    game.hwFixes = "getSkipCount=GSC_BlueTongueGames";
    game.hleBindings = reunite::toybots::hleBindings();
    game.launcher = &kLauncher;
    game.installGameLayer = &installGameLayer;
    game.defaultBindings = kDefaultBindings;
    game.controlsHelp = kControlsHelp;
    game.gameplaySettings = kGameplaySettings;
    game.halfPixelOffsetSetting = kHalfPixelOffsetSetting;
    // No GameCube version, no GameCube button symbols: a GameCube pad gets the PlayStation ones.
    game.gameCubeButtons = false;
#if defined(REUNITE_HAS_VU1_PROGRAMS)
    game.registerVu1Programs = &registerGeneratedVu1Programs;
#endif
    return reunite::runGameProgram(game, argc, argv);
}
