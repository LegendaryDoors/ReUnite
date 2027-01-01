// Nicktoons: Battle for Volcano Island's launcher: its description and its look, the game's own menu style
// (the design: games/volcano/tools/launcher_mockup.py, in its 1920x1080 px).
// All of it from the player's disc:
//   - the background is the menus' purple vortex: GUI.TTL's VortexStreak (format 0x105) along a spiralling tunnel,
//     turning slowly (a shader; the mockup's vortex() at t = 3 s), tinted so its mean is the game's main menu's;
//   - the PLAY page shows the title's logo (BKG_NBFVI_HASALPHA_ENG, its own alpha);
//   - the windows are the menus' bamboo frame (Dialogs\UI_Icons04.tga in GUI_DIALOGS.TTL: bamboo_corner1, mirrored for
//     each corner, and bamboo_edgehorz1, turned upright for the sides) on their blue panel, the title inside at the top;
//   - text in Rekord_16 (the entries olive-yellow, the chosen one white; a setting's value light grey between the game's
//     white choice triangles, Scroll_Left / Scroll_Right) and CCThatsAllFolks_18 (the titles, orange); the pad's
//     symbols are Rekord_16's own glyphs;
//   - the keycaps are ReUnite's, the prompts the game's way round: the key, then what it does.
#include "launcher_look.h"

#include "disc.h"
#include "launcher/launcher_look.h"

#include "raylib.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace reunite::volcano
{
    namespace
    {
        using namespace reunite::launcher;
        using ui::Anchor;
        using ui::GameFont;
        using ui::kS;

        constexpr double kW = ui::kDesignW, kH = ui::kDesignH;
        constexpr double kPi = 3.14159265358979323846;

        // The mockup's colours and scales.
        constexpr Color kLabel{222, 205, 70, 255};     // an entry
        constexpr Color kLit{255, 255, 255, 255};      // the chosen one
        constexpr Color kValue{205, 205, 215, 255};    // a setting's value
        constexpr Color kTitle{255, 150, 40, 255};     // a window's title, the first-run page's accent
        constexpr Color kHeading{190, 205, 230, 255};  // KEYS, PAD
        constexpr Color kVersion{200, 180, 220, 255};
        constexpr Color kPanel{78, 104, 150, 215};     // the windows' blue
        constexpr double kRow = 2.3;                   // Rekord_16's scale for the rows
        constexpr double kTitleScale = 3.6;            // CCThatsAllFolks_18's for the titles
        constexpr double kPlayScale = 3.4;             // the PLAY entry
        constexpr double kStep = 66.0;                 // a row's height
        constexpr double kCapMid = 10.0 * kS;          // a keycap's key face's middle below its top
        constexpr double kCapH = 53.0;                 // its height (round(22 * S))

        // The vortex (mockup vortex()): once round the tunnel, and along it by the log of the distance from the centre
        // (twisted by it), a little wider than tall, darker towards the middle; the game's main menu's mean colour.
        constexpr double kAround = 1.0, kTwist = 0.35, kAlong = 0.25, kAspect = 1.3;
        constexpr double kVortexMean[3] = {58.0, 22.0, 97.0};
        constexpr double kTurn = 0.02;   // per second: once round in 50 s
        constexpr double kPhaseAt3 = 0.2; // the mockup's, at the snapshots' t = 3 s

        constexpr const char *kVortexShader = R"(#version 330
in vec2 fragTexCoord;
out vec4 finalColor;
uniform sampler2D texture0;
uniform vec2 targetSize;
uniform vec2 origin;
uniform float scale;
uniform float phase;
uniform vec3 gain;
const float W = 1920.0;
const float H = 1080.0;
vec3 vortexAt(vec2 d)
{
    float dx = d.x - W * 0.5;
    float dy = (d.y - H * 0.5) * 1.3;
    float r = sqrt(dx * dx + dy * dy) + 1.0;
    float lr = log(r / H);
    float theta = atan(dy, dx) / 6.283185307179586;
    vec2 size = vec2(textureSize(texture0, 0));
    vec2 uv = vec2(theta * 1.0 + lr * 0.35 + phase, lr * 0.25 - phase * 0.5);
    vec3 c = texture(texture0, uv + 0.5 / size).rgb;
    return c * clamp(0.55 + 0.45 * (r / (H * 0.6)), 0.0, 1.0);
}
void main()
{
    vec2 p = fragTexCoord * targetSize;
    vec3 sum = vec3(0.0);
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i)
            sum += vortexAt((p + (vec2(float(i), float(j)) - 0.5) * 0.5 - origin) / scale);
    finalColor = vec4(clamp(sum * 0.25 * gain, 0.0, 1.0), 1.0);
}
)";

        // What the look reads from the disc.
        constexpr std::string_view kSectionLibraries[] = {"DATA/MATLIBS/GUI_DIALOGS.TTL"};
        constexpr std::string_view kSections[] = {"bamboo_corner1", "bamboo_edgehorz1", "Scroll_Left", "Scroll_Right"};
        constexpr TextureRef kTextures[] = {{"DATA/GUI/GUI.TTL", "VortexStreak.tga"}};
        constexpr std::string_view kFonts[] = {"Rekord_16", "CCThatsAllFolks_18"};
        constexpr std::string_view kPictures[] = {kTitleLogoPicture};
        constexpr ArtList kArt{kSectionLibraries, kSections, kTextures, kFonts, kPictures, false};

        // The pieces, premultiplied (0..255 floats).
        enum Piece
        {
            kCorner,      // bamboo_corner1: the top-right corner, its long arms running left and down
            kEdgeH,       // bamboo_edgehorz1
            kEdgeV,       // it turned upright (TEXSEC's bamboo_edgevert1 is other art on this atlas)
            kScrollLeft,  // a white triangle pointing left
            kScrollRight, // pointing right
            kLogo,        // the title's logo, cut to its visible pixels
            kPieces
        };
        struct Pixels
        {
            std::vector<float> rgba;
            int w = 0, h = 0;
        };
        // A piece resized (Pillow's LANCZOS, as the mockup's) to its size on the target, and where its opaque texels
        // (alpha above 100) lie, before any flip: the middle of its opaque rows and columns, and for the corner where
        // its poles cross (its vertical arm alone in the bottom quarter, its horizontal arm alone in the left one).
        struct Sized
        {
            Texture2D texture{};
            int w = 0, h = 0;
            double midRow = 0.0, midCol = 0.0, crossX = 0.0, crossY = 0.0;
        };

        Pixels pixelsOf(const launcher::Image &image)
        {
            return {ui::premultipliedPixels(image), image.width, image.height};
        }

        // The middle of the true entries, (first + last + 1) / 2; the whole's middle when there are none.
        double opaqueMiddle(const std::vector<bool> &mask)
        {
            int first = -1, last = -1;
            for (int i = 0; i < static_cast<int>(mask.size()); ++i)
                if (mask[static_cast<size_t>(i)])
                {
                    if (first < 0)
                        first = i;
                    last = i;
                }
            return first < 0 ? mask.size() / 2.0 : (first + last + 1) / 2.0;
        }

        Pixels turnedUpright(const Pixels &p)
        {
            // Pillow's rotate(90, expand): counter-clockwise; (x, y) of the turned piece is (w - 1 - y, x) of the source.
            Pixels out{std::vector<float>(p.rgba.size()), p.h, p.w};
            for (int y = 0; y < out.h; ++y)
                for (int x = 0; x < out.w; ++x)
                    std::copy_n(&p.rgba[(static_cast<size_t>(x) * p.w + (p.w - 1 - y)) * 4u], 4u, &out.rgba[(static_cast<size_t>(y) * out.w + x) * 4u]);
            return out;
        }

        class VolcanoLook final : public Look
        {
        public:
            ~VolcanoLook() override { unload(); }

            void init() override
            {
                m_paint.init();
                if (m_shader.id == 0u)
                {
                    m_shader = LoadShaderFromMemory(nullptr, kVortexShader);
                    m_shaderOk = IsShaderValid(m_shader) && m_shader.id != 0u;
                    if (m_shaderOk)
                    {
                        m_locTarget = GetShaderLocation(m_shader, "targetSize");
                        m_locOrigin = GetShaderLocation(m_shader, "origin");
                        m_locScale = GetShaderLocation(m_shader, "scale");
                        m_locPhase = GetShaderLocation(m_shader, "phase");
                        m_locGain = GetShaderLocation(m_shader, "gain");
                    }
                    else
                        std::fprintf(stderr, "[launcher] the vortex's shader did not build: a still picture instead\n");
                }
            }

            [[nodiscard]] const ArtList &art() const override { return kArt; }

            bool useArt(const DiscArt &art) override
            {
                const launcher::Image *corner = art.section("bamboo_corner1"), *edge = art.section("bamboo_edgehorz1");
                const launcher::Image *left = art.section("Scroll_Left"), *right = art.section("Scroll_Right");
                const launcher::Image *streak = art.texture("VortexStreak.tga"), *logo = art.picture(kTitleLogoPicture);
                for (const launcher::Image *image : {corner, edge, left, right, streak, logo})
                    if (!image || image->width <= 0 || image->height <= 0)
                        return false;
                if (!m_paint.loadArt(art) || !m_paint.hasFont(GameFont::Rekord16) || !m_paint.hasFont(GameFont::Folks18))
                    return false;
                releaseArt();
                m_pieces[kCorner] = pixelsOf(*corner);
                m_pieces[kEdgeH] = pixelsOf(*edge);
                m_pieces[kEdgeV] = turnedUpright(m_pieces[kEdgeH]);
                m_pieces[kScrollLeft] = pixelsOf(*left);
                m_pieces[kScrollRight] = pixelsOf(*right);
                m_pieces[kLogo] = logoOf(*logo);
                loadVortex(*streak);
                m_hasArt = true;
                return true;
            }

            [[nodiscard]] bool hasArt() const override { return m_hasArt; }

            void unload() override
            {
                releaseArt();
                m_paint.unload();
                if (m_shaderOk)
                    UnloadShader(m_shader);
                m_shader = Shader{};
                m_shaderOk = false;
            }

            [[nodiscard]] const ui::View &view() const override { return m_paint.view(); }

            void draw(const PageView &page, int width, int height, double t, std::vector<Hot> &hots) override
            {
                m_paint.beginFrame(width, height, t);
                m_hots = &hots;
                m_phase = kPhaseAt3 + (t - 3.0) * kTurn;
                switch (page.page)
                {
                case PageId::Play:
                    drawPlay(page);
                    break;
                case PageId::Controls:
                    drawControls(page);
                    break;
                case PageId::Picture:
                    drawPicture(page);
                    break;
                case PageId::FirstRun:
                    ui::firstRunPage(m_paint, page, {kTitle, kTitle, {45, 18, 8, 255}}, hots);
                    break;
                case PageId::Pack: // no HD texture packs for this game
                    background(false);
                    break;
                }
                m_hots = nullptr;
            }

        private:
            ui::Painter m_paint;
            std::vector<Hot> *m_hots = nullptr;
            bool m_hasArt = false;
            std::array<Pixels, kPieces> m_pieces;
            std::map<std::array<int, 4>, Sized> m_sized; // (piece, width, height, flips)

            // The vortex: its texture (wrapped), the shader, the tint, and the still picture when the shader is missing.
            Pixels m_streak; // RGB in .rgba, 0..255
            Texture2D m_streakTexture{};
            Texture2D m_still{};
            Shader m_shader{};
            bool m_shaderOk = false;
            int m_locTarget = -1, m_locOrigin = -1, m_locScale = -1, m_locPhase = -1, m_locGain = -1;
            std::array<float, 3> m_gain{1.0f, 1.0f, 1.0f};
            double m_phase = kPhaseAt3;

            void releaseArt()
            {
                for (auto &[key, sized] : m_sized)
                    UnloadTexture(sized.texture);
                m_sized.clear();
                if (m_streakTexture.id != 0u)
                    UnloadTexture(m_streakTexture);
                if (m_still.id != 0u)
                    UnloadTexture(m_still);
                m_streakTexture = m_still = Texture2D{};
                m_hasArt = false;
            }

            // ---- The art ----

            // The logo cut to its visible pixels (alpha above 8), as the mockup's alpha_logo().
            static Pixels logoOf(const launcher::Image &picture)
            {
                int x0 = picture.width, y0 = picture.height, x1 = -1, y1 = -1;
                for (int y = 0; y < picture.height; ++y)
                    for (int x = 0; x < picture.width; ++x)
                        if (picture.rgba[(static_cast<size_t>(y) * picture.width + x) * 4u + 3u] > 8u)
                        {
                            x0 = std::min(x0, x);
                            y0 = std::min(y0, y);
                            x1 = std::max(x1, x);
                            y1 = std::max(y1, y);
                        }
                if (x1 < x0)
                    return pixelsOf(picture);
                launcher::Image cut{x1 - x0 + 1, y1 - y0 + 1, {}};
                for (int y = y0; y <= y1; ++y)
                {
                    const auto row = picture.rgba.begin() + (static_cast<ptrdiff_t>(y) * picture.width + x0) * 4;
                    cut.rgba.insert(cut.rgba.end(), row, row + static_cast<ptrdiff_t>(cut.width) * 4);
                }
                return pixelsOf(cut);
            }

            // The vortex at a design px for `phase`, the shaded texture's RGB (0..255): the shader's vortexAt().
            [[nodiscard]] std::array<double, 3> vortexAt(double x, double y, double phase) const
            {
                const double dx = x - kW * 0.5, dy = (y - kH * 0.5) * kAspect;
                const double r = std::hypot(dx, dy) + 1.0;
                const double lr = std::log(r / kH);
                const double theta = std::atan2(dy, dx) / (2.0 * kPi);
                const int w = m_streak.w, h = m_streak.h;
                const double u = (theta * kAround + lr * kTwist + phase) * w, v = (lr * kAlong - phase * 0.5) * h;
                const double fu = std::floor(u), fv = std::floor(v);
                const double ax = u - fu, ay = v - fv;
                const int x0 = ((static_cast<int>(fu) % w) + w) % w, y0 = ((static_cast<int>(fv) % h) + h) % h;
                const int x1 = (x0 + 1) % w, y1 = (y0 + 1) % h;
                const double shade = std::clamp(0.55 + 0.45 * (r / (kH * 0.6)), 0.0, 1.0);
                std::array<double, 3> c{};
                for (int k = 0; k < 3; ++k)
                {
                    const auto at = [&](int xx, int yy) { return static_cast<double>(m_streak.rgba[(static_cast<size_t>(yy) * w + xx) * 4u + k]); };
                    const double top = at(x0, y0) * (1.0 - ax) + at(x1, y0) * ax;
                    const double bottom = at(x0, y1) * (1.0 - ax) + at(x1, y1) * ax;
                    c[static_cast<size_t>(k)] = (top * (1.0 - ay) + bottom * ay) * shade;
                }
                return c;
            }

            void loadVortex(const launcher::Image &streak)
            {
                m_streak = {std::vector<float>(streak.rgba.begin(), streak.rgba.end()), streak.width, streak.height};
                // The tint: the mean of the design picture (2x2 px cells) to the game's.
                constexpr int kCellsX = 960, kCellsY = 540;
                std::array<double, 3> sum{};
                for (int j = 0; j < kCellsY; ++j)
                    for (int i = 0; i < kCellsX; ++i)
                    {
                        const auto c = vortexAt((i + 0.5) * kW / kCellsX, (j + 0.5) * kH / kCellsY, kPhaseAt3);
                        for (size_t k = 0; k < 3u; ++k)
                            sum[k] += c[k];
                    }
                for (size_t k = 0; k < 3u; ++k)
                {
                    const double mean = sum[k] / (static_cast<double>(kCellsX) * kCellsY);
                    m_gain[k] = static_cast<float>(mean > 0.0 ? kVortexMean[k] / mean : 1.0);
                }
                std::fprintf(stderr, "[launcher] vortex tint: %.3f %.3f %.3f\n", m_gain[0], m_gain[1], m_gain[2]);
                // The texture, opaque, wrapped both ways.
                std::vector<uint8_t> rgba(streak.rgba);
                for (size_t i = 3u; i < rgba.size(); i += 4u)
                    rgba[i] = 255u;
                ::Image image{rgba.data(), streak.width, streak.height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                m_streakTexture = LoadTextureFromImage(image);
                SetTextureFilter(m_streakTexture, TEXTURE_FILTER_BILINEAR);
                SetTextureWrap(m_streakTexture, TEXTURE_WRAP_REPEAT);
                if (!m_shaderOk)
                {
                    // A still picture at a quarter of the design's size.
                    constexpr int kStillW = 480, kStillH = 270;
                    std::vector<uint8_t> still(static_cast<size_t>(kStillW) * kStillH * 4u, 255u);
                    for (int j = 0; j < kStillH; ++j)
                        for (int i = 0; i < kStillW; ++i)
                        {
                            const auto c = vortexAt((i + 0.5) * kW / kStillW, (j + 0.5) * kH / kStillH, kPhaseAt3);
                            for (size_t k = 0; k < 3u; ++k)
                                still[(static_cast<size_t>(j) * kStillW + i) * 4u + k] =
                                    static_cast<uint8_t>(std::clamp(c[k] * m_gain[k], 0.0, 255.0));
                        }
                    ::Image picture{still.data(), kStillW, kStillH, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                    m_still = LoadTextureFromImage(picture);
                    SetTextureFilter(m_still, TEXTURE_FILTER_BILINEAR);
                }
            }

            // A piece at w x h target px, flipped (1: left to right, 2: top to bottom), made once per size.
            const Sized &sized(Piece piece, int w, int h, int flips = 0)
            {
                w = std::max(1, w);
                h = std::max(1, h);
                const std::array<int, 4> key{static_cast<int>(piece), w, h, flips};
                if (const auto found = m_sized.find(key); found != m_sized.end())
                    return found->second;
                if (m_sized.size() >= 96u) // a window being resized: keep the cache small
                {
                    for (auto &[k, s] : m_sized)
                        UnloadTexture(s.texture);
                    m_sized.clear();
                }
                const Pixels &source = m_pieces[static_cast<size_t>(piece)];
                std::vector<float> px = ui::resize(source.rgba, source.w, source.h, w, h, ui::Resample::Lanczos);
                const auto opaque = [&](int x, int y) { return px[(static_cast<size_t>(y) * w + x) * 4u + 3u] > 100.0f; };
                Sized out;
                out.w = w;
                out.h = h;
                std::vector<bool> rows(static_cast<size_t>(h)), cols(static_cast<size_t>(w)), crossCols(static_cast<size_t>(w)),
                    crossRows(static_cast<size_t>(h));
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        if (opaque(x, y))
                        {
                            rows[static_cast<size_t>(y)] = true;
                            cols[static_cast<size_t>(x)] = true;
                            if (y >= h * 3 / 4)
                                crossCols[static_cast<size_t>(x)] = true;
                            if (x < w / 4)
                                crossRows[static_cast<size_t>(y)] = true;
                        }
                out.midRow = opaqueMiddle(rows);
                out.midCol = opaqueMiddle(cols);
                out.crossX = opaqueMiddle(crossCols);
                out.crossY = opaqueMiddle(crossRows);
                if (flips != 0)
                {
                    std::vector<float> flipped(px.size());
                    for (int y = 0; y < h; ++y)
                        for (int x = 0; x < w; ++x)
                        {
                            const int sx = (flips & 1) ? w - 1 - x : x, sy = (flips & 2) ? h - 1 - y : y;
                            std::copy_n(&px[(static_cast<size_t>(sy) * w + sx) * 4u], 4u, &flipped[(static_cast<size_t>(y) * w + x) * 4u]);
                        }
                    px.swap(flipped);
                }
                out.texture = ui::premultipliedTexture(px, w, h);
                return m_sized.emplace(key, out).first->second;
            }

            // The piece's size in design px at k design px per texel (the mockup's scaled()).
            [[nodiscard]] std::pair<double, double> designSize(Piece piece, double k) const
            {
                const Pixels &p = m_pieces[static_cast<size_t>(piece)];
                return {ui::pyRound(p.w * k), ui::pyRound(p.h * k)};
            }

            // A piece of w x h design px with its top-left at (x, y) design px.
            void place(Piece piece, double x, double y, double w, double h, Color tint = kLit, int flips = 0)
            {
                const ui::View &v = m_paint.view();
                const Sized &s = sized(piece, static_cast<int>(ui::pyRound(w * v.k)), static_cast<int>(ui::pyRound(h * v.k)), flips);
                DrawTexturePro(s.texture, {0.0f, 0.0f, static_cast<float>(s.w), static_cast<float>(s.h)},
                               {static_cast<float>(ui::pyRound(v.X(x))), static_cast<float>(ui::pyRound(v.Y(y))), static_cast<float>(s.w),
                                static_cast<float>(s.h)},
                               {0.0f, 0.0f}, 0.0f, ui::premultipliedColour(tint));
            }

            // ---- Pieces of the pages ----

            // The vortex over the whole target; the logo on the PLAY page (the other pages show the vortex alone, as the
            // game's option pages do).
            void background(bool logo)
            {
                const ui::View &v = m_paint.view();
                if (m_shaderOk && m_streakTexture.id != 0u)
                {
                    const float target[2] = {static_cast<float>(v.width), static_cast<float>(v.height)};
                    const float origin[2] = {static_cast<float>(v.ox), static_cast<float>(v.oy)};
                    const float scale = static_cast<float>(v.k), phase = static_cast<float>(m_phase);
                    BeginShaderMode(m_shader);
                    SetShaderValue(m_shader, m_locTarget, target, SHADER_UNIFORM_VEC2);
                    SetShaderValue(m_shader, m_locOrigin, origin, SHADER_UNIFORM_VEC2);
                    SetShaderValue(m_shader, m_locScale, &scale, SHADER_UNIFORM_FLOAT);
                    SetShaderValue(m_shader, m_locPhase, &phase, SHADER_UNIFORM_FLOAT);
                    SetShaderValue(m_shader, m_locGain, m_gain.data(), SHADER_UNIFORM_VEC3);
                    DrawTexturePro(m_streakTexture, {0.0f, 0.0f, static_cast<float>(m_streakTexture.width), static_cast<float>(m_streakTexture.height)},
                                   {0.0f, 0.0f, target[0], target[1]}, {0.0f, 0.0f}, 0.0f, WHITE);
                    EndShaderMode();
                }
                else if (m_still.id != 0u)
                    DrawTexturePro(m_still, {0.0f, 0.0f, static_cast<float>(m_still.width), static_cast<float>(m_still.height)},
                                   {0.0f, 0.0f, static_cast<float>(v.width), static_cast<float>(v.height)}, {0.0f, 0.0f}, 0.0f, WHITE);
                if (!logo)
                    return;
                const Pixels &p = m_pieces[kLogo];
                const double w = 860.0, h = ui::pyRound(p.h * w / p.w);
                place(kLogo, ui::pyRound(500.0 - w / 2.0), ui::pyRound(470.0 - h / 2.0), w, h);
            }

            // The menus' window (the mockup's bamboo_window()): the blue panel, the bamboo edges stretched along each side
            // with the pole's middle on the panel's edge, the lashed corners on top, k design px per texel. Each corner
            // is bamboo_corner1 mirrored as its place needs, placed by where its poles cross, so its poles and their soft
            // shadow continue the edges'.
            void bambooWindow(double x0, double y0, double x1, double y1, double k = kS)
            {
                const ui::View &v = m_paint.view();
                const double left = std::trunc(x0), top = std::trunc(y0), w = std::trunc(x1 - x0), h = std::trunc(y1 - y0);
                const double px0 = ui::pyRound(v.X(left)), py0 = ui::pyRound(v.Y(top));
                DrawRectangleRec({static_cast<float>(px0), static_cast<float>(py0), static_cast<float>(ui::pyRound(v.X(left + w)) - px0),
                                  static_cast<float>(ui::pyRound(v.Y(top + h)) - py0)},
                                 ui::premultipliedColour(kPanel));
                const Pixels &edge = m_pieces[kEdgeH];
                const int thick = static_cast<int>(ui::pyRound(ui::pyRound(edge.h * k) * v.k));
                const Sized &barH = sized(kEdgeH, static_cast<int>(ui::pyRound(w * v.k)), thick);
                const Sized &barV = sized(kEdgeV, thick, static_cast<int>(ui::pyRound(h * v.k)));
                const auto draw = [](const Sized &s, double x, double y)
                {
                    DrawTexturePro(s.texture, {0.0f, 0.0f, static_cast<float>(s.w), static_cast<float>(s.h)},
                                   {static_cast<float>(x), static_cast<float>(y), static_cast<float>(s.w), static_cast<float>(s.h)},
                                   {0.0f, 0.0f}, 0.0f, WHITE);
                };
                for (const double y : {y0, y1})
                    draw(barH, px0, ui::pyRound(v.Y(y) - barH.midRow));
                for (const double x : {x0, x1})
                    draw(barV, ui::pyRound(v.X(x) - barV.midCol), py0);
                const auto [cw, ch] = designSize(kCorner, k);
                const int tw = static_cast<int>(ui::pyRound(cw * v.k)), th = static_cast<int>(ui::pyRound(ch * v.k));
                const Sized &plain = sized(kCorner, tw, th);
                const struct
                {
                    double x, y;
                    int flips;
                } corners[] = {{x1, y0, 0}, {x0, y0, 1}, {x1, y1, 2}, {x0, y1, 3}};
                for (const auto &c : corners)
                {
                    const double ox = (c.flips & 1) ? tw - plain.crossX : plain.crossX;
                    const double oy = (c.flips & 2) ? th - plain.crossY : plain.crossY;
                    draw(sized(kCorner, tw, th, c.flips), ui::pyRound(v.X(c.x) - ox), ui::pyRound(v.Y(c.y) - oy));
                }
            }

            // A page's window: the bamboo frame, its title inside at the top.
            void window(std::string_view title, double x0, double y0, double x1, double y1)
            {
                bambooWindow(x0, y0, x1, y1);
                m_paint.text(GameFont::Folks18, title, (x0 + x1) / 2.0, y0 + 35.0, kTitle, kTitleScale, Anchor::Centre);
            }

            // A row's centre line: the middle of its capitals.
            [[nodiscard]] double rowMiddle(double y) const
            {
                const ui::InkBox box = m_paint.ink(GameFont::Rekord16, "RESOLUTION", kRow);
                return y + (box.top + box.bottom) / 2.0;
            }

            void hot(double x, double y, double w, double h, HotKind kind, int index)
            {
                m_hots->push_back({ui::area(x, y, w, h), kind, index, -1});
            }

            // What a setting is called here: BUTTONS for BUTTON PROMPTS (the PLAY window's width).
            static std::string labelOf(const SettingRow &row)
            {
                return row.id == SettingId::ButtonPrompts ? "BUTTONS" : row.label;
            }

            // A setting the way the game's option pages show one: its name on the left, its value between the game's
            // triangles on the right, pointing out, white when chosen, else dimmed.
            void setting(double x0, double x1, double y, const PageRow &page, bool selected, int index)
            {
                const SettingRow &row = *page.setting;
                const double mid = rowMiddle(y);
                m_paint.text(GameFont::Rekord16, labelOf(row), x0 + 70.0, y, selected ? kLit : kLabel, kRow);
                hot(x0 + 40.0, mid - kStep / 2.0, x1 - x0 - 80.0, kStep, HotKind::Row, index);
                if (page.none)
                {
                    m_paint.text(GameFont::Rekord16, "NONE", x1 - 70.0, y, selected ? kLit : kValue, kRow, Anchor::Right);
                    return;
                }
                const auto [rw, rh] = designSize(kScrollRight, 1.0);
                const auto [lw, lh] = designSize(kScrollLeft, 1.0);
                const Color tint = selected ? kLit : Color{204, 204, 204, 255};
                double x = x1 - 70.0 - rw;
                place(kScrollRight, ui::pyRound(x), ui::pyRound(mid - rh / 2.0), rw, rh, tint);
                const double right = x + rw;
                x -= 16.0;
                const double vw = m_paint.text(GameFont::Rekord16, row.currentLabel, x, y, selected ? kLit : kValue, kRow, Anchor::Right);
                x -= vw + 16.0 + lw;
                place(kScrollLeft, ui::pyRound(x), ui::pyRound(mid - lh / 2.0), lw, lh, tint);
                const double half = (right - x) / 2.0;
                hot(x - 8.0, mid - kStep / 2.0, half + 8.0, kStep, HotKind::Prev, index);
                hot(x + half, mid - kStep / 2.0, half + 8.0, kStep, HotKind::Next, index);
            }

            // An entry that does something (a page, QUIT): centred, white when chosen.
            void action(double x0, double x1, double y, const std::string &label, bool selected, int index)
            {
                m_paint.text(GameFont::Rekord16, label, (x0 + x1) / 2.0, y, selected ? kLit : kLabel, kRow, Anchor::Centre);
                hot(x0 + 40.0, rowMiddle(y) - kStep / 2.0, x1 - x0 - 80.0, kStep, HotKind::Row, index);
            }

            [[nodiscard]] std::vector<std::string> wrap(std::string_view message, double width, double scale) const
            {
                std::vector<std::string> lines;
                std::string line;
                size_t start = 0u;
                while (start <= message.size())
                {
                    const size_t end = std::min(message.find(' ', start), message.size());
                    const std::string word(message.substr(start, end - start));
                    const std::string candidate = line.empty() ? word : line + " " + word;
                    if (!line.empty() && m_paint.textWidth(GameFont::Rekord16, candidate, scale) > width)
                    {
                        lines.push_back(line);
                        line = word;
                    }
                    else
                        line = candidate;
                    start = end + 1u;
                }
                lines.push_back(line);
                return lines;
            }

            // The chosen entry's help in a small bamboo window, white Rekord (the game's Hint_ pieces in TEXSEC do not
            // line up on this atlas). Returns its bottom; draw = false measures only.
            double hint(double cx, double top, std::string_view message, double width = 1000.0, double scale = 1.9, bool draw = true)
            {
                if (message.empty())
                    return top;
                const std::vector<std::string> lines = wrap(message, width, scale);
                const double lh = m_paint.lineHeight(GameFont::Rekord16) * scale;
                const ui::InkBox box = m_paint.ink(GameFont::Rekord16, "Press", scale);
                double tw = 0.0;
                for (const std::string &line : lines)
                    tw = std::max(tw, m_paint.textWidth(GameFont::Rekord16, line, scale));
                constexpr double kPadX = 56.0, kPadY = 30.0;
                const double y1 = top + 2.0 * kPadY + (lines.size() - 1.0) * lh + (box.bottom - box.top);
                if (!draw)
                    return y1;
                bambooWindow(cx - tw / 2.0 - kPadX, top, cx + tw / 2.0 + kPadX, y1, 1.5);
                for (size_t i = 0; i < lines.size(); ++i)
                    m_paint.text(GameFont::Rekord16, lines[i], cx, top + kPadY - box.top + i * lh, kLit, scale, Anchor::Centre);
                return y1;
            }

            // The keys and what they do, centred on cx with the keycaps' tops at y: the game's way round (the key, then
            // the word, as its "X Confirm"), the words in its prompts' olive-yellow.
            void prompts(const std::vector<Prompt> &items, double cx, double y, double scale = 2.1)
            {
                constexpr double kGap = 56.0;
                double total = 0.0;
                for (const Prompt &item : items)
                {
                    for (const std::string &key : item.keys)
                        total += m_paint.keycap(0.0, 0.0, key, false) + 6.0;
                    total += 10.0 + m_paint.textWidth(GameFont::Rekord16, item.label, scale);
                }
                total += kGap * (items.empty() ? 0.0 : items.size() - 1.0);
                const ui::InkBox box = m_paint.ink(GameFont::Rekord16, "QUIT", scale);
                double x = cx - total / 2.0;
                std::vector<ui::PromptPlace> places;
                for (const Prompt &item : items)
                {
                    ui::PromptPlace place;
                    const double start = x;
                    for (const std::string &key : item.keys)
                    {
                        const double w = m_paint.keycap(x, y, key);
                        place.keys.push_back(ui::area(x, y, w, kCapH));
                        x += w + 6.0;
                    }
                    x += 10.0;
                    x += m_paint.text(GameFont::Rekord16, item.label, x, y + kCapMid - (box.top + box.bottom) / 2.0, kLabel, scale);
                    place.item = ui::area(start, y, x - start, kCapH);
                    places.push_back(std::move(place));
                    x += kGap;
                }
                ui::promptHots(places, items, *m_hots);
            }

            // ---- The pages ----

            // PLAY stands out by its size (the title still the biggest) and the game's triangles pointing at it; the
            // settings and the other pages under it.
            void drawPlay(const PageView &page)
            {
                background(true);
                // The window fits its rows (PLAY, the settings, CONTROLS, PICTURE, QUIT; QUIT keeps the mockup's distance
                // from the bottom pole): the mockup's nine sit at 120..900, more rows grow it mostly upwards, so the prompts
                // under it stay clear of the version in the corner.
                const double height = 135.0 + 85.0 + static_cast<double>(std::max<size_t>(page.rows.size(), 2u) - 2u) * kStep + 98.0;
                const double grow = height - 780.0, up = std::round(grow * 0.7);
                const double x0 = 1150.0, y0 = 120.0 - up, x1 = 1810.0, y1 = 900.0 + grow - up, cx = (x0 + x1) / 2.0;
                bambooWindow(x0, y0, x1, y1);
                m_paint.text(GameFont::Folks18, "REUNITE", cx, y0 + 35.0, kTitle, kTitleScale, Anchor::Centre);
                double y = y0 + 135.0;
                for (size_t r = 0; r < page.rows.size(); ++r)
                {
                    const PageRow &row = page.rows[r];
                    const int i = static_cast<int>(r);
                    const bool selected = i == page.selected;
                    if (r == 0u)
                    {
                        m_paint.text(GameFont::Rekord16, row.label, cx, y, selected ? kLit : kLabel, kPlayScale, Anchor::Centre);
                        const ui::InkBox box = m_paint.ink(GameFont::Rekord16, row.label, kPlayScale);
                        const double mid = y + (box.top + box.bottom) / 2.0, half = (box.right - box.left) / 2.0;
                        // The triangles either side, pointing in.
                        const auto [tw, th] = designSize(kScrollRight, 1.8);
                        place(kScrollRight, ui::pyRound(cx - half - 24.0 - tw), ui::pyRound(mid - th / 2.0), tw, th);
                        place(kScrollLeft, ui::pyRound(cx + half + 24.0), ui::pyRound(mid - th / 2.0), tw, th);
                        hot(x0 + 40.0, mid - 85.0 / 2.0, x1 - x0 - 80.0, 85.0, HotKind::Row, i);
                        y += 85.0;
                        continue;
                    }
                    if (row.setting)
                        setting(x0, x1, y, row, selected, i);
                    else
                        action(x0, x1, y, row.label, selected, i);
                    y += kStep;
                }
                prompts(page.prompts, cx, y1 + 62.0);
                const ui::View &v = m_paint.view();
                m_paint.text(GameFont::Rekord16, page.version, v.right() - 24.0, v.bottom() - 40.0, kVersion, 1.4, Anchor::Right);
                // A note (a setting set outside config.ini, a disc that cannot be used) under the logo.
                if (!page.hint.empty())
                {
                    const double height = hint(500.0, 0.0, page.hint, 760.0, 1.9, false);
                    hint(500.0, 1050.0 - height, page.hint, 760.0);
                }
            }

            // The keys an action shows: a direction action's each (W A S D); another's first key and first mouse binding
            // (the wheel turned either way is one "Wheel"), as the mockup has them. The others still work.
            static std::vector<std::string> capsOf(const ActionRow &row)
            {
                if (row.slots.size() != 1u)
                    return row.keyCaps;
                std::vector<std::string> caps;
                const std::vector<Binding> &keys = row.slots[0].keys;
                const auto first = [&](BindingKind kind) -> const Binding *
                {
                    for (const Binding &binding : keys)
                        if (binding.kind == kind)
                            return &binding;
                    return nullptr;
                };
                if (const Binding *key = first(BindingKind::Keyboard))
                    caps.push_back(key->label);
                if (const Binding *mouse = first(BindingKind::Mouse))
                {
                    const auto has = [&](std::string_view label)
                    { return std::any_of(keys.begin(), keys.end(), [&](const Binding &b) { return b.label == label; }); };
                    if ((mouse->label == "Wheel Up" || mouse->label == "Wheel Down") && has("Wheel Up") && has("Wheel Down"))
                        caps.push_back("Wheel");
                    else
                        caps.push_back(mouse->label);
                }
                return caps.empty() ? row.keyCaps : caps;
            }

            [[nodiscard]] char32_t glyphOf(const PadSymbol &symbol) const
            {
                if (symbol.glyph)
                    return symbol.glyph;
                return symbol.optional && m_paint.hasGlyph(GameFont::Rekord16, symbol.optional) ? symbol.optional : 0;
            }

            // The pad's buttons of an action side by side: their widths (draw = false) or drawn centred on (cx, mid).
            double padSymbols(const ActionRow &row, double cx, double mid, bool draw)
            {
                std::vector<double> widths;
                double total = 0.0;
                for (const PadSymbol &symbol : row.padSymbols)
                {
                    const char32_t glyph = glyphOf(symbol);
                    widths.push_back(glyph ? m_paint.glyphCentred(glyph, 0.0, 0.0, 1.6, false) : m_paint.padcap(0.0, 0.0, symbol.pill, false));
                    total += widths.back();
                }
                total += 8.0 * (widths.empty() ? 0.0 : widths.size() - 1.0);
                if (draw)
                {
                    double x = cx - total / 2.0;
                    for (size_t s = 0; s < row.padSymbols.size(); ++s)
                    {
                        if (const char32_t glyph = glyphOf(row.padSymbols[s]))
                            m_paint.glyphCentred(glyph, x + widths[s] / 2.0, mid, 1.6);
                        else
                            m_paint.padcap(x, mid - kCapMid, row.padSymbols[s].pill);
                        x += widths[s] + 8.0;
                    }
                }
                return total;
            }

            // The actions in two halves, each with its own columns (its longest name, its widest keys, its widest
            // buttons), the KEYS / PAD headings, the settings under them; the hint box and the prompts below.
            void drawControls(const PageView &page)
            {
                background(false);
                const size_t n = page.actions.size(), per = (n + 1u) / 2u;
                struct Half
                {
                    double keysX = 0.0, padX = 0.0, padW = 0.0, width = 0.0;
                };
                std::array<Half, 2> halves;
                for (size_t h = 0; h < 2u; ++h)
                {
                    double labelW = 0.0, keysW = 0.0, padW = 0.0;
                    for (size_t i = h * per; i < std::min(n, (h + 1u) * per); ++i)
                    {
                        const ActionRow &row = page.actions[i];
                        labelW = std::max(labelW, m_paint.textWidth(GameFont::Rekord16, row.label, kRow));
                        double kw = 0.0;
                        for (const std::string &key : capsOf(row))
                            kw += m_paint.keycap(0.0, 0.0, key, false) + 6.0;
                        if (row.keyCaps.empty())
                            kw = m_paint.textWidth(GameFont::Rekord16, "NONE", kRow);
                        keysW = std::max(keysW, kw);
                        padW = std::max(padW, padSymbols(row, 0.0, 0.0, false));
                    }
                    halves[h].keysX = labelW + 40.0;
                    halves[h].padX = halves[h].keysX + keysW + 30.0;
                    halves[h].padW = padW;
                    halves[h].width = halves[h].padX + padW;
                }
                constexpr double kMargin = 70.0, kBetween = 120.0, kRowStep = 76.0;
                const double width = halves[0].width + kBetween + halves[1].width + 2.0 * kMargin;
                const double x0 = kW / 2.0 - width / 2.0, x1 = kW / 2.0 + width / 2.0;
                const std::array<double, 2> lefts{x0 + kMargin, x0 + kMargin + halves[0].width + kBetween};
                const double y0 = 110.0, head = y0 + 130.0, first = head + 62.0;
                const double tableEnd = first + per * kRowStep;
                const double y1 = tableEnd + page.rows.size() * kStep + 10.0;
                window("CONTROLS", x0, y0, x1, y1);
                for (size_t h = 0; h < 2u; ++h) // small headings make the key columns read as a table
                {
                    m_paint.text(GameFont::Rekord16, "KEYS", lefts[h] + halves[h].keysX, head, kHeading, 1.7);
                    m_paint.text(GameFont::Rekord16, "PAD", lefts[h] + halves[h].padX + halves[h].padW / 2.0, head, kHeading, 1.7, Anchor::Centre);
                }
                for (size_t i = 0; i < n; ++i)
                {
                    const ActionRow &row = page.actions[i];
                    const Half &half = halves[i / per];
                    const double hx = lefts[i / per];
                    const double y = first + (i % per) * kRowStep, mid = rowMiddle(y);
                    const bool selected = static_cast<int>(i) == page.selected;
                    m_paint.text(GameFont::Rekord16, row.label, hx, y, selected ? kLit : kLabel, kRow);
                    double kx = hx + half.keysX;
                    for (const std::string &key : capsOf(row))
                        kx += m_paint.keycap(kx, mid - kCapMid, key) + 6.0;
                    if (row.keyCaps.empty()) // no key bound
                        m_paint.text(GameFont::Rekord16, "NONE", kx, y, kValue, kRow);
                    padSymbols(row, hx + half.padX + half.padW / 2.0, mid, true);
                    hot(hx - 16.0, mid - kRowStep / 2.0, half.width + 32.0, kRowStep, HotKind::Row, static_cast<int>(i));
                }
                // The settings under the table (none in this game's description; drawn as the other pages' rows).
                for (size_t r = 0; r < page.rows.size(); ++r)
                    setting(x0, x1, tableEnd + r * kStep, page.rows[r], static_cast<int>(n + r) == page.selected, static_cast<int>(n + r));
                const double bottom = hint(kW / 2.0, y1 + 95.0, page.hint);
                prompts(page.prompts, kW / 2.0, bottom + 62.0);
            }

            void drawPicture(const PageView &page)
            {
                background(false);
                const double x0 = 520.0, x1 = 1400.0, y0 = 110.0;
                const double first = y0 + 135.0;
                const double y1 = first + page.rows.size() * kStep + 30.0;
                window("PICTURE", x0, y0, x1, y1);
                for (size_t i = 0; i < page.rows.size(); ++i)
                    setting(x0, x1, first + i * kStep, page.rows[i], static_cast<int>(i) == page.selected, static_cast<int>(i));
                // The chosen setting's help.
                const double bottom = hint(kW / 2.0, y1 + 95.0, page.hint, 900.0);
                prompts(page.prompts, kW / 2.0, bottom + 62.0);
            }
        };

        // The PLAY page's settings (BUTTON PROMPTS among them: no HD texture packs for this game, and the Controls page's
        // table is wider than Unite's; EXTRAS: the game's developer level select and the rest they left, games/volcano/src/extras.h).
        constexpr SettingId kPlaySettings[] = {SettingId::Resolution, SettingId::FrameRate,     SettingId::Widescreen,
                                               SettingId::Fullscreen, SettingId::ButtonPrompts, SettingId::Extras};
        constexpr const char *kExtrasHelp = "Levels: Level Select on the main menu. All: the developers' sound player and test screen in "
                                            "the game's Extras, and their console (the key left of 1), too.";

        // The game's own action map (Input_BuildActionMaps 0x109D58): the
        // left stick moves, Cross jumps, Circle and Square are melee and missile (the default control scheme), Triangle
        // picks up, talks and enters, R2 switches character, Start pauses, Select opens the rewards.
        constexpr ActionSpec kActions[] = {
            {"MOVE", "Move", 4, {"LUp", "LLeft", "LDown", "LRight"}, {"up", "left", "down", "right"}, false},
            {"JUMP", "Jump", 1, {"Cross"}, {""}, true},
            {"MELEE", "Melee", 1, {"Circle"}, {""}, true},
            {"MISSILE", "Missile", 1, {"Square"}, {""}, true},
            {"PICK UP / TALK", "Pick up / talk", 1, {"Triangle"}, {""}, true},
            {"SWITCH CHARACTER", "Switch character", 1, {"R2"}, {""}, true},
            {"PAUSE", "Pause", 1, {"Start"}, {""}, true},
            {"REWARDS", "Rewards", 1, {"Select"}, {""}, true},
        };

        std::unique_ptr<Look> makeLook()
        {
            return std::make_unique<VolcanoLook>();
        }
    }

    const launcher::Game &launcherGame()
    {
        static const launcher::Game game{kDisc, kDiscTitle, kPlaySettings, {}, kActions, false, &makeLook, kExtrasHelp};
        return game;
    }
}
