// ReUnite, GPL-3.0. See alpha_logo.h.
#include "frontdoor/alpha_logo.h"

#include <algorithm>

namespace reunite::frontdoor
{
    LogoImage cutAlphaLogo(const launcher::Image &picture)
    {
        const int w = picture.width, h = picture.height;
        if (w <= 0 || h <= 0 || picture.rgba.size() < static_cast<size_t>(w) * h * 4u)
            return {};
        int x0 = w, y0 = h, x1 = -1, y1 = -1;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (picture.rgba[(static_cast<size_t>(y) * w + x) * 4u + 3u] > 8u)
                {
                    x0 = std::min(x0, x);
                    y0 = std::min(y0, y);
                    x1 = std::max(x1, x);
                    y1 = std::max(y1, y);
                }
        if (x1 < 0)
            return {};
        LogoImage logo;
        logo.width = x1 - x0 + 1;
        logo.height = y1 - y0 + 1;
        logo.rgba.resize(static_cast<size_t>(logo.width) * logo.height * 4u);
        for (int y = 0; y < logo.height; ++y)
            for (int x = 0; x < logo.width; ++x)
            {
                const uint8_t *p = &picture.rgba[(static_cast<size_t>(y0 + y) * w + (x0 + x)) * 4u];
                float *o = &logo.rgba[(static_cast<size_t>(y) * logo.width + x) * 4u];
                const float a = p[3] / 255.0f;
                o[0] = p[0] * a;
                o[1] = p[1] * a;
                o[2] = p[2] * a;
                o[3] = static_cast<float>(p[3]);
            }
        return logo;
    }
}
