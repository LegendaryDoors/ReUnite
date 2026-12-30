// ReUnite (2026-11-05): ps2x::input::boundInputs on the default keyboard and mouse bindings and their layers
// (runtime/ps2_input_device.h), and on the default controller bindings. Run without
// PS2X_PAD1* variables in the environment: player 1 then has the runtime's defaults (ps2_host_input.cpp
// defaultPadSettings / defaultPadLayers).
#include "ps2_runtime.h" // first, as in main.cpp
#include "MiniTest.h"
#include "runtime/ps2_input_device.h"
#include "runtime/ps2_input_options.h"

#include <cstdlib>
#include <string>
#include <vector>

namespace
{
    using Inputs = std::vector<std::vector<std::string>>;

    constexpr uint16_t kCross = 0x4000u;
    constexpr uint16_t kCircle = 0x2000u;
    constexpr uint16_t kTriangle = 0x1000u;
    constexpr uint16_t kStart = 0x0008u;
    constexpr uint16_t kL2 = 0x0100u;
    constexpr uint16_t kR2 = 0x0200u;

    constexpr ps2x::input::Inputs kKeyboardMouse = ps2x::input::Inputs::KeyboardMouse;
    constexpr ps2x::input::Inputs kController = ps2x::input::Inputs::Controller;

    Inputs single(std::initializer_list<const char *> names)
    {
        Inputs inputs;
        for (const char *name : names)
            inputs.push_back({name});
        return inputs;
    }

    std::string describe(const Inputs &inputs)
    {
        std::string text;
        for (const auto &chord : inputs)
        {
            text += text.empty() ? "" : ", ";
            for (size_t i = 0; i < chord.size(); ++i)
                text += (i ? " & " : "") + chord[i];
        }
        return "[" + text + "]";
    }

    void expect(TestCase &t, uint16_t button, uint32_t layers, const Inputs &want, const char *what,
                ps2x::input::Inputs which = kKeyboardMouse)
    {
        const Inputs got = ps2x::input::boundInputs(0u, button, layers, which);
        t.IsTrue(got == want, std::string(what) + ": got " + describe(got) + ", want " + describe(want));
    }

    bool isControllerElement(const std::string &element)
    {
        return element.rfind("SDL-", 0) == 0;
    }

    // Every pad button's bindings of one kind for player 1 with these layers: each element is (or is not) a controller's.
    void expectOnly(TestCase &t, uint32_t layers, ps2x::input::Inputs which, const char *what)
    {
        const bool controller = which == kController;
        for (int bit = 0; bit < 16; ++bit)
        {
            const uint16_t button = static_cast<uint16_t>(1u << bit);
            const Inputs got = ps2x::input::boundInputs(0u, button, layers, which);
            for (const auto &chord : got)
                for (const std::string &element : chord)
                    t.IsTrue(isControllerElement(element) == controller,
                             std::string(what) + ": button bit " + std::to_string(bit) + " has " + describe(got));
        }
    }
}

void register_ps2_input_bindings_tests()
{
    MiniTest::Case("PS2InputBindings", [](TestCase &tc)
    {
        tc.Run("the environment has no player 1 bindings (the defaults are tested)", [](TestCase &t)
        {
            t.IsTrue(std::getenv("PS2X_PAD1") == nullptr && std::getenv("PS2X_PAD1_LAYERS") == nullptr,
                     "PS2X_PAD1 / PS2X_PAD1_LAYERS are set: unset them to run these tests");
        });

        tc.Run("gameplay: [Pad1] in file order, controller bindings left out", [](TestCase &t)
        {
            expect(t, kCross, 0u, single({"Pointer-0/LeftButton", "Keyboard/J"}), "Cross");
            expect(t, kCircle, 0u, single({"Keyboard/Space"}), "Circle");
            expect(t, kL2, 0u, single({"Pointer-0/WheelY+", "Pointer-0/Button4", "Keyboard/Z"}), "L2");
            expect(t, kStart, 0u, single({"Keyboard/Escape", "Keyboard/Return", "Keyboard/Tab"}), "Start");
        });

        tc.Run("menus: the layer's bindings first, then what it leaves of [Pad1]", [](TestCase &t)
        {
            const uint32_t menus = ps2_host_input::inputLayerBit("Menus");
            expect(t, kCross, menus,
                   single({"Keyboard/Return", "Keyboard/Keypad+Enter", "Keyboard/Space", "Pointer-0/LeftButton", "Keyboard/J"}),
                   "Cross");
            expect(t, kTriangle, menus, single({"Keyboard/Escape", "Pointer-0/RightButton", "Keyboard/Backspace"}), "Triangle");
            expect(t, kStart, menus, single({"Keyboard/Tab"}), "Start (in menus Escape is Triangle and Return is Cross)");
        });

        tc.Run("upgrade page: the last layer first; keys it takes over leave the earlier ones", [](TestCase &t)
        {
            const uint32_t layers = ps2_host_input::inputLayerBit("Menus") | ps2_host_input::inputLayerBit("Upgrade");
            expect(t, kCross, layers, single({"Keyboard/Space", "Pointer-0/LeftButton", "Keyboard/J"}), "Cross");
            expect(t, kStart, layers, single({"Keyboard/Return", "Keyboard/Keypad+Enter", "Keyboard/Tab"}), "Start");
        });

        tc.Run("title: Return, Space and the left button are Start", [](TestCase &t)
        {
            const uint32_t layers = ps2_host_input::inputLayerBit("Menus") | ps2_host_input::inputLayerBit("Title");
            expect(t, kCross, layers, single({"Keyboard/J"}), "Cross");
            expect(t, kStart, layers,
                   single({"Keyboard/Return", "Keyboard/Keypad+Enter", "Keyboard/Space", "Pointer-0/LeftButton", "Keyboard/Tab"}),
                   "Start");
        });

        tc.Run("no input yet: no device; other players and buttons have nothing", [](TestCase &t)
        {
            t.IsTrue(ps2x::input::lastDevice(0u).device == ps2x::input::Device::None, "player 1 has a device before any input");
            t.IsTrue(ps2x::input::lastDevice(99u).sequence == 0u, "an out-of-range player has a sequence");
            t.IsTrue(ps2x::input::boundInputs(1u, kCross, 0u).empty(), "player 2 has keyboard bindings by default");
            t.IsTrue(ps2x::input::boundInputs(0u, 0x0003u, 0u).empty(), "a value that is no pad button has bindings");
        });

        tc.Run("controller bindings: [Pad1]'s SDL-0 elements, also under the menu layers", [](TestCase &t)
        {
            expect(t, kCross, 0u, single({"SDL-0/FaceSouth"}), "Cross", kController);
            expect(t, kR2, 0u, single({"SDL-0/+RightTrigger"}), "R2", kController);
            const Inputs start = ps2x::input::boundInputs(0u, kStart, 0u, kController);
            bool hasStart = false;
            for (const auto &chord : start)
                hasStart = hasStart || chord == std::vector<std::string>{"SDL-0/Start"};
            t.IsTrue(hasStart, "Start: got " + describe(start) + ", want SDL-0/Start among them");
            const uint32_t menus = ps2_host_input::inputLayerBit("Menus");
            expect(t, kCross, menus, single({"SDL-0/FaceSouth"}), "Cross in menus (the layer binds keys only)", kController);
        });

        tc.Run("each kind leaves the other out", [](TestCase &t)
        {
            const uint32_t all = ps2_host_input::inputLayerBit("Menus") | ps2_host_input::inputLayerBit("Title") |
                                 ps2_host_input::inputLayerBit("Upgrade");
            for (const uint32_t layers : {0u, all})
            {
                expectOnly(t, layers, kKeyboardMouse, "keyboard and mouse");
                expectOnly(t, layers, kController, "controller");
            }
        });

        tc.Run("controller kind and virtual pads before SDL runs", [](TestCase &t)
        {
            t.IsTrue(ps2x::input::controllerType(0u) == ps2x::input::ControllerType::Unknown,
                     "player 1 has a controller kind with nothing sampled");
            t.IsTrue(ps2x::input::controllerType(99u) == ps2x::input::ControllerType::Unknown,
                     "an out-of-range player has a controller kind");
            t.IsTrue(!ps2x::input::setVirtualPadInput(0, "south", true), "slot 0 took a virtual press with no virtual pad");
            t.IsTrue(!ps2x::input::setVirtualPadInput(-1, "south", true), "slot -1 took a virtual press");
            t.IsTrue(!ps2x::input::setVirtualPadInput(99, "south", false), "slot 99 took a virtual release");
        });
    });
}
