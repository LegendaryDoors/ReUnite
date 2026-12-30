// Modified by ReUnite (2026-10-30): binding layers (defaultPadLayers, inputLayerBit, setActiveInputLayers).
// Modified by ReUnite (2026-11-25): a port's default keyboard and mouse (setDefaultHostBindings).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ps2_host_input
{
    constexpr uint32_t kInvertRightX = 1u;
    constexpr uint32_t kInvertRightY = 2u;

    struct MouseCameraInput
    {
        float x = 0.0f;
        float y = 0.0f;
        bool active = false;
    };

    void setRightStickInvertDefault(uint32_t axes);
    void setMouseCameraEnabled(bool enabled);
    void setMouseStickEnabled(bool enabled);
    [[nodiscard]] MouseCameraInput consumeMouseCameraInput();

    // Controller pad (0-based) settings when controls.ini has no [Pad<pad+1>] section: PCSX2's [PadN] keys in file
    // order, a key repeated once per binding. urban.exe writes controls.ini with them.
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> defaultPadSettings(uint32_t pad);

    // Binding layers: a [Pad<n>:<Layer>] section of controls.ini lists buttons and stick directions like [Pad<n>].
    // While the port switches the layer on, every key, button or direction it names does only what the layer says
    // (of the active layers, the last one in the file that names it decides); the rest keeps its [Pad<n>] binding. A
    // key held when its layer switches counts as released until it is let go.
    struct PadLayerSettings
    {
        std::string name;
        std::vector<std::pair<std::string, std::string>> settings; // as defaultPadSettings
    };
    // The layers a pad gets when controls.ini has neither [Pad<pad+1>] nor any [Pad<pad+1>:<Layer>] section.
    [[nodiscard]] std::vector<PadLayerSettings> defaultPadLayers(uint32_t pad);

    // A port's default keyboard and mouse for player 1, which follow its game's own controls: the host inputs each PS2
    // input takes ("Cross" -> "Keyboard/Space", "Pointer-0/LeftButton": PCSX2's [PadN] keys and binding names, in the
    // order given) and its binding layers. defaultPadSettings(0) lists them before each input's controller binding and
    // defaultPadLayers(0) returns the layers; without a call, player 1 has the controller bindings only. Call before
    // controls.ini is written or read and before the input starts.
    struct DefaultHostBinding
    {
        std::string key;
        std::vector<std::string> bindings;
    };
    void setDefaultHostBindings(std::vector<DefaultHostBinding> keys, std::vector<PadLayerSettings> layers);
    // The bit of a layer name (any case; the same name always gets the same bit; 0 past 32 names).
    [[nodiscard]] uint32_t inputLayerBit(std::string_view name);
    // The layers in effect (bits from inputLayerBit); any thread, applied at the next input sample.
    void setActiveInputLayers(uint32_t layers);
}
