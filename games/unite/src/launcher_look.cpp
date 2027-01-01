// Nicktoons Unite!'s launcher: its description and its look, ReUnite's own (tools/launcher/mockup.py is the
// design: the front end's purple clouds, the splash's heroes, the brass windows, the green selection; the pieces of
// src/launcher/launcher_draw.h, drawn from the game's disc as src/launcher/reunite_art.h lists). The pages' layouts are
// mockup.py's play_page, controls_page, picture_page, first_run and pack_window, in its 1920x1080 px.
#include "launcher_look.h"

#include "disc.h"
#include "launcher/launcher_look.h"
#include "launcher/reunite_art.h"

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace reunite::unite
{
    namespace
    {
        using namespace reunite::launcher;
        using ui::Anchor;
        using ui::GameFont;
        using ui::kKeysX;
        using ui::kPadX;
        using ui::kRowMid;
        using ui::kS;
        constexpr Color kWhite = ui::kWhite;
        constexpr Color kGreen = ui::kGreen;
        constexpr Color kGrey = ui::kGrey;
        constexpr Color kHeading{170, 210, 170, 255};
        constexpr Color kPackGreen{150, 240, 120, 255}; // mockup.py pack_pages(): a name, "HD TEXTURES is on."
        constexpr Color kPackSoft{200, 225, 205, 255};  // the sizes, the progress caption
        constexpr double kPackText = 1.8;               // the HD TEXTURES window's lines (Rekord), px per GUI unit

        bool isToggle(const SettingRow &row)
        {
            return row.choices.size() == 2u && row.choices[0].label == "OFF" && row.choices[1].label == "ON";
        }

        class UniteLook final : public Look
        {
        public:
            void init() override { m_paint.init(); }
            [[nodiscard]] const ArtList &art() const override { return kReUniteArt; }
            bool useArt(const DiscArt &art) override { return m_paint.loadArt(art) && m_paint.hasPieces(); }
            [[nodiscard]] bool hasArt() const override { return m_paint.hasArt(); }
            void unload() override { m_paint.unload(); }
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
                    ui::firstRunPage(m_paint, page, {{140, 240, 90, 255}, {120, 220, 60, 255}, {30, 10, 45, 255}}, hots);
                    break;
                case PageId::Pack:
                    drawPack(page);
                    break;
                }
                m_hots = nullptr;
            }

        private:
            ui::Painter m_paint;
            std::vector<Hot> *m_hots = nullptr;

            void hot(Rectangle area, HotKind kind, int index) { m_hots->push_back({area, kind, index, -1}); }

            void addPrompts(const std::vector<Prompt> &prompts, double y, double cx)
            {
                std::vector<ui::PromptItem> items;
                for (const Prompt &prompt : prompts)
                    items.push_back({prompt.label, prompt.keys});
                ui::promptHots(m_paint.prompts(items, y, cx), prompts, *m_hots);
            }

            // mockup.py row() for a setting: label left, "< value >" right; a toggle's OFF greyed; lit when selected. HD
            // TEXTURES without a pack says NONE (plain, no arrows).
            void drawSettingRow(double x0, double x1, double y, double step, const PageRow &page, bool selected, int index)
            {
                const SettingRow &row = *page.setting;
                if (selected)
                    m_paint.rowGlow(x0 + 22.0 * kS, x1 - 22.0 * kS, y);
                m_paint.text(GameFont::Folks18, row.label, x0 + 30.0 * kS, y, selected ? kWhite : kGreen);
                if (page.none)
                {
                    m_paint.text(GameFont::Folks18, "NONE", x1 - 30.0 * kS, y, selected ? kWhite : kGrey, 0.0, Anchor::Right);
                    hot(ui::area(x0 + 22.0 * kS, y + kRowMid - step / 2.0, x1 - x0 - 44.0 * kS, step), HotKind::Row, index);
                    return;
                }
                const bool toggle = isToggle(row);
                const bool on = toggle && row.current == 1;
                const std::string value = "< " + row.currentLabel + " >";
                const double vw = m_paint.text(GameFont::Folks18, value, x1 - 30.0 * kS, y, toggle && !on && !selected ? kGrey : kWhite, 0.0, Anchor::Right);
                const double top = y + kRowMid - step / 2.0;
                const double vx = x1 - 30.0 * kS - vw;
                hot(ui::area(x0 + 22.0 * kS, top, x1 - x0 - 44.0 * kS, step), HotKind::Row, index);
                hot(ui::area(vx - 8.0, top, vw / 2.0 + 8.0, step), HotKind::Prev, index);
                hot(ui::area(vx + vw / 2.0, top, vw / 2.0 + 8.0 * kS, step), HotKind::Next, index);
            }

            // mockup.py play_page().
            void drawPlay(const PageView &page)
            {
                m_paint.clouds();
                m_paint.splash();
                const int selected = page.selected;
                // The window keeps the size of nine rows (the mockup's), so that the prompts stay on the page.
                const double step = std::min(27.0, 243.0 / static_cast<double>(std::max<size_t>(page.rows.size(), 1u))) * kS;
                const double x0 = 1150.0, x1 = 1820.0, y0 = 270.0;
                const double y1 = y0 + 30.0 * kS + page.rows.size() * step + 4.0 * kS;
                m_paint.window("ReUnite", x0, y0, x1, y1, 0.78); // small capitals: the font has no lower case
                double y = y0 + 24.0 * kS;
                for (size_t r = 0; r < page.rows.size(); ++r, y += step)
                {
                    const int i = static_cast<int>(r);
                    if (page.rows[r].setting)
                    {
                        drawSettingRow(x0, x1, y, step, page.rows[r], i == selected, i);
                        continue;
                    }
                    const double cx = (x0 + x1) / 2.0;
                    if (i == selected)
                        m_paint.selectedAction(cx, y, page.rows[r].label);
                    else
                        m_paint.text(GameFont::Folks18, page.rows[r].label, cx, y, kGreen, 0.0, Anchor::Centre);
                    hot(ui::area(x0 + 22.0 * kS, y + kRowMid - step / 2.0, x1 - x0 - 44.0 * kS, step), HotKind::Row, i);
                }
                addPrompts(page.prompts, y1 + 22.0 * kS, (x0 + x1) / 2.0);
                // The version at the target's bottom-right corner (mockup.py: W - 24, H - 40).
                const ui::View &v = m_paint.view();
                m_paint.text(GameFont::Rekord16, page.version, v.right() - 24.0, v.bottom() - 40.0, {200, 180, 220, 255}, 1.4,
                             Anchor::Right);
                // A note (HD TEXTURES, a setting the environment overrides, a disc that cannot be used) in the hint box
                // under the heroes, clear of the prompts.
                if (!page.hint.empty())
                {
                    const double height = m_paint.hintBox(560.0, 0.0, page.hint, 440.0, 1.6, false);
                    m_paint.hintBox(560.0, 1066.0 - height, page.hint, 440.0);
                }
            }

            // mockup.py controls_page(): the table in two halves (action, KEYS, PAD), the settings (BUTTON PROMPTS) under it.
            void drawControls(const PageView &page)
            {
                m_paint.clouds();
                m_paint.splash();
                m_paint.dim(0.5);
                const int selected = page.selected;
                const size_t n = page.actions.size(), per = (n + 1u) / 2u;
                const double step = 28.0 * kS;
                const double x0 = 110.0, x1 = 1810.0, y0 = 220.0;
                const double head = y0 + 18.0 * kS;
                const double y = head + 22.0 * kS;
                const double y1 = y + per * step + 30.0 * kS;
                m_paint.window("CONTROLS", x0, y0, x1, y1);
                const double colw = (x1 - x0) / 2.0;
                // The KEYS and PAD columns where the mockup has them, moved right in a half whose longest label would
                // reach them (SWITCH WEAPON is longer than the mockup's NEXT WEAPON).
                std::array<double, 2> keysX{kKeysX, kKeysX}, padX{kPadX, kPadX};
                for (size_t i = 0; i < n; ++i)
                    keysX[i / per] = std::max(keysX[i / per], m_paint.textWidth(GameFont::Folks18, page.actions[i].label) + 10.0 * kS);
                for (size_t half = 0; half < 2u; ++half)
                {
                    padX[half] = kPadX + (keysX[half] - kKeysX);
                    const double cx = x0 + 45.0 + half * colw;
                    m_paint.text(GameFont::Rekord16, "KEYS", cx + keysX[half], head, kHeading, 1.6);
                    m_paint.text(GameFont::Rekord16, "PAD", cx + padX[half], head, kHeading, 1.6);
                }
                const double padHalf = m_paint.textWidth(GameFont::Rekord16, "PAD", 1.6) / 2.0;
                for (size_t i = 0; i < n; ++i)
                {
                    const ActionRow &row = page.actions[i];
                    const size_t half = i / per;
                    const double cx = x0 + 45.0 + half * colw;
                    const double yy = y + (i % per) * step;
                    const bool sel = static_cast<int>(i) == selected;
                    // The controller's buttons, centred under their heading, side by side when there are several.
                    const double mid = cx + padX[half] + padHalf;
                    const auto glyphOf = [&](const PadSymbol &symbol) -> char32_t
                    {
                        if (symbol.glyph)
                            return symbol.glyph;
                        return symbol.optional && m_paint.hasGlyph(GameFont::Rekord16, symbol.optional) ? symbol.optional : 0;
                    };
                    std::vector<double> widths;
                    double total = 0.0;
                    for (const PadSymbol &symbol : row.padSymbols)
                    {
                        const char32_t glyph = glyphOf(symbol);
                        widths.push_back(glyph ? m_paint.glyphCentred(glyph, 0.0, 0.0, 2.0, false) : m_paint.padcap(0.0, 0.0, symbol.pill, false));
                        total += widths.back();
                    }
                    total += 8.0 * (widths.empty() ? 0.0 : widths.size() - 1.0);
                    if (sel) // the knobs the same distance outside the row's content on both sides
                        m_paint.rowGlow(cx - 6.0 * kS, mid + total / 2.0 + 6.0 * kS, yy);
                    m_paint.text(GameFont::Folks18, row.label, cx, yy, sel ? kWhite : kGreen);
                    double kx = cx + keysX[half];
                    for (const std::string &key : row.keyCaps)
                        kx += m_paint.keycap(kx, yy - 3.0 * kS, key) + 6.0;
                    if (row.keyCaps.empty()) // no key (LOOK by default: the mouse camera is not used)
                        m_paint.text(GameFont::Rekord16, "NONE", cx + keysX[half], yy + kRowMid - 15.0 * 1.6 / 2.0, kGrey, 1.6);
                    double px = mid - total / 2.0;
                    for (size_t s = 0; s < row.padSymbols.size(); ++s)
                    {
                        const PadSymbol &symbol = row.padSymbols[s];
                        if (const char32_t glyph = glyphOf(symbol))
                            m_paint.glyphCentred(glyph, px + widths[s] / 2.0, yy + kRowMid);
                        else
                            m_paint.padcap(px, yy - 3.0 * kS, symbol.pill);
                        px += widths[s] + 8.0;
                    }
                    hot(ui::area(cx - 6.0 * kS - 12.0, yy + kRowMid - step / 2.0, colw - 30.0, step), HotKind::Row, static_cast<int>(i));
                }
                // The settings (BUTTON PROMPTS): label and value centred under the table.
                const double cx = (x0 + x1) / 2.0;
                for (size_t r = 0; r < page.rows.size(); ++r)
                {
                    const SettingRow &setting = *page.rows[r].setting;
                    const int index = static_cast<int>(n + r);
                    const double yBp = y + per * step + 2.0 * kS + r * 24.0 * kS;
                    const std::string label = setting.label + "  ";
                    const std::string value = "< " + setting.currentLabel + " >";
                    const double lw = m_paint.textWidth(GameFont::Folks18, label), vw = m_paint.textWidth(GameFont::Folks18, value);
                    const double left = cx - (lw + vw) / 2.0;
                    if (selected == index)
                        m_paint.rowGlow(left - 8.0 * kS, left + lw + vw + 8.0 * kS, yBp);
                    m_paint.text(GameFont::Folks18, label + value, cx, yBp, kWhite, 0.0, Anchor::Centre);
                    const double top = yBp + kRowMid - 22.0 * kS / 2.0;
                    hot(ui::area(left - 8.0 * kS, top, lw + vw + 16.0 * kS, 22.0 * kS), HotKind::Row, index);
                    hot(ui::area(left + lw - 8.0, top, vw / 2.0 + 8.0, 22.0 * kS), HotKind::Prev, index);
                    hot(ui::area(left + lw + vw / 2.0, top, vw / 2.0 + 8.0 * kS, 22.0 * kS), HotKind::Next, index);
                }
                const double bottom = m_paint.hintBox(cx, y1 + 26.0 * kS, page.hint, 760.0);
                addPrompts(page.prompts, bottom + 10.0 * kS, cx);
            }

            // mockup.py picture_page().
            void drawPicture(const PageView &page)
            {
                m_paint.clouds();
                m_paint.splash();
                m_paint.dim(0.5);
                const double step = 30.0 * kS;
                const double x0 = 560.0, x1 = 1360.0, y0 = 250.0;
                const double y1 = y0 + 28.0 * kS + page.rows.size() * step;
                m_paint.window("PICTURE", x0, y0, x1, y1);
                double y = y0 + 26.0 * kS;
                for (size_t i = 0; i < page.rows.size(); ++i, y += step)
                    drawSettingRow(x0, x1, y, step, page.rows[i], static_cast<int>(i) == page.selected, static_cast<int>(i));
                // The selected setting's help, in the game's own hint box.
                const double bottom = m_paint.hintBox((x0 + x1) / 2.0, y1 + 26.0 * kS, page.hint);
                addPrompts(page.prompts, bottom + 10.0 * kS, (x0 + x1) / 2.0);
            }

            // A file name in one line: a long one loses its middle.
            std::string fitted(const std::string &name, double room)
            {
                if (m_paint.textWidth(GameFont::Rekord16, name, kPackText) <= room)
                    return name;
                const std::string ellipsis = "...";
                std::string head = name.substr(0u, name.size() / 2u), tail = name.substr(name.size() / 2u);
                while ((head.size() > 4u || tail.size() > 4u) && m_paint.textWidth(GameFont::Rekord16, head + ellipsis + tail, kPackText) > room)
                {
                    if (head.size() >= tail.size())
                        head.pop_back();
                    else
                        tail.erase(0u, 1u);
                    while (!head.empty() && (static_cast<unsigned char>(head.back()) & 0xC0u) == 0x80u) // whole characters
                        head.pop_back();
                    while (!tail.empty() && (static_cast<unsigned char>(tail.front()) & 0xC0u) == 0x80u)
                        tail.erase(0u, 1u);
                }
                return head + ellipsis + tail;
            }

            // mockup.py pack_window(): the HD TEXTURES page, laid out like PICTURE: one window on the dimmed background, its
            // lines (Rekord), a progress bar while installing, its rows (the menu's actions), the hint box and the prompts.
            void drawPack(const PageView &page)
            {
                m_paint.clouds();
                m_paint.splash();
                m_paint.dim(0.5);
                const double lh = m_paint.lineHeight(GameFont::Rekord16) * kPackText;
                const double step = 27.0 * kS;
                const double x0 = 540.0, x1 = 1380.0, y0 = 300.0, cx = (x0 + x1) / 2.0;
                const size_t rows = page.rows.size();
                const double content = page.lines.size() * lh + (page.bar ? 29.0 * kS + lh : 0.0) + (rows == 0u ? 0.0 : 8.0 * kS + rows * step);
                const double y1 = y0 + 22.0 * kS + content + 4.0 * kS;
                m_paint.window("HD TEXTURES", x0, y0, x1, y1, 0.0, 260.0);
                double y = y0 + 22.0 * kS;
                for (const PackLine &line : page.lines)
                {
                    const Color colour = line.tone == PackLine::Tone::Good ? kPackGreen : line.tone == PackLine::Tone::Soft ? kPackSoft : kWhite;
                    const std::string text = line.fit ? fitted(line.text, x1 - x0 - 60.0 * kS) : line.text;
                    m_paint.text(GameFont::Rekord16, text, cx, y, colour, kPackText, Anchor::Centre);
                    y += lh;
                }
                if (page.bar)
                {
                    y += 8.0 * kS;
                    y += m_paint.progressBar(x0 + 50.0 * kS, x1 - 50.0 * kS, y, page.fraction) + 8.0 * kS;
                    m_paint.text(GameFont::Rekord16, page.caption, cx, y, kPackSoft, kPackText, Anchor::Centre);
                    y += lh;
                }
                if (rows != 0u)
                {
                    y += 8.0 * kS;
                    for (size_t i = 0; i < rows; ++i, y += step)
                    {
                        if (static_cast<int>(i) == page.selected)
                            m_paint.selectedAction(cx, y, page.rows[i].label);
                        else
                            m_paint.text(GameFont::Folks18, page.rows[i].label, cx, y, kGreen, 0.0, Anchor::Centre);
                        hot(ui::area(x0 + 22.0 * kS, y + kRowMid - step / 2.0, x1 - x0 - 44.0 * kS, step), HotKind::Row, static_cast<int>(i));
                    }
                }
                const double bottom = page.hint.empty() ? y1 + 16.0 * kS : m_paint.hintBox(cx, y1 + 26.0 * kS, page.hint, 640.0);
                if (!page.prompts.empty())
                    addPrompts(page.prompts, bottom + 10.0 * kS, cx);
            }
        };

        // The PLAY page's settings and the one under the Controls table.
        constexpr SettingId kPlaySettings[] = {SettingId::Resolution, SettingId::FrameRate, SettingId::Widescreen,
                                               SettingId::Fullscreen, SettingId::HdTextures, SettingId::ExtrasOnOff};
        constexpr const char *kExtrasHelp = "Adds what the developers left in the game to its own Extras menu: a test level, a note, a "
                                            "mode for filming, and the bonuses without other games' saves.";
        constexpr SettingId kControlsSettings[] = {SettingId::ButtonPrompts};

        // The game's own action map (DATA.ISO /DATA/OPTIONS/CONTROLS_PS2.INI): Move = left
        // stick, Look = right stick, Jump = Circle, Shoot (attack) = Cross, Interact = Square, Defend = R1, Team = L1,
        // WeaponPrevious / WeaponNext = L2 / R2, the D-pad switches hero (the HUD's diamond: up Timmy, right SpongeBob,
        // down Jimmy, left Danny), ActivateChar = Start (pause). Sticks in W A S D order.
        constexpr ActionSpec kActions[] = {
            {"MOVE", "Move", 4, {"LUp", "LLeft", "LDown", "LRight"}, {"up", "left", "down", "right"}, false},
            {"LOOK", "Look", 4, {"RUp", "RLeft", "RDown", "RRight"}, {"up", "left", "down", "right"}, false},
            {"JUMP", "Jump", 1, {"Circle"}, {""}, true},
            {"ATTACK", "Attack", 1, {"Cross"}, {""}, true},
            {"INTERACT", "Interact", 1, {"Square"}, {""}, true},
            {"SHIELD", "Shield", 1, {"R1"}, {""}, true},
            {"TEAM COMBO", "Team combo", 1, {"L1"}, {""}, true},
            {"SWITCH WEAPON", "Switch weapon", 2, {"L2", "R2"}, {"previous", "next"}, true},
            {"SWITCH HERO", "Switch hero", 4, {"Up", "Right", "Down", "Left"}, {"Timmy", "SpongeBob", "Jimmy", "Danny"}, false},
            {"PAUSE", "Pause", 1, {"Start"}, {""}, true},
        };

        std::unique_ptr<Look> makeLook()
        {
            return std::make_unique<UniteLook>();
        }
    }

    const launcher::Game &launcherGame()
    {
        static const launcher::Game game{kUniteDisc, "Nicktoons Unite! (USA)", kPlaySettings, kControlsSettings, kActions, true, &makeLook, kExtrasHelp};
        return game;
    }
}
