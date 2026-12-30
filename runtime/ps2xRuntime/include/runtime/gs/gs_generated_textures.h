// Added by ReUnite (2026-11-05): a port's own art drawn into rectangles of one of the game's textures, through PCSX2's GS
// ("generated replacements"; thirdparty/pcsx2-gs/include/pcsx2gs_api.h). Its own header so
// that changing it does not rebuild the generated code.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ps2x::gs
{
    // A rectangle of the PS2 texture, in its texels.
    struct GeneratedRect
    {
        uint32_t x = 0u;
        uint32_t y = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
    };

    // The image a composition is made over, read-only, as it is before any rectangle is drawn: the texture pack's
    // image, or the game's texture scaled up; 8-bit RGBA with the GS's alpha (0x80 = opaque). Same layout as
    // pcsx2gs_api.h's Pcsx2GsComposeBase.
    struct GeneratedBase
    {
        const uint8_t *rgba = nullptr;
        uint32_t width = 0u;
        uint32_t height = 0u;
        uint32_t pitch = 0u;  // bytes per row
        double scaleX = 1.0;  // pixels per texel of the PS2 texture
        double scaleY = 1.0;
        uint32_t cellX = 0u;  // where the rectangle being drawn lies in it, in its pixels
        uint32_t cellY = 0u;
    };

    // Draws rectangle `index` of composition `variant` into rgba: width x height pixels (the rectangle at the
    // composition's scale), 8-bit RGBA, straight alpha, 255 = opaque, cleared to transparent. Returns true when it drew;
    // false keeps the texture's own texels there. Called on a worker thread of the GS library. flags: kGeneratedPackBase
    // when the composition is over a texture pack's image (else over the game's own texture scaled up),
    // kGeneratedLinear when the game samples the texture with bilinear filtering. base: the image it is composed over
    // (null when there is none, e.g. a preview drawn outside the GS).
    constexpr uint32_t kGeneratedPackBase = 1u << 0;
    constexpr uint32_t kGeneratedLinear = 1u << 1;
    using DrawGeneratedRect = int (*)(void *user, uint32_t index, uint32_t variant, uint8_t *rgba, uint32_t width, uint32_t height,
                                      uint32_t pitch, uint32_t flags, const GeneratedBase *base);

    // Registers a texture by its PCSX2 replacement name (as the texture dumps name it, without the extension) and the
    // rectangles the port draws over it, in `variants` compositions. The GS composes them once, the first time the
    // game uses the texture (over the replacement pack's image when a pack has one), and draws with the selected one
    // from then on. Call it at start-up, before the GS opens: the registrations are handed to PCSX2's GS when it opens.
    // False when PCSX2's GS is not the renderer, its library does not have generated replacements, or the GS is already
    // open. Any thread.
    bool addGeneratedTexture(const std::string &name, const std::vector<GeneratedRect> &rects, uint32_t variants, DrawGeneratedRect draw,
                             void *user);

    // The composition the GS draws the named texture with (variant 0 until set; any time, also before the GS opens;
    // in effect from the next vsync). Any thread.
    void setGeneratedVariant(const std::string &name, uint32_t variant);

    // The GS draws with the named texture's composition (also after a renderer restart). Any thread.
    [[nodiscard]] bool generatedTextureLive(const std::string &name);

    // The variant the GS draws the named texture with (or creates at the texture's next use), -1 before it is composed
    // or without the library's support. What points into the texture changes with the variant only once this
    // reports it. Any thread.
    [[nodiscard]] int generatedVariantInUse(const std::string &name);
}
