// The mouse in a game's menus (see menu_mouse.h).
#include "menu_mouse.h"

#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace reunite::menu_mouse
{
    namespace
    {
        // simulate()'s event (pad FIFO thread to EE thread): pending until poll() takes it, its place kept until the real
        // mouse moves.
        std::mutex g_simulatedMutex;
        bool g_simulatedPending = false;
        bool g_simulatedActive = false;
        bool g_simulatedHeld = false; // the left button down since a "down" (until "up" or the real mouse moves)
        ps2x::pointer::Frame g_simulated;
        constexpr uint32_t kLeftHeld = 1u << ps2x::pointer::Left;
    }

    bool enabled()
    {
        const char *value = std::getenv("REUNITE_MENU_POINTER");
        return !(value && *value == '0');
    }

    bool logging()
    {
        const char *value = std::getenv("REUNITE_MENU_POINTER_LOG");
        return value && *value == '1';
    }

    ps2x::pointer::Frame poll()
    {
        ps2x::pointer::Frame frame = ps2x::pointer::poll();
        std::lock_guard<std::mutex> lock(g_simulatedMutex);
        if (frame.moved)
        {
            g_simulatedActive = false;
            g_simulatedHeld = false;
        }
        if (g_simulatedPending)
        {
            g_simulatedPending = false;
            g_simulatedActive = true;
            frame.moved = true;
            frame.presses[ps2x::pointer::Left] += g_simulated.presses[ps2x::pointer::Left];
            frame.releases[ps2x::pointer::Left] += g_simulated.releases[ps2x::pointer::Left];
            g_simulatedHeld = (g_simulated.held & kLeftHeld) != 0u;
        }
        if (g_simulatedActive)
        {
            frame.x = g_simulated.x;
            frame.y = g_simulated.y;
            frame.inside = g_simulated.inside;
            frame.held = (frame.held & ~kLeftHeld) | (g_simulatedHeld ? kLeftHeld : 0u);
        }
        return frame;
    }

    void simulate(float x, float y, SimulatedButton button)
    {
        std::lock_guard<std::mutex> lock(g_simulatedMutex);
        // Held from the event before unless this one presses or lets go (an event not yet taken counts as taken).
        const bool held = g_simulatedPending ? (g_simulated.held & kLeftHeld) != 0u : g_simulatedHeld;
        g_simulated = {};
        g_simulated.inside = x >= 0.0f && x <= 1.0f && y >= 0.0f && y <= 1.0f;
        g_simulated.x = g_simulated.inside ? x : -1.0f;
        g_simulated.y = g_simulated.inside ? y : -1.0f;
        const bool press = button == SimulatedButton::Click || button == SimulatedButton::Down;
        const bool release = button == SimulatedButton::Click || button == SimulatedButton::Up;
        g_simulated.presses[ps2x::pointer::Left] = press ? 1u : 0u;
        g_simulated.releases[ps2x::pointer::Left] = release ? 1u : 0u;
        const bool heldAfter = button == SimulatedButton::Down || (held && button == SimulatedButton::None);
        g_simulated.held = heldAfter ? kLeftHeld : 0u;
        g_simulatedPending = true;
    }

    bool Presence::track(const ps2x::pointer::Frame &frame, bool keysKeepMouse)
    {
        bool handedBack = false;
        if (frame.controller || (frame.keyboard && !keysKeepMouse))
        {
            m_mouseInUse = false;
            handedBack = true;
        }
        if (frame.moved)
            m_mouseInUse = true;
        return handedBack;
    }

    void Presence::show(bool known, uint32_t suppress, bool log)
    {
        const uint32_t held = known ? suppress : 0u;
        if (held != m_suppressed)
        {
            m_suppressed = held;
            ps2x::pointer::suppressBindings(held);
        }
        if (known)
            m_knownVblanks = kCursorGraceVblanks;
        else if (m_knownVblanks != 0u)
            --m_knownVblanks;
        const bool hide = !m_mouseInUse || m_knownVblanks == 0u;
        if (hide != m_cursorHidden)
        {
            m_cursorHidden = hide;
            ps2x::pointer::setCursorHidden(hide);
            if (log)
                std::fprintf(stderr, "[menus] cursor %s\n", hide ? "hidden" : "shown");
        }
    }
}
