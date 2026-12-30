// Nicktoons: Attack of the Toybots' launcher: its description and its look, the game's own menu style
// (the design: games/toybots/tools/launcher_mockup.py, in its 1920x1080 px).
// All of it from the player's disc:
//   - the backdrop: the menus' light blue to purple gradient, a big tilted panel of diagonal stripes, dark gears at the
//     bottom and MAIN_MENU.TRB's orange bubbles (g01-g07);
//   - the windows: the options page's machine (screwed plates, a dark bar, the light crooked frame with hex nuts) round
//     its blue-to-teal screen; the title in CgBetonExtraBold_26 on the striped tag over the checker ribbon, the arrow;
//   - rows in Faktos_14, white with the XUI text's shadow; the chosen one dark on the green pill with the hex nut at its
//     left end, slanted as the game's; a setting's value in the game's chooser ([ VALUE ] and its arrow);
//   - the prompts on the light striped strip at the bottom: the keys in the game's own key style (src/button_glyphs'
//     colours), then the words; a page's hint (help, rebinding) on its screen, under the rows, in VAGRounded_12;
//   - the logo: the title splash's sign (BKG_SPLASH_NTSC), cut along its tilted edges (title_sign.h, shared with the
//     front door).
// The game's menus are XUI vector figures: the shapes are drawn here on the CPU with antialiasing into textures made once
// per size (launcher/canvas.h); the text is the painter's (launcher_draw.h), the chosen row turned as one piece with
// rlgl's matrix.
#include "launcher_look.h"

#include "disc.h"
#include "launcher/canvas.h"
#include "launcher/launcher_look.h"
#include "title_sign.h"

#include "raylib.h"
#include "rlgl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace reunite::toybots
{
    namespace
    {
        using namespace reunite::launcher;
        using ui::Anchor;
        using ui::GameFont;

        constexpr double kW = ui::kDesignW, kH = ui::kDesignH;
        constexpr double kPi = 3.14159265358979323846;

        // The game's fonts in the painter's three slots.
        constexpr GameFont kFaktos = GameFont::Rekord16, kBeton = GameFont::Folks18, kVag = GameFont::Folks28;
        constexpr std::array<std::string_view, 3> kFontSlots{"Faktos_14", "CgBetonExtraBold_26", "VAGRounded_12"};

        // The mockup's colours (measured on the 16:9 menus at 3x) and sizes.
        constexpr Color kBgTop{141, 168, 235, 255}, kBgMid{94, 88, 171, 255}, kBgBottom{88, 70, 120, 255};
        constexpr Color kPanel{123, 104, 145, 150}, kPanelStripe{72, 82, 172, 130};
        constexpr Color kGear{87, 77, 100, 255}, kGearHole{70, 62, 84, 255};
        constexpr Color kFrame{139, 157, 171, 255}, kBar{85, 101, 103, 255}, kPlate{111, 125, 127, 255};
        constexpr Color kScrew{191, 215, 215, 255}, kScrewRim{120, 140, 140, 255}, kScrewSlot{110, 128, 130, 255};
        constexpr Color kNut{118, 134, 146, 255}, kNutRim{70, 84, 92, 255}, kNutHub{160, 176, 186, 255};
        constexpr Color kNutHubRim{80, 94, 102, 255};
        constexpr Color kScreenL{43, 96, 166, 255}, kScreenR{113, 183, 201, 255};
        constexpr Color kTag{52, 82, 98, 215}, kTagStripe{150, 186, 204, 120}, kRibbon{250, 250, 252, 255};
        constexpr Color kPill{97, 251, 183, 255}, kPillShadow{68, 190, 150, 255}, kPillText{24, 64, 58, 255};
        constexpr Color kWhite{253, 253, 253, 255}, kShadow{20, 34, 40, 255}, kTitleShadow{30, 40, 46, 255};
        constexpr Color kChooser{40, 70, 80, 255};
        constexpr Color kStrip{176, 186, 198, 110}, kStripLine{214, 220, 228, 70};
        constexpr ui::KeyStyle kKeyStyle{54.0, {26, 25, 25, 255}, {50, 50, 53, 255}, {222, 224, 230, 255}}; // the game's keys at 1080p
        constexpr Color kVersion{230, 230, 250, 255};
        constexpr double kRow = 2.0;       // Faktos_14's scale for the rows
        constexpr double kKey = 54.0;      // a key's height: the game's keys in its prompts at 1080p
        constexpr double kTilt = 1.5;      // degrees: the chosen row's slant, as the game's pill (its right end higher)
        constexpr double kHintScale = 1.7; // VAGRounded_12's for a page's hint
        constexpr double kShadowOffset = ui::kS * 0.9; // the XUI text's shadow: about one GUI unit down and right

        // What the look reads from the disc.
        constexpr std::string_view kBubbleNames[] = {"g01.tga", "g02.tga", "g03.tga", "g04.tga", "g05.tga", "g06.tga", "g07.tga"};
        constexpr TextureRef kTextures[] = {
            {"DATA/GUI/MAIN_MENU.TRB", "g01.tga"}, {"DATA/GUI/MAIN_MENU.TRB", "g02.tga"}, {"DATA/GUI/MAIN_MENU.TRB", "g03.tga"},
            {"DATA/GUI/MAIN_MENU.TRB", "g04.tga"}, {"DATA/GUI/MAIN_MENU.TRB", "g05.tga"}, {"DATA/GUI/MAIN_MENU.TRB", "g06.tga"},
            {"DATA/GUI/MAIN_MENU.TRB", "g07.tga"}};
        constexpr std::string_view kFonts[] = {"Faktos_14", "CgBetonExtraBold_26", "VAGRounded_12"};
        constexpr std::string_view kPictures[] = {kTitlePicture};
        constexpr ArtList kArt{{}, {}, kTextures, kFonts, kPictures, false};

        using ui::Canvas;
        using ui::Contour;
        using ui::Pixels;
        using ui::Placed;
        using ui::Pt;
        using ui::Shape;
        using ui::arc;
        using ui::clipped;
        using ui::disc;
        using ui::inset;
        using ui::line;
        using ui::rotated;
        using ui::roundedQuad;
        using ui::roundedRect;
        using ui::segments;

        // The pieces the mockup draws as shapes.

        void gear(Canvas &c, double cx, double cy, double r)
        {
            constexpr int kTeeth = 10;
            Contour g;
            for (int i = 0; i < kTeeth * 4; ++i)
            {
                const double a = 2.0 * kPi * i / (kTeeth * 4), rr = r * ((i % 4 == 1 || i % 4 == 2) ? 1.0 : 0.8);
                g.push_back({cx + rr * std::cos(a), cy + rr * std::sin(a)});
            }
            c.fill({g}, kGear);
            c.fill({disc(cx, cy, r * 0.32, c.k())}, kGearHole);
        }

        void hexNut(Canvas &c, double cx, double cy, double r)
        {
            const auto hexagon = [&](double radius)
            {
                Contour h;
                for (int i = 0; i < 6; ++i)
                    h.push_back({cx + radius * std::cos(kPi / 6.0 + i * kPi / 3.0), cy + radius * std::sin(kPi / 6.0 + i * kPi / 3.0)});
                return h;
            };
            // Pillow's outlines lie inside the shape: the rim's colour, then the face inset by the rim's width.
            const double rim = std::max(0.25, std::floor(0.12 * r * 4.0) / 4.0), hubRim = std::max(0.25, std::floor(0.08 * r * 4.0) / 4.0);
            c.fill({hexagon(r)}, kNutRim);
            c.fill({hexagon(r - rim / std::cos(kPi / 6.0))}, kNut);
            c.fill({disc(cx, cy, r * 0.45, c.k())}, kNutHubRim);
            c.fill({disc(cx, cy, r * 0.45 - hubRim, c.k())}, kNutHub);
        }

        void screw(Canvas &c, double cx, double cy, double r)
        {
            const double rim = std::floor(0.14 * r * 4.0) / 4.0, slot = std::floor(0.22 * r * 4.0) / 4.0;
            c.fill({disc(cx, cy, r, c.k())}, kScrewRim);
            c.fill({disc(cx, cy, r - rim, c.k())}, kScrew);
            const double a = 70.0 * kPi / 180.0;
            c.fill({line({cx - r * 0.8 * std::cos(a), cy + r * 0.8 * std::sin(a)}, {cx + r * 0.8 * std::cos(a), cy - r * 0.8 * std::sin(a)}, slot)},
                   kScrewSlot);
        }

        // A run of stripes `width` thick, from (x, bottom) to (x + lean, top) every `step` from x0, cut to `area`.
        Shape stripes(const Contour &area, double x0, double count, double step, double lean, double top, double bottom, double width)
        {
            Shape out;
            for (int i = 0; i < static_cast<int>(count); ++i)
            {
                Contour s = clipped(line({x0 + i * step, bottom}, {x0 + i * step + lean, top}, width), area);
                if (s.size() >= 3u)
                    out.push_back(std::move(s));
            }
            return out;
        }

        // What a setting is called here: BUTTONS for BUTTON PROMPTS (the PLAY window's width).
        std::string labelOf(const PageRow &row)
        {
            if (!row.setting)
                return row.label;
            return row.setting->id == SettingId::ButtonPrompts ? "BUTTONS" : row.setting->label;
        }

        class ToybotsLook final : public Look
        {
        public:
            ~ToybotsLook() override { unload(); }

            void init() override { m_paint.init(); }

            [[nodiscard]] const ArtList &art() const override { return kArt; }

            bool useArt(const DiscArt &art) override
            {
                const launcher::Image *splash = art.picture(kTitlePicture);
                std::array<const launcher::Image *, 7> bubbles{};
                for (size_t i = 0; i < bubbles.size(); ++i)
                    bubbles[i] = art.texture(kBubbleNames[i]);
                if (!splash || splash->width <= 0 || splash->height <= 0)
                    return false;
                for (const launcher::Image *b : bubbles)
                    if (!b || b->width <= 0 || b->height <= 0)
                        return false;
                const launcher::Image sign = cutTitleSign(*splash);
                if (sign.width <= 0 || sign.height <= 0)
                    return false;
                if (!m_paint.loadArt(art, kFontSlots) || !m_paint.hasFont(kFaktos) || !m_paint.hasFont(kBeton) ||
                    !m_paint.hasFont(kVag))
                    return false;
                releaseArt();
                m_sign = {ui::premultipliedPixels(sign), sign.width, sign.height};
                for (size_t i = 0; i < bubbles.size(); ++i)
                    m_bubbles[i] = {ui::premultipliedPixels(*bubbles[i]), bubbles[i]->width, bubbles[i]->height};
                m_hasArt = true;
                return true;
            }

            [[nodiscard]] bool hasArt() const override { return m_hasArt; }

            void unload() override
            {
                releaseArt();
                m_paint.unload();
            }

            [[nodiscard]] const ui::View &view() const override { return m_paint.view(); }

            void draw(const PageView &page, int width, int height, double t, std::vector<Hot> &hots) override
            {
                m_paint.beginFrame(width, height, t);
                m_hots = &hots;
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
                    ui::firstRunPage(m_paint, page, {kPill, kPill, kPillText}, hots);
                    break;
                case PageId::Pack: // no HD texture packs for this game
                    background();
                    break;
                }
                m_hots = nullptr;
            }

        private:
            ui::Painter m_paint;
            std::vector<Hot> *m_hots = nullptr;
            bool m_hasArt = false;
            Pixels m_sign;                     // the logo, its alpha cut along the sign's edges
            std::array<Pixels, 7> m_bubbles;   // g01..g07
            ui::TextureCache m_cache;          // textures by what they show and where (one view's worth)

            void releaseArt()
            {
                m_cache.clear();
                m_sign = {};
                m_bubbles = {};
                m_hasArt = false;
            }

            // A texture made once for `key` at the current view (a new size starts the cache again).
            template <typename Make>
            const Placed &cached(const std::string &key, Make &&make)
            {
                return m_cache.get(m_paint.view(), key, std::forward<Make>(make));
            }

            static void draw(const Placed &p)
            {
                ui::drawPlaced(p);
            }

            static std::string number(double v)
            {
                char text[32];
                std::snprintf(text, sizeof(text), "%.2f", v);
                return text;
            }

            // ---- The art ----

            // ---- Text ----

            // The mockup's text(): with the XUI text's shadow (a dark copy about one GUI unit down and right) unless
            // `shadow` is empty; y is the line's top. Returns the width.
            double text(GameFont font, std::string_view s, double x, double y, Color colour, double scale,
                        Anchor anchor = Anchor::Left, std::optional<Color> shadow = kShadow)
            {
                if (shadow)
                    m_paint.text(font, s, x + kShadowOffset, y + kShadowOffset, *shadow, scale, anchor);
                return m_paint.text(font, s, x, y, colour, scale, anchor);
            }

            // The capitals' top and bottom below the line's top (the mockup's ink_height()).
            [[nodiscard]] std::pair<double, double> capitals(GameFont font, double scale) const
            {
                const ui::InkBox box = m_paint.ink(font, "HE", scale);
                return {box.top, box.bottom};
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
                    if (!line.empty() && m_paint.textWidth(kVag, candidate, scale) > width)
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

            // Everything `draw` draws turned by `degrees` (clockwise on screen) about (cx, cy) design px.
            template <typename Draw>
            void turned(double degrees, double cx, double cy, Draw &&draw)
            {
                const ui::View &v = m_paint.view();
                const float px = static_cast<float>(v.X(cx)), py = static_cast<float>(v.Y(cy));
                rlPushMatrix();
                rlTranslatef(px, py, 0.0f);
                rlRotatef(static_cast<float>(degrees), 0.0f, 0.0f, 1.0f);
                rlTranslatef(-px, -py, 0.0f);
                draw();
                rlPopMatrix();
            }

            void hot(double x, double y, double w, double h, HotKind kind, int index)
            {
                m_hots->push_back({ui::area(x, y, w, h), kind, index, -1});
            }

            // ---- The backdrop ----

            // The gradient, the tilted panel of stripes, the gears at the bottom and the bubbles at the top (the mockup's
            // background()): one texture over the whole target. The corners' pieces follow the target's corners when it
            // is wider or taller than the design.
            void background()
            {
                const ui::View &v = m_paint.view();
                draw(cached("background", [&] { return backdrop(v); }));
            }

            Canvas backdrop(const ui::View &v)
            {
                Canvas c(v.k, v.ox, v.oy, 0, 0, v.width, v.height);
                std::vector<uint8_t> &px = c.pixels();
                const auto channels = [](Color c) { return std::array<double, 3>{double(c.r), double(c.g), double(c.b)}; };
                const std::array<double, 3> gTop = channels(kBgTop), gMid = channels(kBgMid), gBottom = channels(kBgBottom);
                for (int y = 0; y < v.height; ++y)
                {
                    const double t = std::clamp(((y + 0.5 - v.oy) / v.k) / (kH - 1.0), 0.0, 1.0);
                    uint8_t rgb[3];
                    for (size_t i = 0; i < 3u; ++i)
                    {
                        const double value = t < 0.45 ? gTop[i] + (gMid[i] - gTop[i]) * (t / 0.45)
                                                      : gMid[i] + (gBottom[i] - gMid[i]) * ((t - 0.45) / 0.55);
                        rgb[i] = static_cast<uint8_t>(std::clamp(value, 0.0, 255.0));
                    }
                    for (int x = 0; x < v.width; ++x)
                    {
                        uint8_t *p = &px[(static_cast<size_t>(y) * v.width + x) * 4u];
                        p[0] = rgb[0];
                        p[1] = rgb[1];
                        p[2] = rgb[2];
                        p[3] = 255u;
                    }
                }
                // The panel: a 1500 x 1000 rounded rectangle of the purple with the stripes painted on it, turned 8
                // degrees clockwise about its centre, which the mockup's Pillow rotate(expand) puts at (993, 840).
                const Pt centre{993.0, 840.0};
                const auto place = [&](Pt p) { return rotated({centre.x + p.x - 750.0, centre.y + p.y - 500.0}, 8.0, centre); };
                Contour panel = roundedRect(0.0, 0.0, 1500.0, 1000.0, 60.0, v.k);
                const Contour flat = panel;
                for (Pt &p : panel)
                    p = place(p);
                Canvas layer = Canvas::of(v, centre.x - 820.0, centre.y - 610.0, centre.x + 820.0, centre.y + 610.0);
                layer.fill({panel}, kPanel);
                Shape lines = stripes(flat, -12.0 * 95.0, 42.0, 95.0, 1000.0, 1000.0, 0.0, 7.0);
                for (Contour &s : lines)
                    for (Pt &p : s)
                        p = place(p);
                layer.fill(lines, kPanelStripe, true);
                c.over(layer);
                // Gears and bubbles: pieces left of the middle stay with the target's left edge, the others with its right;
                // the gears with its bottom, the bubbles with its top.
                const double left = -v.ox / v.k, right = v.right(), top = -v.oy / v.k, bottom = v.bottom();
                const auto across = [&](double x) { return x < kW / 2.0 ? x + left : x + (right - kW); };
                const struct
                {
                    double x, y, r;
                } gears[] = {{150, 1010, 150}, {380, 1080, 120}, {1640, 980, 140}, {1850, 860, 110}, {1500, 1100, 120}};
                for (const auto &g : gears)
                    gear(c, across(g.x), g.y + (bottom - kH), g.r);
                const struct
                {
                    double x, y, k;
                } bubbles[] = {{80, 160, 2.6}, {150, 250, 2.0}, {60, 330, 1.6}, {210, 120, 1.4}, {120, 420, 2.2}, {1800, 140, 1.8}, {1720, 230, 1.3}};
                for (size_t i = 0; i < std::size(bubbles); ++i)
                {
                    const Pixels &b = m_bubbles[i % m_bubbles.size()];
                    const double w = ui::pyRound(b.w * bubbles[i].k), h = ui::pyRound(b.h * bubbles[i].k);
                    const int tw = std::max(1, static_cast<int>(ui::pyRound(w * v.k))), th = std::max(1, static_cast<int>(ui::pyRound(h * v.k)));
                    c.image(ui::resize(b.rgba, b.w, b.h, tw, th, ui::Resample::Lanczos), tw, th,
                            static_cast<int>(ui::pyRound(v.X(across(bubbles[i].x)))), static_cast<int>(ui::pyRound(v.Y(bubbles[i].y + top))));
                }
                return c;
            }

            // The logo: the sign, `width` design px wide, its top-left at (x, y).
            void logo(double x, double y, double width)
            {
                const ui::View &v = m_paint.view();
                const double height = ui::pyRound(m_sign.h * width / m_sign.w);
                const Placed &p = cached("logo", [&]
                {
                    const int tw = std::max(1, static_cast<int>(ui::pyRound(width * v.k))), th = std::max(1, static_cast<int>(ui::pyRound(height * v.k)));
                    Canvas c(v.k, v.ox, v.oy, static_cast<int>(ui::pyRound(v.X(x))), static_cast<int>(ui::pyRound(v.Y(y))), tw, th);
                    c.image(ui::resize(m_sign.rgba, m_sign.w, m_sign.h, tw, th, ui::Resample::Lanczos), tw, th, c.x(), c.y());
                    return c;
                });
                draw(p);
            }

            // ---- The window ----

            // The options page's machine round its screen (plates screwed on above and below, the dark bar, the light
            // crooked frame with two hex nuts, the screen: the frame inset by an even 32 px with 44 px round corners,
            // blue to teal), the title on the striped tag over the checker ribbon, the arrow down at the rows.
            void window(std::string_view title, double x0, double y0, double x1, double y1)
            {
                const ui::View &v = m_paint.view();
                const std::string key = "window " + number(x0) + " " + number(y0) + " " + number(x1) + " " + number(y1);
                draw(cached(key, [&] { return machine(v, x0, y0, x1, y1); }));
                // The title, turned 1.5 degrees clockwise as the game's (about its middle).
                const double cx = (x0 + x1) / 2.0;
                const auto [t, b] = capitals(kBeton, 2.3);
                turned(kTilt, cx + 30.0, y0 + 4.0 + (t + b) / 2.0,
                       [&] { text(kBeton, title, cx + 30.0, y0 + 4.0, kWhite, 2.3, Anchor::Centre, kTitleShadow); });
            }

            static Canvas machine(const ui::View &v, double x0, double y0, double x1, double y1)
            {
                Canvas c = Canvas::of(v, x0 - 110.0, y0 - 160.0, x1 + 110.0, y1 + 120.0);
                const double k = v.k;
                const double cx = (x0 + x1) / 2.0, half = (x1 - x0) / 2.0;
                for (const auto &[py0, py1] : {std::pair{y0 - 150.0, y0 - 30.0}, std::pair{y1 + 30.0, y1 + 110.0}})
                {
                    c.fill({{{cx - half * 0.62, py0}, {cx + half * 0.62, py0 + 6.0}, {cx + half * 0.6, py1}, {cx - half * 0.6, py1 - 4.0}}}, kPlate);
                    for (const double sx : {cx - half * 0.45, cx + half * 0.45})
                        screw(c, sx, (py0 + py1) / 2.0, 22.0);
                }
                c.fill({{{cx - half * 0.72, y0 - 60.0}, {cx + half * 0.72, y0 - 52.0}, {cx + half * 0.7, y1 + 60.0}, {cx - half * 0.7, y1 + 54.0}}}, kBar);
                const std::array<Pt, 4> frame{{{x0 - 52.0, y0 - 30.0}, {x1 + 44.0, y0 - 14.0}, {x1 + 52.0, y1 + 26.0}, {x0 - 40.0, y1 + 38.0}}};
                c.fill({Contour(frame.begin(), frame.end())}, kFrame);
                hexNut(c, frame[0].x + 8.0, (y0 + y1) / 2.0 + 40.0, 56.0);
                hexNut(c, frame[1].x + 4.0, (y0 + y1) / 2.0 - 60.0, 56.0);
                constexpr double kBorder = 32.0, kCorner = 44.0;
                const double sx0 = std::min({frame[0].x, frame[1].x, frame[2].x, frame[3].x}) + kBorder;
                const double sx1 = std::max({frame[0].x, frame[1].x, frame[2].x, frame[3].x}) - kBorder;
                c.fill({roundedQuad(inset(frame, kBorder + kCorner), kCorner, k)}, [&](double x, double)
                {
                    const double t = std::clamp((x - sx0) / (sx1 - sx0), 0.0, 1.0), u = std::clamp((t - 0.12) / 0.6, 0.0, 1.0);
                    return Color{static_cast<uint8_t>(kScreenL.r + (kScreenR.r - kScreenL.r) * u),
                                 static_cast<uint8_t>(kScreenL.g + (kScreenR.g - kScreenL.g) * u),
                                 static_cast<uint8_t>(kScreenL.b + (kScreenR.b - kScreenL.b) * u), 255};
                });
                // The tag: a dark band, its right end cut on the slant, light diagonal stripes on it.
                const double tx0 = x0 + 120.0, tx1 = x1 - 30.0, ty0 = y0 + 22.0, ty1 = y0 + 112.0;
                const Contour band{{tx0, ty0}, {tx1, ty0 + 4.0}, {tx1 - 26.0, ty1 + 2.0}, {tx0, ty1}};
                c.fill({band}, kTag);
                c.fill(stripes(band, tx0, std::floor((tx1 - tx0) / 34.0) + 2.0, 34.0, 60.0, ty0, ty1, 6.0), kTagStripe);
                // The checker ribbon and the bent arrow from its left end down at the rows.
                const double ry = y0 + 122.0;
                Shape ribbon;
                for (int i = 0; i < static_cast<int>((x1 - x0 - 250.0) / 26.0); ++i)
                {
                    const double bx = x0 + 170.0 + i * 26.0;
                    ribbon.push_back({{bx, ry}, {bx + 14.0, ry}, {bx + 28.0, ry + 24.0}, {bx + 14.0, ry + 24.0}});
                }
                const double ax = x0 + 118.0;
                ribbon.push_back({{ax, ry}, {ax + 52.0, ry}, {ax + 52.0, ry + 22.0}, {ax + 26.0, ry + 22.0}, {ax + 26.0, ry + 50.0},
                                  {ax + 50.0, ry + 50.0}, {ax + 13.0, ry + 88.0}, {ax - 24.0, ry + 50.0}, {ax, ry + 50.0}});
                c.fill(ribbon, kRibbon);
                return c;
            }

            // ---- Rows ----

            // A setting's value as the game's chooser: [ VALUE ] (the box `w` wide, its right end 70 px before x_right)
            // and the arrow after it. Draws the shapes and the value; returns the box's left and the arrow's right end.
            std::pair<double, double> chooser(double xRight, double y, std::string_view value, double scale, bool selected, double w)
            {
                const ui::View &v = m_paint.view();
                const auto [t, b] = capitals(kFaktos, scale);
                const double mid = y + (t + b) / 2.0, x0 = xRight - 70.0 - w, half = (b - t) / 2.0 + 6.0, ax = x0 + w + 18.0;
                const std::string key = "chooser " + number(x0) + " " + number(mid) + " " + number(w) + " " + number(half);
                draw(cached(key, [&]
                {
                    Canvas c = Canvas::of(v, x0 - 4.0, mid - half - 24.0, ax + 58.0, mid + half + 24.0);
                    Shape shapes;
                    for (const auto &[bx, f] : {std::pair{x0, 1.0}, std::pair{x0 + w, -1.0}})
                        shapes.push_back({{bx, mid - half}, {bx + 14.0 * f, mid - half}, {bx + 14.0 * f, mid - half + 7.0},
                                          {bx + 6.0 * f, mid - half + 7.0}, {bx + 6.0 * f, mid + half - 7.0}, {bx + 14.0 * f, mid + half - 7.0},
                                          {bx + 14.0 * f, mid + half}, {bx, mid + half}});
                    shapes.push_back({{ax, mid - 8.0}, {ax + 30.0, mid - 8.0}, {ax + 30.0, mid - 20.0}, {ax + 54.0, mid},
                                      {ax + 30.0, mid + 20.0}, {ax + 30.0, mid + 8.0}, {ax, mid + 8.0}});
                    c.fill(shapes, kChooser);
                    return c;
                }));
                // On the chosen row's pill: dark, as its label.
                text(kFaktos, value, x0 + w / 2.0, y, selected ? kPillText : kWhite, scale, Anchor::Centre,
                     selected ? std::nullopt : std::optional<Color>(kShadow));
                return {x0, ax + 54.0};
            }

            // The chosen row: the green pill (its darker underside showing below it) with the hex nut at its left end, the
            // label dark, and what else the row shows (`extra`: a setting's value, an action's keys), drawn level and
            // turned together by the tilt about the row's middle, so the slanted pill covers the whole row to its end
            // (x1). The label stays where the row's label is (labelX); the pill is 1.7 times the capitals tall, at most
            // `room` (the row spacing less 6 px).
            template <typename Extra>
            void pill(double labelX, double y, double x1, std::string_view label, double scale, std::optional<double> room, Extra &&extra)
            {
                const ui::View &v = m_paint.view();
                const auto [t, b] = capitals(kFaktos, scale);
                const double mid = y + (t + b) / 2.0;
                const double h = room ? std::min(1.7 * (b - t), *room) : 1.7 * (b - t);
                const double x0 = labelX - 1.15 * h;
                const std::string key = "pill " + number(x0) + " " + number(mid) + " " + number(x1) + " " + number(h);
                turned(-kTilt, (x0 + x1) / 2.0, mid, [&]
                {
                    draw(cached(key, [&]
                    {
                        Canvas c = Canvas::of(v, x0 - 4.0, mid - h / 2.0 - 4.0, x1 + 0.06 * h + 4.0, mid + h / 2.0 + 0.09 * h + 4.0);
                        c.fill({roundedRect(x0 + 0.06 * h, mid - h / 2.0 + 0.09 * h, x1 + 0.06 * h, mid + h / 2.0 + 0.09 * h, h / 2.0, v.k)}, kPillShadow);
                        c.fill({roundedRect(x0, mid - h / 2.0, x1, mid + h / 2.0, h / 2.0, v.k)}, kPill);
                        hexNut(c, x0 + 0.56 * h, mid + 1.0, 0.36 * h);
                        return c;
                    }));
                    text(kFaktos, label, labelX, y, kPillText, scale, Anchor::Left, std::nullopt);
                    extra();
                });
            }

            // A page's value box (the mockup's: one width for the page, its widest value's plus 70 px); with `choices`,
            // the widest it can become (every choice's label too), which the window is sized for so that it keeps its
            // size as the values change.
            [[nodiscard]] double valueBox(const std::vector<PageRow> &rows, bool choices = false) const
            {
                double widest = 0.0;
                for (const PageRow &row : rows)
                {
                    if (!row.setting)
                        continue;
                    if (row.none)
                        widest = std::max(widest, m_paint.textWidth(kFaktos, "NONE", kRow * 0.9));
                    else
                        widest = std::max(widest, m_paint.textWidth(kFaktos, row.setting->currentLabel, kRow * 0.9));
                    if (choices)
                        for (const Choice &choice : row.setting->choices)
                            widest = std::max(widest, m_paint.textWidth(kFaktos, choice.label, kRow * 0.9));
                }
                return widest > 0.0 ? widest + 70.0 : 0.0;
            }

            // The width a window needs for its rows: the labels from x0 + 140, a gap, the widest box, its arrow and margin.
            [[nodiscard]] double rowsWidth(const std::vector<PageRow> &rows, size_t from) const
            {
                double labels = 0.0;
                for (size_t i = from; i < rows.size(); ++i)
                    labels = std::max(labels, m_paint.textWidth(kFaktos, labelOf(rows[i]), kRow));
                return 140.0 + labels + 40.0 + valueBox(rows, true) + 114.0;
            }

            // The mockup's rows_in(): the rows from y, `step` apart (the first one bigger and 30 px further from the next
            // with `firstScale`), their labels at x0 + 140, a setting's value in its chooser at the right; the chosen one
            // on the pill. `first` is the page's index of rows[0]. Returns the y after the last.
            double rows(double x0, double x1, double y, const std::vector<PageRow> &rows, int selected, double step,
                        double firstScale, double box, int first = 0)
            {
                const int n = static_cast<int>(rows.size());
                const auto spacing = [&](int i) { return step + (i == 0 && firstScale > 0.0 ? 30.0 : 0.0); }; // from row i to i + 1
                for (int i = 0; i < n; ++i)
                {
                    const PageRow &row = rows[static_cast<size_t>(i)];
                    const double scale = i == 0 && firstScale > 0.0 ? firstScale : kRow;
                    const std::string label = labelOf(row);
                    const std::optional<std::string> value =
                        row.setting ? std::optional<std::string>(row.none ? std::string("NONE") : row.setting->currentLabel) : std::nullopt;
                    const auto [t, b] = capitals(kFaktos, scale);
                    const double mid = y + (t + b) / 2.0;
                    std::pair<double, double> box_{0.0, 0.0};
                    if (i + first == selected)
                    {
                        double room = 1e9;
                        if (i > 0)
                            room = std::min(room, spacing(i - 1));
                        if (i < n - 1)
                            room = std::min(room, spacing(i));
                        pill(x0 + 140.0, y, x1 - 22.0, label, scale, room < 1e9 ? std::optional<double>(room - 6.0) : std::nullopt, [&]
                        {
                            if (value)
                                box_ = chooser(x1 - 44.0, y, *value, kRow * 0.9, true, box);
                        });
                    }
                    else
                    {
                        text(kFaktos, label, x0 + 140.0, y, kWhite, scale);
                        if (value)
                            box_ = chooser(x1 - 44.0, y, *value, kRow * 0.9, false, box);
                    }
                    const double band = std::min(i > 0 ? spacing(i - 1) : spacing(i), i < n - 1 ? spacing(i) : spacing(std::max(0, i - 1)));
                    hot(x0 + 60.0, mid - band / 2.0, x1 - x0 - 80.0, band, HotKind::Row, i + first);
                    if (value && !row.none)
                    {
                        const double half = (box_.second - box_.first) / 2.0;
                        hot(box_.first - 12.0, mid - band / 2.0, half + 12.0, band, HotKind::Prev, i + first);
                        hot(box_.first + half, mid - band / 2.0, half + 12.0, band, HotKind::Next, i + first);
                    }
                    y += spacing(i);
                }
                return y;
            }

            // ---- Keys and prompts ----

            // A key as the game's prompts draw the player's keys: a charcoal key with a soft dark outline and a light
            // label; Return as its arrow, the arrow keys as triangles, Space, Backspace and the mouse buttons as icons,
            // the rest in capitals (Segoe UI Black). Its width; draw = false measures only.
            double keycap(double x, double y, std::string_view label, bool draw = true)
            {
                return ui::gameKeycap(m_paint, m_cache, kKeyStyle, x, y, label, draw);
            }

            // The game's prompt strip at the bottom (a light see-through band with diagonal stripes) with the keys and what
            // they do on it: the key, then the word. y is the keys' top.
            void prompts(const std::vector<Prompt> &items, double cx, double y, double scale = 1.9)
            {
                const ui::View &v = m_paint.view();
                const auto [t, b] = capitals(kFaktos, scale);
                constexpr double kGap = 110.0;
                double total = 0.0;
                std::string key = "strip";
                for (const Prompt &item : items)
                {
                    for (const std::string &k : item.keys)
                        total += keycap(0.0, 0.0, k, false) + 8.0;
                    total += 12.0 + m_paint.textWidth(kFaktos, item.label, scale);
                }
                total += kGap * (items.empty() ? 0.0 : items.size() - 1.0);
                const double bx0 = cx - total / 2.0 - 120.0, bx1 = cx + total / 2.0 + 120.0, by0 = y - 18.0, by1 = y + kKey + 18.0;
                key += " " + number(bx0) + " " + number(bx1) + " " + number(by0);
                draw(cached(key, [&]
                {
                    Canvas c = Canvas::of(v, bx0 - 2.0, by0 - 2.0, bx1 + 2.0, by1 + 4.0);
                    const Contour strip{{bx0, by0 + 6.0}, {bx1, by0}, {bx1, by1 - 4.0}, {bx0, by1 + 2.0}};
                    c.fill({strip}, kStrip);
                    c.fill(stripes(strip, bx0, std::floor((bx1 - bx0) / 40.0) + 1.0, 40.0, 50.0, by0, by1, 5.0), kStripLine);
                    return c;
                }));
                double x = cx - total / 2.0;
                std::vector<ui::PromptPlace> places;
                for (const Prompt &item : items)
                {
                    ui::PromptPlace place;
                    const double start = x;
                    for (const std::string &k : item.keys)
                    {
                        const double w = keycap(x, y, k);
                        place.keys.push_back(ui::area(x, y, w, kKey));
                        x += w + 8.0;
                    }
                    x += 12.0;
                    text(kFaktos, item.label, x, y + kKey * 0.47 - (t + b) / 2.0, kWhite, scale);
                    x += m_paint.textWidth(kFaktos, item.label, scale);
                    place.item = ui::area(start, y, x - start, kKey);
                    places.push_back(std::move(place));
                    x += kGap;
                }
                ui::promptHots(places, items, *m_hots);
            }

            // ---- The hint ----

            // A page's hint on its screen, under the rows, in the game's small font (white with the shadow, centred), in
            // at most `width` px a line. The room it takes (two lines at least, so the window keeps its size as the hint
            // changes); draw = false measures only.
            double hint(std::string_view message, double cx, double top, double width, bool draw = true)
            {
                constexpr double kLines = 2.0, kGap = 18.0;
                const double lh = m_paint.lineHeight(kVag) * kHintScale;
                const std::vector<std::string> lines = message.empty() ? std::vector<std::string>{} : wrap(message, width, kHintScale);
                if (draw)
                    for (size_t i = 0; i < lines.size(); ++i)
                        text(kVag, lines[i], cx, top + kGap + i * lh, kWhite, kHintScale, Anchor::Centre);
                return kGap + std::max(kLines, static_cast<double>(lines.size())) * lh;
            }

            // A window as tall as its content: lifted (to y0 = 100 at most, the PLAY page's) when its frame would reach
            // the prompt strip.
            static std::pair<double, double> placed(double y0, double height)
            {
                constexpr double kLowest = 922.0; // the frame's bottom edge (y1 + 38) stays above the strip (980)
                const double lift = std::clamp(y0 + height - kLowest, 0.0, std::max(0.0, y0 - 100.0));
                return {y0 - lift, y0 - lift + height};
            }

            // ---- The pages ----

            void drawPlay(const PageView &page)
            {
                background();
                logo(80.0, 300.0, 780.0);
                // The window on the right, its screen as tall as its rows; wider than the mockup's when the widest value
                // needs it (to the left first, up to the logo's edge). The rows are 64 px apart, closer when there are
                // more than the mockup's nine (PLAY, five settings, CONTROLS, PICTURE, QUIT), so the window never reaches
                // further down than the mockup's (the prompt strip is under it).
                constexpr double kTop = 205.0, kFirst = 2.6;
                constexpr double kMockupRows = 9.0, kMockupStep = 64.0;
                const double n = static_cast<double>(std::max<size_t>(page.rows.size(), 2u));
                const double step = std::min(kMockupStep, kMockupStep * (kMockupRows - 1.0) / (n - 1.0));
                const double box = valueBox(page.rows);
                double x0 = 1020.0, x1 = 1790.0;
                const double need = rowsWidth(page.rows, 1u);
                if (need > x1 - x0)
                {
                    const double more = need - (x1 - x0), left = std::min(more, 60.0);
                    x0 -= left;
                    x1 += more - left;
                }
                const auto [t, bottom] = capitals(kFaktos, kRow);
                const double y0 = 100.0, y1 = y0 + kTop + (step + 30.0) + (n - 2.0) * step + bottom + 40.0;
                window("REUNITE", x0, y0, x1, y1);
                rows(x0, x1, y0 + kTop, page.rows, page.selected, step, kFirst, box);
                prompts(page.prompts, kW / 2.0, kH - 82.0);
                const ui::View &v = m_paint.view();
                text(kVag, page.version, v.right() - 24.0, -v.oy / v.k + 16.0, kVersion, 1.3, Anchor::Right, std::nullopt);
                // A note (a setting set outside config.ini, a disc that cannot be used) under the logo, on the tag's band.
                if (!page.hint.empty())
                {
                    const double height = hint(page.hint, 470.0, 0.0, 700.0, false);
                    const double top = 700.0;
                    const Placed &p = cached("note " + number(height), [&]
                    {
                        Canvas c = Canvas::of(v, 76.0, top - 4.0, 864.0, top + height + 30.0);
                        c.fill({roundedRect(80.0, top, 860.0, top + height + 26.0, 22.0, v.k)}, kTag);
                        return c;
                    });
                    draw(p);
                    hint(page.hint, 470.0, top, 700.0);
                }
            }

            void drawControls(const PageView &page)
            {
                background();
                constexpr double kRowStep = 110.0, kTop = 232.0;
                const size_t n = page.actions.size(), per = (n + 1u) / 2u;
                const auto [t, b] = capitals(kFaktos, kRow);
                // Two columns, each its keys after its longest action; the chosen pill ends a little after the column's
                // longest row of keys, whichever row is chosen.
                struct Column
                {
                    double x = 0.0, keysX = 0.0, end = 0.0;
                };
                std::array<Column, 2> columns;
                double x0 = 260.0, x1 = 1660.0;
                for (size_t c = 0; c < 2u; ++c)
                {
                    double labels = 0.0, keys = 0.0;
                    for (size_t i = c * per; i < std::min(n, (c + 1u) * per); ++i)
                    {
                        const ActionRow &row = page.actions[i];
                        labels = std::max(labels, m_paint.textWidth(kFaktos, row.label, kRow));
                        double kw = 0.0;
                        for (const std::string &k : row.keyCaps)
                            kw += keycap(0.0, 0.0, k, false) + 8.0;
                        if (row.keyCaps.empty())
                            kw = m_paint.textWidth(kFaktos, "NONE", kRow);
                        keys = std::max(keys, kw);
                    }
                    columns[c].x = c == 0u ? x0 + 150.0 : std::max(x0 + 760.0, columns[0].end + 70.0);
                    columns[c].keysX = columns[c].x + labels + 50.0;
                    columns[c].end = columns[c].keysX + keys + 30.0;
                }
                x1 = std::max(x1, columns[1].end + 70.0);
                // The settings under the table (none in this game's description), then the hint.
                const double lastAction = kTop + static_cast<double>(per > 0u ? per - 1u : 0u) * kRowStep;
                const double tableEnd = lastAction + kRowStep;
                const double rowsBottom =
                    (page.rows.empty() ? lastAction : tableEnd + static_cast<double>(page.rows.size() - 1u) * 76.0) + b;
                const double hintRoom = hint(page.hint, 0.0, 0.0, x1 - x0 - 160.0, false);
                const auto [y0, y1] = placed(200.0, rowsBottom + 20.0 + hintRoom + 22.0);
                window("CONTROLS", x0, y0, x1, y1);
                const double y = y0 + kTop;
                for (size_t i = 0; i < n; ++i)
                {
                    const ActionRow &row = page.actions[i];
                    const Column &column = columns[i / per];
                    const double yy = y + static_cast<double>(i % per) * kRowStep, mid = yy + (t + b) / 2.0;
                    const auto keys = [&]
                    {
                        double kx = column.keysX;
                        for (const std::string &k : row.keyCaps)
                            kx += keycap(kx, mid - kKey * 0.47, k) + 8.0;
                        if (row.keyCaps.empty()) // no key bound
                            text(kFaktos, "NONE", kx, yy, static_cast<int>(i) == page.selected ? kPillText : kWhite, kRow, Anchor::Left,
                                 static_cast<int>(i) == page.selected ? std::nullopt : std::optional<Color>(kShadow));
                    };
                    if (static_cast<int>(i) == page.selected)
                        pill(column.x, yy, column.end, row.label, kRow, std::nullopt, keys);
                    else
                    {
                        text(kFaktos, row.label, column.x, yy, kWhite, kRow);
                        keys();
                    }
                    hot(column.x - 50.0, mid - kRowStep / 2.0, column.end - column.x + 60.0, kRowStep, HotKind::Row, static_cast<int>(i));
                }
                if (!page.rows.empty())
                    rows(x0, x1, y0 + tableEnd, page.rows, page.selected, 76.0, 0.0, valueBox(page.rows), static_cast<int>(n));
                hint(page.hint, (x0 + x1) / 2.0, y0 + rowsBottom + 20.0, x1 - x0 - 160.0);
                prompts(page.prompts, kW / 2.0, kH - 82.0);
            }

            void drawPicture(const PageView &page)
            {
                background();
                constexpr double kStep = 80.0, kTop = 222.0;
                const double box = valueBox(page.rows);
                double x0 = 480.0, x1 = 1440.0;
                const double need = rowsWidth(page.rows, 0u);
                if (need > x1 - x0) // wider both ways
                {
                    x0 -= (need - (x1 - x0)) / 2.0;
                    x1 = x0 + need;
                }
                const auto [t, b] = capitals(kFaktos, kRow);
                const double rowsBottom = kTop + (std::max<size_t>(page.rows.size(), 1u) - 1u) * kStep + b;
                const double hintRoom = hint(page.hint, 0.0, 0.0, x1 - x0 - 160.0, false);
                const auto [y0, y1] = placed(200.0, rowsBottom + 20.0 + hintRoom + 22.0);
                window("PICTURE", x0, y0, x1, y1);
                rows(x0, x1, y0 + kTop, page.rows, page.selected, kStep, 0.0, box);
                hint(page.hint, (x0 + x1) / 2.0, y0 + rowsBottom + 20.0, x1 - x0 - 160.0);
                prompts(page.prompts, kW / 2.0, kH - 82.0);
            }
        };

        // The PLAY page's settings (BUTTON PROMPTS among them, as BUTTONS: no HD texture packs for this game; LEVEL SELECT:
        // the game's developer level select, games/toybots/src/level_select.cpp).
        constexpr SettingId kPlaySettings[] = {SettingId::Resolution, SettingId::FrameRate,     SettingId::Widescreen,
                                               SettingId::Fullscreen, SettingId::ButtonPrompts, SettingId::LevelSelect};

        // The game's own actions (its CONTROL SETTINGS names Move, Punch/Kick,
        // Throw/Shoot, Jump, Duck, Switch Character, Pause Game, Hide/Show HUD, Interact): the left stick moves, Cross
        // jumps, Circle whacks and Square fires goo (the default control scheme), Triangle uses, R2 held ducks, L2
        // switches to the buddy character ("stand next to them and press L2"), Start pauses.
        constexpr ActionSpec kActions[] = {
            {"MOVE", "Move", 4, {"LUp", "LLeft", "LDown", "LRight"}, {"up", "left", "down", "right"}, false},
            {"JUMP", "Jump", 1, {"Cross"}, {""}, true},
            {"WHACK", "Whack", 1, {"Circle"}, {""}, true},
            {"FIRE GOO", "Fire goo", 1, {"Square"}, {""}, true},
            {"USE", "Use", 1, {"Triangle"}, {""}, true},
            {"DUCK", "Duck", 1, {"R2"}, {""}, true},
            {"SWITCH CHARACTER", "Switch character", 1, {"L2"}, {""}, true},
            {"PAUSE", "Pause", 1, {"Start"}, {""}, true},
        };

        std::unique_ptr<Look> makeLook()
        {
            return std::make_unique<ToybotsLook>();
        }
    }

    const launcher::Game &launcherGame()
    {
        static const launcher::Game game{kDisc, kDiscTitle, kPlaySettings, {}, kActions, false, &makeLook};
        return game;
    }
}
