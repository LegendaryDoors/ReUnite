// ReUnite, GPL-3.0. The XUI scenes of a later game's GUI files: a `txui` record of a
// .TRB (+4 the scene file's name, +8 its data) holds an "XUIB" binary, version 5, big-endian, the Xbox 360's compiled
// .xur: the menus' elements, properties, vector figures (cubic Bezier paths), texts and timelines. A C++ port of
// tools/launcher/xui.py (same reading, the same class tables; tools/launcher/disc_art_check.py compares the two on every
// scene of a disc). Every read is bounds-checked: a damaged scene gives false and a short reason, never a read outside
// its bytes.
//
// Layout (version 5): a 20-byte header ("XUIB", u32 version, u32 flags, u16 tool version, u32 size, u16 section count),
// with flag 1 ten u32 counts of the contents, then 12-byte section entries (name, offset, size), then the sections:
//   STRN  the strings: u16 length (characters) + UTF-16BE each, back to back; referred to 1-based (0 = none).
//   VECT  vectors: 3 x f32 each.          QUAT  quaternions: 4 x f32 each.
//   CUST  the figures' paths: u32 size of what follows, f32 width, f32 height, u32 point count, then per point three
//         (x, y) f32 pairs: the point, the control point coming in, the control point going out.
//   DATA  the element tree. An element: u16 class (STRN index), u8 flags (1 properties, 2 children, 4 named frames and
//         timelines); properties: u16 value count, then for each class of its hierarchy from the base class down a
//         packed byte ((values - 1) << 3 | mask bytes; 0 = none) and its mask bytes (the last byte read covers the
//         class's first eight properties, bit 0 the first), then the values in property order; children: u32 count,
//         then each; named frames: u32 count, each {u16 name, u32 frame, u8 command, i16 target}; timelines (only with
//         children): u32 count, each {u16 target element's Id, u32 property count, each {u8 (0x80 indexed | depth), u8
//         class (in the hierarchy from the element's class up), depth x u8 property index (through Fill, Gradient,
//         Stroke), i32 slot if indexed}, u32 keyframe count, each {u32 frame, u8 interpolation, u8 ease in, u8 ease out,
//         u8 ease scale, then one value per property}}.
//   Values: bool u8; integer/unsigned u32; string u16 STRN index; float f32; vector u32 VECT index; quaternion u32 QUAT
//   index; colour u8 A, R, G, B; custom u32 CUST offset; object (Fill, Gradient, Stroke): u16 value count, u8 depth,
//   mask bytes, values. An indexed property (a gradient's stops) is a u8 count then that many values, each counted.
// The DATA layout follows the reading of XUR version 5 in SGCSam's XUIHelper (GPL-3.0,
// https://github.com/SGCSam/XUIHelper); the class tables are the ones the game's XUI registers.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace reunite::launcher::xui
{
    enum class Type : uint8_t
    {
        Bool,
        Int,
        Unsigned,
        String,
        Float,
        Vector,
        Quat,
        Colour,
        Custom,
        Object
    };

    struct Property;
    using Properties = std::vector<Property>; // in the order read (the class hierarchy from the base, property order)

    // A property's value: the field of its type; an indexed property's items in `items` (`indexed` set).
    struct Value
    {
        Type type = Type::Bool;
        bool indexed = false;
        bool b = false;
        int32_t i = 0;
        uint32_t u = 0;     // Unsigned; Custom: the path's CUST offset (Scene::path)
        float f = 0.0f;
        std::array<float, 4> v{}; // Vector (x, y, z) or Quat (x, y, z, w)
        std::array<uint8_t, 4> colour{}; // R, G, B, A
        std::string s;      // UTF-8
        std::shared_ptr<const Properties> object;
        std::vector<Value> items;
    };

    struct Property
    {
        std::string name;
        Value value;
    };

    // The first property of that name, or nullptr.
    const Value *find(const Properties &properties, std::string_view name);

    struct PathPoint
    {
        float x = 0.0f, y = 0.0f;       // the point
        float inX = 0.0f, inY = 0.0f;   // the control point coming in
        float outX = 0.0f, outY = 0.0f; // the control point going out
    };

    // A figure's outline.
    struct Path
    {
        float width = 0.0f, height = 0.0f;
        std::vector<PathPoint> points;

        // The outline flattened (xui.py Path.polygon): each segment the cubic from a point (its outgoing control) to the
        // next (its incoming control), `steps` pieces each; an open path ends at its last point.
        std::vector<std::array<double, 2>> polygon(int steps, bool closed) const;
    };

    struct NamedFrame
    {
        std::string name;
        uint32_t frame = 0u;
        uint8_t command = 0u;
        std::string target; // empty for none
    };

    struct Element;

    struct TimelineProperty
    {
        std::string path;   // "Opacity", "Fill.FillColor"
        Type type = Type::Bool;
        bool indexed = false;
        int32_t slot = 0;   // an indexed property's item
    };

    struct Keyframe
    {
        uint32_t frame = 0u;
        uint8_t interpolation = 0u, easeIn = 0u, easeOut = 0u, easeScale = 0u;
        std::vector<Value> values; // one per property
    };

    struct Timeline
    {
        const Element *target = nullptr; // a descendant of the timeline's owner (stays valid while the Scene lives)
        std::vector<TimelineProperty> properties;
        std::vector<Keyframe> keys;
    };

    struct Element
    {
        std::string cls; // "XuiFigure"
        Properties props;
        std::vector<Element> children;
        std::vector<NamedFrame> frames;
        std::vector<Timeline> timelines;

        std::string_view id() const;
        const Value *prop(std::string_view name) const { return xui::find(props, name); }
        // The first element of this id in the subtree (this one included, depth first), or nullptr.
        const Element *find(std::string_view elementId) const;
        // The frame of a named frame, or -1.
        int64_t namedFrame(std::string_view name) const;
    };

    // A parsed scene. Move-only: timelines point at elements of its tree.
    struct Scene
    {
        uint32_t version = 0u, flags = 0u;
        uint16_t tool = 0u;
        std::vector<std::string> strings;
        std::vector<std::array<float, 3>> vectors;
        std::vector<std::array<float, 4>> quats;
        std::map<uint32_t, Path> paths; // by CUST offset
        Element root;

        Scene() = default;
        Scene(Scene &&) = default;
        Scene &operator=(Scene &&) = default;
        Scene(const Scene &) = delete;
        Scene &operator=(const Scene &) = delete;

        const Path *path(uint32_t offset) const;
    };

    // An XUIB blob (xui.py Scene()): false with a reason unless it parses to the last byte of its DATA with every count
    // matching.
    bool parseScene(std::span<const uint8_t> blob, Scene &out, std::string &error);

    // The scene of a .TRB's first `txui` record (xui.py scene_of(): the pointer at the record's +8).
    bool parseSceneFile(std::span<const uint8_t> file, Scene &out, std::string &error);

    // Whether a .TRB holds a `txui` record at all (a container with symbols naming one).
    bool hasScene(std::span<const uint8_t> file);
}
