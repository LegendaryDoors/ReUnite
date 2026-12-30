// ReUnite, GPL-3.0. The launcher's drawing: tools/launcher/mockup.py (the design, as
// code) ported to raylib, piece by piece and with the same numbers, so the launcher looks like the
// mockups it draws.
//
// What every look (launcher_look.h) draws with: the view (design px), the game's fonts from its disc (those of
// Rekord_16, CCThatsAllFolks_18 and CCThatsAllFolks_28 it has), ReUnite's keycaps and pills, Segoe UI and shapes. And
// ReUnite's own look's pieces (the purple clouds, the splash, the brass frame, the glow and zap of a selection, the
// game's hint box, the prompts), drawn from Nicktoons Unite!'s art (launcher/reunite_art.h): the front door's page and
// Nicktoons Unite!'s launcher pages. A disc whose art lacks them loads the fonts alone (hasPieces() false); the pieces
// then draw nothing.
//
// Coordinates are the mockups' pixels: a 1920x1080 picture ("design px"). View scales them to the render target by
// k = min(width / 1920, height / 1080) and centres that picture, so nothing is cut off or stretched at any size; what
// fills the whole target (the clouds, the dimming, the first-run page's purple) is drawn over all of it. Every texture
// is premultiplied and drawn with premultiplied blending (mockup.py resizes in Pillow, which premultiplies RGBA), and
// the positions and sizes are worked out in double precision and rounded as Python and Pillow do, in the target's
// pixels (round() halves to even, int() truncates): at 1920x1080 the pieces land on the mockups' pixels, ties included.
//
// raylib defines global Image and Font types, as does launcher/disc_art.h in reunite::launcher: here ::Image / ::Font
// are raylib's, launcher::Image / launcher::Font the disc's.
#pragma once

#include "launcher/disc_art.h"

#include "raylib.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace reunite::launcher::ui
{
    // mockup.py's constants: px per GUI unit of the game's 640x448 screen at 1080p (S), the menu items' text scale (TS),
    // the title tabs' width (GUI units), the Controls table's columns (px from the action's label) and a row's centre
    // line below its top.
    inline constexpr double kS = 2.4;
    inline constexpr double kTS = 1.9;
    inline constexpr double kTabW = 230.0;
    inline constexpr double kKeysX = 310.0;
    inline constexpr double kPadX = 590.0;
    inline constexpr double kRowMid = 8.0 * kS;
    inline constexpr double kDesignW = 1920.0;
    inline constexpr double kDesignH = 1080.0;

    // mockup.py's colours.
    inline constexpr Color kGreen{120, 235, 70, 255};
    inline constexpr Color kWhite{255, 255, 255, 255};
    inline constexpr Color kGrey{150, 170, 160, 255};

    enum class Anchor
    {
        Left,
        Centre,
        Right
    };

    // The game fonts' three slots, named for ReUnite's own look's fonts (kGameFontNames); another game's look loads its
    // own fonts into them (Painter::loadArt).
    enum class GameFont
    {
        Rekord16, // slot 0
        Folks18,  // slot 1 (text() takes kTS as its scale unless told)
        Folks28   // slot 2
    };
    inline constexpr std::array<std::string_view, 3> kGameFontNames{"Rekord_16", "CCThatsAllFolks_18", "CCThatsAllFolks_28"};

    enum class Sprite
    {
        Corner, // metalcorner: one elbow of the brass frame
        Bar,    // metalbar: a side of it, stretched
        Knob,   // MenuKnob
        Glow,   // GreenGlow
        Zap     // zap1
    };

    // Segoe UI (Windows' own, read from %WINDIR%\Fonts at run time, never shipped) for the first-run page, the keycaps
    // and the pills; raylib's default font when it is missing.
    enum class UiFont
    {
        Regular,  // segoeui.ttf
        Semibold, // seguisb.ttf
        Black     // seguibl.ttf
    };

    // The design picture's place in the target.
    struct View
    {
        double k = 1.0;  // target px per design px
        double ox = 0.0; // the design picture's top-left in the target
        double oy = 0.0;
        int width = 0; // the target
        int height = 0;

        double X(double x) const { return ox + x * k; }
        double Y(double y) const { return oy + y * k; }
        Vector2 toDesign(Vector2 target) const
        {
            return {static_cast<float>((target.x - ox) / k), static_cast<float>((target.y - oy) / k)};
        }
        double right() const { return (width - ox) / k; }   // the target's right edge in design px
        double bottom() const { return (height - oy) / k; } // its bottom edge
        bool fills() const { return ox == 0.0 && oy == 0.0; }
    };

    struct InkBox
    {
        double left = 0.0, top = 0.0, right = 0.0, bottom = 0.0;
    };

    // A rectangle in raylib's floats from design-px doubles (hit areas).
    inline Rectangle area(double x, double y, double w, double h)
    {
        return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h)};
    }

    struct PromptItem
    {
        std::string label;             // "CHANGE"
        std::vector<std::string> keys; // "<", ">"
    };

    // Where prompts() put an item and its keys (design px), for the mouse.
    struct PromptPlace
    {
        Rectangle item{};
        std::vector<Rectangle> keys;
    };

    class Painter
    {
    public:
        Painter();
        ~Painter();
        Painter(const Painter &) = delete;
        Painter &operator=(const Painter &) = delete;

        // The shader and Segoe UI: once the window is open. False when the shader does not build (the clouds then use
        // plain bilinear scaling).
        bool init();
        // Textures of the disc's art: the fonts it has of `fonts` (GameFont's slots, by their FONTS.TRB names) and,
        // when it has them all, ReUnite's pieces (sections, the keyed splash, the cloud model, the hint box's layout).
        // False when it has none of the fonts.
        bool loadArt(const DiscArt &art, const std::array<std::string_view, 3> &fonts = kGameFontNames);
        [[nodiscard]] bool hasArt() const;
        [[nodiscard]] bool hasPieces() const; // ReUnite's pieces are loaded
        [[nodiscard]] bool hasFont(GameFont font) const;
        [[nodiscard]] bool hasGlyph(GameFont font, char32_t code) const;
        // Every texture, font and shader (before the runtime takes the window over).
        void unload();

        // A frame for a width x height target at time t (s; the mockups are t = 3): the view, the clouds' animation.
        void beginFrame(int width, int height, double t);
        [[nodiscard]] const View &view() const { return m_view; }

        // ---- Backgrounds (the whole target) ----
        void clouds();             // the front end's purple (mockup.py clouds())
        void splash();             // the heroes and the logo keyed out of the splash picture, at design (0, 0)
        void dim(double amount);   // mockup.py background(dim): dark purple over everything drawn so far
        void firstRunBackground(); // the first-run page's own purple (no game art)

        // ---- The game's fonts (mockup.py text()) ----
        // scale 0 = the design's (TS for CCThatsAllFolks_18, S otherwise); small: the scale factor of lower-case
        // letters (the font's capitals, smaller: small capitals). Returns the width in design px.
        double text(GameFont font, std::string_view utf8, double x, double y, Color colour, double scale = 0.0,
                    Anchor anchor = Anchor::Left, double small = 0.0);
        [[nodiscard]] double textWidth(GameFont font, std::string_view utf8, double scale = 0.0) const;
        // A line's advance in GUI units (the font's base line plus its line gap): times the scale for design px.
        [[nodiscard]] double lineHeight(GameFont font) const;
        // The box round the text's visible texels (alpha above 64 of 255) from the (x, y) text() is given (left-aligned),
        // in design px at `scale` (0 = the design's): a row's centre line is the middle of its capitals'.
        [[nodiscard]] InkBox ink(GameFont font, std::string_view utf8, double scale = 0.0) const;
        // text() into a picture of its own composited with its top-left at (left, top) (whole design px), as mockup.py
        // draws placeholder(): (x, y) inside that picture, the glyphs' places rounded there (Python's round() halves to
        // even, so a picture at an odd place does not round as the whole page would).
        double textInPicture(double left, double top, GameFont font, std::string_view utf8, double x, double y, Color colour,
                             double scale = 0.0, Anchor anchor = Anchor::Left);
        // A symbol of Rekord_16 with its visible pixels centred on (cx, cy) (mockup.py glyph_centred()); its width.
        double glyphCentred(char32_t code, double cx, double cy, double scale = 2.0, bool draw = true);

        // ---- The menus' pieces ----
        // A sprite centred at (cx, cy): its width stretched to `length` GUI units (< 0: the image's own), rotated by
        // `angle` (radians, clockwise on screen), `scale` design px per texel (mockup.py sprite()).
        void sprite(Sprite sprite, double cx, double cy, double length, double angle, double scale, Color tint = kWhite,
                    double alpha = 1.0);
        void frame(double x0, double y0, double x1, double y1);
        void window(std::string_view title, double x0, double y0, double x1, double y1, double small = 0.0, double tab = kTabW);
        void rowGlow(double xa, double xb, double y);                     // a selected setting's glow and knobs
        // The green glow resized to w x h design px (Pillow's BILINEAR) with its top-left at (x, y), times alpha: what
        // row_glow() and the front door's lit game (mockup.py picker_page()) composite.
        void glow(double x, double y, double w, double h, double alpha);
        void selectedAction(double cx, double y, std::string_view label); // a selected action: the zap and knobs
        // The game's hint box with `message`, centred at cx, below `top` (the frame's top edge). Returns its bottom
        // (with the margin under it); draw = false measures only.
        double hintBox(double cx, double top, std::string_view message, double wrap = 560.0, double hs = 1.6, bool draw = true);
        // Key hints under a window: "LABEL [key]" pairs centred on cx (mockup.py prompts()).
        std::vector<PromptPlace> prompts(const std::vector<PromptItem> &items, double y, double cx, bool draw = true);
        // ReUnite's keycap and pill at (x, y) (top-left); their width in design px.
        double keycap(double x, double y, std::string_view label, bool draw = true);
        double padcap(double x, double y, std::string_view label, bool draw = true);

        // ---- Segoe UI (the first-run page) ----
        // `em` the font size in design px as Pillow's (the em square); (x, y) the text's top (Pillow's "la" anchor), or
        // its vertical middle with middle = true ("lm", "mm"). Returns the width in design px.
        double uiText(UiFont font, double em, std::string_view utf8, double x, double y, Color colour,
                      Anchor anchor = Anchor::Left, bool middle = false);
        [[nodiscard]] double uiTextWidth(UiFont font, double em, std::string_view utf8);

        // ---- Shapes in design px (Pillow's inclusive rectangles) ----
        void roundedRect(double x0, double y0, double x1, double y1, double radius, Color fill, Color outline = {0, 0, 0, 0},
                         double outlineWidth = 0.0);
        void disc(double cx, double cy, double radius, Color fill, Color outline, double outlineWidth);
        void bar(double x0, double y0, double x1, double y1, Color colour); // a filled rectangle
        // mockup.py progress_bar(): a dark track with a light rim from x0 to x1, its top at y, filled to `fraction` with
        // the rows' green (lighter at the top). Returns its height in design px.
        double progressBar(double x0, double x1, double y, double fraction);

    private:
        struct Art;
        struct UiFace;
        struct Cap;
        std::unique_ptr<Art> m_art;
        std::array<std::unique_ptr<UiFace>, 3> m_ui;
        std::map<std::string, Cap> m_caps;
        Shader m_bicubic{};
        int m_rectSizeLoc = -1;
        int m_radiusLoc = -1;
        bool m_shaderOk = false;
        View m_view;
        double m_t = 3.0;
        double m_lastK = 0.0;

        // Clouds: the purple over the target's grid and the green the windows hold (computed once per frame).
        Texture2D m_purple{};
        int m_purpleW = 0, m_purpleH = 0;
        double m_purpleX = 0.0, m_purpleY = 0.0, m_cellX = 0.0, m_cellY = 0.0;
        Texture2D m_green{};
        double m_cloudsAt = -1.0;
        int m_cloudsFor[2] = {0, 0};

        void updateClouds();
        void releaseArt();
        void drawBicubic(const Texture2D &texture, Rectangle target, float radius);
        const Cap &cap(std::string_view label, bool pill);
        ::Font &uiFace(UiFont font, double em, float &size);
        const Texture2D &sizedSprite(Sprite sprite, int width, int height, int quarters = 0);
        double drawText(GameFont font, std::string_view utf8, double x, double y, Color colour, double scale, Anchor anchor,
                        double small, const double *picture);
        void drawSprite(Sprite sprite, double cx, double cy, double w, double h, double angle, Color tint);
    };

    // Python's round(): halves to even.
    double pyRound(double value);

    // Pillow's Image.resize of premultiplied RGBA (0..255 floats, rows top to bottom), as mockup.py resizes pictures
    // on the CPU: each axis on its own, the rows first.
    enum class Resample
    {
        Bilinear,
        Lanczos,
        Bicubic
    };
    std::vector<float> resize(const std::vector<float> &rgba, int width, int height, int outWidth, int outHeight,
                              Resample filter);
    // A texture of premultiplied RGBA (0..255 floats, colour clamped to alpha), filtered and wrapped as the Painter's
    // own (bilinear, clamped): draw it with premultiplied blending. Unload it with UnloadTexture.
    Texture2D premultipliedTexture(const std::vector<float> &rgba, int width, int height);
    // A disc image's pixels premultiplied (0..255 floats), what resize() and premultipliedTexture() take.
    std::vector<float> premultipliedPixels(const launcher::Image &image);
    // A straight colour times alpha, for premultiplied blending (a tint of the game's white art).
    Color premultipliedColour(Color colour, double alpha = 1.0);
}
