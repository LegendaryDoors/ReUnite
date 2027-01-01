// ReUnite: SpongeBob SquarePants featuring Nicktoons: Globs of Doom (PS2, SLUS-21818) on the recompiled-code runtime.
// The program's start-up is every game's (src/game_program.h); this file says which game it is, gives its default
// keyboard and mouse and adds its own layer: the frame-rate option, the keyboard's menu layers, 16:9, the mouse in the
// menus, the button symbols of the device in use and the developer level select (games/globs/src/game_options.h);
// and its launcher (launcher_look.h).
#include "disc.h"
#include "cheats.h"
#include "extras.h"
#include "game_options.h"
#include "game_program.h"
#include "hle_bindings.h"
#include "launcher_look.h"

#if defined(REUNITE_HAS_VU1_PROGRAMS)
// generated/globs/vu1/vu1_programs.cpp (vu1_recomp): this game's ahead-of-time compiled VU1/VU0 microprograms by the
// hash of their code image; images it does not know stay interpreted.
void registerGeneratedVu1Programs();
#endif

namespace
{
    // This game's runtime settings (a value already in the environment wins).
    constexpr reunite::EnvDefault kEnvDefaults[] = {
        // The game loads its own MCMAN/MCSERV (the IOP bring-up 0x298410's list at 0x386F30), byte for byte Attack of
        // the Toybots' and so Nicktoons Unite!'s. The runtime's MCSERV HLE speaks the newer XMCSERV protocol and reads a
        // folder card, so use the game's modules over the emulated SIO2 card (Mcd001.ps2), as for those games.
        {"PS2X_IOP_HLE_MCSERV", "0"},
        // Its PADMAN is theirs byte for byte too, which reads both pad ports in one SIO2 transfer; with port 2 empty a
        // sticky "no response" made it drop port 1. Report RECV1 as connected when any command was answered.
        {"PS2X_SIO2_RECV1", "2"},
        // EE cycles per loop of the game's code: the other games' 16 (urban-reign-recomp's measured value), the same
        // engine. The game's clock is the host's (COP0 Count), so this only sets how much real time the game's code takes
        // per frame under host pacing.
        {"PS2X_EE_LOOP_CYCLES", "16"},
    };

    // Player 1's keyboard and mouse by default, from the game's own action map in play (Input_BuildActionMaps 0x109C20:
    // the input object's *(+0x40), the one in use with the default settings: the D-pad switches character, the other
    // map's L2 does not) and its hints (DATA/LOCALE/ENG.TRB,
    // their button symbols the font Realpolitik_Condensed's U+0100-U+010B, the same codes as Attack of the Toybots';
    //): Cross jumps (twice: a double jump) and confirms in menus, Square attacks (in
    // the air: a slam), R1 uses the gadget, L1 starts the gadget combo, Triangle interacts, the D-pad switches to the
    // other character, Start pauses, the left stick moves; Circle has no action in play. Without a keyboard or mouse
    // binding (or a controller) port 1 is empty and the game asks for a controller. So: WASD moves, Space jumps, the left button or J attacks, the right button or K uses
    // the gadget, Q is the gadget combo, E or Backspace is Triangle, the arrow keys the D-pad, Escape or Return pause,
    // Tab is Select, and G, F, C (or Control), Z, X are Circle, L2, R2, L3, R3, whose uses are not read yet.
    // The layers (games/globs/src/game_options.cpp switches them on from the game's input mode): the menus (OK = Cross,
    // back = Triangle: actions 1 and 0 of the menu map) the way PC menus work: Return or Space confirms, Escape or the
    // right button goes back, Delete is Circle, the wheel moves the selection, the left button is Cross. "Title" over it
    // on the title and the logos' and attract movies, which wait for Start: Return, Space and the left button are Start
    // there. Movies and scripted scenes in a level take the gameplay bindings: Escape or Return (Start) skips them.
    constexpr reunite::DefaultBinding kDefaultBindings[] = {
        {"", "Up", "Keyboard/Up"},
        {"", "Right", "Keyboard/Right"},
        {"", "Down", "Keyboard/Down"},
        {"", "Left", "Keyboard/Left"},
        {"", "Triangle", "Keyboard/E"}, {"", "Triangle", "Keyboard/Backspace"},
        {"", "Circle", "Keyboard/G"},
        {"", "Cross", "Keyboard/Space"},
        {"", "Square", "Pointer-0/LeftButton"}, {"", "Square", "Keyboard/J"},
        {"", "Select", "Keyboard/Tab"},
        {"", "Start", "Keyboard/Escape"}, {"", "Start", "Keyboard/Return"},
        {"", "R1", "Pointer-0/RightButton"}, {"", "R1", "Keyboard/K"},
        {"", "L1", "Keyboard/Q"},
        {"", "L2", "Keyboard/F"}, {"", "R2", "Keyboard/C"}, {"", "R2", "Keyboard/Control"},
        {"", "L3", "Keyboard/Z"}, {"", "R3", "Keyboard/X"},
        {"", "LUp", "Keyboard/W"}, {"", "LRight", "Keyboard/D"}, {"", "LDown", "Keyboard/S"}, {"", "LLeft", "Keyboard/A"},
        {"Menus", "Cross", "Keyboard/Return"}, {"Menus", "Cross", "Keyboard/Keypad+Enter"}, {"Menus", "Cross", "Keyboard/Space"},
        {"Menus", "Cross", "Pointer-0/LeftButton"},
        {"Menus", "Triangle", "Keyboard/Escape"}, {"Menus", "Triangle", "Pointer-0/RightButton"},
        {"Menus", "Circle", "Keyboard/Delete"}, {"Menus", "Up", "Pointer-0/WheelY+"}, {"Menus", "Down", "Pointer-0/WheelY-"},
        {"Title", "Start", "Keyboard/Return"}, {"Title", "Start", "Keyboard/Keypad+Enter"}, {"Title", "Start", "Keyboard/Space"},
        {"Title", "Start", "Pointer-0/LeftButton"},
    };

    // The game's controls and those defaults, for controls.ini's header.
    constexpr const char *kControlsHelp =
        "#   The game's controls: left stick = move, Cross = jump (twice: double jump), Square = attack (in the air:\n"
        "#   slam), R1 = gadget, L1 = gadget combo, Triangle = interact, D-pad = switch character, Start = pause.\n"
        "#   Menus: Cross = OK.\n"
        "#   Default keyboard and mouse (player 1):\n"
        "#     WASD move, Space jump, left button or J attack, right button or K gadget, Q gadget combo, E or Backspace\n"
        "#     interact (Triangle), arrow keys the D-pad (switch character), Escape or Return pause, Tab Select,\n"
        "#     G Circle, F L2, C or Control R2, Z L3, X R3.\n"
        "#     In menus: Return or Space OK, Escape, Backspace or the right button back, Delete = Circle, arrow keys or\n"
        "#     WASD move, the wheel scrolls. On the title: Return, Space or the left button = Start.\n"
        "#     Escape or Return skips a level's movies and scenes.\n"
        "#   Photo mode: F10 (or L3 and R3 together) in play. Move as in play, look with the arrow keys, the right stick or\n"
        "#     the mouse (click first), E and Q up and down, Shift faster, F10 again to go on.\n"
        "#   Cheats: F2 opens their page over the game, F2 again closes it.\n";

    void installGameLayer(PS2Runtime &runtime)
    {
        reunite::globs::installFrameRateHook(runtime);
        reunite::globs::installInputLayers(runtime);
        reunite::globs::installWidescreen(runtime);
        reunite::globs::installMenuPointer(runtime);
        reunite::globs::installButtonPrompts(runtime);
        reunite::globs::installLevelSelect(runtime);
        reunite::globs::installExtras(runtime);
        reunite::globs::installConsole(runtime);
        reunite::globs::installPhotoMode(runtime);
        reunite::globs::installCheats(runtime);
    }

    // config.ini's [Gameplay] settings only this game has (games/globs/src/level_select.cpp).
    constexpr const char *kGameplaySettings =
        "# Level select: 1 = the main menu has Level Select (the game's own developer level select: the hub, the\n"
        "# story's sections and bosses, the final bosses and the tongue-surfing runs, by their developer names),\n"
        "# 2 = it has Extras instead: the developers' menu (level select, model viewer, cutscene browser), and the key\n"
        "# left of 1 opens the developers' console, 0 = the original main menu (default).\n"
        "LevelSelect=0\n";

    // The launcher (src/launcher/launcher.h): the pages in the game's window, in its look.
    bool runLauncher(const std::filesystem::path &dataDir, std::filesystem::path &iso)
    {
        const reunite::launcher::Outcome outcome = reunite::launcher::run(dataDir, iso, reunite::globs::launcherGame());
        if (outcome.play)
            iso = outcome.iso;
        return outcome.play;
    }

    constexpr reunite::GameLauncher kLauncher{&reunite::launcher::shouldShow, &reunite::launcher::testMode, &runLauncher};
}

int main(int argc, char *argv[])
{
    reunite::GameProgram game{};
    game.disc = reunite::globs::kDisc;
    game.title = "SpongeBob SquarePants featuring Nicktoons: Globs of Doom";
    game.discTitle = reunite::globs::kDiscTitle;
    game.folder = "Globs";
    game.windowTitle = "ReUnite - SpongeBob SquarePants featuring Nicktoons: Globs of Doom";
    game.envDefaults = kEnvDefaults;
    // PCSX2's GameIndex.yaml has no gsHWFixes for SLUS-21818 (compat 5): no autoFlush, none else, PCSX2's default
    // half-pixel offset (off).
    game.autoFlush = 0;
    game.hwFixes = "";
    game.hleBindings = reunite::globs::hleBindings();
    game.launcher = &kLauncher;
    game.installGameLayer = &installGameLayer;
    game.defaultBindings = kDefaultBindings;
    game.controlsHelp = kControlsHelp;
    game.fifoCommand = &reunite::globs::cheatCommand;
    game.gameplaySettings = kGameplaySettings;
    // No GameCube version (it came out on the PS2, the Wii and the DS), no GameCube button symbols: a GameCube pad gets
    // the PlayStation ones.
    game.gameCubeButtons = false;
#if defined(REUNITE_HAS_VU1_PROGRAMS)
    game.registerVu1Programs = &registerGeneratedVu1Programs;
#endif
    return reunite::runGameProgram(game, argc, argv);
}
