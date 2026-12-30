// ReUnite, GPL-3.0. See xui.h; each part names the xui.py function it ports.
#include "launcher/xui.h"

#include "launcher/toshi.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace reunite::launcher::xui
{
    namespace
    {
        // A failed read: thrown inside the parser, given back by parseScene as its reason.
        struct Failure
        {
            std::string message;
        };

        [[noreturn]] void failWith(std::string message)
        {
            throw Failure{std::move(message)};
        }

        struct PropDef
        {
            std::string_view name;
            Type type;
            bool indexed = false;
        };

        struct ClassDef
        {
            std::string_view name;
            std::string_view base; // empty for the root class
            std::span<const PropDef> props;
        };

        constexpr Type B = Type::Bool, I = Type::Int, U = Type::Unsigned, S = Type::String, F = Type::Float,
                       V = Type::Vector, Q = Type::Quat, C = Type::Colour, X = Type::Custom, O = Type::Object;

        // xui.py CLASSES. DesignTime is in the files (a bool at 12) though the game registers no such name.
        constexpr PropDef kElement[] = {{"Id", S}, {"Width", F}, {"Height", F}, {"Position", V}, {"Scale", V},
                                        {"Rotation", Q}, {"Opacity", F}, {"Anchor", U}, {"Pivot", V}, {"Show", B},
                                        {"BlendMode", U}, {"DisableTimelineRecursion", B}, {"DesignTime", B},
                                        {"ColorWriteFlags", U}, {"ClipChildren", B}};
        constexpr PropDef kControl[] = {{"ClassOverride", S}, {"Visual", S}, {"Enabled", B}, {"UnfocussedInput", B},
                                        {"NavLeft", S}, {"NavRight", S}, {"NavUp", S}, {"NavDown", S}, {"Text", S},
                                        {"ImagePath", S}};
        constexpr PropDef kScene[] = {{"DefaultFocus", S}, {"TransFrom", S}, {"TransTo", S}, {"TransBackFrom", S},
                                      {"TransBackTo", S}, {"InterruptTransitions", U}, {"IgnorePresses", B}};
        constexpr PropDef kTabScene[] = {{"TabCount", U}, {"Wrap", B}, {"UserInterrupt", B}, {"VerticalTabs", B},
                                         {"NoAutoHide", B}, {"DefaultTab", U}};
        constexpr PropDef kPressKey[] = {{"PressKey", U}};
        constexpr PropDef kNavButton[] = {{"PressPath", S}, {"StayVisible", B}, {"SrcTransIndex", U}, {"DestTransIndex", U}};
        constexpr PropDef kMsgBoxButton[] = {{"MessageBoxCenter", B}, {"MessageBoxVisual", S}, {"MessageBoxTitle", S},
                                             {"MessageBoxText", S}, {"MessageBoxButtons", S}};
        constexpr PropDef kEdit[] = {{"TextLimit", I}, {"AllowedChars", S}, {"PasswordChar", S}, {"ReadOnly", B},
                                     {"Multiline", B}, {"SmoothScroll", B}};
        constexpr PropDef kList[] = {{"Wrap", B}};
        constexpr PropDef kCommonList[] = {{"ItemsText", S}, {"ItemsImage", S}, {"ItemsNavPath", S}};
        constexpr PropDef kListItem[] = {{"Layout", U}, {"Checkable", B}, {"SelectedSize", V}, {"KeepSizeUnfocused", B},
                                         {"InterItemSpacing", V}};
        constexpr PropDef kProgressBar[] = {{"RangeMin", I}, {"RangeMax", I}, {"Value", I}};
        constexpr PropDef kSlider[] = {{"RangeMin", I}, {"RangeMax", I}, {"Value", I}, {"Step", I}, {"Vertical", B},
                                       {"AccelInc", I}, {"AccelTime", U}};
        constexpr PropDef kScrollEnd[] = {{"Direction", U}};
        constexpr PropDef kFigure[] = {{"Stroke", O}, {"Fill", O}, {"Closed", B}, {"Points", X}};
        constexpr PropDef kImage[] = {{"SizeMode", U}, {"ImagePath", S}, {"BrushFlags", U}};
        constexpr PropDef kImagePresenter[] = {{"SizeMode", U}, {"DataAssociation", U}, {"BrushFlags", U}};
        constexpr PropDef kNineGrid[] = {{"TextureFileName", S}, {"LeftOffset", U}, {"TopOffset", U}, {"RightOffset", U},
                                         {"BottomOffset", U}, {"NoCenter", B}};
        constexpr PropDef kText[] = {{"Text", S}, {"TextColor", C}, {"DropShadowColor", C}, {"PointSize", F}, {"Font", S},
                                     {"TextStyle", U}, {"LineSpacingAdjust", I}};
        constexpr PropDef kTextPresenter[] = {{"TextColor", C}, {"DropShadowColor", C}, {"PointSize", F}, {"Font", S},
                                              {"TextStyle", U}, {"LineSpacingAdjust", I}, {"DataAssociation", U}};
        constexpr PropDef kHtmlElement[] = {{"Text", S}};
        constexpr PropDef kHtmlPresenter[] = {{"DataAssociation", I}};
        constexpr PropDef kSoundBase[] = {{"State", U}, {"Loop", B}, {"Finish", B}, {"Volume", F}};
        constexpr PropDef kSound[] = {{"Cue", S}, {"SoundBank", S}, {"WaveBank", S}};
        constexpr PropDef kVideo[] = {{"File", S}, {"SizeMode", U}, {"Pause", B}, {"Loop", B}, {"Volume", F}};

        constexpr ClassDef kClasses[] = {
            {"XuiElement", "", kElement},
            {"XuiCanvas", "XuiElement", {}},
            {"XuiGroup", "XuiElement", {}},
            {"XuiVisual", "XuiElement", {}},
            {"XuiControl", "XuiElement", kControl},
            {"XuiScene", "XuiControl", kScene},
            {"XuiTabScene", "XuiScene", kTabScene},
            {"XuiButton", "XuiControl", kPressKey},
            {"XuiBackButton", "XuiButton", {}},
            {"XuiNavButton", "XuiButton", kNavButton},
            {"XuiMsgBoxButton", "XuiButton", kMsgBoxButton},
            {"XuiCheckbox", "XuiControl", kPressKey},
            {"XuiRadioButton", "XuiControl", kPressKey},
            {"XuiRadioGroup", "XuiControl", {}},
            {"XuiLabel", "XuiControl", {}},
            {"XuiCaret", "XuiControl", {}},
            {"XuiEdit", "XuiControl", kEdit},
            {"XuiHtmlControl", "XuiControl", {}},
            {"XuiList", "XuiControl", kList},
            {"XuiCommonList", "XuiList", kCommonList},
            {"XuiListItem", "XuiCheckbox", kListItem},
            {"XuiProgressBar", "XuiControl", kProgressBar},
            {"XuiSlider", "XuiControl", kSlider},
            {"XuiScrollEnd", "XuiControl", kScrollEnd},
            {"XuiFigure", "XuiElement", kFigure},
            {"XuiImage", "XuiElement", kImage},
            {"XuiImagePresenter", "XuiElement", kImagePresenter},
            {"XuiNineGrid", "XuiElement", kNineGrid},
            {"XuiText", "XuiElement", kText},
            {"XuiTextPresenter", "XuiElement", kTextPresenter},
            {"XuiHtmlElement", "XuiElement", kHtmlElement},
            {"XuiHtmlPresenter", "XuiElement", kHtmlPresenter},
            // The sounds: XUI registers XuiSound, XuiSoundXACT and XuiSoundXAudio as names of one class (an XAudio
            // sound's file is its Cue) over a sound base class, as its property lookups by name number them.
            {"XuiSoundBase", "XuiElement", kSoundBase},
            {"XuiSound", "XuiSoundBase", kSound},
            {"XuiSoundXACT", "XuiSoundBase", kSound},
            {"XuiSoundXAudio", "XuiSoundBase", kSound},
            {"XuiVideo", "XuiElement", kVideo},
        };

        // xui.py OBJECTS: the compound properties' classes.
        constexpr PropDef kFill[] = {{"FillType", U}, {"FillColor", C}, {"TextureFileName", S}, {"Gradient", O},
                                     {"Translation", V}, {"Scale", V}, {"Rotation", F}, {"WrapX", U}, {"WrapY", U},
                                     {"BrushFlags", U}};
        constexpr PropDef kGradient[] = {{"Radial", B}, {"NumStops", I}, {"StopColor", C, true}, {"StopPos", F, true}};
        constexpr PropDef kStroke[] = {{"StrokeWidth", F}, {"StrokeColor", C}};

        std::span<const PropDef> objectDefs(std::string_view name)
        {
            if (name == "Fill")
                return kFill;
            if (name == "Gradient")
                return kGradient;
            if (name == "Stroke")
                return kStroke;
            failWith("no compound class " + std::string(name));
        }

        // xui.py hierarchy(): the class and its bases, base first.
        std::vector<const ClassDef *> hierarchy(std::string_view name)
        {
            std::vector<const ClassDef *> out;
            while (!name.empty())
            {
                const auto found = std::find_if(std::begin(kClasses), std::end(kClasses),
                                                [&](const ClassDef &c) { return c.name == name; });
                if (found == std::end(kClasses) || out.size() > std::size(kClasses))
                    failWith("unknown XUI class " + std::string(name));
                out.push_back(&*found);
                name = found->base;
            }
            if (out.empty())
                failWith("unknown XUI class");
            std::reverse(out.begin(), out.end());
            return out;
        }

        // xui.py _count(): the values a property block announces (each item of an indexed property counts).
        size_t countOf(const Properties &values)
        {
            size_t n = 0u;
            for (const Property &p : values)
                n += p.value.indexed ? p.value.items.size() : 1u;
            return n;
        }

        // UTF-16BE to UTF-8, failing on an unpaired surrogate as Python's strict decoder does.
        std::string utf8(std::span<const uint8_t> be)
        {
            std::string out;
            out.reserve(be.size() / 2u);
            for (size_t i = 0u; i + 1u < be.size(); i += 2u)
            {
                uint32_t c = (uint32_t(be[i]) << 8) | be[i + 1u];
                if (c >= 0xD800u && c <= 0xDBFFu)
                {
                    if (i + 3u >= be.size())
                        failWith("STRN: a cut surrogate pair");
                    const uint32_t low = (uint32_t(be[i + 2u]) << 8) | be[i + 3u];
                    if (low < 0xDC00u || low > 0xDFFFu)
                        failWith("STRN: an unpaired surrogate");
                    c = 0x10000u + ((c - 0xD800u) << 10) + (low - 0xDC00u);
                    i += 2u;
                }
                else if (c >= 0xDC00u && c <= 0xDFFFu)
                    failWith("STRN: an unpaired surrogate");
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

        uint32_t be32(const uint8_t *p)
        {
            return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
        }

        float bits(uint32_t v)
        {
            float f;
            std::memcpy(&f, &v, 4u);
            return f;
        }

        // Deeper element nesting than this is refused (a damaged file could otherwise exhaust the stack).
        constexpr int kMaxDepth = 200;

        // xui.py Scene: the sections, then DATA's tree.
        class Parser
        {
        public:
            Parser(std::span<const uint8_t> blob, Scene &scene) : m_b(blob), m_s(scene) {}

            void run()
            {
                if (m_b.size() < 20u)
                    failWith("not an XUIB scene (too short)");
                const uint8_t *h = m_b.data();
                const uint32_t version = be32(h + 4), flags = be32(h + 8);
                const uint16_t tool = uint16_t((h[12] << 8) | h[13]);
                const uint16_t count = uint16_t((h[18] << 8) | h[19]);
                if (std::memcmp(h, "XUIB", 4) != 0 || version != 5u)
                    failWith("not an XUIB version 5 scene");
                m_s.version = version;
                m_s.flags = flags;
                m_s.tool = tool;
                const uint64_t table = 20u + ((flags & 1u) ? 40u : 0u); // flag 1: ten u32 counts of the contents first
                for (uint32_t i = 0u; i < count; ++i)
                {
                    const uint64_t at = table + 12u * i;
                    if (at + 12u > m_b.size())
                        failWith("the section table runs past the end");
                    const uint32_t off = be32(m_b.data() + at + 4u), size = be32(m_b.data() + at + 8u);
                    if (uint64_t(off) + size > m_b.size())
                        failWith("section " + std::string(reinterpret_cast<const char *>(m_b.data() + at), 4u) + " past the end");
                    m_sections[std::string(reinterpret_cast<const char *>(m_b.data() + at), 4u)] = {off, size};
                }
                strings();
                floats("VECT", 3u, [&](const float *v) { m_s.vectors.push_back({v[0], v[1], v[2]}); });
                floats("QUAT", 4u, [&](const float *v) { m_s.quats.push_back({v[0], v[1], v[2], v[3]}); });
                paths();
                const auto data = m_sections.find("DATA");
                if (data == m_sections.end())
                    failWith("no DATA section");
                m_dataStart = m_pos = data->second.first;
                m_end = uint64_t(data->second.first) + data->second.second;
                m_s.root = element(0);
                if (m_pos != m_end)
                    failWith("DATA: " + std::to_string(m_end - m_pos) + " bytes left after the tree");
            }

        private:
            std::span<const uint8_t> m_b;
            Scene &m_s;
            std::map<std::string, std::pair<uint32_t, uint32_t>> m_sections; // name: (offset, size)
            uint64_t m_pos = 0u, m_end = 0u, m_dataStart = 0u;

            // ---- sections ----

            // xui.py _strings()
            void strings()
            {
                const auto found = m_sections.find("STRN");
                if (found == m_sections.end())
                    return;
                uint64_t pos = found->second.first;
                const uint64_t end = pos + found->second.second;
                while (pos + 2u <= end)
                {
                    const uint32_t n = (uint32_t(m_b[pos]) << 8) | m_b[pos + 1u];
                    if (pos + 2u + 2u * n > end)
                        failWith("STRN: a string past the end");
                    m_s.strings.push_back(utf8(m_b.subspan(size_t(pos + 2u), size_t(2u * n))));
                    pos += 2u + 2u * n;
                }
            }

            // xui.py _floats()
            template <typename Add>
            void floats(const char *name, uint32_t n, Add &&add)
            {
                const auto found = m_sections.find(name);
                if (found == m_sections.end())
                    return;
                const uint64_t pos = found->second.first, count = found->second.second / (4u * n);
                for (uint64_t i = 0u; i < count; ++i)
                {
                    float v[4];
                    for (uint32_t j = 0u; j < n; ++j)
                        v[j] = bits(be32(m_b.data() + pos + 4u * (n * i + j)));
                    add(v);
                }
            }

            // xui.py _paths()
            void paths()
            {
                const auto found = m_sections.find("CUST");
                if (found == m_sections.end())
                    return;
                const uint64_t base = found->second.first, end = base + found->second.second;
                uint64_t pos = base;
                while (pos + 16u <= end)
                {
                    const uint8_t *p = m_b.data() + pos;
                    const uint64_t n = be32(p), count = be32(p + 12);
                    if (12u + 24u * count != n || pos + 4u + n > end)
                        failWith("CUST+" + std::to_string(pos - base) + ": a path of " + std::to_string(count) +
                                 " points in " + std::to_string(n) + " bytes");
                    Path path;
                    path.width = bits(be32(p + 4));
                    path.height = bits(be32(p + 8));
                    path.points.reserve(size_t(count));
                    for (uint64_t i = 0u; i < count; ++i)
                    {
                        const uint8_t *q = p + 16u + 24u * i;
                        path.points.push_back({bits(be32(q)), bits(be32(q + 4)), bits(be32(q + 8)), bits(be32(q + 12)),
                                               bits(be32(q + 16)), bits(be32(q + 20))});
                    }
                    m_s.paths[uint32_t(pos - base)] = std::move(path);
                    pos += 4u + n;
                }
            }

            // ---- DATA (xui.py _take() and the readers on it) ----

            const uint8_t *take(uint64_t size)
            {
                if (m_pos + size > m_end)
                    failWith("DATA cut short");
                const uint8_t *p = m_b.data() + m_pos;
                m_pos += size;
                return p;
            }

            uint8_t u8() { return *take(1u); }

            uint16_t u16()
            {
                const uint8_t *p = take(2u);
                return uint16_t((p[0] << 8) | p[1]);
            }

            uint32_t u32() { return be32(take(4u)); }

            const std::string &string(uint32_t index)
            {
                static const std::string none;
                if (index == 0u)
                    return none;
                if (index > m_s.strings.size())
                    failWith("string " + std::to_string(index) + " of " + std::to_string(m_s.strings.size()));
                return m_s.strings[index - 1u];
            }

            // xui.py _value()
            Value value(std::string_view name, Type type, bool indexed, bool readCount = true)
            {
                Value v;
                v.type = type;
                if (indexed && readCount)
                {
                    v.indexed = true;
                    const uint32_t n = u8();
                    for (uint32_t i = 0u; i < n; ++i)
                        v.items.push_back(value(name, type, false));
                    return v;
                }
                switch (type)
                {
                case Type::Bool:
                    v.b = u8() != 0u;
                    break;
                case Type::Int:
                    v.i = int32_t(u32());
                    break;
                case Type::Unsigned:
                    v.u = u32();
                    break;
                case Type::String:
                    v.s = string(u16());
                    break;
                case Type::Float:
                    v.f = bits(u32());
                    break;
                case Type::Vector:
                {
                    const uint32_t i = u32();
                    if (i >= m_s.vectors.size())
                        failWith("vector " + std::to_string(i) + " of " + std::to_string(m_s.vectors.size()));
                    v.v = {m_s.vectors[i][0], m_s.vectors[i][1], m_s.vectors[i][2], 0.0f};
                    break;
                }
                case Type::Quat:
                {
                    const uint32_t i = u32();
                    if (i >= m_s.quats.size())
                        failWith("quaternion " + std::to_string(i) + " of " + std::to_string(m_s.quats.size()));
                    v.v = m_s.quats[i];
                    break;
                }
                case Type::Colour:
                {
                    const uint8_t *p = take(4u); // A, R, G, B
                    v.colour = {p[1], p[2], p[3], p[0]};
                    break;
                }
                case Type::Custom:
                    v.u = u32();
                    if (!m_s.paths.count(v.u))
                        failWith("no path at CUST+" + std::to_string(v.u));
                    break;
                case Type::Object:
                {
                    const uint32_t count = u16();
                    (void)u8(); // the compound's depth
                    const std::span<const PropDef> defs = objectDefs(name);
                    auto values = std::make_shared<Properties>(masked(defs, (defs.size() + 7u) / 8u));
                    if (countOf(*values) != count)
                        failWith(std::string(name) + ": " + std::to_string(countOf(*values)) + " values, " +
                                 std::to_string(count) + " announced");
                    v.object = std::move(values);
                    break;
                }
                }
                return v;
            }

            // xui.py _masked(): the mask bytes (read last-first), then each marked property's value.
            Properties masked(std::span<const PropDef> defs, size_t nmasks)
            {
                std::vector<uint8_t> masks(nmasks);
                for (size_t i = 0u; i < nmasks; ++i)
                    masks[nmasks - 1u - i] = u8();
                Properties out;
                for (size_t i = 0u; i < nmasks; ++i)
                {
                    for (uint32_t j = 0u; j < 8u; ++j)
                    {
                        if (!(masks[i] & (1u << j)))
                            continue;
                        const size_t k = 8u * i + j;
                        if (k >= defs.size())
                            failWith("property " + std::to_string(k) + " of " + std::to_string(defs.size()));
                        out.push_back({std::string(defs[k].name), value(defs[k].name, defs[k].type, defs[k].indexed)});
                    }
                }
                return out;
            }

            // xui.py _element()
            Element element(int depth)
            {
                if (depth > kMaxDepth)
                    failWith("elements nested too deep");
                Element e;
                e.cls = string(u16());
                const uint8_t flags = u8();
                if (flags & 1u)
                {
                    const uint32_t count = u16();
                    for (const ClassDef *c : hierarchy(e.cls))
                    {
                        const uint8_t packed = u8();
                        if (packed == 0u)
                            continue;
                        Properties got;
                        try
                        {
                            got = masked(c->props, packed & 7u);
                        }
                        catch (const Failure &f)
                        {
                            failWith(e.cls + " '" + std::string(e.id()) + "' (class " + std::string(c->name) + ", at DATA+" +
                                     std::to_string(m_pos - m_dataStart) + "): " + f.message);
                        }
                        if (countOf(got) != size_t(packed >> 3) + 1u)
                            failWith(e.cls + " '" + std::string(e.id()) + "': " + std::string(c->name) + " gave " +
                                     std::to_string(countOf(got)) + " values, packed " + std::to_string(packed));
                        for (Property &p : got) // dict.update(): a name already there keeps its place
                        {
                            const auto same = std::find_if(e.props.begin(), e.props.end(),
                                                           [&](const Property &q) { return q.name == p.name; });
                            if (same != e.props.end())
                                same->value = std::move(p.value);
                            else
                                e.props.push_back(std::move(p));
                        }
                    }
                    if (countOf(e.props) != count)
                        failWith(e.cls + " '" + std::string(e.id()) + "': " + std::to_string(countOf(e.props)) +
                                 " values, " + std::to_string(count) + " announced");
                }
                if (flags & 2u)
                {
                    const uint32_t n = u32();
                    for (uint32_t i = 0u; i < n; ++i)
                        e.children.push_back(element(depth + 1));
                }
                if (flags & 4u)
                {
                    const uint32_t n = u32();
                    for (uint32_t i = 0u; i < n; ++i)
                    {
                        NamedFrame f;
                        const uint16_t name = u16();
                        f.frame = u32();
                        f.command = u8();
                        const int16_t target = int16_t(u16());
                        f.name = string(name);
                        f.target = target > 0 ? string(uint32_t(target)) : std::string();
                        e.frames.push_back(std::move(f));
                    }
                    if (!e.children.empty())
                    {
                        const uint32_t timelines = u32();
                        for (uint32_t i = 0u; i < timelines; ++i)
                            e.timelines.push_back(timeline(e));
                    }
                }
                return e;
            }

            // The first element of the owner's subtree but the owner itself, depth first, with that Id.
            static const Element *descendant(const Element &owner, std::string_view id)
            {
                for (const Element &c : owner.children)
                {
                    if (c.id() == id)
                        return &c;
                    if (const Element *found = descendant(c, id))
                        return found;
                }
                return nullptr;
            }

            // xui.py _timeline()
            Timeline timeline(const Element &owner)
            {
                const std::string &targetId = string(u16());
                Timeline t;
                t.target = descendant(owner, targetId);
                if (!t.target)
                    failWith("timeline of '" + std::string(owner.id()) + "': no element '" + targetId + "'");
                std::vector<const ClassDef *> chain = hierarchy(t.target->cls);
                std::reverse(chain.begin(), chain.end()); // the element's class first
                const uint32_t count = u32();
                for (uint32_t i = 0u; i < count; ++i)
                {
                    const uint8_t packed = u8(), ci = u8();
                    const uint32_t depth = packed & 0x7Fu;
                    TimelineProperty p;
                    p.indexed = (packed & 0x80u) != 0u;
                    if (ci >= chain.size())
                        failWith("timeline of '" + targetId + "': class " + std::to_string(ci) + " of " +
                                 std::to_string(chain.size()));
                    std::span<const PropDef> defs = chain[ci]->props;
                    for (uint32_t level = 0u; level < std::max(depth, 1u); ++level)
                    {
                        const uint32_t k = depth ? u8() : 0u;
                        if (k >= defs.size())
                            failWith("timeline of '" + targetId + "': property " + std::to_string(k) + " of " +
                                     std::to_string(defs.size()));
                        const PropDef &d = defs[k];
                        if (!p.path.empty())
                            p.path += '.';
                        p.path += d.name;
                        p.type = d.type;
                        if (level + 1u < depth)
                        {
                            if (d.type != Type::Object)
                                failWith("timeline of '" + targetId + "': " + std::string(d.name) + " is no compound");
                            defs = objectDefs(d.name);
                        }
                    }
                    if (p.indexed)
                        p.slot = int32_t(u32());
                    t.properties.push_back(std::move(p));
                }
                const uint32_t keys = u32();
                for (uint32_t i = 0u; i < keys; ++i)
                {
                    Keyframe k;
                    k.frame = u32();
                    k.interpolation = u8();
                    k.easeIn = u8();
                    k.easeOut = u8();
                    k.easeScale = u8();
                    for (const TimelineProperty &p : t.properties)
                    {
                        const size_t dot = p.path.rfind('.');
                        const std::string_view last = dot == std::string::npos ? std::string_view(p.path)
                                                                               : std::string_view(p.path).substr(dot + 1u);
                        k.values.push_back(value(last, p.type, false, false));
                    }
                    t.keys.push_back(std::move(k));
                }
                return t;
            }
        };

        // The `txui` record's XUIB: the pointer at the record's +8 (ttl.py _pointer(): the last relocation of that word).
        bool sceneBlob(const toshi::Container &c, const toshi::Symbol &s, std::span<const uint8_t> &out, std::string &error)
        {
            uint32_t value = 0u;
            const uint64_t at = uint64_t(s.offset) + 8u;
            if (s.section >= c.sections.size() || at + 4u > c.sections[s.section].bytes.size())
                return error = "damaged scene record", false;
            const uint8_t *p = c.sections[s.section].bytes.data() + at;
            value = uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
            bool found = false;
            uint16_t to = 0u;
            for (const toshi::Relocation &r : c.relocations)
            {
                if (r.from == s.section && r.offset == at)
                {
                    found = true;
                    to = r.to;
                }
            }
            if (!found || to >= c.sections.size())
                return error = "damaged scene record", false;
            const std::span<const uint8_t> target = c.sections[to].bytes;
            out = value < target.size() ? target.subspan(value) : std::span<const uint8_t>();
            return true;
        }
    }

    const Value *find(const Properties &properties, std::string_view name)
    {
        for (const Property &p : properties)
        {
            if (p.name == name)
                return &p.value;
        }
        return nullptr;
    }

    std::vector<std::array<double, 2>> Path::polygon(int steps, bool closed) const
    {
        std::vector<std::array<double, 2>> out;
        const size_t count = points.size();
        if (count == 0u || steps <= 0)
            return out;
        const size_t n = closed ? count : count - 1u;
        out.reserve(n * size_t(steps) + 1u);
        for (size_t j = 0u; j < n; ++j)
        {
            const PathPoint &p = points[j], &q = points[(j + 1u) % count];
            const double ax = p.x, ay = p.y, bx = p.outX, by = p.outY, cx = q.inX, cy = q.inY, ex = q.x, ey = q.y;
            for (int k = 0; k < steps; ++k)
            {
                const double t = double(k) / steps, u = 1.0 - t;
                out.push_back({u * u * u * ax + 3.0 * u * u * t * bx + 3.0 * u * t * t * cx + t * t * t * ex,
                               u * u * u * ay + 3.0 * u * u * t * by + 3.0 * u * t * t * cy + t * t * t * ey});
            }
        }
        if (!closed)
            out.push_back({points.back().x, points.back().y});
        return out;
    }

    std::string_view Element::id() const
    {
        const Value *v = prop("Id");
        return v && v->type == Type::String ? std::string_view(v->s) : std::string_view();
    }

    const Element *Element::find(std::string_view elementId) const
    {
        if (id() == elementId)
            return this;
        for (const Element &c : children)
        {
            if (const Element *found = c.find(elementId))
                return found;
        }
        return nullptr;
    }

    int64_t Element::namedFrame(std::string_view name) const
    {
        int64_t frame = -1;
        for (const NamedFrame &f : frames) // the last of a name wins (the frames read into a dict)
        {
            if (f.name == name)
                frame = f.frame;
        }
        return frame;
    }

    const Path *Scene::path(uint32_t offset) const
    {
        const auto found = paths.find(offset);
        return found == paths.end() ? nullptr : &found->second;
    }

    bool parseScene(std::span<const uint8_t> blob, Scene &out, std::string &error)
    {
        Scene scene;
        try
        {
            Parser(blob, scene).run();
        }
        catch (const Failure &f)
        {
            error = f.message;
            return false;
        }
        out = std::move(scene);
        return true;
    }

    bool parseSceneFile(std::span<const uint8_t> file, Scene &out, std::string &error)
    {
        toshi::Container c;
        std::vector<toshi::Symbol> symbols;
        if (!toshi::parseContainer(file, c, error))
            return false;
        if (!c.hasSymbols || !toshi::parseSymbols(c, symbols, error))
            return error = "no scene record", false;
        for (const toshi::Symbol &s : symbols)
        {
            if (s.name != "txui")
                continue;
            std::span<const uint8_t> blob;
            return sceneBlob(c, s, blob, error) && parseScene(blob, out, error);
        }
        error = "no scene record";
        return false;
    }

    bool hasScene(std::span<const uint8_t> file)
    {
        toshi::Container c;
        std::vector<toshi::Symbol> symbols;
        std::string error;
        if (!toshi::parseContainer(file, c, error) || !c.hasSymbols || !toshi::parseSymbols(c, symbols, error))
            return false;
        return std::any_of(symbols.begin(), symbols.end(), [](const toshi::Symbol &s) { return s.name == "txui"; });
    }
}
