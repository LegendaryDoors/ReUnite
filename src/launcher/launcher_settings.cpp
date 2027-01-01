// ReUnite, GPL-3.0. See launcher_settings.h.
#include "launcher/launcher_settings.h"

#include "data_dir.h"
#include "settings.h"

#include "runtime/ps2_input_options.h"

// Only for the key and mouse button codes, which the runtime's bindings use too (ps2_host_input.cpp).
#include "raylib.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <system_error>

namespace reunite::launcher
{
    namespace
    {
        std::string trim(std::string_view text)
        {
            const size_t begin = text.find_first_not_of(" \t\r");
            const size_t end = text.find_last_not_of(" \t\r");
            return begin == std::string_view::npos ? std::string() : std::string(text.substr(begin, end - begin + 1));
        }

        std::string lower(std::string_view text)
        {
            std::string out(text);
            for (char &c : out)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return out;
        }

        std::vector<std::string> split(std::string_view text, char separator)
        {
            std::vector<std::string> parts;
            size_t begin = 0u;
            while (begin <= text.size())
            {
                const size_t end = std::min(text.find(separator, begin), text.size());
                if (std::string part = trim(text.substr(begin, end - begin)); !part.empty())
                    parts.push_back(std::move(part));
                begin = end + 1u;
            }
            return parts;
        }

        // ---- One line of an .ini, read as src/settings.cpp reads it ------------------------------------------------

        struct ParsedLine
        {
            enum Kind
            {
                Other, // blank, comment, or a line without '='
                Section,
                Entry,
                Off // "#Key=value": an option shown but off (settings.cpp counts it as present)
            } kind = Other;
            std::string section; // Section: the name, lower case, trimmed
            std::string key;     // Entry / Off: as written, trimmed
            std::string value;   // trimmed
            size_t valueBegin = 0u, valueEnd = 0u; // Entry: where the value is in the raw line
        };

        ParsedLine parseLine(const std::string &raw)
        {
            ParsedLine parsed;
            const std::string text = trim(raw);
            if (text.empty())
                return parsed;
            if (text[0] == '#' || text[0] == ';')
            {
                if (text.size() > 1u && text[0] == '#' && text.find('=') != std::string::npos && text.find(' ') > text.find('='))
                {
                    const std::string inner = text.substr(1);
                    const size_t equals = inner.find('=');
                    std::string key = trim(inner.substr(0, equals));
                    if (!key.empty() && inner.front() != '[')
                    {
                        parsed.kind = ParsedLine::Off;
                        parsed.key = std::move(key);
                        parsed.value = trim(inner.substr(equals + 1));
                    }
                }
                return parsed;
            }
            if (text.front() == '[' && text.back() == ']')
            {
                parsed.kind = ParsedLine::Section;
                parsed.section = lower(trim(text.substr(1, text.size() - 2)));
                return parsed;
            }
            const size_t equals = raw.find('=');
            if (equals == std::string::npos)
                return parsed;
            std::string key = trim(raw.substr(0, equals));
            if (key.empty())
                return parsed;
            parsed.kind = ParsedLine::Entry;
            parsed.key = std::move(key);
            parsed.value = trim(raw.substr(equals + 1));
            if (parsed.value.empty())
                parsed.valueBegin = parsed.valueEnd = raw.size(); // "Iso=" -> "Iso=<value>", "Key = " -> "Key = <value>"
            else
            {
                parsed.valueBegin = raw.find_first_not_of(" \t", equals + 1);
                parsed.valueEnd = raw.find_last_not_of(" \t\r") + 1;
            }
            return parsed;
        }

        bool sameKey(std::string_view a, std::string_view b)
        {
            return lower(a) == lower(b);
        }
    }

    // ---- IniFile ----------------------------------------------------------------------------------------------------

    bool IniFile::load(const std::filesystem::path &path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            setText({});
            return false;
        }
        std::ostringstream content;
        content << file.rdbuf();
        setText(content.str());
        return true;
    }

    void IniFile::setText(std::string text)
    {
        m_lines.clear();
        m_bom.clear();
        m_dirty = true;
        if (text.rfind("\xEF\xBB\xBF", 0) == 0)
        {
            m_bom = text.substr(0, 3);
            text.erase(0, 3);
        }
        size_t begin = 0u;
        while (begin < text.size())
        {
            const size_t newline = text.find('\n', begin);
            if (newline == std::string::npos)
            {
                m_lines.push_back({text.substr(begin), ""});
                break;
            }
            const bool crlf = newline > begin && text[newline - 1] == '\r';
            m_lines.push_back({text.substr(begin, newline - begin - (crlf ? 1u : 0u)), crlf ? "\r\n" : "\n"});
            begin = newline + 1u;
        }
        m_saved = this->text();
    }

    std::string IniFile::text() const
    {
        std::string out = m_bom;
        for (const Line &line : m_lines)
            out += line.text + line.eol;
        return out;
    }

    bool IniFile::changed() const
    {
        return text() != m_saved;
    }

    bool IniFile::save(const std::filesystem::path &path)
    {
        std::error_code error;
        const std::string content = text();
        if (content == m_saved && std::filesystem::exists(path, error))
            return true;
        // A temporary file in the same folder, then a rename over the old one (MoveFileExW with REPLACE_EXISTING on
        // Windows, rename(2) elsewhere): a crash or a full disk never leaves a half-written settings file.
        std::filesystem::path temporary = path;
        temporary += ".tmp";
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            out << content;
            out.close();
            if (!out)
            {
                std::filesystem::remove(temporary, error);
                std::fprintf(stderr, "[launcher] cannot write %s\n", temporary.string().c_str());
                return false;
            }
        }
        std::filesystem::rename(temporary, path, error);
        if (error)
        {
            std::fprintf(stderr, "[launcher] cannot replace %s: %s\n", path.string().c_str(), error.message().c_str());
            std::filesystem::remove(temporary, error);
            return false;
        }
        m_saved = content;
        return true;
    }

    const std::vector<IniFile::Parsed> &IniFile::parsed() const
    {
        if (!m_dirty)
            return m_parsed;
        m_parsed.assign(m_lines.size(), Parsed{});
        std::string current;
        for (size_t i = 0; i < m_lines.size(); ++i)
        {
            const ParsedLine line = parseLine(m_lines[i].text);
            Parsed &out = m_parsed[i];
            out.kind = line.kind;
            if (line.kind == ParsedLine::Section)
                current = line.section;
            out.section = current;
            out.key = lower(line.key);
            out.value = line.value;
        }
        m_dirty = false;
        return m_parsed;
    }

    bool IniFile::hasSection(std::string_view section) const
    {
        const std::string wanted = lower(trim(section));
        for (const Parsed &line : parsed())
            if (line.kind == ParsedLine::Section && line.section == wanted)
                return true;
        return false;
    }

    std::vector<std::string> IniFile::sections() const
    {
        std::vector<std::string> names;
        for (const Parsed &line : parsed())
            if (line.kind == ParsedLine::Section && std::find(names.begin(), names.end(), line.section) == names.end())
                names.push_back(line.section);
        return names;
    }

    std::optional<std::string> IniFile::get(std::string_view section, std::string_view key) const
    {
        const std::string wantedSection = lower(trim(section));
        const std::string wantedKey = lower(trim(key));
        for (const Parsed &line : parsed())
            if (line.kind == ParsedLine::Entry && line.section == wantedSection && line.key == wantedKey)
                return line.value;
        return std::nullopt;
    }

    std::vector<std::string> IniFile::values(std::string_view section, std::string_view key) const
    {
        const std::string wantedSection = lower(trim(section));
        const std::string wantedKey = lower(trim(key));
        std::vector<std::string> out;
        for (const Parsed &line : parsed())
            if (line.kind == ParsedLine::Entry && line.section == wantedSection && line.key == wantedKey)
                out.push_back(line.value);
        return out;
    }

    std::string IniFile::separator() const
    {
        // The file's own style: config.ini writes "Key=value", controls.ini (PCSX2's) "Key = value".
        const std::vector<Parsed> &lines = parsed();
        for (size_t i = 0; i < lines.size(); ++i)
            if (lines[i].kind == ParsedLine::Entry)
            {
                const std::string &text = m_lines[i].text;
                const size_t equals = text.find('=');
                return equals > 0u && (text[equals - 1] == ' ' || text[equals - 1] == '\t') ? " = " : "=";
            }
        return "=";
    }

    std::string IniFile::newline() const
    {
        for (const Line &line : m_lines)
            if (!line.eol.empty())
                return line.eol;
        return "\n";
    }

    void IniFile::insertLine(size_t at, std::string text)
    {
        const std::string eol = newline();
        m_dirty = true;
        if (at >= m_lines.size())
        {
            // At the end: a last line without a line ending keeps that shape.
            if (!m_lines.empty() && m_lines.back().eol.empty())
            {
                m_lines.back().eol = eol;
                m_lines.push_back({std::move(text), ""});
            }
            else
                m_lines.push_back({std::move(text), eol});
            return;
        }
        m_lines.insert(m_lines.begin() + static_cast<std::ptrdiff_t>(at), Line{std::move(text), eol});
    }

    // Where a new setting of the section goes: after the last setting (or "#Key=value") of the section's first
    // occurrence, else right after its header. `found` false: the file has no such section.
    size_t IniFile::insertionPoint(std::string_view section, bool &found) const
    {
        const std::string wanted = lower(trim(section));
        const std::vector<Parsed> &lines = parsed();
        found = false;
        size_t at = 0u;
        for (size_t i = 0; i < lines.size(); ++i)
        {
            if (lines[i].kind == ParsedLine::Section)
            {
                if (found)
                    break; // the end of the section's first occurrence
                if (lines[i].section == wanted)
                {
                    found = true;
                    at = i + 1u;
                }
            }
            else if (found && (lines[i].kind == ParsedLine::Entry || lines[i].kind == ParsedLine::Off))
                at = i + 1u;
        }
        return at;
    }

    namespace
    {
        // The raw line with its value replaced, its key, spacing and anything after the value kept.
        std::string withValue(const std::string &raw, std::string_view value)
        {
            const ParsedLine line = parseLine(raw);
            return raw.substr(0, line.valueBegin) + std::string(value) + raw.substr(line.valueEnd);
        }
    }

    void IniFile::set(std::string_view section, std::string_view key, std::string_view value)
    {
        const std::string wantedSection = lower(trim(section));
        const std::string wantedKey = lower(trim(key));
        const std::vector<Parsed> &lines = parsed();
        size_t entryLine = lines.size(), offLine = lines.size();
        for (size_t i = 0; i < lines.size() && entryLine == lines.size(); ++i)
        {
            if (lines[i].section != wantedSection || lines[i].key != wantedKey)
                continue;
            if (lines[i].kind == ParsedLine::Entry)
                entryLine = i;
            else if (lines[i].kind == ParsedLine::Off && offLine == lines.size())
                offLine = i;
        }
        if (entryLine < m_lines.size())
        {
            m_lines[entryLine].text = withValue(m_lines[entryLine].text, value);
            m_dirty = true;
            return;
        }
        if (offLine < m_lines.size())
        {
            // "#PS2X_SHOW_FPS=0" -> "PS2X_SHOW_FPS=<value>": the option turned on where the file shows it.
            std::string &text = m_lines[offLine].text;
            text.erase(text.find('#'), 1u);
            text = withValue(text, value);
            m_dirty = true;
            return;
        }
        bool found = false;
        const size_t at = insertionPoint(section, found);
        if (found)
            insertLine(at, std::string(trim(key)) + separator() + std::string(value));
        else
            appendSection(trim(section), {{std::string(trim(key)), std::string(value)}});
    }

    void IniFile::setValues(std::string_view section, std::string_view key, const std::vector<std::string> &values)
    {
        const std::string wantedSection = lower(trim(section));
        const std::string wantedKey = lower(trim(key));
        std::vector<size_t> lines;
        {
            const std::vector<Parsed> &all = parsed();
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].kind == ParsedLine::Entry && all[i].section == wantedSection && all[i].key == wantedKey)
                    lines.push_back(i);
        }
        const size_t kept = std::min(lines.size(), values.size());
        for (size_t i = 0; i < kept; ++i)
            m_lines[lines[i]].text = withValue(m_lines[lines[i]].text, values[i]);
        m_dirty = true;
        if (values.size() < lines.size())
        {
            for (size_t i = lines.size(); i-- > values.size();)
                m_lines.erase(m_lines.begin() + static_cast<std::ptrdiff_t>(lines[i]));
            return;
        }
        if (values.size() == lines.size())
            return;
        size_t at = 0u;
        std::string prefix; // a new line copies the key's spelling and spacing from its last line
        if (!lines.empty())
        {
            at = lines.back() + 1u;
            const std::string &last = m_lines[lines.back()].text;
            const ParsedLine parsedLast = parseLine(last);
            prefix = parsedLast.value.empty() ? std::string(trim(key)) + separator() : last.substr(0, parsedLast.valueBegin);
        }
        else
        {
            bool found = false;
            at = insertionPoint(section, found);
            prefix = std::string(trim(key)) + separator();
            if (!found)
            {
                std::vector<std::pair<std::string, std::string>> entries;
                for (const std::string &value : values)
                    entries.emplace_back(std::string(trim(key)), value);
                appendSection(trim(section), entries);
                return;
            }
        }
        for (size_t i = lines.size(); i < values.size(); ++i)
            insertLine(at++, prefix + values[i]);
    }

    void IniFile::appendSection(std::string_view name, const std::vector<std::pair<std::string, std::string>> &entries)
    {
        const std::string sep = separator();
        if (!m_lines.empty() && !trim(m_lines.back().text).empty())
            insertLine(m_lines.size(), "");
        insertLine(m_lines.size(), "[" + std::string(name) + "]");
        for (const auto &[key, value] : entries)
            insertLine(m_lines.size(), key + sep + value);
    }

    // ---- Bindings (the runtime's syntax: ps2_host_input.cpp parseElement / elementName, mirrored) ----------------------

    namespace
    {
        enum class Source
        {
            Keyboard,
            Pointer,
            Wheel,
            PadButton,
            PadAxis
        };

        struct Element
        {
            Source source = Source::Keyboard;
            int device = 0;
            int code = 0;
            int sign = 1; // PadAxis, Wheel: +1 = the positive half (wheel up / right), -1 = the negative half
            bool operator==(const Element &) const = default;
        };

        constexpr int kAnyShift = -1;
        constexpr int kAnyControl = -2;
        constexpr int kAnyAlt = -3;
        constexpr int kMaxDevices = 16;  // ps2_host_gamepads::kMaxDevices
        constexpr int kMouseButtons = 8; // Button1-Button8

        struct KeyName
        {
            std::string_view name; // PCSX2's (ps2_host_input.cpp kKeyNames, same order: the first name of a code wins)
            int code;
            std::string_view cap; // the keycap's label
        };
        constexpr std::array<KeyName, 43> kKeyNames{{
            {"Escape", KEY_ESCAPE, "Esc"}, {"Tab", KEY_TAB, "Tab"}, {"Backspace", KEY_BACKSPACE, "Backspace"},
            {"Return", KEY_ENTER, "Enter"}, {"Keypad+Enter", KEY_KP_ENTER, "Num Enter"}, {"Insert", KEY_INSERT, "Ins"},
            {"Delete", KEY_DELETE, "Del"}, {"Pause", KEY_PAUSE, "Pause"}, {"Home", KEY_HOME, "Home"},
            {"End", KEY_END, "End"}, {"Left", KEY_LEFT, "Left"}, {"Up", KEY_UP, "Up"}, {"Right", KEY_RIGHT, "Right"},
            {"Down", KEY_DOWN, "Down"}, {"PageUp", KEY_PAGE_UP, "PgUp"}, {"PageDown", KEY_PAGE_DOWN, "PgDn"},
            {"Shift", kAnyShift, "Shift"}, {"Control", kAnyControl, "Ctrl"}, {"Alt", kAnyAlt, "Alt"},
            {"CapsLock", KEY_CAPS_LOCK, "Caps"}, {"Space", KEY_SPACE, "Space"}, {"Comma", KEY_COMMA, ","},
            {"Minus", KEY_MINUS, "-"}, {"Period", KEY_PERIOD, "."}, {"Slash", KEY_SLASH, "/"},
            {"Semicolon", KEY_SEMICOLON, ";"}, {"Equal", KEY_EQUAL, "="}, {"BracketLeft", KEY_LEFT_BRACKET, "["},
            {"Backslash", KEY_BACKSLASH, "\\"}, {"BracketRight", KEY_RIGHT_BRACKET, "]"},
            {"Apostrophe", KEY_APOSTROPHE, "'"}, {"QuoteLeft", KEY_GRAVE, "`"}, {"LeftShift", KEY_LEFT_SHIFT, "L Shift"},
            {"RightShift", KEY_RIGHT_SHIFT, "R Shift"}, {"LeftControl", KEY_LEFT_CONTROL, "L Ctrl"},
            {"RightControl", KEY_RIGHT_CONTROL, "R Ctrl"}, {"LeftAlt", KEY_LEFT_ALT, "L Alt"},
            {"RightAlt", KEY_RIGHT_ALT, "R Alt"}, {"NumLock", KEY_NUM_LOCK, "Num Lock"},
            {"ScrollLock", KEY_SCROLL_LOCK, "Scroll Lock"}, {"Print", KEY_PRINT_SCREEN, "PrtSc"},
            {"Menu", KEY_KB_MENU, "Menu"}, {"Enter", KEY_KP_ENTER, "Num Enter"},
        }};

        // SDL's element names as PCSX2 writes them, in SDL_GamepadButton / SDL_GamepadAxis order (ps2_host_input.cpp).
        constexpr std::array<std::string_view, 21> kSdlButtonNames{
            "FaceSouth", "FaceEast", "FaceWest", "FaceNorth", "Back", "Guide", "Start", "LeftStick", "RightStick",
            "LeftShoulder", "RightShoulder", "DPadUp", "DPadDown", "DPadLeft", "DPadRight", "Misc1", "Paddle1",
            "Paddle2", "Paddle3", "Paddle4", "Touchpad"};
        constexpr std::array<std::string_view, 6> kSdlAxisNames{"LeftX", "LeftY", "RightX", "RightY", "LeftTrigger", "RightTrigger"};
        enum SdlButton
        {
            South,
            East,
            West,
            North,
            Back,
            Guide,
            Start,
            LeftStick,
            RightStick,
            LeftShoulder,
            RightShoulder,
            DPadUp,
            DPadDown,
            DPadLeft,
            DPadRight,
        };
        enum SdlAxis
        {
            LeftX,
            LeftY,
            RightX,
            RightY,
            LeftTrigger,
            RightTrigger
        };

        std::optional<int> keyCode(std::string_view name)
        {
            const std::string key = lower(name);
            if (key.size() == 1u && key[0] >= 'a' && key[0] <= 'z')
                return KEY_A + (key[0] - 'a');
            if (key.size() == 1u && key[0] >= '0' && key[0] <= '9')
                return KEY_ZERO + (key[0] - '0');
            if (key.size() >= 2u && key[0] == 'f' && std::isdigit(static_cast<unsigned char>(key[1])))
            {
                const int number = std::atoi(key.c_str() + 1);
                if (number >= 1 && number <= 12)
                    return KEY_F1 + number - 1;
            }
            if (key.size() == 8u && key.rfind("keypad+", 0) == 0 && key[7] >= '0' && key[7] <= '9')
                return KEY_KP_0 + (key[7] - '0');
            for (const KeyName &entry : kKeyNames)
                if (key == lower(entry.name))
                    return entry.code;
            return std::nullopt;
        }

        // A key's PCSX2 name ("" for a key the runtime's keyCode cannot read back: no binding for it).
        std::string keyName(int code)
        {
            if (code >= KEY_A && code <= KEY_Z)
                return std::string(1, static_cast<char>('A' + (code - KEY_A)));
            if (code >= KEY_ZERO && code <= KEY_NINE)
                return std::string(1, static_cast<char>('0' + (code - KEY_ZERO)));
            if (code >= KEY_F1 && code <= KEY_F12)
                return "F" + std::to_string(code - KEY_F1 + 1);
            if (code >= KEY_KP_0 && code <= KEY_KP_9)
                return "Keypad+" + std::to_string(code - KEY_KP_0);
            for (const KeyName &entry : kKeyNames)
                if (entry.code == code)
                    return std::string(entry.name);
            return {};
        }

        std::optional<Element> parseElement(std::string_view text)
        {
            const std::string trimmed = trim(text);
            const size_t slash = trimmed.find('/');
            if (slash == std::string::npos)
                return std::nullopt;
            const std::string source = lower(trimmed.substr(0, slash));
            std::string name = trimmed.substr(slash + 1u);
            Element element;
            if (source == "keyboard")
            {
                const auto code = keyCode(name);
                if (!code)
                    return std::nullopt;
                element.code = *code;
                return element;
            }
            if (source.rfind("pointer", 0) == 0)
            {
                const std::string button = lower(name);
                if (button.size() == 7u && button.rfind("wheel", 0) == 0 && (button[5] == 'x' || button[5] == 'y') &&
                    (button[6] == '+' || button[6] == '-'))
                {
                    element.source = Source::Wheel;
                    element.code = button[5] == 'x' ? 0 : 1;
                    element.sign = button[6] == '+' ? 1 : -1;
                    return element;
                }
                element.source = Source::Pointer;
                if (button == "leftbutton")
                    element.code = MOUSE_BUTTON_LEFT;
                else if (button == "rightbutton")
                    element.code = MOUSE_BUTTON_RIGHT;
                else if (button == "middlebutton")
                    element.code = MOUSE_BUTTON_MIDDLE;
                else if (button.size() == 7u && button.rfind("button", 0) == 0 && button[6] >= '1' &&
                         button[6] < static_cast<char>('1' + kMouseButtons))
                    element.code = button[6] - '1';
                else
                    return std::nullopt;
                return element;
            }
            if (source.rfind("sdl-", 0) != 0)
                return std::nullopt;
            element.device = std::atoi(source.c_str() + 4);
            if (element.device < 0 || element.device >= kMaxDevices)
                return std::nullopt;
            if (!name.empty() && (name[0] == '+' || name[0] == '-'))
            {
                element.source = Source::PadAxis;
                element.sign = name[0] == '-' ? -1 : 1;
                const std::string axis = lower(name.substr(1));
                for (size_t i = 0; i < kSdlAxisNames.size(); ++i)
                    if (axis == lower(kSdlAxisNames[i]))
                    {
                        element.code = static_cast<int>(i);
                        return element;
                    }
                return std::nullopt;
            }
            element.source = Source::PadButton;
            for (size_t i = 0; i < kSdlButtonNames.size(); ++i)
                if (lower(name) == lower(kSdlButtonNames[i]))
                {
                    element.code = static_cast<int>(i);
                    return element;
                }
            return std::nullopt;
        }

        std::string elementName(const Element &element)
        {
            switch (element.source)
            {
            case Source::Keyboard:
                return "Keyboard/" + keyName(element.code);
            case Source::Pointer:
                if (element.code == MOUSE_BUTTON_LEFT)
                    return "Pointer-0/LeftButton";
                if (element.code == MOUSE_BUTTON_RIGHT)
                    return "Pointer-0/RightButton";
                if (element.code == MOUSE_BUTTON_MIDDLE)
                    return "Pointer-0/MiddleButton";
                return "Pointer-0/Button" + std::to_string(element.code + 1);
            case Source::Wheel:
                return std::string("Pointer-0/Wheel") + (element.code == 0 ? "X" : "Y") + (element.sign > 0 ? "+" : "-");
            case Source::PadButton:
                return "SDL-" + std::to_string(element.device) + "/" + std::string(kSdlButtonNames[static_cast<size_t>(element.code)]);
            case Source::PadAxis:
                return "SDL-" + std::to_string(element.device) + "/" + (element.sign < 0 ? "-" : "+") +
                       std::string(kSdlAxisNames[static_cast<size_t>(element.code)]);
            }
            return {};
        }

        BindingKind kindOf(const Element &element)
        {
            switch (element.source)
            {
            case Source::Keyboard:
                return BindingKind::Keyboard;
            case Source::Pointer:
            case Source::Wheel:
                return BindingKind::Mouse;
            default:
                return BindingKind::Controller;
            }
        }

        // A chord of the file ("Keyboard/J", "Keyboard/Shift & Keyboard/J"): its one element, if it has exactly one.
        std::optional<Element> single(std::string_view chord)
        {
            if (chord.find('&') != std::string_view::npos)
                return std::nullopt;
            return parseElement(chord);
        }

        bool isControllerChord(std::string_view chord)
        {
            for (const std::string &part : split(chord, '&'))
                if (const auto element = parseElement(part); element && kindOf(*element) == BindingKind::Controller)
                    return true;
            return lower(chord).find("sdl-") != std::string::npos;
        }

        std::string elementLabel(const Element &element)
        {
            switch (element.source)
            {
            case Source::Keyboard:
            {
                if (element.code >= KEY_KP_0 && element.code <= KEY_KP_9)
                    return "Num " + std::to_string(element.code - KEY_KP_0);
                for (const KeyName &entry : kKeyNames)
                    if (entry.code == element.code)
                        return std::string(entry.cap);
                return keyName(element.code); // letters, digits, F1-F12
            }
            case Source::Pointer:
                if (element.code == MOUSE_BUTTON_LEFT)
                    return "LMB";
                if (element.code == MOUSE_BUTTON_RIGHT)
                    return "RMB";
                if (element.code == MOUSE_BUTTON_MIDDLE)
                    return "MMB";
                return "M" + std::to_string(element.code + 1);
            case Source::Wheel:
                return element.code == 1 ? (element.sign > 0 ? "Wheel Up" : "Wheel Down") : (element.sign > 0 ? "Wheel Right" : "Wheel Left");
            case Source::PadButton:
            {
                static constexpr std::array<std::string_view, 21> kLabels{
                    "Cross", "Circle", "Square", "Triangle", "Select", "Guide", "Start", "L3", "R3", "L1", "R1",
                    "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right", "Misc", "P1", "P2", "P3", "P4", "Touchpad"};
                return std::string(kLabels[static_cast<size_t>(element.code)]);
            }
            case Source::PadAxis:
            {
                static constexpr std::array<std::string_view, 4> kSticks{"L Stick", "L Stick", "R Stick", "R Stick"};
                if (element.code == LeftTrigger || element.code == RightTrigger)
                    return std::string(element.code == LeftTrigger ? "L2" : "R2") + (element.sign < 0 ? " Released" : "");
                const bool vertical = element.code == LeftY || element.code == RightY;
                const char *direction = vertical ? (element.sign < 0 ? " Up" : " Down") : (element.sign < 0 ? " Left" : " Right");
                return std::string(kSticks[static_cast<size_t>(element.code)]) + direction;
            }
            }
            return {};
        }

        std::string chordLabel(std::string_view chord)
        {
            std::string label;
            for (const std::string &part : split(chord, '&'))
            {
                const auto element = parseElement(part);
                label += (label.empty() ? "" : "+") + (element ? elementLabel(*element) : part);
            }
            return label;
        }

        // The game font's button symbols (ENG.TRB's hints carry them as these code units).
        constexpr char16_t kGlyphCross = 0x0163u;
        constexpr char16_t kGlyphSquare = 0x0164u;
        constexpr char16_t kGlyphTriangle = 0x0165u;
        constexpr char16_t kGlyphCircle = 0x0166u;
        constexpr char16_t kGlyphDpad = 0x0171u;
        constexpr char16_t kGlyphR2 = 0x0172u;
        constexpr char16_t kGlyphL2 = 0x0177u;
        constexpr char16_t kGlyphR1 = 0x0178u;
        constexpr char16_t kGlyphSelect = 0x017Cu; // not in every game's font

        PadSymbol symbolOf(const Element &element)
        {
            PadSymbol symbol;
            if (element.source == Source::PadButton)
            {
                switch (element.code)
                {
                case Back:
                    symbol.optional = kGlyphSelect;
                    break;
                case South:
                    symbol.glyph = kGlyphCross;
                    break;
                case West:
                    symbol.glyph = kGlyphSquare;
                    break;
                case North:
                    symbol.glyph = kGlyphTriangle;
                    break;
                case East:
                    symbol.glyph = kGlyphCircle;
                    break;
                case RightShoulder:
                    symbol.glyph = kGlyphR1;
                    break;
                default:
                    break;
                }
            }
            else if (element.source == Source::PadAxis && element.sign > 0 && element.code == RightTrigger)
                symbol.glyph = kGlyphR2;
            else if (element.source == Source::PadAxis && element.sign > 0 && element.code == LeftTrigger)
                symbol.glyph = kGlyphL2;
            if (symbol.glyph == 0)
                symbol.pill = elementLabel(element);
            return symbol;
        }
    }

    std::string keyBinding(int raylibKey)
    {
        const std::string name = keyName(raylibKey);
        return name.empty() ? std::string() : "Keyboard/" + name;
    }

    std::string mouseButtonBinding(int raylibButton)
    {
        if (raylibButton < 0 || raylibButton >= kMouseButtons)
            return {};
        Element element;
        element.source = Source::Pointer;
        element.code = raylibButton;
        return elementName(element);
    }

    std::string wheelBinding(float dx, float dy)
    {
        if (dx == 0.0f && dy == 0.0f)
            return {};
        Element element;
        element.source = Source::Wheel;
        const bool vertical = std::abs(dy) >= std::abs(dx);
        element.code = vertical ? 1 : 0;
        element.sign = (vertical ? dy : dx) > 0.0f ? 1 : -1;
        return elementName(element);
    }

    std::string bindingLabel(std::string_view binding)
    {
        return trim(binding).empty() ? std::string() : chordLabel(binding);
    }

    BindingKind bindingKind(std::string_view binding)
    {
        const auto element = single(binding);
        return element ? kindOf(*element) : BindingKind::Unknown;
    }

    PadSymbol padSymbol(std::string_view binding)
    {
        if (const auto element = single(binding))
            return symbolOf(*element);
        return {0, bindingLabel(binding)};
    }

    std::string rejectReason(std::string_view binding)
    {
        if (binding.find('&') != std::string_view::npos || binding.find(';') != std::string_view::npos)
            return "Bind one key or button at a time.";
        const auto element = parseElement(binding);
        if (!element)
            return "ReUnite cannot use that key.";
        if (element->source == Source::Keyboard && element->code == KEY_ESCAPE)
            return "Escape is kept for going back. Default puts it back on Pause.";
        if (element->source == Source::Keyboard && ((element->code >= KEY_F1 && element->code <= KEY_F9) || element->code == KEY_F11))
            return "F1 to F9 and F11 are ReUnite's own keys.";
        if (element->source == Source::PadButton && element->code == Guide)
            return "The Guide button belongs to the system.";
        return {};
    }

    // ---- Config -----------------------------------------------------------------------------------------------------

    namespace
    {
        struct RowSpec
        {
            SettingId id;
            Page page;
            const char *label;
            const char *section;
            const char *key;
            const char *variable;
            bool wraps;
            const char *help;
        };
        // The help lines are for a player who does not know the jargon.
        constexpr RowSpec kRows[] = {
            {SettingId::Resolution, Page::Play, "RESOLUTION", "Video", "InternalResolution", "PS2X_GS_SCALE", false,
             "How sharp the game is drawn. Higher needs a stronger graphics card."},
            {SettingId::FrameRate, Page::Play, "FRAME RATE", "Gameplay", "FrameRate", "REUNITE_FRAME_RATE", false,
             "Higher is smoother if your PC keeps up. Menus and movies keep their own speed."},
            {SettingId::Widescreen, Page::Play, "WIDESCREEN", "Gameplay", "Widescreen", "REUNITE_WIDESCREEN", true,
             "Fills a wide screen and shows more at the sides. Off keeps the original 4:3 picture."},
            {SettingId::Fullscreen, Page::Play, "FULLSCREEN", "Video", "StartFullscreen", "REUNITE_START_FULLSCREEN", true,
             "Fills the whole screen. F11 switches between fullscreen and a window at any time."},
            {SettingId::HdTextures, Page::Play, "HD TEXTURES", "Video", "HDTextures", "PS2X_PCSX2_TEXTURES", true,
             "Uses the HD texture pack you installed: sharper surfaces, signs and text."},
            {SettingId::Renderer, Page::Picture, "RENDERER", "Video", "Renderer", "PS2X_PCSX2_RENDERER", true,
             "Leave this on DirectX 11. Try DirectX 12 only if the game stutters or shows glitches."},
            {SettingId::TextureFilter, Page::Picture, "TEXTURE FILTER", "Video", "AnisotropicFiltering", "PS2X_PCSX2_ANISOTROPY", false,
             "Keeps floors and walls sharp when you see them at an angle. 16X looks best."},
            {SettingId::Sharpening, Page::Picture, "SHARPENING", "Video", "Sharpening", "PS2X_PCSX2_CAS", false,
             "Sharpens the finished picture. Try it if the game looks a little soft."},
            {SettingId::TvLook, Page::Picture, "TV LOOK", "Video", "TVShader", "PS2X_PCSX2_TV_SHADER", true,
             "Makes the picture look like an old TV screen, with scanlines or other patterns."},
            {SettingId::Brightness, Page::Picture, "BRIGHTNESS", "Video", "Brightness", "PS2X_PCSX2_BRIGHTNESS", false,
             "Makes the whole picture lighter or darker. 50 leaves it as the game made it."},
            {SettingId::FpsCounter, Page::Picture, "FPS COUNTER", "Runtime", "PS2X_SHOW_FPS", "PS2X_SHOW_FPS", true,
             "Shows the frames per second in a corner. F3 turns it on or off while you play."},
            {SettingId::ButtonPrompts, Page::Controls, "BUTTON PROMPTS", "Gameplay", "ButtonPrompts", "REUNITE_BUTTON_PROMPTS", true,
             "Which button symbols the game shows. Auto follows the keys or pad you used last."},
            {SettingId::LevelSelect, Page::Play, "LEVEL SELECT", "Gameplay", "LevelSelect", "REUNITE_LEVEL_SELECT", true,
             "Adds Level Select to the main menu: play any level of the game straight away."},
            {SettingId::Extras, Page::Play, "EXTRAS", "Gameplay", "LevelSelect", "REUNITE_LEVEL_SELECT", true,
             "Levels: Level Select on the main menu. All: model and movie viewers and a console (the key left of 1) too."},
            {SettingId::ExtrasOnOff, Page::Play, "EXTRAS", "Gameplay", "Extras", "REUNITE_EXTRAS", true,
             "Adds what the developers left in the game to its Extras menu: a test level, a hidden note and more."},
        };
        constexpr const char *kNoTexturePackHelp = "No HD texture pack is installed. Press Enter to install one.";

        const RowSpec &specOf(SettingId id)
        {
            for (const RowSpec &spec : kRows)
                if (spec.id == id)
                    return spec;
            return kRows[0];
        }

        std::vector<Choice> onOff()
        {
            return {{"0", "OFF"}, {"1", "ON"}};
        }

        // The choices; for the ordered rows (`wraps` false) their values ascend by `order`.
        std::vector<Choice> choicesOf(SettingId id)
        {
            switch (id)
            {
            case SettingId::Resolution:
                // PCSX2's own names for its multipliers (FullscreenUI "2x Native (~720px/HD)" ...), the ones config.ini
                // lists; PCSX2 caps the scale at the graphics card's limit (12 on Direct3D 11 and 12).
                return {{"1", "NATIVE"}, {"2", "720P"}, {"3", "1080P"}, {"4", "1440P"}, {"6", "4K"}, {"8", "5K"}, {"12", "8K"}};
            case SettingId::FrameRate:
                // game_options.cpp takes 30 or 60..240; these are the common monitor refresh rates in that range.
                return {{"30", "30"}, {"60", "60"}, {"75", "75"}, {"90", "90"}, {"120", "120"},
                        {"144", "144"}, {"165", "165"}, {"180", "180"}, {"240", "240"}};
            case SettingId::Widescreen:
            case SettingId::Fullscreen:
            case SettingId::HdTextures:
            case SettingId::FpsCounter:
            case SettingId::LevelSelect:
            case SettingId::ExtrasOnOff:
                return onOff();
            case SettingId::Extras:
                return {{"0", "OFF"}, {"1", "LEVELS"}, {"2", "ALL"}};
            case SettingId::Renderer:
                return {{"D3D11", "DIRECTX 11"}, {"D3D12", "DIRECTX 12"}};
            case SettingId::TextureFilter:
                return {{"0", "OFF"}, {"2", "2X"}, {"4", "4X"}, {"8", "8X"}, {"16", "16X"}};
            case SettingId::Sharpening:
                // AMD CAS, sharpen only (CASMode 1); its strength 0..100 is ffx_cas.h's "sharpness" (0 = the least
                // ringing, 1 = the most), so LOW is CAS's own minimum, not none.
                return {{"0", "OFF"}, {"1:0", "LOW"}, {"1:50", "MEDIUM"}, {"1:100", "HIGH"}};
            case SettingId::TvLook:
                // PCSX2's TV shaders 0-5 (GSRenderer.cpp s_tv_shader_indices); 6 and 7 are supersampling, not a TV look.
                return {{"0", "NONE"}, {"1", "SCANLINES"}, {"2", "DIAGONAL"}, {"3", "TRIANGULAR"}, {"4", "WAVE"}, {"5", "CRT"}};
            case SettingId::Brightness:
            {
                // PCSX2's shade boost multiplies the colours by Brightness / 50 (shadeboost.fx): 25 = half, 75 = 1.5x.
                std::vector<Choice> choices;
                for (int value = 25; value <= 75; value += 5)
                    choices.push_back({std::to_string(value), std::to_string(value)});
                return choices;
            }
            case SettingId::ButtonPrompts:
            {
                std::vector<Choice> choices = {{"Auto", "AUTO"},     {"Keyboard", "KEYBOARD"}, {"Controller", "CONTROLLER"},
                                               {"PlayStation", "PLAYSTATION"}, {"Xbox", "XBOX"}, {"Nintendo", "NINTENDO"}};
                if (settings::gameCubeButtons()) // only a game whose fonts have them
                    choices.push_back({"GameCube", "GAMECUBE"});
                return choices;
            }
            }
            return {};
        }

        int clampedInt(const std::string &text, int fallback, int low, int high)
        {
            return std::clamp(text.empty() ? fallback : std::atoi(text.c_str()), low, high);
        }

        bool firstIsOne(const std::string &text)
        {
            return !text.empty() && text[0] == '1';
        }

        // Bridge.cpp's on/off options: atoi(value) != 0 (an empty line leaves PCSX2's default, off).
        bool nonZero(const std::string &text)
        {
            return !text.empty() && std::atoi(text.c_str()) != 0;
        }

        // A row's value as the program that reads it understands the raw text ("" = the line is empty, so the variable
        // is unset and the consumer's fallback applies), in the form of the row's choice values; `label` gets the
        // page's text for a value no choice has.
        template <typename Raw>
        std::string effectiveValue(SettingId id, const Raw &raw, std::string *label)
        {
            switch (id)
            {
            case SettingId::Resolution: // gs_pcsx2_backend.cpp: envInt("PS2X_GS_SCALE", 1), clamped to 1..32
            {
                const int scale = clampedInt(raw("Video", "InternalResolution"), 1, 1, 32);
                if (label)
                    *label = std::to_string(scale) + "X";
                return std::to_string(scale);
            }
            case SettingId::FrameRate: // game_options.cpp readFrameRate: 30 or 60..240, else 60
            {
                const std::string text = raw("Gameplay", "FrameRate");
                int rate = text.empty() ? 60 : std::atoi(text.c_str());
                if (!(rate == 30 || (rate >= 60 && rate <= 240)))
                    rate = 60;
                if (label)
                    *label = std::to_string(rate);
                return std::to_string(rate);
            }
            case SettingId::Widescreen: // src/widescreen.cpp enabled(): '1'
                return firstIsOne(raw("Gameplay", "Widescreen")) ? "1" : "0";
            case SettingId::Fullscreen: // main.cpp: *fullscreen == '1'
                return firstIsOne(raw("Video", "StartFullscreen")) ? "1" : "0";
            case SettingId::HdTextures: // gs_pcsx2_backend.cpp: envInt("PS2X_PCSX2_TEXTURES", 1) != 0
            {
                const std::string text = raw("Video", "HDTextures");
                return text.empty() || std::atoi(text.c_str()) != 0 ? "1" : "0";
            }
            case SettingId::Renderer: // Bridge.cpp RendererFromName: anything else keeps Direct3D 11
            {
                const std::string name = lower(raw("Video", "Renderer"));
                return name == "d3d12" || name == "dx12" || name == "direct3d 12" || name == "12" ? "D3D12" : "D3D11";
            }
            case SettingId::TextureFilter: // Bridge.cpp: anisotropy clamped to 0..16; PCSX2's default 0
            {
                const int level = clampedInt(raw("Video", "AnisotropicFiltering"), 0, 0, 16);
                if (label)
                    *label = std::to_string(level) + "X";
                return std::to_string(level);
            }
            case SettingId::Sharpening: // Bridge.cpp: cas 0..2 (default 0), cas_sharpness 0..100 (default 50)
            {
                const int mode = clampedInt(raw("Video", "Sharpening"), 0, 0, 2);
                const int strength = clampedInt(raw("Video", "SharpeningStrength"), 50, 0, 100);
                if (label)
                    *label = "ON";
                return mode == 0 ? "0" : std::to_string(mode) + ":" + std::to_string(strength);
            }
            case SettingId::TvLook: // Bridge.cpp: tv_shader clamped to 0..7
            {
                const int shader = clampedInt(raw("Video", "TVShader"), 0, 0, 7);
                if (label)
                    *label = "SUPERSAMPLING";
                return std::to_string(shader);
            }
            case SettingId::Brightness: // shade boost: on only with ColorCorrection; brightness 1..100, default 50
            {
                if (!nonZero(raw("Video", "ColorCorrection")))
                    return "50";
                const int brightness = clampedInt(raw("Video", "Brightness"), 50, 1, 100);
                if (label)
                    *label = std::to_string(brightness);
                return std::to_string(brightness);
            }
            case SettingId::FpsCounter: // ps2_runtime.cpp FpsOverlay: *v == '1'
                return firstIsOne(raw("Runtime", "PS2X_SHOW_FPS")) ? "1" : "0";
            case SettingId::LevelSelect: // the game layer: *v == '1'
                return firstIsOne(raw("Gameplay", "LevelSelect")) ? "1" : "0";
            case SettingId::ExtrasOnOff: // the game layer: *v == '1'
                return firstIsOne(raw("Gameplay", "Extras")) ? "1" : "0";
            case SettingId::Extras: // the game layer: '1' or '2' first
            {
                const std::string value = trim(raw("Gameplay", "LevelSelect"));
                return value.starts_with('1') ? "1" : value.starts_with('2') ? "2" : "0";
            }
            case SettingId::ButtonPrompts: // button_glyphs.cpp parseSetting (anything else: auto)
            {
                const std::string name = lower(trim(raw("Gameplay", "ButtonPrompts")));
                if (name == "keyboard" || name == "keyboardmouse" || name == "mouse" || name == "keys")
                    return "Keyboard";
                if (name == "controller" || name == "pad")
                    return "Controller";
                if (name == "playstation" || name == "ps" || name == "ps2" || name == "dualshock")
                    return "PlayStation";
                if (name == "xbox")
                    return "Xbox";
                if (name == "nintendo" || name == "switch")
                    return "Nintendo";
                if (name == "gamecube" || name == "gc") // without GameCube symbols the game shows the PlayStation ones
                    return settings::gameCubeButtons() ? "GameCube" : "PlayStation";
                return "Auto";
            }
            }
            return {};
        }

        // Where an ordered row's values sit, for < > from a value no choice has.
        double orderOf(SettingId id, const std::string &value)
        {
            if (id == SettingId::Sharpening)
                return value == "0" ? -1.0 : std::atof(value.substr(value.find(':') + 1u).c_str());
            return std::atof(value.c_str());
        }

        int indexOf(const std::vector<Choice> &choices, const std::string &value)
        {
            for (size_t i = 0; i < choices.size(); ++i)
                if (choices[i].value == value)
                    return static_cast<int>(i);
            return -1;
        }

        bool validUtf8(const std::string &text)
        {
            for (size_t i = 0; i < text.size();)
            {
                const unsigned char lead = static_cast<unsigned char>(text[i]);
                const size_t extra = lead < 0x80u ? 0u : (lead & 0xE0u) == 0xC0u ? 1u : (lead & 0xF0u) == 0xE0u ? 2u : (lead & 0xF8u) == 0xF0u ? 3u : 4u;
                if (extra == 4u || i + extra >= text.size() + (extra == 0u ? 1u : 0u))
                    return false;
                for (size_t k = 1; k <= extra; ++k)
                    if ((static_cast<unsigned char>(text[i + k]) & 0xC0u) != 0x80u)
                        return false;
                i += extra + 1u;
            }
            return true;
        }

        // config.ini's text to a path: UTF-8 (what setIso writes); a path typed in the ANSI code page, invalid as UTF-8,
        // is taken as it is.
        std::filesystem::path pathFromSetting(const std::string &text)
        {
            if (!validUtf8(text))
                return std::filesystem::path(text);
            return std::filesystem::path(std::u8string(text.begin(), text.end()));
        }
    }

    bool Config::load(const std::filesystem::path &path, std::string_view serial)
    {
        m_path = path;
        m_serial = serial;
        m_defaults.setText(settings::defaultConfig());
        return m_ini.load(path);
    }

    bool Config::save()
    {
        return m_ini.save(m_path);
    }

    size_t Config::apply() const
    {
        return settings::reapplyConfig(m_ini.text());
    }

    bool Config::changed() const
    {
        return m_ini.changed();
    }

    std::string Config::raw(std::string_view section, std::string_view key) const
    {
        // A setting the file lacks gets the template's value, as settings::load applies (and appends) it.
        if (const auto value = m_ini.get(section, key))
            return *value;
        return m_defaults.get(section, key).value_or(std::string());
    }

    void Config::write(std::string_view section, std::string_view key, std::string_view value)
    {
        m_ini.set(section, key, value);
    }

    SettingRow Config::row(SettingId id) const
    {
        const RowSpec &spec = specOf(id);
        SettingRow row;
        row.id = id;
        row.page = spec.page;
        row.label = spec.label;
        row.section = spec.section;
        row.key = spec.key;
        row.choices = choicesOf(id);
        row.wraps = spec.wraps;
        row.help = spec.help;
        if (id == SettingId::HdTextures && !texturePack().installed)
            row.help = kNoTexturePackHelp;
        if (settings::overriddenByEnvironment(spec.variable))
            row.overriddenBy = spec.variable;
        const auto fileRaw = [this](std::string_view section, std::string_view key) { return raw(section, key); };
        const auto templateRaw = [this](std::string_view section, std::string_view key)
        { return m_defaults.get(section, key).value_or(std::string()); };
        std::string customLabel;
        const std::string value = effectiveValue(id, fileRaw, &customLabel);
        row.current = indexOf(row.choices, value);
        row.currentLabel = row.current >= 0 ? row.choices[static_cast<size_t>(row.current)].label : customLabel;
        row.defaultChoice = std::max(0, indexOf(row.choices, effectiveValue(id, templateRaw, nullptr)));
        return row;
    }

    std::vector<SettingRow> Config::rows(std::span<const SettingId> ids) const
    {
        std::vector<SettingRow> list;
        for (const SettingId id : ids)
            list.push_back(row(id));
        return list;
    }

    void Config::select(SettingId id, int choice)
    {
        const std::vector<Choice> choices = choicesOf(id);
        if (choice < 0 || choice >= static_cast<int>(choices.size()))
            return;
        const std::string &value = choices[static_cast<size_t>(choice)].value;
        const RowSpec &spec = specOf(id);
        if (id == SettingId::Sharpening)
        {
            // OFF keeps the strength the file has; LOW / MEDIUM / HIGH are sharpen-only CAS at that strength.
            const size_t colon = value.find(':');
            write("Video", "Sharpening", value.substr(0, colon));
            if (colon != std::string::npos)
                write("Video", "SharpeningStrength", value.substr(colon + 1u));
            return;
        }
        if (id == SettingId::Brightness)
        {
            // Shade boost (ColorCorrection) is on only while it changes something: a brightness other than 50, or a
            // contrast, saturation or gamma the file already had in effect. Turning it on from off resets those three to
            // 50 when they are not (they had no effect, and must not start having one behind the player's back).
            const bool wasOn = nonZero(raw("Video", "ColorCorrection"));
            bool othersChanged = false;
            for (const char *key : {"Contrast", "Saturation", "Gamma"})
                othersChanged = othersChanged || clampedInt(raw("Video", key), 50, 1, 100) != 50;
            const bool on = value != "50" || (wasOn && othersChanged);
            if (on && !wasOn && othersChanged)
                for (const char *key : {"Contrast", "Saturation", "Gamma"})
                    if (clampedInt(raw("Video", key), 50, 1, 100) != 50)
                        write("Video", key, "50");
            write("Video", "Brightness", value);
            if (on != wasOn)
                write("Video", "ColorCorrection", on ? "1" : "0");
            return;
        }
        write(spec.section, spec.key, value);
    }

    void Config::step(SettingId id, int direction)
    {
        if (direction == 0)
            return;
        const SettingRow current = row(id);
        const int count = static_cast<int>(current.choices.size());
        if (count == 0)
            return;
        int next = -1;
        if (current.current >= 0)
        {
            next = current.current + (direction > 0 ? 1 : -1);
            if (next < 0 || next >= count)
            {
                if (!current.wraps)
                    return;
                next = (next + count) % count;
            }
        }
        else if (current.wraps)
            next = direction > 0 ? 0 : count - 1;
        else
        {
            // From a value the list lacks to the nearest choice that way.
            const auto fileRaw = [this](std::string_view section, std::string_view key) { return raw(section, key); };
            const double here = orderOf(id, effectiveValue(id, fileRaw, nullptr));
            for (int i = 0; i < count; ++i)
            {
                const double order = orderOf(id, current.choices[static_cast<size_t>(i)].value);
                if (direction > 0 && order > here)
                {
                    next = i;
                    break;
                }
                if (direction < 0 && order < here)
                    next = i;
            }
            if (next < 0)
                return;
        }
        select(id, next);
    }

    void Config::restoreDefault(SettingId id)
    {
        select(id, row(id).defaultChoice);
    }

    std::filesystem::path Config::iso() const
    {
        return pathFromSetting(raw("Game", "Iso"));
    }

    void Config::setIso(const std::filesystem::path &image)
    {
        const std::u8string text = image.u8string();
        write("Game", "Iso", std::string(text.begin(), text.end()));
    }

    bool Config::skipLauncher() const
    {
        return firstIsOne(raw("Game", "SkipLauncher"));
    }

    void Config::setSkipLauncher(bool skip)
    {
        write("Game", "SkipLauncher", skip ? "1" : "0");
    }

    TexturePack Config::texturePack() const
    {
        // gs_pcsx2_backend.cpp EnsureOpen: PS2X_PCSX2_TEXTURE_DIR ([Video] HDTexturesFolder), else textures\<serial> in
        // PS2X_DATA_DIR (the game's data folder) or the program's folder, else in the program's folder or up to three
        // folders above it.
        TexturePack pack;
        std::error_code error;
        const auto hasReplacements = [&error](const std::filesystem::path &folder)
        { return std::filesystem::is_directory(folder / "replacements", error); };
        std::string folderSetting = raw("Video", "HDTexturesFolder");
        if (settings::overriddenByEnvironment("PS2X_PCSX2_TEXTURE_DIR"))
            folderSetting = std::getenv("PS2X_PCSX2_TEXTURE_DIR");
        const std::filesystem::path exeDir = executableDirectory();
        if (!folderSetting.empty())
            pack.folder = pathFromSetting(folderSetting);
        else
        {
            const char *dataDir = std::getenv("PS2X_DATA_DIR");
            pack.folder = ((dataDir && *dataDir) ? std::filesystem::path(dataDir) : exeDir) / "textures" / m_serial;
            if (!hasReplacements(pack.folder))
            {
                std::filesystem::path base = exeDir;
                for (int up = 0; up < 4; ++up, base = base.parent_path())
                    if (hasReplacements(base / "textures" / m_serial))
                    {
                        pack.folder = base / "textures" / m_serial;
                        break;
                    }
            }
        }
        pack.installed = hasReplacements(pack.folder);
        return pack;
    }

    void Config::usePackInDataFolder()
    {
        if (row(SettingId::HdTextures).current != 1) // onOff(): 1 = ON
            select(SettingId::HdTextures, 1);
        if (!raw("Video", "HDTexturesFolder").empty())
            write("Video", "HDTexturesFolder", "");
    }

    // ---- Controls -------------------------------------------------------------------------------------------------------

    namespace
    {
        // Every button and stick direction of a [PadN] section (ps2_host_input.cpp kPadButtonKeys, kStickKeys).
        constexpr std::array<const char *, 24> kPadKeys{"Up", "Right", "Down", "Left", "Triangle", "Circle", "Cross", "Square",
                                                        "Select", "Start", "L1", "L2", "R1", "R2", "L3", "R3",
                                                        "LUp", "LRight", "LDown", "LLeft", "RUp", "RRight", "RDown", "RLeft"};
        constexpr const char *kPad1 = "Pad1";

        using Chords = std::vector<std::string>;
        using PadMap = std::map<std::string, Chords>; // [Pad1] key (kPadKeys spelling) -> its chords, file order

        // The runtime's default for player 1, controller bindings on `device`.
        Chords defaultChords(std::string_view key, int device)
        {
            Chords chords;
            for (const auto &[name, value] : ps2_host_input::defaultPadSettings(0u))
            {
                if (!sameKey(name, key))
                    continue;
                if (auto element = single(value); element && kindOf(*element) == BindingKind::Controller)
                {
                    element->device = device;
                    chords.push_back(elementName(*element));
                }
                else
                    chords.push_back(value);
            }
            return chords;
        }

        bool sameElement(std::string_view chord, const Element &element)
        {
            const auto parsed = single(chord);
            return parsed && *parsed == element;
        }

        // A chord that is one controller element of `device` (the ones a controller rebind replaces).
        bool controllerOn(std::string_view chord, int device)
        {
            const auto parsed = single(chord);
            return parsed && kindOf(*parsed) == BindingKind::Controller && parsed->device == device;
        }

        // The chords with every one-element chord of `kind` (on `device` for a controller) replaced by `replacement`,
        // where the first of them was; none: keys and mouse go before the controller lines, a controller at the end.
        Chords replaceKind(const Chords &chords, BindingKind kind, int device, const Chords &replacement)
        {
            const auto matches = [&](const std::string &chord)
            {
                const auto parsed = single(chord);
                return parsed && kindOf(*parsed) == kind && (kind != BindingKind::Controller || parsed->device == device);
            };
            Chords out;
            bool placed = false;
            for (const std::string &chord : chords)
            {
                if (matches(chord))
                {
                    if (!placed)
                        out.insert(out.end(), replacement.begin(), replacement.end());
                    placed = true;
                    continue;
                }
                out.push_back(chord);
            }
            if (!placed)
            {
                auto at = out.end();
                if (kind != BindingKind::Controller)
                    at = std::find_if(out.begin(), out.end(), [](const std::string &chord) { return isControllerChord(chord); });
                out.insert(at, replacement.begin(), replacement.end());
            }
            return out;
        }

        std::string canonical(const std::string &chord)
        {
            if (const auto element = single(chord))
                return elementName(*element);
            return lower(trim(chord));
        }

        bool sameChords(Chords a, Chords b)
        {
            for (std::string &chord : a)
                chord = canonical(chord);
            for (std::string &chord : b)
                chord = canonical(chord);
            std::sort(a.begin(), a.end());
            std::sort(b.begin(), b.end());
            return a == b;
        }

        Binding bindingOf(const std::string &chord)
        {
            Binding binding;
            binding.text = chord;
            binding.label = chordLabel(chord);
            const auto element = single(chord);
            binding.kind = element ? kindOf(*element) : BindingKind::Unknown;
            return binding;
        }
    }

    bool Controls::load(const std::filesystem::path &path, std::span<const ActionSpec> actions)
    {
        m_path = path;
        m_actions = actions;
        return m_ini.load(path);
    }

    bool Controls::save()
    {
        return m_ini.save(m_path);
    }

    size_t Controls::apply() const
    {
        return settings::reapplyControls(m_ini.text());
    }

    bool Controls::changed() const
    {
        return m_ini.changed();
    }

    namespace
    {
        // [Pad1]'s chords for every button and direction: the file's, or the runtime's defaults when the file has no
        // [Pad1] (ps2_host_input.cpp loadPadConfig does the same).
        PadMap readPad1(const IniFile &ini)
        {
            PadMap map;
            const bool present = ini.hasSection(kPad1);
            for (const char *key : kPadKeys)
            {
                Chords chords;
                if (present)
                {
                    for (const std::string &line : ini.values(kPad1, key))
                        for (std::string &chord : split(line, ';'))
                            chords.push_back(std::move(chord));
                }
                else
                    chords = defaultChords(key, 0);
                map[key] = std::move(chords);
            }
            return map;
        }

        int deviceOf(const PadMap &map)
        {
            std::array<int, kMaxDevices> counts{};
            for (const auto &[key, chords] : map)
                for (const std::string &chord : chords)
                    if (const auto element = single(chord); element && kindOf(*element) == BindingKind::Controller)
                        ++counts[static_cast<size_t>(element->device)];
            int best = 0;
            for (int device = 1; device < kMaxDevices; ++device)
                if (counts[static_cast<size_t>(device)] > counts[static_cast<size_t>(best)])
                    best = device;
            return best;
        }

        // The file's name of player 1's Menus layer ("pad1:menus"; "" when the file has none).
        std::string menusLayer(const IniFile &ini)
        {
            for (const std::string &section : ini.sections())
            {
                const size_t colon = section.find(':');
                if (colon != std::string::npos && trim(section.substr(0, colon)) == "pad1" && trim(section.substr(colon + 1u)) == "menus")
                    return section;
            }
            return {};
        }

        // Writes the keys whose chords changed (one binding per line), creating [Pad1] from the defaults first when the
        // file has none (and the default layers with it when the file has no [Pad1:<Layer>] either: the runtime only
        // uses its default layers for a player without both).
        void writePad1(IniFile &ini, const PadMap &before, const PadMap &after)
        {
            if (!ini.hasSection(kPad1))
            {
                std::vector<std::pair<std::string, std::string>> entries;
                for (const auto &[key, value] : ps2_host_input::defaultPadSettings(0u))
                    entries.emplace_back(key, value);
                ini.appendSection(kPad1, entries);
                bool hasLayers = false;
                for (const std::string &section : ini.sections())
                    hasLayers = hasLayers || section.rfind("pad1:", 0) == 0;
                if (!hasLayers)
                    for (const auto &layer : ps2_host_input::defaultPadLayers(0u))
                        ini.appendSection(std::string(kPad1) + ":" + layer.name, layer.settings);
            }
            for (const auto &[key, chords] : after)
            {
                const auto old = before.find(key);
                if (old == before.end() || old->second != chords)
                    ini.setValues(kPad1, key, chords);
            }
            // The menus keep the arrow keys: an arrow that no longer presses its D-pad direction in [Pad1] is pinned to
            // it in the Menus layer, where the layer wins (Goddard's pages move their selection with the D-pad only).
            const std::string layer = menusLayer(ini);
            if (layer.empty())
                return;
            for (const char *direction : {"Up", "Right", "Down", "Left"})
            {
                const Element arrow = *parseElement(std::string("Keyboard/") + direction);
                const Chords &dpad = after.at(direction);
                if (std::any_of(dpad.begin(), dpad.end(), [&](const std::string &chord) { return sameElement(chord, arrow); }))
                    continue;
                Chords pinned;
                for (const std::string &line : ini.values(layer, direction))
                    for (std::string &chord : split(line, ';'))
                        pinned.push_back(std::move(chord));
                if (std::any_of(pinned.begin(), pinned.end(), [&](const std::string &chord) { return sameElement(chord, arrow); }))
                    continue;
                std::vector<std::string> lines = ini.values(layer, direction);
                lines.push_back(elementName(arrow));
                ini.setValues(layer, direction, lines);
            }
        }

        std::vector<ActionId> actionsOf(std::span<const ActionSpec> actions, const std::vector<std::string> &keys)
        {
            std::vector<ActionId> ids;
            for (ActionId id = 0; id < actions.size(); ++id)
            {
                const ActionSpec &spec = actions[id];
                for (size_t slot = 0; slot < spec.slots; ++slot)
                    if (std::find(keys.begin(), keys.end(), spec.keys[slot]) != keys.end() &&
                        std::find(ids.begin(), ids.end(), id) == ids.end())
                        ids.push_back(id);
            }
            return ids;
        }

        // A key or mouse binding taken by `target`: it leaves every other button and direction.
        void moveTo(PadMap &map, const std::string &target, const Element &element, std::vector<std::string> &tookFrom)
        {
            for (auto &[key, chords] : map)
            {
                if (key == target)
                    continue;
                const auto end = std::remove_if(chords.begin(), chords.end(), [&](const std::string &chord) { return sameElement(chord, element); });
                if (end != chords.end())
                {
                    chords.erase(end, chords.end());
                    if (std::find(tookFrom.begin(), tookFrom.end(), key) == tookFrom.end())
                        tookFrom.push_back(key);
                }
            }
        }

        // A controller binding taken by `target`: the input that had it gets `target`'s controller bindings on `device`.
        void swapTo(PadMap &map, const std::string &target, const Element &element, int device, std::vector<std::string> &tookFrom)
        {
            Chords previous;
            for (const std::string &chord : map[target])
                if (controllerOn(chord, device) && !sameElement(chord, element))
                    previous.push_back(chord);
            for (auto &[key, chords] : map)
            {
                if (key == target)
                    continue;
                const auto first = std::find_if(chords.begin(), chords.end(), [&](const std::string &chord) { return sameElement(chord, element); });
                if (first == chords.end())
                    continue;
                Chords out;
                for (auto it = chords.begin(); it != chords.end(); ++it)
                {
                    if (it == first)
                        out.insert(out.end(), previous.begin(), previous.end());
                    else if (!sameElement(*it, element))
                        out.push_back(*it);
                }
                chords = std::move(out);
                if (std::find(tookFrom.begin(), tookFrom.end(), key) == tookFrom.end())
                    tookFrom.push_back(key);
            }
        }
    }

    int Controls::padDevice() const
    {
        return deviceOf(readPad1(m_ini));
    }

    namespace
    {
        // One row of the table from [Pad1]'s chords (rows() reads them once for all ten).
        ActionRow buildRow(const ActionSpec &spec, ActionId id, const PadMap &map, int device)
        {
            ActionRow row;
            row.id = id;
            row.label = spec.label;
            row.name = spec.name;
            row.mouseAllowed = spec.mouse;
            for (size_t s = 0; s < spec.slots; ++s)
            {
                ActionSlot slot;
                slot.padKey = spec.keys[s];
                slot.name = spec.names[s];
                const Chords &chords = map.at(spec.keys[s]);
                for (const std::string &chord : chords)
                    (isControllerChord(chord) ? slot.pad : slot.keys).push_back(bindingOf(chord));
                row.isDefault = row.isDefault && sameChords(chords, defaultChords(spec.keys[s], device));
                row.slots.push_back(std::move(slot));
            }

            // The KEYS column.
            const auto ofKind = [](const ActionSlot &slot, BindingKind kind)
            {
                std::vector<const Binding *> list;
                for (const Binding &binding : slot.keys)
                    if (binding.kind == kind)
                        list.push_back(&binding);
                return list;
            };
            if (spec.slots == 1u)
            {
                // Its keys, then its mouse bindings (the wheel turned either way of one axis is one "Wheel"), then
                // what the runtime cannot read.
                for (const BindingKind kind : {BindingKind::Keyboard, BindingKind::Mouse, BindingKind::Unknown})
                {
                    const std::vector<const Binding *> list = ofKind(row.slots[0], kind);
                    std::vector<Element> wheels;
                    for (const Binding *binding : list)
                        if (const auto element = single(binding->text); element && element->source == Source::Wheel)
                            wheels.push_back(*element);
                    for (const Binding *binding : list)
                    {
                        const auto element = single(binding->text);
                        if (element && element->source == Source::Wheel)
                        {
                            const auto opposite = std::find_if(wheels.begin(), wheels.end(), [&](const Element &w)
                                                               { return w.code == element->code && w.sign != element->sign; });
                            if (opposite != wheels.end())
                            {
                                if (element->sign > 0) // the pair once, where its up (right) half is
                                    row.keyCaps.push_back(element->code == 1 ? "Wheel" : "Wheel X");
                                continue;
                            }
                        }
                        row.keyCaps.push_back(binding->label);
                    }
                }
            }
            else
            {
                // Each slot's last key (the defaults list the arrows, which also move the menus, before the number keys; a
                // rebound slot has one), then the first full set of mouse bindings (a wheel up / down pair is one cap).
                for (const ActionSlot &slot : row.slots)
                    if (const auto keys = ofKind(slot, BindingKind::Keyboard); !keys.empty())
                        row.keyCaps.push_back(keys.back()->label);
                size_t mouseSets = SIZE_MAX;
                for (const ActionSlot &slot : row.slots)
                    mouseSets = std::min(mouseSets, ofKind(slot, BindingKind::Mouse).size());
                if (mouseSets > 0u)
                {
                    std::vector<Element> mouse;
                    for (const ActionSlot &slot : row.slots)
                        mouse.push_back(*single(ofKind(slot, BindingKind::Mouse).front()->text));
                    const bool wheelPair = mouse.size() == 2u && mouse[0].source == Source::Wheel && mouse[1].source == Source::Wheel &&
                                           mouse[0].code == mouse[1].code && mouse[0].sign != mouse[1].sign;
                    if (wheelPair)
                        row.keyCaps.push_back("Wheel");
                    else
                        for (const Element &element : mouse)
                            row.keyCaps.push_back(elementLabel(element));
                }
            }

            // The PAD column: player 1's controller first, another one's binding when the slot has none there.
            std::vector<Element> pad;
            for (const ActionSlot &slot : row.slots)
            {
                std::optional<Element> chosen;
                for (const Binding &binding : slot.pad)
                    if (const auto element = single(binding.text); element && (!chosen || (element->device == device && chosen->device != device)))
                        chosen = element;
                if (chosen)
                    pad.push_back(*chosen);
            }
            const auto allAxesOf = [&](int x, int y)
            {
                if (pad.size() != 4u || row.slots.size() != 4u)
                    return false;
                std::set<std::pair<int, int>> halves;
                for (const Element &element : pad)
                    if (element.source == Source::PadAxis && (element.code == x || element.code == y) && element.device == pad[0].device)
                        halves.insert({element.code, element.sign});
                return halves.size() == 4u;
            };
            const auto allDpad = [&]
            {
                if (pad.size() != 4u || row.slots.size() != 4u)
                    return false;
                std::set<int> buttons;
                for (const Element &element : pad)
                    if (element.source == Source::PadButton && element.code >= DPadUp && element.code <= DPadRight && element.device == pad[0].device)
                        buttons.insert(element.code);
                return buttons.size() == 4u;
            };
            if (allAxesOf(LeftX, LeftY))
                row.padSymbols.push_back({0, "L Stick"});
            else if (allAxesOf(RightX, RightY))
                row.padSymbols.push_back({0, "R Stick"});
            else if (allDpad())
                row.padSymbols.push_back({kGlyphDpad, {}});
            else
                for (const Element &element : pad)
                    row.padSymbols.push_back(symbolOf(element));
            return row;
        }
    }

    const ActionSpec *Controls::spec(ActionId id) const
    {
        return id < m_actions.size() ? &m_actions[id] : nullptr;
    }

    ActionRow Controls::row(ActionId id) const
    {
        const ActionSpec *s = spec(id);
        if (!s)
            return {};
        const PadMap map = readPad1(m_ini);
        return buildRow(*s, id, map, deviceOf(map));
    }

    std::vector<ActionRow> Controls::rows() const
    {
        const PadMap map = readPad1(m_ini);
        const int device = deviceOf(map);
        std::vector<ActionRow> list;
        for (ActionId id = 0; id < m_actions.size(); ++id)
            list.push_back(buildRow(m_actions[id], id, map, device));
        return list;
    }

    RebindResult Controls::rebind(ActionId id, size_t slot, std::string_view binding)
    {
        RebindResult result;
        const ActionSpec *found = this->spec(id);
        if (!found || slot >= found->slots)
        {
            result.reason = "That action has no such direction.";
            return result;
        }
        const ActionSpec &spec = *found;
        result.reason = rejectReason(binding);
        if (!result.reason.empty())
            return result;
        Element element = *parseElement(binding);
        const BindingKind kind = kindOf(element);
        if (kind == BindingKind::Mouse && !spec.mouse)
        {
            result.reason = "Directions take keys, not mouse buttons.";
            return result;
        }
        const PadMap before = readPad1(m_ini);
        PadMap after = before;
        const int device = deviceOf(before);
        const std::string target = spec.keys[slot];
        if (kind == BindingKind::Controller)
        {
            element.device = device; // which button, never which controller is player 1
            swapTo(after, target, element, device, result.tookFrom);
        }
        else
            moveTo(after, target, element, result.tookFrom);
        after[target] = replaceKind(after[target], kind, device, {elementName(element)});
        writePad1(m_ini, before, after);
        result.affected = actionsOf(m_actions, result.tookFrom);
        result.ok = true;
        return result;
    }

    void Controls::restoreDefault(ActionId id)
    {
        if (!this->spec(id))
            return;
        const ActionSpec &spec = *this->spec(id);
        const PadMap before = readPad1(m_ini);
        PadMap after = before;
        const int device = deviceOf(before);
        std::vector<std::string> tookFrom;
        for (size_t slot = 0; slot < spec.slots; ++slot)
        {
            const std::string target = spec.keys[slot];
            const Chords defaults = defaultChords(target, device);
            for (const std::string &chord : defaults)
            {
                const auto element = single(chord);
                if (!element)
                    continue;
                if (kindOf(*element) == BindingKind::Controller)
                    swapTo(after, target, *element, device, tookFrom);
                else
                    moveTo(after, target, *element, tookFrom);
            }
            after[target] = defaults;
        }
        writePad1(m_ini, before, after);
    }

    void Controls::restoreAllDefaults()
    {
        // Every button and direction of [Pad1] as the runtime's defaults (also the ones outside the table, which the
        // table's moves and swaps may have changed); Type, dead zones, motors and the layers stay as they are.
        const PadMap before = readPad1(m_ini);
        PadMap after;
        const int device = deviceOf(before);
        for (const char *key : kPadKeys)
            after[key] = defaultChords(key, device);
        writePad1(m_ini, before, after);
    }
}
