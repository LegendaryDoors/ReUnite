// Added by ReUnite (2026-12-26): the keyboard as a keyboard for a port, beside its pad bindings: typed text, a few keys
// held, a key of the port's own. Its own header so that changing it does not rebuild the
// generated code.
#pragma once

#include <chrono>
#include <cstdint>

// The window thread's input samples (ps2_host_input.cpp) fill these; a port reads them from its hooks (the EE thread).
namespace ps2x::keyboard
{
    enum class Key : uint8_t
    {
        Character, // a printable ASCII character, as the keyboard's layout types it
        Backquote, // the key left of 1
        Escape,
        Backspace,
        Tab,
        Enter,
        Up,
        Down
    };

    struct Event
    {
        Key key = Key::Character;
        char character = 0; // Character's
        std::chrono::steady_clock::time_point time{};
    };

    // Text input: while on, every key press comes as an event (a key held repeats, as the system repeats it) and the
    // keyboard's bindings press no pad buttons, until every key has been let go after it goes off. Off, only the
    // Backquote key's presses come. Nothing comes while the in-game menu (F2) is open. Any thread.
    void capture(bool on) noexcept;

    // The oldest event not handed out yet; false when there is none. One caller.
    [[nodiscard]] bool next(Event &event);

    // An event as if typed, for scripted tests. Any thread.
    void push(Key key, char character = 0);

    // Keys held now, whatever they are bound to, for a port's own controls (bits).
    enum Held : uint32_t
    {
        HeldUp = 1u << 0,
        HeldDown = 1u << 1,
        HeldLeft = 1u << 2,
        HeldRight = 1u << 3,
        HeldE = 1u << 4,
        HeldQ = 1u << 5,
        HeldShift = 1u << 6
    };
    [[nodiscard]] uint32_t held() noexcept;

    // How often F10 was pressed so far: the function key the runtime leaves to ports. pressPortKey counts one more, for
    // scripted tests. Any thread.
    [[nodiscard]] uint32_t portKeyPresses() noexcept;
    void pressPortKey() noexcept;

    // The pad buttons a player's bindings press now (libpad's bits, as ps2x::iop::PadButton). Any thread.
    [[nodiscard]] uint16_t padButtons(uint32_t player);
}
