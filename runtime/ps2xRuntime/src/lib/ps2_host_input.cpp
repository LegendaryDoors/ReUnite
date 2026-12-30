// Modified by ReUnite (2026-10-24): pad FIFO '!' commands other than save/load go to the port's handler (runtime/ps2_pad_fifo.h); a FIFO line with only a stick direction is applied (same row).
// Modified by ReUnite (2026-10-30): binding layers ([Pad<n>:<Layer>] sections, switched on by the port), PCSX2's Pointer-0/Button<n> and WheelX/WheelY bindings, and keyboard + mouse defaults for player 1 built from the game's own controls.
// Modified by ReUnite (2026-10-30): the mouse as a pointer over the picture for the port (runtime/ps2_pointer.h: cursor on the picture, presses, wheel, key and controller use, cursor hiding, suppressed mouse bindings, pad presses).
// Modified by ReUnite (2026-11-05): each player's last deliberate device, connected controllers and the keyboard/mouse bindings of a pad button (runtime/ps2_input_device.h).
// Modified by ReUnite (2026-11-05): the kind of controller each player uses and a pad button's controller bindings (runtime/ps2_input_device.h).
// Modified by ReUnite (2026-11-13): the port's hidden cursor is also held in the window.
// Modified by ReUnite (2026-11-25): the keyboard and mouse defaults and their layers come from the port (setDefaultHostBindings).
// Modified by ReUnite (2026-12-10): a stick direction's bindings for the port's button prompts (boundStickInputs).
// Modified by ReUnite (2026-12-11): the port's analog hold of a player's right stick (ps2x::pointer::holdRightStick).
// Modified by ReUnite (2026-12-26): typed text, held keys and F10 for the port (runtime/ps2_keyboard.h).
#include "ps2_host_input.h"
#include "runtime/ps2_input_device.h"
#include "runtime/ps2_input_options.h"
#include "runtime/ps2_keyboard.h"
#include "runtime/ps2_pad_fifo.h"
#include "runtime/ps2_pointer.h"
#include "runtime/ps2_save_state.h"
#include "runtime/gs/gs_pcsx2_backend.h"
#include "ps2_host_backend.h"
#include "ps2_host_gamepads.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ps2_host_input
{
    namespace
    {
        using ps2x::iop::PadInputState;
        using ps2x::iop::PadPressure;
        namespace PadButton = ps2x::iop::PadButton;

        // Controller bindings in PCSX2's syntax (controls.ini [Pad1]-[Pad8], the [PadN] sections of PCSX2.ini): each
        // PS2 button or stick direction lists "<source>/<element>" bindings, any of which presses it; "a & b" needs
        // both. urban.exe turns the file into PS2X_PAD<n>=1 plus PS2X_PAD<n>_<KEY>=<binding>;<binding>... variables.
        enum class Source
        {
            Keyboard,
            Pointer,
            PointerWheel,
            PadButton,
            PadAxis
        };

        struct Element
        {
            Source source = Source::Keyboard;
            int device = 0;
            int code = 0;
            float sign = 1.0f; // PadAxis, PointerWheel: +1 = the positive half (wheel up / right), -1 = the negative half

            bool operator==(const Element &other) const
            {
                return source == other.source && device == other.device && code == other.code && sign == other.sign;
            }
        };

        using Chord = std::vector<Element>;    // all held ("&")
        using Bindings = std::vector<Chord>;   // any of them

        // Keyboard codes for "Shift"/"Control"/"Alt" (either side, as PCSX2 names them on Windows).
        constexpr int kAnyShift = -1;
        constexpr int kAnyControl = -2;
        constexpr int kAnyAlt = -3;

        // PCSX2's key names (any case when parsed). For a key with two names the first one is the name boundInputs
        // gives: Keypad+Enter before PCSX2's older "Enter".
        constexpr std::array<std::pair<std::string_view, int>, 43> kKeyNames{{
            {"Escape", KEY_ESCAPE}, {"Tab", KEY_TAB}, {"Backspace", KEY_BACKSPACE}, {"Return", KEY_ENTER},
            {"Keypad+Enter", KEY_KP_ENTER}, {"Insert", KEY_INSERT}, {"Delete", KEY_DELETE}, {"Pause", KEY_PAUSE},
            {"Home", KEY_HOME}, {"End", KEY_END}, {"Left", KEY_LEFT}, {"Up", KEY_UP}, {"Right", KEY_RIGHT},
            {"Down", KEY_DOWN}, {"PageUp", KEY_PAGE_UP}, {"PageDown", KEY_PAGE_DOWN}, {"Shift", kAnyShift},
            {"Control", kAnyControl}, {"Alt", kAnyAlt}, {"CapsLock", KEY_CAPS_LOCK}, {"Space", KEY_SPACE},
            {"Comma", KEY_COMMA}, {"Minus", KEY_MINUS}, {"Period", KEY_PERIOD}, {"Slash", KEY_SLASH},
            {"Semicolon", KEY_SEMICOLON}, {"Equal", KEY_EQUAL}, {"BracketLeft", KEY_LEFT_BRACKET},
            {"Backslash", KEY_BACKSLASH}, {"BracketRight", KEY_RIGHT_BRACKET}, {"Apostrophe", KEY_APOSTROPHE},
            {"QuoteLeft", KEY_GRAVE}, {"LeftShift", KEY_LEFT_SHIFT}, {"RightShift", KEY_RIGHT_SHIFT},
            {"LeftControl", KEY_LEFT_CONTROL}, {"RightControl", KEY_RIGHT_CONTROL}, {"LeftAlt", KEY_LEFT_ALT},
            {"RightAlt", KEY_RIGHT_ALT}, {"NumLock", KEY_NUM_LOCK}, {"ScrollLock", KEY_SCROLL_LOCK},
            {"Print", KEY_PRINT_SCREEN}, {"Menu", KEY_KB_MENU}, {"Enter", KEY_KP_ENTER},
        }};

        // SDL element names as PCSX2 writes them (SDLInputSource), in SDL's button order.
        constexpr std::array<std::string_view, ps2_host_gamepads::ButtonCount> kSdlButtonNames{
            "FaceSouth", "FaceEast", "FaceWest", "FaceNorth", "Back", "Guide", "Start", "LeftStick", "RightStick",
            "LeftShoulder", "RightShoulder", "DPadUp", "DPadDown", "DPadLeft", "DPadRight", "Misc1", "Paddle1",
            "Paddle2", "Paddle3", "Paddle4", "Touchpad"};
        constexpr std::array<std::string_view, ps2_host_gamepads::AxisCount> kSdlAxisNames{
            "LeftX", "LeftY", "RightX", "RightY", "LeftTrigger", "RightTrigger"};

        std::string lowerName(std::string_view text)
        {
            std::string name(text);
            for (char &ch : name)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return name;
        }

        std::string_view trimView(std::string_view text)
        {
            while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
                text.remove_prefix(1u);
            while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
                text.remove_suffix(1u);
            return text;
        }

        std::optional<int> keyCode(std::string_view name)
        {
            const std::string key = lowerName(name);
            if (key.size() == 1u && key[0] >= 'a' && key[0] <= 'z')
                return KEY_A + (key[0] - 'a');
            if (key.size() == 1u && key[0] >= '0' && key[0] <= '9')
                return KEY_ZERO + (key[0] - '0');
            if (key.size() >= 2u && key[0] == 'f' && std::isdigit(static_cast<unsigned char>(key[1])))
            {
                const int number = std::atoi(key.c_str() + 1);
                if (number >= 1 && number <= 12)
                    return KEY_F1 + number - 1;
            }
            if (key.size() == 8u && key.rfind("keypad+", 0) == 0 && key[7] >= '0' && key[7] <= '9')
                return KEY_KP_0 + (key[7] - '0');
            for (const auto &[entry, code] : kKeyNames)
                if (key == lowerName(entry))
                    return code;
            return std::nullopt;
        }

        // A key's PCSX2 name (keyCode's inverse).
        std::string keyName(int code)
        {
            if (code >= KEY_A && code <= KEY_Z)
                return std::string(1, static_cast<char>('A' + (code - KEY_A)));
            if (code >= KEY_ZERO && code <= KEY_NINE)
                return std::string(1, static_cast<char>('0' + (code - KEY_ZERO)));
            if (code >= KEY_F1 && code <= KEY_F12)
                return "F" + std::to_string(code - KEY_F1 + 1);
            if (code >= KEY_KP_0 && code <= KEY_KP_9)
                return "Keypad+" + std::to_string(code - KEY_KP_0);
            for (const auto &[name, keyCode] : kKeyNames)
                if (keyCode == code)
                    return std::string(name);
            return "Key" + std::to_string(code);
        }

        // Mouse buttons by PCSX2's names: LeftButton, RightButton, MiddleButton, or Button<n> (n = 1-8, PCSX2's
        // InputManager: button n-1; 4 and 5 are the side buttons, raylib's MOUSE_BUTTON_SIDE / MOUSE_BUTTON_EXTRA).
        constexpr int kMouseButtons = 8;

        // The wheel as PCSX2 binds it: WheelY+ (up), WheelY-, WheelX+ (right), WheelX-. PCSX2 presses the bound button
        // for one input update per wheel step (InputManager::GenerateRelativeMouseEvents); here each step holds it for
        // a few vblanks, then releases it as long, so the game's pad read sees every step once (wheelValue).
        std::optional<Element> parseWheel(std::string_view name)
        {
            const std::string lower = lowerName(name);
            if (lower.size() != 7u || lower.rfind("wheel", 0) != 0 || (lower[5] != 'x' && lower[5] != 'y') ||
                (lower[6] != '+' && lower[6] != '-'))
                return std::nullopt;
            Element element;
            element.source = Source::PointerWheel;
            element.code = lower[5] == 'x' ? 0 : 1;
            element.sign = lower[6] == '+' ? 1.0f : -1.0f;
            return element;
        }

        // "Keyboard/W", "Pointer-0/LeftButton", "Pointer-0/Button4", "Pointer-0/WheelY+", "SDL-0/FaceSouth",
        // "SDL-0/+LeftTrigger", "SDL-1/-LeftY".
        std::optional<Element> parseElement(std::string_view text)
        {
            text = trimView(text);
            const size_t slash = text.find('/');
            if (slash == std::string_view::npos)
                return std::nullopt;
            const std::string source = lowerName(text.substr(0, slash));
            std::string_view name = text.substr(slash + 1u);
            Element element;
            if (source == "keyboard")
            {
                const auto code = keyCode(name);
                if (!code)
                    return std::nullopt;
                element.source = Source::Keyboard;
                element.code = *code;
                return element;
            }
            if (source.rfind("pointer", 0) == 0)
            {
                if (const auto wheel = parseWheel(name))
                    return wheel;
                const std::string button = lowerName(name);
                element.source = Source::Pointer;
                if (button == "leftbutton")
                    element.code = MOUSE_BUTTON_LEFT;
                else if (button == "rightbutton")
                    element.code = MOUSE_BUTTON_RIGHT;
                else if (button == "middlebutton")
                    element.code = MOUSE_BUTTON_MIDDLE;
                else if (button.size() == 7u && button.rfind("button", 0) == 0 && button[6] >= '1' &&
                         button[6] < static_cast<char>('1' + kMouseButtons))
                    element.code = button[6] - '1';
                else
                    return std::nullopt;
                return element;
            }
            if (source.rfind("sdl-", 0) != 0)
                return std::nullopt;
            element.device = std::atoi(source.c_str() + 4);
            if (element.device < 0 || element.device >= ps2_host_gamepads::kMaxDevices)
                return std::nullopt;
            if (!name.empty() && (name[0] == '+' || name[0] == '-'))
            {
                element.source = Source::PadAxis;
                element.sign = name[0] == '-' ? -1.0f : 1.0f;
                name.remove_prefix(1u);
                for (size_t i = 0; i < kSdlAxisNames.size(); ++i)
                {
                    if (lowerName(name) == lowerName(kSdlAxisNames[i]))
                    {
                        element.code = static_cast<int>(i);
                        return element;
                    }
                }
                return std::nullopt;
            }
            element.source = Source::PadButton;
            for (size_t i = 0; i < kSdlButtonNames.size(); ++i)
            {
                if (lowerName(name) == lowerName(kSdlButtonNames[i]))
                {
                    element.code = static_cast<int>(i);
                    return element;
                }
            }
            return std::nullopt;
        }

        // An element in PCSX2's syntax (parseElement's inverse).
        std::string elementName(const Element &element)
        {
            switch (element.source)
            {
            case Source::Keyboard:
                return "Keyboard/" + keyName(element.code);
            case Source::Pointer:
                if (element.code == MOUSE_BUTTON_LEFT)
                    return "Pointer-0/LeftButton";
                if (element.code == MOUSE_BUTTON_RIGHT)
                    return "Pointer-0/RightButton";
                if (element.code == MOUSE_BUTTON_MIDDLE)
                    return "Pointer-0/MiddleButton";
                return "Pointer-0/Button" + std::to_string(element.code + 1);
            case Source::PointerWheel:
                return std::string("Pointer-0/Wheel") + (element.code == 0 ? "X" : "Y") + (element.sign > 0.0f ? "+" : "-");
            case Source::PadButton:
                return "SDL-" + std::to_string(element.device) + "/" + std::string(kSdlButtonNames[static_cast<size_t>(element.code)]);
            case Source::PadAxis:
                return "SDL-" + std::to_string(element.device) + "/" + (element.sign < 0.0f ? "-" : "+") +
                       std::string(kSdlAxisNames[static_cast<size_t>(element.code)]);
            }
            return {};
        }

        std::vector<std::string_view> splitList(std::string_view text, char separator)
        {
            std::vector<std::string_view> parts;
            size_t begin = 0u;
            while (begin <= text.size())
            {
                const size_t end = std::min(text.find(separator, begin), text.size());
                if (const std::string_view part = trimView(text.substr(begin, end - begin)); !part.empty())
                    parts.push_back(part);
                begin = end + 1u;
            }
            return parts;
        }

        // PCSX2's [PadN] keys for the 16 digital buttons and the 8 stick directions.
        constexpr std::array<std::pair<std::string_view, uint16_t>, 16> kPadButtonKeys{{
            {"Up", PadButton::Up}, {"Right", PadButton::Right}, {"Down", PadButton::Down}, {"Left", PadButton::Left},
            {"Triangle", PadButton::Triangle}, {"Circle", PadButton::Circle}, {"Cross", PadButton::Cross},
            {"Square", PadButton::Square}, {"Select", PadButton::Select}, {"Start", PadButton::Start},
            {"L1", PadButton::L1}, {"L2", PadButton::L2}, {"R1", PadButton::R1}, {"R2", PadButton::R2},
            {"L3", PadButton::L3}, {"R3", PadButton::R3},
        }};
        enum StickHalf
        {
            LUp,
            LRight,
            LDown,
            LLeft,
            RUp,
            RRight,
            RDown,
            RLeft,
            StickHalfCount
        };
        constexpr std::array<std::string_view, StickHalfCount> kStickKeys{"LUp", "LRight", "LDown", "LLeft",
                                                                          "RUp", "RRight", "RDown", "RLeft"};

        // A binding layer ([Pad<n>:<Layer>] in controls.ini, a ReUnite addition PCSX2 does not have): while the port
        // switches it on (setActiveInputLayers), the keys, buttons and directions it names stop doing what [Pad<n>]
        // (and the active layers before it in the file) says and do what the layer says; everything else keeps its
        // binding.
        struct PadLayer
        {
            uint32_t bit = 0u;
            std::array<Bindings, kPadButtonKeys.size()> buttons;
            std::array<Bindings, StickHalfCount> sticks;
            std::vector<Element> owned; // every element the layer binds
        };

        struct PadConfig
        {
            std::array<Bindings, kPadButtonKeys.size()> buttons;
            std::array<Bindings, StickHalfCount> sticks;
            std::vector<PadLayer> layers;
            std::vector<int> largeMotor; // devices that play each motor
            std::vector<int> smallMotor;
            bool enabled = true;         // Type = None: no controller on this port/slot
            float deadzone = 0.0f;
            float axisScale = 1.33f;
            float buttonDeadzone = 0.0f;
            float largeMotorScale = 1.0f;
            float smallMotorScale = 1.0f;
            uint32_t invertL = 0u; // 1 = X, 2 = Y
            uint32_t invertR = 0u;
        };

        // One button's or stick direction's bindings, separated by ';' ("a & b" = both held).
        Bindings parseBindings(uint32_t pad, std::string_view key, std::string_view value)
        {
            Bindings list;
            for (std::string_view entry : splitList(value, ';'))
            {
                Chord chord;
                for (std::string_view part : splitList(entry, '&'))
                {
                    if (const auto element = parseElement(part))
                        chord.push_back(*element);
                    else
                    {
                        std::cerr << "[input] Pad" << pad + 1u << " " << key << ": unknown binding '" << part << "'" << std::endl;
                        chord.clear();
                        break;
                    }
                }
                if (!chord.empty())
                    list.push_back(std::move(chord));
            }
            return list;
        }

        // A button or stick direction key: its bindings into `buttons` / `sticks`. False for any other key.
        bool applyBindingSetting(std::array<Bindings, kPadButtonKeys.size()> &buttons, std::array<Bindings, StickHalfCount> &sticks,
                                 uint32_t pad, std::string_view key, std::string_view value)
        {
            const std::string name = lowerName(key);
            for (size_t i = 0; i < kPadButtonKeys.size(); ++i)
                if (name == lowerName(kPadButtonKeys[i].first))
                    return buttons[i] = parseBindings(pad, key, value), true;
            for (size_t i = 0; i < kStickKeys.size(); ++i)
                if (name == lowerName(kStickKeys[i]))
                    return sticks[i] = parseBindings(pad, key, value), true;
            return false;
        }

        // Fills `config` from one [PadN] key (PCSX2's name, any case) and its bindings separated by ';'.
        void applyPadSetting(PadConfig &config, uint32_t pad, std::string_view key, std::string_view value)
        {
            const std::string name = lowerName(key);
            auto number = [&](float fallback)
            {
                char *end = nullptr;
                const std::string text(trimView(value));
                const float parsed = std::strtof(text.c_str(), &end);
                return end != text.c_str() && std::isfinite(parsed) ? parsed : fallback;
            };
            if (applyBindingSetting(config.buttons, config.sticks, pad, key, value))
                return;
            if (name == "largemotor" || name == "smallmotor")
            {
                std::vector<int> &devices = name == "largemotor" ? config.largeMotor : config.smallMotor;
                devices.clear();
                for (std::string_view entry : splitList(value, ';'))
                {
                    const std::string text = lowerName(entry);
                    if (text.rfind("sdl-", 0) == 0)
                        devices.push_back(std::atoi(text.c_str() + 4));
                }
            }
            else if (name == "type")
                config.enabled = lowerName(trimView(value)) != "none";
            else if (name == "deadzone")
                config.deadzone = std::clamp(number(0.0f), 0.0f, 0.95f);
            else if (name == "axisscale")
                config.axisScale = std::clamp(number(1.33f), 0.01f, 4.0f);
            else if (name == "buttondeadzone")
                config.buttonDeadzone = std::clamp(number(0.0f), 0.0f, 0.95f);
            else if (name == "largemotorscale")
                config.largeMotorScale = std::max(number(1.0f), 0.0f);
            else if (name == "smallmotorscale")
                config.smallMotorScale = std::max(number(1.0f), 0.0f);
            else if (name == "invertl")
                config.invertL = static_cast<uint32_t>(number(0.0f)) & 3u;
            else if (name == "invertr")
                config.invertR = static_cast<uint32_t>(number(0.0f)) & 3u;
            // Other PCSX2 keys (Analog, PressureModifier, ...) are accepted and ignored.
        }

        // Layer names (any case) -> one bit each, shared by the controls (loadPadConfig) and the port (inputLayerBit).
        std::mutex g_layerMutex;
        std::vector<std::string> g_layerNames;

        uint32_t layerBitFor(std::string_view name)
        {
            const std::string lower = lowerName(trimView(name));
            std::lock_guard<std::mutex> lock(g_layerMutex);
            for (size_t i = 0; i < g_layerNames.size(); ++i)
                if (g_layerNames[i] == lower)
                    return 1u << i;
            if (lower.empty() || g_layerNames.size() >= 32u)
                return 0u;
            g_layerNames.push_back(lower);
            return 1u << (g_layerNames.size() - 1u);
        }

        std::string layerNames(uint32_t mask)
        {
            std::lock_guard<std::mutex> lock(g_layerMutex);
            std::string names;
            for (size_t i = 0; i < g_layerNames.size(); ++i)
                if ((mask & (1u << i)) != 0u)
                    names += (names.empty() ? "" : "+") + g_layerNames[i];
            return names.empty() ? "none" : names;
        }

        std::string upperName(std::string_view text)
        {
            std::string name(text);
            for (char &ch : name)
                ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            return name;
        }

        // Defaults list a key once per binding: join them like the file's repeated lines, then apply each key once.
        template <typename Apply>
        void applyDefaults(const std::vector<std::pair<std::string, std::string>> &settings, Apply apply)
        {
            std::vector<std::string> done;
            for (const auto &[key, value] : settings)
            {
                if (std::find(done.begin(), done.end(), key) != done.end())
                    continue;
                done.push_back(key);
                std::string joined;
                for (const auto &[otherKey, otherValue] : settings)
                    if (otherKey == key)
                        joined += (joined.empty() ? "" : ";") + otherValue;
                apply(key, joined);
            }
        }

        // The layer owns every element it binds.
        void addLayer(PadConfig &config, PadLayer &&layer)
        {
            if (layer.bit == 0u)
                return;
            auto own = [&](const Bindings &bindings)
            {
                for (const Chord &chord : bindings)
                    for (const Element &element : chord)
                        if (std::find(layer.owned.begin(), layer.owned.end(), element) == layer.owned.end())
                            layer.owned.push_back(element);
            };
            for (const Bindings &bindings : layer.buttons)
                own(bindings);
            for (const Bindings &bindings : layer.sticks)
                own(bindings);
            config.layers.push_back(std::move(layer));
        }

        // [PadN] from the PS2X_PAD<n>_* variables when urban.exe found the section (PS2X_PAD<n>=1), else the defaults.
        // Its layers: PS2X_PAD<n>_LAYERS lists them ("menus,frontend", the [PadN:<Layer>] sections in file order) and
        // PS2X_PAD<n>_LAYER_<LAYER>_<KEY> holds their bindings; without either variable, the default layers.
        PadConfig loadPadConfig(uint32_t pad)
        {
            PadConfig config;
            const std::string prefix = "PS2X_PAD" + std::to_string(pad + 1u);
            const char *layerList = std::getenv((prefix + "_LAYERS").c_str());
            if (!std::getenv(prefix.c_str()))
            {
                applyDefaults(defaultPadSettings(pad), [&](const std::string &key, const std::string &value)
                              { applyPadSetting(config, pad, key, value); });
                if (!layerList)
                {
                    for (const PadLayerSettings &defaults : defaultPadLayers(pad))
                    {
                        PadLayer layer;
                        layer.bit = layerBitFor(defaults.name);
                        applyDefaults(defaults.settings, [&](const std::string &key, const std::string &value)
                                      { applyBindingSetting(layer.buttons, layer.sticks, pad, key, value); });
                        addLayer(config, std::move(layer));
                    }
                    return config;
                }
            }
            else
            {
                constexpr std::string_view kSettingKeys[] = {"Type", "Deadzone", "AxisScale", "ButtonDeadzone",
                                                             "LargeMotorScale", "SmallMotorScale", "InvertL", "InvertR",
                                                             "LargeMotor", "SmallMotor"};
                auto read = [&](std::string_view key)
                {
                    if (const char *value = std::getenv((prefix + "_" + upperName(key)).c_str()))
                        applyPadSetting(config, pad, key, value);
                };
                for (std::string_view key : kSettingKeys)
                    read(key);
                for (const auto &[key, button] : kPadButtonKeys)
                    read(key);
                for (std::string_view key : kStickKeys)
                    read(key);
            }
            for (std::string_view name : splitList(layerList ? layerList : "", ','))
            {
                PadLayer layer;
                layer.bit = layerBitFor(name);
                const std::string layerPrefix = prefix + "_LAYER_" + upperName(name) + "_";
                auto read = [&](std::string_view key)
                {
                    if (const char *value = std::getenv((layerPrefix + upperName(key)).c_str()))
                        applyBindingSetting(layer.buttons, layer.sticks, pad, key, value);
                };
                for (const auto &[key, button] : kPadButtonKeys)
                    read(key);
                for (std::string_view key : kStickKeys)
                    read(key);
                addLayer(config, std::move(layer));
            }
            return config;
        }

        const std::array<PadConfig, kMaxPlayers> &padConfigs()
        {
            static const std::array<PadConfig, kMaxPlayers> configs = []
            {
                std::array<PadConfig, kMaxPlayers> list;
                for (uint32_t pad = 0; pad < kMaxPlayers; ++pad)
                    list[pad] = loadPadConfig(pad);
                return list;
            }();
            return configs;
        }

        constexpr std::array<std::pair<PadPressure, uint16_t>, static_cast<size_t>(PadPressure::Count)> kPressureButtons{{
            {PadPressure::Right, PadButton::Right},
            {PadPressure::Left, PadButton::Left},
            {PadPressure::Up, PadButton::Up},
            {PadPressure::Down, PadButton::Down},
            {PadPressure::Triangle, PadButton::Triangle},
            {PadPressure::Circle, PadButton::Circle},
            {PadPressure::Cross, PadButton::Cross},
            {PadPressure::Square, PadButton::Square},
            {PadPressure::L1, PadButton::L1},
            {PadPressure::R1, PadButton::R1},
            {PadPressure::L2, PadButton::L2},
            {PadPressure::R2, PadButton::R2},
        }};

        struct ScriptStep
        {
            double start = 0.0;
            double end = 0.0;
            bool fields = false;
            uint16_t buttons = 0u;
            std::array<uint8_t, 4> axes{0x80u, 0x80u, 0x80u, 0x80u};
        };

        struct AxisName
        {
            std::string_view name;
            size_t axis;
            uint8_t value;
        };

        constexpr std::array<AxisName, 8> kAxisNames{{
            {"lleft", 0u, 0x00u},
            {"lright", 0u, 0xFFu},
            {"lup", 1u, 0x00u},
            {"ldown", 1u, 0xFFu},
            {"rleft", 2u, 0x00u},
            {"rright", 2u, 0xFFu},
            {"rup", 3u, 0x00u},
            {"rdown", 3u, 0xFFu},
        }};

        constexpr std::array<std::pair<std::string_view, uint16_t>, 16> kButtonNames{{
            {"select", PadButton::Select},
            {"l3", PadButton::L3},
            {"r3", PadButton::R3},
            {"start", PadButton::Start},
            {"up", PadButton::Up},
            {"right", PadButton::Right},
            {"down", PadButton::Down},
            {"left", PadButton::Left},
            {"l2", PadButton::L2},
            {"r2", PadButton::R2},
            {"l1", PadButton::L1},
            {"r1", PadButton::R1},
            {"triangle", PadButton::Triangle},
            {"circle", PadButton::Circle},
            {"cross", PadButton::Cross},
            {"square", PadButton::Square},
        }};

        std::vector<std::string_view> split(std::string_view text, char separator)
        {
            std::vector<std::string_view> parts;
            size_t begin = 0u;
            while (begin <= text.size())
            {
                const size_t end = std::min(text.find(separator, begin), text.size());
                parts.push_back(text.substr(begin, end - begin));
                begin = end + 1u;
            }
            return parts;
        }

        std::optional<ScriptStep> parseStep(std::string_view text)
        {
            constexpr double kDefaultHoldSeconds = 1.0;
            constexpr double kDefaultHoldFields = 10.0;
            const std::vector<std::string_view> fields = split(text, ':');
            if (fields.size() < 2u || fields.size() > 3u)
                return std::nullopt;
            try
            {
                ScriptStep step;
                std::string_view start = fields[0];
                step.fields = !start.empty() && start.back() == 'v';
                if (step.fields)
                    start.remove_suffix(1u);
                step.start = std::stod(std::string(start));
                const double defaultHold = step.fields ? kDefaultHoldFields : kDefaultHoldSeconds;
                step.end = step.start + (fields.size() == 3u ? std::stod(std::string(fields[2])) : defaultHold);
                for (std::string_view name : split(fields[1], '+'))
                {
                    const auto axis = std::find_if(kAxisNames.begin(), kAxisNames.end(), [&](const AxisName &entry)
                                                   { return entry.name == name; });
                    if (axis != kAxisNames.end())
                    {
                        step.axes[axis->axis] = axis->value;
                        continue;
                    }
                    const auto found = std::find_if(kButtonNames.begin(), kButtonNames.end(), [&](const auto &entry)
                                                    { return entry.first == name; });
                    if (found == kButtonNames.end())
                        return std::nullopt;
                    step.buttons |= found->second;
                }
                return step;
            }
            catch (...)
            {
                return std::nullopt;
            }
        }

        // PS2X_PAD_SCRIPT for player 1, PS2X_PAD_SCRIPT<n> for player n (2..8).
        std::vector<ScriptStep> loadScript(uint32_t player = 0u)
        {
            std::vector<ScriptStep> script;
            const std::string variable = player == 0u ? "PS2X_PAD_SCRIPT" : "PS2X_PAD_SCRIPT" + std::to_string(player + 1u);
            const char *value = std::getenv(variable.c_str());
            if (!value || !*value)
                return script;
            for (std::string_view entry : split(value, ','))
            {
                if (const auto step = parseStep(entry))
                    script.push_back(*step);
                else
                    std::cerr << "[input] ignoring pad script step '" << entry << "'" << std::endl;
            }
            std::cerr << "[input] pad script: " << script.size() << " step(s) for player " << (player + 1u) << std::endl;
            return script;
        }

        struct ScriptedInput
        {
            uint16_t buttons = 0u;
            std::array<uint8_t, 4> axes{0x80u, 0x80u, 0x80u, 0x80u};
            bool active = false;
        };

        // PS2X_PAD_FIFO=<file>: a test driver appends lines while the game runs, each "buttons[:seconds]" with the
        // same names as PS2X_PAD_SCRIPT (default hold 0.3 s). Every new complete line is pressed right away, so the
        // driver can react to what is on screen instead of relying on fixed timings.
        struct FifoPress
        {
            uint16_t buttons = 0u;
            std::array<uint8_t, 4> axes{0x80u, 0x80u, 0x80u, 0x80u};
            std::chrono::steady_clock::time_point end;
        };

        std::atomic<ps2x::padfifo::CommandHandler> g_fifoCommandHandler{nullptr};
        std::atomic<void *> g_fifoCommandUser{nullptr};

        void pollPadFifo(std::vector<FifoPress> &active)
        {
            static const char *path = std::getenv("PS2X_PAD_FIFO");
            if (!path || !*path)
                return;
            static std::streamoff offset = 0;
            static auto lastCheck = std::chrono::steady_clock::time_point{};
            const auto now = std::chrono::steady_clock::now();
            if (now - lastCheck < std::chrono::milliseconds(30))
                return;
            lastCheck = now;
            std::ifstream file(path, std::ios::binary);
            if (!file)
                return;
            file.seekg(0, std::ios::end);
            const std::streamoff size = file.tellg();
            if (size < offset)
                offset = 0; // the driver truncated the file
            if (size <= offset)
                return;
            std::string chunk(static_cast<size_t>(size - offset), '\0');
            file.seekg(offset);
            file.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
            const size_t lastNewline = chunk.rfind('\n');
            if (lastNewline == std::string::npos)
                return; // wait for a complete line
            offset += static_cast<std::streamoff>(lastNewline + 1u);
            for (std::string_view line : split(std::string_view(chunk).substr(0, lastNewline), '\n'))
            {
                while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
                    line.remove_suffix(1u);
                if (line.empty())
                    continue;
                // "!save" / "!load": quick save state slot, like F5 / F9. Other commands go to the port's handler.
                if (line == "!save" || line == "!load")
                {
                    line == "!save" ? ps2x::savestate::requestQuickSave() : ps2x::savestate::requestQuickLoad();
                    continue;
                }
                if (line.front() == '!')
                {
                    const auto handler = g_fifoCommandHandler.load(std::memory_order_acquire);
                    if (handler && handler(line, g_fifoCommandUser.load(std::memory_order_acquire)))
                        continue;
                    std::cerr << "[input] ignoring pad fifo command '" << line << "'" << std::endl;
                    continue;
                }
                const std::string entry = "0:" + std::string(line) + (line.find(':') == std::string_view::npos ? ":0.3" : "");
                if (const auto step = parseStep(entry))
                {
                    FifoPress press;
                    press.buttons = step->buttons;
                    press.axes = step->axes;
                    press.end = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                          std::chrono::duration<double>(step->end - step->start));
                    active.push_back(press);
                }
                else
                    std::cerr << "[input] ignoring pad fifo line '" << line << "'" << std::endl;
            }
        }

    } // namespace
} // namespace ps2_host_input

void ps2x::padfifo::setCommandHandler(CommandHandler handler, void *user) noexcept
{
    ps2_host_input::g_fifoCommandUser.store(user, std::memory_order_release);
    ps2_host_input::g_fifoCommandHandler.store(handler, std::memory_order_release);
}

namespace ps2_host_input
{
    namespace
    {
        void applyScript(const std::vector<ScriptStep> &script, double now, uint64_t vsyncTick, ScriptedInput &input)
        {
            for (const ScriptStep &step : script)
            {
                const double clock = step.fields ? static_cast<double>(vsyncTick) : now;
                if (clock >= step.start && clock < step.end)
                {
                    input.buttons |= step.buttons;
                    for (size_t i = 0; i < input.axes.size(); ++i)
                    {
                        if (step.axes[i] != 0x80u)
                        {
                            input.axes[i] = step.axes[i];
                            input.active = true;
                        }
                    }
                }
            }
            input.active = input.active || input.buttons != 0u;
        }

        ScriptedInput scriptedInput(uint64_t vsyncTick)
        {
            static const std::vector<ScriptStep> script = loadScript();
            static const auto origin = std::chrono::steady_clock::now();
            static std::vector<FifoPress> fifoPresses;
            ScriptedInput input;
            pollPadFifo(fifoPresses);
            if (!fifoPresses.empty())
            {
                const auto nowTime = std::chrono::steady_clock::now();
                std::erase_if(fifoPresses, [&](const FifoPress &press) { return press.end <= nowTime; });
                for (const FifoPress &press : fifoPresses)
                {
                    input.buttons |= press.buttons;
                    for (size_t i = 0; i < input.axes.size(); ++i)
                        if (press.axes[i] != 0x80u)
                        {
                            input.axes[i] = press.axes[i];
                            input.active = true; // a stick direction alone counts (ReUnite)
                        }
                }
            }
            if (script.empty())
            {
                input.active = input.active || input.buttons != 0u;
                return input;
            }
            applyScript(script, std::chrono::duration<double>(std::chrono::steady_clock::now() - origin).count(), vsyncTick, input);
            return input;
        }

        // Players 2..8's own scripts (tests), on the same clock as player 1's.
        ScriptedInput playerScriptedInput(uint32_t player, uint64_t vsyncTick)
        {
            static const std::array<std::vector<ScriptStep>, kMaxPlayers> scripts = []
            {
                std::array<std::vector<ScriptStep>, kMaxPlayers> loaded;
                for (uint32_t p = 1u; p < kMaxPlayers; ++p)
                    loaded[p] = loadScript(p);
                return loaded;
            }();
            static const auto origin = std::chrono::steady_clock::now();
            ScriptedInput input;
            if (player < kMaxPlayers && !scripts[player].empty())
                applyScript(scripts[player], std::chrono::duration<double>(std::chrono::steady_clock::now() - origin).count(), vsyncTick, input);
            return input;
        }

        std::mutex g_mutex;
        // One state per player (controls.ini [Pad1]-[Pad8]); by default player 1 is the keyboard plus SDL-0, player n
        // SDL-<n-1>.
        std::array<PadInputState, kMaxPlayers> g_state = []
        {
            std::array<PadInputState, kMaxPlayers> state{};
            state[0].connected = true;
            return state;
        }();
        // Pad presses the port queued (ps2x::pointer::pressPadButtons), per player, played in order on top
        // of the bindings: each holds its buttons for its vblanks from the first pad read that sees it, then lets them go
        // for as long, so that two presses of one button are two presses. g_mutex.
        struct PortPress
        {
            uint16_t buttons = 0u;
            ps2x::pointer::Stick stick = ps2x::pointer::Stick::None;
            uint32_t vblanks = 0u;
        };
        constexpr size_t kMaxPortPresses = 16u;
        struct PortPresses
        {
            std::vector<PortPress> queue;
            bool started = false; // the first one's hold began at emulated vblank `start`
            uint64_t start = 0u;
        };
        std::array<PortPresses, kMaxPlayers> g_portPresses;
        // The port's hold of each player's right stick (ps2x::pointer::holdRightStick): kRightStickHeld with
        // the x byte at bits 8-15 and the y byte at bits 0-7, or 0.
        constexpr uint32_t kRightStickHeld = 1u << 16;
        std::array<std::atomic<uint32_t>, kMaxPlayers> g_rightStickHold{};

        // The press the queue holds at emulated vblank `tick` (g_mutex held; none between presses). A press starts at the
        // read that first sees it, the next one when its predecessor's release ends.
        PortPress portPress(PortPresses &presses, uint64_t tick)
        {
            while (!presses.queue.empty())
            {
                const PortPress &front = presses.queue.front();
                if (!presses.started)
                {
                    presses.started = true;
                    presses.start = tick;
                }
                const uint64_t elapsed = tick - presses.start;
                if (elapsed < front.vblanks)
                    return front;
                if (elapsed < 2ull * front.vblanks)
                    return {};
                presses.queue.erase(presses.queue.begin());
                presses.started = false;
            }
            return {};
        }

        // Multitap ports (bit 0 = controller port 1, bit 1 = port 2), from PS2X_MULTITAP like the IOP's SIO2.
        uint32_t multitapPorts()
        {
            static const uint32_t ports = []
            {
                const char *v = std::getenv("PS2X_MULTITAP");
                const std::string_view text = v ? v : "0";
                return (text.find('1') != std::string_view::npos ? 1u : 0u) | (text.find('2') != std::string_view::npos ? 2u : 0u);
            }();
            return ports;
        }

        // The player behind (port, slot): 1A, 2A, then 2B-2D and 1B-1D for the ports with a multitap (the slots of a port
        // without one are skipped). PCSX2 puts port 1's slots first; here port 2's come first, the ones the game uses for
        // P3/P4, so port 1's multitap only adds players 6-8 (P5-P8 as humans with CoopTool) after the same first five.
        int playerFor(uint32_t port, uint32_t slot)
        {
            if (port >= kPadPorts || slot >= 4u)
                return -1;
            if (slot == 0u)
                return static_cast<int>(port);
            const uint32_t taps = multitapPorts();
            if ((taps & (1u << port)) == 0u)
                return -1;
            int player = 2 + static_cast<int>(slot) - 1;
            if (port == 0u && (taps & 2u) != 0u)
                player += 3;
            return player;
        }

        constexpr uint8_t kAxisNeutral = 0x7Fu;

        uint8_t axisToByte(float value)
        {
            const float clamped = std::clamp(value, -1.0f, 1.0f);
            const float scaled = std::round(static_cast<float>(kAxisNeutral) + clamped * (clamped < 0.0f ? 127.0f : 128.0f));
            return static_cast<uint8_t>(std::clamp(scaled, 0.0f, 255.0f));
        }

        std::atomic<const std::atomic<uint64_t> *> g_fieldCounter{nullptr};
        std::atomic<uint32_t> g_invertRightDefault{0u};
        std::atomic<bool> g_mouseCameraEnabled{false};
        std::atomic<bool> g_mouseStickEnabled{true};
        bool g_mouseLocked = false;
        int g_ignoredMouseButton = -1;
        bool g_skipMouseDelta = false;
        bool g_mouseMoved = false;
        float g_mouseRightX = 0.0f;
        float g_mouseRightY = 0.0f;
        MouseCameraInput g_mouseCameraInput;
        std::chrono::steady_clock::time_point g_mouseInputStart;

        void recordMouseCameraInput(Vector2 delta, bool active)
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (!active)
            {
                g_mouseCameraInput = {};
                return;
            }
            g_mouseCameraInput.active = true;
            if (delta.x == 0.0f && delta.y == 0.0f)
                return;
            const auto now = std::chrono::steady_clock::now();
            if ((g_mouseCameraInput.x == 0.0f && g_mouseCameraInput.y == 0.0f) ||
                now - g_mouseInputStart > std::chrono::milliseconds(100))
            {
                g_mouseCameraInput.x = 0.0f;
                g_mouseCameraInput.y = 0.0f;
                g_mouseInputStart = now;
            }
            g_mouseCameraInput.x += delta.x;
            g_mouseCameraInput.y += delta.y;
        }

        // Wheel steps (WheelX-, WheelX+, WheelY-, WheelY+): each step presses the bound button for kWheelPressFields
        // vblanks and releases it for as long before the next queued step. The IOP's pad module reads the pad once per
        // vblank, so the game sees every step as one press; a fast spin queues at most kWheelMaxQueued steps.
        constexpr uint64_t kWheelPressFields = 4u;
        constexpr uint32_t kWheelMaxQueued = 4u;
        struct WheelSteps
        {
            float accumulated = 0.0f;
            uint32_t queued = 0u;
            bool down = false;
            uint64_t since = 0u; // field of the last press or release
        };
        std::array<WheelSteps, 4> g_wheel;
        uint64_t g_sampleCount = 0u;

        size_t wheelIndex(const Element &element)
        {
            return static_cast<size_t>(element.code) * 2u + (element.sign > 0.0f ? 1u : 0u);
        }

        // The mouse bindings the port handles itself (ps2x::pointer::suppressBindings): bit n =
        // Pointer-0/Button<n+1>, bits 8-11 = the wheel directions in wheelIndex order. Asked for on any thread, in
        // effect from the next sample (window thread).
        std::atomic<uint32_t> g_pointerSuppressRequest{0u};
        uint32_t g_pointerSuppressed = 0u;
        constexpr uint32_t kWheelSuppressShift = 8u;
        static_assert(ps2x::pointer::kBindWheelUp == 1u << (kWheelSuppressShift + 3u) &&
                          ps2x::pointer::kBindWheelLeft == 1u << kWheelSuppressShift,
                      "the wheel bits follow wheelIndex: X-, X+, Y-, Y+");

        uint32_t suppressionBit(const Element &element)
        {
            if (element.source == Source::Pointer)
                return element.code >= 0 && element.code < kMouseButtons ? 1u << element.code : 0u;
            if (element.source == Source::PointerWheel)
                return 1u << (kWheelSuppressShift + wheelIndex(element));
            return 0u;
        }

        void updateWheel(bool blocked)
        {
            const std::atomic<uint64_t> *counter = g_fieldCounter.load();
            // Before the GS counts fields, one host frame stands for one field.
            const uint64_t field = counter && counter->load() != 0u ? counter->load() : g_sampleCount;
            const Vector2 move = IsWindowFocused() && !blocked ? GetMouseWheelMoveV() : Vector2{0.0f, 0.0f};
            const float axes[2] = {move.x, move.y};
            for (size_t axis = 0; axis < 2u; ++axis)
            {
                WheelSteps &negative = g_wheel[axis * 2u];
                WheelSteps &positive = g_wheel[axis * 2u + 1u];
                // Fractions (high-resolution wheels, touchpads) add up to whole steps.
                negative.accumulated += std::max(-axes[axis], 0.0f);
                positive.accumulated += std::max(axes[axis], 0.0f);
                for (WheelSteps *steps : {&negative, &positive})
                    while (steps->accumulated >= 1.0f)
                    {
                        steps->accumulated -= 1.0f;
                        steps->queued = std::min(steps->queued + 1u, kWheelMaxQueued);
                    }
            }
            for (size_t i = 0; i < g_wheel.size(); ++i)
            {
                WheelSteps &steps = g_wheel[i];
                // Suppressed by the port: its steps are dropped, not queued for after.
                if (blocked || (g_pointerSuppressed & (1u << (kWheelSuppressShift + i))) != 0u)
                    steps.queued = 0u;
                if (steps.down && field - steps.since >= kWheelPressFields)
                {
                    steps.down = false;
                    steps.since = field;
                }
                else if (!steps.down && steps.queued != 0u && (steps.since == 0u || field - steps.since >= kWheelPressFields))
                {
                    steps.down = true;
                    --steps.queued;
                    steps.since = field;
                }
            }
        }

        // The keyboard for the port (ps2x::keyboard): its events, and whether the bindings leave the keys alone.
        std::atomic<bool> g_textCapture{false};   // the port takes text (any thread)
        bool g_keysHeldBack = false;              // window thread: the keyboard's bindings press nothing now
        std::atomic<uint32_t> g_heldKeys{0u};
        std::atomic<uint32_t> g_portKeyPresses{0u};
        std::mutex g_typedMutex;
        std::deque<ps2x::keyboard::Event> g_typed;
        constexpr size_t kMaxTyped = 256u;

        void pushTyped(ps2x::keyboard::Key key, char character)
        {
            std::lock_guard<std::mutex> lock(g_typedMutex);
            if (g_typed.size() < kMaxTyped)
                g_typed.push_back({key, character, std::chrono::steady_clock::now()});
        }

        // Window thread, once per sample. `blocked`: the in-game menu has the input.
        void sampleKeyboard(bool blocked)
        {
            using ps2x::keyboard::Key;
            if (!IsWindowReady())
                return;
            const bool capture = g_textCapture.load(std::memory_order_relaxed);
            if (!blocked)
            {
                static constexpr std::pair<int, Key> kKeys[] = {
                    {KEY_GRAVE, Key::Backquote}, {KEY_ESCAPE, Key::Escape}, {KEY_BACKSPACE, Key::Backspace}, {KEY_TAB, Key::Tab},
                    {KEY_ENTER, Key::Enter}, {KEY_KP_ENTER, Key::Enter}, {KEY_UP, Key::Up}, {KEY_DOWN, Key::Down}};
                if (capture)
                    for (int c = GetCharPressed(); c != 0; c = GetCharPressed())
                        if (c >= 0x20 && c < 0x7F && c != '`' && c != '~')
                            pushTyped(Key::Character, static_cast<char>(c));
                for (const auto &[code, key] : kKeys)
                    if (IsKeyPressed(code) ? capture || key == Key::Backquote : capture && key != Key::Backquote && IsKeyPressedRepeat(code))
                        pushTyped(key, 0);
                if (IsKeyPressed(KEY_F10))
                    g_portKeyPresses.fetch_add(1u, std::memory_order_relaxed);
            }
            uint32_t held = 0u;
            static constexpr std::pair<int, uint32_t> kHeldKeys[] = {
                {KEY_UP, ps2x::keyboard::HeldUp}, {KEY_DOWN, ps2x::keyboard::HeldDown}, {KEY_LEFT, ps2x::keyboard::HeldLeft},
                {KEY_RIGHT, ps2x::keyboard::HeldRight}, {KEY_E, ps2x::keyboard::HeldE}, {KEY_Q, ps2x::keyboard::HeldQ},
                {KEY_LEFT_SHIFT, ps2x::keyboard::HeldShift}, {KEY_RIGHT_SHIFT, ps2x::keyboard::HeldShift}};
            for (const auto &[code, bit] : kHeldKeys)
                if (!blocked && IsKeyDown(code))
                    held |= bit;
            g_heldKeys.store(held, std::memory_order_relaxed);
            if (capture)
                g_keysHeldBack = true;
            else if (g_keysHeldBack)
            {
                // The key that ended the text (Escape, Return) presses nothing in the game until it is let go.
                bool down = false;
                for (int code = KEY_SPACE; code <= KEY_KB_MENU && !down; ++code)
                    down = IsKeyDown(code);
                g_keysHeldBack = down;
            }
        }

        // 0..1: how far the element is pressed (keys and buttons are 0 or 1), whatever the layers.
        float rawElementValue(const Element &element)
        {
            switch (element.source)
            {
            case Source::Keyboard:
                if (g_keysHeldBack)
                    return 0.0f;
                if (element.code == kAnyShift)
                    return IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) ? 1.0f : 0.0f;
                if (element.code == kAnyControl)
                    return IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL) ? 1.0f : 0.0f;
                if (element.code == kAnyAlt)
                    return IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT) ? 1.0f : 0.0f;
                return IsKeyDown(element.code) ? 1.0f : 0.0f;
            case Source::Pointer:
                // With the mouse camera on, only while the mouse is captured (the click that captures it is skipped).
                if (g_mouseCameraEnabled.load(std::memory_order_relaxed) && (!g_mouseLocked || element.code == g_ignoredMouseButton))
                    return 0.0f;
                return IsWindowFocused() && IsMouseButtonDown(element.code) ? 1.0f : 0.0f;
            case Source::PointerWheel:
                return g_wheel[wheelIndex(element)].down ? 1.0f : 0.0f;
            case Source::PadButton:
                return ps2_host_gamepads::button(element.device, static_cast<ps2_host_gamepads::Button>(element.code)) ? 1.0f : 0.0f;
            case Source::PadAxis:
                return std::max(0.0f, element.sign * ps2_host_gamepads::axis(element.device, static_cast<ps2_host_gamepads::Axis>(element.code)));
            }
            return 0.0f;
        }

        // Elements held when a layer that binds them switched on or off: they count as released until they are let
        // go, so a key keeps no meaning across the switch (Escape opens the pause menu in gameplay and closes it in
        // the menus: held, it would close what it just opened).
        std::vector<Element> g_latched;

        float elementValue(const Element &element)
        {
            if (!g_latched.empty() && std::find(g_latched.begin(), g_latched.end(), element) != g_latched.end())
                return 0.0f;
            if (g_pointerSuppressed != 0u && (g_pointerSuppressed & suppressionBit(element)) != 0u)
                return 0.0f; // the port handles this mouse button or wheel direction itself
            return rawElementValue(element);
        }

        // The suppressed mouse bindings the port asked for. A button whose binding comes back while it is held counts as
        // released until let go, as at a layer switch: the click the port handled does not press its pad button late.
        void updatePointerSuppression()
        {
            const uint32_t wanted = g_pointerSuppressRequest.load(std::memory_order_relaxed);
            if (wanted == g_pointerSuppressed)
                return;
            const uint32_t restored = g_pointerSuppressed & ~wanted;
            for (int button = 0; button < kMouseButtons; ++button)
            {
                Element element;
                element.source = Source::Pointer;
                element.code = button;
                if ((restored & (1u << button)) != 0u && rawElementValue(element) > 0.0f &&
                    std::find(g_latched.begin(), g_latched.end(), element) == g_latched.end())
                    g_latched.push_back(element);
            }
            g_pointerSuppressed = wanted;
        }

        float bindingsValue(const Bindings &bindings)
        {
            float value = 0.0f;
            for (const Chord &chord : bindings)
            {
                float held = 1.0f;
                for (const Element &element : chord)
                    held = std::min(held, elementValue(element));
                value = std::max(value, held);
            }
            return value;
        }

        // A pad counts as plugged in when one of its bindings can be pressed: the keyboard and the mouse always, a
        // controller while it is connected.
        bool padPresent(const PadConfig &config)
        {
            if (!config.enabled)
                return false;
            auto present = [](const Bindings &bindings)
            {
                for (const Chord &chord : bindings)
                    for (const Element &element : chord)
                        if (element.source == Source::Keyboard || element.source == Source::Pointer ||
                            element.source == Source::PointerWheel || ps2_host_gamepads::connected(element.device))
                            return true;
                return false;
            };
            for (const Bindings &bindings : config.buttons)
                if (present(bindings))
                    return true;
            for (const Bindings &bindings : config.sticks)
                if (present(bindings))
                    return true;
            return false;
        }

        float positiveSetting(const char *name, float fallback)
        {
            if (const char *value = std::getenv(name))
            {
                char *end = nullptr;
                const float parsed = std::strtof(value, &end);
                if (end != value && *end == '\0' && std::isfinite(parsed) && parsed > 0.0f)
                    return parsed;
            }
            return fallback;
        }

        float mouseSensitivity()
        {
            static const float sensitivity = positiveSetting("PS2X_MOUSE_SENSITIVITY", 1.0f);
            return sensitivity;
        }

        float mouseVerticalSensitivity()
        {
            static const float sensitivity = positiveSetting("PS2X_MOUSE_VERTICAL_SENSITIVITY", 1.0f);
            return sensitivity;
        }

        Vector2 mouseStick(Vector2 desired)
        {
            const float distance = std::hypot(desired.x, desired.y);
            if (distance <= 0.0f)
                return {};
            constexpr float deadzone = 0.4f;
            const float magnitude = deadzone + (1.0f - deadzone) * std::min(distance, 1.0f);
            const float scale = magnitude / distance;
            return {desired.x * scale, desired.y * scale};
        }

        void sampleMouse()
        {
            g_mouseMoved = false;
            if (!g_mouseCameraEnabled.load(std::memory_order_relaxed))
            {
                if (g_mouseLocked)
                    EnableCursor();
                g_mouseLocked = false;
                g_ignoredMouseButton = -1;
                recordMouseCameraInput({}, false);
                return;
            }
            if (!IsWindowFocused() || IsKeyPressed(KEY_ESCAPE))
            {
                if (g_mouseLocked)
                    EnableCursor();
                g_mouseLocked = false;
                g_ignoredMouseButton = -1;
                recordMouseCameraInput({}, false);
                return;
            }
            if (!g_mouseLocked)
            {
                int button = -1;
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                    button = MOUSE_BUTTON_LEFT;
                else if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))
                    button = MOUSE_BUTTON_RIGHT;
                else if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE))
                    button = MOUSE_BUTTON_MIDDLE;
                if (button != -1)
                {
                    DisableCursor();
                    g_mouseLocked = true;
                    g_ignoredMouseButton = button;
                    g_skipMouseDelta = true;
                }
                recordMouseCameraInput({}, g_mouseLocked);
                return;
            }
            if (g_ignoredMouseButton != -1 && !IsMouseButtonDown(g_ignoredMouseButton))
                g_ignoredMouseButton = -1;
            if (g_skipMouseDelta)
            {
                g_skipMouseDelta = false;
                recordMouseCameraInput({}, true);
                return;
            }

            const Vector2 delta = GetMouseDelta();
            recordMouseCameraInput(delta, true);
            if (!g_mouseStickEnabled.load(std::memory_order_relaxed))
                return;
            const float distance = std::hypot(delta.x, delta.y);
            if (distance <= 0.0f)
                return;
            const float frameTime = std::max(GetFrameTime(), 1.0f / 240.0f);
            const float scale = mouseSensitivity() / (frameTime * 900.0f);
            const Vector2 stick = mouseStick({delta.x * scale, delta.y * scale * mouseVerticalSensitivity()});
            g_mouseRightX = stick.x;
            g_mouseRightY = stick.y;
            g_mouseMoved = true;
        }

        uint32_t rightStickInvert()
        {
            if (const char *value = std::getenv("PS2X_INVERT_RIGHT_STICK"))
            {
                const std::string_view text(value);
                uint32_t axes = 0u;
                if (text.find_first_of("xX") != std::string_view::npos || text == "1")
                    axes |= kInvertRightX;
                if (text.find_first_of("yY") != std::string_view::npos || text == "1")
                    axes |= kInvertRightY;
                return axes;
            }
            return g_invertRightDefault.load(std::memory_order_relaxed);
        }

        // Full pressure for the pressed buttons (the scripted input has no analog values).
        void applyPressure(PadInputState &state)
        {
            for (const auto &[pressure, button] : kPressureButtons)
                state.pressure[static_cast<size_t>(pressure)] = (state.buttons & button) != 0u ? 0xFFu : 0x00u;
        }

        // A stick from its four directions: radial deadzone, then PCSX2's axis scale (1.33 reaches the corners).
        std::pair<float, float> stick(const PadConfig &config, const std::array<float, StickHalfCount> &halves, size_t up, uint32_t invert)
        {
            float x = halves[up + 1u] - halves[up + 3u]; // right - left
            float y = halves[up + 2u] - halves[up];      // down - up
            const float magnitude = std::hypot(x, y);
            if (magnitude <= config.deadzone || magnitude <= 0.0f)
                return {0.0f, 0.0f};
            if (config.deadzone > 0.0f)
            {
                const float scale = (magnitude - config.deadzone) / (1.0f - config.deadzone) / magnitude;
                x *= scale;
                y *= scale;
            }
            x = std::clamp(x * config.axisScale, -1.0f, 1.0f);
            y = std::clamp(y * config.axisScale, -1.0f, 1.0f);
            return {(invert & 1u) != 0u ? -x : x, (invert & 2u) != 0u ? -y : y};
        }

        std::atomic<uint32_t> g_activeLayers{0u}; // set by the port (setActiveInputLayers), any thread
        uint32_t g_sampledLayers = 0u;           // the layers the window thread applies

        struct ActiveBindings
        {
            uint32_t layers = ~0u; // the layers these were built for (~0u: not built yet)
            std::array<Bindings, kPadButtonKeys.size()> buttons;
            std::array<Bindings, StickHalfCount> sticks;
        };
        std::array<ActiveBindings, kMaxPlayers> g_activeBindings; // window thread

        // A pad's layers that are in `layers`, in file order.
        std::vector<const PadLayer *> layersOn(const PadConfig &config, uint32_t layers)
        {
            std::vector<const PadLayer *> on;
            for (const PadLayer &layer : config.layers)
                if ((layer.bit & layers) != 0u)
                    on.push_back(&layer);
            return on;
        }

        // The chord uses an element one of the layers in `on` from index `from` on owns.
        bool ownedFrom(const std::vector<const PadLayer *> &on, size_t from, const Chord &chord)
        {
            for (size_t i = from; i < on.size(); ++i)
                for (const Element &element : chord)
                    if (std::find(on[i]->owned.begin(), on[i]->owned.end(), element) != on[i]->owned.end())
                        return true;
            return false;
        }

        // The bindings in effect: [PadN]'s and each active layer's (in file order), each without the chords that use an
        // element a later active layer owns, so the last active layer naming a key decides what it does.
        const ActiveBindings &activeBindings(uint32_t player, uint32_t layers)
        {
            ActiveBindings &active = g_activeBindings[player];
            if (active.layers == layers)
                return active;
            active.layers = layers;
            const PadConfig &config = padConfigs()[player];
            const std::vector<const PadLayer *> on = layersOn(config, layers);
            auto build = [&](Bindings &out, const Bindings &base, auto layerBindings)
            {
                out.clear();
                for (const Chord &chord : base)
                    if (!ownedFrom(on, 0u, chord))
                        out.push_back(chord);
                for (size_t i = 0; i < on.size(); ++i)
                    for (const Chord &chord : layerBindings(*on[i]))
                        if (!ownedFrom(on, i + 1u, chord))
                            out.push_back(chord);
            };
            for (size_t i = 0; i < active.buttons.size(); ++i)
                build(active.buttons[i], config.buttons[i], [i](const PadLayer &layer) -> const Bindings & { return layer.buttons[i]; });
            for (size_t i = 0; i < active.sticks.size(); ++i)
                build(active.sticks[i], config.sticks[i], [i](const PadLayer &layer) -> const Bindings & { return layer.sticks[i]; });
            return active;
        }

        // A layer switched on or off: what it binds and is held now stays released until let go.
        void latchLayerElements(uint32_t toggled)
        {
            for (const PadConfig &config : padConfigs())
                for (const PadLayer &layer : config.layers)
                    if ((layer.bit & toggled) != 0u)
                        for (const Element &element : layer.owned)
                            if (rawElementValue(element) > 0.0f &&
                                std::find(g_latched.begin(), g_latched.end(), element) == g_latched.end())
                                g_latched.push_back(element);
        }

        // Player n (0-based): controls.ini [Pad<n+1>] and its active layers, plus the mouse as the right stick for
        // player 1 (mouse camera).
        PadInputState readPort(uint32_t player)
        {
            PadInputState state;
            const PadConfig &config = padConfigs()[player];
            const ActiveBindings &bindings = activeBindings(player, g_sampledLayers);
            // PS2X_FAKE_PADS=<n> (tests): players 1..n count as connected, idle, without a controller behind them.
            static const uint32_t fakePads = []
            { const char *v = std::getenv("PS2X_FAKE_PADS"); return v ? static_cast<uint32_t>(std::max(std::atoi(v), 0)) : 0u; }();
            state.connected = padPresent(config) || player < fakePads;
            if (!state.connected)
                return state;

            std::array<float, kPadButtonKeys.size()> values{};
            for (size_t i = 0; i < kPadButtonKeys.size(); ++i)
            {
                values[i] = bindingsValue(bindings.buttons[i]);
                if (values[i] > std::max(config.buttonDeadzone, 0.2f))
                    state.buttons |= kPadButtonKeys[i].second;
            }
            for (const auto &[pressure, button] : kPressureButtons)
            {
                for (size_t i = 0; i < kPadButtonKeys.size(); ++i)
                {
                    if (kPadButtonKeys[i].second == button && (state.buttons & button) != 0u)
                        state.pressure[static_cast<size_t>(pressure)] = static_cast<uint8_t>(std::clamp(values[i], 0.0f, 1.0f) * 255.0f + 0.5f);
                }
            }

            std::array<float, StickHalfCount> halves{};
            for (size_t i = 0; i < halves.size(); ++i)
                halves[i] = bindingsValue(bindings.sticks[i]);
            const auto [leftX, leftY] = stick(config, halves, LUp, config.invertL);
            const uint32_t invertRight = config.invertR | rightStickInvert();
            auto [rightX, rightY] = stick(config, halves, RUp, invertRight);
            if (player == 0u && g_mouseMoved && g_mouseStickEnabled.load(std::memory_order_relaxed))
            {
                rightX = (invertRight & kInvertRightX) != 0u ? -g_mouseRightX : g_mouseRightX;
                rightY = (invertRight & kInvertRightY) != 0u ? -g_mouseRightY : g_mouseRightY;
            }
            state.leftX = axisToByte(leftX);
            state.leftY = axisToByte(leftY);
            state.rightX = axisToByte(rightX);
            state.rightY = axisToByte(rightY);
            return state;
        }

        // The mouse as a pointer over the picture for the port (ReUnite; runtime/ps2_pointer.h).
        // GLFW's mouse button and scroll callbacks are chained in front of raylib's: raylib keeps a button's state at each
        // poll, so a press let go before the next poll is lost (a quick tap on a touchpad), and only the last scroll event
        // of a poll. These count every one. Window thread (they run inside PollInputEvents).
        struct GlfwWindow;
        using GlfwMouseButtonFn = void (*)(GlfwWindow *window, int button, int action, int mods);
        using GlfwScrollFn = void (*)(GlfwWindow *window, double x, double y);
        extern "C"
        {
            GlfwWindow *glfwGetCurrentContext(void);
            GlfwMouseButtonFn glfwSetMouseButtonCallback(GlfwWindow *window, GlfwMouseButtonFn callback);
            GlfwScrollFn glfwSetScrollCallback(GlfwWindow *window, GlfwScrollFn callback);
        }
        constexpr int kGlfwPress = 1;
        constexpr int kGlfwRelease = 0;

        GlfwMouseButtonFn g_raylibMouseButton = nullptr;
        GlfwScrollFn g_raylibScroll = nullptr;
        bool g_pointerCallbacks = false; // chained: the counts below are complete; else they come from raylib's state
        std::array<uint32_t, ps2x::pointer::ButtonCount> g_pendingPresses{};  // since the last sample
        std::array<uint32_t, ps2x::pointer::ButtonCount> g_pendingReleases{};
        double g_pendingScroll = 0.0;

        void onMouseButton(GlfwWindow *window, int button, int action, int mods)
        {
            if (button >= 0 && button < static_cast<int>(ps2x::pointer::ButtonCount))
            {
                if (action == kGlfwPress)
                    ++g_pendingPresses[static_cast<size_t>(button)];
                else if (action == kGlfwRelease)
                    ++g_pendingReleases[static_cast<size_t>(button)];
            }
            if (g_raylibMouseButton)
                g_raylibMouseButton(window, button, action, mods);
        }

        void onScroll(GlfwWindow *window, double x, double y)
        {
            g_pendingScroll += y;
            if (g_raylibScroll)
                g_raylibScroll(window, x, y);
        }

        // Once the window exists: raylib made its context current on this thread (InitWindow), which names its window.
        void chainPointerCallbacks()
        {
            static bool tried = false;
            if (tried || !IsWindowReady())
                return;
            tried = true;
            GlfwWindow *window = glfwGetCurrentContext();
            if (!window)
            {
                std::cerr << "[input] no current GLFW window: mouse presses come from raylib's state" << std::endl;
                return;
            }
            g_raylibMouseButton = glfwSetMouseButtonCallback(window, onMouseButton);
            g_raylibScroll = glfwSetScrollCallback(window, onScroll);
            g_pointerCallbacks = true;
        }

        // What the port reads (ps2x::pointer::poll): the cursor now and running totals of what happened (g_pointerMutex).
        struct PointerTotals
        {
            float x = -1.0f;
            float y = -1.0f;
            bool inside = false;
            uint32_t displayWidth = 0u;
            uint32_t displayHeight = 0u;
            bool focused = false;
            bool hostUi = false;
            uint32_t held = 0u;
            uint64_t moves = 0u;
            std::array<uint64_t, ps2x::pointer::ButtonCount> presses{};
            std::array<uint64_t, ps2x::pointer::ButtonCount> releases{};
            int64_t wheel = 0;
            uint64_t keyPresses = 0u;
            uint64_t controllerPresses = 0u;
        };
        std::mutex g_pointerMutex;
        PointerTotals g_pointerTotals;

        // The window thread's own pointer state between samples.
        struct PointerSampler
        {
            bool started = false;
            Vector2 mouse{};
            Vector2 window{};
            int width = 0;
            int height = 0;
            bool windowChanged = false;
            double scroll = 0.0; // wheel movement short of a whole step
            std::array<uint64_t, ps2_host_gamepads::kMaxDevices> controllerHeld{};
        };
        PointerSampler g_pointerSampler;

        // The built-in GS's picture: where the host loop drew it (window pixels) and the size of the image (setHostPicture).
        struct HostPicture
        {
            float x = 0.0f;
            float y = 0.0f;
            float width = 0.0f;
            float height = 0.0f;
            uint32_t sourceWidth = 0u;
            uint32_t sourceHeight = 0u;
        };
        HostPicture g_hostPicture;

        // The port's cursor request (any thread) and whether this module hid the cursor (window thread).
        std::atomic<bool> g_cursorHiddenRequest{false};
        bool g_cursorHiddenHere = false;

        // The cursor on the picture. PCSX2's GS: from the rectangle of its last present (Bridge.cpp
        // pcsx2gs_window_to_display). The built-in GS: from the rectangle the host loop drew into, the same arithmetic as
        // PCSX2's GSTranslateWindowToDisplayCoordinates.
        void pointerOnPicture(Vector2 mouse, float &x, float &y, uint32_t &width, uint32_t &height)
        {
            x = y = -1.0f;
            width = height = 0u;
            if (GSPcsx2Backend::WindowToDisplay(mouse.x, mouse.y, x, y))
                GSPcsx2Backend::DisplaySize(width, height);
            else if (g_hostPicture.width > 0.0f && g_hostPicture.height > 0.0f)
            {
                const float relX = mouse.x - g_hostPicture.x;
                const float relY = mouse.y - g_hostPicture.y;
                if (relX >= 0.0f && relX <= g_hostPicture.width && relY >= 0.0f && relY <= g_hostPicture.height)
                {
                    x = relX / g_hostPicture.width;
                    y = relY / g_hostPicture.height;
                }
                width = g_hostPicture.sourceWidth;
                height = g_hostPicture.sourceHeight;
            }
            // PCSX2's draw rectangle is empty before its first present (0/0 at the window's corner).
            if (!std::isfinite(x) || !std::isfinite(y) || x < 0.0f || y < 0.0f || x > 1.0f || y > 1.0f)
                x = y = -1.0f;
        }

        bool keyPressed(int code)
        {
            if (code == kAnyShift)
                return IsKeyPressed(KEY_LEFT_SHIFT) || IsKeyPressed(KEY_RIGHT_SHIFT);
            if (code == kAnyControl)
                return IsKeyPressed(KEY_LEFT_CONTROL) || IsKeyPressed(KEY_RIGHT_CONTROL);
            if (code == kAnyAlt)
                return IsKeyPressed(KEY_LEFT_ALT) || IsKeyPressed(KEY_RIGHT_ALT);
            return IsKeyPressed(code);
        }

        // The players whose bindings in effect name a key that went down since the previous sample (bit = player): the
        // keyboard drove the game. The host's own keys (F3, F11, ...) do not count unless controls.ini binds them.
        uint32_t boundKeyPlayers(uint32_t players)
        {
            auto pressed = [](const Bindings &bindings)
            {
                for (const Chord &chord : bindings)
                    for (const Element &element : chord)
                        if (element.source == Source::Keyboard && keyPressed(element.code))
                            return true;
                return false;
            };
            uint32_t mask = 0u;
            for (uint32_t player = 0; player < players; ++player)
            {
                const ActiveBindings &bindings = activeBindings(player, g_sampledLayers);
                bool any = false;
                for (const Bindings &list : bindings.buttons)
                    any = any || pressed(list);
                for (const Bindings &list : bindings.sticks)
                    any = any || pressed(list);
                if (any)
                    mask |= 1u << player;
            }
            return mask;
        }

        // ReUnite: which players a device drives, from their configured bindings ([Pad<n>] and every layer): bit n
        // of players[d] = player n binds controller SDL-d; pointer = the players that bind a mouse button or the wheel
        // (player 1 when none does: the mouse is player 1's, as the mouse camera is).
        struct DevicePlayers
        {
            std::array<uint32_t, ps2_host_gamepads::kMaxDevices> controller{};
            uint32_t pointer = 0u;
        };

        const DevicePlayers &devicePlayers()
        {
            static const DevicePlayers players = []
            {
                DevicePlayers result;
                for (uint32_t player = 0; player < kMaxPlayers; ++player)
                {
                    const PadConfig &config = padConfigs()[player];
                    auto scan = [&](const Bindings &bindings)
                    {
                        for (const Chord &chord : bindings)
                            for (const Element &element : chord)
                            {
                                if ((element.source == Source::PadButton || element.source == Source::PadAxis) &&
                                    element.device >= 0 && element.device < ps2_host_gamepads::kMaxDevices)
                                    result.controller[static_cast<size_t>(element.device)] |= 1u << player;
                                else if (element.source == Source::Pointer || element.source == Source::PointerWheel)
                                    result.pointer |= 1u << player;
                            }
                    };
                    if (!config.enabled)
                        continue;
                    for (const Bindings &bindings : config.buttons)
                        scan(bindings);
                    for (const Bindings &bindings : config.sticks)
                        scan(bindings);
                    for (const PadLayer &layer : config.layers)
                    {
                        for (const Bindings &bindings : layer.buttons)
                            scan(bindings);
                        for (const Bindings &bindings : layer.sticks)
                            scan(bindings);
                    }
                }
                if (result.pointer == 0u)
                    result.pointer = 1u;
                return result;
            }();
            return players;
        }

        // Per player: the device of its last deliberate input and how many it made (ps2x::input::lastDevice: sequence
        // << 8 | device), and the players with a connected controller (ps2x::input::controllerConnected). Written by
        // the window thread, read by any.
        std::array<std::atomic<uint64_t>, kMaxPlayers> g_deviceUse{};
        std::atomic<uint32_t> g_controllerPlayers{0u};
        // ReUnite (ps2x::input::controllerType): per player, 1 + the SDL device of its last deliberate controller
        // input (0: none yet); per device, kDevicePresent | its ControllerType while connected (0: not connected).
        // Written by the window thread, read by any.
        std::array<std::atomic<uint8_t>, kMaxPlayers> g_lastController{};
        std::array<std::atomic<uint8_t>, ps2_host_gamepads::kMaxDevices> g_deviceTypes{};
        constexpr uint8_t kDevicePresent = 0x80u;
        double g_deviceScroll = 0.0; // wheel movement short of a whole step, for the device facts (window thread)

        void noteDevice(uint32_t players, ps2x::input::Device device)
        {
            for (uint32_t player = 0; player < kMaxPlayers; ++player)
            {
                if ((players & (1u << player)) == 0u)
                    continue;
                const uint64_t sequence = (g_deviceUse[player].load(std::memory_order_relaxed) >> 8u) + 1u;
                g_deviceUse[player].store((sequence << 8u) | static_cast<uint64_t>(device), std::memory_order_relaxed);
            }
        }

        // The controllers with a button that went down, or a stick or trigger that went past half way, since the
        // previous sample (bit = SDL device).
        uint32_t controllerDevicesPressed()
        {
            namespace pads = ps2_host_gamepads;
            uint32_t pressed = 0u;
            for (int device = 0; device < pads::kMaxDevices; ++device)
            {
                uint64_t held = 0u;
                if (pads::connected(device))
                {
                    for (int button = 0; button < pads::ButtonCount; ++button)
                        if (pads::button(device, static_cast<pads::Button>(button)))
                            held |= 1ull << button;
                    for (int axis = 0; axis < pads::AxisCount; ++axis)
                    {
                        const float value = pads::axis(device, static_cast<pads::Axis>(axis));
                        if (value > 0.5f)
                            held |= 1ull << (pads::ButtonCount + 2 * axis);
                        else if (value < -0.5f)
                            held |= 1ull << (pads::ButtonCount + 2 * axis + 1);
                    }
                }
                uint64_t &previous = g_pointerSampler.controllerHeld[static_cast<size_t>(device)];
                if ((held & ~previous) != 0u)
                    pressed |= 1u << device;
                previous = held;
            }
            return pressed;
        }

        // Once per sample, after the pads' bindings for this sample are known. Nothing counts while a host UI (the
        // in-game menu, the F1 debugger) has the input, and the mouse counts nothing while the mouse camera holds it.
        void samplePointer(bool hostUi, uint32_t players)
        {
            PointerSampler &sampler = g_pointerSampler;
            std::array<uint32_t, ps2x::pointer::ButtonCount> presses{};
            std::array<uint32_t, ps2x::pointer::ButtonCount> releases{};
            double scroll = 0.0;
            if (g_pointerCallbacks)
            {
                presses = std::exchange(g_pendingPresses, {});
                releases = std::exchange(g_pendingReleases, {});
                scroll = std::exchange(g_pendingScroll, 0.0);
            }
            else
            {
                for (size_t i = 0; i < presses.size(); ++i)
                {
                    presses[i] = IsMouseButtonPressed(static_cast<int>(i)) ? 1u : 0u;
                    releases[i] = IsMouseButtonReleased(static_cast<int>(i)) ? 1u : 0u;
                }
                scroll = GetMouseWheelMoveV().y;
            }
            uint32_t held = 0u;
            for (size_t i = 0; i < presses.size(); ++i)
                if (IsMouseButtonDown(static_cast<int>(i)))
                    held |= 1u << i;
            // A move is the cursor changing place while the window stays put: the window moving or resizing under a still
            // mouse (F11, maximize) shifts its window position too, in that sample and the next.
            const Vector2 mouse = GetMousePosition();
            const Vector2 window = GetWindowPosition();
            const int width = GetScreenWidth();
            const int height = GetScreenHeight();
            const bool windowChanged = !sampler.started || window.x != sampler.window.x || window.y != sampler.window.y ||
                                       width != sampler.width || height != sampler.height;
            bool moved = !windowChanged && !sampler.windowChanged && (mouse.x != sampler.mouse.x || mouse.y != sampler.mouse.y);
            sampler.started = true;
            sampler.mouse = mouse;
            sampler.window = window;
            sampler.width = width;
            sampler.height = height;
            sampler.windowChanged = windowChanged;
            const uint32_t keyPlayers = boundKeyPlayers(players);
            const uint32_t controllerDevices = controllerDevicesPressed();
            const bool key = keyPlayers != 0u;
            const bool controller = controllerDevices != 0u;
            // ReUnite: the device each player used on purpose (mouse buttons and the wheel count also while the
            // mouse camera holds the mouse; motion never counts).
            g_deviceScroll = hostUi ? 0.0 : g_deviceScroll + scroll;
            const double deviceSteps = std::trunc(g_deviceScroll);
            g_deviceScroll -= deviceSteps;
            if (!hostUi)
            {
                bool mouse = deviceSteps != 0.0;
                for (const uint32_t count : presses)
                    mouse = mouse || count != 0u;
                const uint32_t playerMask = (1u << players) - 1u;
                noteDevice((keyPlayers | (mouse ? devicePlayers().pointer : 0u)) & playerMask, ps2x::input::Device::KeyboardMouse);
                uint32_t controllerPlayers = 0u;
                for (int device = 0; device < ps2_host_gamepads::kMaxDevices; ++device)
                    if ((controllerDevices & (1u << device)) != 0u)
                        controllerPlayers |= devicePlayers().controller[static_cast<size_t>(device)];
                noteDevice(controllerPlayers & playerMask, ps2x::input::Device::Controller);
                // ReUnite: the controller each of them used; of several in one sample, the lowest it binds.
                for (uint32_t player = 0; player < kMaxPlayers; ++player)
                {
                    if (((controllerPlayers & playerMask) & (1u << player)) == 0u)
                        continue;
                    for (int device = 0; device < ps2_host_gamepads::kMaxDevices; ++device)
                    {
                        if ((controllerDevices & (1u << device)) != 0u &&
                            (devicePlayers().controller[static_cast<size_t>(device)] & (1u << player)) != 0u)
                        {
                            g_lastController[player].store(static_cast<uint8_t>(device + 1), std::memory_order_relaxed);
                            break;
                        }
                    }
                }
            }
            if (hostUi || g_mouseLocked)
            {
                moved = false;
                presses = {};
                releases = {};
                scroll = 0.0;
                sampler.scroll = 0.0;
            }
            // Fractions of high-resolution wheels add up to whole steps.
            sampler.scroll += scroll;
            const double steps = std::trunc(sampler.scroll);
            sampler.scroll -= steps;
            float x = -1.0f, y = -1.0f;
            uint32_t displayWidth = 0u, displayHeight = 0u;
            pointerOnPicture(mouse, x, y, displayWidth, displayHeight);

            std::lock_guard<std::mutex> lock(g_pointerMutex);
            PointerTotals &totals = g_pointerTotals;
            totals.x = x;
            totals.y = y;
            totals.inside = x >= 0.0f;
            totals.displayWidth = displayWidth;
            totals.displayHeight = displayHeight;
            totals.focused = IsWindowFocused();
            totals.hostUi = hostUi;
            totals.held = hostUi ? 0u : held;
            if (hostUi)
                return;
            totals.moves += moved ? 1u : 0u;
            for (size_t i = 0; i < presses.size(); ++i)
            {
                totals.presses[i] += presses[i];
                totals.releases[i] += releases[i];
            }
            totals.wheel += static_cast<int64_t>(steps);
            totals.keyPresses += key ? 1u : 0u;
            totals.controllerPresses += controller ? 1u : 0u;
        }

        // The port's cursor request; a host UI and the mouse camera keep the cursor theirs. A hidden cursor is also held
        // in the window (ReUnite: GLFW's disabled cursor, raylib's DisableCursor, as the mouse camera does): the mouse
        // still clicks and scrolls for the game, but an unseen cursor no longer drifts off the window (or onto another
        // screen in fullscreen) where a click gives the focus away. GLFW lets it go while the window is not focused and
        // takes it back on focus; shown again, it starts at the window's centre (raylib's EnableCursor).
        void applyCursorRequest(bool hostUi)
        {
            if (g_mouseLocked)
                return; // the mouse camera has the cursor (DisableCursor)
            const bool hide = g_cursorHiddenRequest.load(std::memory_order_relaxed) && !hostUi;
            bool warped = false;
            if (hide && (!g_cursorHiddenHere || !IsCursorHidden()))
            {
                DisableCursor();
                warped = true;
            }
            else if (!hide && g_cursorHiddenHere && IsCursorHidden())
            {
                EnableCursor();
                warped = true;
            }
            // Both put the cursor at the centre: not a move of the player's (it would hover what lies there).
            if (warped && g_pointerSampler.started)
                g_pointerSampler.mouse = GetMousePosition();
            g_cursorHiddenHere = hide;
        }

        // The motors each player's DualShock 2 was told to run (IOP thread), played on the controllers its
        // LargeMotor/SmallMotor bindings name (window thread). small: on/off, as on the pad; large: 0-255.
        std::array<std::atomic<uint16_t>, kMaxPlayers> g_motors{};
        std::atomic<bool> g_blocked{false}; // the in-game menu has the input

        void updateVibration()
        {
            std::array<float, ps2_host_gamepads::kMaxDevices> large{};
            std::array<float, ps2_host_gamepads::kMaxDevices> small{};
            for (uint32_t player = 0; player < kMaxPlayers; ++player)
            {
                const uint16_t motors = g_motors[player].load(std::memory_order_relaxed);
                const PadConfig &config = padConfigs()[player];
                const float largeValue = static_cast<float>(motors >> 8u) / 255.0f * config.largeMotorScale;
                const float smallValue = (motors & 0xFFu) != 0u ? config.smallMotorScale : 0.0f;
                for (int device : config.largeMotor)
                    if (device >= 0 && device < ps2_host_gamepads::kMaxDevices)
                        large[static_cast<size_t>(device)] = std::max(large[static_cast<size_t>(device)], largeValue);
                for (int device : config.smallMotor)
                    if (device >= 0 && device < ps2_host_gamepads::kMaxDevices)
                        small[static_cast<size_t>(device)] = std::max(small[static_cast<size_t>(device)], smallValue);
            }
            for (int device = 0; device < ps2_host_gamepads::kMaxDevices; ++device)
                ps2_host_gamepads::setRumble(device, large[static_cast<size_t>(device)], small[static_cast<size_t>(device)]);
        }
    }

    void setRightStickInvertDefault(uint32_t axes)
    {
        g_invertRightDefault.store(axes, std::memory_order_relaxed);
    }

    void setMouseCameraEnabled(bool enabled)
    {
        g_mouseCameraEnabled.store(enabled, std::memory_order_relaxed);
    }

    void setFieldCounter(const std::atomic<uint64_t> *counter)
    {
        g_fieldCounter.store(counter);
    }

    uint32_t inputLayerBit(std::string_view name)
    {
        return layerBitFor(name);
    }

    void setActiveInputLayers(uint32_t layers)
    {
        g_activeLayers.store(layers, std::memory_order_relaxed);
    }

    void sample()
    {
        chainPointerCallbacks();
        ps2_host_gamepads::update();
        updateVibration();
        {
            uint32_t connected = 0u; // ReUnite: the players with a controller plugged in
            for (int device = 0; device < ps2_host_gamepads::kMaxDevices; ++device)
            {
                const bool present = ps2_host_gamepads::connected(device);
                if (present)
                    connected |= devicePlayers().controller[static_cast<size_t>(device)];
                // ReUnite: each device's kind while connected
                const uint8_t type = static_cast<uint8_t>(ps2_host_gamepads::controllerType(device));
                g_deviceTypes[static_cast<size_t>(device)].store(present ? static_cast<uint8_t>(kDevicePresent | type) : uint8_t{0u},
                                                                 std::memory_order_relaxed);
            }
            g_controllerPlayers.store(connected, std::memory_order_relaxed);
        }
        sampleMouse();
        ++g_sampleCount;
        const bool blocked = g_blocked.load(std::memory_order_relaxed);
        sampleKeyboard(blocked);
        updatePointerSuppression();
        updateWheel(blocked);
        const uint32_t layers = g_activeLayers.load(std::memory_order_relaxed);
        if (layers != g_sampledLayers)
        {
            latchLayerElements(g_sampledLayers ^ layers);
            g_sampledLayers = layers;
            std::cerr << "[input] binding layers: " << layerNames(layers) << std::endl;
        }
        std::erase_if(g_latched, [](const Element &element) { return rawElementValue(element) <= 0.0f; });
        // Only the players that have a (port, slot): 2 without a multitap, 5 with one, 8 with two.
        const uint32_t taps = multitapPorts();
        const uint32_t players = 2u + ((taps & 1u) ? 3u : 0u) + ((taps & 2u) ? 3u : 0u);
        // The pointer for the port, with this sample's bindings; the in-game menu and the F1 debugger keep the mouse.
        if (IsWindowReady())
        {
            const bool hostUi = blocked || GSPcsx2Backend::HostUiVisible();
            samplePointer(hostUi, players);
            applyCursorRequest(hostUi);
        }
        std::array<PadInputState, kMaxPlayers> state{};
        for (uint32_t player = 0; player < players; ++player)
        {
            state[player] = readPort(player);
            if (blocked)
            {
                PadInputState idle;
                idle.connected = state[player].connected;
                state[player] = idle;
            }
        }
        std::lock_guard<std::mutex> lock(g_mutex);
        g_state = state;
    }

    void setMouseStickEnabled(bool enabled)
    {
        g_mouseStickEnabled.store(enabled, std::memory_order_relaxed);
    }

    MouseCameraInput consumeMouseCameraInput()
    {
        MouseCameraInput input;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            input = g_mouseCameraInput;
            g_mouseCameraInput.x = 0.0f;
            g_mouseCameraInput.y = 0.0f;
            if (std::chrono::steady_clock::now() - g_mouseInputStart > std::chrono::milliseconds(100))
            {
                input.x = 0.0f;
                input.y = 0.0f;
            }
        }
        const uint32_t invert = rightStickInvert();
        input.x *= mouseSensitivity() * ((invert & kInvertRightX) != 0u ? -1.0f : 1.0f);
        input.y *= mouseSensitivity() * mouseVerticalSensitivity() * ((invert & kInvertRightY) != 0u ? -1.0f : 1.0f);
        return input;
    }

    void releaseMouse()
    {
        if (g_mouseLocked)
            EnableCursor();
        g_mouseLocked = false;
        g_ignoredMouseButton = -1;
        g_mouseMoved = false;
        recordMouseCameraInput({}, false);
    }

    void setBlocked(bool blocked)
    {
        g_blocked.store(blocked, std::memory_order_relaxed);
    }

    void setVibration(uint32_t port, uint32_t slot, uint8_t smallMotor, uint8_t largeMotor)
    {
        const int player = playerFor(port, slot);
        if (player < 0)
            return;
        const uint16_t motors = static_cast<uint16_t>((largeMotor << 8u) | (smallMotor != 0u ? 1u : 0u));
        const uint16_t previous = g_motors[static_cast<size_t>(player)].exchange(motors, std::memory_order_relaxed);
        static const bool log = [] { const char *v = std::getenv("PS2X_LOG_VIBRATION"); return v && *v && *v != '0'; }();
        if (log && previous != motors)
            std::cerr << "[input] player " << player + 1 << " vibration: small " << unsigned(smallMotor) << " large "
                      << unsigned(largeMotor) << std::endl;
    }

    namespace
    {
        // The port's default keyboard and mouse for player 1 (setDefaultHostBindings), set once before the input starts.
        std::vector<DefaultHostBinding> g_defaultHostBindings;
        std::vector<PadLayerSettings> g_defaultHostLayers;
    }

    std::vector<std::pair<std::string, std::string>> defaultPadSettings(uint32_t pad)
    {
        std::vector<std::pair<std::string, std::string>> settings{
            {"Type", "DualShock2"},
            {"InvertL", "0"},
            {"InvertR", "0"},
            {"Deadzone", "0"},
            {"AxisScale", "1.33"},
            {"ButtonDeadzone", "0"},
            {"LargeMotorScale", "1"},
            {"SmallMotorScale", "1"},
        };
        const std::string sdl = "SDL-" + std::to_string(pad) + "/";
        // Player 1 also has the keyboard and the mouse: the port's defaults for its game (setDefaultHostBindings), before
        // each input's controller binding.
        const bool keyboard = pad == 0u;
        auto add = [&](const char *key, const char *padElement)
        {
            if (keyboard)
                for (const DefaultHostBinding &host : g_defaultHostBindings)
                    if (host.key == key)
                        for (const std::string &binding : host.bindings)
                            settings.emplace_back(key, binding);
            settings.emplace_back(key, sdl + padElement);
        };
        add("Up", "DPadUp");
        add("Right", "DPadRight");
        add("Down", "DPadDown");
        add("Left", "DPadLeft");
        add("Triangle", "FaceNorth");
        add("Circle", "FaceEast");
        add("Cross", "FaceSouth");
        add("Square", "FaceWest");
        add("Select", "Back");
        add("Start", "Start");
        add("L1", "LeftShoulder");
        add("L2", "+LeftTrigger");
        add("R1", "RightShoulder");
        add("R2", "+RightTrigger");
        add("L3", "LeftStick");
        add("R3", "RightStick");
        add("LUp", "-LeftY");
        add("LRight", "+LeftX");
        add("LDown", "+LeftY");
        add("LLeft", "-LeftX");
        add("RUp", "-RightY");
        add("RRight", "+RightX");
        add("RDown", "+RightY");
        add("RLeft", "-RightX");
        settings.emplace_back("LargeMotor", sdl + "LargeMotor");
        settings.emplace_back("SmallMotor", sdl + "SmallMotor");
        return settings;
    }

    std::vector<PadLayerSettings> defaultPadLayers(uint32_t pad)
    {
        if (pad != 0u)
            return {};
        return g_defaultHostLayers;
    }

    void setDefaultHostBindings(std::vector<DefaultHostBinding> keys, std::vector<PadLayerSettings> layers)
    {
        g_defaultHostBindings = std::move(keys);
        g_defaultHostLayers = std::move(layers);
    }

    ps2x::iop::PadInputState padState(uint32_t port, uint32_t slot)
    {
        const int player = playerFor(port, slot);
        if (player < 0)
            return {};
        const std::atomic<uint64_t> *counter = g_fieldCounter.load();
        const uint64_t tick = counter ? counter->load() : 0u;
        PadInputState state;
        PortPress queued;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            state = g_state[static_cast<size_t>(player)];
            PortPresses &presses = g_portPresses[static_cast<size_t>(player)];
            if (g_blocked.load(std::memory_order_relaxed))
                presses = {}; // the in-game menu has the input: the port's presses are dropped
            else
                queued = portPress(presses, tick);
        }
        {
            const ScriptedInput scripted = player == 0 ? scriptedInput(tick) : playerScriptedInput(static_cast<uint32_t>(player), tick);
            if (scripted.active)
            {
                state.connected = true;
                state.buttons |= scripted.buttons;
                if (scripted.axes[0] != 0x80u)
                    state.leftX = scripted.axes[0];
                if (scripted.axes[1] != 0x80u)
                    state.leftY = scripted.axes[1];
                if (scripted.axes[2] != 0x80u)
                    state.rightX = scripted.axes[2];
                if (scripted.axes[3] != 0x80u)
                    state.rightY = scripted.axes[3];
                applyPressure(state);
            }
        }
        // The port's own presses, at full pressure (a stick all the way), whatever the window focus and the bindings.
        if (queued.buttons != 0u)
        {
            state.connected = true;
            state.buttons |= queued.buttons;
            for (const auto &[pressure, button] : kPressureButtons)
                if ((queued.buttons & button) != 0u)
                    state.pressure[static_cast<size_t>(pressure)] = 0xFFu;
        }
        switch (queued.stick)
        {
        case ps2x::pointer::Stick::LeftUp:
            state.leftY = 0x00u;
            break;
        case ps2x::pointer::Stick::LeftDown:
            state.leftY = 0xFFu;
            break;
        case ps2x::pointer::Stick::LeftLeft:
            state.leftX = 0x00u;
            break;
        case ps2x::pointer::Stick::LeftRight:
            state.leftX = 0xFFu;
            break;
        case ps2x::pointer::Stick::None:
            break;
        }
        if (queued.stick != ps2x::pointer::Stick::None)
            state.connected = true;
        // The port's hold of the right stick, in place of the bindings' and the script's.
        if (const uint32_t hold = g_rightStickHold[static_cast<size_t>(player)].load(std::memory_order_relaxed);
            (hold & kRightStickHeld) != 0u && !g_blocked.load(std::memory_order_relaxed))
        {
            state.connected = true;
            state.rightX = static_cast<uint8_t>(hold >> 8);
            state.rightY = static_cast<uint8_t>(hold);
        }
        return state;
    }

    void setHostPicture(float x, float y, float width, float height, uint32_t sourceWidth, uint32_t sourceHeight)
    {
        g_hostPicture = {x, y, width, height, sourceWidth, sourceHeight};
    }
}

ps2x::pointer::Frame ps2x::pointer::poll()
{
    using ps2_host_input::PointerTotals;
    static PointerTotals seen; // the totals the previous call handed out (g_pointerMutex)
    Frame frame;
    std::lock_guard<std::mutex> lock(ps2_host_input::g_pointerMutex);
    const PointerTotals &now = ps2_host_input::g_pointerTotals;
    frame.x = now.x;
    frame.y = now.y;
    frame.inside = now.inside;
    frame.displayWidth = now.displayWidth;
    frame.displayHeight = now.displayHeight;
    frame.focused = now.focused;
    frame.hostUi = now.hostUi;
    frame.held = now.held;
    frame.moved = now.moves != seen.moves;
    for (size_t i = 0; i < ButtonCount; ++i)
    {
        frame.presses[i] = static_cast<uint32_t>(now.presses[i] - seen.presses[i]);
        frame.releases[i] = static_cast<uint32_t>(now.releases[i] - seen.releases[i]);
    }
    frame.wheel = static_cast<int32_t>(now.wheel - seen.wheel);
    frame.keyboard = now.keyPresses != seen.keyPresses;
    frame.controller = now.controllerPresses != seen.controllerPresses;
    seen = now;
    return frame;
}

void ps2x::pointer::setCursorHidden(bool hidden) noexcept
{
    ps2_host_input::g_cursorHiddenRequest.store(hidden, std::memory_order_relaxed);
}

void ps2x::pointer::suppressBindings(uint32_t mask) noexcept
{
    ps2_host_input::g_pointerSuppressRequest.store(mask & kBindAll, std::memory_order_relaxed);
}

void ps2x::pointer::pressPadButtons(uint16_t buttons, uint32_t vblanks, uint32_t player, Stick stick)
{
    // Without the vblank counter (no GS yet) a hold would never end.
    if (player >= ps2_host_input::kMaxPlayers || (buttons == 0u && stick == Stick::None) || vblanks == 0u ||
        !ps2_host_input::g_fieldCounter.load() || ps2_host_input::g_blocked.load(std::memory_order_relaxed))
        return;
    std::lock_guard<std::mutex> lock(ps2_host_input::g_mutex);
    std::vector<ps2_host_input::PortPress> &queue = ps2_host_input::g_portPresses[player].queue;
    if (queue.size() < ps2_host_input::kMaxPortPresses)
        queue.push_back({buttons, stick, vblanks});
}

uint32_t ps2x::pointer::pendingPadPresses(uint32_t player)
{
    if (player >= ps2_host_input::kMaxPlayers)
        return 0u;
    std::lock_guard<std::mutex> lock(ps2_host_input::g_mutex);
    return static_cast<uint32_t>(ps2_host_input::g_portPresses[player].queue.size());
}

void ps2x::pointer::holdRightStick(uint32_t player, bool hold, float x, float y) noexcept
{
    if (player >= ps2_host_input::kMaxPlayers)
        return;
    const uint32_t value = hold ? ps2_host_input::kRightStickHeld | (static_cast<uint32_t>(ps2_host_input::axisToByte(x)) << 8) |
                                      ps2_host_input::axisToByte(y)
                                : 0u;
    ps2_host_input::g_rightStickHold[player].store(value, std::memory_order_relaxed);
}

void ps2x::keyboard::capture(bool on) noexcept
{
    ps2_host_input::g_textCapture.store(on, std::memory_order_relaxed);
}

bool ps2x::keyboard::next(Event &event)
{
    std::lock_guard<std::mutex> lock(ps2_host_input::g_typedMutex);
    if (ps2_host_input::g_typed.empty())
        return false;
    event = ps2_host_input::g_typed.front();
    ps2_host_input::g_typed.pop_front();
    return true;
}

void ps2x::keyboard::push(Key key, char character)
{
    ps2_host_input::pushTyped(key, character);
}

uint32_t ps2x::keyboard::held() noexcept
{
    return ps2_host_input::g_heldKeys.load(std::memory_order_relaxed);
}

uint32_t ps2x::keyboard::portKeyPresses() noexcept
{
    return ps2_host_input::g_portKeyPresses.load(std::memory_order_relaxed);
}

void ps2x::keyboard::pressPortKey() noexcept
{
    ps2_host_input::g_portKeyPresses.fetch_add(1u, std::memory_order_relaxed);
}

uint16_t ps2x::keyboard::padButtons(uint32_t player)
{
    if (player >= ps2_host_input::kMaxPlayers)
        return 0u;
    std::lock_guard<std::mutex> lock(ps2_host_input::g_mutex);
    return static_cast<uint16_t>(ps2_host_input::g_state[player].buttons);
}

ps2x::input::DeviceUse ps2x::input::lastDevice(uint32_t player)
{
    DeviceUse use;
    if (player >= ps2_host_input::kMaxPlayers)
        return use;
    const uint64_t value = ps2_host_input::g_deviceUse[player].load(std::memory_order_relaxed);
    use.device = static_cast<Device>(value & 0xFFu);
    use.sequence = value >> 8u;
    return use;
}

bool ps2x::input::controllerConnected(uint32_t player)
{
    return player < ps2_host_input::kMaxPlayers &&
           (ps2_host_input::g_controllerPlayers.load(std::memory_order_relaxed) & (1u << player)) != 0u;
}

ps2x::input::ControllerType ps2x::input::controllerType(uint32_t player)
{
    using namespace ps2_host_input;
    if (player >= kMaxPlayers)
        return ControllerType::Unknown;
    auto connectedType = [](int device, ControllerType &type)
    {
        const uint8_t value = g_deviceTypes[static_cast<size_t>(device)].load(std::memory_order_relaxed);
        type = static_cast<ControllerType>(value & static_cast<uint8_t>(~kDevicePresent));
        return (value & kDevicePresent) != 0u;
    };
    ControllerType type = ControllerType::Unknown;
    // The controller of the player's last deliberate controller input while it is connected, else (none yet, or it
    // has gone) the connected one with the lowest SDL-<n> the player's bindings name.
    const uint8_t last = g_lastController[player].load(std::memory_order_relaxed);
    if (last != 0u && connectedType(last - 1, type))
        return type;
    for (int device = 0; device < ps2_host_gamepads::kMaxDevices; ++device)
        if ((devicePlayers().controller[static_cast<size_t>(device)] & (1u << player)) != 0u && connectedType(device, type))
            return type;
    return ControllerType::Unknown;
}

namespace
{
    // What boundInputs and boundStickInputs give: the chords `select` picks from each active layer (the last one first,
    // as activeBindings keeps them) and from the player's [Pad<n>] section, those a later layer took over and those of
    // the other kind of device left out.
    template <typename Select>
    std::vector<std::vector<std::string>> boundChords(uint32_t player, uint32_t layers, ps2x::input::Inputs which, Select select)
    {
        using namespace ps2_host_input;
        std::vector<std::vector<std::string>> inputs;
        if (player >= kMaxPlayers)
            return inputs;
        const PadConfig &config = padConfigs()[player];
        const std::vector<const PadLayer *> on = layersOn(config, layers);
        const bool controller = which == ps2x::input::Inputs::Controller;
        auto add = [&](const Chord &chord)
        {
            std::vector<std::string> names;
            for (const Element &element : chord)
            {
                if ((element.source == Source::PadButton || element.source == Source::PadAxis) != controller)
                    return; // a binding of the other kind, or a chord of both
                names.push_back(elementName(element));
            }
            if (!names.empty())
                inputs.push_back(std::move(names));
        };
        for (size_t i = on.size(); i-- > 0u;)
            for (const Chord &chord : select(on[i]->buttons, on[i]->sticks))
                if (!ownedFrom(on, i + 1u, chord))
                    add(chord);
        for (const Chord &chord : select(config.buttons, config.sticks))
            if (!ownedFrom(on, 0u, chord))
                add(chord);
        return inputs;
    }
}

std::vector<std::vector<std::string>> ps2x::input::boundInputs(uint32_t player, uint16_t padButton, uint32_t layers,
                                                               Inputs which)
{
    using namespace ps2_host_input;
    size_t index = kPadButtonKeys.size();
    for (size_t i = 0; i < kPadButtonKeys.size(); ++i)
        if (kPadButtonKeys[i].second == padButton)
            index = i;
    if (index == kPadButtonKeys.size())
        return {};
    return boundChords(player, layers, which, [index](const auto &buttons, const auto &) -> const auto & { return buttons[index]; });
}

std::vector<std::vector<std::string>> ps2x::input::boundStickInputs(uint32_t player, StickDirection direction, uint32_t layers,
                                                                    Inputs which)
{
    using namespace ps2_host_input;
    const size_t index = static_cast<size_t>(direction);
    if (index >= StickHalfCount)
        return {};
    return boundChords(player, layers, which, [index](const auto &, const auto &sticks) -> const auto & { return sticks[index]; });
}
