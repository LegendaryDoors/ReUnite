// Modified by ReUnite (2026-11-05): each controller's kind from SDL_GetGamepadType (logged when it is added) and SDL virtual gamepads with a real controller's USB ids for tests (PS2X_SDL_VIRTUAL_PADS, ps2x::input::setVirtualPadInput).
#include "ps2_host_gamepads.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string_view>

#if defined(PS2X_HAS_SDL3)
#include <SDL3/SDL.h>
#endif

namespace ps2_host_gamepads
{
    namespace
    {
        extern "C"
        {
            struct GlfwGamepadState
            {
                unsigned char buttons[15];
                float axes[6];
            };
            int glfwJoystickIsGamepad(int jid);
            int glfwGetGamepadState(int jid, GlfwGamepadState *state);
            const char *glfwGetGamepadName(int jid);
        }

        bool sdlRequested()
        {
            static const bool requested = []
            {
                const char *v = std::getenv("PS2X_SDL_INPUT");
                return !(v && (std::strcmp(v, "0") == 0 || std::strcmp(v, "false") == 0));
            }();
            return requested;
        }

        struct Motors
        {
            uint16_t large = 0u;
            uint16_t small = 0u;
            bool operator==(const Motors &) const = default;
        };

        struct Device
        {
#if defined(PS2X_HAS_SDL3)
            SDL_Gamepad *gamepad = nullptr;
            SDL_JoystickID id = 0;
#endif
            std::string name;
            ps2x::input::ControllerType type = ps2x::input::ControllerType::Unknown;
            Motors wanted;
            Motors sent;
            std::chrono::steady_clock::time_point sentAt;
        };

        std::array<Device, kMaxDevices> g_devices;
        bool g_sdl = false; // SDL is open and owns the devices; false = GLFW's gamepads

        // The GLFW gamepad button for each Button (-1: GLFW has no such button).
        constexpr std::array<int, ButtonCount> kGlfwButtons{0, 1, 2, 3, 6, 8, 7, 9, 10, 4, 5, 11, 13, 14, 12, -1, -1, -1, -1, -1, -1};

#if defined(PS2X_HAS_SDL3)
        static_assert(SDL_GAMEPAD_BUTTON_SOUTH == South && SDL_GAMEPAD_BUTTON_DPAD_RIGHT == DPadRight &&
                      SDL_GAMEPAD_BUTTON_TOUCHPAD == Touchpad && SDL_GAMEPAD_AXIS_RIGHT_TRIGGER == RightTrigger);

        // ReUnite: SDL's gamepad types grouped by their button labels (runtime/ps2_input_device.h).
        ps2x::input::ControllerType controllerTypeOf(SDL_GamepadType type)
        {
            using ps2x::input::ControllerType;
            switch (type)
            {
            case SDL_GAMEPAD_TYPE_XBOX360:
            case SDL_GAMEPAD_TYPE_XBOXONE:
                return ControllerType::Xbox;
            case SDL_GAMEPAD_TYPE_PS3:
            case SDL_GAMEPAD_TYPE_PS4:
            case SDL_GAMEPAD_TYPE_PS5:
                return ControllerType::PlayStation;
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
                return ControllerType::Nintendo;
            case SDL_GAMEPAD_TYPE_GAMECUBE:
                return ControllerType::GameCube;
            default: // SDL_GAMEPAD_TYPE_STANDARD, SDL_GAMEPAD_TYPE_UNKNOWN
                return ControllerType::Unknown;
            }
        }

        const char *controllerTypeName(ps2x::input::ControllerType type)
        {
            switch (type)
            {
            case ps2x::input::ControllerType::PlayStation:
                return "PlayStation";
            case ps2x::input::ControllerType::Xbox:
                return "Xbox";
            case ps2x::input::ControllerType::Nintendo:
                return "Nintendo";
            case ps2x::input::ControllerType::GameCube:
                return "GameCube";
            default:
                return "Unknown";
            }
        }

        // ReUnite, PS2X_SDL_VIRTUAL_PADS: SDL virtual gamepads with a real controller's USB vendor/product id, from
        // which SDL types them (SDL 3.4.10: a virtual joystick's GUID keeps the ids, SDL_GetGamepadType falls back to
        // SDL_GetGamepadTypeFromGUID → SDL_GetGamepadTypeFromVIDPID in SDL_joystick.c, as the generated mapping of a
        // virtual gamepad has no "type:" field): the Xbox Series X controller (controller_list.h:
        // k_eControllerType_XBoxOneController → XBOXONE), the DualSense (k_eControllerType_PS5Controller → PS5), the
        // Switch Pro controller (k_eControllerType_SwitchProController → NINTENDO_SWITCH_PRO) and the Wii U GameCube
        // adapter (initial_gamecube_devices → GAMECUBE).
        struct VirtualPadKind
        {
            std::string_view key;
            const char *name;
            Uint16 vendor;
            Uint16 product;
        };
        constexpr std::array<VirtualPadKind, 4> kVirtualPadKinds{{
            {"xbox", "ReUnite virtual Xbox", 0x045Eu, 0x0B12u},
            {"playstation", "ReUnite virtual PlayStation", 0x054Cu, 0x0CE6u},
            {"nintendo", "ReUnite virtual Nintendo", 0x057Eu, 0x2009u},
            {"gamecube", "ReUnite virtual GameCube", 0x057Eu, 0x0337u},
        }};
        // ps2x::input::setVirtualPadInput's names, in SDL_GamepadButton / SDL_GamepadAxis order.
        constexpr std::array<std::string_view, DPadRight + 1> kVirtualButtonNames{
            "south", "east", "west", "north", "back", "guide", "start", "leftstick", "rightstick", "leftshoulder",
            "rightshoulder", "dpadup", "dpaddown", "dpadleft", "dpadright"};
        constexpr std::array<std::string_view, AxisCount> kVirtualAxisNames{
            "leftx", "lefty", "rightx", "righty", "lefttrigger", "righttrigger"};

        std::vector<SDL_JoystickID> g_virtualPads; // attached by attachVirtualPads (window thread)
        // Per slot: the instance id of the virtual pad there (0: none), for setVirtualPadInput on any thread.
        std::array<std::atomic<SDL_JoystickID>, kMaxDevices> g_virtualSlots{};

        // setVirtualPadInput (any thread) queues; update() applies on the window thread, where g_devices' gamepads are
        // opened and closed (SDL's joystick calls lock by themselves, the gamepad handles here do not).
        struct VirtualInput
        {
            SDL_JoystickID id = 0;
            bool button = true;
            int index = 0;
            Sint16 value = 0; // button: 0 up, else down
        };
        std::mutex g_virtualMutex;
        std::vector<VirtualInput> g_virtualInputs;

        void attachVirtualPads()
        {
            const char *list = std::getenv("PS2X_SDL_VIRTUAL_PADS");
            if (!list)
                return;
            std::string_view rest(list);
            while (!rest.empty())
            {
                const size_t comma = rest.find(',');
                std::string key(rest.substr(0, comma));
                rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1u);
                std::erase_if(key, [](char ch) { return std::isspace(static_cast<unsigned char>(ch)) != 0; });
                for (char &ch : key)
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (key.empty())
                    continue;
                const auto kind = std::find_if(kVirtualPadKinds.begin(), kVirtualPadKinds.end(),
                                               [&](const VirtualPadKind &k) { return k.key == key; });
                if (kind == kVirtualPadKinds.end())
                {
                    std::cerr << "[input] PS2X_SDL_VIRTUAL_PADS: no controller kind \"" << key
                              << "\" (xbox, playstation, nintendo, gamecube)" << std::endl;
                    continue;
                }
                // button_mask and axis_mask 0: SDL takes the first nbuttons buttons and naxes axes in SDL_GamepadButton
                // and SDL_GamepadAxis order (SDL_JoystickAttachVirtualInner, VIRTUAL_JoystickGetGamepadMapping), so
                // virtual button i is SDL_GamepadButton i and virtual axis i SDL_GamepadAxis i.
                SDL_VirtualJoystickDesc desc;
                SDL_INIT_INTERFACE(&desc);
                desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
                desc.vendor_id = kind->vendor;
                desc.product_id = kind->product;
                desc.naxes = AxisCount;
                desc.nbuttons = DPadRight + 1;
                desc.name = kind->name;
                const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
                if (id == 0)
                {
                    std::cerr << "[input] could not attach " << kind->name << ": " << SDL_GetError() << std::endl;
                    continue;
                }
                g_virtualPads.push_back(id);
                std::cerr << "[input] attached " << kind->name << " (PS2X_SDL_VIRTUAL_PADS)" << std::endl;
            }
        }

        // In queue order, at most one change per input and update: a press and its release queued between two samples
        // still give one sample with the input down (SDL's virtual joystick reports the state it has at its update).
        void applyVirtualInputs()
        {
            std::vector<VirtualInput> pending;
            {
                std::lock_guard<std::mutex> lock(g_virtualMutex);
                if (g_virtualInputs.empty())
                    return;
                pending.swap(g_virtualInputs);
            }
            size_t applied = 0u;
            for (; applied < pending.size(); ++applied)
            {
                const VirtualInput &input = pending[applied];
                const bool again = std::any_of(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(applied),
                                               [&](const VirtualInput &earlier)
                                               {
                                                   return earlier.id == input.id && earlier.button == input.button &&
                                                          earlier.index == input.index;
                                               });
                if (again)
                    break;
                SDL_Joystick *joystick = nullptr;
                for (const Device &device : g_devices)
                    if (device.gamepad && device.id == input.id)
                        joystick = SDL_GetGamepadJoystick(device.gamepad);
                if (!joystick)
                    continue; // the pad has gone
                const bool done = input.button ? SDL_SetJoystickVirtualButton(joystick, input.index, input.value != 0)
                                               : SDL_SetJoystickVirtualAxis(joystick, input.index, input.value);
                if (!done)
                    std::cerr << "[input] virtual controller input: " << SDL_GetError() << std::endl;
            }
            if (applied < pending.size())
            {
                std::lock_guard<std::mutex> lock(g_virtualMutex);
                g_virtualInputs.insert(g_virtualInputs.begin(), pending.begin() + static_cast<std::ptrdiff_t>(applied),
                                       pending.end());
            }
        }

        // Like PCSX2's SDLInputSource: the player index SDL gives the controller (an Xbox controller's XInput number)
        // when it is free, else the lowest free number.
        void addGamepad(SDL_JoystickID id)
        {
            for (const Device &device : g_devices)
                if (device.gamepad && device.id == id)
                    return;
            SDL_Gamepad *gamepad = SDL_OpenGamepad(id);
            if (!gamepad)
            {
                std::cerr << "[input] could not open controller " << id << ": " << SDL_GetError() << std::endl;
                return;
            }
            int slot = SDL_GetGamepadPlayerIndex(gamepad);
            if (slot < 0 || slot >= kMaxDevices || g_devices[static_cast<size_t>(slot)].gamepad)
            {
                slot = -1;
                for (int i = 0; i < kMaxDevices && slot < 0; ++i)
                    if (!g_devices[static_cast<size_t>(i)].gamepad)
                        slot = i;
            }
            if (slot < 0)
            {
                SDL_CloseGamepad(gamepad);
                return;
            }
            Device &device = g_devices[static_cast<size_t>(slot)];
            device = Device{};
            device.gamepad = gamepad;
            device.id = id;
            const char *name = SDL_GetGamepadName(gamepad);
            device.name = name ? name : "Controller";
            device.type = controllerTypeOf(SDL_GetGamepadType(gamepad));
            const bool isVirtual = std::find(g_virtualPads.begin(), g_virtualPads.end(), id) != g_virtualPads.end();
            g_virtualSlots[static_cast<size_t>(slot)].store(isVirtual ? id : 0u);
            std::cerr << "[input] SDL-" << slot << ": " << device.name << " (" << controllerTypeName(device.type) << ")"
                      << std::endl;
        }

        void removeGamepad(SDL_JoystickID id)
        {
            for (size_t i = 0; i < g_devices.size(); ++i)
            {
                Device &device = g_devices[i];
                if (device.gamepad && device.id == id)
                {
                    std::cerr << "[input] SDL-" << i << " disconnected: " << device.name << std::endl;
                    g_virtualSlots[i].store(0u);
                    SDL_CloseGamepad(device.gamepad);
                    device = Device{};
                }
            }
        }

        bool openSdl()
        {
            // SDL has no window of its own here (the window is raylib's), so it must read controllers in the
            // background; it must not take over Ctrl+C in the console either.
            SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
            SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
            if (!SDL_Init(SDL_INIT_GAMEPAD))
            {
                std::cerr << "[input] SDL could not start (" << SDL_GetError() << "); using GLFW's gamepads" << std::endl;
                return false;
            }
            std::cerr << "[input] controllers through SDL " << SDL_MAJOR_VERSION << "." << SDL_MINOR_VERSION << "."
                      << SDL_MICRO_VERSION << std::endl;
            // They arrive as SDL_EVENT_GAMEPAD_ADDED, after the controllers SDL_Init found. SDL is never shut down here
            // (no SDL_Quit), so they stay attached until the process ends.
            attachVirtualPads();
            return true;
        }

        void updateRumble()
        {
            constexpr auto kRefresh = std::chrono::milliseconds(500);
            constexpr uint32_t kDurationMs = 1000u; // stops by itself if the game stops sending
            const auto now = std::chrono::steady_clock::now();
            for (Device &device : g_devices)
            {
                if (!device.gamepad)
                    continue;
                const bool running = device.wanted.large != 0u || device.wanted.small != 0u;
                if (device.wanted == device.sent && !(running && now - device.sentAt >= kRefresh))
                    continue;
                SDL_RumbleGamepad(device.gamepad, device.wanted.large, device.wanted.small, running ? kDurationMs : 0u);
                device.sent = device.wanted;
                device.sentAt = now;
            }
        }
#endif

        void updateGlfwNames()
        {
            for (int i = 0; i < kMaxDevices; ++i)
            {
                Device &device = g_devices[static_cast<size_t>(i)];
                const bool present = glfwJoystickIsGamepad(i) != 0;
                if (present && device.name.empty())
                {
                    const char *name = glfwGetGamepadName(i);
                    device.name = name ? name : "Controller";
                    std::cerr << "[input] SDL-" << i << " (GLFW gamepad " << i << "): " << device.name << std::endl;
                }
                else if (!present && !device.name.empty())
                {
                    std::cerr << "[input] SDL-" << i << " disconnected: " << device.name << std::endl;
                    device.name.clear();
                }
            }
        }
    }

    void update()
    {
        static const bool started = []
        {
#if defined(PS2X_HAS_SDL3)
            if (sdlRequested())
                g_sdl = openSdl();
#else
            if (sdlRequested())
                std::cerr << "[input] built without SDL3; using GLFW's gamepads" << std::endl;
#endif
            if (!g_sdl)
                std::cerr << "[input] controllers through GLFW (no vibration)" << std::endl;
            return true;
        }();
        (void)started;
#if defined(PS2X_HAS_SDL3)
        if (g_sdl)
        {
            applyVirtualInputs(); // before SDL_PollEvent, whose joystick update reads them
            SDL_Event event;
            while (SDL_PollEvent(&event))
            {
                if (event.type == SDL_EVENT_GAMEPAD_ADDED)
                    addGamepad(event.gdevice.which);
                else if (event.type == SDL_EVENT_GAMEPAD_REMOVED)
                    removeGamepad(event.gdevice.which);
            }
            updateRumble();
            return;
        }
#endif
        static auto lastScan = std::chrono::steady_clock::time_point{};
        const auto now = std::chrono::steady_clock::now();
        if (now - lastScan >= std::chrono::seconds(1))
        {
            lastScan = now;
            updateGlfwNames();
        }
    }

    bool connected(int device)
    {
        if (device < 0 || device >= kMaxDevices)
            return false;
#if defined(PS2X_HAS_SDL3)
        if (g_sdl)
            return g_devices[static_cast<size_t>(device)].gamepad != nullptr;
#endif
        return glfwJoystickIsGamepad(device) != 0;
    }

    bool button(int device, Button button)
    {
        if (device < 0 || device >= kMaxDevices || button < 0 || button >= ButtonCount)
            return false;
#if defined(PS2X_HAS_SDL3)
        if (g_sdl)
        {
            SDL_Gamepad *gamepad = g_devices[static_cast<size_t>(device)].gamepad;
            return gamepad && SDL_GetGamepadButton(gamepad, static_cast<SDL_GamepadButton>(button));
        }
#endif
        const int glfw = kGlfwButtons[static_cast<size_t>(button)];
        GlfwGamepadState state{};
        return glfw >= 0 && glfwGetGamepadState(device, &state) && state.buttons[glfw] != 0u;
    }

    float axis(int device, Axis axis)
    {
        if (device < 0 || device >= kMaxDevices || axis < 0 || axis >= AxisCount)
            return 0.0f;
        const bool trigger = axis == LeftTrigger || axis == RightTrigger;
#if defined(PS2X_HAS_SDL3)
        if (g_sdl)
        {
            SDL_Gamepad *gamepad = g_devices[static_cast<size_t>(device)].gamepad;
            if (!gamepad)
                return 0.0f;
            const float value = static_cast<float>(SDL_GetGamepadAxis(gamepad, static_cast<SDL_GamepadAxis>(axis))) / 32767.0f;
            return std::clamp(value, trigger ? 0.0f : -1.0f, 1.0f);
        }
#endif
        GlfwGamepadState state{};
        if (!glfwGetGamepadState(device, &state))
            return 0.0f;
        const float value = state.axes[axis];
        return trigger ? std::clamp((value + 1.0f) * 0.5f, 0.0f, 1.0f) : std::clamp(value, -1.0f, 1.0f);
    }

    ps2x::input::ControllerType controllerType(int device)
    {
#if defined(PS2X_HAS_SDL3)
        if (g_sdl && device >= 0 && device < kMaxDevices && g_devices[static_cast<size_t>(device)].gamepad)
            return g_devices[static_cast<size_t>(device)].type;
#else
        (void)device;
#endif
        return ps2x::input::ControllerType::Unknown; // GLFW's gamepads have no type
    }

    void setRumble(int device, float large, float small)
    {
        if (device < 0 || device >= kMaxDevices)
            return;
        auto motor = [](float value)
        { return static_cast<uint16_t>(std::clamp(value, 0.0f, 1.0f) * 65535.0f + 0.5f); };
        g_devices[static_cast<size_t>(device)].wanted = {motor(large), motor(small)};
    }

    std::vector<DeviceInfo> devices()
    {
        std::vector<DeviceInfo> list;
        for (int i = 0; i < kMaxDevices; ++i)
            if (connected(i))
                list.push_back({i, g_devices[static_cast<size_t>(i)].name});
        return list;
    }
}

bool ps2x::input::setVirtualPadInput(int slot, std::string_view input, bool down)
{
#if defined(PS2X_HAS_SDL3)
    using namespace ps2_host_gamepads;
    if (slot < 0 || slot >= kMaxDevices)
        return false;
    const SDL_JoystickID id = g_virtualSlots[static_cast<size_t>(slot)].load();
    if (id == 0)
        return false;
    std::string name(input);
    for (char &ch : name)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    VirtualInput change;
    change.id = id;
    const auto button = std::find(kVirtualButtonNames.begin(), kVirtualButtonNames.end(), name);
    const auto axis = std::find(kVirtualAxisNames.begin(), kVirtualAxisNames.end(), name);
    if (button != kVirtualButtonNames.end())
    {
        change.button = true;
        change.index = static_cast<int>(button - kVirtualButtonNames.begin());
        change.value = down ? 1 : 0;
    }
    else if (axis != kVirtualAxisNames.end())
    {
        change.button = false;
        change.index = static_cast<int>(axis - kVirtualAxisNames.begin());
        // A trigger rests at SDL_JOYSTICK_AXIS_MIN: SDL starts a virtual joystick's triggers there and maps the
        // axis' whole range to the gamepad trigger's 0..32767, so 0 would be a trigger pressed half way.
        const bool trigger = change.index == LeftTrigger || change.index == RightTrigger;
        change.value = static_cast<Sint16>(down ? SDL_JOYSTICK_AXIS_MAX : (trigger ? SDL_JOYSTICK_AXIS_MIN : 0));
    }
    else
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(g_virtualMutex);
    g_virtualInputs.push_back(change);
    return true;
#else
    (void)slot;
    (void)input;
    (void)down;
    return false;
#endif
}
