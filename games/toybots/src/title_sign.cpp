// See title_sign.h.
#include "title_sign.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace reunite::toybots
{
    namespace
    {
        struct Pt
        {
            double x = 0.0, y = 0.0;
        };

        // The sign's corners in the splash's texels, clockwise on screen: it leans about 4.2 degrees, its edges rising
        // 0.073 per texel to the right (measured along its orange top and its plate's bottom edge).
        constexpr std::array<Pt, 4> kSign{{{73.0, 167.0}, {558.0, 133.0}, {571.0, 316.0}, {86.0, 352.0}}};

        // A small convex polygon: a texel's square cut by the sign's four edges has at most eight corners.
        struct Polygon
        {
            std::array<Pt, 12> p{};
            size_t n = 0;
        };

        // Whether p lies on the sign's side of its edge a -> b.
        bool inside(Pt p, Pt a, Pt b)
        {
            return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x) >= 0.0;
        }

        // Where p -> q crosses the line through a and b (p and q on its two sides).
        Pt crossing(Pt p, Pt q, Pt a, Pt b)
        {
            const double ex = q.x - p.x, ey = q.y - p.y, fx = b.x - a.x, fy = b.y - a.y;
            const double t = ((a.x - p.x) * fy - (a.y - p.y) * fx) / (ex * fy - ey * fx);
            return {p.x + ex * t, p.y + ey * t};
        }

        // How much of texel (x, y), the square [x, x + 1] x [y, y + 1], lies inside the sign: the square cut by each edge
        // in turn (Sutherland-Hodgman), then its area.
        double coverage(int x, int y)
        {
            Polygon poly;
            poly.p[0] = {static_cast<double>(x), static_cast<double>(y)};
            poly.p[1] = {x + 1.0, static_cast<double>(y)};
            poly.p[2] = {x + 1.0, y + 1.0};
            poly.p[3] = {static_cast<double>(x), y + 1.0};
            poly.n = 4;
            for (size_t i = 0; i < kSign.size() && poly.n > 0; ++i)
            {
                const Pt a = kSign[i], b = kSign[(i + 1) % kSign.size()];
                const Polygon in = poly;
                poly.n = 0;
                for (size_t j = 0; j < in.n; ++j)
                {
                    const Pt p = in.p[j], q = in.p[(j + 1) % in.n];
                    const bool pIn = inside(p, a, b), qIn = inside(q, a, b);
                    if (pIn)
                        poly.p[poly.n++] = p;
                    if (pIn != qIn)
                        poly.p[poly.n++] = crossing(p, q, a, b);
                }
            }
            double area = 0.0;
            for (size_t i = 0; i < poly.n; ++i)
            {
                const Pt &p = poly.p[i], &q = poly.p[(i + 1) % poly.n];
                area += p.x * q.y - q.x * p.y;
            }
            return std::clamp(std::abs(area) / 2.0, 0.0, 1.0);
        }
    }

    launcher::Image cutTitleSign(const launcher::Image &splash)
    {
        double minX = kSign[0].x, minY = kSign[0].y, maxX = kSign[0].x, maxY = kSign[0].y;
        for (const Pt &p : kSign)
        {
            minX = std::min(minX, p.x);
            minY = std::min(minY, p.y);
            maxX = std::max(maxX, p.x);
            maxY = std::max(maxY, p.y);
        }
        const int x0 = static_cast<int>(std::floor(minX)) - 1, y0 = static_cast<int>(std::floor(minY)) - 1;
        const int x1 = static_cast<int>(std::floor(maxX)) + 2, y1 = static_cast<int>(std::floor(maxY)) + 2; // past the box
        if (splash.width < x1 || splash.height < y1 ||
            splash.rgba.size() < static_cast<size_t>(splash.width) * splash.height * 4u)
            return {};
        launcher::Image out;
        out.width = x1 - x0;
        out.height = y1 - y0;
        out.rgba.assign(static_cast<size_t>(out.width) * out.height * 4u, 0u);
        for (int y = 0; y < out.height; ++y)
            for (int x = 0; x < out.width; ++x)
            {
                const double inside = coverage(x0 + x, y0 + y);
                if (inside <= 0.0)
                    continue;
                const uint8_t *s = &splash.rgba[(static_cast<size_t>(y0 + y) * splash.width + (x0 + x)) * 4u];
                uint8_t *d = &out.rgba[(static_cast<size_t>(y) * out.width + x) * 4u];
                d[0] = s[0];
                d[1] = s[1];
                d[2] = s[2];
                d[3] = static_cast<uint8_t>(std::lround(s[3] * inside));
            }
        return out;
    }
}
