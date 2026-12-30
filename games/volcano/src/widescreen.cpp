// Nicktoons: Battle for Volcano Island's description for the widescreen option (src/widescreen.h;
//).
#include "widescreen.h"

#include "game_options.h"
#include "game_state.h"
#include "guest_ram.h"
#include "ps2_runtime.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace reunite::volcano
{
    namespace
    {
        // The frames the game built as the 640-wide root less a margin, found through their pointers:
        // - the frame every page and the HUD sit in, 608x448 (the root less 16 on each side, centred), the word at +0x50
        //   of the object at gp-0x6414 (0x170600 returns it);
        // - the HUD (class 0x30A618, constructor 0x180D10, its address at gp-0x626C): HUD_Init 0x1810D8, called once per
        //   level by the in-game state's create 0x148F10 while the 4:3 loading screen is on top, sizes it to the frame's
        //   size less twice a margin from the HUD's data (20): 568x408, centred. Absent (0) outside a level.
        constexpr widescreen::Frame kFrames[] = {
            {0x3279DCu, 0x50u, 0x322338u, 640.0f - 32.0f},
            {0x327B84u, widescreen::Frame::kDirect, 0x30A618u, 640.0f - 32.0f - 40.0f},
        };

        // The states shown as the game's 4:3, whose screens are one full-screen picture: the boot sequence (the legal
        // text, the logos and their movies; 0x156B70), the title (the logo, a full-screen background with alpha, over the
        // vortex) and the Extras' concept art (AArtMenuState: left and right page through bkg_Concept01..20), artwork
        // that would be stretched to fill the width. Not the loading state (ALoadLevelState): it shows the vortex, a
        // character tumbling in it and the level's name (the loading picture's name "bkg_Load_DP_..." is built by
        // 0x14B5C0 into a local buffer and dropped), so it is 16:9 like the menus. And the movie state (AMovieState, a
        // level's story movies): the movie is 4:3 video over the whole frame, and the subtitles over it (0x1B6A18 builds
        // them for the movie when the option allows) are the 2D's, so laid out 16:9 they showed squeezed.
        constexpr uint32_t kNarrowStateVtables[] = {kBootSequenceStateVtable, kTitleStateVtable, kArtMenuStateVtable,
                                                    kMovieStateVtable};

        // The purple vortex behind the title and the menus, and over the level in the pause menu, is a model
        // (data/gui/vortex.trb; its object, 0x24 bytes, built by 0x17BE80 and 0x17BEE8, at gp-0x62AC): 0x17C0C8 places its
        // instance 13 units in front of the world's camera, with the camera's orientation and a scale of 10, and draws
        // its model (0x12BC38) with the world's projection. Sized for the game's field of view, it showed its edges at
        // the sides of the wider one: while the 3D is 16:9 it is drawn 4/3 as large across the screen (its x and y, the
        // camera's right and up), so it fills the width at its own shape.
        constexpr uint32_t kVortexPointer = 0x327B44u;
        constexpr uint32_t kVortexModel = 0x08u;
        constexpr uint32_t kVortexInstance = 0x0Cu;
        constexpr uint32_t kInstanceScale = 0x20u; // x, y, z, w: 10, 10, 10, 1 written by 0x17C0C8 before each draw
        constexpr uint32_t kModelDraw = 0x12BC38u; // draws a model's visible instances (also called by 0x12C220)
        constexpr float kVortexScale = 10.0f;

        // Full-screen backgrounds (class 0x308FC8): GuiBackground_BuildTiles 0x16F260 lays six tiles (3 columns, 2 rows)
        // over the root's size of that moment, their pointers at +0x58..+0x6C; each tile's corners are the floats at
        // *(tile+0x5C), +8 the right edge (the sum of the rounded column widths so far, no offset).
        constexpr uint32_t kBackgroundVtable = 0x308FC8u;
        constexpr uint32_t kBackgroundTiles = 0x58u;
        constexpr uint32_t kBackgroundTileCount = 6u;
        constexpr uint32_t kTileCorners = 0x5Cu;
        constexpr uint32_t kCornerRight = 0x08u;

        // The width the background's tiles span. Its own width is not it: the legal text's background, its tiles laid over
        // 640, comes back after the memory card check (which has the root 16:9) holding 853.3, and stays so; fitted by
        // that width, the 4:3 legal text was drawn at three quarters of the screen, the rest the frame before it.
        float backgroundSpan(const uint8_t *rdram, uint32_t background)
        {
            float span = 0.0f;
            for (uint32_t i = 0u; i < kBackgroundTileCount; ++i)
            {
                const uint32_t tile = guest::readWord(rdram, background + kBackgroundTiles + 4u * i);
                if (!guest::inRamRange(tile, kTileCorners + 4u))
                    return 0.0f;
                const uint32_t corners = guest::readWord(rdram, tile + kTileCorners);
                if (!guest::inRamRange(corners, 0x20u))
                    return 0.0f;
                const float right = guest::readFloat(rdram, corners + kCornerRight);
                if (!(right >= 0.0f && right < 4096.0f))
                    return 0.0f;
                span = std::max(span, right);
            }
            return span;
        }

        PS2Runtime::RecompiledFunction g_modelDraw = nullptr;

        void modelDraw(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t vortex = guest::readWord(rdram, kVortexPointer);
            if (vortex != 0u && widescreen::wideCamera() && guest::inRamRange(vortex, 0x24u) &&
                getRegU32(ctx, 4) == guest::readWord(rdram, vortex + kVortexModel))
            {
                const uint32_t instance = guest::readWord(rdram, vortex + kVortexInstance);
                if (guest::inRamRange(instance, kInstanceScale + 16u) &&
                    guest::readFloat(rdram, instance + kInstanceScale) == kVortexScale &&
                    guest::readFloat(rdram, instance + kInstanceScale + 4u) == kVortexScale)
                {
                    guest::writeFloat(rdram, instance + kInstanceScale, kVortexScale * 4.0f / 3.0f);
                    guest::writeFloat(rdram, instance + kInstanceScale + 4u, kVortexScale * 4.0f / 3.0f);
                }
            }
            g_modelDraw(rdram, ctx, runtime);
        }
    }

    namespace
    {
        // The world's dimmer: a black rectangle (class 0x322438) at +0x78 of the
        // world view *0x32703C (built by 0x1342E0), made 640x480 at the start under the 4:3 root and kept outside the
        // tree. 0x1348F8 fades it in while gp-0x6E3C holds what is being shown off (a collectible found: SpongeBob
        // turning over black while "You found ..." is read) and draws it in a GUI pass of its own between the world and
        // that: at 16:9 it covered only the middle 4:3, the level showing at the sides.
        constexpr widescreen::DetachedWidget kDetachedFullScreen[] = {{0x32703Cu, 0x78u, 0x322438u}};
    }

    namespace
    {
        // Where the game puts a point of the world on the screen (;
        // widescreen::ScreenPoints): 0x135818 maps the camera's yaw and pitch linearly from half the game camera's angle,
        // so at 16:9 the floating prompts (0x183548), the arrow pointing to an object (0x182058) and the marker over a
        // distant object (0x184058) sat away from what they mark, the more so the further from the centre. Each caller
        // next asks the display its size (0x28F870, the display's vtable +0x2C), which brings the result in.
        constexpr widescreen::ScreenPointCaller kScreenPointCallers[] = {
            {0x1836D8u, 0x1836ECu}, // the floating prompt's update 0x183548
            {0x1820B8u, 0x1821ACu}, // the arrow 0x182058
            {0x1840BCu, 0x1840ECu}, // the distant object's marker 0x184058
        };
    }

    void installWidescreen(PS2Runtime &runtime)
    {
        widescreen::GameWidescreen d;
        // The pixel aspect (gp-0x7384), read only by Display_GetPixelAspect 0x28F9D8, the display context's vtable +0x4C.
        d.pixelAspect = 0x326A6Cu;
        // Camera_ApplyProjection 0x2860A0 (Unite's algorithm): the full angle +0x08 (0x286078), 0 = the angle spans the
        // width +0x0C (0x286070), non-zero = leave the pixel aspect out +0x10, active +0xD0; it reads up to +0xD4.
        d.cameraProjection = 0x2860A0u;
        d.camera = {.fov = 0x08u, .fovSpansHeight = 0x0Cu, .noAspect = 0x10u, .active = 0xD0u, .size = 0xD8u};
        // The GUI context *(0x329360) (gp-0x4A90, built by 0x29D010) and its root (+4, 0x29D1C8: 640x480, anchor and pivot
        // the centre, translation 0). GuiRenderer_BeginFrame 0x17DEE8 (the renderer's vtable +0x24) sets the 2D's scale
        // to the screen's size / the root's and its origin to the screen's centre, so the root's translation stays 0.
        d.guiContextPointer = kGuiContextPointer;
        d.guiRoot = kGuiRoot;
        d.guiBegin = 0x17DEE8u;
        d.rootTranslationFollowsWidth = false;
        d.widget = kWidgetLayout;
        // Full-screen backgrounds (GuiBackground_BuildTiles 0x16F260: the root's size of the moment, then a 3x2 grid of
        // tiles "%s_%d.tga", anchored top-left): the legal text and logos, the title, the loading pictures and the
        // menus' animated vortex (bkg_Concept<nn>, 0x150D18).
        d.backgroundVtable = kBackgroundVtable;
        d.backgroundSpan = &backgroundSpan;
        d.frames = kFrames;
        d.detachedFullScreen = kDetachedFullScreen;
        d.narrowStates = kNarrowStateVtables;
        // The application's root state, slot 1 of the state stack: on top alone only between two states.
        d.rootState = kRootStateVtable;
        d.topStateVtable = &topStateVtable;
        d.moviePlaying = &moviePlaying;
        // The game camera (0x12FB18(gp-0x6E10)): *(cameras + 8 + 4 * *(cameras + 4)) with cameras = *0x326FE0, its full
        // horizontal angle at +0x98; the view's viewport *(*(view + 8) + 4), its cameras *(view + 0xC).
        d.screenPoints = {.worldToScreen = 0x135818u, .displaySize = 0x28F870u, .gameCameras = 0x326FE0u,
                          .cameraAngle = 0x98u, .viewViewport = 0x08u, .viewCameras = 0x0Cu,
                          .callers = kScreenPointCallers};
        widescreen::install(runtime, d);
        if (!widescreen::enabled())
            return;
        g_modelDraw = runtime.lookupFunction(kModelDraw);
        if (!g_modelDraw || !runtime.replaceFunction(kModelDraw, &modelDraw))
        {
            std::fprintf(stderr, "[widescreen] the model draw 0x%x is not in the recompiled code: the menus' vortex keeps its size\n",
                         kModelDraw);
            g_modelDraw = nullptr;
        }
    }
}
