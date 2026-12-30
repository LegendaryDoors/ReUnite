// The widescreen option (config.ini [Gameplay] Widescreen = REUNITE_WIDESCREEN=1) for Blue Tongue's engine, whose 3D
// camera projection applies a pixel aspect read from guest RAM and whose 2D is Toshi's GUI: a tree of widgets laid out
// on a root 640 units wide, drawn into the 640-pixel frame. Each game describes where these are (GameWidescreen).
//
// The PS2 frame stays 640 pixels wide and the picture is shown at 16:9, except while a movie (4:3 video) plays and on
// the screens that are one full-screen picture (the legal text and logo splashes, the title, the loading screen),
// shown as the game's 4:3: centred in a 16:9 frame their sides would never be drawn.
// - 3D: the pixel aspect x4/3 makes a camera whose field of view spans the height show 4/3 as much width. A camera whose
//   field of view spans the width gets its field of view widened for the projection's own call (tan of the half angle
//   x4/3), so its height stays as on the PS2. The culling planes come from the same projection.
// - 2D: the GUI renderer's begin sets the 2D's scale to the frame's width / the root's width. The root is made 853.33
//   units wide as soon as it exists, so every widget is drawn at 3/4 width (the right shape at 16:9) and those anchored
//   to the sides move to the 16:9 edges; the frames the game built as the root less a margin and the widgets that copied
//   the root's 640 before that are widened with it. Full-screen backgrounds are fitted to the root by their own matrix,
//   and the full-screen rectangles the game sized 640 itself (in the tree, embedded in a container or kept outside the
//   tree) by their width.
// - 2D over the 3D (prompts and markers the game places from a point of the world through the camera's yaw and pitch):
//   moved to where the widened camera shows that point (ScreenPoints).
//   The layout is brought up to date at each vblank, when the GUI starts drawing a frame and before a projection after
//   a state change, and the display follows what was drawn last (a GUI frame laid out one way or the other, a movie).
// REUNITE_WIDESCREEN_LOG=1 logs the fit and dumps the widget tree after each change of the state on top.
#pragma once

#include "gui_widget.h"

#include <cstdint>
#include <span>

class PS2Runtime;

namespace reunite::widescreen
{
    // The camera's fields the projection reads.
    struct CameraLayout
    {
        uint32_t fov = 0u;            // the full angle in radians
        uint32_t fovSpansHeight = 0u; // 0: the angle spans the width
        uint32_t noAspect = 0u;       // non-zero: the projection leaves the pixel aspect out
        uint32_t active = 0u;         // 0: the projection does nothing
        uint32_t size = 0u;           // bytes read, for the range check
    };

    // A widget the game built as the 640-wide root less a margin (a HUD frame), found through a pointer: *(*pointer +
    // field), or *pointer with kDirect. Widened with the root, and so are the widgets under it that copied its width.
    struct Frame
    {
        static constexpr uint32_t kDirect = 0xFFFFFFFFu;
        uint32_t pointer = 0u;
        uint32_t field = kDirect;
        uint32_t vtable = 0u; // its class, checked when not 0
        float width = 0.0f;   // its width under the game's 640-wide root
    };

    // A full-screen widget embedded in a widget of another class rather than linked in the ring (so the tree walk does
    // not reach it), sized to the root of the moment its container was built.
    struct EmbeddedWidget
    {
        uint32_t containerVtable = 0u; // 0: none
        uint32_t offset = 0u;
        uint32_t vtable = 0u;
    };

    // A full-screen widget the game keeps outside the tree and draws in a pass of its own (a dimmer drawn between the
    // world and what it shows off), found through a pointer: *(*pointer + field), its class checked when `vtable` is not
    // 0. Sized to the root of the moment it was built; fitted to the root as the tree's full-screen widgets are.
    struct DetachedWidget
    {
        uint32_t pointer = 0u;
        uint32_t field = 0u;
        uint32_t vtable = 0u;
    };

    // Where the game puts a point of the world on the screen for the 2D it shows over the 3D (floating prompts, the
    // arrow towards an object, the marker over a distant one): a function (a0 a view, a1 the point, a2 the result's x
    // and y; f12-f15 margins left, right, top, bottom; its return value says where it clamped) that maps the camera's
    // yaw and pitch to the point linearly, from half the game camera's own angle to half the view's width and height.
    // That angle is the game's, not the widened projection's, so at 16:9 a point would be put as far across the wide
    // picture as it is across the 4:3 one. Each caller asks the display its size next, and the result is brought in
    // then (a wrapper cannot act after the function it wraps).
    struct ScreenPointCaller
    {
        uint32_t worldToScreenReturn = 0u; // the return address of its call of the world-to-screen
        uint32_t displaySizeReturn = 0u;   // and of its call of the display's size that follows
        // 0: the caller scales the point to a widget as wide as the screen (the root, or a frame widened with it).
        // Otherwise the game's width of the frame it scales the point to (x times the frame's width over the display's,
        // from the frame's left edge), a frame the game keeps at that width, centred in the root (one whose contents lay
        // themselves out from it): the point is given so that it lands where the frame widened with the root would put
        // it.
        float frameWidth = 0.0f;
    };
    struct ScreenPoints
    {
        uint32_t worldToScreen = 0u; // 0: none
        uint32_t displaySize = 0u;   // the display's vtable +0x2C
        // The game camera: *(cameras + 8 + 4 * *(cameras + 4)) with cameras = *gameCameras, its full horizontal angle
        // at +cameraAngle.
        uint32_t gameCameras = 0u;
        uint32_t cameraAngle = 0x98u;
        // The view: its viewport *(*(view + viewViewport) + 4), width and height the floats at +viewportWidth/Height;
        // its cameras *(view + viewCameras), up to 4 at +cameraList, the current one's index at +cameraIndex.
        uint32_t viewViewport = 0x08u;
        uint32_t viewportWidth = 0x1Cu;
        uint32_t viewportHeight = 0x20u;
        uint32_t viewCameras = 0x0Cu;
        uint32_t cameraList = 0x10u;
        uint32_t cameraIndex = 0x20u;
        std::span<const ScreenPointCaller> callers;
    };

    struct GameWidescreen
    {
        // The pixel aspect the camera projection reads, and the projection itself (wrapped).
        uint32_t pixelAspect = 0u;
        uint32_t pixelAspectNarrow = 0x3F6EECC0u; // 0.9333, the game's
        uint32_t pixelAspectWide = 0x3F9F4880u;   // 1.2444 (x4/3)
        uint32_t cameraProjection = 0u;
        CameraLayout camera;

        // The GUI: a pointer to its context, the root's field in it, the renderer's begin (wrapped), the widgets.
        uint32_t guiContextPointer = 0u;
        uint32_t guiRoot = 0u;
        uint32_t guiBegin = 0u;
        gui::WidgetLayout widget; // the background fit uses its matrix's x scale and x translation
        // The root's size as the game makes it (its 4:3); laid out 16:9 it is 4/3 as wide.
        float rootWidth = 640.0f;
        float rootHeight = 480.0f;
        // The root's x translation is half its width (the 2D's origin at the frame's top left), or left alone (the
        // origin at the frame's centre).
        bool rootTranslationFollowsWidth = false;
        // Full-screen backgrounds (absolute tiles laid over the root's size when built): fitted by their own matrix.
        uint32_t backgroundVtable = 0u;
        // The width a background's tiles span, read from the tiles (0 when unknown); nullptr: the background's own width,
        // which then must be the width its tiles were laid over.
        float (*backgroundSpan)(const uint8_t *rdram, uint32_t background) = nullptr;
        std::span<const Frame> frames;
        EmbeddedWidget embeddedFullScreen;
        std::span<const DetachedWidget> detachedFullScreen;

        // The states shown as the game's 4:3 (their vtables) and the application's root state, on top only between two
        // states (the layout stays as it was then).
        std::span<const uint32_t> narrowStates;
        uint32_t rootState = 0u;
        uint32_t (*topStateVtable)(const uint8_t *rdram) = nullptr;
        bool (*moviePlaying)(const uint8_t *rdram) = nullptr;
        // A screen of a narrow state that is a menu over a full-width background, laid out 16:9 (nullptr: none).
        bool (*wideScreenOfNarrowState)(const uint8_t *rdram) = nullptr;
        // For the log (nullptr: not logged).
        bool (*levelRunning)(const uint8_t *rdram) = nullptr;
        // A 2D of the game's own beside the GUI tree (menus drawn by another system), laid out 16:9 (`wide`) or as the
        // game's 4:3 wherever the GUI tree is; nullptr: none.
        void (*layOutOther2D)(uint8_t *rdram, bool wide) = nullptr;
        // The 2D placed over the 3D by the world's points (none when its worldToScreen is 0).
        ScreenPoints screenPoints;
    };

    // REUNITE_WIDESCREEN=1.
    bool enabled();

    // The 3D is shown 16:9 now (the state on top is not one of the game's 4:3 screens), for a game's own hooks on what
    // its cameras draw.
    bool wideCamera();

    // How much wider a widened camera's view is: the tangent of its half angle x4/3, so every point of the 3D is 3/4 as
    // far from the picture's centre as in the game's 4:3.
    inline constexpr float kWiden = 4.0f / 3.0f;

    // The projection widens this camera now (the 3D is 16:9, and the camera is active with a field of view that spans
    // the width): for a game's own placement of things over its 3D.
    bool widensCamera(const uint8_t *rdram, uint32_t camera);

    // When REUNITE_WIDESCREEN=1: wraps the projection and the GUI's begin, and adds the frame hook. After the recompiled
    // functions are registered and before the runtime runs.
    void install(PS2Runtime &runtime, const GameWidescreen &game);
}
