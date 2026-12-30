// Added by ReUnite (2026-11-05): which device each player last used on purpose and what kind of controller it is, and
// the inputs a pad button is bound to, for a port's button prompts. Its own header so
// that changing it does not rebuild the generated code.
// Modified by ReUnite (2026-12-10): the inputs a stick direction is bound to (boundStickInputs).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ps2x::input
{
    enum class Device : uint8_t
    {
        None,          // no deliberate input yet
        KeyboardMouse, // a key the player's bindings in effect name, a mouse button press or a whole wheel step
        Controller     // a button, or a stick or trigger past half way, of a controller the player's bindings name
    };

    // The kind of controller, grouped by its button labels (SDL_GetGamepadType): Xbox 360/One/Series → Xbox (A B X Y,
    // LB RB LT RT), PS3/PS4/PS5 → PlayStation, Switch Pro and Joy-Cons → Nintendo (B A Y X by position), GameCube →
    // GameCube (A X B Y by position); a standard or unrecognised pad, or GLFW's gamepads (no type), → Unknown.
    enum class ControllerType : uint8_t
    {
        Unknown,
        PlayStation,
        Xbox,
        Nintendo,
        GameCube
    };

    // Which bindings boundInputs returns.
    enum class Inputs : uint8_t
    {
        KeyboardMouse, // keys, mouse buttons, the wheel
        Controller     // SDL-<n> buttons and axes
    };

    struct DeviceUse
    {
        Device device = Device::None;
        uint64_t sequence = 0u; // the player's deliberate inputs so far (any device): changes with each one
    };

    // The device of the player's (0-based) last deliberate input, from the window thread's input samples; any thread,
    // any number of callers (unlike ps2x::pointer::poll). Mouse motion never counts, so the cursor drifting does not
    // change it. Mouse buttons and the wheel count for the players whose bindings name a mouse button or the wheel
    // (player 1 when none does), also while the mouse camera holds the mouse; a controller counts for the players whose
    // bindings name it, so another player's controller does not change player 1's. Nothing counts while the in-game
    // menu (F2) or the F1 debugger has the input.
    [[nodiscard]] DeviceUse lastDevice(uint32_t player);

    // A controller the player's bindings name is connected (as of the window thread's last input sample).
    [[nodiscard]] bool controllerConnected(uint32_t player);

    // The kind of the controller whose deliberate input (as lastDevice counts it) was the player's last controller
    // input while it is connected; before there is one or once it has gone, of the connected controller with the lowest
    // SDL-<n> the player's bindings name; Unknown when neither. Window thread's input samples; any thread.
    [[nodiscard]] ControllerType controllerType(uint32_t player);

    // The bindings of one PS2 pad button (libpad's bit: ps2x::iop::PadButton, Cross 0x4000, ...) for a player with these
    // binding layers on (bits from ps2_host_input::inputLayerBit; runtime/ps2_input_options.h), in the order a prompt
    // should prefer them: the bindings of the active layers, the last one in the file first, then the player's [Pad<n>]
    // bindings no active layer took over; each in file order. One entry per binding, its elements in PCSX2's syntax
    // ("Keyboard/Return", "Pointer-0/LeftButton", "Pointer-0/WheelY+", "SDL-0/FaceSouth", "SDL-0/+LeftTrigger"; more
    // than one for an "a & b" chord). `which`: the keyboard and mouse bindings (a chord with a controller element is left
    // out) or the controller ones (a chord with a keyboard or mouse element is left out). From the configured bindings
    // (controls.ini or the defaults); any thread.
    [[nodiscard]] std::vector<std::vector<std::string>> boundInputs(uint32_t player, uint16_t padButton, uint32_t layers,
                                                                    Inputs which = Inputs::KeyboardMouse);

    // A direction of one of the PS2 pad's sticks, as controls.ini names them (LUp, LRight, LDown, LLeft, RUp, RRight,
    // RDown, RLeft).
    enum class StickDirection : uint8_t
    {
        LeftUp,
        LeftRight,
        LeftDown,
        LeftLeft,
        RightUp,
        RightRight,
        RightDown,
        RightLeft
    };

    // The bindings of a stick direction, as boundInputs gives a button's (a key bound to LUp, an SDL axis half).
    [[nodiscard]] std::vector<std::vector<std::string>> boundStickInputs(uint32_t player, StickDirection direction, uint32_t layers,
                                                                         Inputs which = Inputs::KeyboardMouse);

    // Tests without the controllers at hand: PS2X_SDL_VIRTUAL_PADS=<type>[,<type>...] (xbox, playstation, nintendo,
    // gamecube) attaches SDL virtual gamepads with a real controller's USB vendor/product id when SDL opens, so SDL
    // reports their type as for that controller; they take SDL-<n> slots like any controller. This presses (down) or
    // releases one's button (SDL_GamepadButton names: south, east, west, north, back, guide, start, leftstick,
    // rightstick, leftshoulder, rightshoulder, dpadup, dpaddown, dpadleft, dpadright) or moves an axis (lefttrigger,
    // righttrigger, leftx, lefty, rightx, righty: down = full, up = rest). False when slot <n> is not a virtual pad or
    // the name is unknown. Any thread (the window thread's next sample sees it).
    bool setVirtualPadInput(int slot, std::string_view input, bool down);
}
