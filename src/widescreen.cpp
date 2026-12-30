// The widescreen option for Blue Tongue's engine (see widescreen.h).
#include "widescreen.h"

#include "guest_ram.h"
#include "ps2_runtime.h"
#include "runtime/gs/gs_aspect.h"
#include "runtime/gs/gs_pcsx2_backend.h"
#include "runtime/ps2_pnach.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace reunite::widescreen
{
    namespace
    {
        using guest::inRamRange;
        using guest::readFloat;
        using guest::readWord;
        using guest::writeFloat;
        using guest::writeWord;

        constexpr uint32_t kMaxDepth = 16u;
        constexpr uint32_t kMaxWidgets = 4096u;

        GameWidescreen g_game;
        const gui::WidgetLayout &W = g_game.widget;

        // The GUI root's size as the game makes it, and its width laid out 16:9.
        float rootWidth()
        {
            return g_game.rootWidth;
        }
        float rootHeight()
        {
            return g_game.rootHeight;
        }
        float rootWideWidth()
        {
            return g_game.rootWidth * kWiden;
        }

        PS2Runtime::RecompiledFunction g_projection = nullptr; // the game's projection
        std::atomic<bool> g_wideCamera{false};
        std::atomic<uint32_t> g_widenedCameras{0};

        bool narrowState(const uint8_t *rdram);
        void update(uint8_t *rdram);

        // The projection for a camera whose field of view spans the width: the angle widened so that tan(half) is 4/3 as
        // large, for this call only (the camera keeps its own angle; nothing else reads the widened one).
        void wideProjection(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            // The world draws before the GUI in a frame: a state that changed since the last update (a level's first
            // frame) is laid out before its first projection.
            if (g_wideCamera.load(std::memory_order_relaxed) == narrowState(rdram))
                update(rdram);
            const CameraLayout &c = g_game.camera;
            const uint32_t camera = getRegU32(ctx, 4);
            if (!widensCamera(rdram, camera))
            {
                g_projection(rdram, ctx, runtime);
                return;
            }
            const float fov = readFloat(rdram, camera + c.fov);
            const float wide = 2.0f * std::atan(std::tan(0.5f * fov) * kWiden);
            writeFloat(rdram, camera + c.fov, wide);
            g_projection(rdram, ctx, runtime);
            writeFloat(rdram, camera + c.fov, fov);
            if (g_widenedCameras.fetch_add(1u, std::memory_order_relaxed) == 0u)
                std::fprintf(stderr, "[widescreen] a camera with a horizontal field of view: %.1f degrees widened to %.1f\n",
                             fov * 57.29578f, wide * 57.29578f);
        }

        bool same(float a, float b)
        {
            return std::fabs(a - b) < 0.01f;
        }

        // Every widget under `widget` that has the width `from` (one the game copied from the root or a frame when it
        // built it) gets `to`; backgrounds keep theirs. Anchors follow at once: the game lays each widget out from its
        // parent's current size every time it draws.
        void resizeTree(uint8_t *rdram, uint32_t widget, float from, float to, uint32_t depth, uint32_t &budget)
        {
            if (depth >= kMaxDepth)
                return;
            const uint32_t end = widget + W.children;
            for (uint32_t child = readWord(rdram, widget + W.firstChild); child != 0u && child != end && budget != 0u;
                 child = readWord(rdram, child + W.nextSibling))
            {
                --budget;
                if (!inRamRange(child, W.size))
                    return;
                if (readWord(rdram, child + W.vtable) != g_game.backgroundVtable && same(readFloat(rdram, child + W.width), from))
                    writeFloat(rdram, child + W.width, to);
                resizeTree(rdram, child, from, to, depth + 1u, budget);
            }
        }

        uint32_t guiRoot(const uint8_t *rdram)
        {
            const uint32_t context = readWord(rdram, g_game.guiContextPointer);
            const uint32_t root = context == 0u ? 0u : readWord(rdram, context + g_game.guiRoot);
            return root != 0u && inRamRange(root, W.size) ? root : 0u;
        }

        // The GUI root laid out 16:9 wide or 4:3 (the game's), and every widget that copied its width when it was built
        // (the widgets built later take the root's size of that moment themselves). 0 while the GUI does not exist yet,
        // -1 when its root has neither width (left alone), 1 when it is laid out so already, 2 when it was laid out now.
        // Checked each frame: a quick state brings back the root as it was saved.
        int layOutRoot(uint8_t *rdram, bool wide)
        {
            const uint32_t root = guiRoot(rdram);
            if (root == 0u)
                return 0;
            const float from = wide ? rootWidth() : rootWideWidth();
            const float to = wide ? rootWideWidth() : rootWidth();
            const float width = readFloat(rdram, root + W.width);
            if (same(width, to))
                return 1;
            if (!same(width, from))
            {
                std::fprintf(stderr, "[widescreen] the GUI root is %.1f wide, not the game's %.1f: the 2D stays as it is\n", width,
                             rootWidth());
                return -1;
            }
            writeFloat(rdram, root + W.width, to);
            if (g_game.rootTranslationFollowsWidth)
                writeFloat(rdram, root + W.translateX(), to * 0.5f);
            uint32_t budget = kMaxWidgets;
            resizeTree(rdram, root, from, to, 0u, budget);
            return 2;
        }

        // The frames laid out with the root, each checked every time: a frame the game builds while the root is 4:3 (a
        // HUD sized during a level's loading screen) is widened as soon as the root is, with the widgets under it that
        // copied its width.
        void layOutFrames(uint8_t *rdram, bool wide)
        {
            static const bool log = std::getenv("REUNITE_WIDESCREEN_LOG") && *std::getenv("REUNITE_WIDESCREEN_LOG") == '1';
            static uint32_t lastSeen[8] = {}; // per frame: the widget last logged, so each new one is logged once
            uint32_t index = 0u;
            for (const Frame &f : g_game.frames)
            {
                const uint32_t slot = index++ % std::size(lastSeen);
                uint32_t frame = readWord(rdram, f.pointer);
                if (frame != 0u && f.field != Frame::kDirect)
                    frame = inRamRange(frame, f.field + 4u) ? readWord(rdram, frame + f.field) : 0u;
                const bool found = frame != 0u && inRamRange(frame, W.size);
                if (log && found && frame != lastSeen[slot])
                {
                    lastSeen[slot] = frame;
                    std::fprintf(stderr, "[widescreen] frame %u: %08x class %08x (expected %08x), %.3f wide (the game's %.3f)\n", slot, frame,
                                 readWord(rdram, frame + W.vtable), f.vtable, readFloat(rdram, frame + W.width), f.width);
                }
                if (!found || (f.vtable != 0u && readWord(rdram, frame + W.vtable) != f.vtable))
                    continue;
                const float narrowWidth = f.width;
                const float wideWidth = f.width + (rootWideWidth() - rootWidth());
                const float from = wide ? narrowWidth : wideWidth;
                const float to = wide ? wideWidth : narrowWidth;
                if (!same(readFloat(rdram, frame + W.width), from))
                    continue;
                if (log)
                    std::fprintf(stderr, "[widescreen] frame %u (%08x) laid out %.1f wide\n", slot, frame, to);
                writeFloat(rdram, frame + W.width, to);
                uint32_t budget = kMaxWidgets;
                resizeTree(rdram, frame, from, to, 0u, budget);
            }
        }

        bool g_log = false; // this frame's fit is logged (REUNITE_WIDESCREEN_LOG)

        // The full-screen widgets whose fit was logged since the state on top changed: some games set a widget's size
        // back to 640x480 in its own update every frame (fitted again before each draw), logged once.
        uint32_t g_loggedWidgets[16] = {};
        uint32_t g_loggedCount = 0u;

        bool logOnce(uint32_t widget)
        {
            for (uint32_t i = 0u; i < g_loggedCount; ++i)
                if (g_loggedWidgets[i] == widget)
                    return false;
            if (g_loggedCount < std::size(g_loggedWidgets))
                g_loggedWidgets[g_loggedCount++] = widget;
            return true;
        }

        struct Layout
        {
            int gui = -1;     // the 2D: -1 not laid out yet (no GUI), 0 4:3, 1 16:9, -2 a root this does not know (left alone)
            int drawn = -1;   // what was drawn last: 0 a frame laid out 4:3 or a movie, 1 a frame laid out 16:9 (-1 none yet)
            int display = -1; // the display's aspect asked for: 0 4:3, 1 16:9
            bool refused = false;
        } g_layout;

        bool narrowState(const uint8_t *rdram)
        {
            const uint32_t top = g_game.topStateVtable(rdram);
            if (top == g_game.rootState)
                return g_layout.gui == 0;
            if (g_game.wideScreenOfNarrowState && g_game.wideScreenOfNarrowState(rdram))
                return false;
            for (const uint32_t vtable : g_game.narrowStates)
                if (top == vtable)
                    return true;
            // Not the in-game state while its level is not running (leaving the level, a controller removed): those frames
            // draw only the HUD and the GUI over the last 16:9 frame of the world.
            return false;
        }

        // A widget the size of the whole root (Volcano's: 640 or 853.33 x 480), given the root's width now.
        void fitFullScreen(uint8_t *rdram, uint32_t widget, float rootWidth, const char *what)
        {
            const float width = readFloat(rdram, widget + W.width);
            if (!same(readFloat(rdram, widget + W.height), rootHeight()) || same(width, rootWidth) ||
                !(same(width, g_game.rootWidth) || same(width, rootWideWidth())))
                return;
            if (g_log && logOnce(widget))
                std::fprintf(stderr, "[widescreen]   %s %08x (class %08x) %.1f wide -> %.1f\n", what, widget,
                             readWord(rdram, widget + W.vtable), width, rootWidth);
            writeFloat(rdram, widget + W.width, rootWidth);
        }

        // The backgrounds fill the root as it is now (each was laid out over the root's width when it was built, often
        // while a 4:3 screen was on top), and so do the full-screen widgets the game sized 640x480 itself.
        void fitBackgrounds(uint8_t *rdram, uint32_t widget, float rootWidth, uint32_t depth, uint32_t &budget)
        {
            if (depth >= kMaxDepth)
                return;
            const EmbeddedWidget &embedded = g_game.embeddedFullScreen;
            const uint32_t end = widget + W.children;
            for (uint32_t child = readWord(rdram, widget + W.firstChild); child != 0u && child != end && budget != 0u;
                 child = readWord(rdram, child + W.nextSibling))
            {
                --budget;
                if (!inRamRange(child, W.size))
                    return;
                const uint32_t vtable = readWord(rdram, child + W.vtable);
                if (vtable != g_game.backgroundVtable)
                {
                    // A full-screen widget the game sized 640x480 itself (built after the root was widened, it never
                    // copied the root's width) fills the width like the backgrounds, and one laid out 16:9 is brought
                    // back to 640 under a 4:3 root.
                    fitFullScreen(rdram, child, rootWidth, "full-screen");
                    if (embedded.containerVtable != 0u && vtable == embedded.containerVtable &&
                        inRamRange(child + embedded.offset, W.size) &&
                        readWord(rdram, child + embedded.offset + W.vtable) == embedded.vtable)
                        fitFullScreen(rdram, child + embedded.offset, rootWidth, "embedded full-screen");
                    fitBackgrounds(rdram, child, rootWidth, depth + 1u, budget);
                    continue;
                }
                // Its tiles span the width it was built with (the root's then): scaled to the root's width now. The game's
                // description can read that span from the tiles themselves, when the background's own width may have
                // changed since.
                float width = readFloat(rdram, child + W.width);
                if (g_game.backgroundSpan)
                    if (const float span = g_game.backgroundSpan(rdram, child); span > 1.0f)
                        width = span;
                if (!(width > 1.0f))
                    continue;
                const float scale = rootWidth / width;
                const float offset = 0.0f;
                if (g_log && (!same(readFloat(rdram, child + W.scaleX()), scale) || !same(readFloat(rdram, child + W.translateX()), offset)))
                    std::fprintf(stderr, "[widescreen]   background %08x (parent %08x) %.1f wide, matrix x %.3f +%.1f -> %.3f +%.1f\n", child,
                                 widget, width, readFloat(rdram, child + W.scaleX()), readFloat(rdram, child + W.translateX()), scale, offset);
                if (!same(readFloat(rdram, child + W.scaleX()), scale))
                    writeFloat(rdram, child + W.scaleX(), scale);
                if (!same(readFloat(rdram, child + W.translateX()), offset))
                    writeFloat(rdram, child + W.translateX(), offset);
            }
        }

        // REUNITE_WIDESCREEN_LOG: every widget wider than 300 under `widget`, with its class and fit.
        void dumpTree(const uint8_t *rdram, uint32_t widget, uint32_t depth, uint32_t &budget)
        {
            if (depth >= kMaxDepth)
                return;
            const uint32_t end = widget + W.children;
            for (uint32_t child = readWord(rdram, widget + W.firstChild); child != 0u && child != end && budget != 0u;
                 child = readWord(rdram, child + W.nextSibling))
            {
                --budget;
                if (!inRamRange(child, W.size))
                {
                    std::fprintf(stderr, "[widescreen]   %*s%08x: not in RAM\n", static_cast<int>(depth * 2u), "", child);
                    return;
                }
                const float width = readFloat(rdram, child + W.width);
                if (width > 300.0f)
                    std::fprintf(stderr, "[widescreen]   %*s%08x class %08x %.1f x %.1f, matrix x %.3f +%.1f, anchor %u pivot %u\n",
                                 static_cast<int>(depth * 2u), "", child, readWord(rdram, child + W.vtable), width,
                                 readFloat(rdram, child + W.height), readFloat(rdram, child + W.scaleX()),
                                 readFloat(rdram, child + W.translateX()), readWord(rdram, child + W.anchor), readWord(rdram, child + W.pivot));
                dumpTree(rdram, child, depth + 1u, budget);
            }
        }

        void fitBackgrounds(uint8_t *rdram, uint32_t root)
        {
            static uint32_t dumpIn = 0u;
            if (dumpIn != 0u && --dumpIn == 0u)
            {
                std::fprintf(stderr, "[widescreen] widgets under the root %08x (%.1f wide):\n", root, readFloat(rdram, root + W.width));
                uint32_t budget = kMaxWidgets;
                dumpTree(rdram, root, 0u, budget);
            }
            // REUNITE_WIDESCREEN_LOG=1: the backgrounds and their fit each time the state on top changes.
            static const bool logEnabled = std::getenv("REUNITE_WIDESCREEN_LOG") && *std::getenv("REUNITE_WIDESCREEN_LOG") == '1';
            static uint32_t lastTop = 0u;
            const uint32_t top = g_game.topStateVtable(rdram);
            g_log = logEnabled;
            if (g_log && top != lastTop)
            {
                if (g_game.levelRunning)
                    std::fprintf(stderr, "[widescreen] state %08x on top (4:3: %d, level running: %d), root %.1f wide\n", top,
                                 narrowState(rdram) ? 1 : 0, g_game.levelRunning(rdram) ? 1 : 0, readFloat(rdram, root + W.width));
                else
                    std::fprintf(stderr, "[widescreen] state %08x on top (4:3: %d), root %.1f wide\n", top, narrowState(rdram) ? 1 : 0,
                                 readFloat(rdram, root + W.width));
                dumpIn = 90u;
                g_loggedCount = 0u;
            }
            lastTop = top;
            uint32_t budget = kMaxWidgets;
            const float rootWidth = readFloat(rdram, root + W.width);
            fitBackgrounds(rdram, root, rootWidth, 0u, budget);
            // The full-screen widgets the game keeps outside the tree.
            for (const DetachedWidget &detached : g_game.detachedFullScreen)
            {
                const uint32_t owner = readWord(rdram, detached.pointer);
                if (owner == 0u || !inRamRange(owner + detached.field, 4u))
                    continue;
                const uint32_t widget = readWord(rdram, owner + detached.field);
                if (widget != 0u && inRamRange(widget, W.size) && (detached.vtable == 0u || readWord(rdram, widget + W.vtable) == detached.vtable))
                    fitFullScreen(rdram, widget, rootWidth, "detached full-screen");
            }
            g_log = false;
        }

        // The layout for the state on top now: the pixel aspect, the cameras, the 2D and the backgrounds.
        void update(uint8_t *rdram)
        {
            if (!rdram || g_layout.refused)
                return;
            const bool wide = !narrowState(rdram);
            // Checked each time like the 2D: a quick state brings the word back as it was saved.
            const uint32_t aspect = wide ? g_game.pixelAspectWide : g_game.pixelAspectNarrow;
            const uint32_t value = readWord(rdram, g_game.pixelAspect);
            if (value != aspect)
            {
                if (value != g_game.pixelAspectNarrow && value != g_game.pixelAspectWide)
                {
                    std::fprintf(stderr, "[widescreen] 0x%x holds %08x, not the game's pixel aspect: widescreen off\n",
                                 g_game.pixelAspect, value);
                    g_layout.refused = true;
                    g_wideCamera.store(false, std::memory_order_relaxed);
                    ps2x::gs::setAspect(ps2x::gs::Aspect::R4_3);
                    return;
                }
                writeWord(rdram, g_game.pixelAspect, aspect);
            }
            g_wideCamera.store(wide, std::memory_order_relaxed);
            if (g_game.layOutOther2D)
                g_game.layOutOther2D(rdram, wide);
            if (g_layout.gui != -2)
            {
                const int laidOut = layOutRoot(rdram, wide);
                if (laidOut < 0)
                    g_layout.gui = -2;
                else if (laidOut > 0)
                {
                    if (laidOut == 2)
                        std::fprintf(stderr, "[widescreen] the 2D laid out %s\n", wide ? "16:9 wide" : "4:3 (a full-screen picture or the title)");
                    g_layout.gui = wide ? 1 : 0;
                    layOutFrames(rdram, wide);
                }
            }
            if (g_layout.gui >= 0)
                if (const uint32_t root = guiRoot(rdram))
                    fitBackgrounds(rdram, root);
        }

        // The display's aspect, at each vblank: that of the frames drawn (a movie, 4:3 video the game draws over the whole
        // frame, at 4:3 whatever the 2D is).
        void updateDisplay(const uint8_t *rdram)
        {
            if (g_layout.refused)
                return;
            // The aspect of what was drawn last, so a frame left on display while nothing draws keeps its own: the last
            // front-end frame after the player picks a level, the last frame of a movie, the last loading frame while the
            // level is set up.
            if (g_game.moviePlaying(rdram))
                g_layout.drawn = 0;
            const int display = g_layout.drawn != -1 ? g_layout.drawn : (g_layout.gui == 0 ? 0 : 1);
            if (display != g_layout.display)
            {
                // From the first image drawn the new way: the one on screen keeps its own aspect until the GS shows it
                // (switched at once, the last frame of the other layout showed squeezed or stretched for a field or two).
                const ps2x::gs::Aspect aspect = display ? ps2x::gs::Aspect::R16_9 : ps2x::gs::Aspect::R4_3;
                if (g_layout.display == -1)
                    ps2x::gs::setAspect(aspect);
                else
                    ps2x::gs::setAspectAtNextImage(aspect);
                g_layout.display = display;
                std::fprintf(stderr, "[widescreen] %s\n", display ? "16:9" : "4:3 (a movie, a full-screen picture or the title)");
            }
        }

        // The GUI renderer's begin: it sets the 2D's scale from the root's width, so the layout is brought up to date
        // first.
        PS2Runtime::RecompiledFunction g_guiBegin = nullptr;

        void guiBegin(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            update(rdram);
            const int drawn = g_layout.gui == 0 ? 0 : 1;
            if (drawn != g_layout.drawn && g_layout.drawn != -1)
                std::fprintf(stderr, "[widescreen] a frame laid out %s begins (after field %llu queued for the GS)\n", drawn ? "16:9" : "4:3",
                             static_cast<unsigned long long>(GSPcsx2Backend::FieldsQueued()));
            g_layout.drawn = drawn;
            g_guiBegin(rdram, ctx, runtime);
        }
    }

    bool enabled()
    {
        const char *value = std::getenv("REUNITE_WIDESCREEN");
        return value && *value == '1';
    }

    bool wideCamera()
    {
        return g_wideCamera.load(std::memory_order_relaxed);
    }

    bool widensCamera(const uint8_t *rdram, uint32_t camera)
    {
        const CameraLayout &c = g_game.camera;
        if (!g_wideCamera.load(std::memory_order_relaxed) || !inRamRange(camera, c.size) ||
            readWord(rdram, camera + c.active) == 0u || readWord(rdram, camera + c.fovSpansHeight) != 0u ||
            readWord(rdram, camera + c.noAspect) != 0u)
            return false;
        const float fov = readFloat(rdram, camera + c.fov);
        return fov > 0.0f && fov < 3.1f;
    }

    namespace
    {
        // The 2D placed over the 3D (ScreenPoints): while the view's camera is widened, the world-to-screen's result x
        // is moved to where the wide picture shows that yaw (wideOffset) and the left and right margins to where the
        // wide picture's are in the game's units (narrowOffset), so it clamps at the wide edges. Its y, the pitch mapped
        // linearly whatever the yaw, falls short of the projection's tan(pitch) / cos(yaw) more the further to the side:
        // inside the 4:3 picture it stays the game's, beyond it grows as 1 / cos(yaw) does past the 4:3 edge
        // (wideHeight).

        // A result to bring in: where, the caller's stack and its call of the display's size, the view's size, half the
        // game camera's angle, the top and bottom margins.
        struct PendingPoint
        {
            uint32_t result = 0u;
            uint32_t sp = 0u;
            const ScreenPointCaller *caller = nullptr;
            float width = 0.0f;
            float height = 0.0f;
            float halfAngle = 0.0f;
            float top = 0.0f;
            float bottom = 0.0f;
        };
        PendingPoint g_pendingPoint; // the EE's host thread only
        uint32_t g_pointsMoved = 0u; // for the log

        PS2Runtime::RecompiledFunction g_worldToScreen = nullptr;
        PS2Runtime::RecompiledFunction g_displaySize = nullptr;

        // The camera the view projects with, 0 when it cannot be read.
        uint32_t viewCamera(const uint8_t *rdram, uint32_t view)
        {
            const ScreenPoints &s = g_game.screenPoints;
            const uint32_t cameras = readWord(rdram, view + s.viewCameras);
            if (!inRamRange(cameras, std::max(s.cameraIndex, s.cameraList + 12u) + 4u))
                return 0u;
            const uint32_t index = readWord(rdram, cameras + s.cameraIndex);
            return index < 4u ? readWord(rdram, cameras + s.cameraList + 4u * index) : 0u;
        }

        // Half the game camera's angle, the one the world-to-screen maps by (radians; 0 when it cannot be read).
        float gameHalfAngle(const uint8_t *rdram)
        {
            const ScreenPoints &s = g_game.screenPoints;
            const uint32_t cameras = readWord(rdram, s.gameCameras);
            if (!inRamRange(cameras, 8u))
                return 0.0f;
            const uint32_t index = readWord(rdram, cameras + 4u);
            const uint32_t camera = index < 16u ? readWord(rdram, cameras + 8u + 4u * index) : 0u;
            if (!inRamRange(camera, s.cameraAngle + 4u))
                return 0.0f;
            const float half = 0.5f * readFloat(rdram, camera + s.cameraAngle);
            return half > 0.01f && half < 1.5f ? half : 0.0f;
        }

        // Where the wide picture shows a yaw the game put `n` half widths of its 4:3 picture from the centre (the yaw
        // over its half angle), in half widths of the wide picture: inside the 4:3 picture the game's own placement, 3/4
        // as far out, as everything the widened camera draws there; beyond, where it never put anything on screen and
        // its linear map would fall short of the widened projection's tangent (3% of the width at the edges, for 60°),
        // the widened projection's own place, tan(yaw) / tan(the wide half angle): the two meet at the 4:3 edge.
        float wideOffset(float n, float halfAngle)
        {
            if (std::fabs(n) <= 1.0f)
                return n / kWiden;
            const float yaw = std::min(std::fabs(n) * halfAngle, 1.55f);
            return std::copysign(std::tan(yaw) / (std::tan(halfAngle) * kWiden), n);
        }

        // wideOffset's inverse: the game's offset shown `wide` half widths of the wide picture from the centre.
        float narrowOffset(float wide, float halfAngle)
        {
            if (std::fabs(wide) <= 1.0f / kWiden)
                return wide * kWiden;
            return std::copysign(std::atan(std::fabs(wide) * std::tan(halfAngle) * kWiden) / halfAngle, wide);
        }

        // How much farther from the centre the wide picture shows the height of a point the game put `n` half widths of
        // its 4:3 picture to the side: 1 inside the 4:3 picture (the game's own placement); beyond, cos(the 4:3 edge's yaw)
        // / cos(yaw), the projection's growth past the edge.
        float wideHeight(float n, float halfAngle)
        {
            if (std::fabs(n) <= 1.0f)
                return 1.0f;
            return std::cos(halfAngle) / std::cos(std::min(std::fabs(n) * halfAngle, 1.55f));
        }

        void worldToScreen(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const ScreenPoints &s = g_game.screenPoints;
            g_pendingPoint = {};
            const uint32_t ra = getRegU32(ctx, 31), view = getRegU32(ctx, 4);
            const ScreenPointCaller *caller = nullptr;
            for (const ScreenPointCaller &c : s.callers)
                if (c.worldToScreenReturn == ra)
                    caller = &c;
            if (caller && wideCamera() && inRamRange(view, std::max(s.viewViewport, s.viewCameras) + 4u))
            {
                const uint32_t viewport = readWord(rdram, readWord(rdram, view + s.viewViewport) + 4u);
                const bool sized = inRamRange(viewport, std::max(s.viewportWidth, s.viewportHeight) + 4u);
                const float width = sized ? readFloat(rdram, viewport + s.viewportWidth) : 0.0f;
                const float height = sized ? readFloat(rdram, viewport + s.viewportHeight) : 0.0f;
                const float halfAngle = gameHalfAngle(rdram);
                if (width > 0.0f && width < 4096.0f && height > 0.0f && height < 4096.0f && halfAngle > 0.0f &&
                    widensCamera(rdram, viewCamera(rdram, view)))
                {
                    // A margin m clamps at (half - m) / half of the half width from the centre: where the wide picture's is.
                    const float half = 0.5f * width;
                    const float top = ctx->f[14], bottom = ctx->f[15];
                    ctx->f[12] = half - half * narrowOffset((half - ctx->f[12]) / half, halfAngle);
                    ctx->f[13] = half - half * narrowOffset((half - ctx->f[13]) / half, halfAngle);
                    g_pendingPoint = {getRegU32(ctx, 6), getRegU32(ctx, 29), caller, width, height, halfAngle, top, bottom};
                }
            }
            ctx->pc = s.worldToScreen;
            g_worldToScreen(rdram, ctx, runtime);
        }

        void displaySize(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_pendingPoint.caller && getRegU32(ctx, 31) == g_pendingPoint.caller->displaySizeReturn &&
                getRegU32(ctx, 29) == g_pendingPoint.sp)
            {
                const PendingPoint &p = g_pendingPoint;
                if (inRamRange(p.result, 8u))
                {
                    const float half = 0.5f * p.width, middle = 0.5f * p.height;
                    const float x = readFloat(rdram, p.result), y = readFloat(rdram, p.result + 4u);
                    const float n = (x - half) / half;
                    float wideX = half + half * wideOffset(n, p.halfAngle);
                    if (const float frame = p.caller->frameWidth; frame > 0.0f)
                    {
                        // The caller puts it at x * frame / width from the left edge of a frame of the game's width
                        // centred in the wide root; the frame widened with the root (its left edge where the game's is
                        // at 4:3) would have it at wideX * (frame + extra) / width from there.
                        const float extra = rootWideWidth() - rootWidth();
                        wideX = (-0.5f * extra + wideX * (frame + extra) / p.width) * p.width / frame;
                    }
                    writeFloat(rdram, p.result, wideX);
                    // kept within the top and bottom margins, where the game clamps it
                    const float wideY = std::clamp(middle + (y - middle) * wideHeight(n, p.halfAngle),
                                                   std::min(p.top, p.height - p.bottom), std::max(p.top, p.height - p.bottom));
                    writeFloat(rdram, p.result + 4u, wideY);
                    static const bool log = std::getenv("REUNITE_WIDESCREEN_LOG") && *std::getenv("REUNITE_WIDESCREEN_LOG") == '1';
                    if (log && g_pointsMoved++ % 120u == 0u)
                        std::fprintf(stderr, "[widescreen] a point over the 3D (caller 0x%x): (%.1f, %.1f) -> (%.1f, %.1f) of %.0fx%.0f, "
                                             "game half angle %.1f degrees (%u moved)\n",
                                     p.caller->worldToScreenReturn, x, y, wideX, wideY, p.width, p.height, p.halfAngle * 57.29578f,
                                     g_pointsMoved);
                }
                g_pendingPoint = {};
            }
            ctx->pc = g_game.screenPoints.displaySize;
            g_displaySize(rdram, ctx, runtime);
        }

        void installScreenPoints(PS2Runtime &runtime)
        {
            const ScreenPoints &s = g_game.screenPoints;
            if (s.worldToScreen == 0u)
                return;
            g_worldToScreen = runtime.lookupFunction(s.worldToScreen);
            g_displaySize = runtime.lookupFunction(s.displaySize);
            // The display's size first: alone it changes nothing.
            if (!g_worldToScreen || !g_displaySize || !runtime.replaceFunction(s.displaySize, &displaySize) ||
                !runtime.replaceFunction(s.worldToScreen, &worldToScreen))
                std::fprintf(stderr, "[widescreen] 0x%x or 0x%x is not in the recompiled code: the 2D over the 3D keeps the 4:3 placement\n",
                             s.worldToScreen, s.displaySize);
        }
    }

    void install(PS2Runtime &runtime, const GameWidescreen &game)
    {
        if (!enabled())
            return;
        if (!game.topStateVtable || !game.moviePlaying)
        {
            std::fprintf(stderr, "[widescreen] the game's description lacks its state: widescreen off\n");
            return;
        }
        g_game = game;
        g_projection = runtime.lookupFunction(g_game.cameraProjection);
        if (!g_projection || !runtime.replaceFunction(g_game.cameraProjection, &wideProjection))
        {
            std::fprintf(stderr, "[widescreen] the camera projection 0x%x is not in the recompiled code: widescreen off\n",
                         g_game.cameraProjection);
            g_projection = nullptr;
            return;
        }
        g_guiBegin = runtime.lookupFunction(g_game.guiBegin);
        if (!g_guiBegin || !runtime.replaceFunction(g_game.guiBegin, &guiBegin))
        {
            std::fprintf(stderr, "[widescreen] the GUI renderer's begin 0x%x is not in the recompiled code: the layout follows at vblank only\n",
                         g_game.guiBegin);
            g_guiBegin = nullptr;
        }
        installScreenPoints(runtime);
        std::fprintf(stderr, "[widescreen] 16:9 (3D wider, 2D at its shape); the title, movies, logos and loading pictures at 4:3\n");
        ps2x::pnach::addFrameHook([&runtime]()
                                  {
                                      uint8_t *rdram = runtime.memory().getRDRAM();
                                      if (!rdram)
                                          return;
                                      update(rdram);
                                      updateDisplay(rdram);
                                  });
    }
}
