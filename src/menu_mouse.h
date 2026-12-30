// The mouse in a game's menus, the way PC menus work: the parts every game's menu hook shares (runtime/ps2_pointer.h).
// Moving the mouse over an entry highlights it, a left click on an entry picks it and a click anywhere else does nothing;
// the OS cursor shows only on the screens the game's hook knows and only while the mouse is the device in use (any key
// or controller press hides it until the mouse moves again); the left button's controls.ini binding is held back on
// those screens so that one click is not delivered twice. The keyboard and controller paths are untouched.
// REUNITE_MENU_POINTER=0 turns a game's hook off (the mouse is then only its bindings); REUNITE_MENU_POINTER_LOG=1 logs.
#pragma once

#include "runtime/ps2_pointer.h"

#include <cstdint>

namespace reunite::menu_mouse
{
    bool enabled();
    bool logging();

    // The mouse since the previous call (the frame hook's, once per vblank on the EE thread), or simulate()'s event in
    // the real mouse's place until the real mouse moves.
    ps2x::pointer::Frame poll();

    // What a scripted mouse event does with the left button: nothing (a move, the button staying as it is), one click
    // (pressed and let go), pressed and held (the moves after it drag), let go.
    enum class SimulatedButton
    {
        None,
        Click,
        Down,
        Up
    };

    // For scripted tests (the pad FIFO's "!mouse <x> <y> [click|down|up]"): the next poll() sees the mouse moved to (x, y)
    // on the picture (0..1) and the left button as `button` says. Any thread.
    void simulate(float x, float y, SimulatedButton button);

    // Which device the menus follow, and the cursor's visibility and the bindings held back that follow from it.
    class Presence
    {
    public:
        // First in each frame hook: true when a key or controller press took the menus back from the mouse (drop what
        // the mouse was steering towards). With `keysKeepMouse` only a controller does (keys and the mouse used together,
        // as when the keys move and the mouse aims).
        bool track(const ps2x::pointer::Frame &frame, bool keysKeepMouse = false);
        // A click counts as the mouse being in use.
        void clicked() { m_mouseInUse = true; }
        // Last in each frame hook: whether the hook knows the screen (a menu the mouse can point at) and the binding bits
        // (ps2x::pointer::kBind*) to hold back on it.
        void show(bool known, uint32_t suppress, bool log);
        bool mouseInUse() const { return m_mouseInUse; }

    private:
        static constexpr uint32_t kCursorGraceVblanks = 20u; // keeps the cursor from blinking while one page hands over to the next
        bool m_mouseInUse = false;
        bool m_cursorHidden = true;
        uint32_t m_knownVblanks = 0u;
        uint32_t m_suppressed = 0u;
    };
}
