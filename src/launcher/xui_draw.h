// ReUnite, GPL-3.0. A later game's XUI scenes (launcher/xui.h) drawn on the CPU
// (launcher/canvas.h) as its menus show them, for a look made of the game's own menu pieces: each element through its
// position, then its scale and rotation about its pivot, opacity and Show inherited; the timelines taken at a frame
// (their "Stop" frame, else their last key; linear between keys); figures (their cubic Bezier outlines, filled solid
// or with a linear or radial gradient, even-odd as the looks' mockups fill them; strokes are not drawn: the games show
// none), images (the scene's own textures, resized bicubic over the box their corners map to). Texts are the look's,
// drawn by the painter with the game's own layout (layoutText()); a control's skin visual is drawn by the look.
#pragma once

#include "launcher/canvas.h"
#include "launcher/disc_art.h"
#include "launcher/xui.h"

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace reunite::launcher::ui
{
    // A 2D affine map: (x, y) -> (a x + b y + c, d x + e y + f).
    struct Affine
    {
        double a = 1.0, b = 0.0, c = 0.0, d = 0.0, e = 1.0, f = 0.0;
    };

    Affine operator*(const Affine &m, const Affine &n);
    Pt apply(const Affine &m, double x, double y);

    // The values timelines give elements, overriding their own.
    using Overrides = std::map<const xui::Element *, xui::Properties>;

    // Every timeline of root's subtree (root included) evaluated: an owner whose Id is `ownerId` at `frame`, every other
    // owner at its "Stop" named frame, else its last key. Compound and indexed properties (a fill's colour) are left
    // as they are.
    Overrides timelinesAt(const xui::Element &root, std::string_view ownerId = {}, std::optional<double> frame = {});

    // A rectangle of design px (empty until something is added).
    struct Bounds
    {
        double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;

        [[nodiscard]] bool empty() const { return x0 > x1 || y0 > y1; }
        void add(Pt p)
        {
            x0 = std::min(x0, p.x);
            y0 = std::min(y0, p.y);
            x1 = std::max(x1, p.x);
            y1 = std::max(y1, p.y);
        }
    };

    // What XuiPainter::draw / box would cover: its figures' outlines and its images' boxes.
    Bounds xuiBounds(const SceneArt &art, const xui::Element &e, const Affine &m, const Overrides &over);
    Bounds xuiBoxBounds(const SceneArt &art, const xui::Element &e, double x0, double y0, double x1, double y1,
                        const Overrides &over);

    class XuiPainter
    {
    public:
        // Draws onto `canvas` (design px), with the images of `art`'s scene.
        XuiPainter(Canvas &canvas, const SceneArt &art) : m_canvas(canvas), m_art(art) {}

        // `e` and its subtree through `m` (its parent's units to design px), times `opacity`.
        void draw(const xui::Element &e, const Affine &m, double opacity, const Overrides &over);
        // `e`'s children with its box (0, 0)-(Width, Height) mapped onto the design-px rectangle (x0, y0)-(x1, y1), its own
        // place and scale left out.
        void box(const xui::Element &e, double x0, double y0, double x1, double y1, const Overrides &over);

    private:
        Canvas &m_canvas;
        const SceneArt &m_art;
        std::map<std::string, Pixels> m_pixels; // the scene's textures premultiplied, by image path

        void figure(const xui::Element &e, const xui::Properties *over, const Affine &m, double opacity);
        void image(const xui::Element &e, const xui::Properties *over, const Affine &m, double opacity);
    };

    // ---- The game's text layout (XUI texts: its line measuring and drawing) ----

    // UTF-8 to code points (a bad byte as U+FFFD).
    std::u32string utf32(std::string_view utf8Text);

    // A character's advance: its glyph's before + width + after (0 without a glyph) + the font's spacing.
    double xuiAdvance(const launcher::Font &font, char32_t code);
    // The line height: the first character with a glyph, its height + the font's vertical spacing + `adjust` (an XUI
    // text's LineSpacingAdjust); with none, the font's base + spacing + adjust.
    double xuiLineHeight(const launcher::Font &font, std::string_view utf8, int adjust = 0);
    double xuiTextWidth(const launcher::Font &font, std::string_view utf8);

    struct TextLine
    {
        std::string text; // UTF-8
        double width = 0.0; // measured as the game measures it (font px)
    };

    // The lines a text box `width` font px wide shows, as the game cuts them: '\r' skipped, '\n' ends a line; without
    // wrapping a line stops before the character that passes the width and the rest up to the next '\n' is dropped;
    // with wrapping a line may end before a space (the next character a C isspace one): past the width it ends at the
    // last such place (its width up to there, the spaces after it skipped) or, with none, before the character that
    // passed it (its width then 0, as the game measures it). `lineHeight` receives xuiLineHeight().
    std::vector<TextLine> layoutText(const launcher::Font &font, std::string_view utf8, double width, bool wrap, int adjust,
                                     double &lineHeight);
}
