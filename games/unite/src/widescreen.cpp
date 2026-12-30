// Nicktoons Unite!'s description for the widescreen option (src/widescreen.h).
#include "widescreen.h"

#include "game_options.h"
#include "game_state.h"

namespace reunite::options
{
    namespace
    {
        // A state's page container (class 0x437B68, FUN_001357e8; every state's create FUN_0010edc8 makes one at
        // state+0x54, in the ring under the HUD frame): its fade is a rectangle (class 0x47FA18) embedded at +0x58, sized
        // to the root of the moment the state was created (FUN_00135878), drawn centred by the container's own draw
        // FUN_001358d8 and not a ring child; the container's own width stays 0.
        // The in-game state's is built during the loading screen's last frame, with the root at 4:3 (a level's fade-in
        // then covered only the middle).
        constexpr uint32_t kPageContainerVtable = 0x437B68u;
        constexpr uint32_t kPageContainerFade = 0x58u;
        constexpr uint32_t kRectangleVtable = 0x47FA18u;

        // The HUD frame *(*0x485934 + 0xCC), built once by FUN_00132698 together with the root as the root less 16 on
        // each side, anchored centre.
        constexpr widescreen::Frame kFrames[] = {{0x485934u, 0xCCu, 0u, 640.0f - 32.0f}};

        // The states shown as the game's 4:3 (the 2D at 640, the camera narrow, the display 4:3 "Game
        // states", "Widescreen"): the legal text and logo splashes, the title over the attract demo, the loading state
        // (which runs a level's whole loading itself). Their screens are one full-screen picture (the title's over a 3D
        // demo it hides): centred in a 16:9 frame, the sides are never drawn and the game clears the frame only when it
        // draws the 3D world (FUN_00172a00's viewport), so whatever was there stays (the legal text's first frame, drawn
        // stretched before the fit, stayed at the sides of one of the two frame buffers); at 4:3 the presentation draws
        // the bars. Not the movie state 0x4337D0 while it asks the ending's save question (game::endingSavePrompt): that
        // is a menu over the front end's purple, sized to the root.
        constexpr uint32_t kNarrowStateVtables[] = {0x433658u, 0x4337D0u, 0x4338F8u, 0x433B10u};
    }

    void installWidescreen(PS2Runtime &runtime)
    {
        widescreen::GameWidescreen d;
        // The pixel aspect the camera projection applies (FUN_003adf20 reads it through DAT_0048b718's vtable +0x4C,
        // which returns the float at 0x484F08): focalY = focalX * aspect for a camera whose field of view spans the
        // width, focalX = focalY / aspect for one whose field of view spans the height.
        d.pixelAspect = 0x484F08u;
        // The camera projection FUN_003adf20(camera) and the camera's fields it reads: the full angle (FUN_003adef8), 0 =
        // the angle spans the width (FUN_003adef0), non-zero = leave the pixel aspect out, 0 = inactive.
        d.cameraProjection = 0x3ADF20u;
        d.camera = {.fov = 0x08u, .fovSpansHeight = 0x0Cu, .noAspect = 0x10u, .active = 0x80u, .size = 0x84u};
        // The GUI: the context *0x48A1F8 (FUN_003c5270) and its root widget
        // (+4, FUN_003c5690: 640x480, translation (320, 240), pivot centre, so its translation follows its width);
        // FUN_00135da0, the GUI renderer's begin (vtable 0x437D00 +0x24), sets the 2D's scale from the root's width.
        d.guiContextPointer = 0x48A1F8u;
        d.guiRoot = 0x04u;
        d.guiBegin = 0x135DA0u;
        d.rootTranslationFollowsWidth = true;
        // A widget's fields (game_state.h).
        d.widget = game::kWidgetLayout;
        // Full-screen backgrounds (class FUN_00134bb8; FUN_00134c48 lays a 3x2 grid of tiles "<name>_<n>.tga" from
        // data/matlibs/<name>.ttl over the root's size at that moment, anchored and pivoted top-left): the splash
        // screens' bkg_Legal_NTU_NTSC_ENG, bkg_BTE_Logo_NTSC, bkg_FMOD_NTSC (FUN_00105fd8 and its neighbours), the title's
        // bkg_NTU_startscreen_NTSC (FUN_00106d68), the loading screen's picture (FUN_00107528), and the front end's
        // animated one (FUN_00105800, rebuilt each frame as "%s%02d_NTSC" by FUN_0010c788).
        d.backgroundVtable = 0x4379E8u;
        d.frames = kFrames;
        d.embeddedFullScreen = {kPageContainerVtable, kPageContainerFade, kRectangleVtable};
        d.narrowStates = kNarrowStateVtables;
        // The application's root state, slot 1 of the state stack: the loading state pops down to
        // it before switching to the level.
        d.rootState = 0x4350A0u;
        d.topStateVtable = &game::topStateVtable;
        d.moviePlaying = &game::moviePlaying;
        d.wideScreenOfNarrowState = &game::endingSavePrompt;
        d.levelRunning = &game::levelRunning;
        widescreen::install(runtime, d);
    }
}
