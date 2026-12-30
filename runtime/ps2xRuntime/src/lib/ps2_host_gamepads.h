// Modified by ReUnite (2026-11-05): each controller's kind (SDL_GetGamepadType) and SDL virtual gamepads for tests (PS2X_SDL_VIRTUAL_PADS, ps2x::input::setVirtualPadInput).
#pragma once

#include "runtime/ps2_input_device.h"

#include <string>
#include <vector>

// Host gamepads behind the "SDL-<n>/<element>" bindings of controls.ini (PCSX2's syntax). With SDL3 (the default)
// the numbers follow PCSX2: an Xbox controller keeps its XInput number, the others take the lowest free one, and the
// motors work. PS2X_SDL_INPUT=0 (controls.ini [InputSources] SDL = false) reads GLFW's gamepads instead (the raylib
// input of older versions: GLFW joystick n is SDL-<n>, no vibration). Everything here runs on the window thread
// (ps2x::input::setVirtualPadInput, defined here, is the exception: any thread).
namespace ps2_host_gamepads
{
    constexpr int kMaxDevices = 16;

    // SDL3's SDL_GamepadButton / SDL_GamepadAxis numbering.
    enum Button
    {
        South,
        East,
        West,
        North,
        Back,
        Guide,
        Start,
        LeftStick,
        RightStick,
        LeftShoulder,
        RightShoulder,
        DPadUp,
        DPadDown,
        DPadLeft,
        DPadRight,
        Misc1,
        RightPaddle1,
        LeftPaddle1,
        RightPaddle2,
        LeftPaddle2,
        Touchpad,
        ButtonCount
    };

    enum Axis
    {
        LeftX,
        LeftY,
        RightX,
        RightY,
        LeftTrigger,
        RightTrigger,
        AxisCount
    };

    // Opens SDL on the first call, then handles controllers being plugged in and out.
    void update();
    [[nodiscard]] bool connected(int device);
    [[nodiscard]] bool button(int device, Button button);
    // Sticks -1..1 (down and right positive), triggers 0..1.
    [[nodiscard]] float axis(int device, Axis axis);
    // The connected controller's kind, from SDL_GetGamepadType when it was added; Unknown when nothing is
    // connected there and for GLFW's gamepads.
    [[nodiscard]] ps2x::input::ControllerType controllerType(int device);
    // 0..1 each (large = low frequency motor); sent when it changes and refreshed while it runs.
    void setRumble(int device, float large, float small);

    struct DeviceInfo
    {
        int device = -1;
        std::string name;
    };
    [[nodiscard]] std::vector<DeviceInfo> devices();
}
