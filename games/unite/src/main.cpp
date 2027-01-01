// ReUnite: Nicktoons Unite! (PS2, SLUS-21284) on the recompiled-code runtime. The program's start-up is every game's
// (src/game_program.h); this file says which game it is and adds its own layer: the launcher, the enhancements (frame
// rate, widescreen, menus by mouse, button prompts).
#include "disc.h"
#include "extras.h"
#include "game_options.h"
#include "game_program.h"
#include "hle_bindings.h"
#include "launcher/launcher.h"
#include "launcher_look.h"
#include "menu_pointer.h"

#include <filesystem>

#if defined(REUNITE_HAS_VU1_PROGRAMS)
// generated/unite/vu1/vu1_programs.cpp (vu1_recomp): registers this game's ahead-of-time compiled VU1/VU0 microprograms by
// the hash of their code image; images it does not know stay interpreted.
void registerGeneratedVu1Programs();
#endif

namespace
{
    // This game's runtime settings (a value already in the environment wins).
    constexpr reunite::EnvDefault kEnvDefaults[] = {
        // The game loads its own MCMAN/MCSERV (/MODULES on the disc). The runtime's MCSERV HLE speaks the newer XMCSERV
        // protocol and reads a folder card, so use the game's modules over the emulated SIO2 card (Mcd001.ps2).
        {"PS2X_IOP_HLE_MCSERV", "0"},
        // PADMAN (the game loads its own, plus MTAPMAN) reads both pad ports in one SIO2 transfer; with port 2 empty a
        // sticky "no response" made it drop port 1 too. Report RECV1 as connected when any command was answered.
        {"PS2X_SIO2_RECV1", "2"},
        // EE cycles per loop of the game's code: 16, urban-reign-recomp's measured value (with the runtime's 32 its frames
        // alternated around the vblank). The game's clock is the host's (COP0 Count), so this only sets how much real time
        // the game's code takes per frame under host pacing; the frame-rate ceiling depends on it.
        {"PS2X_EE_LOOP_CYCLES", "16"},
    };

    // ReUnite's enhancements (games/unite/src/game_options.h): REUNITE_FRAME_RATE (60 by default; 120/240 raise the
    // emulated vblank during gameplay) and REUNITE_WIDESCREEN, as frame hooks and data patches like PCSX2's pnach files.
    void installGameLayer(PS2Runtime &runtime)
    {
        reunite::options::installFrameRateHook(runtime);
        reunite::options::installInputLayers(runtime);
        reunite::options::installWidescreen(runtime); // REUNITE_WIDESCREEN (src/widescreen.h, games/unite/src/widescreen.cpp)
        // The mouse in the menus, the PC way (games/unite/src/menu_pointer.h): hover highlights, a click on an entry picks it.
        reunite::menus::installPointer(runtime);
        // The button symbols as the player's keys while the keyboard and mouse are in use (src/button_glyphs.h,
        // games/unite/src/button_glyphs.cpp): the keycaps go to PCSX2's GS before it opens.
        reunite::options::installButtonPrompts(runtime);
        // What the developers left in the game, on its own Extras page (REUNITE_EXTRAS, games/unite/src/extras.h).
        reunite::unite::installExtras(runtime);
    }

    // config.ini's [Gameplay] settings only this game has (games/unite/src/extras.cpp).
    constexpr const char *kGameplaySettings =
        "# Extras: 1 = the game's own Extras menu also has what its developers left in the game: a test level, a note to\n"
        "# themselves, their mode for filming the game, and the Cross Save Bonuses without the other games' saves.\n"
        "# 0 = the original menu (default).\n"
        "Extras=0\n";

    // The launcher (src/launcher/launcher.h): the pages in the game's window, in its look (games/unite/src/launcher_look.h).
    bool runLauncher(const std::filesystem::path &dataDir, std::filesystem::path &iso)
    {
        const reunite::launcher::Outcome outcome = reunite::launcher::run(dataDir, iso, reunite::unite::launcherGame());
        if (outcome.play)
            iso = outcome.iso;
        return outcome.play;
    }

    constexpr reunite::GameLauncher kLauncher{&reunite::launcher::shouldShow, &reunite::launcher::testMode, &runLauncher};

    // Player 1's keyboard and mouse by default. They follow the game's own action map (DATA.ISO
    // /DATA/OPTIONS/CONTROLS_PS2.INI), for play: WASD moves, Space jumps (Circle), the
    // left button or J attacks (Cross, held to charge), E interacts (Square), the right button, Left Shift or K raises
    // the shield (R1), Q is the team combo (L1), the wheel, the side buttons or Z/X pick the previous/next ability
    // (L2/R2), the arrow keys or 1-4 switch heroes (the D-pad: the HUD shows the heroes up, right, down and left),
    // Escape, Return or Tab pause (Start), Backspace is Triangle.
    // The layers (games/unite/src/game_options.cpp switches them on): the game's menus (CONTROLS_PS2.INI: OK = Cross,
    // Cancel = Triangle, Circle deletes a save on the Load screen and shows more in the upgrade shop) the way PC menus
    // work: Return or Space confirms, Escape or the right button goes back, Delete is Circle, the wheel moves the
    // selection. "Menus" is on in every menu, dialog and movie, also the pause menu, where Triangle closes it like Start
    // (checked). "Title" is on over it while a splash screen is up (the logos, the attract
    // demo and "Press the START button", which takes only Start; their SplashStateMap confirms with Cross or Start):
    // there Return, Space and the left button are Start alone, so the press does not carry on into the main menu as a
    // Cross. "Upgrade": Goddard's upgrade page ("Press the START button when ready"; Cross buys): Return is Start there,
    // Space and J still buy, Escape and Backspace still go back.
    constexpr reunite::DefaultBinding kDefaultBindings[] = {
        {"", "Up", "Keyboard/Up"}, {"", "Up", "Keyboard/1"},
        {"", "Right", "Keyboard/Right"}, {"", "Right", "Keyboard/2"},
        {"", "Down", "Keyboard/Down"}, {"", "Down", "Keyboard/3"},
        {"", "Left", "Keyboard/Left"}, {"", "Left", "Keyboard/4"},
        {"", "Triangle", "Keyboard/Backspace"},
        {"", "Circle", "Keyboard/Space"},
        {"", "Cross", "Pointer-0/LeftButton"}, {"", "Cross", "Keyboard/J"},
        {"", "Square", "Keyboard/E"},
        {"", "Start", "Keyboard/Escape"}, {"", "Start", "Keyboard/Return"}, {"", "Start", "Keyboard/Tab"},
        {"", "L1", "Keyboard/Q"},
        {"", "L2", "Pointer-0/WheelY+"}, {"", "L2", "Pointer-0/Button4"}, {"", "L2", "Keyboard/Z"},
        {"", "R1", "Pointer-0/RightButton"}, {"", "R1", "Keyboard/LeftShift"}, {"", "R1", "Keyboard/K"},
        {"", "R2", "Pointer-0/WheelY-"}, {"", "R2", "Pointer-0/Button5"}, {"", "R2", "Keyboard/X"},
        {"", "LUp", "Keyboard/W"}, {"", "LRight", "Keyboard/D"}, {"", "LDown", "Keyboard/S"}, {"", "LLeft", "Keyboard/A"},
        {"Menus", "Cross", "Keyboard/Return"}, {"Menus", "Cross", "Keyboard/Keypad+Enter"}, {"Menus", "Cross", "Keyboard/Space"},
        {"Menus", "Triangle", "Keyboard/Escape"}, {"Menus", "Triangle", "Pointer-0/RightButton"},
        {"Menus", "Circle", "Keyboard/Delete"}, {"Menus", "Up", "Pointer-0/WheelY+"}, {"Menus", "Down", "Pointer-0/WheelY-"},
        {"Title", "Start", "Keyboard/Return"}, {"Title", "Start", "Keyboard/Keypad+Enter"}, {"Title", "Start", "Keyboard/Space"},
        {"Title", "Start", "Pointer-0/LeftButton"},
        {"Upgrade", "Start", "Keyboard/Return"}, {"Upgrade", "Start", "Keyboard/Keypad+Enter"},
    };

    // The game's controls and those defaults, for controls.ini's header.
    constexpr const char *kControlsHelp =
        "#   The game's controls (its own control file): left stick = move, Circle = jump, Cross = attack (hold to charge),\n"
        "#   Square = interact / pick up / talk, R1 = shield (hold), L1 = team combo, L2 / R2 = previous / next ability,\n"
        "#   D-pad = switch hero (the HUD shows Timmy up, SpongeBob right, Jimmy down, Danny left), Start = pause, right\n"
        "#   stick = look around. Menus: Cross = OK, Triangle = back, Circle = delete a save / more information.\n"
        "#   Default keyboard and mouse (player 1):\n"
        "#     WASD move, Space jump, left button or J attack, E interact, right button, Left Shift or K shield, Q team combo,\n"
        "#     wheel, side buttons or Z / X previous / next ability, arrow keys or 1-4 switch hero, Escape, Return or Tab\n"
        "#     pause. In menus: Return or Space OK, Escape, Backspace or the right button back, Delete = Circle, arrow keys or\n"
        "#     WASD move, the wheel scrolls, Tab = Start. On the title: Return, Space or the left button = Start.\n";

    // config.ini's half-pixel offset: align to native, against the line its full-screen sprites leave above 1x.
    constexpr const char *kHalfPixelOffsetSetting =
        "# Half-pixel offset: 0 = off, 1 = normal (vertex), 2 = special (texture), 3 = special (texture, aggressive),\n"
        "# 4 = align to native (default for this game: its full-screen sprites, such as the cutscene bars, are drawn half a\n"
        "# pixel short, which leaves a line of the scene at the right and bottom edges above 1x; the row and column 4 leaves\n"
        "# at the top and left are cleared to black), 5 = align to native with texture offset.\n"
        "HalfPixelOffset=4\n";
}

int main(int argc, char *argv[])
{
    reunite::GameProgram game{};
    game.disc = reunite::kUniteDisc;
    game.title = "Nicktoons Unite!";
    game.discTitle = "Nicktoons Unite! (USA)";
    game.folder = reunite::kGameFolder;
    game.windowTitle = "ReUnite - Nicktoons Unite!";
    game.envDefaults = kEnvDefaults;
    // PCSX2's GameIndex.yaml gsHWFixes for SLUS-21284, verbatim: autoFlush 2 "Fixes glows. Also needed for recursive
    // mipmap rendering" (1 = sprites only gave ~158 against ~148 frames/s at the 240 setting in Jimmy's Lab),
    // textureInsideRT 1 "Fixes rainbow lighting for some areas", getSkipCount GSC_BlueTongueGames "Mipmap rendering on
    // CPU" (and its FMV draw: the game's dithered depth pattern over a frame wider than the frame buffer). Plus ReUnite's
    // own beforeDraw OI_BlueTongueTiles: the 256x256 tiles of the full-screen pictures sample clamped instead of wrapped
    // at their edges, which removes the tile seams when upscaling.
    game.autoFlush = 2;
    game.hwFixes = "textureInsideRT=1;getSkipCount=GSC_BlueTongueGames;beforeDraw=OI_BlueTongueTiles";
    game.hleBindings = reunite::unite::hleBindings();
    game.launcher = &kLauncher;
    game.installGameLayer = &installGameLayer;
#if defined(REUNITE_HAS_VU1_PROGRAMS)
    game.registerVu1Programs = &registerGeneratedVu1Programs;
#endif
    game.defaultBindings = kDefaultBindings;
    game.controlsHelp = kControlsHelp;
    game.gameplaySettings = kGameplaySettings;
    game.halfPixelOffsetSetting = kHalfPixelOffsetSetting;
    // Its fonts keep the GameCube version's button symbols (games/unite/src/button_glyphs.cpp).
    game.gameCubeButtons = true;
    return reunite::runGameProgram(game, argc, argv);
}
