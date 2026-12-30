// ReUnite, GPL-3.0. Shapes drawn on the CPU for a look whose game draws its menus as vector figures (launcher_look.h):
// outlines in design px filled with antialiasing into a picture over a rectangle of the render target, made into a
// texture once per size (TextureCache), and the game-style keycaps drawn that way. The geometry helpers build outlines
// as the looks' mockups' Pillow drawing does (rounded rectangles, lines with flat ends, arcs).
#pragma once

#include "launcher/launcher_draw.h"

#include "raylib.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace reunite::launcher::ui
{
    inline constexpr double kPi = 3.14159265358979323846;

    struct Pt
    {
        double x = 0.0, y = 0.0;
    };

    using Contour = std::vector<Pt>;
    using Shape = std::vector<Contour>;

    // ---- Outlines (design px unless said) ----

    Pt rotated(Pt p, double degreesClockwise, Pt about);
    // Points along an ellipse's arc from a0 to a1 (radians, clockwise on screen from 3 o'clock), `n` steps.
    void arc(Contour &out, double cx, double cy, double rx, double ry, double a0, double a1, int n);
    // Segments for a curve of radius r design px drawn at k target px per design px: about 2 target px each.
    int segments(double r, double k, double turn = 2.0 * kPi);
    Contour ellipse(double cx, double cy, double rx, double ry, double k);
    Contour disc(double cx, double cy, double r, double k);
    // Pillow's rounded_rectangle (x0, y0) to (x1, y1), corners of radius r.
    Contour roundedRect(double x0, double y0, double x1, double y1, double r, double k);
    // A straight line `width` thick (Pillow's line: flat ends).
    Contour line(Pt a, Pt b, double width);
    double signedArea(const Contour &c);
    // `subject` cut to the convex polygon `clip` (Sutherland-Hodgman).
    Contour clipped(const Contour &subject, Contour clip);
    // A convex quad (clockwise on screen) with each edge moved d inwards.
    std::array<Pt, 4> inset(const std::array<Pt, 4> &quad, double d);
    // A convex quad (clockwise on screen) grown by r with round corners.
    Contour roundedQuad(const std::array<Pt, 4> &quad, double r, double k);

    // How overlapping contours fill: non-zero winding (they add up) or even-odd (Pillow's polygon fill: a contour
    // crossing itself leaves its doubly covered parts empty).
    enum class FillRule
    {
        NonZero,
        EvenOdd
    };

    // ---- The CPU canvas ----

    // A picture drawn on the CPU over a rectangle of the render target (premultiplied RGBA8): shapes in design px
    // (target = origin + design * k), filled with antialiasing (16 sub-rows a pixel, the exact coverage along each).
    class Canvas
    {
    public:
        Canvas(double k, double ox, double oy, int x, int y, int w, int h)
            : m_k(k), m_ox(ox), m_oy(oy), m_x(x), m_y(y), m_w(std::max(1, w)), m_h(std::max(1, h)),
              m_px(static_cast<size_t>(m_w) * m_h * 4u, 0u)
        {
        }

        // Over a rectangle of design px on the view's target.
        static Canvas of(const View &v, double x0, double y0, double x1, double y1)
        {
            const int px0 = static_cast<int>(std::floor(v.X(x0))), py0 = static_cast<int>(std::floor(v.Y(y0)));
            const int px1 = static_cast<int>(std::ceil(v.X(x1))), py1 = static_cast<int>(std::ceil(v.Y(y1)));
            return Canvas(v.k, v.ox, v.oy, px0, py0, px1 - px0, py1 - py0);
        }

        [[nodiscard]] int x() const { return m_x; }
        [[nodiscard]] int y() const { return m_y; }
        [[nodiscard]] int width() const { return m_w; }
        [[nodiscard]] int height() const { return m_h; }
        [[nodiscard]] double k() const { return m_k; }
        [[nodiscard]] double ox() const { return m_ox; }
        [[nodiscard]] double oy() const { return m_oy; }
        [[nodiscard]] std::vector<uint8_t> &pixels() { return m_px; }
        [[nodiscard]] const std::vector<uint8_t> &pixels() const { return m_px; }

        // `paint(x, y)` gives the straight colour at a pixel's centre (design px); `replace` paints over what is there
        // (Pillow's ImageDraw on a layer) instead of compositing; `opacity` multiplies the coverage.
        template <typename Paint>
        void fill(const Shape &shape, Paint &&paint, bool replace = false, FillRule rule = FillRule::NonZero,
                  float opacity = 1.0f)
        {
            constexpr int kSub = 16;
            struct Edge
            {
                double x0, y0, x1, y1;
                int dir;
            };
            std::vector<Edge> edges;
            double top = 1e30, bottom = -1e30, left = 1e30, right = -1e30;
            for (const Contour &c : shape)
            {
                if (c.size() < 3u)
                    continue;
                const int sense = signedArea(c) < 0.0 ? -1 : 1;
                for (size_t i = 0; i < c.size(); ++i)
                {
                    const Pt a = local(c[i]), b = local(c[(i + 1) % c.size()]);
                    top = std::min(top, a.y);
                    bottom = std::max(bottom, a.y);
                    left = std::min(left, a.x);
                    right = std::max(right, a.x);
                    if (a.y != b.y)
                        edges.push_back({a.x, a.y, b.x, b.y, (b.y > a.y ? 1 : -1) * sense});
                }
            }
            if (edges.empty())
                return;
            const int r0 = std::max(0, static_cast<int>(std::floor(top))), r1 = std::min(m_h, static_cast<int>(std::ceil(bottom)));
            const int c0 = std::max(0, static_cast<int>(std::floor(left))), c1 = std::min(m_w, static_cast<int>(std::ceil(right)));
            if (r0 >= r1 || c0 >= c1)
                return;
            std::vector<float> cover(static_cast<size_t>(c1 - c0) + 1u), diff(cover.size());
            std::vector<std::pair<double, int>> xs;
            constexpr float kWeight = 1.0f / kSub;
            for (int row = r0; row < r1; ++row)
            {
                std::fill(cover.begin(), cover.end(), 0.0f);
                std::fill(diff.begin(), diff.end(), 0.0f);
                for (int s = 0; s < kSub; ++s)
                {
                    const double sy = row + (s + 0.5) / kSub;
                    xs.clear();
                    for (const Edge &e : edges)
                        if ((e.y0 <= sy && sy < e.y1) || (e.y1 <= sy && sy < e.y0))
                            xs.emplace_back(e.x0 + (sy - e.y0) * (e.x1 - e.x0) / (e.y1 - e.y0), e.dir);
                    std::sort(xs.begin(), xs.end());
                    if (rule == FillRule::EvenOdd)
                    {
                        for (size_t i = 0; i + 1u < xs.size(); i += 2u)
                            span(cover, diff, xs[i].first, xs[i + 1u].first, c0, c1, kWeight);
                        continue;
                    }
                    int wind = 0;
                    double start = 0.0;
                    for (const auto &[x, dir] : xs)
                    {
                        const int before = wind;
                        wind += dir;
                        if (before == 0 && wind != 0)
                            start = x;
                        else if (before != 0 && wind == 0)
                            span(cover, diff, start, x, c0, c1, kWeight);
                    }
                }
                float run = 0.0f;
                for (int x = c0; x < c1; ++x)
                {
                    run += diff[static_cast<size_t>(x - c0)];
                    float c = std::min(1.0f, cover[static_cast<size_t>(x - c0)] + run);
                    if (c <= 0.0f)
                        continue;
                    if (opacity != 1.0f)
                        c *= opacity;
                    const Color colour = paint((x + 0.5 + m_x - m_ox) / m_k, (row + 0.5 + m_y - m_oy) / m_k);
                    blend(x, row, colour, c, replace);
                }
            }
        }

        void fill(const Shape &shape, Color colour, bool replace = false, FillRule rule = FillRule::NonZero,
                  float opacity = 1.0f)
        {
            fill(shape, [colour](double, double) { return colour; }, replace, rule, opacity);
        }

        // Another canvas composited over this one where they overlap.
        void over(const Canvas &top);
        // Premultiplied pixels (0..255 floats, w x h) composited with their top-left at the target's (px, py).
        void image(const std::vector<float> &rgba, int w, int h, int px, int py);
        [[nodiscard]] Texture2D texture() const;

    private:
        double m_k, m_ox, m_oy;
        int m_x, m_y, m_w, m_h;
        std::vector<uint8_t> m_px;

        [[nodiscard]] Pt local(Pt p) const { return {m_ox + p.x * m_k - m_x, m_oy + p.y * m_k - m_y}; }

        static uint8_t u8(float v) { return static_cast<uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f)); }

        // A span [xa, xb) of one sub-row: the partial pixels at its ends directly, the whole ones as a difference.
        static void span(std::vector<float> &cover, std::vector<float> &diff, double xa, double xb, int c0, int c1, float w)
        {
            xa = std::clamp(xa, static_cast<double>(c0), static_cast<double>(c1));
            xb = std::clamp(xb, static_cast<double>(c0), static_cast<double>(c1));
            if (xb <= xa)
                return;
            const int ia = static_cast<int>(xa), ib = static_cast<int>(xb);
            if (ia == ib)
            {
                cover[static_cast<size_t>(ia - c0)] += static_cast<float>(xb - xa) * w;
                return;
            }
            cover[static_cast<size_t>(ia - c0)] += static_cast<float>(ia + 1 - xa) * w;
            diff[static_cast<size_t>(ia + 1 - c0)] += w;
            diff[static_cast<size_t>(ib - c0)] -= w;
            if (ib < c1)
                cover[static_cast<size_t>(ib - c0)] += static_cast<float>(xb - ib) * w;
        }

        void blend(int x, int y, Color c, float cover, bool replace)
        {
            uint8_t *p = &m_px[(static_cast<size_t>(y) * m_w + x) * 4u];
            const float a = c.a / 255.0f;
            const float src[4] = {c.r * a, c.g * a, c.b * a, static_cast<float>(c.a)};
            if (replace)
            {
                for (int i = 0; i < 4; ++i)
                    p[i] = u8(p[i] + (src[i] - p[i]) * cover);
                return;
            }
            const float keep = 1.0f - a * cover;
            for (int i = 0; i < 4; ++i)
                p[i] = u8(src[i] * cover + p[i] * keep);
        }
    };

    // A texture made from a canvas and where it goes (target px).
    struct Placed
    {
        Texture2D texture{};
        int x = 0, y = 0;
    };

    void drawPlaced(const Placed &p);

    struct Pixels
    {
        std::vector<float> rgba; // premultiplied, 0..255
        int w = 0, h = 0;
    };

    // Textures made from canvases, by what they show and where, for one view's size: a new size (or more than 160 of
    // them) starts it again.
    class TextureCache
    {
    public:
        TextureCache() = default;
        TextureCache(const TextureCache &) = delete;
        TextureCache &operator=(const TextureCache &) = delete;
        ~TextureCache() { clear(); }

        template <typename Make>
        const Placed &get(const View &v, const std::string &key, Make &&make)
        {
            if (m_for[0] != v.width || m_for[1] != v.height || m_cache.size() > 160u)
            {
                clear();
                m_for = {v.width, v.height};
            }
            if (const auto found = m_cache.find(key); found != m_cache.end())
                return found->second;
            Canvas canvas = make();
            return m_cache.emplace(key, Placed{canvas.texture(), canvas.x(), canvas.y()}).first->second;
        }

        void clear();

    private:
        std::map<std::string, Placed> m_cache;
        std::array<int, 2> m_for{0, 0};
    };

    // ---- Keys in the games' own key style (the button symbols' keyboard keycaps) ----

    struct KeyStyle
    {
        double height = 54.0; // design px
        Color edge{26, 25, 25, 255};
        Color fill{50, 50, 53, 255};
        Color label{222, 224, 230, 255};
    };

    // A key: a charcoal key with a soft dark outline and a light label; Return as its arrow, the arrow keys ("<", ">",
    // "^", "v") as triangles, Space, Backspace and the mouse buttons as icons, the rest in capitals (Segoe UI Black).
    // Its width in design px, its top-left at (x, y); draw = false measures only.
    double gameKeycap(Painter &paint, TextureCache &cache, const KeyStyle &style, double x, double y, std::string_view label,
                      bool draw = true);
}
