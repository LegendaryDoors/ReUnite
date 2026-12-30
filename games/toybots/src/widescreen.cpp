// Nicktoons: Attack of the Toybots' description for the widescreen option (src/widescreen.h
// "XUI menus", "Widescreen", "Game layer: widescreen").
//
// The game draws its menus with XUI and its HUD with the GUI tree Battle for Volcano Island has. The GUI tree, the 3D
// and the display's aspect are the shared module's. XUI lays its scenes out on a root 910x586 units, scaled at start-up
// (XUI_InitSkinAndRootScale 0x1371E8) to the screen: the game's own 4:3 shows 781x586 of it, and its 16:9 layout,
// behind a display flag nothing in this build sets, 910x512. The flag also makes the legal text and the
// title ask for 16:9 pictures (bkg_Legal_NTSC_16_9, bkg_Splash_NTSC_16_9) that are not on the PS2 disc, so it stays
// clear: the root's scale is set here instead, 16:9 wherever the shared module lays the GUI out wide and the game's
// own on its 4:3 screens (the legal text, the logos, the title and the movies), which then show the game's pictures.
#include "widescreen.h"

#include "game_options.h"
#include "game_state.h"
#include "guest_ram.h"
#include "ps2_runtime.h"

#include <bit>
#include <cmath>
#include <cstdio>

namespace reunite::toybots
{
    namespace
    {
        // The states shown as the game's 4:3, whose screens are one full-screen picture or a 4:3 video: the front end's
        // sequences (the legal text, the logos, the intro movie NT07_FMV_010 and the title's attract movies), the title
        // (the logo and the vault door, bkg_Splash_NTSC) and a level's movies.
        constexpr uint32_t kNarrowStateVtables[] = {kFrontEndMovieStateVtable, kSplashScreenStateVtable, kMovieStateVtable,
                                                    kLevelMovieStateVtable};

        // XUI's root: *(*0x3AC944 + 0x138), its scale +0x70 (x) / +0x74 (y), its dirty bits +0xA4 (2: rebuild the matrix,
        // XUIElement_Update 0x2B9138). The canvas the start-up scales it by: 910 wide (0x3A9918), 586 tall (0x3A991C),
        // 16/9 (0x3A9920); the screen's size from the display (*0x3AC3F8; the renderer's vtable +0x2C, 0x27EF18, returns
        // display + 0x8C4: width, height).
        constexpr uint32_t kElementScaleX = 0x70u;
        constexpr uint32_t kElementScaleY = 0x74u;
        constexpr uint32_t kElementDirty = 0xA4u;
        constexpr uint32_t kDirtyTransform = 2u;
        constexpr uint32_t kCanvasWidth = 0x3A9918u;
        constexpr uint32_t kCanvasHeight = 0x3A991Cu;
        constexpr uint32_t kWideFactor = 0x3A9920u;
        constexpr uint32_t kDisplayPointer = 0x3AC3F8u;
        constexpr uint32_t kDisplaySize = 0x8C4u;
        // The pixel aspects the shared module writes: the game's for NTSC (0x3F6EECC0, 0.9333, from 0x3AA38C by
        // Display_SetVideoMode 0x27E760) and x4/3.
        const float kPixelAspectNarrow = std::bit_cast<float>(widescreen::GameWidescreen{}.pixelAspectNarrow);
        const float kPixelAspectWide = std::bit_cast<float>(widescreen::GameWidescreen{}.pixelAspectWide);

        // The frame the HUD and the in-level 2D sit in, built as the screen less 16 on each side (565.33 x 416, the
        // generic widget class 0x398BD8, centred in the root; read in a level): the word at +0x1C0 of the object at
        // 0x3AAE6C (vtable 0x37DA38, built by 0x164A40). Its width comes from the screen's height in square units, 448 x
        // 4/3 = 597.333. It keeps that width at 16:9: the HUD in it (class 0x37EE58, constructor 0x172AF0, at 0x3AB004)
        // takes the frame's width less 4, and its portraits and counters, placed from its edges, are at the wide
        // picture's edges with it so (a widened frame put them off the screen).
        constexpr float kFrameWidth = 448.0f * 4.0f / 3.0f - 32.0f;

        // The XUI root scaled as the start-up does it: with the flag clear and the game's pixel aspect (4:3: a square
        // scale over the canvas's height), or with the flag and the pixel aspect of a 16:9 picture (a square scale over its
        // width, the 16:9 layout).
        void layOutXui(uint8_t *rdram, bool wide)
        {
            const uint32_t manager = guest::readWord(rdram, kXuiManagerPointer);
            if (!guest::inRamRange(manager, kXuiRoot + 4u))
                return;
            const uint32_t root = guest::readWord(rdram, manager + kXuiRoot);
            const uint32_t display = guest::readWord(rdram, kDisplayPointer);
            if (!guest::inRamRange(root, kElementDirty + 4u) || !guest::inRamRange(display, kDisplaySize + 8u))
                return;
            const float width = static_cast<float>(static_cast<int32_t>(guest::readWord(rdram, display + kDisplaySize)));
            const float height = static_cast<float>(static_cast<int32_t>(guest::readWord(rdram, display + kDisplaySize + 4u)));
            const float canvasWidth = guest::readFloat(rdram, kCanvasWidth);
            const float canvasHeight = guest::readFloat(rdram, kCanvasHeight);
            if (!(width > 0.0f && height > 0.0f && canvasWidth > 0.0f && canvasHeight > 0.0f))
                return;
            const float x = wide ? width * kPixelAspectWide / canvasWidth : width * kPixelAspectNarrow / canvasHeight * 0.75f;
            const float y = wide ? height / canvasWidth * guest::readFloat(rdram, kWideFactor) : height / canvasHeight;
            if (std::fabs(guest::readFloat(rdram, root + kElementScaleX) - x) < 1e-5f &&
                std::fabs(guest::readFloat(rdram, root + kElementScaleY) - y) < 1e-5f)
                return;
            guest::writeFloat(rdram, root + kElementScaleX, x);
            guest::writeFloat(rdram, root + kElementScaleY, y);
            guest::writeWord(rdram, root + kElementDirty, guest::readWord(rdram, root + kElementDirty) | kDirtyTransform);
            std::fprintf(stderr, "[widescreen] XUI laid out %s (root scale %.4f x %.4f)\n", wide ? "16:9" : "4:3", x, y);
        }

        // Where the game puts a point of the world on the screen (widescreen::ScreenPoints
        // "Widescreen"): 0x12AA00, Volcano's 0x135818 with the view's fields 4 further on, maps the camera's yaw and pitch
        // linearly from half the game camera's angle. Its callers, each asking the display its size next (the renderer's
        // vtable +0x2C, 0x27EF18), then scaling the point to a widget's size: the floating prompt over an object 0x175BF8
        // (from 0x175F28) to the GUI root's, the arrow towards an object 0x1740B0 (a LocationIcon, from 0x174288) and
        // the marker over a distant object 0x1766D0 (from its class's update 0x1765E8) to the frame's above.
        constexpr widescreen::ScreenPointCaller kScreenPointCallers[] = {
            {0x175D78u, 0x175D8Cu, 0.0f},        // the floating prompt 0x175BF8
            {0x174110u, 0x174204u, kFrameWidth}, // the arrow 0x1740B0
            {0x176734u, 0x176764u, kFrameWidth}, // the distant object's marker 0x1766D0
        };
    }

    void installWidescreen(PS2Runtime &runtime)
    {
        widescreen::GameWidescreen d;
        // The pixel aspect 0x3F5524, read through the renderer's vtable +0x44 (0x27F080) by the camera projection and XUI's
        // start-up.
        d.pixelAspect = 0x3F5524u;
        // Camera_ApplyProjection 0x276F20 (Unite's algorithm): the full angle +0x08, 0 = the angle spans the width +0x0C,
        // non-zero = leave the pixel aspect out +0x10, active +0x60 (setter 0x276F18); it reads up to +0x64.
        d.cameraProjection = 0x276F20u;
        d.camera = {.fov = 0x08u, .fovSpansHeight = 0x0Cu, .noAspect = 0x10u, .active = 0x60u, .size = 0x68u};
        // The GUI tree (the HUD): the context *(0x3ABE4C) (gp-0x59A4) and its root (+4). GuiRenderer_BeginFrame 0x16F618
        // sets the 2D's scale to the screen's size / the root's and its origin to the screen's centre, as Volcano's, so the
        // root's translation stays 0. Its widgets are Volcano's layout.
        d.guiContextPointer = 0x3ABE4Cu;
        d.guiRoot = 0x04u;
        d.guiBegin = 0x16F618u;
        d.rootTranslationFollowsWidth = false;
        d.widget = kWidgetLayout;
        // The root is the screen in square units, not Volcano's 640x480: 640 x the pixel aspect by 448 (597.3 x 448 in the
        // running game, anchor and pivot the centre).
        d.rootWidth = 640.0f * kPixelAspectNarrow;
        d.rootHeight = 448.0f;
        d.narrowStates = kNarrowStateVtables;
        d.topStateVtable = &topStateVtable;
        d.moviePlaying = &moviePlaying;
        d.layOutOther2D = &layOutXui;
        // The game camera (0x1247B8(gp-0x6F78)): *(cameras + 8 + 4 * *(cameras + 4)) with cameras = *0x3AA878, its full
        // horizontal angle at +0x98; the view (gp-0x6F1C): its viewport *(*(view + 0xC) + 4), its cameras *(view + 0x10).
        d.screenPoints = {.worldToScreen = 0x12AA00u, .displaySize = 0x27EF18u, .gameCameras = 0x3AA878u,
                          .cameraAngle = 0x98u, .viewViewport = 0x0Cu, .viewCameras = 0x10u,
                          .callers = kScreenPointCallers};
        widescreen::install(runtime, d);
    }
}
