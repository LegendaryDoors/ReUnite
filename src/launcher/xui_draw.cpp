// ReUnite, GPL-3.0. See xui_draw.h.
#include "launcher/xui_draw.h"

#include <algorithm>
#include <cmath>

namespace reunite::launcher::ui
{
    Affine operator*(const Affine &m, const Affine &n)
    {
        return {m.a * n.a + m.b * n.d, m.a * n.b + m.b * n.e, m.a * n.c + m.b * n.f + m.c,
                m.d * n.a + m.e * n.d, m.d * n.b + m.e * n.e, m.d * n.c + m.e * n.f + m.f};
    }

    Pt apply(const Affine &m, double x, double y)
    {
        return {m.a * x + m.b * y + m.c, m.d * x + m.e * y + m.f};
    }

    namespace
    {
        // A property: the timelines' value if they give one, else the element's own.
        const xui::Value *prop(const xui::Element &e, const xui::Properties *over, std::string_view name)
        {
            if (over)
            {
                if (const xui::Value *v = xui::find(*over, name))
                    return v;
            }
            return e.prop(name);
        }

        double number(const xui::Value *v, double fallback)
        {
            return v && v->type == xui::Type::Float ? v->f : fallback;
        }

        bool flag(const xui::Value *v, bool fallback)
        {
            return v && v->type == xui::Type::Bool ? v->b : fallback;
        }

        // The element's map into its parent: translate(Position) translate(Pivot) rotate scale translate(-Pivot).
        Affine local(const xui::Element &e, const xui::Properties *over)
        {
            const auto pair = [&](std::string_view name, double fx, double fy)
            {
                const xui::Value *v = prop(e, over, name);
                return v && v->type == xui::Type::Vector ? std::pair<double, double>{v->v[0], v->v[1]} : std::pair{fx, fy};
            };
            const auto [px, py] = pair("Position", 0.0, 0.0);
            const auto [vx, vy] = pair("Pivot", 0.0, 0.0);
            const auto [sx, sy] = pair("Scale", 1.0, 1.0);
            double angle = 0.0;
            if (const xui::Value *q = prop(e, over, "Rotation"); q && q->type == xui::Type::Quat && (q->v[2] != 0.0f || q->v[3] != 0.0f))
                angle = 2.0 * std::atan2(double(q->v[2]), double(q->v[3])); // about z only
            const double co = std::cos(angle), si = std::sin(angle);
            Affine m{1.0, 0.0, px + vx, 0.0, 1.0, py + vy};
            m = m * Affine{co, -si, 0.0, si, co, 0.0};
            m = m * Affine{sx, 0.0, 0.0, 0.0, sy, 0.0};
            return m * Affine{1.0, 0.0, -vx, 0.0, 1.0, -vy};
        }

        // A property's value at `frame`: the keys' values, linear between them for numbers and vectors (held with
        // interpolation 1, or for other types).
        xui::Value sample(const std::vector<xui::Keyframe> &keys, size_t slot, double frame)
        {
            if (frame <= keys.front().frame)
                return keys.front().values[slot];
            for (size_t i = 0; i + 1u < keys.size(); ++i)
            {
                const xui::Keyframe &k0 = keys[i], &k1 = keys[i + 1u];
                if (!(k0.frame <= frame && frame <= k1.frame))
                    continue;
                const xui::Value &a = k0.values[slot], &b = k1.values[slot];
                const bool lerps = a.type == xui::Type::Float || a.type == xui::Type::Vector || a.type == xui::Type::Quat ||
                                   a.type == xui::Type::Colour;
                if (k0.interpolation == 1u || !lerps || k1.frame == k0.frame)
                    return frame < k1.frame ? a : b;
                const double t = (frame - k0.frame) / (double(k1.frame) - k0.frame);
                xui::Value out = a;
                if (a.type == xui::Type::Float)
                    out.f = float(a.f + (b.f - a.f) * t);
                else if (a.type == xui::Type::Colour)
                    for (size_t c = 0; c < 4u; ++c)
                        out.colour[c] = uint8_t(std::clamp(a.colour[c] + (b.colour[c] - a.colour[c]) * t, 0.0, 255.0));
                else
                    for (size_t c = 0; c < 4u; ++c)
                        out.v[c] = float(a.v[c] + (b.v[c] - a.v[c]) * t);
                return out;
            }
            return keys.back().values[slot];
        }

        void collect(const xui::Element &owner, std::string_view ownerId, std::optional<double> frame, Overrides &out)
        {
            if (!owner.timelines.empty())
            {
                double at = 0.0;
                if (frame && owner.id() == ownerId)
                    at = *frame;
                else if (const int64_t stop = owner.namedFrame("Stop"); stop >= 0)
                    at = double(stop);
                else
                    for (const xui::Timeline &t : owner.timelines)
                        for (const xui::Keyframe &k : t.keys)
                            at = std::max(at, double(k.frame));
                for (const xui::Timeline &t : owner.timelines)
                {
                    if (!t.target || t.keys.empty())
                        continue;
                    for (size_t i = 0; i < t.properties.size(); ++i)
                    {
                        const xui::TimelineProperty &p = t.properties[i];
                        if (p.indexed || p.path.find('.') != std::string::npos)
                            continue;
                        xui::Properties &props = out[t.target];
                        xui::Value v = sample(t.keys, i, at);
                        const auto same = std::find_if(props.begin(), props.end(), [&](const xui::Property &q) { return q.name == p.path; });
                        if (same != props.end())
                            same->value = std::move(v);
                        else
                            props.push_back({p.path, std::move(v)});
                    }
                }
            }
            for (const xui::Element &c : owner.children)
                collect(c, ownerId, frame, out);
        }

        // UTF-8 to code points (a bad byte as U+FFFD).
        std::u32string codePoints(std::string_view s)
        {
            std::u32string out;
            for (size_t i = 0; i < s.size();)
            {
                const unsigned char c = static_cast<unsigned char>(s[i]);
                const int n = c < 0x80u ? 1 : (c >> 5) == 6u ? 2 : (c >> 4) == 14u ? 3 : (c >> 3) == 30u ? 4 : 0;
                if (n == 0 || i + size_t(n) > s.size())
                {
                    out.push_back(0xFFFDu);
                    ++i;
                    continue;
                }
                char32_t code = n == 1 ? c : c & (0x7Fu >> n);
                for (int k = 1; k < n; ++k)
                    code = (code << 6) | (static_cast<unsigned char>(s[i + size_t(k)]) & 0x3Fu);
                out.push_back(code);
                i += size_t(n);
            }
            return out;
        }

        std::string utf8(const std::u32string &s, size_t begin, size_t end)
        {
            std::string out;
            for (size_t i = begin; i < end; ++i)
            {
                const char32_t c = s[i];
                if (c == U'\r' || c == U'\n')
                    continue;
                if (c < 0x80u)
                    out += char(c);
                else if (c < 0x800u)
                {
                    out += char(0xC0u | (c >> 6));
                    out += char(0x80u | (c & 0x3Fu));
                }
                else if (c < 0x10000u)
                {
                    out += char(0xE0u | (c >> 12));
                    out += char(0x80u | ((c >> 6) & 0x3Fu));
                    out += char(0x80u | (c & 0x3Fu));
                }
                else
                {
                    out += char(0xF0u | (c >> 18));
                    out += char(0x80u | ((c >> 12) & 0x3Fu));
                    out += char(0x80u | ((c >> 6) & 0x3Fu));
                    out += char(0x80u | (c & 0x3Fu));
                }
            }
            return out;
        }

        // The C library's isspace (the game's break test).
        bool space(char32_t c)
        {
            return c == U' ' || c == U'\t' || c == U'\n' || c == U'\v' || c == U'\f' || c == U'\r';
        }
    }

    Overrides timelinesAt(const xui::Element &root, std::string_view ownerId, std::optional<double> frame)
    {
        Overrides out;
        collect(root, ownerId, frame, out);
        return out;
    }

    namespace
    {
        // XuiPainter::draw's walk, adding what it would cover.
        void measure(const SceneArt &art, const xui::Element &e, const Affine &m, double opacity, const Overrides &over,
                     Bounds &out)
        {
            const auto found = over.find(&e);
            const xui::Properties *mine = found == over.end() ? nullptr : &found->second;
            if (!flag(prop(e, mine, "Show"), true))
                return;
            opacity *= number(prop(e, mine, "Opacity"), 1.0);
            if (opacity <= 0.0)
                return;
            const Affine here = m * local(e, mine);
            if (e.cls == "XuiFigure")
            {
                const xui::Value *points = prop(e, mine, "Points");
                if (const xui::Path *path = points && points->type == xui::Type::Custom ? art.scene.path(points->u) : nullptr)
                {
                    const double sx = path->width != 0.0f ? number(prop(e, mine, "Width"), path->width) / path->width : 1.0;
                    const double sy = path->height != 0.0f ? number(prop(e, mine, "Height"), path->height) / path->height : 1.0;
                    for (const auto &p : path->polygon(24, flag(prop(e, mine, "Closed"), true)))
                        out.add(apply(here, p[0] * sx, p[1] * sy));
                }
            }
            else if (e.cls == "XuiImage")
            {
                const xui::Value *path = prop(e, mine, "ImagePath");
                if (const launcher::Image *t = path && path->type == xui::Type::String ? art.texture(path->s) : nullptr)
                {
                    out.add(apply(here, 0.0, 0.0));
                    out.add(apply(here, number(prop(e, mine, "Width"), t->width), number(prop(e, mine, "Height"), t->height)));
                }
            }
            for (const xui::Element &c : e.children)
                measure(art, c, here, opacity, over, out);
        }
    }

    Bounds xuiBounds(const SceneArt &art, const xui::Element &e, const Affine &m, const Overrides &over)
    {
        Bounds out;
        measure(art, e, m, 1.0, over, out);
        return out;
    }

    Bounds xuiBoxBounds(const SceneArt &art, const xui::Element &e, double x0, double y0, double x1, double y1,
                        const Overrides &over)
    {
        Bounds out;
        const double w = number(e.prop("Width"), 0.0), h = number(e.prop("Height"), 0.0);
        if (w <= 0.0 || h <= 0.0)
            return out;
        const Affine m{(x1 - x0) / w, 0.0, x0, 0.0, (y1 - y0) / h, y0};
        for (const xui::Element &c : e.children)
            measure(art, c, m, 1.0, over, out);
        return out;
    }

    void XuiPainter::draw(const xui::Element &e, const Affine &m, double opacity, const Overrides &over)
    {
        const auto found = over.find(&e);
        const xui::Properties *mine = found == over.end() ? nullptr : &found->second;
        if (!flag(prop(e, mine, "Show"), true))
            return;
        opacity *= number(prop(e, mine, "Opacity"), 1.0);
        if (opacity <= 0.0)
            return;
        const Affine here = m * local(e, mine);
        if (e.cls == "XuiFigure")
            figure(e, mine, here, opacity);
        else if (e.cls == "XuiImage")
            image(e, mine, here, opacity);
        for (const xui::Element &c : e.children)
            draw(c, here, opacity, over);
    }

    void XuiPainter::box(const xui::Element &e, double x0, double y0, double x1, double y1, const Overrides &over)
    {
        const double w = number(e.prop("Width"), 0.0), h = number(e.prop("Height"), 0.0);
        if (w <= 0.0 || h <= 0.0)
            return;
        const Affine m{(x1 - x0) / w, 0.0, x0, 0.0, (y1 - y0) / h, y0};
        for (const xui::Element &c : e.children)
            draw(c, m, 1.0, over);
    }

    void XuiPainter::figure(const xui::Element &e, const xui::Properties *over, const Affine &m, double opacity)
    {
        const xui::Value *points = prop(e, over, "Points");
        const xui::Path *path = points && points->type == xui::Type::Custom ? m_art.scene.path(points->u) : nullptr;
        if (!path || path->points.empty())
            return;
        static const xui::Properties kNone;
        const xui::Value *fillValue = prop(e, over, "Fill");
        const xui::Properties &fill = fillValue && fillValue->object ? *fillValue->object : kNone;
        const xui::Value *type = xui::find(fill, "FillType");
        const uint32_t kind = type && type->type == xui::Type::Unsigned ? type->u : 1u;
        if (kind == 0u)
            return;
        const double sx = path->width != 0.0f ? number(prop(e, over, "Width"), path->width) / path->width : 1.0;
        const double sy = path->height != 0.0f ? number(prop(e, over, "Height"), path->height) / path->height : 1.0;
        Contour outline;
        for (const auto &p : path->polygon(24, flag(prop(e, over, "Closed"), true)))
            outline.push_back(apply(m, p[0] * sx, p[1] * sy));
        const float alpha = static_cast<float>(opacity);

        const xui::Value *gradientValue = xui::find(fill, "Gradient");
        const xui::Properties *gradient = gradientValue && gradientValue->object ? gradientValue->object.get() : nullptr;
        const xui::Value *stops = gradient ? xui::find(*gradient, "StopColor") : nullptr;
        if ((kind == 2u || kind == 3u) && stops && stops->indexed && !stops->items.empty())
        {
            // A linear (2) or radial (3) gradient over the figure's box, its stops' colours at their places.
            std::vector<std::array<double, 4>> colours;
            for (const xui::Value &c : stops->items)
                colours.push_back({double(c.colour[0]), double(c.colour[1]), double(c.colour[2]), double(c.colour[3])});
            std::vector<double> at;
            if (const xui::Value *pos = xui::find(*gradient, "StopPos"); pos && pos->indexed && pos->items.size() == colours.size())
                for (const xui::Value &p : pos->items)
                    at.push_back(p.f);
            else
                for (size_t i = 0; i < colours.size(); ++i)
                    at.push_back(colours.size() > 1u ? double(i) / double(colours.size() - 1u) : 0.0);
            const double bw = path->width * sx, bh = path->height * sy;
            const Pt centre = apply(m, bw / 2.0, bh / 2.0);
            const double rx = std::max(std::fabs(m.a) * bw / 2.0, 1.0), ry = std::max(std::fabs(m.e) * bh / 2.0, 1.0);
            m_canvas.fill({outline}, [&](double x, double y)
            {
                double t = kind == 3u ? std::hypot((x - centre.x) / rx, (y - centre.y) / ry) : (x - (centre.x - rx)) / (2.0 * rx);
                t = std::clamp(t, at.front(), std::max(at.front(), at.back()));
                size_t i = 0;
                while (i + 1u < at.size() && t > at[i + 1u])
                    ++i;
                std::array<double, 4> c = colours[i];
                if (i + 1u < at.size() && at[i + 1u] > at[i])
                {
                    const double u = (t - at[i]) / (at[i + 1u] - at[i]);
                    for (size_t ch = 0; ch < 4u; ++ch)
                        c[ch] += (colours[i + 1u][ch] - c[ch]) * u;
                }
                return Color{uint8_t(std::clamp(c[0], 0.0, 255.0)), uint8_t(std::clamp(c[1], 0.0, 255.0)),
                             uint8_t(std::clamp(c[2], 0.0, 255.0)), uint8_t(std::clamp(c[3], 0.0, 255.0))};
            }, false, FillRule::EvenOdd, alpha);
            return;
        }
        Color colour{255, 255, 255, 255};
        if (const xui::Value *c = xui::find(fill, "FillColor"); c && c->type == xui::Type::Colour)
            colour = {c->colour[0], c->colour[1], c->colour[2], c->colour[3]};
        m_canvas.fill({outline}, colour, false, FillRule::EvenOdd, alpha);
    }

    void XuiPainter::image(const xui::Element &e, const xui::Properties *over, const Affine &m, double opacity)
    {
        const xui::Value *pathValue = prop(e, over, "ImagePath");
        if (!pathValue || pathValue->type != xui::Type::String)
            return;
        const launcher::Image *texture = m_art.texture(pathValue->s);
        if (!texture || texture->width <= 0 || texture->height <= 0)
            return;
        auto cached = m_pixels.find(pathValue->s);
        if (cached == m_pixels.end())
            cached = m_pixels.emplace(pathValue->s, Pixels{premultipliedPixels(*texture), texture->width, texture->height}).first;
        const Pixels &px = cached->second;
        const double w = number(prop(e, over, "Width"), texture->width), h = number(prop(e, over, "Height"), texture->height);
        // The box its corners map to (axis-aligned: a turned image is drawn level), in the target's pixels.
        const Pt a = apply(m, 0.0, 0.0), b = apply(m, w, h);
        const double k = m_canvas.k(), ox = m_canvas.ox(), oy = m_canvas.oy();
        // Its edges rounded (not its place and size apart): images side by side (a picture in tiles) then share their
        // edges at any size, with no pixel between them left empty.
        const double x0 = pyRound(ox + std::min(a.x, b.x) * k), x1 = pyRound(ox + std::max(a.x, b.x) * k);
        const double y0 = pyRound(oy + std::min(a.y, b.y) * k), y1 = pyRound(oy + std::max(a.y, b.y) * k);
        const int tw = std::max(1, static_cast<int>(x1 - x0)), th = std::max(1, static_cast<int>(y1 - y0));
        if (tw > 16384 || th > 16384)
            return;
        std::vector<float> sized = resize(px.rgba, px.w, px.h, tw, th, Resample::Bicubic);
        for (float &v : sized)
            v = std::clamp(v, 0.0f, 255.0f);
        for (size_t i = 0; i < sized.size(); i += 4u) // colour no brighter than its alpha (premultiplied)
            for (size_t c = 0; c < 3u; ++c)
                sized[i + c] = std::min(sized[i + c], sized[i + 3u]);
        if (opacity < 1.0)
            for (float &v : sized)
                v = static_cast<float>(v * opacity);
        m_canvas.image(sized, tw, th, static_cast<int>(pyRound(x0)), static_cast<int>(pyRound(y0)));
    }

    std::u32string utf32(std::string_view utf8Text)
    {
        return codePoints(utf8Text);
    }

    double xuiAdvance(const launcher::Font &font, char32_t code)
    {
        const launcher::Glyph *g = font.glyph(code);
        return (g ? g->before + g->w + g->after : 0) + font.hspace;
    }

    double xuiLineHeight(const launcher::Font &font, std::string_view utf8Text, int adjust)
    {
        for (const char32_t c : codePoints(utf8Text))
        {
            if (const launcher::Glyph *g = font.glyph(c))
                return g->h + font.vspace + adjust;
        }
        return font.base + font.vspace + adjust;
    }

    double xuiTextWidth(const launcher::Font &font, std::string_view utf8Text)
    {
        double w = 0.0;
        for (const char32_t c : codePoints(utf8Text))
            w += xuiAdvance(font, c);
        return w;
    }

    std::vector<TextLine> layoutText(const launcher::Font &font, std::string_view utf8Text, double width, bool wrap, int adjust,
                                     double &lineHeight)
    {
        const std::u32string s = codePoints(utf8Text);
        const size_t n = s.size();
        std::vector<TextLine> lines;
        size_t i = 0;
        while (true)
        {
            const size_t start = i;
            double cur = 0.0, breakWidth = 0.0;
            std::optional<size_t> breakAt;
            size_t j = i;
            bool over = false, ended = false;
            while (j < n)
            {
                const char32_t c = s[j];
                if (c == U'\r')
                {
                    ++j;
                    continue;
                }
                if (c == U'\n')
                {
                    ++j;
                    ended = true;
                    breakAt = j;
                    breakWidth = cur;
                    break;
                }
                const double a = xuiAdvance(font, c);
                if (wrap)
                {
                    cur += a;
                    if (cur > width)
                    {
                        over = true;
                        break;
                    }
                    if (j + 1u < n && space(s[j + 1u]))
                    {
                        breakAt = j + 1u;
                        breakWidth = cur;
                    }
                }
                else
                {
                    if (cur + a > width)
                    {
                        over = true;
                        break;
                    }
                    cur += a;
                }
                ++j;
            }
            size_t textEnd = j;
            double lineWidth = cur;
            if (!wrap)
            {
                if (!ended)
                {
                    while (j < n && s[j] != U'\n')
                        ++j;
                    j = j < n ? std::min(j + 1u, n) : n;
                }
            }
            else if (j >= n && !ended)
                textEnd = n;
            else if (ended)
                lineWidth = breakWidth;
            else if (breakAt)
            {
                textEnd = *breakAt;
                lineWidth = breakWidth;
                j = *breakAt;
            }
            else
                lineWidth = 0.0;
            if (wrap && over)
            {
                if (textEnd == start)
                    j = start + 1u; // nothing fits: the character is passed over
                else
                    while (j < n && space(s[j]) && s[j] != U'\n')
                        ++j;
            }
            lines.push_back({utf8(s, start, textEnd), lineWidth});
            i = j;
            if (i >= n)
                break;
        }
        lineHeight = xuiLineHeight(font, utf8Text, adjust);
        return lines;
    }
}
