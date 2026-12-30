// Added by ReUnite (2026-10-30): the mouse as a pointer over the game's picture, for a port's mouse-native menus.
// Its own header so that changing it does not rebuild the generated code.
// Modified by ReUnite (2026-12-11): holdRightStick, a port's analog hold of a player's right stick.
#pragma once

#include <cstdint>

// The window thread (the one that owns the raylib window, polls its input and samples the pads: ps2_host_input.cpp)
// keeps running totals of the mouse's presses, releases, wheel steps and moves and of the key and controller presses;
// poll() hands a port's frame hook (ps2x::pnach::addFrameHook: the EE thread, once per vblank) what changed since its
// previous call, so nothing is lost or seen twice whatever the two threads' rates. Every press counts, also a click let
// go before the window thread sampled it (GLFW's button and scroll callbacks are chained in front of raylib's). The
// setters may be called from any thread; the window thread applies them at its next sample.
namespace ps2x::pointer
{
    // raylib's mouse buttons (PCSX2's Pointer-0/LeftButton, RightButton, MiddleButton).
    enum Button : uint32_t
    {
        Left,
        Right,
        Middle,
        ButtonCount
    };

    struct Frame
    {
        // The cursor on the picture as the window shows it: 0..1 from the picture's left / top edge to its right /
        // bottom edge, whatever the aspect ratio, stretch, integer scaling or window size (PCSX2's GS: the rectangle of
        // its last present, PCSX2's GSTranslateWindowToDisplayCoordinates; the built-in GS: the rectangle the host loop
        // drew into). -1 for both and `inside` false off the picture (the black bars, no picture yet). It is the last
        // position the window saw: a cursor that left the window keeps it.
        float x = -1.0f;
        float y = -1.0f;
        bool inside = false;
        // The PS2 display area the picture shows, in PS2 pixels (PCSX2's PCRTC resolution, before the upscale: 640x448
        // for Nicktoons Unite!); 0 before the first picture.
        uint32_t displayWidth = 0u;
        uint32_t displayHeight = 0u;
        bool focused = false; // the window has the keyboard focus (messages a test posts arrive without it)
        bool hostUi = false;  // the in-game menu (F2) has the input: none of the changes below count while it is open
        uint32_t held = 0u;   // the buttons down now (bit = Button)
        // Since the previous call:
        bool moved = false;                  // the mouse moved (not the window moving or resizing under a still mouse)
        uint32_t presses[ButtonCount] = {};  // presses of each button
        uint32_t releases[ButtonCount] = {}; // and releases
        int32_t wheel = 0;                   // whole wheel steps, up (away from the player) positive
        bool keyboard = false;               // a key some pad binds was pressed (not the host's own F3, F11, ...)
        bool controller = false;             // a controller button was pressed, or a stick or trigger pushed past half way
    };

    // EE thread: the cursor now and what changed since the previous call. Meant for one caller (the port's frame hook):
    // each change is handed out once.
    [[nodiscard]] Frame poll();

    // Hides the OS cursor over the game window (false shows it again). It stays visible while the in-game menu (F2) is
    // open.
    void setCursorHidden(bool hidden) noexcept;

    // controls.ini's mouse bindings (Pointer-0/...; by default the left button is Cross or, on
    // the title screens, Start, the right button R1 or, in menus, Triangle, the wheel L2/R2 or, in menus, Up/Down, the
    // side buttons L2/R2) that stop pressing pad buttons while the port handles the mouse itself, so that one click is
    // not delivered twice. Bit n is Pointer-0/Button<n+1> (0 left, 1 right, 2 middle, 3 and 4 the side buttons); a
    // button held when its bit clears counts as released until it is let go. The wheel bits drop the steps instead of
    // queueing them. Only the bindings: poll() still counts every press and step.
    constexpr uint32_t kBindLeft = 1u << 0;
    constexpr uint32_t kBindRight = 1u << 1;
    constexpr uint32_t kBindMiddle = 1u << 2;
    constexpr uint32_t kBindButtons = 0xFFu; // Button1-Button8
    constexpr uint32_t kBindWheelLeft = 1u << 8;   // WheelX-
    constexpr uint32_t kBindWheelRight = 1u << 9;  // WheelX+
    constexpr uint32_t kBindWheelDown = 1u << 10;  // WheelY-
    constexpr uint32_t kBindWheelUp = 1u << 11;    // WheelY+
    constexpr uint32_t kBindWheel = 0xF00u;
    constexpr uint32_t kBindAll = kBindButtons | kBindWheel;
    void suppressBindings(uint32_t mask) noexcept;

    // A stick pushed all the way for a press (menus that read the left stick, as the PS2X_PAD_FIFO's lup/ldown/... do).
    enum class Stick : uint8_t
    {
        None,
        LeftUp,
        LeftDown,
        LeftLeft,
        LeftRight
    };

    // One press of PS2 pad buttons (libpad's bits, ps2x::iop::PadButton in ps2x/iop/iop_pad.h: Triangle 0x1000, Circle
    // 0x2000, Cross 0x4000, Square 0x8000, Up 0x10, Right 0x20, Down 0x40, Left 0x80, Start 0x8) and/or a stick direction
    // on a player's pad (0 = player 1), on top of what its bindings press, the way the PS2X_PAD_FIFO presses are:
    // whatever the window focus, and the suppressed bindings above do not touch it. A click then confirms through the
    // game's own pad handling. The press is held for `vblanks` emulated vblanks from the first pad read that sees it (the
    // pad module reads once per vblank; the wheel steps hold 4) and let go for as long; presses queued while one
    // plays follow in order (up to 16), so each call is one press the game sees. Dropped while the in-game menu (F2) is
    // open. Any thread.
    void pressPadButtons(uint16_t buttons, uint32_t vblanks = 4u, uint32_t player = 0u, Stick stick = Stick::None);

    // The presses of pressPadButtons still queued or playing for a player (0 once the last one has been let go).
    [[nodiscard]] uint32_t pendingPadPresses(uint32_t player = 0u);

    // A player's right stick held at (x, y) in place of what its bindings give it (-1..1 each, x to the right, y
    // downwards as libpad's bytes run; the pad counts as connected), from the next pad read until called again with
    // `hold` false: the port's own analog input, such as aiming with the mouse. Not while the in-game menu (F2) is
    // open. Any thread.
    void holdRightStick(uint32_t player, bool hold, float x = 0.0f, float y = 0.0f) noexcept;
}
