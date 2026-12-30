// The engine's GUI widgets in guest RAM (see gui_widget.h).
#include "gui_widget.h"

#include "guest_ram.h"

#include <cmath>

namespace reunite::gui
{
    namespace
    {
        constexpr uint32_t kMaxDepth = 32u;
        constexpr uint32_t kDrawn = 1u;
    }

    Point Affine::apply(Point p) const
    {
        return {m[0] * p.x + m[2] * p.y + m[4], m[1] * p.x + m[3] * p.y + m[5]};
    }

    Affine Affine::then(const Affine &b) const
    {
        Affine r;
        r.m[0] = m[0] * b.m[0] + m[2] * b.m[1];
        r.m[1] = m[1] * b.m[0] + m[3] * b.m[1];
        r.m[2] = m[0] * b.m[2] + m[2] * b.m[3];
        r.m[3] = m[1] * b.m[2] + m[3] * b.m[3];
        const Point t = apply({b.m[4], b.m[5]});
        r.m[4] = t.x;
        r.m[5] = t.y;
        return r;
    }

    bool Affine::inverse(Affine &out) const
    {
        const float det = m[0] * m[3] - m[2] * m[1];
        if (!(std::fabs(det) > 1e-6f))
            return false;
        out.m[0] = m[3] / det;
        out.m[1] = -m[1] / det;
        out.m[2] = -m[2] / det;
        out.m[3] = m[0] / det;
        out.m[4] = -(out.m[0] * m[4] + out.m[2] * m[5]);
        out.m[5] = -(out.m[1] * m[4] + out.m[3] * m[5]);
        return true;
    }

    Point boxPoint(uint32_t kind, float w, float h)
    {
        Point p;
        if (kind == 0u || kind == 3u || kind == 6u)
            p.x = -0.5f * w;
        else if (kind == 2u || kind == 5u || kind == 8u)
            p.x = 0.5f * w;
        if (kind <= 2u)
            p.y = -0.5f * h;
        else if (kind >= 6u && kind <= 8u)
            p.y = 0.5f * h;
        return p;
    }

    Point Widgets::size(uint32_t widget) const
    {
        if (m_size)
            return m_size(m_rdram, widget);
        return {guest::readFloat(m_rdram, widget + m_layout.width), guest::readFloat(m_rdram, widget + m_layout.height)};
    }

    bool Widgets::worldMatrix(uint32_t widget, Affine &out) const
    {
        return worldMatrix(widget, out, 0u);
    }

    bool Widgets::worldMatrix(uint32_t widget, Affine &out, uint32_t depth) const
    {
        if (widget == 0u || depth > kMaxDepth || !guest::inRamRange(widget, m_layout.size))
            return false;
        Affine parent;
        Point anchor;
        const uint32_t parentWidget = guest::readWord(m_rdram, widget + m_layout.parent);
        if (parentWidget != 0u)
        {
            if (!worldMatrix(parentWidget, parent, depth + 1u))
                return false;
            const Point parentSize = size(parentWidget);
            anchor = boxPoint(guest::readWord(m_rdram, widget + m_layout.anchor), parentSize.x, parentSize.y);
        }
        Affine own;
        for (uint32_t i = 0u; i < 6u; ++i)
            own.m[i] = guest::readFloat(m_rdram, widget + m_layout.matrix + 4u * i);
        if (m_matrix)
            m_matrix(m_rdram, widget, own);
        const Point ownSize = size(widget);
        const Point pivot = boxPoint(guest::readWord(m_rdram, widget + m_layout.pivot), ownSize.x, ownSize.y);
        Affine anchorShift;
        anchorShift.m[4] = anchor.x;
        anchorShift.m[5] = anchor.y;
        Affine pivotShift;
        pivotShift.m[4] = -pivot.x;
        pivotShift.m[5] = -pivot.y;
        out = parent.then(anchorShift).then(own).then(pivotShift);
        return true;
    }

    bool Widgets::drawn(uint32_t widget, uint32_t root) const
    {
        for (uint32_t depth = 0u; widget != 0u && depth <= kMaxDepth; ++depth)
        {
            if (!guest::inRamRange(widget, m_layout.size) || (guest::readWord(m_rdram, widget + m_layout.flags) & kDrawn) == 0u)
                return false;
            if (widget == root)
                return true;
            widget = guest::readWord(m_rdram, widget + m_layout.parent);
        }
        return false;
    }

    bool Widgets::localPoint(uint32_t widget, Point point, Point &local) const
    {
        Affine world, inverse;
        if (!worldMatrix(widget, world) || !world.inverse(inverse))
            return false;
        local = inverse.apply(point);
        return true;
    }

    bool Widgets::inBox(uint32_t widget, Point point, Point *centre) const
    {
        Affine world, inverse;
        if (!worldMatrix(widget, world) || !world.inverse(inverse))
            return false;
        const Point local = inverse.apply(point);
        const Point box = size(widget);
        if (centre)
            *centre = world.apply({0.0f, 0.0f});
        return std::fabs(local.x) <= 0.5f * box.x && std::fabs(local.y) <= 0.5f * box.y;
    }

    bool Widgets::hit(uint32_t widget, uint32_t root, Point point, Point *centre) const
    {
        return drawn(widget, root) && inBox(widget, point, centre);
    }
}
