// ReUnite, GPL-3.0. See launcher_draw.h; every function names the mockup.py function
// it ports.
#include "launcher/launcher_draw.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

// raylib's own stb_truetype (raylib/src/external), compiled here with internal linkage as raylib's is: the advances of
// Segoe UI's glyphs (see Painter::uiFace).
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "external/stb_truetype.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace reunite::launcher::ui
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        int roundi(double value)
        {
            return static_cast<int>(pyRound(value));
        }

        // A colour for premultiplied blending: what Pillow's tinted() does to a straight colour, times alpha.
        Color premultiplied(Color c, double alpha = 1.0)
        {
            const double a = alpha * c.a / 255.0;
            return {static_cast<unsigned char>(std::lround(c.r * a)), static_cast<unsigned char>(std::lround(c.g * a)),
                    static_cast<unsigned char>(std::lround(c.b * a)), static_cast<unsigned char>(std::lround(255.0 * a))};
        }

        float f32(double value)
        {
            return static_cast<float>(value);
        }

        Rectangle rectOf(double x, double y, double w, double h)
        {
            return {f32(x), f32(y), f32(w), f32(h)};
        }

        // Pillow's resampling filters (Imaging/Resample.c) and its coefficient layout, for what the mockup resizes on the
        // CPU: the keycaps (drawn 4x, reduced with LANCZOS).
        struct Filter
        {
            double support;
            double (*weight)(double);
        };

        double sinc(double x)
        {
            if (x == 0.0)
                return 1.0;
            x *= kPi;
            return std::sin(x) / x;
        }

        double lanczos(double x)
        {
            return (x > -3.0 && x < 3.0) ? sinc(x) * sinc(x / 3.0) : 0.0;
        }

        constexpr Filter kLanczos{3.0, lanczos};

        double triangle(double x)
        {
            x = std::fabs(x);
            return x < 1.0 ? 1.0 - x : 0.0;
        }

        constexpr Filter kBilinear{1.0, triangle};

        // Pillow's bicubic_filter (a = -0.5).
        double cubic(double x)
        {
            constexpr double a = -0.5;
            x = std::fabs(x);
            if (x < 1.0)
                return ((a + 2.0) * x - (a + 3.0)) * x * x + 1.0;
            if (x < 2.0)
                return (((x - 5.0) * x + 8.0) * x - 4.0) * a;
            return 0.0;
        }

        constexpr Filter kBicubic{2.0, cubic};

        // One pass of Pillow's resampling along rows (horizontal) or columns, premultiplied RGBA floats.
        std::vector<float> resamplePass(const std::vector<float> &in, int inW, int inH, int outSize, bool horizontal,
                                        const Filter &filter)
        {
            const int inSize = horizontal ? inW : inH;
            const double scale = static_cast<double>(inSize) / outSize;
            const double filterScale = std::max(scale, 1.0);
            const double support = filter.support * filterScale;
            const int outW = horizontal ? outSize : inW;
            const int outH = horizontal ? inH : outSize;
            std::vector<float> out(static_cast<size_t>(outW) * outH * 4u, 0.0f);
            for (int o = 0; o < outSize; ++o)
            {
                const double centre = (o + 0.5) * scale;
                const int xmin = std::max(static_cast<int>(centre - support + 0.5), 0);
                const int xmax = std::min(static_cast<int>(centre + support + 0.5), inSize);
                std::vector<double> weights;
                double total = 0.0;
                for (int x = xmin; x < xmax; ++x)
                {
                    const double w = filter.weight((x - centre + 0.5) / filterScale);
                    weights.push_back(w);
                    total += w;
                }
                if (total != 0.0)
                    for (double &w : weights)
                        w /= total;
                const int lines = horizontal ? inH : inW;
                for (int line = 0; line < lines; ++line)
                {
                    double acc[4] = {};
                    for (int i = 0; i < static_cast<int>(weights.size()); ++i)
                    {
                        const int x = xmin + i;
                        const size_t at = horizontal ? (static_cast<size_t>(line) * inW + x) * 4u : (static_cast<size_t>(x) * inW + line) * 4u;
                        for (int c = 0; c < 4; ++c)
                            acc[c] += in[at + c] * weights[static_cast<size_t>(i)];
                    }
                    const size_t to = horizontal ? (static_cast<size_t>(line) * outW + o) * 4u : (static_cast<size_t>(o) * outW + line) * 4u;
                    for (int c = 0; c < 4; ++c)
                        out[to + c] = static_cast<float>(acc[c]);
                }
            }
            return out;
        }

        // A texture of premultiplied RGBA8 pixels.
        Texture2D uploadPremultiplied(const std::vector<uint8_t> &rgba, int width, int height, bool mipmaps)
        {
            ::Image image{const_cast<uint8_t *>(rgba.data()), width, height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
            Texture2D texture = LoadTextureFromImage(image);
            if (mipmaps)
            {
                GenTextureMipmaps(&texture);
                SetTextureFilter(texture, TEXTURE_FILTER_TRILINEAR);
            }
            else
                SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
            SetTextureWrap(texture, TEXTURE_WRAP_CLAMP);
            return texture;
        }

        std::vector<uint8_t> premultiply(const launcher::Image &image)
        {
            std::vector<uint8_t> out(image.rgba.size());
            for (size_t i = 0; i + 3u < image.rgba.size(); i += 4u)
            {
                const unsigned a = image.rgba[i + 3u];
                for (size_t c = 0; c < 3u; ++c)
                    out[i + c] = static_cast<uint8_t>((image.rgba[i + c] * a + 127u) / 255u);
                out[i + 3u] = static_cast<uint8_t>(a);
            }
            return out;
        }

        void unloadTexture(Texture2D &texture)
        {
            if (texture.id != 0u)
                UnloadTexture(texture);
            texture = Texture2D{};
        }

        std::vector<char32_t> decodeUtf8(std::string_view text)
        {
            std::vector<char32_t> out;
            for (size_t i = 0; i < text.size();)
            {
                const unsigned char lead = static_cast<unsigned char>(text[i]);
                size_t extra = lead < 0x80u ? 0u : (lead & 0xE0u) == 0xC0u ? 1u : (lead & 0xF0u) == 0xE0u ? 2u : (lead & 0xF8u) == 0xF0u ? 3u : 0u;
                char32_t code = extra == 0u ? lead : extra == 1u ? (lead & 0x1Fu) : extra == 2u ? (lead & 0x0Fu) : (lead & 0x07u);
                if (i + extra >= text.size() + (extra == 0u ? 1u : 0u))
                    extra = 0u, code = U'?';
                for (size_t k = 1; k <= extra; ++k)
                    code = (code << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
                out.push_back(code);
                i += extra + 1u;
            }
            return out;
        }

        // Pillow's L conversion (ITU-R 601-2 luma, its fixed-point rounding).
        float luma(const uint8_t *p)
        {
            return static_cast<float>((p[0] * 19595u + p[1] * 38470u + p[2] * 7471u + 0x8000u) >> 16);
        }

        // A TrueType font's em and line metrics (head unitsPerEm, hhea ascender / descender): raylib sizes a font by
        // ascender - descender (stb_truetype's ScaleForPixelHeight), Pillow by the em, as the mockup gives them.
        bool readFontMetrics(const std::filesystem::path &path, std::vector<uint8_t> &data, float &unitsPerEm, float &ascender,
                             float &descender)
        {
            std::ifstream file(path, std::ios::binary);
            if (!file)
                return false;
            data.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            const auto be16 = [&](size_t at) { return at + 2u <= data.size() ? static_cast<unsigned>(data[at] << 8 | data[at + 1u]) : 0u; };
            const auto be32 = [&](size_t at) { return (be16(at) << 16) | be16(at + 2u); };
            if (data.size() < 12u)
                return false;
            const unsigned tables = be16(4u);
            size_t head = 0u, hhea = 0u;
            for (unsigned i = 0; i < tables; ++i)
            {
                const size_t record = 12u + 16u * i;
                if (record + 16u > data.size())
                    return false;
                const std::string tag(reinterpret_cast<const char *>(&data[record]), 4u);
                if (tag == "head")
                    head = be32(record + 8u);
                else if (tag == "hhea")
                    hhea = be32(record + 8u);
            }
            if (head == 0u || hhea == 0u || head + 20u > data.size() || hhea + 8u > data.size())
                return false;
            unitsPerEm = static_cast<float>(be16(head + 18u));
            ascender = static_cast<float>(static_cast<int16_t>(be16(hhea + 4u)));
            descender = static_cast<float>(static_cast<int16_t>(be16(hhea + 6u)));
            return unitsPerEm > 0.0f && ascender - descender > 0.0f;
        }

        // The splash picture's heroes, portal and logo with its purple background keyed out (mockup.py splash_keyed()),
        // premultiplied. fadeEdges: also faded out at its left, top and bottom edges, for a target wider or taller than
        // the design, where those edges no longer lie on the target's.
        std::vector<uint8_t> keySplash(const launcher::Image &picture, bool fadeEdges)
        {
            const int w = picture.width, h = picture.height;
            std::vector<float> mask(static_cast<size_t>(w) * h);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    const uint8_t *p = &picture.rgba[(static_cast<size_t>(y) * w + x) * 4u];
                    const float r = p[0], g = p[1], b = p[2];
                    // Purple background: green far below both red and blue. Keep anything with green in it (skin,
                    // yellow, the portal's glow, white), and the near-black of Danny's suit and the outlines.
                    const float gr = g / std::max(std::min(r, b), 1.0f);
                    const float keep = std::clamp((gr - 0.5f) / 0.25f, 0.0f, 1.0f);
                    const float dark = std::clamp((40.0f - std::max(r, b)) / 25.0f, 0.0f, 1.0f);
                    // Only the heroes, the portal and the logo (x < ~430 of 640): fade out the rest of the picture.
                    const float side = std::clamp((450.0f - static_cast<float>(x)) / 40.0f, 0.0f, 1.0f);
                    mask[static_cast<size_t>(y) * w + x] = std::floor(std::max(keep, dark) * side * 255.0f);
                }
            // Pillow's MaxFilter(3), then GaussianBlur(1.2) (a Gaussian of that deviation; edges clamped).
            std::vector<float> grown(mask.size());
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    float m = 0.0f;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            m = std::max(m, mask[static_cast<size_t>(std::clamp(y + dy, 0, h - 1)) * w + std::clamp(x + dx, 0, w - 1)]);
                    grown[static_cast<size_t>(y) * w + x] = m;
                }
            constexpr int kRadius = 4;
            float kernel[2 * kRadius + 1];
            float total = 0.0f;
            for (int i = -kRadius; i <= kRadius; ++i)
                total += kernel[i + kRadius] = std::exp(-0.5f * static_cast<float>(i * i) / (1.2f * 1.2f));
            for (float &k : kernel)
                k /= total;
            std::vector<float> pass(mask.size());
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    float acc = 0.0f;
                    for (int i = -kRadius; i <= kRadius; ++i)
                        acc += kernel[i + kRadius] * grown[static_cast<size_t>(y) * w + std::clamp(x + i, 0, w - 1)];
                    pass[static_cast<size_t>(y) * w + x] = acc;
                }
            std::vector<uint8_t> out(picture.rgba.size());
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    float acc = 0.0f;
                    for (int i = -kRadius; i <= kRadius; ++i)
                        acc += kernel[i + kRadius] * pass[static_cast<size_t>(std::clamp(y + i, 0, h - 1)) * w + x];
                    float alpha = std::clamp(std::round(acc), 0.0f, 255.0f) / 255.0f;
                    if (fadeEdges)
                    {
                        constexpr float kFade = 24.0f; // texels of the 640x448 picture
                        alpha *= std::clamp((static_cast<float>(x) + 0.5f) / kFade, 0.0f, 1.0f) *
                                 std::clamp((static_cast<float>(y) + 0.5f) / kFade, 0.0f, 1.0f) *
                                 std::clamp((static_cast<float>(h - y) - 0.5f) / kFade, 0.0f, 1.0f);
                    }
                    const size_t at = (static_cast<size_t>(y) * w + x) * 4u;
                    for (size_t c = 0; c < 3u; ++c)
                        out[at + c] = static_cast<uint8_t>(std::lround(picture.rgba[at + c] * alpha));
                    out[at + 3u] = static_cast<uint8_t>(std::lround(alpha * 255.0f));
                }
            return out;
        }

        // Catmull-Rom (Pillow's BICUBIC, a = -0.5) enlargement of a premultiplied texture, as mockup.py resizes the clouds
        // and the splash; optionally inside a rounded rectangle (the windows' insides). texelFetch: no filtering state.
        constexpr const char *kBicubicShader = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform vec2 rectSize;
uniform float radius;
out vec4 finalColor;

vec4 texel(ivec2 p, ivec2 size)
{
    return texelFetch(texture0, clamp(p, ivec2(0), size - ivec2(1)), 0);
}

void main()
{
    ivec2 size = textureSize(texture0, 0);
    vec2 p = fragTexCoord * vec2(size) - 0.5;
    vec2 i = floor(p);
    vec2 f = p - i;
    vec2 w[4];
    w[0] = f * (-0.5 + f * (1.0 - 0.5 * f));
    w[1] = 1.0 + f * f * (-2.5 + 1.5 * f);
    w[2] = f * (0.5 + f * (2.0 - 1.5 * f));
    w[3] = f * f * (-0.5 + 0.5 * f);
    ivec2 base = ivec2(i) - ivec2(1);
    vec4 c = vec4(0.0);
    for (int y = 0; y < 4; ++y)
    {
        vec4 row = vec4(0.0);
        for (int x = 0; x < 4; ++x)
            row += texel(base + ivec2(x, y), size) * w[x].x;
        c += row * w[y].y;
    }
    c = clamp(c, 0.0, 1.0);
    c.rgb = min(c.rgb, vec3(c.a));
    if (radius > 0.0)
    {
        vec2 q = fragTexCoord * rectSize;
        vec2 d = max(max(vec2(radius) - q, q - (rectSize - vec2(radius))), vec2(0.0));
        c *= clamp(radius - length(d) + 0.5, 0.0, 1.0);
    }
    finalColor = c * colDiffuse * fragColor;
}
)";
    }

    double pyRound(double value)
    {
        double r = std::floor(value + 0.5);
        if (r - value == 0.5 && std::fmod(r, 2.0) != 0.0)
            r -= 1.0;
        return r;
    }

    std::vector<float> resize(const std::vector<float> &rgba, int width, int height, int outWidth, int outHeight, Resample filter)
    {
        const Filter &f = filter == Resample::Lanczos ? kLanczos : filter == Resample::Bicubic ? kBicubic : kBilinear;
        const std::vector<float> rows = resamplePass(rgba, width, height, outWidth, true, f);
        return resamplePass(rows, outWidth, height, outHeight, false, f);
    }

    Texture2D premultipliedTexture(const std::vector<float> &rgba, int width, int height)
    {
        std::vector<uint8_t> pixels(rgba.size());
        for (size_t p = 0; p + 3u < rgba.size(); p += 4u)
        {
            const float a = std::clamp(rgba[p + 3u], 0.0f, 255.0f);
            for (size_t c = 0; c < 3u; ++c)
                pixels[p + c] = static_cast<uint8_t>(std::lround(std::clamp(rgba[p + c], 0.0f, a)));
            pixels[p + 3u] = static_cast<uint8_t>(std::lround(a));
        }
        return uploadPremultiplied(pixels, width, height, false);
    }

    std::vector<float> premultipliedPixels(const launcher::Image &image)
    {
        const std::vector<uint8_t> pixels = premultiply(image);
        return std::vector<float>(pixels.begin(), pixels.end());
    }

    Color premultipliedColour(Color colour, double alpha)
    {
        return premultiplied(colour, alpha);
    }

    // ---- What the disc gives ---------------------------------------------------------------------------------------

    struct Painter::Art
    {
        struct FontTex
        {
            launcher::Font font;
            Texture2D atlas{};
            std::map<char32_t, std::array<int, 4>> bounds; // a glyph's visible texels in its cell: x0, y0, x1, y1
        };
        // The sprites' pixels (Sprite order), premultiplied (0..255 floats). mockup.py resizes a sprite to its size on
        // screen with Pillow's BILINEAR (each axis on its own, averaging when it shrinks: the frame's short sides squeeze
        // the 430-texel bar 4-6 times along its length and enlarge its 8 texels across), then turns it; sizedSprite()
        // does the same (a GPU's mipmaps would blur the bar's thickness too).
        std::array<std::vector<float>, 5> spritePixels;
        std::array<std::pair<int, int>, 5> spriteSizes{};
        std::map<std::array<int, 4>, Texture2D> sized; // (sprite, width, height on screen, quarter turns)
        std::array<FontTex, 3> fonts;                   // GameFont order; a font the disc lacks has no atlas
        bool pieces = false;                            // ReUnite's pieces below are loaded
        Texture2D splash{};                             // as the mockup's
        Texture2D splashFaded{};                        // its edges faded too
        std::array<float, 23> hint{};
        // The cloud model (mockup.py clouds()): GradientBg and PlasmaCloud as Pillow's L.
        std::vector<float> grad, cloud;
        int gradW = 0, gradH = 0, cloudW = 0, cloudH = 0;
        double cloudMean = 1.0;
        std::vector<uint8_t> purple, green; // the frame's pixels (RGBA8)

        const FontTex &font(GameFont id) const { return fonts[static_cast<size_t>(id)]; }
    };

    struct Painter::UiFace
    {
        std::filesystem::path path;
        bool ok = false;
        float unitsPerEm = 2048.0f, ascender = 2210.0f, descender = -514.0f;
        std::vector<uint8_t> data; // the file (stb_truetype reads it in place)
        stbtt_fontinfo info{};
        std::map<int, ::Font> sizes; // raylib's size (ascender - descender in px)
    };

    struct Painter::Cap
    {
        Texture2D texture{};
        int width = 0;  // the keycap at the GUI's resolution (Pillow's `gui`)
        int height = 0;
    };

    Painter::Painter() = default;

    Painter::~Painter()
    {
        unload();
    }

    bool Painter::init()
    {
        if (!m_shaderOk)
        {
            m_bicubic = LoadShaderFromMemory(nullptr, kBicubicShader);
            m_shaderOk = IsShaderValid(m_bicubic) && m_bicubic.id != 0u;
            if (m_shaderOk)
            {
                m_rectSizeLoc = GetShaderLocation(m_bicubic, "rectSize");
                m_radiusLoc = GetShaderLocation(m_bicubic, "radius");
            }
            else
                std::fprintf(stderr, "[launcher] the clouds' shader did not build: plain scaling instead\n");
        }
        // Segoe UI from Windows (mockup.py's stand-in font; nothing shipped).
        const char *windows = std::getenv("WINDIR");
        const std::filesystem::path fonts = std::filesystem::path(windows && *windows ? windows : "C:\\Windows") / "Fonts";
        constexpr const char *kFiles[] = {"segoeui.ttf", "seguisb.ttf", "seguibl.ttf"};
        for (size_t i = 0; i < m_ui.size(); ++i)
        {
            if (m_ui[i])
                continue;
            m_ui[i] = std::make_unique<UiFace>();
            m_ui[i]->path = fonts / kFiles[i];
            UiFace &face = *m_ui[i];
            face.ok = readFontMetrics(face.path, face.data, face.unitsPerEm, face.ascender, face.descender) &&
                      stbtt_InitFont(&face.info, face.data.data(), stbtt_GetFontOffsetForIndex(face.data.data(), 0)) != 0;
            if (!m_ui[i]->ok)
                std::fprintf(stderr, "[launcher] %s not found: raylib's own font instead\n", kFiles[i]);
        }
        return m_shaderOk;
    }

    bool Painter::loadArt(const DiscArt &disc, const std::array<std::string_view, 3> &fonts)
    {
        auto art = std::make_unique<Art>();
        // The game's fonts the disc has.
        bool anyFont = false;
        for (size_t i = 0; i < fonts.size(); ++i)
        {
            const launcher::Font *font = disc.font(fonts[i]);
            if (!font || font->atlas.width <= 0)
                continue;
            art->fonts[i].font = *font;
            art->fonts[i].atlas = uploadPremultiplied(premultiply(font->atlas), font->atlas.width, font->atlas.height, true);
            anyFont = true;
        }
        const auto commit = [&]
        {
            // Replace the old art (a disc chosen again).
            releaseArt();
            m_art = std::move(art);
            m_cloudsAt = -1.0;
            return true;
        };
        if (!anyFont)
        {
            for (Art::FontTex &font : art->fonts)
                unloadTexture(font.atlas);
            return false;
        }

        // ReUnite's pieces, when the art has them all.
        constexpr const char *kSprites[] = {"metalcorner", "metalbar", "MenuKnob", "GreenGlow", "zap1"};
        const launcher::Image *splash = disc.picture("bkg_Splash_NTU_NTSC_ENG");
        const launcher::Image *grad = disc.section("GradientBg");
        const launcher::Image *cloud = disc.section("PlasmaCloud");
        if (!splash || splash->width <= 0 || !grad || !cloud || grad->width <= 0 || cloud->width <= 0)
            return commit();
        for (const char *name : kSprites)
        {
            const launcher::Image *image = disc.section(name);
            if (!image || image->width <= 0 || image->height <= 0)
                return commit();
        }
        for (size_t i = 0; i < std::size(kSprites); ++i)
        {
            const launcher::Image *image = disc.section(kSprites[i]);
            const std::vector<uint8_t> pixels = premultiply(*image);
            art->spritePixels[i].assign(pixels.begin(), pixels.end());
            art->spriteSizes[i] = {image->width, image->height};
        }
        art->splash = uploadPremultiplied(keySplash(*splash, false), splash->width, splash->height, false);
        art->splashFaded = uploadPremultiplied(keySplash(*splash, true), splash->width, splash->height, false);
        art->hint = disc.hintBlock();
        art->pieces = true;

        art->gradW = grad->width;
        art->gradH = grad->height;
        for (size_t i = 0; i + 3u < grad->rgba.size(); i += 4u)
            art->grad.push_back(luma(&grad->rgba[i]));
        art->cloudW = cloud->width;
        art->cloudH = cloud->height;
        double sum = 0.0;
        for (size_t i = 0; i + 3u < cloud->rgba.size(); i += 4u)
        {
            art->cloud.push_back(luma(&cloud->rgba[i]));
            sum += art->cloud.back();
        }
        art->cloudMean = art->cloud.empty() ? 1.0 : sum / static_cast<double>(art->cloud.size());
        return commit();
    }

    bool Painter::hasArt() const
    {
        return m_art != nullptr;
    }

    bool Painter::hasPieces() const
    {
        return m_art && m_art->pieces;
    }

    bool Painter::hasFont(GameFont id) const
    {
        return m_art && m_art->font(id).atlas.id != 0u;
    }

    bool Painter::hasGlyph(GameFont id, char32_t code) const
    {
        return hasFont(id) && m_art->font(id).font.glyph(code) != nullptr;
    }

    void Painter::releaseArt()
    {
        if (!m_art)
            return;
        for (auto &[key, texture] : m_art->sized)
            unloadTexture(texture);
        m_art->sized.clear();
        for (Art::FontTex &font : m_art->fonts)
            unloadTexture(font.atlas);
        unloadTexture(m_art->splash);
        unloadTexture(m_art->splashFaded);
        m_art.reset();
    }

    // A sprite resized to w x h px as Pillow's BILINEAR does (see Art::spritePixels), then turned clockwise by
    // `quarters` quarter turns as Pillow transposes it; made once per size and turn.
    const Texture2D &Painter::sizedSprite(Sprite id, int w, int h, int quarters)
    {
        const std::array<int, 4> key{static_cast<int>(id), w, h, quarters};
        if (const auto found = m_art->sized.find(key); found != m_art->sized.end())
            return found->second;
        if (m_art->sized.size() >= 96u) // a window being resized: keep the cache small
        {
            for (auto &[k, texture] : m_art->sized)
                unloadTexture(texture);
            m_art->sized.clear();
        }
        const size_t i = static_cast<size_t>(id);
        const auto [sw, sh] = m_art->spriteSizes[i];
        std::vector<float> pixels = resamplePass(m_art->spritePixels[i], sw, sh, w, true, kBilinear);
        pixels = resamplePass(pixels, w, sh, h, false, kBilinear);
        std::vector<uint8_t> rgba(pixels.size());
        for (size_t p = 0; p < pixels.size(); p += 4u)
        {
            const float a = std::clamp(pixels[p + 3u], 0.0f, 255.0f);
            for (size_t c = 0; c < 3u; ++c)
                rgba[p + c] = static_cast<uint8_t>(std::lround(std::clamp(pixels[p + c], 0.0f, a)));
            rgba[p + 3u] = static_cast<uint8_t>(std::lround(a));
        }
        int cw = w, ch = h;
        for (int q = 0; q < (quarters & 3); ++q)
        {
            // Clockwise: the top-left pixel goes to the top-right, (x, y) of the turned image is (y, ch - 1 - x).
            std::vector<uint8_t> turned(rgba.size());
            for (int y = 0; y < cw; ++y)
                for (int x = 0; x < ch; ++x)
                    std::memcpy(&turned[(static_cast<size_t>(y) * ch + x) * 4u], &rgba[(static_cast<size_t>(ch - 1 - x) * cw + y) * 4u], 4u);
            rgba.swap(turned);
            std::swap(cw, ch);
        }
        return m_art->sized.emplace(key, uploadPremultiplied(rgba, cw, ch, false)).first->second;
    }

    void Painter::unload()
    {
        releaseArt();
        for (auto &[label, cap] : m_caps)
            unloadTexture(cap.texture);
        m_caps.clear();
        for (auto &face : m_ui)
        {
            if (!face)
                continue;
            for (auto &[size, font] : face->sizes)
                UnloadFont(font);
            face.reset();
        }
        unloadTexture(m_purple);
        unloadTexture(m_green);
        m_purpleW = m_purpleH = 0;
        if (m_shaderOk)
            UnloadShader(m_bicubic);
        m_bicubic = Shader{};
        m_shaderOk = false;
        m_cloudsAt = -1.0;
    }

    // ---- Frame and clouds ------------------------------------------------------------------------------------------

    void Painter::beginFrame(int width, int height, double t)
    {
        m_view.width = width;
        m_view.height = height;
        m_view.k = std::min(width / kDesignW, height / kDesignH);
        m_view.ox = (width - kDesignW * m_view.k) * 0.5;
        m_view.oy = (height - kDesignH * m_view.k) * 0.5;
        if (std::fabs(m_view.ox) < 0.5)
            m_view.ox = 0.0;
        if (std::fabs(m_view.oy) < 0.5)
            m_view.oy = 0.0;
        m_t = t;
        // The first-run page's fonts at a new size: raylib keeps one atlas per size, so let go of the old ones.
        if (m_view.k != m_lastK)
        {
            m_lastK = m_view.k;
            for (auto &face : m_ui)
            {
                if (!face || face->sizes.size() < 16u)
                    continue;
                for (auto &[size, font] : face->sizes)
                    UnloadFont(font);
                face->sizes.clear();
            }
        }
    }

    // mockup.py clouds(): the front end's purple, worked out at the GUI's resolution (427x240 for 1920x1080: half of
    // 853x480, the clouds are soft) and enlarged. A target that is not 16:9 gets more of the same grid around the design
    // picture (the clouds keep their size and fill it), so inside the design picture they are the mockups' clouds.
    void Painter::updateClouds()
    {
        if (!hasPieces())
            return;
        const View &v = m_view;
        if (m_cloudsAt == m_t && m_cloudsFor[0] == v.width && m_cloudsFor[1] == v.height)
            return;
        int gw = 427, gh = 240, i0 = 0, j0 = 0;
        double cellX = v.width / 427.0, cellY = v.height / 240.0, gx = 0.0, gy = 0.0;
        if (!v.fills())
        {
            cellX = cellY = kDesignH * v.k / 240.0;
            i0 = static_cast<int>(std::ceil(v.ox / cellX));
            j0 = static_cast<int>(std::ceil(v.oy / cellY));
            gx = v.ox - i0 * cellX;
            gy = v.oy - j0 * cellY;
            gw = std::max(1, static_cast<int>(std::ceil((v.width - gx) / cellX)));
            gh = std::max(1, static_cast<int>(std::ceil((v.height - gy) / cellY)));
        }
        m_cloudsAt = m_t;
        m_cloudsFor[0] = v.width;
        m_cloudsFor[1] = v.height;
        m_purpleX = gx;
        m_purpleY = gy;
        m_cellX = cellX;
        m_cellY = cellY;

        const Art &art = *m_art;
        const auto sample = [](const std::vector<float> &img, int w, int h, double u, double vv)
        {
            const double x = u * w - 0.5, y = vv * h - 0.5;
            const double fx0 = std::floor(x), fy0 = std::floor(y);
            const double fx = x - fx0, fy = y - fy0;
            int x0 = static_cast<int>(fx0) % w, y0 = static_cast<int>(fy0) % h;
            if (x0 < 0)
                x0 += w;
            if (y0 < 0)
                y0 += h;
            const int x1 = (x0 + 1) % w, y1 = (y0 + 1) % h;
            const auto at = [&](int xx, int yy) { return static_cast<double>(img[static_cast<size_t>(yy) * w + xx]); };
            return at(x0, y0) * (1 - fx) * (1 - fy) + at(x1, y0) * fx * (1 - fy) + at(x0, y1) * (1 - fx) * fy + at(x1, y1) * fx * fy;
        };
        const double a = 0.1 * m_t; // cloud 1 turns at 0.1 rad/s
        const double ca = std::cos(a), sa = std::sin(a);
        const double ou = -sa, ov = ca;
        const double mu = art.cloudMean;
        // The gradient's column at v, its end rows held instead of wrapped (bilinear within the texture).
        const auto gradientHeld = [&](double vv)
        {
            const int h = art.gradH, w = art.gradW;
            const double y = std::clamp(vv * h - 0.5, 0.0, static_cast<double>(h - 1));
            const int y0 = static_cast<int>(std::floor(y)), y1 = std::min(y0 + 1, h - 1);
            const double fy = y - y0;
            const double x = 0.5 * w - 0.5;
            const int x0 = static_cast<int>(std::floor(x)), x1 = std::min(x0 + 1, w - 1);
            const double fx = x - x0;
            const auto at = [&](int xx, int yy) { return static_cast<double>(art.grad[static_cast<size_t>(yy) * w + xx]); };
            return (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
        };
        const bool extended = !v.fills();
        // The brightness at (u, v) (a fit to a frame of the game): a ramp
        // from the gradient times the turning cloud, softly modulated by the scrolling one (0.01/s).
        const auto brightness = [&](double u, double vv)
        {
            // Light to dark downwards on screen. The mockup's sampler wraps, so the design picture's first and last rows
            // mix in the gradient's other end (146 instead of 191 at the top, 45 instead of 0 at the bottom): kept for a
            // 16:9 target (the mockups' pixels); a target taller than 16:9 holds the gradient's end rows instead, above
            // and below the design picture too, or the mixed rows would be stretched over the extra bands (a crease).
            const double g = extended ? gradientHeld(1.0 - vv)
                                      : sample(art.grad, art.gradW, art.gradH, 0.5, 1.0 - std::clamp(vv, 0.5 / 240.0, 239.5 / 240.0));
            const double c1 = sample(art.cloud, art.cloudW, art.cloudH, u * ca - vv * sa + ou, u * sa + vv * ca + ov);
            const double c2 = sample(art.cloud, art.cloudW, art.cloudH, u + 0.37, vv + 0.01 * m_t + 0.21);
            return (112.4 + 0.6 * g) * (c1 / mu) * (0.6 + 0.4 * c2 / mu);
        };
        constexpr double kPurple[3] = {0x48, 0x0E, 0x5E}; // the layers' tint (GS: 0x80 = 1.0)
        constexpr double kGreenCloud[3] = {0x10, 0x5C, 0x34};
        constexpr double kUnitsU = 853.0 / 640.0 / 427.0;

        std::vector<uint8_t> &purple = m_art->purple;
        purple.assign(static_cast<size_t>(gw) * gh * 4u, 255u);
        for (int j = 0; j < gh; ++j)
            for (int i = 0; i < gw; ++i)
            {
                const double val = brightness((i - i0 + 0.5) * kUnitsU, (j - j0 + 0.5) / 240.0);
                uint8_t *p = &purple[(static_cast<size_t>(j) * gw + i) * 4u];
                for (int c = 0; c < 3; ++c)
                    p[c] = static_cast<uint8_t>(std::clamp(val * kPurple[c] / 128.0, 0.0, 255.0));
            }
        // The windows' insides (mockup.py frame()): the whole 427x240 grid in green at 0.8, under (0, 12, 10, 120).
        std::vector<uint8_t> &green = m_art->green;
        green.assign(427u * 240u * 4u, 255u);
        constexpr double kOver = 120.0 / 255.0;
        constexpr double kOverColour[3] = {0.0, 12.0, 10.0};
        for (int j = 0; j < 240; ++j)
            for (int i = 0; i < 427; ++i)
            {
                const double val = brightness((i + 0.5) * kUnitsU, (j + 0.5) / 240.0) * 0.8;
                uint8_t *p = &green[(static_cast<size_t>(j) * 427u + i) * 4u];
                for (int c = 0; c < 3; ++c)
                {
                    const double base = std::floor(std::clamp(val * kGreenCloud[c] / 128.0, 0.0, 255.0));
                    p[c] = static_cast<uint8_t>(std::lround(base * (1.0 - kOver) + kOverColour[c] * kOver));
                }
            }

        if (m_purpleW != gw || m_purpleH != gh)
        {
            unloadTexture(m_purple);
            m_purple = uploadPremultiplied(purple, gw, gh, false);
            m_purpleW = gw;
            m_purpleH = gh;
        }
        else
            UpdateTexture(m_purple, purple.data());
        if (m_green.id == 0u)
            m_green = uploadPremultiplied(green, 427, 240, false);
        else
            UpdateTexture(m_green, green.data());
    }

    void Painter::drawBicubic(const Texture2D &texture, Rectangle target, float radius)
    {
        const Rectangle source{0.0f, 0.0f, static_cast<float>(texture.width), static_cast<float>(texture.height)};
        if (!m_shaderOk)
        {
            DrawTexturePro(texture, source, target, {0.0f, 0.0f}, 0.0f, kWhite);
            return;
        }
        BeginShaderMode(m_bicubic);
        const float size[2] = {target.width, target.height};
        SetShaderValue(m_bicubic, m_rectSizeLoc, size, SHADER_UNIFORM_VEC2);
        SetShaderValue(m_bicubic, m_radiusLoc, &radius, SHADER_UNIFORM_FLOAT);
        DrawTexturePro(texture, source, target, {0.0f, 0.0f}, 0.0f, kWhite);
        EndShaderMode();
    }

    void Painter::clouds()
    {
        updateClouds();
        if (m_purple.id != 0u)
            drawBicubic(m_purple, rectOf(m_purpleX, m_purpleY, m_cellX * m_purpleW, m_cellY * m_purpleH), 0.0f);
    }

    void Painter::splash()
    {
        if (!hasPieces())
            return;
        const View &v = m_view;
        // mockup.py background(): the picture enlarged to the full height (1543x1080) at the top-left.
        const double left = pyRound(v.X(0.0)), top = pyRound(v.Y(0.0));
        drawBicubic(v.fills() ? m_art->splash : m_art->splashFaded,
                    rectOf(left, top, pyRound(v.X(1543.0)) - left, pyRound(v.Y(kDesignH)) - top), 0.0f);
    }

    void Painter::dim(double amount)
    {
        DrawRectangle(0, 0, m_view.width, m_view.height, premultiplied({16, 0, 24, 255}, static_cast<int>(255 * amount) / 255.0));
    }

    void Painter::firstRunBackground()
    {
        // mockup.py first_run(): (70 - 40t, 14 - 8t, 96 - 50t) from the top (t = 0) to the bottom (t = 1).
        DrawRectangleGradientV(0, 0, m_view.width, m_view.height, {70, 14, 96, 255}, {30, 6, 46, 255});
    }

    // ---- The game's fonts --------------------------------------------------------------------------------------------

    double Painter::textWidth(GameFont id, std::string_view utf8, double scale) const
    {
        if (!m_art)
            return 0.0;
        const launcher::Font &f = m_art->font(id).font;
        if (scale <= 0.0)
            scale = id == GameFont::Folks18 ? kTS : kS;
        double width = 0.0;
        for (const char32_t code : decodeUtf8(utf8))
            width += f.advance(code) * scale;
        return width;
    }

    double Painter::lineHeight(GameFont id) const
    {
        if (!m_art)
            return 0.0;
        const launcher::Font &f = m_art->font(id).font;
        return static_cast<double>(f.base + f.vspace);
    }

    InkBox Painter::ink(GameFont id, std::string_view utf8, double scale) const
    {
        if (!hasFont(id))
            return {};
        const launcher::Font &f = m_art->font(id).font;
        if (scale <= 0.0)
            scale = id == GameFont::Folks18 ? kTS : kS;
        // In GUI units from the pen's start and the line's top.
        int left = INT32_MAX, right = INT32_MIN, top = INT32_MAX, bottom = INT32_MIN, pen = 0;
        for (const char32_t code : decodeUtf8(utf8))
        {
            const Glyph *g = f.glyph(code);
            if (!g)
                continue;
            const int cw = std::min(f.atlas.width, g->x + g->w + 1) - g->x;
            const int ch = std::min(f.atlas.height, g->y + g->h + 1) - g->y;
            for (int yy = 0; yy < ch; ++yy)
                for (int xx = 0; xx < cw; ++xx)
                    if (f.atlas.rgba[(static_cast<size_t>(g->y + yy) * f.atlas.width + g->x + xx) * 4u + 3u] > 64u)
                    {
                        const int x = pen + g->before + xx, y = f.cellTop(*g) + yy;
                        left = std::min(left, x);
                        right = std::max(right, x + 1);
                        top = std::min(top, y);
                        bottom = std::max(bottom, y + 1);
                    }
            pen += f.advance(code);
        }
        if (left > right)
            return {};
        return {left * scale, top * scale, right * scale, bottom * scale};
    }
    double Painter::text(GameFont id, std::string_view utf8, double x, double y, Color colour, double scale, Anchor anchor, double small)
    {
        return drawText(id, utf8, x, y, colour, scale, anchor, small, nullptr);
    }

    double Painter::textInPicture(double left, double top, GameFont id, std::string_view utf8, double x, double y, Color colour,
                                  double scale, Anchor anchor)
    {
        const double picture[2] = {left, top};
        return drawText(id, utf8, x, y, colour, scale, anchor, 0.0, picture);
    }

    // mockup.py text(): the game's glyph placement (FUN_003C7000). (x, y) the line's top-left in design px, or inside
    // the picture whose top-left `picture` gives (textInPicture).
    double Painter::drawText(GameFont id, std::string_view utf8, double x, double y, Color colour, double scale, Anchor anchor,
                             double small, const double *picture)
    {
        if (!m_art)
            return 0.0;
        const Art::FontTex &ft = m_art->font(id);
        const launcher::Font &f = ft.font;
        if (scale <= 0.0)
            scale = id == GameFont::Folks18 ? kTS : kS;
        const std::vector<char32_t> codes = decodeUtf8(utf8);
        std::vector<double> sizes;
        double width = 0.0;
        for (const char32_t code : codes)
        {
            const bool lower = code >= U'a' && code <= U'z';
            sizes.push_back(scale * (small > 0.0 && lower ? small : 1.0));
            width += f.advance(code) * sizes.back();
        }
        double pen = x - (anchor == Anchor::Centre ? width / 2.0 : anchor == Anchor::Right ? width : 0.0);
        const View &v = m_view;
        const Color tint = premultiplied(colour);
        // A place on the target: rounded on the page, or inside the picture, which lies at a whole pixel.
        const auto placeX = [&](double px) { return picture ? pyRound(v.X(picture[0])) + pyRound(px * v.k) : pyRound(v.X(px)); };
        const auto placeY = [&](double py) { return picture ? pyRound(v.Y(picture[1])) + pyRound(py * v.k) : pyRound(v.Y(py)); };
        for (size_t i = 0; i < codes.size(); ++i)
        {
            const Glyph *g = f.glyph(codes[i]);
            if (!g)
                continue;
            const double s = sizes[i];
            // The game draws (w + 1) x (h + 1) texels; the extra column / row clamped at the atlas's edge.
            const int cw = std::min(f.atlas.width, g->x + g->w + 1) - g->x;
            const int ch = std::min(f.atlas.height, g->y + g->h + 1) - g->y;
            const double py = y + f.cellTop(*g) * s + f.base * (scale - s);
            DrawTexturePro(ft.atlas, rectOf(g->x, g->y, cw, ch),
                           rectOf(placeX(pen + g->before * s), placeY(py), std::max(1, roundi(cw * s * v.k)),
                                  std::max(1, roundi(ch * s * v.k))),
                           {0.0f, 0.0f}, 0.0f, tint);
            pen += f.advance(codes[i]) * s;
        }
        return width;
    }

    // mockup.py glyph_centred(): glyphs sit on the font's baseline, which leaves the round ones above a row's centre
    // line; the visible pixels (Pillow's getbbox of the enlarged cell) are centred instead.
    double Painter::glyphCentred(char32_t code, double cx, double cy, double scale, bool draw)
    {
        if (!m_art)
            return 0.0;
        Art::FontTex &ft = m_art->fonts[static_cast<size_t>(GameFont::Rekord16)];
        const launcher::Font &f = ft.font;
        const Glyph *g = f.glyph(code);
        if (!g)
            return 0.0;
        const int cw = std::min(f.atlas.width, g->x + g->w + 1) - g->x;
        const int ch = std::min(f.atlas.height, g->y + g->h + 1) - g->y;
        auto found = ft.bounds.find(code);
        if (found == ft.bounds.end())
        {
            std::array<int, 4> box{cw, ch, -1, -1};
            for (int yy = 0; yy < ch; ++yy)
                for (int xx = 0; xx < cw; ++xx)
                    if (f.atlas.rgba[(static_cast<size_t>(g->y + yy) * f.atlas.width + g->x + xx) * 4u + 3u] != 0u)
                    {
                        box[0] = std::min(box[0], xx);
                        box[1] = std::min(box[1], yy);
                        box[2] = std::max(box[2], xx);
                        box[3] = std::max(box[3], yy);
                    }
            found = ft.bounds.emplace(code, box).first;
        }
        const std::array<int, 4> &box = found->second;
        if (box[2] < 0)
            return 0.0;
        const View &v = m_view;
        const int pw = std::max(1, roundi(cw * scale * v.k)), ph = std::max(1, roundi(ch * scale * v.k));
        // The enlarged cell's pixels a visible texel reaches (bilinear: a texel's weight spans one texel each way).
        const double sx = static_cast<double>(pw) / cw, sy = static_cast<double>(ph) / ch;
        const int jx0 = std::clamp(static_cast<int>(std::floor((box[0] - 0.5) * sx - 0.5)) + 1, 0, pw - 1);
        const int jx1 = std::clamp(static_cast<int>(std::ceil((box[2] + 1.5) * sx - 0.5)) - 1, 0, pw - 1);
        const int jy0 = std::clamp(static_cast<int>(std::floor((box[1] - 0.5) * sy - 0.5)) + 1, 0, ph - 1);
        const int jy1 = std::clamp(static_cast<int>(std::ceil((box[3] + 1.5) * sy - 0.5)) - 1, 0, ph - 1);
        const int vw = jx1 - jx0 + 1, vh = jy1 - jy0 + 1;
        if (draw)
        {
            const double left = pyRound(v.X(cx) - vw / 2.0) - jx0;
            const double top = pyRound(v.Y(cy) - vh / 2.0) - jy0;
            DrawTexturePro(ft.atlas, rectOf(g->x, g->y, cw, ch), rectOf(left, top, pw, ph), {0.0f, 0.0f}, 0.0f, kWhite);
        }
        return vw / v.k;
    }

    // ---- The menus' pieces -----------------------------------------------------------------------------------------

    void Painter::drawSprite(Sprite id, double cx, double cy, double w, double h, double angle, Color tint)
    {
        const View &v = m_view;
        const int iw = std::max(1, roundi(w * v.k)), ih = std::max(1, roundi(h * v.k));
        const double degrees = angle * 180.0 / kPi;
        double turn = std::fmod(degrees, 360.0);
        if (turn < 0.0)
            turn += 360.0;
        const double quarter = std::round(turn / 90.0);
        if (std::fabs(turn - quarter * 90.0) < 1e-6)
        {
            // Pillow turns by quarters exactly (a transpose), then places the result at whole pixels: so does this, with
            // the pixels turned in the texture (a quad turned by 90 degrees in floats can gain or lose an edge row).
            const Texture2D &texture = sizedSprite(id, iw, ih, static_cast<int>(quarter) % 4);
            const double sw = texture.width, sh = texture.height;
            DrawTexturePro(texture, rectOf(0.0, 0.0, sw, sh), rectOf(pyRound(v.X(cx) - sw / 2.0), pyRound(v.Y(cy) - sh / 2.0), sw, sh),
                           {0.0f, 0.0f}, 0.0f, tint);
        }
        else // Pillow turns other angles with BICUBIC, keeping the centre
            DrawTexturePro(sizedSprite(id, iw, ih), rectOf(0.0, 0.0, iw, ih), rectOf(v.X(cx), v.Y(cy), iw, ih),
                           {f32(iw / 2.0), f32(ih / 2.0)}, f32(degrees), tint);
    }

    void Painter::sprite(Sprite id, double cx, double cy, double length, double angle, double scale, Color tint, double alpha)
    {
        if (!hasPieces())
            return;
        const auto [tw, th] = m_art->spriteSizes[static_cast<size_t>(id)];
        drawSprite(id, cx, cy, (length >= 0.0 ? length : tw) * scale, th * scale, angle, premultiplied(tint, alpha));
    }

    // mockup.py frame(): a brass window (the menus' pieces, FUN_0030E640) with the corners at (x0, y0)-(x1, y1); its
    // inside the clouds in green, darkened, reaching the pipes.
    void Painter::frame(double x0, double y0, double x1, double y1)
    {
        if (!hasPieces())
            return;
        updateClouds();
        const View &v = m_view;
        const double o = m_art->hint[0] * kS; // the bars lie 10 units outside the corner points
        const double ix0 = std::trunc(x0 - o), iy0 = std::trunc(y0 - o), ix1 = std::trunc(x1 + o), iy1 = std::trunc(y1 + o);
        const double left = pyRound(v.X(ix0)), top = pyRound(v.Y(iy0));
        drawBicubic(m_green, rectOf(left, top, pyRound(v.X(ix1)) - left, pyRound(v.Y(iy1)) - top), f32(std::trunc(12.0 * kS) * v.k));
        const struct
        {
            double ax, ay, bx, by;
        } sides[] = {{x0 + o, y0 - o, x1 - o, y0 - o}, {x0 + o, y1 + o, x1 - o, y1 + o},
                     {x0 - o, y0 + o, x0 - o, y1 - o}, {x1 + o, y0 + o, x1 + o, y1 - o}};
        for (const auto &s : sides)
            sprite(Sprite::Bar, (s.ax + s.bx) / 2.0, (s.ay + s.by) / 2.0, std::hypot(s.bx - s.ax, s.by - s.ay) / kS,
                   std::atan2(s.by - s.ay, s.bx - s.ax), kS);
        sprite(Sprite::Corner, x0, y0, -1.0, -kPi / 2.0, kS);
        sprite(Sprite::Corner, x1, y0, -1.0, 0.0, kS);
        sprite(Sprite::Corner, x0, y1, -1.0, kPi, kS);
        sprite(Sprite::Corner, x1, y1, -1.0, kPi / 2.0, kS);
    }

    // mockup.py window(): the frame and its title tab (kTabW wide unless the title needs more), the title in the big font.
    void Painter::window(std::string_view title, double x0, double y0, double x1, double y1, double small, double tab)
    {
        frame(x0, y0, x1, y1);
        const double tc = (x0 + x1) / 2.0;
        frame(tc - tab * kS / 2.0, y0 - 74.0 * kS, tc + tab * kS / 2.0, y0 - 26.0 * kS);
        text(GameFont::Folks28, title, tc, y0 - 64.0 * kS, {110, 235, 150, 255}, 0.0, Anchor::Centre, small);
    }

    // mockup.py row_glow(): the selection of a row that holds a setting: a green glow across it, the knobs at its ends.
    void Painter::rowGlow(double xa, double xb, double y)
    {
        if (!hasPieces())
            return;
        glow(std::trunc(xa - 20.0), std::trunc(y - 6.0 * kS), std::trunc(xb - xa + 40.0), std::trunc(30.0 * kS), 0.85);
        sprite(Sprite::Knob, xa - 4.0 * kS, y + kRowMid, -1.0, 0.0, kS * 0.75);
        sprite(Sprite::Knob, xb + 4.0 * kS, y + kRowMid, -1.0, 0.0, kS * 0.75);
    }

    // mockup.py: tinted(GLOW.resize((w, h), Image.BILINEAR), (255, 255, 255), alpha) composited at (x, y).
    void Painter::glow(double x, double y, double w, double h, double alpha)
    {
        if (!hasPieces())
            return;
        const View &v = m_view;
        const int dw = std::max(1, roundi(w * v.k)), dh = std::max(1, roundi(h * v.k));
        const Texture2D &texture = sizedSprite(Sprite::Glow, dw, dh);
        DrawTexturePro(texture, rectOf(0.0, 0.0, dw, dh), rectOf(pyRound(v.X(x)), pyRound(v.Y(y)), dw, dh), {0.0f, 0.0f}, 0.0f,
                       premultiplied(kWhite, alpha));
    }

    // mockup.py selected(): an action's selection, the game's zap between two knobs.
    void Painter::selectedAction(double cx, double y, std::string_view label)
    {
        const double w = textWidth(GameFont::Folks18, label);
        const double zl = w + 70.0 * kS;
        sprite(Sprite::Zap, cx, y + 11.0 * kS, zl / kS, 0.0, kS, {140, 255, 120, 255});
        sprite(Sprite::Knob, cx - zl / 2.0 - 4.0 * kS, y + 11.0 * kS, -1.0, 0.0, kS * 0.75);
        sprite(Sprite::Knob, cx + zl / 2.0 + 4.0 * kS, y + 11.0 * kS, -1.0, 0.0, kS * 0.75);
        text(GameFont::Folks18, label, cx, y, kWhite, 0.0, Anchor::Centre);
    }

    // mockup.py hint_box(): the game's hint box (FUN_0030AC58's layout, a trapezoid 0.9 at the
    // bottom), the text centred (the game leaves an extra line's room below it; the launcher centres it), the panel
    // kept inside the frame.
    double Painter::hintBox(double cx, double top, std::string_view message, double wrap, double hs, bool draw)
    {
        if (!hasPieces())
            return top;
        const launcher::Font &f = m_art->font(GameFont::Rekord16).font;
        const auto advance = [&](std::string_view line)
        {
            double w = 0.0;
            for (const char32_t code : decodeUtf8(line))
                w += f.advance(code);
            return w;
        };
        std::vector<std::string> lines;
        std::string line;
        size_t start = 0u;
        while (start <= message.size())
        {
            const size_t end = std::min(message.find(' ', start), message.size());
            const std::string word(message.substr(start, end - start));
            const std::string candidate = line.empty() ? word : line + " " + word;
            if (!line.empty() && advance(candidate) > wrap)
            {
                lines.push_back(line);
                line = word;
            }
            else
                line = candidate;
            start = end + 1u;
        }
        lines.push_back(line);
        const std::array<float, 23> &cf = m_art->hint;
        const auto c = [&](size_t i) { return static_cast<double>(cf[i]); };
        double tw = 0.0;
        for (const std::string &l : lines)
            tw = std::max(tw, advance(l));
        const double lh = f.base + f.vspace;
        // The text's visible height (the game reserves a whole line advance under the last line).
        const double th = (lines.size() - 1u) * lh + f.base + 3.0;
        const double ty = top + (c(6) + c(0) + 4.0) * hs; // the text's top below the frame's top bar
        const double gx = cx / hs, gy = ty / hs;
        const double tlx = gx - tw / 2.0 - c(8), trx = gx + tw / 2.0 + c(9), topY = gy - c(6);
        const double blx = gx - (tw / 2.0 + c(8)) * c(11), brx = gx + (tw / 2.0 + c(9)) * c(11), bottomY = gy + th + c(6);
        const double o = c(0);
        const double bottom = (bottomY + c(0)) * hs + 8.0 * hs;
        if (!draw)
            return bottom;
        const View &v = m_view;
        const auto at = [&](double x, double y) { return Vector2{f32(v.X(x * hs)), f32(v.Y(y * hs))}; };
        // The panel: the white textboxback times HUDDATA's vertex colour (0.11, 0.28, 0.46, [12..14]) as the GS
        // modulates it, mockup.py's BLUE (measured on a frame of the game: 28, 68, 111).
        const Vector2 p0 = at(tlx - o, topY - o), p1 = at(trx + o, topY - o), p2 = at(brx + o, bottomY + o), p3 = at(blx - o, bottomY + o);
        constexpr Color blue{28, 69, 115, 255};
        DrawTriangle(p0, p3, p2, blue); // counter-clockwise on screen
        DrawTriangle(p0, p2, p1, blue);
        const struct
        {
            double ax, ay, bx, by;
        } sides[] = {{tlx + o, topY - o, trx - o, topY - o}, {blx + o, bottomY + o, brx - o, bottomY + o},
                     {tlx - o, topY + o, blx - o, bottomY - o}, {trx + o, topY + o, brx + o, bottomY - o}};
        for (const auto &s : sides)
            sprite(Sprite::Bar, (s.ax + s.bx) / 2.0 * hs, (s.ay + s.by) / 2.0 * hs, std::hypot(s.bx - s.ax, s.by - s.ay),
                   std::atan2(s.by - s.ay, s.bx - s.ax), hs);
        sprite(Sprite::Corner, tlx * hs, topY * hs, -1.0, -kPi / 2.0, hs);
        sprite(Sprite::Corner, trx * hs, topY * hs, -1.0, 0.0, hs);
        sprite(Sprite::Corner, blx * hs, bottomY * hs, -1.0, kPi, hs);
        sprite(Sprite::Corner, brx * hs, bottomY * hs, -1.0, kPi / 2.0, hs);
        for (size_t i = 0; i < lines.size(); ++i)
            text(GameFont::Rekord16, lines[i], cx, ty + i * lh * hs, kWhite, hs, Anchor::Centre);
        return bottom;
    }

    // mockup.py prompts(): "LABEL [key]" pairs centred on cx, the game's prompt style (white Rekord, the keycap after).
    std::vector<PromptPlace> Painter::prompts(const std::vector<PromptItem> &items, double y, double cx, bool draw)
    {
        std::vector<PromptPlace> places;
        double total = 0.0;
        for (const PromptItem &item : items)
        {
            double width = textWidth(GameFont::Rekord16, item.label) + 10.0;
            for (const std::string &key : item.keys)
                width += keycap(0.0, 0.0, key, false) + 6.0;
            total += width;
        }
        total += 40.0 * (items.empty() ? 0.0 : items.size() - 1.0);
        double x = cx - total / 2.0;
        const double capTop = y - 3.0 * kS, capHeight = 22.0 * kS;
        for (const PromptItem &item : items)
        {
            PromptPlace place;
            const double start = x;
            x += (draw ? text(GameFont::Rekord16, item.label, x, y, kWhite) : textWidth(GameFont::Rekord16, item.label)) + 10.0;
            for (const std::string &key : item.keys)
            {
                const double w = keycap(x, capTop, key, draw);
                place.keys.push_back(area(x, capTop, w, capHeight));
                x += w + 6.0;
            }
            place.item = area(start, capTop, x - 6.0 - start, capHeight);
            places.push_back(std::move(place));
            x += 40.0;
        }
        return places;
    }

    // mockup.py keycap() / padcap(): ReUnite's keycap (a charcoal key, soft outline) and the dark pill of a controller
    // button the game's font has no symbol for, drawn 4x, reduced to the GUI's resolution (19 units tall), then
    // enlarged with the GUI: as soft as the game's text.
    const Painter::Cap &Painter::cap(std::string_view label, bool pill)
    {
        const std::string key = std::string(pill ? "P:" : "K:") + std::string(label);
        if (const auto found = m_caps.find(key); found != m_caps.end())
            return found->second;
        constexpr int k = 4;
        constexpr double h = 19.0;
        float size = 0.0f;
        const ::Font &font = uiFace(UiFont::Semibold, pill ? 10.0 * k : 11.0 * k, size);
        const std::string text(label);
        const double textW = MeasureTextEx(font, text.c_str(), size, 0.0f).x;
        const double w = std::max(h, textW / k + (pill ? 10.0 : 9.0));
        const int bigW = static_cast<int>((w + 2.0) * k), bigH = static_cast<int>((h + 3.0) * k);
        ::Image canvas = GenImageColor(bigW, bigH, {0, 0, 0, 0});
        auto *pixels = static_cast<uint8_t *>(canvas.data);
        // Pillow's rounded_rectangle: the pixels whose centres lie in it (its corners are a quarter circle each).
        const auto rounded = [&](double x0, double y0, double x1, double y1, double radius, Color fill, Color outline, double width)
        {
            const auto inside = [](double px, double py, double ax, double ay, double bx, double by, double r)
            {
                if (bx <= ax || by <= ay)
                    return false;
                r = std::min(r, std::min(bx - ax, by - ay) / 2.0);
                const double dx = std::max({ax + r - px, 0.0, px - (bx - r)});
                const double dy = std::max({ay + r - py, 0.0, py - (by - r)});
                return px >= ax && px <= bx && py >= ay && py <= by && dx * dx + dy * dy <= r * r;
            };
            for (int yy = 0; yy < bigH; ++yy)
                for (int xx = 0; xx < bigW; ++xx)
                {
                    const double px = xx + 0.5, py = yy + 0.5;
                    if (!inside(px, py, x0, y0, x1 + 1.0, y1 + 1.0, radius))
                        continue;
                    const bool ring = width > 0.0 && !inside(px, py, x0 + width, y0 + width, x1 + 1.0 - width, y1 + 1.0 - width, radius - width);
                    const Color c = ring ? outline : fill;
                    std::memcpy(&pixels[(static_cast<size_t>(yy) * bigW + xx) * 4u], &c, 4u);
                }
        };
        if (pill)
        {
            const double radius = static_cast<int>(h) * k / 2;
            rounded(k, 2.0 * k, (w + 1.0) * k, (h + 2.0) * k, radius, {6, 6, 8, 255}, {}, 0.0);
            rounded(k, k, (w + 1.0) * k, (h + 1.0) * k, radius, {34, 34, 40, 255}, {}, 0.0);
        }
        else
        {
            rounded(k, 2.0 * k, (w + 1.0) * k, (h + 2.0) * k, 4.0 * k, {8, 8, 10, 255}, {}, 0.0);
            rounded(k, k, (w + 1.0) * k, (h + 1.0) * k, 4.0 * k, {46, 46, 52, 255}, {196, 196, 202, 255}, std::trunc(1.2 * k));
        }
        // The label centred on the key (Pillow's "mm": the middle of the advance and of ascender - descender).
        const Color ink = pill ? Color{235, 235, 235, 255} : Color{245, 245, 245, 255};
        ImageDrawTextEx(&canvas, font, text.c_str(), {f32((w + 2.0) * k / 2.0 - textW / 2.0), f32((h + 2.0) * k / 2.0 - size / 2.0)},
                        size, 0.0f, ink);
        // To the GUI's resolution with Lanczos (premultiplied, as Pillow resizes RGBA).
        std::vector<float> premul(static_cast<size_t>(bigW) * bigH * 4u);
        for (size_t i = 0; i < premul.size(); i += 4u)
        {
            const float a = pixels[i + 3u] / 255.0f;
            for (size_t c = 0; c < 3u; ++c)
                premul[i + c] = pixels[i + c] * a;
            premul[i + 3u] = pixels[i + 3u];
        }
        UnloadImage(canvas);
        const int gw = static_cast<int>(w + 2.0), gh = static_cast<int>(h + 3.0);
        std::vector<float> small = resamplePass(premul, bigW, bigH, gw, true, kLanczos);
        small = resamplePass(small, gw, bigH, gh, false, kLanczos);
        std::vector<uint8_t> rgba(small.size());
        for (size_t i = 0; i < small.size(); i += 4u)
        {
            const float a = std::clamp(small[i + 3u], 0.0f, 255.0f);
            for (size_t c = 0; c < 3u; ++c)
                rgba[i + c] = static_cast<uint8_t>(std::lround(std::clamp(small[i + c], 0.0f, a)));
            rgba[i + 3u] = static_cast<uint8_t>(std::lround(a));
        }
        Cap made;
        made.texture = uploadPremultiplied(rgba, gw, gh, false);
        made.width = gw;
        made.height = gh;
        return m_caps.emplace(key, made).first->second;
    }

    double Painter::keycap(double x, double y, std::string_view label, bool draw)
    {
        const Cap &c = cap(label, false);
        if (draw)
        {
            const View &v = m_view;
            DrawTexturePro(c.texture, rectOf(0.0, 0.0, c.width, c.height),
                           rectOf(pyRound(v.X(std::trunc(x))), pyRound(v.Y(std::trunc(y))), pyRound(c.width * kS * v.k), pyRound(c.height * kS * v.k)),
                           {0.0f, 0.0f}, 0.0f, kWhite);
        }
        return pyRound(c.width * kS);
    }

    double Painter::padcap(double x, double y, std::string_view label, bool draw)
    {
        const Cap &c = cap(label, true);
        if (draw)
        {
            const View &v = m_view;
            DrawTexturePro(c.texture, rectOf(0.0, 0.0, c.width, c.height),
                           rectOf(pyRound(v.X(std::trunc(x))), pyRound(v.Y(std::trunc(y))), pyRound(c.width * kS * v.k), pyRound(c.height * kS * v.k)),
                           {0.0f, 0.0f}, 0.0f, kWhite);
        }
        return pyRound(c.width * kS);
    }

    // ---- Segoe UI ----------------------------------------------------------------------------------------------------

    ::Font &Painter::uiFace(UiFont font, double em, float &size)
    {
        static ::Font fallback{};
        UiFace *face = m_ui[static_cast<size_t>(font)].get();
        if (!face || !face->ok)
        {
            fallback = GetFontDefault();
            size = f32(std::max(1.0, std::round(em)));
            return fallback;
        }
        // raylib loads whole pixel sizes of ascender - descender: the glyphs at the nearest one, their advances for the
        // em asked for (below), so lines are as long as Pillow's.
        const int px = std::max(1, static_cast<int>(std::lround(em * (face->ascender - face->descender) / face->unitsPerEm)));
        const int key = static_cast<int>(std::lround(em * 8.0));
        size = static_cast<float>(px);
        if (const auto found = face->sizes.find(key); found != face->sizes.end())
            return found->second;
        // ASCII and Latin-1 (a file name in an error line).
        std::vector<int> codes;
        for (int c = 32; c < 127; ++c)
            codes.push_back(c);
        for (int c = 160; c < 256; ++c)
            codes.push_back(c);
        ::Font loaded = LoadFontEx(face->path.string().c_str(), px, codes.data(), static_cast<int>(codes.size()));
        if (!IsFontValid(loaded))
        {
            face->ok = false;
            fallback = GetFontDefault();
            size = f32(std::max(1.0, std::round(em)));
            return fallback;
        }
        SetTextureFilter(loaded.texture, TEXTURE_FILTER_BILINEAR);
        // raylib truncates each glyph's advance to whole pixels; Pillow's FreeType (hinted) rounds it, at the em: the
        // mockup's lines and keycaps are that wide.
        const double scale = key / 8.0 / face->unitsPerEm;
        for (int i = 0; i < loaded.glyphCount; ++i)
        {
            int advance = 0, bearing = 0;
            stbtt_GetCodepointHMetrics(&face->info, loaded.glyphs[i].value, &advance, &bearing);
            loaded.glyphs[i].advanceX = static_cast<int>(std::lround(advance * scale));
        }
        return face->sizes.emplace(key, loaded).first->second;
    }

    double Painter::uiTextWidth(UiFont font, double em, std::string_view utf8)
    {
        float size = 0.0f;
        const ::Font &f = uiFace(font, em * m_view.k, size);
        const std::string text(utf8);
        return MeasureTextEx(f, text.c_str(), size, 0.0f).x / m_view.k;
    }

    double Painter::uiText(UiFont font, double em, std::string_view utf8, double x, double y, Color colour, Anchor anchor, bool middle)
    {
        float size = 0.0f;
        const ::Font &f = uiFace(font, em * m_view.k, size);
        const std::string text(utf8);
        const double w = MeasureTextEx(f, text.c_str(), size, 0.0f).x;
        const double dx = m_view.X(x) - (anchor == Anchor::Centre ? w / 2.0 : anchor == Anchor::Right ? w : 0.0);
        const double dy = middle ? m_view.Y(y) - size / 2.0 : m_view.Y(y);
        // raylib's font atlases hold straight alpha (white): drawn with the ordinary blending.
        BeginBlendMode(BLEND_ALPHA);
        DrawTextEx(f, text.c_str(), {f32(pyRound(dx)), f32(pyRound(dy))}, size, 0.0f, colour);
        BeginBlendMode(BLEND_ALPHA_PREMULTIPLY);
        return w / m_view.k;
    }

    // ---- Shapes ------------------------------------------------------------------------------------------------------

    void Painter::roundedRect(double x0, double y0, double x1, double y1, double radius, Color fill, Color outline, double outlineWidth)
    {
        const View &v = m_view;
        const auto draw = [&](double ax, double ay, double bx, double by, double r, Color c)
        {
            const Rectangle rect = rectOf(v.X(ax), v.Y(ay), (bx - ax) * v.k, (by - ay) * v.k);
            const double shorter = std::min(rect.width, rect.height);
            if (shorter <= 0.0)
                return;
            DrawRectangleRounded(rect, f32(std::min(1.0, 2.0 * r * v.k / shorter)), 32, premultiplied(c));
        };
        if (outlineWidth > 0.0 && outline.a != 0)
        {
            draw(x0, y0, x1 + 1.0, y1 + 1.0, radius, outline);
            draw(x0 + outlineWidth, y0 + outlineWidth, x1 + 1.0 - outlineWidth, y1 + 1.0 - outlineWidth, radius - outlineWidth, fill);
        }
        else
            draw(x0, y0, x1 + 1.0, y1 + 1.0, radius, fill);
    }

    void Painter::disc(double cx, double cy, double radius, Color fill, Color outline, double outlineWidth)
    {
        const View &v = m_view;
        const Vector2 centre{f32(v.X(cx + 0.5)), f32(v.Y(cy + 0.5))};
        if (fill.a != 0)
            DrawCircleV(centre, f32(radius * v.k), premultiplied(fill));
        if (outlineWidth > 0.0 && outline.a != 0)
            DrawRing(centre, f32((radius - outlineWidth) * v.k), f32(radius * v.k), 0.0f, 360.0f, 96, premultiplied(outline));
    }

    void Painter::bar(double x0, double y0, double x1, double y1, Color colour)
    {
        const View &v = m_view;
        const double left = pyRound(v.X(x0)), top = pyRound(v.Y(y0));
        DrawRectangleRec(rectOf(left, top, pyRound(v.X(x1)) - left, pyRound(v.Y(y1)) - top), premultiplied(colour));
    }

    double Painter::progressBar(double x0, double x1, double y, double fraction)
    {
        // mockup.py's numbers: 13 GUI units high (whole px), the rim 1.4 px, the fill 3 px inside it with its own
        // rounded ends, drawn only once it is wider than those ends.
        // (mockup.py draws it 4x larger and reduces it: the radius and the rim are whole quarters of a px.)
        const double h = std::trunc(13.0 * kS), w = std::trunc(x1 - x0), r = std::trunc(13.0 * kS * 2.0) / 4.0;
        const double left = std::trunc(x0), top = std::trunc(y);
        // The track over what is behind it, then its rim on top (Pillow fills inside the outline, it does not lay the
        // translucent fill over it). raylib draws a rounded outline outside the rectangle it is given: the inner one.
        const View &v = m_view;
        constexpr double rim = 1.25;
        roundedRect(left, top, left + w - 1.0, top + h - 1.0, r, {4, 18, 12, 235});
        const Rectangle inner = rectOf(v.X(left + rim), v.Y(top + rim), (w - 2.0 * rim) * v.k, (h - 2.0 * rim) * v.k);
        DrawRectangleRoundedLinesEx(inner, f32(std::min(1.0, 2.0 * (r - rim) * v.k / std::min(inner.width, inner.height))), 32,
                                    f32(rim * v.k), premultiplied({170, 200, 180, 255}));
        const double fw = std::trunc((w - 6.0) * std::clamp(fraction, 0.0, 1.0) * 4.0) / 4.0;
        const double fh = h - 6.0, fr = r - 3.0;
        if (fw <= 2.0 * r - 6.0)
            return 13.0 * kS;
        // The fill row by row in the target's pixels: its colour from the top down, its rounded ends' width per row
        // (the partly covered pixel at each end drawn with its coverage).
        const double fx = left + 3.0, fy = top + 3.0;
        const double radius = std::min(fr, fw / 2.0);
        const int rowFirst = static_cast<int>(std::floor(v.Y(fy))), rowLast = static_cast<int>(std::ceil(v.Y(fy + fh)));
        for (int row = rowFirst; row < rowLast; ++row)
        {
            const double cy = (row + 0.5 - v.oy) / v.k - fy; // the row's centre, design px below the fill's top
            if (cy < 0.0 || cy > fh)
                continue;
            const double t = cy / fh;
            const Color colour{static_cast<unsigned char>(170.0 - 80.0 * t), static_cast<unsigned char>(255.0 - 45.0 * t),
                               static_cast<unsigned char>(110.0 - 60.0 * t), 255};
            const double dy = std::max({0.0, radius - cy, cy - (fh - radius)});
            const double inset = dy > 0.0 ? radius - std::sqrt(std::max(0.0, radius * radius - dy * dy)) : 0.0;
            const double a = v.X(fx + inset), b = v.X(fx + fw - inset);
            if (b <= a)
                continue;
            const int ia = static_cast<int>(std::ceil(a)), ib = static_cast<int>(std::floor(b));
            if (ib > ia)
                DrawRectangle(ia, row, ib - ia, 1, premultiplied(colour));
            if (ia - a > 0.0)
                DrawRectangle(ia - 1, row, 1, 1, premultiplied(colour, ia - a));
            if (b - ib > 0.0)
                DrawRectangle(ib, row, 1, 1, premultiplied(colour, b - ib));
        }
        return 13.0 * kS;
    }
}
