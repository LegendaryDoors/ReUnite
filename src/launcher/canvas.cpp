// ReUnite, GPL-3.0. See canvas.h.
#include "launcher/canvas.h"

#include <cstdio>

namespace reunite::launcher::ui
{
    Pt rotated(Pt p, double degreesClockwise, Pt about)
    {
        const double a = degreesClockwise * kPi / 180.0, c = std::cos(a), s = std::sin(a);
        const double dx = p.x - about.x, dy = p.y - about.y;
        return {about.x + dx * c - dy * s, about.y + dx * s + dy * c};
    }

    void arc(Contour &out, double cx, double cy, double rx, double ry, double a0, double a1, int n)
    {
        for (int i = 0; i <= n; ++i)
        {
            const double a = a0 + (a1 - a0) * i / n;
            out.push_back({cx + rx * std::cos(a), cy + ry * std::sin(a)});
        }
    }

    int segments(double r, double k, double turn)
    {
        return std::clamp(static_cast<int>(std::ceil(turn * r * k / 2.0)), 4, 512);
    }

    Contour ellipse(double cx, double cy, double rx, double ry, double k)
    {
        Contour c;
        const int n = segments(std::max(rx, ry), k);
        arc(c, cx, cy, rx, ry, 0.0, 2.0 * kPi * (n - 1) / n, n - 1);
        return c;
    }

    Contour disc(double cx, double cy, double r, double k)
    {
        return ellipse(cx, cy, r, r, k);
    }

    Contour roundedRect(double x0, double y0, double x1, double y1, double r, double k)
    {
        r = std::max(0.0, std::min({r, (x1 - x0) / 2.0, (y1 - y0) / 2.0}));
        Contour c;
        const int n = segments(r, k, kPi / 2.0);
        arc(c, x1 - r, y0 + r, r, r, -kPi / 2.0, 0.0, n);
        arc(c, x1 - r, y1 - r, r, r, 0.0, kPi / 2.0, n);
        arc(c, x0 + r, y1 - r, r, r, kPi / 2.0, kPi, n);
        arc(c, x0 + r, y0 + r, r, r, kPi, 1.5 * kPi, n);
        return c;
    }

    Contour line(Pt a, Pt b, double width)
    {
        const double dx = b.x - a.x, dy = b.y - a.y, n = std::hypot(dx, dy);
        if (n <= 0.0)
            return {};
        const double nx = -dy / n * width / 2.0, ny = dx / n * width / 2.0;
        return {{a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}};
    }

    double signedArea(const Contour &c)
    {
        double area = 0.0;
        for (size_t i = 0; i < c.size(); ++i)
        {
            const Pt &a = c[i], &b = c[(i + 1) % c.size()];
            area += a.x * b.y - b.x * a.y;
        }
        return area / 2.0;
    }

    Contour clipped(const Contour &subject, Contour clip)
    {
        if (signedArea(clip) < 0.0)
            std::reverse(clip.begin(), clip.end());
        Contour out = subject;
        for (size_t i = 0; i < clip.size() && !out.empty(); ++i)
        {
            const Pt a = clip[i], b = clip[(i + 1) % clip.size()];
            const auto inside = [&](Pt p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x) >= 0.0; };
            const auto cross = [&](Pt p, Pt q)
            {
                const double ex = q.x - p.x, ey = q.y - p.y, fx = b.x - a.x, fy = b.y - a.y;
                const double t = ((a.x - p.x) * fy - (a.y - p.y) * fx) / (ex * fy - ey * fx);
                return Pt{p.x + ex * t, p.y + ey * t};
            };
            Contour in = std::move(out);
            out.clear();
            for (size_t j = 0; j < in.size(); ++j)
            {
                const Pt p = in[j], q = in[(j + 1) % in.size()];
                const bool pin = inside(p), qin = inside(q);
                if (pin)
                    out.push_back(p);
                if (pin != qin)
                    out.push_back(cross(p, q));
            }
        }
        return out;
    }

    std::array<Pt, 4> inset(const std::array<Pt, 4> &quad, double d)
    {
        std::array<std::pair<Pt, Pt>, 4> lines;
        for (size_t i = 0; i < 4u; ++i)
        {
            const Pt a = quad[i], b = quad[(i + 1) % 4u];
            const double ex = b.x - a.x, ey = b.y - a.y, n = std::hypot(ex, ey);
            const double nx = -ey / n, ny = ex / n; // the inward normal of a clockwise quad (y down)
            lines[i] = {{a.x + nx * d, a.y + ny * d}, {ex, ey}};
        }
        std::array<Pt, 4> corners;
        for (size_t i = 0; i < 4u; ++i)
        {
            const auto &[p, r] = lines[(i + 3u) % 4u];
            const auto &[q, s] = lines[i];
            const double cross = r.x * s.y - r.y * s.x;
            const double t = ((q.x - p.x) * s.y - (q.y - p.y) * s.x) / cross;
            corners[i] = {p.x + r.x * t, p.y + r.y * t};
        }
        return corners;
    }

    Contour roundedQuad(const std::array<Pt, 4> &quad, double r, double k)
    {
        Contour c;
        for (size_t i = 0; i < 4u; ++i)
        {
            const Pt prev = quad[(i + 3u) % 4u], here = quad[i], next = quad[(i + 1u) % 4u];
            // The outward normals of the edges before and after (clockwise on screen: (ey, -ex)).
            const double a0 = std::atan2(-(here.x - prev.x), here.y - prev.y);
            double a1 = std::atan2(-(next.x - here.x), next.y - here.y);
            while (a1 < a0)
                a1 += 2.0 * kPi;
            arc(c, here.x, here.y, r, r, a0, a1, segments(r, k, a1 - a0));
        }
        return c;
    }

    void Canvas::over(const Canvas &top)
    {
        for (int y = std::max(0, top.m_y - m_y); y < std::min(m_h, top.m_y + top.m_h - m_y); ++y)
            for (int x = std::max(0, top.m_x - m_x); x < std::min(m_w, top.m_x + top.m_w - m_x); ++x)
            {
                const uint8_t *s = &top.m_px[(static_cast<size_t>(y + m_y - top.m_y) * top.m_w + (x + m_x - top.m_x)) * 4u];
                if (s[3] == 0u)
                    continue;
                uint8_t *d = &m_px[(static_cast<size_t>(y) * m_w + x) * 4u];
                const float keep = 1.0f - s[3] / 255.0f;
                for (int i = 0; i < 4; ++i)
                    d[i] = u8(s[i] + d[i] * keep);
            }
    }

    void Canvas::image(const std::vector<float> &rgba, int w, int h, int px, int py)
    {
        for (int y = std::max(0, py - m_y); y < std::min(m_h, py + h - m_y); ++y)
            for (int x = std::max(0, px - m_x); x < std::min(m_w, px + w - m_x); ++x)
            {
                const float *s = &rgba[(static_cast<size_t>(y + m_y - py) * w + (x + m_x - px)) * 4u];
                uint8_t *d = &m_px[(static_cast<size_t>(y) * m_w + x) * 4u];
                const float keep = 1.0f - s[3] / 255.0f;
                for (int i = 0; i < 4; ++i)
                    d[i] = u8(s[i] + d[i] * keep);
            }
    }

    Texture2D Canvas::texture() const
    {
        ::Image image{const_cast<uint8_t *>(m_px.data()), m_w, m_h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        Texture2D texture = LoadTextureFromImage(image);
        SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
        SetTextureWrap(texture, TEXTURE_WRAP_CLAMP);
        return texture;
    }

    void drawPlaced(const Placed &p)
    {
        DrawTexture(p.texture, p.x, p.y, WHITE);
    }

    void TextureCache::clear()
    {
        for (auto &[key, placed] : m_cache)
            UnloadTexture(placed.texture);
        m_cache.clear();
    }

    namespace
    {
        std::string upper(std::string_view s)
        {
            std::string out(s);
            for (char &c : out)
                if (c >= 'a' && c <= 'z')
                    c = static_cast<char>(c - 'a' + 'A');
            return out;
        }

        std::string number(double v)
        {
            char text[32];
            std::snprintf(text, sizeof(text), "%.2f", v);
            return text;
        }

        bool isIcon(std::string_view label)
        {
            return label == "Enter" || label == "<" || label == ">" || label == "^" || label == "v" || label == "Space" ||
                   label == "Backspace" || label == "LMB" || label == "RMB";
        }

        void iconOf(Canvas &c, std::string_view label, double cx, double cy, double k, double height, Color colour, Color fill)
        {
            const double u = height / 54.0;
            if (label == "Enter") // the return arrow: down from the top right, then left to the head
                c.fill({{{cx + 10 * u, cy - 14 * u}, {cx + 16 * u, cy - 14 * u}, {cx + 16 * u, cy + 6 * u}, {cx - 4 * u, cy + 6 * u},
                         {cx - 4 * u, cy + 13 * u}, {cx - 17 * u, cy + 3 * u}, {cx - 4 * u, cy - 7 * u}, {cx - 4 * u, cy}, {cx + 10 * u, cy}}},
                       colour);
            else if (label == "<" || label == ">")
            {
                const double s = label == "<" ? -1.0 : 1.0;
                c.fill({{{cx - 8 * s * u, cy - 12 * u}, {cx + 10 * s * u, cy}, {cx - 8 * s * u, cy + 12 * u}}}, colour);
            }
            else if (label == "^" || label == "v")
            {
                const double s = label == "^" ? -1.0 : 1.0;
                c.fill({{{cx - 12 * u, cy - 8 * s * u}, {cx, cy + 10 * s * u}, {cx + 12 * u, cy - 8 * s * u}}}, colour);
            }
            else if (label == "Space") // the space bar's bracket, its joints round
            {
                const Pt a{cx - 15 * u, cy - 5 * u}, b{cx - 15 * u, cy + 7 * u}, d{cx + 15 * u, cy + 7 * u}, e{cx + 15 * u, cy - 5 * u};
                const double width = std::round(5 * u);
                c.fill({line(a, b, width), line(b, d, width), line(d, e, width), disc(b.x, b.y, width / 2.0, k), disc(d.x, d.y, width / 2.0, k)},
                       colour);
            }
            else if (label == "Backspace") // the arrow left
                c.fill({{{cx - 17 * u, cy}, {cx - 4 * u, cy - 11 * u}, {cx - 4 * u, cy - 4 * u}, {cx + 16 * u, cy - 4 * u},
                         {cx + 16 * u, cy + 4 * u}, {cx - 4 * u, cy + 4 * u}, {cx - 4 * u, cy + 11 * u}}},
                       colour);
            else if (label == "LMB" || label == "RMB") // a mouse, the button pressed lit
            {
                const double width = std::round(3 * u);
                c.fill({roundedRect(cx - 11 * u, cy - 17 * u, cx + 11 * u, cy + 17 * u, 11 * u, k)}, colour);
                c.fill({roundedRect(cx - 11 * u + width, cy - 17 * u + width, cx + 11 * u - width, cy + 17 * u - width, 11 * u - width, k)}, fill);
                c.fill({line({cx, cy - 16 * u}, {cx, cy - 3 * u}, width), line({cx - 10 * u, cy - 3 * u}, {cx + 10 * u, cy - 3 * u}, width)}, colour);
                // The lit quarter: the left button's upper left, the right's upper right.
                Contour lit{{cx, cy - 3 * u}};
                const double a0 = label == "LMB" ? kPi : 1.5 * kPi;
                arc(lit, cx, cy - 3 * u, 11 * u, 14 * u, a0, a0 + kPi / 2.0, segments(14 * u, k, kPi / 2.0));
                c.fill({lit}, colour);
            }
        }
    }

    double gameKeycap(Painter &paint, TextureCache &cache, const KeyStyle &style, double x, double y, std::string_view label,
                      bool draw)
    {
        const double h = style.height;
        const std::string word = isIcon(label) ? std::string() : upper(label);
        const double em = pyRound(h * 0.36 * 4.0) / 4.0;
        const double w = pyRound(std::max(h, word.empty() ? h : paint.uiTextWidth(UiFont::Black, em, word) + h * 0.5));
        if (!draw)
            return w;
        const View &v = paint.view();
        const int px = static_cast<int>(pyRound(v.X(x))), py = static_cast<int>(pyRound(v.Y(y)));
        const std::string key = "key " + std::string(label) + " " + number(w);
        const Placed &p = cache.get(v, key, [&]
        {
            // Drawn at the target's origin, placed when drawn.
            Canvas c(v.k, 0.0, 0.0, 0, 0, static_cast<int>(pyRound(w * v.k)), static_cast<int>(pyRound(h * v.k)));
            c.fill({roundedRect(0.0, 0.0, w, h, 0.3 * h, v.k)}, style.edge);
            c.fill({roundedRect(0.08 * h, 0.06 * h, w - 0.08 * h, h - 0.1 * h, 0.24 * h, v.k)}, style.fill);
            iconOf(c, label, w / 2.0, h * 0.47, v.k, h, style.label, style.fill);
            return c;
        });
        DrawTexture(p.texture, px, py, WHITE);
        if (!word.empty())
            paint.uiText(UiFont::Black, em, word, x + w / 2.0, y + h * 0.47, style.label, Anchor::Centre, true);
        return w;
    }
}
