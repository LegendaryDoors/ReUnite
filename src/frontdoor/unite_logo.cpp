// ReUnite, GPL-3.0. See unite_logo.h; each step names the line of tools/launcher/mockup.py unite_logo() it ports.
#include "frontdoor/unite_logo.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace reunite::frontdoor
{
    namespace
    {
        // The crop of the 640x448 splash picture: (80, 38, 430, 178).
        constexpr int kLeft = 80, kTop = 38, kWidth = 430 - 80, kHeight = 178 - 38;

        // Pillow's GaussianBlur (libImaging/BoxBlur.c, ImagingGaussianBlur): `passes` box blurs whose fractional radius
        // gives the Gaussian's variance (_gaussian_blur_radius, in its float and double steps).
        float boxRadius(float radius, int passes)
        {
            const float sigma2 = radius * radius / static_cast<float>(passes);
            const float boxLength = static_cast<float>(std::sqrt(12.0 * sigma2 + 1.0));
            const float whole = static_cast<float>(std::floor((boxLength - 1.0) / 2.0));
            float fraction = (2 * whole + 1) * (whole * (whole + 1) - 3 * sigma2);
            fraction /= 6 * (sigma2 - (whole + 1) * (whole + 1));
            return whole + fraction;
        }

        // One box blur along the rows (or the columns) of an 8-bit image, as ImagingHorizontalBoxBlur /
        // ImagingLineBoxBlur8: the box's whole pixels weigh ww, the two beyond its ends fw (fixed point, 24 bits), the
        // edges held, each pixel rounded to 8 bits.
        void boxBlurPass(std::vector<uint8_t> &image, int width, int height, bool rows, float floatRadius)
        {
            const int radius = static_cast<int>(floatRadius);
            const uint32_t ww = static_cast<uint32_t>(static_cast<float>(1u << 24) / (floatRadius * 2 + 1));
            const uint32_t fw = ((1u << 24) - static_cast<uint32_t>(radius * 2 + 1) * ww) / 2u;
            const int count = rows ? width : height;
            const int lines = rows ? height : width;
            std::vector<uint8_t> in(static_cast<size_t>(count));
            for (int line = 0; line < lines; ++line)
            {
                const auto index = [&](int i)
                { return rows ? static_cast<size_t>(line) * width + i : static_cast<size_t>(i) * width + line; };
                for (int i = 0; i < count; ++i)
                    in[static_cast<size_t>(i)] = image[index(i)];
                const auto at = [&](int i) { return static_cast<uint32_t>(in[static_cast<size_t>(std::clamp(i, 0, count - 1))]); };
                for (int x = 0; x < count; ++x)
                {
                    uint32_t sum = 0u;
                    for (int j = x - radius; j <= x + radius; ++j)
                        sum += at(j);
                    const uint32_t bulk = sum * ww + (at(x - radius - 1) + at(x + radius + 1)) * fw;
                    image[index(x)] = static_cast<uint8_t>((bulk + (1u << 23)) >> 24);
                }
            }
        }

        // ImageFilter.GaussianBlur(radius) of an "L" image: three passes along the rows, then three along the columns.
        void gaussianBlur(std::vector<uint8_t> &image, int width, int height, float radius)
        {
            constexpr int kPasses = 3;
            const float box = boxRadius(radius, kPasses);
            if (box == 0.0f)
                return;
            for (int pass = 0; pass < kPasses; ++pass)
                boxBlurPass(image, width, height, true, box);
            for (int pass = 0; pass < kPasses; ++pass)
                boxBlurPass(image, width, height, false, box);
        }
    }

    LogoImage cutUniteLogo(const launcher::Image &splash)
    {
        if (splash.width != 640 || splash.height != 448 || splash.rgba.size() < 640u * 448u * 4u)
            return {};
        const auto pixel = [&](int x, int y)
        { return &splash.rgba[(static_cast<size_t>(kTop + y) * static_cast<size_t>(splash.width) + static_cast<size_t>(kLeft + x)) * 4u]; };
        const auto at = [](int x, int y) { return static_cast<size_t>(y) * kWidth + static_cast<size_t>(x); };
        constexpr size_t kCount = static_cast<size_t>(kWidth) * kHeight;

        // The letters are bright yellow to orange (red high, green not above red, blue low), their outline near black
        // with no purple in it (numpy float32: the products below are floats). Background colour: green or blue
        // above red, or grey to white, which the letters never are.
        std::vector<uint8_t> open(kCount), letter(kCount), backgroundColour(kCount);
        for (int y = 0; y < kHeight; ++y)
            for (int x = 0; x < kWidth; ++x)
            {
                const uint8_t *p = pixel(x, y);
                const float r = p[0], g = p[1], b = p[2];
                const bool letters = r > 175.0f && g <= 1.05f * r && b < 0.55f * r;
                const bool outline = std::max(std::max(r, g), b) < 70.0f && r >= b && g <= r + 8.0f;
                const float mx = std::max(std::max(r, g), b), mn = std::min(std::min(r, g), b);
                open[at(x, y)] = !(letters || outline);
                letter[at(x, y)] = letters;
                backgroundColour[at(x, y)] = g > r || b > r || (mx - mn) < 0.3f * mx;
            }

        // The background: the open pixels reached from the crop's edges (4-connected).
        std::vector<uint8_t> background(kCount, 0u);
        std::vector<std::pair<int, int>> stack;
        for (int y = 0; y < kHeight; ++y)
        {
            stack.emplace_back(0, y);
            stack.emplace_back(kWidth - 1, y);
        }
        for (int x = 0; x < kWidth; ++x)
        {
            stack.emplace_back(x, 0);
            stack.emplace_back(x, kHeight - 1);
        }
        while (!stack.empty())
        {
            const auto [x, y] = stack.back();
            stack.pop_back();
            if (x < 0 || y < 0 || x >= kWidth || y >= kHeight || !open[at(x, y)] || background[at(x, y)])
                continue;
            background[at(x, y)] = 1u;
            stack.emplace_back(x, y + 1);
            stack.emplace_back(x, y - 1);
            stack.emplace_back(x + 1, y);
            stack.emplace_back(x - 1, y);
        }

        // The enclosed gaps: the open regions the fill did not reach (4-connected) that are mostly background colour
        // (ndimage.mean of the colour test over each region above 0.5) join the background.
        {
            std::vector<uint8_t> seen(kCount, 0u);
            std::vector<size_t> region;
            for (int y = 0; y < kHeight; ++y)
                for (int x = 0; x < kWidth; ++x)
                {
                    if (!open[at(x, y)] || background[at(x, y)] || seen[at(x, y)])
                        continue;
                    region.clear();
                    size_t colourCount = 0u;
                    stack.assign(1u, {x, y});
                    seen[at(x, y)] = 1u;
                    while (!stack.empty())
                    {
                        const auto [cx, cy] = stack.back();
                        stack.pop_back();
                        region.push_back(at(cx, cy));
                        colourCount += backgroundColour[at(cx, cy)];
                        const std::pair<int, int> next[4] = {{cx, cy + 1}, {cx, cy - 1}, {cx + 1, cy}, {cx - 1, cy}};
                        for (const auto &[nx, ny] : next)
                        {
                            if (nx < 0 || ny < 0 || nx >= kWidth || ny >= kHeight || !open[at(nx, ny)] ||
                                background[at(nx, ny)] || seen[at(nx, ny)])
                                continue;
                            seen[at(nx, ny)] = 1u;
                            stack.emplace_back(nx, ny);
                        }
                    }
                    if (colourCount * 2u > region.size())
                        for (const size_t i : region)
                            background[i] = 1u;
                }
        }

        // Only the logo itself: the 8-connected shapes of what is left (scipy's ndimage.label with a 3x3 structure),
        // those of at least 5% of the largest.
        std::vector<int> label(kCount, 0);
        std::vector<double> sizes;
        for (int y = 0; y < kHeight; ++y)
            for (int x = 0; x < kWidth; ++x)
            {
                if (background[at(x, y)] || label[at(x, y)] != 0)
                    continue;
                const int id = static_cast<int>(sizes.size()) + 1;
                double size = 0.0;
                stack.assign(1u, {x, y});
                label[at(x, y)] = id;
                while (!stack.empty())
                {
                    const auto [cx, cy] = stack.back();
                    stack.pop_back();
                    size += 1.0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                        {
                            const int nx = cx + dx, ny = cy + dy;
                            if (nx < 0 || ny < 0 || nx >= kWidth || ny >= kHeight || background[at(nx, ny)] ||
                                label[at(nx, ny)] != 0)
                                continue;
                            label[at(nx, ny)] = id;
                            stack.emplace_back(nx, ny);
                        }
                }
                sizes.push_back(size);
            }
        const double largest = sizes.empty() ? 0.0 : *std::max_element(sizes.begin(), sizes.end());
        std::vector<uint8_t> mask(kCount, 0u);
        for (size_t i = 0; i < kCount; ++i)
            if (label[i] != 0 && sizes[static_cast<size_t>(label[i] - 1)] >= 0.05 * largest)
                mask[i] = 255u;

        // The outline where the art has none (the portal's light and Danny's hair cover it at the bottoms of the I and
        // the E and the dot of the !): letter pixels with a 4-neighbour outside the logo take the outline's colour, and
        // pixels outside it with a 4-neighbouring letter pixel join it in that colour (binary_dilation with the cross,
        // nothing beyond the crop's edges).
        std::vector<uint8_t> ink(kCount, 0u);
        {
            const auto kept = [&](int x, int y) { return mask[at(x, y)] != 0u; };
            const auto anyNeighbour = [&](int x, int y, auto &&test)
            {
                return (x > 0 && test(x - 1, y)) || (x + 1 < kWidth && test(x + 1, y)) || (y > 0 && test(x, y - 1)) ||
                       (y + 1 < kHeight && test(x, y + 1));
            };
            std::vector<size_t> grown;
            for (int y = 0; y < kHeight; ++y)
                for (int x = 0; x < kWidth; ++x)
                {
                    if (kept(x, y))
                    {
                        if (letter[at(x, y)] && anyNeighbour(x, y, [&](int nx, int ny) { return !kept(nx, ny); }))
                            ink[at(x, y)] = 1u;
                    }
                    else if (anyNeighbour(x, y, [&](int nx, int ny) { return kept(nx, ny) && letter[at(nx, ny)] != 0u; }))
                    {
                        ink[at(x, y)] = 1u;
                        grown.push_back(at(x, y));
                    }
                }
            for (const size_t i : grown)
                mask[i] = 255u;
        }

        // GaussianBlur(0.6), then the mask's box (Pillow's getbbox: its non-zero pixels).
        gaussianBlur(mask, kWidth, kHeight, 0.6f);
        int x0 = kWidth, y0 = kHeight, x1 = -1, y1 = -1;
        for (int y = 0; y < kHeight; ++y)
            for (int x = 0; x < kWidth; ++x)
                if (mask[at(x, y)] != 0u)
                {
                    x0 = std::min(x0, x);
                    y0 = std::min(y0, y);
                    x1 = std::max(x1, x);
                    y1 = std::max(y1, y);
                }
        if (x1 < 0)
            return {};

        // putalpha(mask), crop: premultiplied as Pillow's resize takes RGBA (RGBa, MULDIV255).
        LogoImage logo;
        logo.width = x1 - x0 + 1;
        logo.height = y1 - y0 + 1;
        logo.rgba.resize(static_cast<size_t>(logo.width) * logo.height * 4u);
        for (int y = 0; y < logo.height; ++y)
            for (int x = 0; x < logo.width; ++x)
            {
                static constexpr uint8_t kInk[3] = {20, 10, 6};
                const uint8_t *p = ink[at(x0 + x, y0 + y)] ? kInk : pixel(x0 + x, y0 + y);
                const uint32_t alpha = mask[at(x0 + x, y0 + y)];
                float *out = &logo.rgba[(static_cast<size_t>(y) * logo.width + x) * 4u];
                for (int c = 0; c < 3; ++c)
                {
                    const uint32_t product = p[c] * alpha + 128u;
                    out[c] = static_cast<float>(((product >> 8) + product) >> 8);
                }
                out[3] = static_cast<float>(alpha);
            }
        return logo;
    }
}
