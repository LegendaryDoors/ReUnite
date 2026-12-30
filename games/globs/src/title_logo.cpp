// See title_logo.h.
#include "title_logo.h"

#include <algorithm>
#include <cstddef>

namespace reunite::globs
{
    launcher::Image joinTitleLogo(const launcher::DiscArt &art)
    {
        constexpr int kTile = 256, kSide = 2 * kTile;
        launcher::Image logo;
        logo.width = logo.height = kSide;
        logo.rgba.assign(static_cast<size_t>(kSide) * kSide * 4u, 0u);
        for (size_t i = 0; i < kLogoTiles.size(); ++i)
        {
            const launcher::Image *tile = art.texture(kLogoTiles[i].name);
            if (!tile || tile->width != kTile || tile->height != kTile ||
                tile->rgba.size() < static_cast<size_t>(kTile) * kTile * 4u)
                return {};
            const int ox = static_cast<int>(i % 2u) * kTile, oy = static_cast<int>(i / 2u) * kTile;
            for (int y = 0; y < kTile; ++y)
                std::copy_n(&tile->rgba[static_cast<size_t>(y) * kTile * 4u], static_cast<size_t>(kTile) * 4u,
                            &logo.rgba[(static_cast<size_t>(oy + y) * kSide + ox) * 4u]);
        }
        return logo;
    }
}
