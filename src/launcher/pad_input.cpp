// ReUnite, GPL-3.0. See pad_input.h.
#include "launcher/pad_input.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>

#if defined(REUNITE_HAS_SDL3)
#include <SDL3/SDL.h>
#endif

namespace reunite::launcher
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        constexpr int kMaxDevices = 16; // ps2_host_gamepads::kMaxDevices: SDL-0 .. SDL-15
        // PCSX2's names of SDL's buttons and axes (ps2_host_input.cpp kSdlButtonNames / kSdlAxisNames), in
        // SDL_GamepadButton / SDL_GamepadAxis order: the runtime reads no button past Touchpad.
        constexpr std::array<const char *, 21> kButtonNames{
            "FaceSouth", "FaceEast", "FaceWest", "FaceNorth", "Back", "Guide", "Start", "LeftStick", "RightStick",
            "LeftShoulder", "RightShoulder", "DPadUp", "DPadDown", "DPadLeft", "DPadRight", "Misc1", "Paddle1",
            "Paddle2", "Paddle3", "Paddle4", "Touchpad"};
        constexpr std::array<const char *, 6> kAxisNames{"LeftX", "LeftY", "RightX", "RightY", "LeftTrigger", "RightTrigger"};
        enum Button
        {
            South,
            East,
            West,
            North,
            Back,
            Guide,
            Start,
            DPadUp = 11,
            DPadDown,
            DPadLeft,
            DPadRight
        };
        enum Axis
        {
            LeftX,
            LeftY,
            RightX,
            RightY,
            LeftTrigger,
            RightTrigger
        };
        constexpr size_t kHalves = kAxisNames.size() * 2u; // each axis' negative and positive half

        // A stick or trigger counts as pressed past half way and as let go below 35% (no flicker at the threshold); a
        // capture waits for an input held when it started to come back below 30%.
        constexpr float kPress = 0.5f;
        constexpr float kRelease = 0.35f;
        constexpr float kRest = 0.3f;
        // Held directions repeat like a keyboard's keys.
        constexpr auto kRepeatDelay = std::chrono::milliseconds(400);
        constexpr auto kRepeatInterval = std::chrono::milliseconds(90);

        enum Direction
        {
            Up,
            Down,
            Left,
            Right,
            DirectionCount
        };
    }

    struct PadInput::State
    {
        struct Device
        {
#if defined(REUNITE_HAS_SDL3)
            SDL_Gamepad *gamepad = nullptr;
            SDL_JoystickID id = 0;
#endif
            std::string name;
            std::array<bool, kButtonNames.size()> held{};      // at the previous poll
            std::array<bool, kHalves> halfHeld{};               // [axis * 2 + (positive ? 1 : 0)]
            std::array<bool, kButtonNames.size()> heldBlocked{}; // capture: held when it began, until let go
            std::array<bool, kHalves> halfBlocked{};
        };
        std::array<Device, kMaxDevices> devices;
        bool open = false;
        bool capturing = false;
        std::array<bool, DirectionCount> directionHeld{};
        std::array<Clock::time_point, DirectionCount> nextRepeat{};

#if defined(REUNITE_HAS_SDL3)
        // ps2_host_gamepads.cpp addGamepad: the player index SDL gives the controller (an Xbox controller's XInput
        // number) when it is free, else the lowest free number.
        void add(SDL_JoystickID id)
        {
            for (const Device &device : devices)
                if (device.gamepad && device.id == id)
                    return;
            SDL_Gamepad *gamepad = SDL_OpenGamepad(id);
            if (!gamepad)
            {
                std::fprintf(stderr, "[launcher] could not open controller %u: %s\n", static_cast<unsigned>(id), SDL_GetError());
                return;
            }
            int slot = SDL_GetGamepadPlayerIndex(gamepad);
            if (slot < 0 || slot >= kMaxDevices || devices[static_cast<size_t>(slot)].gamepad)
            {
                slot = -1;
                for (int i = 0; i < kMaxDevices && slot < 0; ++i)
                    if (!devices[static_cast<size_t>(i)].gamepad)
                        slot = i;
            }
            if (slot < 0)
            {
                SDL_CloseGamepad(gamepad);
                return;
            }
            Device &device = devices[static_cast<size_t>(slot)];
            device = Device{};
            device.gamepad = gamepad;
            device.id = id;
            const char *name = SDL_GetGamepadName(gamepad);
            device.name = name ? name : "Controller";
            // Whatever it holds as it arrives does not count as a press (nor as a capture).
            for (size_t b = 0; b < kButtonNames.size(); ++b)
                device.held[b] = device.heldBlocked[b] = SDL_GetGamepadButton(gamepad, static_cast<SDL_GamepadButton>(b));
            std::fprintf(stderr, "[launcher] SDL-%d: %s\n", slot, device.name.c_str());
        }

        void remove(SDL_JoystickID id)
        {
            for (size_t i = 0; i < devices.size(); ++i)
                if (devices[i].gamepad && devices[i].id == id)
                {
                    std::fprintf(stderr, "[launcher] SDL-%zu disconnected: %s\n", i, devices[i].name.c_str());
                    SDL_CloseGamepad(devices[i].gamepad);
                    devices[i] = Device{};
                }
        }
#endif
    };

    PadInput::PadInput() : m_state(std::make_unique<State>())
    {
    }

    PadInput::~PadInput()
    {
        close();
    }

    bool PadInput::open()
    {
#if defined(REUNITE_HAS_SDL3)
        if (m_state->open)
            return true;
        // The runtime's hints (ps2_host_gamepads.cpp openSdl): SDL has no window of its own here (the window is
        // raylib's), so it reads the controllers whatever has the focus, and it leaves Ctrl+C to the console.
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        {
            std::fprintf(stderr, "[launcher] SDL could not start (%s): no controllers in the launcher\n", SDL_GetError());
            return false;
        }
        m_state->open = true;
        return true;
#else
        return false;
#endif
    }

    void PadInput::close()
    {
#if defined(REUNITE_HAS_SDL3)
        if (!m_state || !m_state->open)
            return;
        for (State::Device &device : m_state->devices)
            if (device.gamepad)
                SDL_CloseGamepad(device.gamepad);
        m_state->devices = {};
        m_state->open = false;
        m_state->capturing = false;
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        if (SDL_WasInit(SDL_INIT_GAMEPAD) != 0)
            std::fprintf(stderr, "[launcher] SDL's gamepads are still open elsewhere: the game may not see the controllers "
                                 "already connected\n");
#endif
    }

    bool PadInput::isOpen() const
    {
        return m_state->open;
    }

    std::vector<PadDevice> PadInput::devices() const
    {
        std::vector<PadDevice> list;
#if defined(REUNITE_HAS_SDL3)
        for (size_t i = 0; i < m_state->devices.size(); ++i)
            if (m_state->devices[i].gamepad)
                list.push_back({static_cast<int>(i), m_state->devices[i].name});
#endif
        return list;
    }

    void PadInput::beginCapture()
    {
        m_state->capturing = true;
        for (State::Device &device : m_state->devices)
        {
            device.heldBlocked = device.held;
            device.halfBlocked = device.halfHeld;
        }
    }

    void PadInput::cancelCapture()
    {
        m_state->capturing = false;
    }

    bool PadInput::capturing() const
    {
        return m_state->capturing;
    }

    PadFrame PadInput::poll()
    {
        PadFrame frame;
#if defined(REUNITE_HAS_SDL3)
        State &state = *m_state;
        if (!state.open)
            return frame;
        SDL_Event event;
        while (SDL_PollEvent(&event)) // also updates the controllers' state (SDL_UpdateGamepads)
        {
            if (event.type == SDL_EVENT_GAMEPAD_ADDED)
                state.add(event.gdevice.which);
            else if (event.type == SDL_EVENT_GAMEPAD_REMOVED)
                state.remove(event.gdevice.which);
        }

        std::array<bool, DirectionCount> direction{};
        bool confirm = false, back = false, restore = false;
        for (size_t slot = 0; slot < state.devices.size(); ++slot)
        {
            State::Device &device = state.devices[slot];
            if (!device.gamepad)
                continue;
            const std::string prefix = "SDL-" + std::to_string(slot) + "/";
            for (size_t b = 0; b < kButtonNames.size(); ++b)
            {
                const bool down = SDL_GetGamepadButton(device.gamepad, static_cast<SDL_GamepadButton>(b));
                const bool pressed = down && !device.held[b];
                device.held[b] = down;
                if (!down)
                    device.heldBlocked[b] = false;
                if (!pressed || b == Guide)
                    continue;
                frame.active = true;
                if (state.capturing && frame.captured.empty() && !device.heldBlocked[b])
                    frame.captured = prefix + kButtonNames[b];
                confirm = confirm || b == South || b == Start;
                back = back || b == East || b == North;
                restore = restore || b == West;
            }
            direction[Up] = direction[Up] || device.held[DPadUp];
            direction[Down] = direction[Down] || device.held[DPadDown];
            direction[Left] = direction[Left] || device.held[DPadLeft];
            direction[Right] = direction[Right] || device.held[DPadRight];

            for (size_t a = 0; a < kAxisNames.size(); ++a)
            {
                const bool trigger = a == LeftTrigger || a == RightTrigger;
                // Sticks -1..1, triggers 0..1 (SDL gives a trigger 0..32767).
                const float value = std::clamp(static_cast<float>(SDL_GetGamepadAxis(device.gamepad, static_cast<SDL_GamepadAxis>(a))) / 32767.0f,
                                               trigger ? 0.0f : -1.0f, 1.0f);
                for (int positive = trigger ? 1 : 0; positive <= 1; ++positive)
                {
                    const size_t half = a * 2u + static_cast<size_t>(positive);
                    const float along = positive ? value : -value;
                    const bool was = device.halfHeld[half];
                    const bool held = was ? along >= kRelease : along >= kPress;
                    device.halfHeld[half] = held;
                    if (along < kRest)
                        device.halfBlocked[half] = false;
                    if (!held || was)
                        continue;
                    frame.active = true;
                    if (state.capturing && frame.captured.empty() && !device.halfBlocked[half])
                        frame.captured = prefix + (positive ? "+" : "-") + kAxisNames[a];
                }
            }
            direction[Up] = direction[Up] || device.halfHeld[LeftY * 2u];
            direction[Down] = direction[Down] || device.halfHeld[LeftY * 2u + 1u];
            direction[Left] = direction[Left] || device.halfHeld[LeftX * 2u];
            direction[Right] = direction[Right] || device.halfHeld[LeftX * 2u + 1u];
        }

        const auto now = Clock::now();
        std::array<bool, DirectionCount> fired{};
        for (size_t d = 0; d < DirectionCount; ++d)
        {
            if (direction[d] && !state.directionHeld[d])
            {
                fired[d] = true;
                state.nextRepeat[d] = now + kRepeatDelay;
            }
            else if (direction[d] && now >= state.nextRepeat[d])
            {
                fired[d] = true;
                state.nextRepeat[d] = now + kRepeatInterval;
            }
            state.directionHeld[d] = direction[d];
        }
        if (state.capturing)
        {
            // While capturing, presses are the binding, not navigation.
            if (!frame.captured.empty())
                state.capturing = false;
            return frame;
        }
        frame.up = fired[Up];
        frame.down = fired[Down];
        frame.left = fired[Left];
        frame.right = fired[Right];
        frame.confirm = confirm;
        frame.back = back;
        frame.restore = restore;
#endif
        return frame;
    }
}
