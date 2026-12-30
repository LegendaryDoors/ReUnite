// The widgets of Blue Tongue's engine's GUI (Toshi's TGUI) as the game lays them out, read from guest RAM: where a
// widget's fields are in a game's build (WidgetLayout) and where a widget is on screen (its place in the root's space,
// whether it is drawn, whether a point is on it). Each widget hangs on its parent at one of nine points of the parent's
// box (0..8, top-left to bottom-right), by one of nine points of its own box, through its own 2x3 matrix:
// world = parent * T(anchor point of the parent's box) * own matrix * T(-pivot point of its own box), every point
// measured from its box's centre.
#pragma once

#include <cstdint>

namespace reunite::gui
{
    // A widget's fields in a game's build.
    struct WidgetLayout
    {
        uint32_t nextSibling = 0u;
        uint32_t parent = 0u;     // 0 while detached
        uint32_t vtable = 0u;     // its class
        uint32_t matrix = 0u;     // the 2x3 matrix of its place in the parent: x' = m0 x + m2 y + m4, y' = m1 x + m3 y + m5
        uint32_t children = 0u;   // the children's ring: its end (the ring runs from the first child through each next sibling back here)
        uint32_t firstChild = 0u;
        uint32_t anchor = 0u;     // the point of the parent's box it hangs on (0..8)
        uint32_t pivot = 0u;      // the point of its own box that hangs there
        uint32_t width = 0u;
        uint32_t height = 0u;
        uint32_t flags = 0u;      // bit 0: drawn
        uint32_t size = 0u;       // bytes read, for the range check

        uint32_t scaleX() const { return matrix; }
        uint32_t translateX() const { return matrix + 0x10u; }
    };

    struct Point
    {
        float x = 0.0f;
        float y = 0.0f;
    };

    // The engine's 2x3 matrices.
    struct Affine
    {
        float m[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};

        Point apply(Point p) const;
        Affine then(const Affine &b) const; // this * b
        bool inverse(Affine &out) const;
    };

    // The offset of point `kind` (0..8, top-left to bottom-right) of a w x h box from its centre.
    Point boxPoint(uint32_t kind, float w, float h);

    // A widget's size for the layout: its stored one unless the game's own size virtual says otherwise (a game passes
    // its own function for such classes).
    using SizeFunction = Point (*)(const uint8_t *rdram, uint32_t widget);

    // A widget's own matrix for the layout: its stored one unless the game draws it with another (a game's 2D may turn and
    // scale an element about a pivot point of its own).
    using MatrixFunction = void (*)(const uint8_t *rdram, uint32_t widget, Affine &own);

    class Widgets
    {
    public:
        Widgets(const uint8_t *rdram, const WidgetLayout &layout, SizeFunction size = nullptr, MatrixFunction matrix = nullptr)
            : m_rdram(rdram), m_layout(layout), m_size(size), m_matrix(matrix)
        {
        }

        Point size(uint32_t widget) const;
        // The widget's place in the root's space (false when the chain of parents does not read as one).
        bool worldMatrix(uint32_t widget, Affine &out) const;
        // The widget and every parent up to `root` have the drawn flag (a detached widget is not drawn).
        bool drawn(uint32_t widget, uint32_t root) const;
        // The point (root space) in the widget's own space (its box's centre at 0, 0).
        bool localPoint(uint32_t widget, Point point, Point &local) const;
        // The point (root space) is on the widget's box (drawn or not); `centre` gets the box's centre in the root's space.
        bool inBox(uint32_t widget, Point point, Point *centre = nullptr) const;
        // Drawn and the point on its box.
        bool hit(uint32_t widget, uint32_t root, Point point, Point *centre = nullptr) const;

    private:
        bool worldMatrix(uint32_t widget, Affine &out, uint32_t depth) const;

        const uint8_t *m_rdram;
        const WidgetLayout &m_layout;
        SizeFunction m_size;
        MatrixFunction m_matrix;
    };
}
