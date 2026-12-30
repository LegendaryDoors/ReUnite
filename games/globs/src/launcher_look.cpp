// SpongeBob SquarePants featuring Nicktoons: Globs of Doom's launcher: its description and its look, the game's own menu
// style (the design: games/globs/tools/launcher_mockup.py, in its 1920x1080 px).
// All of it from the player's disc, the menus' XUI scenes drawn
// on the CPU (launcher/xui_draw.h) into textures made once per size:
//   - the backdrop: BG_MAIN_MENU_INVADERS' BGImage (its eight tiles over the 16:9 XUI canvas, scaled to cover the
//     window); on PLAY the main menu's art without its menu (FG_START_MENU's glow, flyers, globs and heroes) and the
//     title's logo (SPLASH_SCREEN's splash_logo_eng_1-4, shown 0.75 as wide as tall, as the game shows it);
//   - a page: the audio page's goo splat (SplatBG) stretched over its rectangle, the title on the options page's olive
//     splat (SplatCursor5) across its top edge;
//   - rows in Boogers_BB, orange with the XUI texts' dark shadow; the chosen one white on the skin's olive pill
//     (SplatCursor4); a setting's value in the audio page's capsule (BgSoundMode) between the skin's arrows
//     (ArrowRightOptions, lit on the chosen row);
//   - texts placed as the game places its XUI texts (a line's cells centred on the row's middle, the line the first
//     glyph's height; hints wrapped as the game wraps); hints and prompts in Realpolitik_Condensed, the keys in the
//     game-style keycaps of the other looks.
#include "launcher_look.h"

#include "disc.h"
#include "title_logo.h"
#include "launcher/canvas.h"
#include "launcher/launcher_look.h"
#include "launcher/xui_draw.h"

#include "raylib.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace reunite::globs
{
    namespace
    {
        using namespace reunite::launcher;
        using ui::Anchor;
        using ui::Canvas;
        using ui::GameFont;
        using ui::Pixels;
        using ui::Placed;

        constexpr double kW = ui::kDesignW, kH = ui::kDesignH;

        // The game's fonts in the painter's slots (the third unused).
        constexpr GameFont kBoogers = GameFont::Rekord16, kReal = GameFont::Folks18;
        constexpr std::array<std::string_view, 3> kFontSlots{"Boogers_BB", "Realpolitik_Condensed", "Realpolitik_Condensed"};

        // The skin's text colours (TextGreen, TextWhite), the XUI texts' shadow, the values', hints' and prompts'.
        constexpr Color kOrange{254, 207, 108, 255}, kWhite{230, 230, 230, 255}, kShadow{15, 15, 15, 255};
        constexpr Color kValue{235, 235, 235, 255}, kBlack{0, 0, 0, 255}, kPromptText{240, 240, 240, 255};
        constexpr Color kHintText{250, 240, 220, 255};
        constexpr Color kDarkText{75, 70, 19, 255}; // the skin's text on a disabled button: dark on the orange
        // Design px per font px (the game draws its fonts at their own size times the element's scale).
        constexpr double kTitleScale = 2.05, kLabel = 1.45, kPromptScale = 1.7, kHintScale = 1.26, kVersionScale = 1.33;
        constexpr double kCapsuleH = 50.0; // a value's capsule (the audio page's, 36 units)
        constexpr double kArrow = 64.0;    // its arrows
        constexpr ui::KeyStyle kKeys{50.0, {26, 25, 25, 255}, {50, 50, 53, 255}, {222, 224, 230, 255}};

        // The XUI canvas: 910 x 586 units, its middle 512 shown on a 16:9 screen, the width filled.
        constexpr double kCanvasW = 910.0, kCanvasH = 586.0, kShownH = 512.0;
        constexpr double kUnit = kW / kCanvasW;
        constexpr ui::Affine kCanvas{kUnit, 0.0, 0.0, 0.0, kUnit, -(kCanvasH - kShownH) / 2.0 * kUnit};

        // What the look reads from the disc.
        constexpr std::string_view kAudioScene = "DATA/GUI/FG_AUDIO_SETTINGS_MENU.TRB";
        constexpr std::string_view kOptionsScene = "DATA/GUI/FG_OPTIONS_MENU_PS2.TRB";
        constexpr std::string_view kSkinScene = "DATA/GUI/SKIN.TRB";
        constexpr std::string_view kBackgroundScene = "DATA/GUI/BG_MAIN_MENU_INVADERS.TRB";
        constexpr std::string_view kStartScene = "DATA/GUI/FG_START_MENU.TRB";
        constexpr std::string_view kScenes[] = {kAudioScene, kOptionsScene, kSkinScene, kBackgroundScene, kStartScene};
        constexpr std::string_view kFonts[] = {"Boogers_BB", "Realpolitik_Condensed"};
        constexpr ArtList kArt{{}, {}, kLogoTiles, kFonts, {}, false, kScenes}; // the textures: the logo's tiles
        constexpr std::string_view kHeroes[] = {"BG_OBJ", "FlyerAnimations", "MG_OBJ", "FG_OBJ"};

        // What a setting is called here: BUTTONS for BUTTON PROMPTS.
        std::string labelOf(const PageRow &row)
        {
            if (!row.setting)
                return row.label;
            return row.setting->id == SettingId::ButtonPrompts ? "BUTTONS" : row.setting->label;
        }

        std::optional<std::string> valueOf(const PageRow &row)
        {
            if (!row.setting)
                return std::nullopt;
            return row.none ? std::string("NONE") : row.setting->currentLabel;
        }

        // The arrow keys as the keycaps' arrows.
        std::string_view keyLabel(std::string_view label)
        {
            if (label == "Up")
                return "^";
            if (label == "Down")
                return "v";
            if (label == "Left")
                return "<";
            if (label == "Right")
                return ">";
            return label;
        }

        std::string number(double v)
        {
            char text[32];
            std::snprintf(text, sizeof(text), "%.2f", v);
            return text;
        }

        // The XuiVisual of that id in a scene (the skin's controls' visuals), the last of the name.
        const xui::Element *visual(const xui::Element &e, std::string_view id)
        {
            const xui::Element *found = e.cls == "XuiVisual" && e.id() == id ? &e : nullptr;
            for (const xui::Element &c : e.children)
            {
                if (const xui::Element *deeper = visual(c, id))
                    found = deeper;
            }
            return found;
        }

        double widthOf(const xui::Element &e)
        {
            const xui::Value *v = e.prop("Width");
            return v && v->type == xui::Type::Float ? v->f : 0.0;
        }

        double heightOf(const xui::Element &e)
        {
            const xui::Value *v = e.prop("Height");
            return v && v->type == xui::Type::Float ? v->f : 0.0;
        }

        class GlobsLook final : public Look
        {
        public:
            ~GlobsLook() override { unload(); }

            void init() override { m_paint.init(); }

            [[nodiscard]] const ArtList &art() const override { return kArt; }

            bool useArt(const DiscArt &art) override
            {
                const auto audio = art.scene(kAudioScene), options = art.scene(kOptionsScene), skin = art.scene(kSkinScene);
                const auto background = art.scene(kBackgroundScene), start = art.scene(kStartScene);
                const launcher::Font *boogers = art.font("Boogers_BB"), *real = art.font("Realpolitik_Condensed");
                if (!audio || !options || !skin || !background || !start || !boogers || !real)
                    return false;
                const xui::Element *splat = audio->scene.root.find("SplatBG"), *capsule = audio->scene.root.find("BgSoundMode");
                const xui::Element *title = options->scene.root.find("SplatCursor5"), *pill = skin->scene.root.find("SplatCursor4");
                const xui::Element *arrow = visual(skin->scene.root, "ArrowRightOptions");
                const xui::Element *tiles = background->scene.root.find("BGImage");
                std::array<const xui::Element *, std::size(kHeroes)> heroes{};
                for (size_t i = 0; i < heroes.size(); ++i)
                    if (!(heroes[i] = start->scene.root.find(kHeroes[i])))
                        return false;
                const xui::Element *splatTop = splat ? splat->find("SplatTop") : nullptr;
                if (!splat || !splatTop || !capsule || !title || !pill || !arrow || !tiles)
                    return false;
                for (const xui::Element *e : {splat, capsule, title, pill})
                    if (widthOf(*e) <= 0.0 || heightOf(*e) <= 0.0)
                        return false;
                // The logo: its four tiles put together (title_logo.h), cut to their alpha's box.
                const launcher::Image logo = joinTitleLogo(art);
                if (logo.width <= 0)
                    return false;
                const launcher::Image cut = alphaBox(logo);
                if (cut.width <= 0 || cut.height <= 0)
                    return false;
                // The background: its tiles put together (resized as one picture, no seams between them) and the box
                // they cover on the XUI canvas.
                launcher::Image backdrop;
                if (!joinTiles(*background, *tiles, backdrop))
                    return false;
                const ui::Bounds tilesBox = ui::xuiBounds(*background, *tiles, {}, {});
                if (tilesBox.empty() || tilesBox.x1 - tilesBox.x0 < 1.0 || tilesBox.y1 - tilesBox.y0 < 1.0)
                    return false;
                if (!m_paint.loadArt(art, kFontSlots) || !m_paint.hasFont(kBoogers) || !m_paint.hasFont(kReal))
                    return false;
                releaseArt();
                m_audio = audio;
                m_options = options;
                m_skin = skin;
                m_background = background;
                m_start = start;
                m_splat = splat;
                m_splatTop = splatTop;
                m_capsule = capsule;
                m_titleSplat = title;
                m_pill = pill;
                m_arrow = arrow;
                m_tiles = tiles;
                m_heroes = heroes;
                m_boogers = *boogers;
                m_real = *real;
                m_valueScale = 0.75 * kCapsuleH / heightOf(*capsule); // the audio page's: the font at 0.75 on the capsule
                m_logo = {ui::premultipliedPixels(cut), cut.width, cut.height};
                m_backdrop = {ui::premultipliedPixels(backdrop), backdrop.width, backdrop.height};
                m_tilesBox = tilesBox;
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
                m_check = Check{};
                m_check.on = m_checkWanted && width == static_cast<int>(kW) && height == static_cast<int>(kH);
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
                    ui::firstRunPage(m_paint, page, {kOrange, kOrange, kDarkText}, hots);
                    break;
                case PageId::Pack: // no HD texture packs for this game
                    background(false);
                    break;
                }
                if (m_check.on && !m_check.pieces.empty())
                    report(page);
                m_hots = nullptr;
            }

        private:
            ui::Painter m_paint;
            std::vector<Hot> *m_hots = nullptr;
            bool m_hasArt = false;
            std::shared_ptr<const SceneArt> m_audio, m_options, m_skin, m_background, m_start;
            const xui::Element *m_splat = nullptr, *m_splatTop = nullptr, *m_capsule = nullptr, *m_titleSplat = nullptr;
            const xui::Element *m_pill = nullptr;
            const xui::Element *m_arrow = nullptr, *m_tiles = nullptr;
            std::array<const xui::Element *, std::size(kHeroes)> m_heroes{};
            launcher::Font m_boogers, m_real; // the painter's fonts' tables, for the game's text layout
            double m_valueScale = 1.0;
            Pixels m_logo;
            Pixels m_backdrop;     // BGImage's tiles put together
            ui::Bounds m_tilesBox; // where they lie on the XUI canvas (units)
            ui::TextureCache m_cache; // textures by what they show and where (one view's worth)

            void releaseArt()
            {
                m_cache.clear();
                m_audio = m_options = m_skin = m_background = m_start = nullptr;
                m_splat = m_splatTop = m_capsule = m_titleSplat = m_pill = m_arrow = m_tiles = nullptr;
                m_heroes = {};
                m_logo = {};
                m_backdrop = {};
                m_tilesBox = {};
                m_hasArt = false;
            }

            // A group of images placed side by side at their own size (BGImage: eight tiles, each as wide and tall as
            // its texture, at whole units): one picture of what they cover, the group's own scale left to the caller.
            static bool joinTiles(const SceneArt &art, const xui::Element &group, launcher::Image &out)
            {
                struct Tile
                {
                    const launcher::Image *image;
                    int x, y;
                };
                std::vector<Tile> tiles;
                int width = 0, height = 0;
                for (const xui::Element &c : group.children)
                {
                    const xui::Value *path = c.prop("ImagePath");
                    const launcher::Image *image = path && path->type == xui::Type::String ? art.texture(path->s) : nullptr;
                    if (c.cls != "XuiImage" || !image || c.prop("Scale") || c.prop("Rotation") ||
                        widthOf(c) != image->width || heightOf(c) != image->height)
                        return false;
                    const xui::Value *at = c.prop("Position");
                    const double px = at && at->type == xui::Type::Vector ? at->v[0] : 0.0;
                    const double py = at && at->type == xui::Type::Vector ? at->v[1] : 0.0;
                    if (px < 0.0 || py < 0.0 || px != std::floor(px) || py != std::floor(py) || px > 4096.0 || py > 4096.0)
                        return false;
                    tiles.push_back({image, static_cast<int>(px), static_cast<int>(py)});
                    width = std::max(width, tiles.back().x + image->width);
                    height = std::max(height, tiles.back().y + image->height);
                }
                if (tiles.empty())
                    return false;
                out.width = width;
                out.height = height;
                out.rgba.assign(static_cast<size_t>(width) * height * 4u, 0u);
                for (const Tile &t : tiles)
                    for (int y = 0; y < t.image->height; ++y)
                        std::copy_n(&t.image->rgba[static_cast<size_t>(y) * t.image->width * 4u],
                                    static_cast<size_t>(t.image->width) * 4u,
                                    &out.rgba[(static_cast<size_t>(t.y + y) * width + t.x) * 4u]);
                return true;
            }

            // The opaque part's box (Pillow's getbbox of the alpha).
            static launcher::Image alphaBox(const launcher::Image &image)
            {
                int x0 = image.width, y0 = image.height, x1 = -1, y1 = -1;
                for (int y = 0; y < image.height; ++y)
                    for (int x = 0; x < image.width; ++x)
                        if (image.rgba[(static_cast<size_t>(y) * image.width + x) * 4u + 3u] != 0u)
                        {
                            x0 = std::min(x0, x);
                            y0 = std::min(y0, y);
                            x1 = std::max(x1, x);
                            y1 = std::max(y1, y);
                        }
                launcher::Image out;
                if (x1 < x0)
                    return out;
                out.width = x1 - x0 + 1;
                out.height = y1 - y0 + 1;
                out.rgba.resize(static_cast<size_t>(out.width) * out.height * 4u);
                for (int y = 0; y < out.height; ++y)
                    std::copy_n(&image.rgba[(static_cast<size_t>(y0 + y) * image.width + x0) * 4u], static_cast<size_t>(out.width) * 4u,
                                &out.rgba[static_cast<size_t>(y) * out.width * 4u]);
                return out;
            }

            template <typename Make>
            const Placed &cached(const std::string &key, Make &&make)
            {
                return m_cache.get(m_paint.view(), key, std::forward<Make>(make));
            }

            // A canvas over what `bounds` covers, a little more for the antialiased edges.
            [[nodiscard]] Canvas canvasOver(const ui::Bounds &b) const
            {
                const ui::View &v = m_paint.view();
                if (b.empty())
                    return Canvas::of(v, 0.0, 0.0, 1.0, 1.0);
                return Canvas::of(v, b.x0 - 2.0, b.y0 - 2.0, b.x1 + 2.0, b.y1 + 2.0);
            }

            void hot(double x, double y, double w, double h, HotKind kind, int index)
            {
                m_hots->push_back({ui::area(x, y, w, h), kind, index, -1});
            }

            // ---- The check (REUNITE_LAUNCHER_CHECK=1, the snapshot tests at 1920x1080) ----
            //
            // The mockup's check: whatever a page draws on its panel (a text with its shadow, a key, a capsule, an
            // arrow, the pill) must stay kMargin px inside the splat's orange (SplatTop) and off the title's splat, the
            // title inside its splat. Every piece's pixels are found on the CPU (a text's from its glyphs' texels), the
            // ones outside counted; "[launcher] check <page>: ..." on stderr when a page's result changes.

            static constexpr int kMargin = 6;

            struct Mask
            {
                int x0 = 0, y0 = 0, w = 0, h = 0;
                std::vector<uint8_t> on;

                [[nodiscard]] bool has(int x, int y) const
                {
                    return x >= x0 && y >= y0 && x < x0 + w && y < y0 + h && on[static_cast<size_t>(y - y0) * w + (x - x0)] != 0u;
                }
            };

            struct Piece
            {
                bool title = false; // checked against the title's splat, else the panel
                std::string label;
                std::vector<std::pair<int, int>> px;
            };

            struct Check
            {
                bool on = false;
                int recordTo = 0; // 0 nothing, 1 the panel, 2 the title
                Mask panel, title;
                std::vector<Piece> pieces;
            };

            bool m_checkWanted = std::getenv("REUNITE_LAUNCHER_CHECK") != nullptr;
            Check m_check;
            std::map<std::string, std::string> m_reported;

            // A canvas at design px (k = 1) over b and `pad` more.
            static Canvas checkCanvas(const ui::Bounds &b, int pad)
            {
                const int x0 = static_cast<int>(std::floor(b.x0)) - pad, y0 = static_cast<int>(std::floor(b.y0)) - pad;
                const int x1 = static_cast<int>(std::ceil(b.x1)) + pad, y1 = static_cast<int>(std::ceil(b.y1)) + pad;
                return Canvas(1.0, 0.0, 0.0, x0, y0, x1 - x0, y1 - y0);
            }

            static Mask maskOf(const Canvas &c, int threshold)
            {
                Mask m{c.x(), c.y(), c.width(), c.height(), {}};
                m.on.resize(static_cast<size_t>(m.w) * m.h);
                for (size_t i = 0; i < m.on.size(); ++i)
                    m.on[i] = c.pixels()[i * 4u + 3u] >= threshold ? 1u : 0u;
                return m;
            }

            // Pillow's MinFilter (shrink) / MaxFilter (grow) of a square 2r + 1 wide, outside the mask empty.
            static Mask filtered(const Mask &m, int r, bool shrink)
            {
                Mask out = m;
                std::vector<uint8_t> across(m.on.size());
                for (int pass = 0; pass < 2; ++pass)
                {
                    const std::vector<uint8_t> &in = pass == 0 ? m.on : across;
                    std::vector<uint8_t> &to = pass == 0 ? across : out.on;
                    for (int y = 0; y < m.h; ++y)
                        for (int x = 0; x < m.w; ++x)
                        {
                            uint8_t v = shrink ? 1u : 0u;
                            for (int d = -r; d <= r; ++d)
                            {
                                const int xx = pass == 0 ? x + d : x, yy = pass == 0 ? y : y + d;
                                const uint8_t s = (xx < 0 || yy < 0 || xx >= m.w || yy >= m.h) ? 0u : in[static_cast<size_t>(yy) * m.w + xx];
                                v = shrink ? std::min(v, s) : std::max(v, s);
                            }
                            to[static_cast<size_t>(y) * m.w + x] = v;
                        }
                }
                return out;
            }

            void record(const std::string &label, const Canvas &c)
            {
                Piece p{m_check.recordTo == 2, label, {}};
                for (int y = 0; y < c.height(); ++y)
                    for (int x = 0; x < c.width(); ++x)
                        if (c.pixels()[(static_cast<size_t>(y) * c.width() + x) * 4u + 3u] > 48u)
                            p.px.emplace_back(c.x() + x, c.y() + y);
                m_check.pieces.push_back(std::move(p));
            }

            // A line's texels (alpha > 48) as the painter draws them at k design px per font px from (x, top).
            void recordText(GameFont font, std::string_view s, double x, double top, double k, const std::string &label)
            {
                const launcher::Font &f = tableOf(font);
                Piece p{m_check.recordTo == 2, label, {}};
                double pen = x;
                for (const char32_t c : ui::utf32(s))
                {
                    if (const launcher::Glyph *g = f.glyph(c))
                    {
                        const double cx = pen + g->before * k, cy = top + f.cellTop(*g) * k;
                        for (int py = static_cast<int>(std::floor(cy)); py < static_cast<int>(std::ceil(cy + g->h * k)); ++py)
                            for (int px = static_cast<int>(std::floor(cx)); px < static_cast<int>(std::ceil(cx + g->w * k)); ++px)
                            {
                                const int tx = static_cast<int>(std::floor((px + 0.5 - cx) / k));
                                const int ty = static_cast<int>(std::floor((py + 0.5 - cy) / k));
                                if (tx < 0 || ty < 0 || tx >= g->w || ty >= g->h)
                                    continue;
                                if (f.atlas.rgba[(static_cast<size_t>(g->y + ty) * f.atlas.width + g->x + tx) * 4u + 3u] > 48u)
                                    p.px.emplace_back(px, py);
                            }
                    }
                    pen += ui::xuiAdvance(f, c) * k;
                }
                m_check.pieces.push_back(std::move(p));
            }

            // The page's areas: the orange less kMargin, less the title's splat and kMargin round it; the title's splat
            // less kMargin.
            void checkAreas(const ui::Affine &splat, double tx0, double ty0, double tx1, double ty1)
            {
                const ui::Bounds ob = ui::xuiBounds(*m_audio, *m_splatTop, splat, {});
                Canvas orange = checkCanvas(ob, 2);
                ui::XuiPainter(orange, *m_audio).draw(*m_splatTop, splat, 1.0, {});
                const ui::Overrides none;
                Canvas title = checkCanvas(ui::xuiBoxBounds(*m_options, *m_titleSplat, tx0, ty0, tx1, ty1, none), kMargin + 2);
                ui::XuiPainter(title, *m_options).box(*m_titleSplat, tx0, ty0, tx1, ty1, ui::timelinesAt(*m_titleSplat));
                const Mask splatMask = maskOf(title, 128);
                m_check.title = filtered(splatMask, kMargin, true);
                const Mask covered = filtered(splatMask, kMargin, false);
                m_check.panel = filtered(maskOf(orange, 128), kMargin, true);
                for (int y = 0; y < m_check.panel.h; ++y)
                    for (int x = 0; x < m_check.panel.w; ++x)
                        if (covered.has(m_check.panel.x0 + x, m_check.panel.y0 + y))
                            m_check.panel.on[static_cast<size_t>(y) * m_check.panel.w + x] = 0u;
            }

            void report(const PageView &page)
            {
                std::string result;
                for (const Piece &p : m_check.pieces)
                {
                    const Mask &area = p.title ? m_check.title : m_check.panel;
                    size_t outside = 0;
                    int x0 = INT32_MAX, y0 = INT32_MAX, x1 = INT32_MIN, y1 = INT32_MIN;
                    for (const auto &[x, y] : p.px)
                        if (!area.has(x, y))
                        {
                            ++outside;
                            x0 = std::min(x0, x);
                            y0 = std::min(y0, y);
                            x1 = std::max(x1, x);
                            y1 = std::max(y1, y);
                        }
                    if (outside)
                        result += (result.empty() ? "" : "; ") + p.label + " " + std::to_string(outside) + " px outside at (" +
                                  std::to_string(x0) + ", " + std::to_string(y0) + ")-(" + std::to_string(x1) + ", " +
                                  std::to_string(y1) + ")";
                }
                if (result.empty())
                    result = "everything inside its panel (" + std::to_string(m_check.pieces.size()) + " pieces)";
                const char *name = page.page == PageId::Play ? "play" : page.page == PageId::Controls ? "controls" : "picture";
                const std::string key = std::string(name) + ":" + std::to_string(page.selected) + (page.capturing ? ":capture" : "");
                if (m_reported[key] != result)
                {
                    m_reported[key] = result;
                    std::fprintf(stderr, "[launcher] check %s: %s\n", key.c_str(), result.c_str());
                    // REUNITE_LAUNCHER_CHECK=<folder>: a page with pieces outside also gets its areas as a picture (PGM:
                    // the panel white, the title grey, each piece's pixels outside black).
                    const char *folder = std::getenv("REUNITE_LAUNCHER_CHECK");
                    if (folder && std::string_view(folder) != "1" && result.find(" outside at ") != std::string::npos)
                        writeAreas(std::string(folder) + "/check_" + std::string(name) + "_" + std::to_string(page.selected) +
                                   (page.capturing ? "_capture" : "") + ".pgm");
                }
            }

            void writeAreas(const std::string &path) const
            {
                const int w = static_cast<int>(kW), h = static_cast<int>(kH);
                std::vector<uint8_t> grey(static_cast<size_t>(w) * h, 64u);
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        grey[static_cast<size_t>(y) * w + x] = m_check.panel.has(x, y) ? 255u : m_check.title.has(x, y) ? 160u : 64u;
                for (const Piece &p : m_check.pieces)
                    for (const auto &[x, y] : p.px)
                        if (x >= 0 && y >= 0 && x < w && y < h && !(p.title ? m_check.title : m_check.panel).has(x, y))
                            grey[static_cast<size_t>(y) * w + x] = 0u;
                if (std::FILE *f = std::fopen(path.c_str(), "wb"))
                {
                    std::fprintf(f, "P5\n%d %d\n255\n", w, h);
                    std::fwrite(grey.data(), 1u, grey.size(), f);
                    std::fclose(f);
                }
            }

            // ---- Text, as the game places its XUI texts ----

            [[nodiscard]] const launcher::Font &tableOf(GameFont font) const
            {
                return font == kBoogers ? m_boogers : m_real;
            }

            [[nodiscard]] double textWidth(GameFont font, std::string_view s, double k) const
            {
                return ui::xuiTextWidth(tableOf(font), s) * k;
            }

            // One line, k design px per font px, its glyph cells centred on `mid` (the line: the first glyph's height +
            // the font's spacing), its drop shadow one font px down and right. Returns the width.
            double text(GameFont font, std::string_view s, double x, double mid, double k, Color colour,
                        Anchor anchor = Anchor::Left, std::optional<Color> shadow = kShadow)
            {
                const double w = textWidth(font, s, k);
                x -= anchor == Anchor::Centre ? w / 2.0 : anchor == Anchor::Right ? w : 0.0;
                const double top = mid - ui::xuiLineHeight(tableOf(font), s) * k / 2.0;
                if (shadow)
                    m_paint.text(font, s, x + k, top + k, *shadow, k);
                m_paint.text(font, s, x, top, colour, k);
                if (m_check.on && m_check.recordTo != 0)
                {
                    recordText(font, s, x, top, k, "text '" + std::string(s) + "'");
                    if (shadow)
                        recordText(font, s, x + k, top + k, k, "shadow of '" + std::string(s) + "'");
                }
                return w;
            }

            // Lines centred on cx, wrapped to `width` design px as the game wraps, from `top`; returns the bottom.
            double paragraph(GameFont font, std::string_view s, double cx, double top, double width, double k, Color colour)
            {
                if (s.empty())
                    return top;
                double lineHeight = 0.0;
                const std::vector<ui::TextLine> lines = ui::layoutText(tableOf(font), s, width / k, true, 0, lineHeight);
                for (size_t i = 0; i < lines.size(); ++i)
                    text(font, lines[i].text, cx, top + (static_cast<double>(i) + 0.5) * lineHeight * k, k, colour, Anchor::Centre);
                return top + static_cast<double>(lines.size()) * lineHeight * k;
            }

            // ---- The backdrop ----

            // The menus' background over the whole window (BGImage's tiles as one picture, scaled to cover it, its middle
            // shown); with `heroes` the main menu's art without its menu, at their "Stop" frames, placed as at 16:9.
            void background(bool heroes)
            {
                ui::drawPlaced(cached(heroes ? "backdrop heroes" : "backdrop", [&] { return backdrop(heroes); }));
            }

            Canvas backdrop(bool heroes)
            {
                const ui::View &v = m_paint.view();
                Canvas c(v.k, v.ox, v.oy, 0, 0, v.width, v.height);
                std::vector<uint8_t> &px = c.pixels();
                for (size_t i = 3; i < px.size(); i += 4u)
                    px[i] = 255u;
                // The tiles' box scaled to cover the window, centred (at 16:9 the game's own place: the width filled).
                const double bw = m_tilesBox.x1 - m_tilesBox.x0, bh = m_tilesBox.y1 - m_tilesBox.y0;
                const double s = std::max(v.width / bw, v.height / bh); // target px per unit
                const double x0 = ui::pyRound((v.width - bw * s) / 2.0), x1 = ui::pyRound((v.width + bw * s) / 2.0);
                const double y0 = ui::pyRound((v.height - bh * s) / 2.0), y1 = ui::pyRound((v.height + bh * s) / 2.0);
                const int tw = std::max(1, static_cast<int>(x1 - x0)), th = std::max(1, static_cast<int>(y1 - y0));
                std::vector<float> sized = ui::resize(m_backdrop.rgba, m_backdrop.w, m_backdrop.h, tw, th, ui::Resample::Bicubic);
                for (size_t i = 0; i < sized.size(); i += 4u) // in range, colour no brighter than its alpha
                {
                    sized[i + 3u] = std::clamp(sized[i + 3u], 0.0f, 255.0f);
                    for (size_t ch = 0; ch < 3u; ++ch)
                        sized[i + ch] = std::clamp(sized[i + ch], 0.0f, sized[i + 3u]);
                }
                c.image(sized, tw, th, static_cast<int>(x0), static_cast<int>(y0));
                if (heroes)
                {
                    // Standing on the window's bottom edge (a window taller than 16:9 would show where their pictures
                    // end); across, where the 16:9 design puts them.
                    ui::Affine onBottom = kCanvas;
                    onBottom.f += std::max(0.0, v.bottom() - kH);
                    const ui::Overrides stop = ui::timelinesAt(m_start->scene.root);
                    ui::XuiPainter art(c, *m_start);
                    for (const xui::Element *e : m_heroes)
                        art.draw(*e, onBottom, 1.0, stop);
                }
                return c;
            }

            // The title's logo, `width` design px wide (0.75 of its height, as the game shows it), its top-left at (x, y).
            void logo(double x, double y, double width)
            {
                const ui::View &v = m_paint.view();
                const double height = ui::pyRound(width * m_logo.h / (m_logo.w * kLogoWidthScale));
                ui::drawPlaced(cached("logo", [&]
                {
                    const int tw = std::max(1, static_cast<int>(ui::pyRound(width * v.k)));
                    const int th = std::max(1, static_cast<int>(ui::pyRound(height * v.k)));
                    Canvas c(v.k, v.ox, v.oy, static_cast<int>(ui::pyRound(v.X(x))), static_cast<int>(ui::pyRound(v.Y(y))), tw, th);
                    c.image(ui::resize(m_logo.rgba, m_logo.w, m_logo.h, tw, th, ui::Resample::Lanczos), tw, th, c.x(), c.y());
                    return c;
                }));
            }

            // ---- A page: the goo splat, the title on its olive splat across the top edge ----

            void panel(double x0, double y0, double x1, double y1, std::string_view title)
            {
                const double w = std::max(textWidth(kBoogers, title, kTitleScale) + 150.0, 520.0);
                const double cx = (x0 + x1) / 2.0, ty = y0 - 62.0;
                const std::string key = "panel " + number(x0) + " " + number(y0) + " " + number(x1) + " " + number(y1) + " " + number(w);
                ui::drawPlaced(cached(key, [&]
                {
                    const ui::Overrides splat = ui::timelinesAt(*m_splat), splatTitle = ui::timelinesAt(*m_titleSplat);
                    ui::Bounds b = ui::xuiBoxBounds(*m_audio, *m_splat, x0, y0, x1, y1, splat);
                    const ui::Bounds t = ui::xuiBoxBounds(*m_options, *m_titleSplat, cx - w / 2.0, ty, cx + w / 2.0, ty + 150.0, splatTitle);
                    b.add({t.x0, t.y0});
                    b.add({t.x1, t.y1});
                    Canvas c = canvasOver(b);
                    ui::XuiPainter(c, *m_audio).box(*m_splat, x0, y0, x1, y1, splat);
                    ui::XuiPainter(c, *m_options).box(*m_titleSplat, cx - w / 2.0, ty, cx + w / 2.0, ty + 150.0, splatTitle);
                    return c;
                }));
                if (m_check.on)
                {
                    const ui::Affine splatMap{(x1 - x0) / widthOf(*m_splat), 0.0, x0, 0.0, (y1 - y0) / heightOf(*m_splat), y0};
                    checkAreas(splatMap, cx - w / 2.0, ty, cx + w / 2.0, ty + 150.0);
                }
                m_check.recordTo = 2;
                text(kBoogers, title, cx, ty + 70.0, kTitleScale, kOrange, Anchor::Centre);
                m_check.recordTo = 1; // what follows is on the panel, until the prompts
            }

            // ---- Rows ----

            // The chosen row's olive pill from x0 to x1, h tall, centred on mid.
            void pill(double x0, double x1, double mid, double h)
            {
                const std::string key = "pill " + number(x0) + " " + number(x1) + " " + number(mid) + " " + number(h);
                ui::drawPlaced(cached(key, [&]
                {
                    const ui::Overrides over = ui::timelinesAt(*m_pill);
                    Canvas c = canvasOver(ui::xuiBoxBounds(*m_skin, *m_pill, x0, mid - h / 2.0, x1, mid + h / 2.0, over));
                    ui::XuiPainter(c, *m_skin).box(*m_pill, x0, mid - h / 2.0, x1, mid + h / 2.0, over);
                    return c;
                }));
                if (m_check.on && m_check.recordTo != 0)
                {
                    const ui::Overrides over = ui::timelinesAt(*m_pill);
                    Canvas c = checkCanvas(ui::xuiBoxBounds(*m_skin, *m_pill, x0, mid - h / 2.0, x1, mid + h / 2.0, over), 2);
                    ui::XuiPainter(c, *m_skin).box(*m_pill, x0, mid - h / 2.0, x1, mid + h / 2.0, over);
                    record("pill", c);
                }
            }

            // The skin's value arrow (`size` px, centred at (cx, cy); the left one mirrored), lit when focused.
            [[nodiscard]] ui::Affine arrowMap(double cx, double cy, double size, bool left) const
            {
                const xui::Value *w = m_arrow->prop("Width");
                const double s = size / (w && w->type == xui::Type::Float ? w->f : 56.0);
                return {left ? -s : s, 0.0, cx + (left ? size / 2.0 : -size / 2.0), 0.0, s, cy - size / 2.0};
            }

            // A value as the game's audio page shows one: the left arrow, the capsule (w wide) with the value centred in
            // it as the game centres its texts, the right arrow; ends at x1. Returns the arrows' outer ends.
            std::pair<double, double> chooser(double x1, double mid, const std::string &value, bool focused, double w)
            {
                const double ax1 = x1 - kArrow / 2.0, cx1 = x1 - kArrow - 6.0, cx0 = cx1 - w, ax0 = cx0 - 6.0 - kArrow / 2.0;
                const double h = kCapsuleH;
                const std::string key = "chooser " + number(cx0) + " " + number(cx1) + " " + number(mid) + (focused ? " lit" : "");
                const int64_t named = m_arrow->namedFrame(focused ? "FocusLoop" : "Normal");
                const ui::Overrides lit = ui::timelinesAt(*m_arrow, m_arrow->id(), named >= 0 ? double(named) : 0.0);
                const ui::Overrides capsule = ui::timelinesAt(*m_capsule);
                const ui::Affine left = arrowMap(ax0, mid, kArrow, true), right = arrowMap(ax1, mid, kArrow, false);
                const auto bounds = [&](bool withCapsule, bool withArrows)
                {
                    ui::Bounds b;
                    if (withCapsule)
                        b = ui::xuiBoxBounds(*m_audio, *m_capsule, cx0, mid - h / 2.0, cx1, mid + h / 2.0, capsule);
                    for (const xui::Element &e : m_arrow->children)
                        for (const ui::Affine &m : {left, right})
                            if (const ui::Bounds a = ui::xuiBounds(*m_skin, e, m, lit); withArrows && !a.empty())
                            {
                                b.add({a.x0, a.y0});
                                b.add({a.x1, a.y1});
                            }
                    return b;
                };
                const auto paint = [&](Canvas &c, bool withCapsule, bool withArrows)
                {
                    if (withCapsule)
                        ui::XuiPainter(c, *m_audio).box(*m_capsule, cx0, mid - h / 2.0, cx1, mid + h / 2.0, capsule);
                    ui::XuiPainter arrows(c, *m_skin);
                    for (const ui::Affine &m : {left, right})
                        for (const xui::Element &e : m_arrow->children)
                            if (withArrows)
                                arrows.draw(e, m, 1.0, lit);
                };
                ui::drawPlaced(cached(key, [&]
                {
                    Canvas c = canvasOver(bounds(true, true));
                    paint(c, true, true);
                    return c;
                }));
                if (m_check.on && m_check.recordTo != 0)
                {
                    Canvas capsuleOnly = checkCanvas(bounds(true, false), 2);
                    paint(capsuleOnly, true, false);
                    record("capsule of " + value, capsuleOnly);
                    Canvas arrowsOnly = checkCanvas(bounds(false, true), 2);
                    paint(arrowsOnly, false, true);
                    record("arrows of " + value, arrowsOnly);
                }
                text(kBoogers, value, (cx0 + cx1) / 2.0, mid, m_valueScale, kValue, Anchor::Centre, kBlack);
                return {ax0 - kArrow / 2.0, ax1 + kArrow / 2.0};
            }

            // The mockup's rows_in(): labels from x0 (orange; the chosen one white on the pill, which starts pillFrom
            // before them), values in choosers ending at x1 (the capsules as wide as the page's widest value + 110);
            // y is the first row's middle, `first` the page's index of rows[0]. Returns the y after the last row.
            double rows(double x0, double x1, double y, const std::vector<PageRow> &rows, int selected, double step,
                        double pillFrom, int first = 0)
            {
                double widest = 0.0;
                bool values = false;
                for (const PageRow &row : rows)
                    if (const auto value = valueOf(row))
                    {
                        widest = std::max(widest, textWidth(kBoogers, *value, m_valueScale));
                        values = true;
                    }
                const double box = values ? widest + 110.0 : 0.0;
                for (size_t i = 0; i < rows.size(); ++i)
                {
                    const PageRow &row = rows[i];
                    const int index = static_cast<int>(i) + first;
                    const double mid = y + static_cast<double>(i) * step;
                    const std::string label = labelOf(row);
                    const std::optional<std::string> value = valueOf(row);
                    const bool chosen = index == selected;
                    if (chosen)
                    {
                        const double end = value ? x1 + 12.0 : x0 + textWidth(kBoogers, label, kLabel) + 110.0;
                        pill(x0 - pillFrom, end, mid + 2.0, std::min(step + 10.0, 92.0));
                    }
                    text(kBoogers, label, x0, mid, kLabel, chosen ? kWhite : kOrange);
                    hot(x0 - pillFrom, mid - step / 2.0, x1 + 12.0 - (x0 - pillFrom), step, HotKind::Row, index);
                    if (value)
                    {
                        const auto [left, right] = chooser(x1, mid, *value, chosen, box);
                        if (!row.none)
                        {
                            const double half = (right - left) / 2.0;
                            hot(left - 8.0, mid - step / 2.0, half + 8.0, step, HotKind::Prev, index);
                            hot(left + half, mid - step / 2.0, half + 8.0, step, HotKind::Next, index);
                        }
                    }
                }
                return y + static_cast<double>(rows.size()) * step;
            }

            // ---- Keys and prompts ----

            double keycap(double x, double y, std::string_view label, bool draw = true)
            {
                const double w = ui::gameKeycap(m_paint, m_cache, kKeys, x, y, keyLabel(label), draw);
                if (draw && m_check.on && m_check.recordTo != 0)
                {
                    const double h = kKeys.height;
                    ui::Bounds b;
                    b.add({x, y});
                    b.add({x + w, y + h});
                    Canvas c = checkCanvas(b, 1);
                    c.fill({ui::roundedRect(x, y, x + w, y + h, 0.3 * h, 1.0)}, kKeys.edge);
                    record("key " + std::string(label), c);
                }
                return w;
            }

            double keysWidth(const std::vector<std::string> &keys)
            {
                double w = 0.0;
                for (const std::string &k : keys)
                    w += keycap(0.0, 0.0, k, false) + 8.0;
                return w;
            }

            // The game's prompts at the foot, ending at xRight (its "BACK  CONFIRM"): the keys, then the word in
            // Realpolitik_Condensed, white with its shadow; y is the keys' top.
            void prompts(const std::vector<Prompt> &items, double xRight, double y)
            {
                constexpr double kGap = 70.0;
                std::vector<double> widths;
                double total = 0.0;
                for (const Prompt &item : items)
                {
                    widths.push_back(keysWidth(item.keys) + 6.0 + textWidth(kReal, item.label, kPromptScale));
                    total += widths.back();
                }
                double x = xRight - total - kGap * (items.empty() ? 0.0 : static_cast<double>(items.size()) - 1.0);
                std::vector<ui::PromptPlace> places;
                for (size_t i = 0; i < items.size(); ++i)
                {
                    ui::PromptPlace place;
                    double kx = x;
                    for (const std::string &k : items[i].keys)
                    {
                        const double w = keycap(kx, y, k);
                        place.keys.push_back(ui::area(kx, y, w, kKeys.height));
                        kx += w + 8.0;
                    }
                    text(kReal, items[i].label, kx + 6.0, y + kKeys.height / 2.0, kPromptScale, kPromptText);
                    place.item = ui::area(x, y, widths[i], kKeys.height);
                    places.push_back(std::move(place));
                    x += widths[i] + kGap;
                }
                ui::promptHots(places, items, *m_hots);
            }

            void version(const PageView &page)
            {
                const ui::View &v = m_paint.view();
                text(kReal, page.version, v.right() - 28.0, -v.oy / v.k + 36.0, kVersionScale, kHintText, Anchor::Right);
            }

            // ---- The pages ----

            // The main menu's look: its heroes and globs at the left, the logo over them, the rows on the splat at the
            // right; a note (a setting the environment overrides, a disc that cannot be used) under the rows.
            void drawPlay(const PageView &page)
            {
                background(true);
                logo(70.0, 10.0, 470.0);
                // The splat as tall as its rows: 175 px under the last row's middle (ten rows: y 986), the least the panel
                // check passes with (the rim rises at its left, where QUIT's pill is, and higher the taller the splat: 170
                // put the pill on it).
                constexpr double x0 = 870.0, y0 = 150.0, x1 = 1880.0;
                constexpr double kStep = 59.0, kFirst = y0 + 130.0, kBelow = 175.0;
                const double y1 = kFirst + static_cast<double>(std::max<size_t>(page.rows.size(), 1u) - 1u) * kStep + kBelow;
                panel(x0, y0, x1, y1, "REUNITE");
                rows(x0 + 160.0, x1 - 110.0, kFirst, page.rows, page.selected, kStep, 50.0);
                // A note in the splat's free corner: under the values, right of CONTROLS, PICTURE and QUIT (below the rows
                // the splat's rim rises at its left, y 862 at x 1000-1140), smaller when a long one would reach the rim.
                if (!page.hint.empty())
                {
                    size_t last = 0;
                    for (size_t i = 0; i < page.rows.size(); ++i)
                        if (page.rows[i].setting)
                            last = i;
                    constexpr double kWidth = 520.0, kCentre = x1 - 350.0;
                    // The rim's rise at the corner scales with the splat's height (128 px of 840 measured), 12 px kept.
                    const double kBottom = y1 - 128.0 * (y1 - y0) / 840.0 - 12.0;
                    const double top = kFirst + static_cast<double>(last) * kStep + kStep / 2.0 + 20.0;
                    // Its widest word whole on a line (a variable's name: the game's wrapping would cut it).
                    double word = 0.0;
                    for (size_t start = 0; start < page.hint.size();)
                    {
                        const size_t end = std::min(page.hint.find(' ', start), page.hint.size());
                        word = std::max(word, ui::xuiTextWidth(m_real, std::string_view(page.hint).substr(start, end - start)));
                        start = end + 1u;
                    }
                    double k = kHintScale;
                    for (; k > 0.9; k -= 0.06)
                    {
                        double lineHeight = 0.0;
                        const size_t lines = ui::layoutText(m_real, page.hint, kWidth / k, true, 0, lineHeight).size();
                        if (top + static_cast<double>(lines) * lineHeight * k <= kBottom && word * k <= kWidth)
                            break;
                    }
                    paragraph(kReal, page.hint, kCentre, top, kWidth, k, kHintText);
                }
                m_check.recordTo = 0; // the prompts and the version lie off the panel
                prompts(page.prompts, kW - 60.0, kH - 78.0);
                version(page);
            }

            void drawControls(const PageView &page)
            {
                background(false);
                constexpr double x0 = 130.0, y0 = 190.0, x1 = 1800.0, y1 = 920.0;
                panel(x0, y0, x1, y1, "CONTROLS");
                constexpr double kStep = 100.0;
                const double y = y0 + 150.0;
                const size_t n = page.actions.size(), per = (n + 1u) / 2u;
                // Two columns, each its keys after its longest action; the chosen pill ends a little after the column's
                // longest row of keys, whichever row is chosen.
                for (size_t c = 0; c < 2u; ++c)
                {
                    const double cx = c == 0u ? x0 + 220.0 : x0 + 880.0;
                    double labels = 0.0, keys = 0.0;
                    for (size_t i = c * per; i < std::min(n, (c + 1u) * per); ++i)
                    {
                        const ActionRow &row = page.actions[i];
                        labels = std::max(labels, textWidth(kBoogers, row.label, kLabel));
                        keys = std::max(keys, row.keyCaps.empty() ? textWidth(kBoogers, "NONE", kLabel) : keysWidth(row.keyCaps));
                    }
                    const double keysX = cx + labels + 50.0, end = keysX + keys + 24.0;
                    for (size_t i = c * per; i < std::min(n, (c + 1u) * per); ++i)
                    {
                        const ActionRow &row = page.actions[i];
                        const double mid = y + static_cast<double>(i - c * per) * kStep;
                        const bool chosen = static_cast<int>(i) == page.selected;
                        if (chosen)
                            pill(cx - 70.0, end, mid + 2.0, 92.0);
                        text(kBoogers, row.label, cx, mid, kLabel, chosen ? kWhite : kOrange);
                        double kx = keysX;
                        for (const std::string &k : row.keyCaps)
                            kx += keycap(kx, mid - kKeys.height / 2.0, k) + 8.0;
                        if (row.keyCaps.empty()) // no key bound
                            text(kBoogers, "NONE", kx, mid, kLabel, chosen ? kWhite : kOrange);
                        hot(cx - 70.0, mid - kStep / 2.0, end - cx + 70.0, kStep, HotKind::Row, static_cast<int>(i));
                    }
                }
                double below = y + static_cast<double>(per > 0u ? per - 1u : 0u) * kStep;
                // The settings under the table (none in this game's description), then the hint.
                if (!page.rows.empty())
                    below = rows(x0 + 220.0, x1 - 140.0, below + kStep, page.rows, page.selected, 68.0, 60.0, static_cast<int>(n)) -
                            68.0;
                paragraph(kReal, page.hint, (x0 + x1) / 2.0, below + 58.0, x1 - x0 - 380.0, kHintScale, kHintText);
                m_check.recordTo = 0; // the prompts and the version lie off the panel
                prompts(page.prompts, kW - 60.0, kH - 78.0);
                version(page);
            }

            void drawPicture(const PageView &page)
            {
                background(false);
                constexpr double x0 = 330.0, y0 = 190.0, x1 = 1590.0, y1 = 920.0;
                panel(x0, y0, x1, y1, "PICTURE");
                const double end = rows(x0 + 180.0, x1 - 140.0, y0 + 135.0, page.rows, page.selected, 68.0, 60.0);
                paragraph(kReal, page.hint, (x0 + x1) / 2.0, end - 20.0, x1 - x0 - 460.0, kHintScale, kHintText);
                m_check.recordTo = 0; // the prompts and the version lie off the panel
                prompts(page.prompts, kW - 60.0, kH - 78.0);
                version(page);
            }
        };

        // The PLAY page's settings (BUTTON PROMPTS among them, as BUTTONS: no HD texture packs for this game; EXTRAS,
        // the developers' level select and the rest they left, games/globs/src/level_select.cpp, extras.cpp).
        constexpr SettingId kPlaySettings[] = {SettingId::Resolution, SettingId::FrameRate,     SettingId::Widescreen,
                                               SettingId::Fullscreen, SettingId::ButtonPrompts, SettingId::Extras};

        // The game's own actions (its CONTROL SETTINGS names Move, Jump, Attack,
        // Interact, Gadget Attack, Gadget Combo, Character Swap, Pause): the left stick moves, Cross jumps, Square
        // attacks, Triangle interacts, R1 uses the gadget, L1 starts the gadget combo, the D-pad swaps the character,
        // Start pauses.
        constexpr ActionSpec kActions[] = {
            {"MOVE", "Move", 4, {"LUp", "LLeft", "LDown", "LRight"}, {"up", "left", "down", "right"}, false},
            {"JUMP", "Jump", 1, {"Cross"}, {""}, true},
            {"ATTACK", "Attack", 1, {"Square"}, {""}, true},
            {"INTERACT", "Interact", 1, {"Triangle"}, {""}, true},
            {"GADGET ATTACK", "Gadget attack", 1, {"R1"}, {""}, true},
            {"GADGET COMBO", "Gadget combo", 1, {"L1"}, {""}, true},
            {"CHARACTER SWAP", "Character swap", 4, {"Up", "Left", "Down", "Right"}, {"up", "left", "down", "right"}, false},
            {"PAUSE", "Pause", 1, {"Start"}, {""}, true},
        };

        std::unique_ptr<Look> makeLook()
        {
            return std::make_unique<GlobsLook>();
        }
    }

    const launcher::Game &launcherGame()
    {
        static const launcher::Game game{kDisc, kDiscTitle, kPlaySettings, {}, kActions, false, &makeLook};
        return game;
    }
}
