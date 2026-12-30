// SpongeBob SquarePants featuring Nicktoons: Globs of Doom at 16:9 ("Game
// layer: widescreen").
//
// The game has a 16:9 mode of its own: OPTIONS > DISPLAY SETTINGS (ADisplaySettingsMenu, its "16:9" and "4:3" buttons,
// 0x1489A0) calls 0x131A30, which sets the renderer's flag +0x14, the pixel aspect (4:3: the screen's height over its
// width x 4/3, 16:9: x 16/9) and XUI's root scale: XUI lays its scenes out on a 910-wide canvas for 16:9 and a 586-tall
// one for 4:3. The camera projection (0x27D070) divides its x focal length by the pixel aspect, so every camera shows
// 4/3 as much width at 16:9 at the same height; the menus and the HUD are XUI scenes. What the PS2 leaves to the TV is
// the picture's shape, and the game does not keep the choice: each start is 4:3.
//
// So the game stays in charge of its aspect, and this follows it: the picture is shown 16:9 while the game's flag is set,
// except on the screens that are a 4:3 picture or video (the legal text and logos, the title, the movies), shown at
// 4:3 with XUI's root laid out 4:3 meanwhile. With the flag set the title and the legal text ask for 16:9 pictures
// (bkg_Splash_NTSC_16_9, bkg_Legal_NTSC_16_9) that are not on the PS2 disc, so the names' suffix is emptied and they
// keep their 4:3 pictures. REUNITE_WIDESCREEN=1 switches the game's 16:9 on at its start, as the menu would, before XUI
// lays out its first scene.
#include "game_options.h"

#include "game_state.h"
#include "guest_ram.h"
#include "ps2_runtime.h"
#include "runtime/gs/gs_aspect.h"
#include "widescreen.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace reunite::globs
{
    namespace
    {
        // The renderer *(0x3D93F0) (gp-0x7500, TRender_Construct 0x27E240; vtable 0x3D4020): +0x14 the game's 16:9 flag
        // (1: 16:9; its only writer 0x131A30), +0x8C4 the screen's width and height (its vtable +0x2C, 0x285E90).
        constexpr uint32_t kRendererPointer = 0x3D93F0u;
        constexpr uint32_t kRendererWide = 0x14u;
        constexpr uint32_t kRendererScreenSize = 0x8C4u;
        // The pixel aspect (Display_SetVideoMode 0x285570: 0.9333 for NTSC; its getter 0x286080 and setter 0x286090 are
        // the renderer's vtable +0x44 and +0x48).
        constexpr uint32_t kPixelAspect = 0x413CB4u;
        // XUI's root (game_state.h): an element with its scale at +0x70 (x) and +0x74 (y) and dirty bits at +0xA4 (2:
        // rebuild the matrix).
        constexpr uint32_t kElementScaleX = 0x70u;
        constexpr uint32_t kElementScaleY = 0x74u;
        constexpr uint32_t kElementDirty = 0xA4u;
        constexpr uint32_t kDirtyTransform = 2u;
        // XUI's canvas (0x131A30, 0x137EF0): 910 units across the width at 16:9, 586 down the height at 4:3.
        constexpr float kCanvasWide = 910.0f;
        constexpr float kCanvasTall = 586.0f;
        // XUI's start-up (0x137EF0, from AAppInitState's update 0x137D60): it lays the root out from the flag and the pixel
        // aspect. The frame's rendering (0x12F0E0, from App_FrameUpdate 0x102670, after the states' update).
        constexpr uint32_t kXuiStartUp = 0x137EF0u;
        constexpr uint32_t kRenderFrame = 0x12F0E0u;
        // The 16:9 pictures' names: the title appends "_16_9" (0x396370, ASplashScreenState's create 0x157E30) to
        // bkg_Splash_NTSC, the front end formats "%s_16_9" (0x392D00, 0x149A60) for the legal text.
        constexpr uint32_t kTitleSuffix = 0x396370u;
        constexpr uint32_t kFrontEndFormat = 0x392D00u;

        PS2Runtime::RecompiledFunction g_xuiStartUp = nullptr;
        PS2Runtime::RecompiledFunction g_renderFrame = nullptr;
        bool g_startWide = false;
        int g_display = -1; // the aspect asked of the display: 0 4:3, 1 16:9 (-1 none yet)

        uint32_t renderer(const uint8_t *rdram)
        {
            const uint32_t r = guest::readWord(rdram, kRendererPointer);
            return guest::inRamRange(r, kRendererScreenSize + 8u) ? r : 0u;
        }

        bool gameWide(const uint8_t *rdram)
        {
            const uint32_t r = renderer(rdram);
            return r != 0u && guest::readWord(rdram, r + kRendererWide) == 1u;
        }

        // The screens shown as the game's 4:3: one full-screen 4:3 picture or a 4:3 video (the legal text and logos, the
        // title, the movies). Not a level's loading screen: its picture is an XUI element 910x512 units, the 16:9 canvas
        // exactly, which the 4:3 layout (781x586 visible) cuts at the sides and bands above and below. The memory card
        // check the title puts on top for a moment draws nothing of its own: the screen below decides.
        bool narrowState(const uint8_t *rdram)
        {
            uint32_t top = topStateVtable(rdram);
            if (top == kCheckMemoryCardStateVtable)
                top = stateBelowTopVtable(rdram);
            if (top == kFrontEndMovieStateVtable || top == kSplashScreenStateVtable)
                return true;
            for (const uint32_t vtable : kMovieStateVtables)
                if (top == vtable)
                    return true;
            return false;
        }

        // A string of the game's emptied from `at` on, when it reads `expected` (so a changed build is left alone).
        void cutString(uint8_t *rdram, uint32_t address, const char *expected, uint32_t at)
        {
            const size_t length = std::strlen(expected);
            for (size_t i = 0; i <= length; ++i)
                if (guest::readByte(rdram, address + static_cast<uint32_t>(i)) != static_cast<uint8_t>(expected[i]))
                    return;
            guest::writeByte(rdram, address + at, 0u);
        }

        // XUI's root scaled as the game does it for 16:9 (wide) or 4:3, from the screen's size and the 16:9 pixel aspect
        // the game set (its 4:3 one is 3/4 of it): written only when it differs, so the game's own layout stands.
        void layOutXui(uint8_t *rdram, bool wide)
        {
            const uint32_t manager = guest::readWord(rdram, kXuiManagerPointer);
            const uint32_t r = renderer(rdram);
            if (r == 0u || !guest::inRamRange(manager, kXuiRoot + 4u))
                return;
            const uint32_t root = guest::readWord(rdram, manager + kXuiRoot);
            if (!guest::inRamRange(root, kElementDirty + 4u))
                return;
            const float width = static_cast<float>(static_cast<int32_t>(guest::readWord(rdram, r + kRendererScreenSize)));
            const float height = static_cast<float>(static_cast<int32_t>(guest::readWord(rdram, r + kRendererScreenSize + 4u)));
            const float aspect = guest::readFloat(rdram, kPixelAspect);
            if (!(width > 0.0f && height > 0.0f && aspect > 0.5f && aspect < 2.0f))
                return;
            const float x = wide ? width / kCanvasWide : height / kCanvasTall / (aspect * 0.75f);
            const float y = wide ? width / kCanvasWide * aspect : height / kCanvasTall;
            if (std::fabs(guest::readFloat(rdram, root + kElementScaleX) - x) < 1e-5f &&
                std::fabs(guest::readFloat(rdram, root + kElementScaleY) - y) < 1e-5f)
                return;
            guest::writeFloat(rdram, root + kElementScaleX, x);
            guest::writeFloat(rdram, root + kElementScaleY, y);
            guest::writeWord(rdram, root + kElementDirty, guest::readWord(rdram, root + kElementDirty) | kDirtyTransform);
            std::fprintf(stderr, "[widescreen] XUI laid out %s (root scale %.4f x %.4f)\n", wide ? "16:9" : "4:3", x, y);
        }

        void xuiStartUp(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            cutString(rdram, kTitleSuffix, "_16_9", 0u);
            cutString(rdram, kFrontEndFormat, "%s_16_9", 2u);
            if (g_startWide)
            {
                // As DISPLAY SETTINGS' 16:9 does (0x131A30): the flag, and the pixel aspect from the screen's size x 16/9.
                const uint32_t r = renderer(rdram);
                const float width = r ? static_cast<float>(static_cast<int32_t>(guest::readWord(rdram, r + kRendererScreenSize))) : 0.0f;
                const float height = r ? static_cast<float>(static_cast<int32_t>(guest::readWord(rdram, r + kRendererScreenSize + 4u))) : 0.0f;
                if (width > 0.0f && height > 0.0f)
                {
                    guest::writeWord(rdram, r + kRendererWide, 1u);
                    guest::writeFloat(rdram, kPixelAspect, height / width * (16.0f / 9.0f));
                    std::fprintf(stderr, "[widescreen] the game's 16:9 switched on (pixel aspect %.4f)\n", height / width * (16.0f / 9.0f));
                }
            }
            ctx->pc = kXuiStartUp;
            g_xuiStartUp(rdram, ctx, runtime);
        }

        // Before each frame is drawn (the states' update for it is done): XUI's root on the 4:3 screens and the display's
        // aspect for the image this frame draws.
        void renderFrame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const bool wide = gameWide(rdram);
            const bool narrow = narrowState(rdram);
            if (wide)
                layOutXui(rdram, !narrow);
            const int display = wide && !narrow && !moviePlaying(rdram) ? 1 : 0;
            if (display != g_display)
            {
                const ps2x::gs::Aspect aspect = display ? ps2x::gs::Aspect::R16_9 : ps2x::gs::Aspect::R4_3;
                if (g_display == -1)
                    ps2x::gs::setAspect(aspect);
                else
                    ps2x::gs::setAspectAtNextImage(aspect);
                g_display = display;
                std::fprintf(stderr, "[widescreen] %s\n", display ? "16:9" : wide ? "4:3 (a movie, a full-screen picture or the title)" : "4:3 (the game's 4:3)");
            }
            ctx->pc = kRenderFrame;
            g_renderFrame(rdram, ctx, runtime);
        }
    }

    void installWidescreen(PS2Runtime &runtime)
    {
        g_startWide = widescreen::enabled();
        g_xuiStartUp = runtime.lookupFunction(kXuiStartUp);
        g_renderFrame = runtime.lookupFunction(kRenderFrame);
        if (!g_xuiStartUp || !g_renderFrame || !runtime.replaceFunction(kXuiStartUp, &xuiStartUp) ||
            !runtime.replaceFunction(kRenderFrame, &renderFrame))
        {
            std::fprintf(stderr, "[widescreen] 0x%x or 0x%x is not in the recompiled code: the picture stays 4:3\n", kXuiStartUp, kRenderFrame);
            return;
        }
        std::fprintf(stderr, "[widescreen] following the game's DISPLAY SETTINGS (%s at start); the title, movies and logos at 4:3\n",
                     g_startWide ? "16:9" : "4:3");
    }
}
