// The button symbols as the player's own keys while the keyboard and mouse are in use (see button_glyphs.h).
#include "button_glyphs.h"

#include "button_art.h"
#include "guest_ram.h"
#include "ps2_runtime.h"
#include "ps2x/iop/iop_pad.h"
#include "runtime/gs/gs_generated_textures.h"
#include "runtime/ps2_input_device.h"
#include "runtime/ps2_input_options.h"
#include "runtime/ps2_pnach.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// nanosvg (thirdparty/nanosvg, zlib licence) parses and rasterizes the keycap art; its implementation is compiled here.
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvg.h"
#include "nanosvgrast.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace reunite::prompts
{
    namespace
    {
        namespace PadButton = ps2x::iop::PadButton;

        // The game's description (install).
        GamePrompts g_game;

        // The symbol sets the prompts show (the setting and the device in use pick one, Policy).
        enum class Style : uint8_t
        {
            PlayStation, // the game's own symbols (a DualShock 2's), following the bindings
            Keys,        // the keyboard and mouse: keycaps of the bound keys
            Xbox,        // A B X Y, LB RB LT RT and the Menu button, made from the game's own symbols
            Nintendo,    // the Switch's labels (B A Y X by position), L R ZL ZR and +, the same way
            GameCube     // the game's own GameCube symbols, unused in this build
        };
        constexpr size_t kStyleCount = 5u;
        constexpr const char *kStyleNames[kStyleCount] = {"PlayStation", "keyboard and mouse", "Xbox", "Nintendo", "GameCube"};

        // The styles drawn into the fonts' atlases, one composition (variant) each, all in the same free texels; the
        // others point the glyph records at the game's own cells.
        constexpr uint32_t kFontVariants = 3u;
        int fontVariantOf(Style style)
        {
            switch (style)
            {
            case Style::Keys: return 0;
            case Style::Xbox: return 1;
            case Style::Nintendo: return 2;
            default: return -1;
            }
        }
        constexpr Style kVariantStyles[kFontVariants] = {Style::Keys, Style::Xbox, Style::Nintendo};

        // The game's own symbol for each controller element (the PlayStation style follows the bindings too: a
        // symbol shows the button its action is bound to).
        uint16_t playStationCode(std::string_view element)
        {
            if (element == "FaceSouth") return kCross;
            if (element == "FaceEast") return kCircle;
            if (element == "FaceWest") return kSquare;
            if (element == "FaceNorth") return kTriangle;
            if (element == "+LeftTrigger") return kL2;
            if (element == "+RightTrigger") return kR2;
            if (element == "RightShoulder") return kR1;
            if (element == "LeftShoulder") return kL1;
            if (element == "dpad") return kDpad;
            if (element == "Back") return kSelect;
            return 0u;
        }

        // An Xbox or Nintendo pad's label for a controller element (SDL's names, PCSX2's syntax; by position, as SDL maps
        // them: an Xbox pad's south is A, a Switch pad's is B), the shape it takes in its style (letters on the game's
        // disc, a shoulder's on the game's L2/R2 shield or R1 block) and its colour: the Xbox face letters in the game's
        // own mark colours (A △'s green, B ○'s red, measured on the dumped atlas; Y a yellow of their brightness) but X in
        // the Xbox X's own blue (Kenney's xbox_button_color_x, #009FEB: in the ✕'s pale blue it read as a PS2 ✕), everything
        // else light, as the game's R1/L2/R2 labels are. Empty: no symbol for it.
        struct PadLabel
        {
            std::string_view text; // capitals, or "menu" / "plus" (icons)
            uint8_t rgb[3];
        };
        constexpr uint8_t kLight[3] = {237, 237, 245};
        PadLabel padLabel(Style style, std::string_view element)
        {
            const auto light = [](std::string_view text) { return PadLabel{text, {kLight[0], kLight[1], kLight[2]}}; };
            if (style == Style::Xbox)
            {
                if (element == "FaceSouth") return {"A", {28, 138, 101}};
                if (element == "FaceEast") return {"B", {180, 59, 66}};
                if (element == "FaceWest") return {"X", {0, 159, 235}};
                if (element == "FaceNorth") return {"Y", {247, 204, 51}};
                if (element == "LeftShoulder") return light("LB");
                if (element == "RightShoulder") return light("RB");
                if (element == "+LeftTrigger") return light("LT");
                if (element == "+RightTrigger") return light("RT");
                if (element == "Start") return light("menu");
                if (element == "Back") return light("view");
            }
            else if (style == Style::Nintendo)
            {
                if (element == "FaceSouth") return light("B");
                if (element == "FaceEast") return light("A");
                if (element == "FaceWest") return light("Y");
                if (element == "FaceNorth") return light("X");
                if (element == "LeftShoulder") return light("L");
                if (element == "RightShoulder") return light("R");
                if (element == "+LeftTrigger") return light("ZL");
                if (element == "+RightTrigger") return light("ZR");
                if (element == "Start") return light("plus");
                if (element == "Back") return light("minus");
            }
            return {};
        }

        const char *symbolName(uint16_t code)
        {
            switch (code)
            {
            case kCross: return "Cross";
            case kSquare: return "Square";
            case kTriangle: return "Triangle";
            case kCircle: return "Circle";
            case kDpad: return "D-pad";
            case kR2: return "R2";
            case kL2: return "L2";
            case kR1: return "R1";
            case kL1: return "L1";
            case kLeftStick: return "Left stick";
            case kRightStick: return "Right stick";
            case kStart: return "Start";
            case kSelect: return "Select";
            default: return "?";
            }
        }

        // The cell whose geometry a cell's keycap takes (Cell::shape).
        const Cell &shapeOf(const Font &font, const Cell &cell)
        {
            if (cell.shape != 0u)
                for (size_t i = 0; i < font.cellCount; ++i)
                    if (font.cells[i].code == cell.shape)
                        return font.cells[i];
            return cell;
        }

        // The symbol whose button a cell shows (Cell::stands).
        uint16_t symbolOf(const Cell &cell)
        {
            return cell.stands != 0u ? cell.stands : cell.code;
        }

        // A cell's name in the log.
        std::string cellName(const Cell &cell)
        {
            if (cell.stands == 0u)
                return symbolName(cell.code);
            char text[48];
            std::snprintf(text, sizeof(text), "%s (U+%04X)", symbolName(cell.stands), static_cast<unsigned>(cell.glyph != 0u ? cell.glyph : cell.code));
            return text;
        }

        uint16_t padButtonOf(uint16_t code)
        {
            switch (code)
            {
            case kCross: return PadButton::Cross;
            case kSquare: return PadButton::Square;
            case kTriangle: return PadButton::Triangle;
            case kCircle: return PadButton::Circle;
            case kR2: return PadButton::R2;
            case kL2: return PadButton::L2;
            case kR1: return PadButton::R1;
            case kL1: return PadButton::L1;
            case kStart: return PadButton::Start;
            case kSelect: return PadButton::Select;
            default: return 0u;
            }
        }

        // ---- Bindings to art ----

        std::string lowerCase(std::string_view text)
        {
            std::string result(text);
            for (char &ch : result)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return result;
        }

        // Kenney's file for a key (PCSX2's key name in lower case; ps2_host_input.cpp's names).
        std::string keyArt(const std::string &key)
        {
            if (key.size() == 1u && std::isalnum(static_cast<unsigned char>(key[0])))
                return "keyboard_" + key;
            if (key.size() >= 2u && key[0] == 'f' && std::all_of(key.begin() + 1, key.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }))
            {
                const int number = std::atoi(key.c_str() + 1);
                return number >= 1 && number <= 12 ? "keyboard_f" + std::to_string(number) : std::string();
            }
            if (key.size() == 8u && key.rfind("keypad+", 0) == 0 && std::isdigit(static_cast<unsigned char>(key[7])))
                return std::string("keyboard_") + key[7]; // no keypad digits in the set: the digit
            // Square keys only, as the game's symbols are: the keys whose name is a long word have their icon (Space ⎵,
            // Return ↵, Backspace ←, Tab, Shift ⇧, Caps Lock).
            static constexpr std::pair<std::string_view, std::string_view> kNamed[] = {
                {"escape", "keyboard_escape"}, {"tab", "keyboard_tab_icon"}, {"backspace", "keyboard_backspace_icon"},
                {"return", "keyboard_return"}, {"keypad+enter", "keyboard_numpad_enter"}, {"enter", "keyboard_numpad_enter"},
                {"insert", "keyboard_insert"}, {"delete", "keyboard_delete"}, {"pause", "keyboard_pause"},
                {"home", "keyboard_home"}, {"end", "keyboard_end"}, {"left", "keyboard_arrow_left"},
                {"up", "keyboard_arrow_up"}, {"right", "keyboard_arrow_right"}, {"down", "keyboard_arrow_down"},
                {"pageup", "keyboard_page_up"}, {"pagedown", "keyboard_page_down"}, {"shift", "keyboard_shift_icon"},
                {"leftshift", "keyboard_shift_icon"}, {"rightshift", "keyboard_shift_icon"}, {"control", "keyboard_ctrl"},
                {"leftcontrol", "keyboard_ctrl"}, {"rightcontrol", "keyboard_ctrl"}, {"alt", "keyboard_alt"},
                {"leftalt", "keyboard_alt"}, {"rightalt", "keyboard_alt"}, {"capslock", "keyboard_capslock_icon"},
                {"space", "keyboard_space_icon"}, {"comma", "keyboard_comma"}, {"minus", "keyboard_minus"},
                {"period", "keyboard_period"}, {"slash", "keyboard_slash_forward"}, {"semicolon", "keyboard_semicolon"},
                {"equal", "keyboard_equals"}, {"bracketleft", "keyboard_bracket_open"}, {"backslash", "keyboard_slash_back"},
                {"bracketright", "keyboard_bracket_close"}, {"apostrophe", "keyboard_apostrophe"},
                {"quoteleft", "keyboard_tilde"}, {"numlock", "keyboard_numlock"}, {"scrolllock", "keyboard_scroll_lock"},
                {"print", "keyboard_printscreen"},
            };
            for (const auto &[name, art] : kNamed)
                if (key == name)
                    return std::string(art);
            return {};
        }

        // Kenney's file for a mouse button or wheel direction (PCSX2's Pointer-<n>/ element in lower case).
        std::string pointerArt(const std::string &element)
        {
            if (element == "leftbutton" || element == "button1")
                return "mouse_left";
            if (element == "rightbutton" || element == "button2")
                return "mouse_right";
            if (element == "middlebutton" || element == "button3")
                return "mouse_scroll";
            if (element == "button4")
                return "mouse_side_back";
            if (element == "button5")
                return "mouse_side_forward";
            if (element == "wheely+")
                return "mouse_scroll_up";
            if (element == "wheely-")
                return "mouse_scroll_down";
            return {};
        }

        // The art of one binding in PCSX2's syntax ("Keyboard/E" -> keyboard_e, "Pointer-0/LeftButton" -> mouse_left);
        // empty when the set has none.
        std::string artOf(const std::string &binding, bool keysOnly)
        {
            const size_t slash = binding.find('/');
            if (slash == std::string::npos)
                return {};
            const std::string source = lowerCase(std::string_view(binding).substr(0, slash));
            const std::string element = lowerCase(std::string_view(binding).substr(slash + 1u));
            std::string art;
            if (source == "keyboard")
                art = keyArt(element);
            else if (!keysOnly && source.rfind("pointer", 0) == 0)
                art = pointerArt(element);
            return !art.empty() && !art::find(art).empty() ? art : std::string();
        }

        // The first single key or mouse binding with art among a pad button's or stick direction's bindings
        // (ps2x::input::boundInputs: the active layers' bindings first).
        std::string firstArt(const std::vector<std::vector<std::string>> &bindings, bool keysOnly)
        {
            for (const std::vector<std::string> &chord : bindings)
                if (chord.size() == 1u)
                    if (std::string art = artOf(chord.front(), keysOnly); !art.empty())
                        return art;
            return {};
        }

        std::string firstArt(uint16_t button, uint32_t layers, bool keysOnly)
        {
            return firstArt(ps2x::input::boundInputs(0u, button, layers), keysOnly);
        }

        // What a symbol shows under these layers in the keyboard style: the art of its button's binding; the D-pad and the
        // left stick: the four directions' keys ("dpad:<up>,<right>,<down>,<left>"; a mouse button or the wheel cannot be
        // one of them); the right stick: the mouse button the game layer aims it with. Empty: the game's own symbol stays.
        std::string keySpecFor(uint16_t code, uint32_t layers)
        {
            if (code == kRightStick)
                return g_game.rightStickAim ? artOf(g_game.rightStickAim, false) : std::string();
            if (code != kDpad && code != kLeftStick)
                return firstArt(padButtonOf(code), layers, false);
            using ps2x::input::StickDirection;
            const uint16_t buttons[] = {PadButton::Up, PadButton::Right, PadButton::Down, PadButton::Left};
            const StickDirection stick[] = {StickDirection::LeftUp, StickDirection::LeftRight, StickDirection::LeftDown, StickDirection::LeftLeft};
            std::string spec = "dpad:";
            for (size_t i = 0; i < 4u; ++i)
            {
                const std::string art = code == kDpad ? firstArt(buttons[i], layers, true)
                                                      : firstArt(ps2x::input::boundStickInputs(0u, stick[i], layers), true);
                if (art.empty())
                    return {};
                spec += (i ? "," : "") + art;
            }
            return spec;
        }

        // The controller element a symbol's button is bound to under these layers: the first controller binding of one
        // element, its name without "SDL-<n>/" ("FaceSouth", "+LeftTrigger", "Start"); the D-pad: "dpad" when its four
        // directions are the controller's D-pad. Empty: none.
        std::string controllerElement(uint16_t code, uint32_t layers)
        {
            const auto first = [&](uint16_t button) -> std::string
            {
                for (const std::vector<std::string> &chord : ps2x::input::boundInputs(0u, button, layers, ps2x::input::Inputs::Controller))
                    if (chord.size() == 1u)
                        if (const size_t slash = chord.front().find('/'); slash != std::string::npos)
                            return chord.front().substr(slash + 1u);
                return {};
            };
            if (code != kDpad)
                return first(padButtonOf(code));
            const uint16_t directions[] = {PadButton::Up, PadButton::Right, PadButton::Down, PadButton::Left};
            const char *expected[] = {"DPadUp", "DPadRight", "DPadDown", "DPadLeft"};
            for (size_t i = 0; i < 4u; ++i)
                if (first(directions[i]) != expected[i])
                    return {};
            return "dpad";
        }

        // An Xbox or Nintendo symbol for a cell ("pad:<style>:<shape>:<element>"): the shape it is drawn on is the game's
        // ✕ disc for the face buttons and Start, the cell's own shield or block for L2, R2, R1, L1 and Select. Empty: none
        // (the D-pad keeps the game's own; an element without a label too).
        std::string padSpecFor(Style style, uint16_t code, const std::string &element)
        {
            if (code == kDpad || code == kLeftStick || code == kRightStick || element.empty() || padLabel(style, element).text.empty())
                return {};
            const uint16_t shape = code == kL2 || code == kR2 || code == kR1 || code == kL1 || code == kSelect ? code : kCross;
            char text[64];
            std::snprintf(text, sizeof(text), "pad:%s:%x:", style == Style::Xbox ? "xbox" : "nintendo", static_cast<unsigned>(shape));
            return text + element;
        }

        // ---- The plan: what each symbol shows in each style, where it is in the atlas ----

        // The binding layers the game can be in (the description's contexts: 0 gameplay, 1 the menus).
        constexpr size_t kGameplay = 0u;
        constexpr size_t kMenus = 1u;
        size_t g_contextCount = 0u;

        std::array<uint32_t, kMaxContexts> contextLayers()
        {
            std::array<uint32_t, kMaxContexts> layers{};
            for (size_t i = 0; i < g_contextCount; ++i)
                for (const char *layer : g_game.contexts[i].layers)
                    if (layer)
                        layers[i] |= ps2_host_input::inputLayerBit(layer);
            return layers;
        }

        // A symbol drawn into the atlas's free texels for one style: a keycap, or an Xbox or Nintendo symbol.
        struct Piece
        {
            std::string spec;             // keySpecFor's art, or padSpecFor's
            uint32_t w = 0u;              // the glyph's w/h: the cell is (w + 1) x (h + 1) texels
            uint32_t h = 0u;
            Area box{};                   // the drawn part inside the cell (Cell::box)
            int8_t yOffset = 0;           // its record's y offset
            const KeyColours *colours = nullptr; // a keycap's colours (Cell::colours); nullptr: the game's key style
            ps2x::gs::GeneratedRect rect; // in the atlas: the cell and a transparent texel round it
            bool placed = false;
            uint32_t rectIndex = 0u;      // its rectangle among the registration's
        };

        // Where a glyph record points: a cell of the atlas, its size and its y offset.
        struct Placement
        {
            uint16_t x = 0u;
            uint16_t y = 0u;
            uint8_t w = 0u;
            uint8_t h = 0u;
            int8_t yOffset = 0;
            bool valid = false;
            bool operator==(const Placement &other) const
            {
                return x == other.x && y == other.y && w == other.w && h == other.h && yOffset == other.yOffset;
            }
        };

        Placement placementOf(const Cell &cell)
        {
            return {cell.x, cell.y, cell.w, cell.h, cell.yOffset, true};
        }

        Placement placementOf(const Piece &piece)
        {
            return {static_cast<uint16_t>(piece.rect.x + 1u), static_cast<uint16_t>(piece.rect.y + 1u), static_cast<uint8_t>(piece.w),
                    static_cast<uint8_t>(piece.h), piece.yOffset, true};
        }

        const Cell *cellOf(const Font &font, uint16_t code)
        {
            for (size_t i = 0; i < font.cellCount; ++i)
                if (font.cells[i].code == code)
                    return &font.cells[i];
            return nullptr;
        }

        // The PlayStation style: the game's own symbol of the element the cell's button is bound to (its own when
        // unbound or the font has no such symbol; a cell standing for a symbol: that symbol).
        Placement playStationPlacement(const Font &font, const Cell &cell, const std::string &element)
        {
            const Cell *target = cell.code == kStart ? nullptr : cellOf(font, playStationCode(element));
            if (!target && cell.stands != 0u)
                target = cellOf(font, cell.stands);
            return placementOf(target ? *target : cell);
        }

        // The GameCube style: the game's GameCube symbol of the element, with the y offset that centres its art where the
        // cell's own symbol is (quad top = the font's base - h + y offset). Invalid: none.
        Placement gameCubePlacement(const Font &font, const Cell &cell, const std::string &element)
        {
            if (cell.code == kStart || element.empty())
                return {};
            const Cell &own = shapeOf(font, cell); // where the symbol sits (a cell standing for one: that symbol's)
            for (size_t i = 0; i < font.gameCubeCount; ++i)
            {
                const GameCubeArt &art = font.gameCube[i];
                if (element != art.element)
                    continue;
                const float centre = own.yOffset - static_cast<float>(own.h) + own.box.y + own.box.h * 0.5f;
                const int yOffset = static_cast<int>(std::lround(centre + art.h - art.centre));
                return {art.x, art.y, art.w, art.h, static_cast<int8_t>(std::clamp(yOffset, -128, 127)), true};
            }
            return {};
        }

        struct FontPlan
        {
            const Font *font = nullptr;
            std::array<std::vector<Piece>, kFontVariants> pieces; // per composed style (fontVariantOf)
            // The piece each cell shows per composed style and context; -1: none (the PlayStation placement).
            std::array<std::array<std::array<int, kMaxContexts>, kMaxCells>, kFontVariants> use{};
            // Where each cell's record points in the PlayStation (0) and GameCube (1) styles, per context.
            std::array<std::array<std::array<Placement, kMaxContexts>, kMaxCells>, 2> remap{};
            std::array<std::vector<Placement>, kMaxCells> known; // every placement the hook gives each record
            std::vector<ps2x::gs::GeneratedRect> rects;          // registered: every style's pieces', each once
            Placement blank; // transparent texels in the kStart cell's shape: a text's Start key while none can be shown
            // Every style's pieces fit the free texels side by side: one composition holds them all and a style change
            // is only the records' (no composition to swap, nothing to wait for). Else each style has its own.
            bool shared = false;
            std::array<bool, kMaxCells> loggedMismatch{};
            bool registered = false;
            int requested = 0;            // EE thread: the variant asked for last (the GS starts with 0)
            uint32_t framesOutside = 0u;  // EE thread: frames in a row no record pointed at a piece
            int lastShown = -1;           // EE thread: the composed style whose pieces were shown last
            std::array<bool, kMaxCells> shown{}; // EE thread: each cell's record shows the style's own symbol this frame
        };

        bool overlaps(const ps2x::gs::GeneratedRect &a, const ps2x::gs::GeneratedRect &b)
        {
            return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
        }

        // Shelf packing in the font's free areas, each piece with a transparent texel round it; every style's pieces
        // from the areas' start (only one style's composition is in use at a time).
        void place(const Font &font, std::vector<Piece> &pieces)
        {
            size_t area = 0u;
            uint32_t x = 0u, y = 0u, rowHeight = 0u;
            if (font.areaCount != 0u)
            {
                x = font.areas[0].x;
                y = font.areas[0].y;
            }
            for (Piece &piece : pieces)
            {
                const uint32_t w = piece.w + 3u;
                const uint32_t h = piece.h + 3u;
                while (area < font.areaCount)
                {
                    const Area &a = font.areas[area];
                    const uint32_t right = static_cast<uint32_t>(a.x) + a.w;
                    const uint32_t bottom = static_cast<uint32_t>(a.y) + a.h;
                    if (x + w > right)
                    {
                        x = a.x;
                        y += rowHeight;
                        rowHeight = 0u;
                    }
                    if (y + h <= bottom && x + w <= right)
                        break;
                    if (++area < font.areaCount)
                    {
                        x = font.areas[area].x;
                        y = font.areas[area].y;
                        rowHeight = 0u;
                    }
                }
                if (area >= font.areaCount)
                    break; // no room: this one and the rest keep the game's symbols
                piece.rect = {x, y, w, h};
                piece.placed = true;
                x += w;
                rowHeight = std::max(rowHeight, h);
            }
        }

        std::unique_ptr<FontPlan> buildPlan(const Font &font)
        {
            auto plan = std::make_unique<FontPlan>();
            plan->font = &font;
            const std::array<uint32_t, kMaxContexts> layers = contextLayers();
            for (auto &styleUse : plan->use)
                for (auto &cellUse : styleUse)
                    cellUse.fill(-1);
            for (size_t i = 0; i < font.cellCount; ++i)
            {
                const Cell &cell = font.cells[i];
                const Cell &shape = shapeOf(font, cell);
                plan->known[i].push_back(placementOf(cell));
                const uint16_t symbol = symbolOf(cell);
                for (size_t v = 0; v < kFontVariants; ++v)
                {
                    std::string line = std::string("[prompts] ") + font.name + " " + kStyleNames[static_cast<size_t>(kVariantStyles[v])] +
                                       " " + cellName(cell) + ":";
                    // A keycap in the cell's own colours (the keyboard style's only).
                    const KeyColours *colours = v == 0u ? cell.colours : nullptr;
                    for (size_t context = 0; context < g_contextCount; ++context)
                    {
                        const std::string element = controllerElement(symbol, layers[context]);
                        if (v == 0u)
                        {
                            // A font without the game's pad symbols: its cells keep their own glyphs but in the keys' style.
                            plan->remap[0][i][context] = font.padSymbols ? playStationPlacement(font, cell, element) : placementOf(cell);
                            plan->remap[1][i][context] = font.padSymbols ? gameCubePlacement(font, cell, element) : Placement{};
                            for (const Placement &placement : {plan->remap[0][i][context], plan->remap[1][i][context]})
                                if (placement.valid && std::find(plan->known[i].begin(), plan->known[i].end(), placement) == plan->known[i].end())
                                    plan->known[i].push_back(placement);
                        }
                        const std::string spec = v == 0u          ? keySpecFor(symbol, layers[context])
                                                 : font.padSymbols ? padSpecFor(kVariantStyles[v], symbol, element)
                                                                   : std::string();
                        line += std::string(" ") + g_game.contexts[context].name + " " + (spec.empty() ? "(the game's)" : spec);
                        if (spec.empty())
                            continue;
                        std::vector<Piece> &pieces = plan->pieces[v];
                        auto same = [&](const Piece &piece)
                        {
                            return piece.spec == spec && piece.colours == colours && piece.w == shape.w && piece.h == shape.h &&
                                   piece.box.x == shape.box.x && piece.box.y == shape.box.y && piece.box.w == shape.box.w &&
                                   piece.box.h == shape.box.h;
                        };
                        auto it = std::find_if(pieces.begin(), pieces.end(), same);
                        if (it == pieces.end())
                        {
                            Piece piece;
                            piece.spec = spec;
                            piece.w = shape.w;
                            piece.h = shape.h;
                            piece.box = shape.box;
                            piece.yOffset = shape.yOffset;
                            piece.colours = colours;
                            pieces.push_back(piece);
                            it = pieces.end() - 1;
                        }
                        plan->use[v][i][context] = static_cast<int>(it - pieces.begin());
                    }
                    std::fprintf(stderr, "%s\n", line.c_str());
                }
            }
            // Every style's pieces side by side when they fit (one composition: a style change is instant), else each
            // style's from the free texels' start in a composition of its own; the same rectangle registered once.
            {
                std::vector<Piece> all;
                for (const std::vector<Piece> &pieces : plan->pieces)
                    all.insert(all.end(), pieces.begin(), pieces.end());
                place(font, all);
                plan->shared = std::all_of(all.begin(), all.end(), [](const Piece &piece) { return piece.placed; });
                if (plan->shared)
                {
                    size_t next = 0u;
                    for (std::vector<Piece> &pieces : plan->pieces)
                        for (Piece &piece : pieces)
                            piece = all[next++];
                }
            }
            for (size_t v = 0; v < kFontVariants; ++v)
            {
                std::vector<Piece> &pieces = plan->pieces[v];
                if (!plan->shared)
                    place(font, pieces);
                size_t placed = 0u;
                for (size_t k = 0; k < pieces.size(); ++k)
                {
                    Piece &piece = pieces[k];
                    if (!piece.placed)
                    {
                        for (auto &cellUse : plan->use[v])
                            for (int &use : cellUse)
                                if (use == static_cast<int>(k))
                                    use = -1;
                        continue;
                    }
                    ++placed;
                    auto same = [&](const ps2x::gs::GeneratedRect &r)
                    { return r.x == piece.rect.x && r.y == piece.rect.y && r.width == piece.rect.width && r.height == piece.rect.height; };
                    auto it = std::find_if(plan->rects.begin(), plan->rects.end(), same);
                    if (it == plan->rects.end())
                    {
                        plan->rects.push_back(piece.rect);
                        it = plan->rects.end() - 1;
                    }
                    piece.rectIndex = static_cast<uint32_t>(it - plan->rects.begin());
                }
                std::fprintf(stderr, "[prompts] %s %s: %zu symbols in its atlas%s\n", font.name, kStyleNames[static_cast<size_t>(kVariantStyles[v])],
                             placed, placed < pieces.size() ? " (no room for the rest: those keep the game's symbols)" : "");
            }
            std::fprintf(stderr, "[prompts] %s: %s\n", font.name,
                         plan->shared ? "every style's symbols side by side in one composition"
                                      : "a composition per style (not all fit side by side): a style change waits for the GS");
            for (size_t i = 0; i < font.cellCount; ++i)
                for (size_t v = 0; v < kFontVariants; ++v)
                    for (size_t context = 0; context < g_contextCount; ++context)
                        if (const int k = plan->use[v][i][context]; k >= 0)
                            if (const Placement placement = placementOf(plan->pieces[v][static_cast<size_t>(k)]);
                                std::find(plan->known[i].begin(), plan->known[i].end(), placement) == plan->known[i].end())
                                plan->known[i].push_back(placement);
            // The blank: free texels no style draws on, in the kStart cell's shape, from the last free area's end.
            for (size_t i = 0; i < font.cellCount && font.areaCount != 0u; ++i)
            {
                if (font.cells[i].code != kStart)
                    continue;
                const Cell &shape = shapeOf(font, font.cells[i]);
                const Area &area = font.areas[0];
                const ps2x::gs::GeneratedRect candidate = {static_cast<uint32_t>(area.x + area.w) - (shape.w + 3u),
                                                           static_cast<uint32_t>(area.y + area.h) - (shape.h + 3u), shape.w + 3u, shape.h + 3u};
                const bool free = std::none_of(plan->rects.begin(), plan->rects.end(),
                                               [&](const ps2x::gs::GeneratedRect &r) { return overlaps(r, candidate); });
                if (free)
                {
                    plan->blank = {static_cast<uint16_t>(candidate.x + 1u), static_cast<uint16_t>(candidate.y + 1u),
                                   static_cast<uint8_t>(shape.w), static_cast<uint8_t>(shape.h), shape.yOffset, true};
                    plan->known[i].push_back(plan->blank);
                }
            }
            return plan;
        }

        // ---- Drawing a keycap the way the game draws its own button symbols ----
        //
        // Measured on the game's ✕ ○ △ □ discs and its R1 block: a block filling
        // the symbol's own box, a soft near-black outline, a charcoal fill that darkens towards its rim, a light label.
        // Over the game's own texture a keycap is drawn at the PS2 texture's size and scaled up the way the GS scales
        // that texture, so it is as soft as the game's symbols next to it; over a texture pack's image it is drawn at the
        // pack's scale. The art is Kenney's: a key's label is the holes Kenney cut into the white key.

        // A key's colours: its outline, its fill and the darker fill at its rim, its label.
        struct Palette
        {
            float edge[3];
            float fill[3];
            float shade[3];
            float label[3];
        };
        // The game's button discs and R1 block.
        constexpr Palette kKeyPalette = {{26.0f / 255.0f, 25.0f / 255.0f, 25.0f / 255.0f},
                                         {50.0f / 255.0f, 50.0f / 255.0f, 53.0f / 255.0f},
                                         {38.0f / 255.0f, 38.0f / 255.0f, 40.0f / 255.0f},
                                         {222.0f / 255.0f, 224.0f / 255.0f, 230.0f / 255.0f}};
        constexpr const float *kEdge = kKeyPalette.edge;

        Palette paletteOf(const KeyColours &c)
        {
            return {{c.edge[0], c.edge[1], c.edge[2]}, {c.fill[0], c.fill[1], c.fill[2]}, {c.shade[0], c.shade[1], c.shade[2]},
                    {c.label[0], c.label[1], c.label[2]}};
        }
        constexpr float kReference = 26.0f; // the game's disc is 26 texels across: the proportions below are of it

        // Premultiplied RGBA, 0..1.
        struct Canvas
        {
            int width = 0;
            int height = 0;
            std::vector<float> pixels;

            Canvas(int w, int h) : width(w), height(h), pixels(static_cast<size_t>(w) * h * 4u, 0.0f) {}

            void over(int x, int y, const float color[3], float a)
            {
                if (x < 0 || y < 0 || x >= width || y >= height || a <= 0.0f)
                    return;
                float *p = &pixels[(static_cast<size_t>(y) * width + x) * 4u];
                const float keep = 1.0f - a;
                for (int c = 0; c < 3; ++c)
                    p[c] = color[c] * a + p[c] * keep;
                p[3] = a + p[3] * keep;
            }
        };

        // Signed distance from a point to a rounded rectangle (negative inside).
        float roundedRectDistance(float px, float py, float x0, float y0, float x1, float y1, float radius)
        {
            const float hx = (x1 - x0) * 0.5f, hy = (y1 - y0) * 0.5f;
            radius = std::clamp(radius, 0.0f, std::max(0.0f, std::min(hx, hy)));
            const float qx = std::fabs(px - (x0 + x1) * 0.5f) - (hx - radius);
            const float qy = std::fabs(py - (y0 + y1) * 0.5f) - (hy - radius);
            return std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - radius;
        }

        // An SVG of the set, parsed (nanosvg wants its own copy of the text).
        struct Svg
        {
            NSVGimage *image = nullptr;
            float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f; // the drawn part

            explicit Svg(std::string_view text)
            {
                std::string copy(text);
                image = copy.empty() ? nullptr : nsvgParse(copy.data(), "px", 96.0f);
                if (!image)
                    return;
                bool any = false;
                for (NSVGshape *shape = image->shapes; shape; shape = shape->next)
                {
                    if (!(shape->flags & NSVG_FLAGS_VISIBLE))
                        continue;
                    minX = any ? std::min(minX, shape->bounds[0]) : shape->bounds[0];
                    minY = any ? std::min(minY, shape->bounds[1]) : shape->bounds[1];
                    maxX = any ? std::max(maxX, shape->bounds[2]) : shape->bounds[2];
                    maxY = any ? std::max(maxY, shape->bounds[3]) : shape->bounds[3];
                    any = true;
                }
                if (!any)
                {
                    nsvgDelete(image);
                    image = nullptr;
                }
            }
            ~Svg()
            {
                if (image)
                    nsvgDelete(image);
            }
            Svg(const Svg &) = delete;
            Svg &operator=(const Svg &) = delete;
            float width() const { return maxX - minX; }
            float height() const { return maxY - minY; }
        };

        // Kenney's mouse art is a white body with the pressed part red: NSVG colours are 0xAABBGGRR.
        bool lightFill(unsigned int color)
        {
            return ((color >> 8u) & 0xFFu) > 0xA0u;
        }

        enum class Shapes
        {
            All,
            Light,
            Dark
        };

        // Coverage (0..1) of an SVG drawn into a w x h buffer at `scale` pixels per unit with its drawn part's top-left
        // at (x, y): all its shapes, or only the light or dark ones.
        std::vector<float> coverage(NSVGrasterizer *rasterizer, Svg &svg, int w, int h, float x, float y, float scale, Shapes which)
        {
            std::vector<unsigned char> saved;
            for (NSVGshape *shape = svg.image->shapes; shape; shape = shape->next)
            {
                saved.push_back(shape->flags);
                const bool light = lightFill(shape->fill.color);
                if ((which == Shapes::Light && !light) || (which == Shapes::Dark && light))
                    shape->flags = static_cast<unsigned char>(shape->flags & ~NSVG_FLAGS_VISIBLE);
            }
            std::vector<unsigned char> rgba(static_cast<size_t>(w) * h * 4u);
            nsvgRasterize(rasterizer, svg.image, x - svg.minX * scale, y - svg.minY * scale, scale, rgba.data(), w, h, w * 4);
            size_t i = 0;
            for (NSVGshape *shape = svg.image->shapes; shape; shape = shape->next)
                shape->flags = saved[i++];
            std::vector<float> result(static_cast<size_t>(w) * h);
            for (size_t p = 0; p < result.size(); ++p)
                result[p] = rgba[p * 4u + 3u] / 255.0f;
            return result;
        }

        // A key's label: the holes cut into it (the transparent parts the buffer's border cannot reach), as 1 - coverage.
        // Pixels next to the outside count as outside, so the anti-aliased outer edge leaves no halo.
        std::vector<float> holes(const std::vector<float> &cover, int w, int h)
        {
            std::vector<uint8_t> outside(cover.size(), 0u);
            std::vector<size_t> stack;
            auto reach = [&](int x, int y)
            {
                const size_t i = static_cast<size_t>(y) * w + x;
                if (!outside[i] && cover[i] < 0.5f)
                {
                    outside[i] = 1u;
                    stack.push_back(i);
                }
            };
            for (int x = 0; x < w; ++x)
            {
                reach(x, 0);
                reach(x, h - 1);
            }
            for (int y = 0; y < h; ++y)
            {
                reach(0, y);
                reach(w - 1, y);
            }
            while (!stack.empty())
            {
                const size_t i = stack.back();
                stack.pop_back();
                const int x = static_cast<int>(i % w), y = static_cast<int>(i / w);
                if (x > 0)
                    reach(x - 1, y);
                if (x + 1 < w)
                    reach(x + 1, y);
                if (y > 0)
                    reach(x, y - 1);
                if (y + 1 < h)
                    reach(x, y + 1);
            }
            std::vector<float> result(cover.size(), 0.0f);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    const size_t i = static_cast<size_t>(y) * w + x;
                    const bool near = outside[i] || (x > 0 && outside[i - 1]) || (x + 1 < w && outside[i + 1]) ||
                                      (y > 0 && outside[i - w]) || (y + 1 < h && outside[i + w]);
                    result[i] = near ? 0.0f : 1.0f - cover[i];
                }
            return result;
        }

        // A block in the game's key style (soft outline, charcoal fill darkening towards the rim) whose shape is given by
        // `distance`: the signed distance (pixels, negative inside) to the block's outline. Drawn over x0..x1, y0..y1;
        // `d`: pixels per texel of the reference disc (the outline's and rim's widths are in those).
        template <typename Distance>
        void drawBody(Canvas &canvas, float x0, float y0, float x1, float y1, float d, Distance distance,
                      const Palette &palette = kKeyPalette)
        {
            const float *kEdge = palette.edge, *kFill = palette.fill, *kShade = palette.shade;
            const float outerInset = 0.6f * d, innerInset = 1.85f * d, sigma = 1.2f * d;
            for (int y = std::max(0, static_cast<int>(y0)); y < std::min(canvas.height, static_cast<int>(std::ceil(y1))); ++y)
                for (int x = std::max(0, static_cast<int>(x0)); x < std::min(canvas.width, static_cast<int>(std::ceil(x1))); ++x)
                {
                    const float base = distance(x + 0.5f, y + 0.5f);
                    const float outer = std::clamp(0.5f - (base + outerInset), 0.0f, 1.0f);
                    if (outer <= 0.0f)
                        continue;
                    const float inside = base + innerInset;
                    const float inner = std::clamp(0.5f - inside, 0.0f, 1.0f);
                    // the fill darkens towards the rim like a blurred edge (a Gaussian of `sigma` across it)
                    const float shade = std::clamp(0.5f + 0.8f * std::erf(-inside / (sigma * 1.41421356f)), 0.0f, 1.0f);
                    float color[3];
                    for (int c = 0; c < 3; ++c)
                        color[c] = (kShade[c] + (kFill[c] - kShade[c]) * shade) * inner + kEdge[c] * (1.0f - inner);
                    canvas.over(x, y, color, outer);
                }
        }

        // A key label as coverage in a buffer at (x, y) of the canvas.
        struct Mask
        {
            int x = 0;
            int y = 0;
            int w = 0;
            int h = 0;
            std::vector<float> a;
        };

        // The label of Kenney's key `art` (the holes cut into it) centred on (cx, cy) and as large as fits maxW x maxH
        // pixels, with `margin` empty pixels round it in the buffer.
        Mask labelMask(NSVGrasterizer *rasterizer, const std::string &art, float cx, float cy, float maxW, float maxH, int margin)
        {
            Mask mask;
            Svg svg(art::find(art));
            if (!svg.image || maxW <= 0.0f || maxH <= 0.0f)
                return mask;
            // Where the label is in the art: drawn once at 4 pixels per unit.
            constexpr float kProbe = 4.0f;
            constexpr int kMargin = 2;
            const int probeW = static_cast<int>(std::ceil(svg.width() * kProbe)) + 2 * kMargin;
            const int probeH = static_cast<int>(std::ceil(svg.height() * kProbe)) + 2 * kMargin;
            const std::vector<float> probe =
                holes(coverage(rasterizer, svg, probeW, probeH, kMargin, kMargin, kProbe, Shapes::All), probeW, probeH);
            int lx0 = probeW, ly0 = probeH, lx1 = -1, ly1 = -1;
            for (int y = 0; y < probeH; ++y)
                for (int x = 0; x < probeW; ++x)
                    if (probe[static_cast<size_t>(y) * probeW + x] > 0.02f)
                    {
                        lx0 = std::min(lx0, x);
                        ly0 = std::min(ly0, y);
                        lx1 = std::max(lx1, x);
                        ly1 = std::max(ly1, y);
                    }
            if (lx1 < 0)
                return mask;
            const float labelW = (lx1 + 1 - lx0) / kProbe, labelH = (ly1 + 1 - ly0) / kProbe; // units
            const float labelCx = ((lx0 + lx1 + 1) * 0.5f - kMargin) / kProbe;               // units from the drawn part's left
            const float labelCy = ((ly0 + ly1 + 1) * 0.5f - kMargin) / kProbe;
            const float scale = std::min(maxW / labelW, maxH / labelH);
            const float artX = cx - labelCx * scale;
            const float artY = cy - labelCy * scale;
            const int edge = kMargin + std::max(0, margin);
            mask.x = static_cast<int>(std::floor(artX)) - edge;
            mask.y = static_cast<int>(std::floor(artY)) - edge;
            mask.w = static_cast<int>(std::ceil(svg.width() * scale)) + 2 * edge + 1;
            mask.h = static_cast<int>(std::ceil(svg.height() * scale)) + 2 * edge + 1;
            mask.a = holes(coverage(rasterizer, svg, mask.w, mask.h, artX - mask.x, artY - mask.y, scale, Shapes::All), mask.w, mask.h);
            return mask;
        }

        // That label inside the fill of the block `distance` describes (drawBody).
        template <typename Distance>
        void drawLabel(Canvas &canvas, NSVGrasterizer *rasterizer, const std::string &art, float cx, float cy, float maxW, float maxH,
                       float d, Distance distance, const Palette &palette = kKeyPalette)
        {
            const float *kLabel = palette.label;
            const Mask label = labelMask(rasterizer, art, cx, cy, maxW, maxH, 0);
            const float innerInset = 1.85f * d;
            for (int y = 0; y < label.h; ++y)
                for (int x = 0; x < label.w; ++x)
                {
                    const float a = label.a[static_cast<size_t>(y) * label.w + x];
                    if (a <= 0.0f)
                        continue;
                    const int px = label.x + x, py = label.y + y;
                    const float inner = std::clamp(0.5f - (distance(px + 0.5f, py + 0.5f) + innerInset), 0.0f, 1.0f);
                    canvas.over(px, py, kLabel, a * inner);
                }
        }

        // A key filling (x0, y0, w, h) (pixels) with the label of Kenney's `art`: the label takes the middle, at most 64%
        // of the key's width and 52% of its height (the game's ✕ ○ △ fill about 65% of their disc).
        void drawKey(Canvas &canvas, NSVGrasterizer *rasterizer, const std::string &art, float x0, float y0, float w, float h,
                     const Palette &palette = kKeyPalette)
        {
            const float size = std::min(w, h);
            const float d = size / kReference;
            const float radius = 0.30f * size;
            const auto shape = [=](float px, float py) { return roundedRectDistance(px, py, x0, y0, x0 + w, y0 + h, radius); };
            drawBody(canvas, x0, y0, x0 + w, y0 + h, d, shape, palette);
            drawLabel(canvas, rasterizer, art, x0 + w * 0.5f, y0 + h * 0.5f, w - 0.36f * size, 0.52f * size, d, shape, palette);
        }

        // `radius` pixels of dilation of a coverage buffer (a disc, its edge anti-aliased).
        std::vector<float> dilate(const std::vector<float> &cover, int w, int h, float radius)
        {
            const int reach = static_cast<int>(std::ceil(radius + 0.5f));
            std::vector<float> result(cover.size(), 0.0f);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    float best = 0.0f;
                    for (int dy = -reach; dy <= reach; ++dy)
                        for (int dx = -reach; dx <= reach; ++dx)
                        {
                            const int sx = x + dx, sy = y + dy;
                            if (sx < 0 || sy < 0 || sx >= w || sy >= h)
                                continue;
                            const float weight = std::clamp(radius + 0.5f - std::hypot(static_cast<float>(dx), static_cast<float>(dy)), 0.0f, 1.0f);
                            best = std::max(best, weight * cover[static_cast<size_t>(sy) * w + sx]);
                        }
                    result[static_cast<size_t>(y) * w + x] = best;
                }
            return result;
        }

        // A mouse filling (x0, y0, w, h): Kenney's mouse with its body in the game's charcoal, the pressed part in the
        // label colour and the game's outline round the whole (it also fills the gaps between the parts). `litGrow`
        // (art units) grows the pressed part by that much all round, ringed in the outline colour: the wheel, which at
        // Kenney's size is a dash at the symbols' size, fills the slot it sits in.
        void drawMouse(Canvas &canvas, NSVGrasterizer *rasterizer, const std::string &art, float x0, float y0, float w, float h,
                       float litGrow = 0.0f, const Palette &palette = kKeyPalette)
        {
            const float *kEdge = palette.edge, *kFill = palette.fill, *kLabel = palette.label;
            Svg svg(art::find(art));
            if (!svg.image || svg.width() <= 0.0f || svg.height() <= 0.0f)
                return;
            const float d = std::min(w, h) / kReference;
            const float outline = 0.9f * d;
            const float scale = std::min((w - 2.0f * outline) / svg.width(), (h - 2.0f * outline) / svg.height());
            const float artX = x0 + (w - svg.width() * scale) * 0.5f;
            const float artY = y0 + (h - svg.height() * scale) * 0.5f;
            const int margin = static_cast<int>(std::ceil(outline)) + 2;
            const int bx = static_cast<int>(std::floor(artX)) - margin;
            const int by = static_cast<int>(std::floor(artY)) - margin;
            const int bw = static_cast<int>(std::ceil(svg.width() * scale)) + 2 * margin + 1;
            const int bh = static_cast<int>(std::ceil(svg.height() * scale)) + 2 * margin + 1;
            const std::vector<float> body = coverage(rasterizer, svg, bw, bh, artX - bx, artY - by, scale, Shapes::Light);
            std::vector<float> lit = coverage(rasterizer, svg, bw, bh, artX - bx, artY - by, scale, Shapes::Dark);
            std::vector<float> ring;
            if (litGrow > 0.0f)
            {
                lit = dilate(lit, bw, bh, litGrow * scale);
                ring = dilate(lit, bw, bh, 0.8f * outline);
            }
            std::vector<float> all(body.size());
            for (size_t i = 0; i < all.size(); ++i)
                all[i] = std::max(body[i], lit[i]);
            const std::vector<float> edge = dilate(all, bw, bh, outline);
            for (int y = 0; y < bh; ++y)
                for (int x = 0; x < bw; ++x)
                {
                    const size_t i = static_cast<size_t>(y) * bw + x;
                    canvas.over(bx + x, by + y, kEdge, edge[i]);
                    canvas.over(bx + x, by + y, kFill, body[i]);
                    if (!ring.empty())
                        canvas.over(bx + x, by + y, kEdge, ring[i]);
                    canvas.over(bx + x, by + y, kLabel, lit[i]);
                }
        }

        // A wheel step (Kenney's mouse_scroll_up/down draws its arrow as part of the body, so it would vanish in the
        // charcoal): the mouse with its wheel lit, and a light arrow with the game's outline above it (up) or below it.
        // The wheel is grown by 2 of Kenney's 64 units all round (6x14 to 10x18, filling its slot) and ringed: at his size
        // it read as a dash, not a lit wheel.
        void drawWheel(Canvas &canvas, NSVGrasterizer *rasterizer, bool up, float x0, float y0, float w, float h,
                       const Palette &palette = kKeyPalette)
        {
            const float *kEdge = palette.edge, *kLabel = palette.label;
            const float d = std::min(w, h) / kReference;
            const float arrowH = 0.32f * h;
            const float mouseH = h - 0.8f * arrowH;
            drawMouse(canvas, rasterizer, "mouse_scroll", x0, up ? y0 + h - mouseH : y0, w, mouseH, 2.0f, palette);
            const float outline = 0.9f * d;
            const float cy = up ? y0 + arrowH * 0.5f : y0 + h - arrowH * 0.5f;
            const Mask arrow = labelMask(rasterizer, up ? "keyboard_arrow_up" : "keyboard_arrow_down", x0 + w * 0.5f, cy, 0.55f * w,
                                         arrowH - 2.0f * outline, static_cast<int>(std::ceil(outline)) + 1);
            if (arrow.a.empty())
                return;
            const std::vector<float> edge = dilate(arrow.a, arrow.w, arrow.h, outline);
            for (int y = 0; y < arrow.h; ++y)
                for (int x = 0; x < arrow.w; ++x)
                {
                    const size_t i = static_cast<size_t>(y) * arrow.w + x;
                    canvas.over(arrow.x + x, arrow.y + y, kEdge, edge[i]);
                    canvas.over(arrow.x + x, arrow.y + y, kLabel, arrow.a[i]);
                }
        }

        // The D-pad's directions: the game's own D-pad outline (a plus filling the symbol's box, arms a little over a third
        // of it wide) in the key style, each direction's key label in its arm (keys: up, right, down, left).
        void drawDpad(Canvas &canvas, NSVGrasterizer *rasterizer, const std::vector<std::string> &keys, float x0, float y0, float w,
                      float h)
        {
            const float size = std::min(w, h);
            const float d = size / kReference;
            const float arm = 0.38f * size;
            const float radius = 0.30f * arm;
            const float cx = x0 + w * 0.5f, cy = y0 + h * 0.5f;
            const auto shape = [=](float px, float py)
            {
                return std::min(roundedRectDistance(px, py, x0, cy - arm * 0.5f, x0 + w, cy + arm * 0.5f, radius),
                                roundedRectDistance(px, py, cx - arm * 0.5f, y0, cx + arm * 0.5f, y0 + h, radius));
            };
            drawBody(canvas, x0, y0, x0 + w, y0 + h, d, shape);
            // each label just inside its arm's end
            const float label = 0.62f * arm;
            const float reach = 2.35f * d + label * 0.5f;
            drawLabel(canvas, rasterizer, keys[0], cx, y0 + reach, label, label, d, shape);
            drawLabel(canvas, rasterizer, keys[1], x0 + w - reach, cy, label, label, d, shape);
            drawLabel(canvas, rasterizer, keys[2], cx, y0 + h - reach, label, label, d, shape);
            drawLabel(canvas, rasterizer, keys[3], x0 + reach, cy, label, label, d, shape);
        }

        // Draws `content` (canvas, rasterizer, pixels per texel) over a texW x texH texel rectangle into rgba (width x
        // height pixels, straight alpha): over the game's own texture at the PS2 texture's size, then scaled up the way
        // the GS scales that texture (GSGeneratedReplacements.cpp Upscale: texel centres, edges clamped, bilinear when the
        // game samples it bilinearly), so it is as soft as the game's art beside it; over a texture pack's image at the
        // pack's scale. Supersampled to at least 8 pixels per texel. Transparent texels take `clear` (the outline's
        // colour), so that filtering at the edge blends towards it.
        template <typename Content>
        void renderRect(uint8_t *rgba, uint32_t width, uint32_t height, uint32_t pitch, uint32_t flags, int texW, int texH,
                        const float clear[3], Content content)
        {
            const bool pack = (flags & ps2x::gs::kGeneratedPackBase) != 0u;
            const bool linear = (flags & ps2x::gs::kGeneratedLinear) != 0u;
            const float sx = static_cast<float>(width) / texW, sy = static_cast<float>(height) / texH;
            const int drawn = pack ? std::max(1, static_cast<int>(std::lround(std::min(sx, sy)))) : 1;
            const int ss = std::max(1, static_cast<int>(std::ceil(8.0f / drawn)));
            Canvas canvas(texW * drawn * ss, texH * drawn * ss);
            NSVGrasterizer *rasterizer = nsvgCreateRasterizer();
            if (!rasterizer)
                return;
            content(canvas, rasterizer, static_cast<float>(drawn * ss));
            nsvgDeleteRasterizer(rasterizer);

            // Down to `drawn` pixels per texel (box filter), straight alpha.
            const int smallW = texW * drawn, smallH = texH * drawn;
            std::vector<float> small(static_cast<size_t>(smallW) * smallH * 4u, 0.0f);
            const float area = 1.0f / static_cast<float>(ss * ss);
            for (int y = 0; y < smallH; ++y)
                for (int x = 0; x < smallW; ++x)
                {
                    float sum[4] = {};
                    for (int dy = 0; dy < ss; ++dy)
                        for (int dx = 0; dx < ss; ++dx)
                        {
                            const float *p = &canvas.pixels[(static_cast<size_t>(y * ss + dy) * canvas.width + (x * ss + dx)) * 4u];
                            for (int c = 0; c < 4; ++c)
                                sum[c] += p[c];
                        }
                    float *out = &small[(static_cast<size_t>(y) * smallW + x) * 4u];
                    const float a = std::clamp(sum[3] * area, 0.0f, 1.0f);
                    for (int c = 0; c < 3; ++c)
                        out[c] = a > 1e-4f ? std::clamp(sum[c] * area / a, 0.0f, 1.0f) : clear[c];
                    out[3] = a;
                }
            // Up to the rectangle.
            const auto sample = [&](int x, int y, int c)
            {
                x = std::clamp(x, 0, smallW - 1);
                y = std::clamp(y, 0, smallH - 1);
                return small[(static_cast<size_t>(y) * smallW + x) * 4u + static_cast<size_t>(c)];
            };
            for (uint32_t y = 0; y < height; ++y)
            {
                uint8_t *out = rgba + static_cast<size_t>(y) * pitch;
                const float v = (y + 0.5f) * smallH / static_cast<float>(height) - 0.5f;
                const int y0 = static_cast<int>(std::floor(v));
                const float fy = v - y0;
                for (uint32_t x = 0; x < width; ++x, out += 4)
                {
                    const float u = (x + 0.5f) * smallW / static_cast<float>(width) - 0.5f;
                    const int x0 = static_cast<int>(std::floor(u));
                    const float fx = u - x0;
                    for (int c = 0; c < 4; ++c)
                    {
                        float value;
                        if (linear)
                        {
                            const float top = sample(x0, y0, c) + (sample(x0 + 1, y0, c) - sample(x0, y0, c)) * fx;
                            const float bottom = sample(x0, y0 + 1, c) + (sample(x0 + 1, y0 + 1, c) - sample(x0, y0 + 1, c)) * fx;
                            value = top + (bottom - top) * fy;
                        }
                        else
                            value = sample(static_cast<int>(std::floor((x + 0.5f) * smallW / static_cast<float>(width))),
                                           static_cast<int>(std::floor((y + 0.5f) * smallH / static_cast<float>(height))), c);
                        out[c] = static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
                    }
                }
            }
        }

        // A key, mouse button, wheel step or the D-pad's directions (keySpecFor) filling (x0, y0, w, h) (pixels); the D-pad
        // always in the game's key style.
        void drawKeySpec(Canvas &canvas, NSVGrasterizer *rasterizer, const std::string &spec, float x0, float y0, float w, float h,
                         const Palette &palette)
        {
            if (spec.rfind("dpad:", 0) == 0)
            {
                std::vector<std::string> keys;
                for (size_t begin = 5u; begin <= spec.size();)
                {
                    const size_t end = std::min(spec.find(',', begin), spec.size());
                    keys.push_back(spec.substr(begin, end - begin));
                    begin = end + 1u;
                }
                if (keys.size() == 4u)
                    drawDpad(canvas, rasterizer, keys, x0, y0, w, h);
            }
            else if (spec == "mouse_scroll_up" || spec == "mouse_scroll_down")
                drawWheel(canvas, rasterizer, spec == "mouse_scroll_up", x0, y0, w, h, palette);
            else if (spec.rfind("mouse_", 0) == 0)
                drawMouse(canvas, rasterizer, spec, x0, y0, w, h, 0.0f, palette);
            else
                drawKey(canvas, rasterizer, spec, x0, y0, w, h, palette);
        }

        // A keycap (the keyboard style) into its rectangle, the cell and a texel round it: in the game's key style, or in
        // the piece's own colours.
        void drawKeyPiece(const Piece &cap, uint8_t *rgba, uint32_t width, uint32_t height, uint32_t pitch, uint32_t flags)
        {
            const Palette palette = cap.colours ? paletteOf(*cap.colours) : kKeyPalette;
            renderRect(rgba, width, height, pitch, flags, static_cast<int>(cap.w + 3u), static_cast<int>(cap.h + 3u), palette.edge,
                       [&](Canvas &canvas, NSVGrasterizer *rasterizer, float texel)
                       {
                           drawKeySpec(canvas, rasterizer, cap.spec, (1.0f + cap.box.x) * texel, (1.0f + cap.box.y) * texel,
                                       cap.box.w * texel, cap.box.h * texel, palette);
                       });
        }

        // ---- The controller styles, made from the game's own pixels (the composition's base) ----
        //
        // As chosen on samples: the game's dark ✕ disc with its mark removed and the font's own capitals on it
        // in the style's colour; a shoulder's letters on the game's L2/R2 shield or R1 block with its label removed; the
        // Menu and + icons light with the letters' dark outline. Made at the composition's scale from its base (the
        // game's texture scaled up the way the GS scales it, or a texture pack's image), so they are as soft (or as
        // sharp) as the game's symbols beside them.

        // Premultiplied RGBA, 0..1.
        struct Image
        {
            int w = 0;
            int h = 0;
            std::vector<float> px;

            Image() = default;
            Image(int width, int height)
                : w(std::max(0, width)), h(std::max(0, height)), px(static_cast<size_t>(std::max(0, width)) * std::max(0, height) * 4u, 0.0f)
            {
            }
            float *at(int x, int y) { return &px[(static_cast<size_t>(y) * w + x) * 4u]; }
            const float *at(int x, int y) const { return &px[(static_cast<size_t>(y) * w + x) * 4u]; }
        };

        int basePixel(double texel, double scale)
        {
            return static_cast<int>(std::lround(texel * scale));
        }

        // Texels (x, y, w, h) of the base at its scale, its alpha (the GS's: 0x80 opaque) as 0..1.
        Image readBase(const ps2x::gs::GeneratedBase &base, double x, double y, double w, double h)
        {
            const int x0 = basePixel(x, base.scaleX), y0 = basePixel(y, base.scaleY);
            Image image(basePixel(x + w, base.scaleX) - x0, basePixel(y + h, base.scaleY) - y0);
            for (int py = 0; py < image.h; ++py)
                for (int px = 0; px < image.w; ++px)
                {
                    const int sx = x0 + px, sy = y0 + py;
                    if (sx < 0 || sy < 0 || sx >= static_cast<int>(base.width) || sy >= static_cast<int>(base.height))
                        continue;
                    const uint8_t *p = base.rgba + static_cast<size_t>(sy) * base.pitch + static_cast<size_t>(sx) * 4u;
                    const float a = std::min(1.0f, p[3] / 128.0f);
                    float *o = image.at(px, py);
                    for (int c = 0; c < 3; ++c)
                        o[c] = p[c] / 255.0f * a;
                    o[3] = a;
                }
            return image;
        }

        void over(Image &dst, const Image &src, int x, int y)
        {
            for (int sy = 0; sy < src.h; ++sy)
                for (int sx = 0; sx < src.w; ++sx)
                {
                    const int dx = x + sx, dy = y + sy;
                    if (dx < 0 || dy < 0 || dx >= dst.w || dy >= dst.h)
                        continue;
                    const float *s = src.at(sx, sy);
                    if (s[3] <= 0.0f)
                        continue;
                    float *d = dst.at(dx, dy);
                    const float keep = 1.0f - s[3];
                    for (int c = 0; c < 4; ++c)
                        d[c] = s[c] + d[c] * keep;
                }
        }

        Image crop(const Image &src, int x, int y, int w, int h)
        {
            Image out(w, h);
            for (int py = 0; py < out.h; ++py)
                for (int px = 0; px < out.w; ++px)
                    if (x + px >= 0 && y + py >= 0 && x + px < src.w && y + py < src.h)
                        std::memcpy(out.at(px, py), src.at(x + px, y + py), 4u * sizeof(float));
            return out;
        }

        // Bilinear to w x h (texel centres, edges clamped).
        Image resize(const Image &src, int w, int h)
        {
            Image out(w, h);
            if (src.w == 0 || src.h == 0)
                return out;
            for (int y = 0; y < out.h; ++y)
            {
                const float v = (y + 0.5f) * src.h / static_cast<float>(out.h) - 0.5f;
                const int y0 = static_cast<int>(std::floor(v));
                const float fy = v - y0;
                const int ya = std::clamp(y0, 0, src.h - 1), yb = std::clamp(y0 + 1, 0, src.h - 1);
                for (int x = 0; x < out.w; ++x)
                {
                    const float u = (x + 0.5f) * src.w / static_cast<float>(out.w) - 0.5f;
                    const int x0 = static_cast<int>(std::floor(u));
                    const float fx = u - x0;
                    const int xa = std::clamp(x0, 0, src.w - 1), xb = std::clamp(x0 + 1, 0, src.w - 1);
                    float *o = out.at(x, y);
                    for (int c = 0; c < 4; ++c)
                    {
                        const float top = src.at(xa, ya)[c] + (src.at(xb, ya)[c] - src.at(xa, ya)[c]) * fx;
                        const float bottom = src.at(xa, yb)[c] + (src.at(xb, yb)[c] - src.at(xa, yb)[c]) * fx;
                        o[c] = top + (bottom - top) * fy;
                    }
                }
            }
            return out;
        }

        void straightColour(const float *p, float rgb[3])
        {
            for (int c = 0; c < 3; ++c)
                rgb[c] = p[3] > 1e-4f ? p[c] / p[3] : 0.0f;
        }

        struct Bounds
        {
            int x0 = 0;
            int y0 = 0;
            int x1 = 0;
            int y1 = 0;
            bool empty() const { return x1 <= x0 || y1 <= y0; }
        };

        // Where its alpha is above `threshold`.
        Bounds opaqueBounds(const Image &img, float threshold)
        {
            Bounds b{img.w, img.h, 0, 0};
            for (int y = 0; y < img.h; ++y)
                for (int x = 0; x < img.w; ++x)
                    if (img.at(x, y)[3] > threshold)
                    {
                        b.x0 = std::min(b.x0, x);
                        b.y0 = std::min(b.y0, y);
                        b.x1 = std::max(b.x1, x + 1);
                        b.y1 = std::max(b.y1, y + 1);
                    }
            return b;
        }

        // `steps` pixels of 4-neighbour dilation.
        std::vector<uint8_t> grow(std::vector<uint8_t> mask, int w, int h, int steps)
        {
            for (int step = 0; step < steps; ++step)
            {
                std::vector<uint8_t> next = mask;
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        if (mask[static_cast<size_t>(y) * w + x])
                        {
                            if (x > 0) next[static_cast<size_t>(y) * w + x - 1] = 1u;
                            if (x + 1 < w) next[static_cast<size_t>(y) * w + x + 1] = 1u;
                            if (y > 0) next[static_cast<size_t>(y - 1) * w + x] = 1u;
                            if (y + 1 < h) next[static_cast<size_t>(y + 1) * w + x] = 1u;
                        }
                mask = std::move(next);
            }
            return mask;
        }

        // Refills a round shape's marked pixels, and every pixel within `fillRadius` pixels of (cx, cy), from two radial
        // profiles of its unmarked pixels, the top half's and the bottom half's (the game lights its discs from above):
        // the median of each half-texel ring, rings the mark covers interpolated between the nearest measured ones (the
        // centre: the innermost), smoothed 1-2-1; a pixel blends the two by its height on the circle (the prototype's
        // profile_inpaint). No seam where the mark was, nothing of it left, the shape's own shading kept. The pixels in
        // `kept` (a light rim) are neither refilled nor measured.
        void refillRound(Image &img, const std::vector<uint8_t> &marked, float cx, float cy, float fillRadius, float pixelsPerTexel,
                         const std::vector<uint8_t> *kept = nullptr)
        {
            const size_t count = static_cast<size_t>(img.w) * img.h;
            std::vector<int> ring(count);
            std::vector<float> distance(count), height(count);
            int rings = 1;
            for (int y = 0; y < img.h; ++y)
                for (int x = 0; x < img.w; ++x)
                {
                    const size_t i = static_cast<size_t>(y) * img.w + x;
                    const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                    distance[i] = std::hypot(dx, dy);
                    height[i] = dy;
                    ring[i] = static_cast<int>(std::lround(distance[i] * 2.0f / pixelsPerTexel));
                    rings = std::max(rings, ring[i] + 1);
                }
            std::array<std::vector<std::array<float, 4>>, 2> profile;
            for (int half = 0; half < 2; ++half)
            {
                std::vector<std::array<std::vector<float>, 4>> samples(static_cast<size_t>(rings));
                for (size_t i = 0; i < count; ++i)
                    if (!marked[i] && !(kept && (*kept)[i]) && (half == 0) == (height[i] < 0.0f))
                        for (int c = 0; c < 4; ++c)
                            samples[static_cast<size_t>(ring[i])][static_cast<size_t>(c)].push_back(img.px[i * 4u + static_cast<size_t>(c)]);
                std::vector<std::array<float, 4>> known(static_cast<size_t>(rings));
                std::vector<bool> measured(static_cast<size_t>(rings), false);
                for (int r = 0; r < rings; ++r)
                {
                    auto &values = samples[static_cast<size_t>(r)];
                    if (values[0].size() < 3u)
                        continue;
                    for (int c = 0; c < 4; ++c)
                    {
                        std::vector<float> &v = values[static_cast<size_t>(c)];
                        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2u), v.end());
                        known[static_cast<size_t>(r)][static_cast<size_t>(c)] = v[v.size() / 2u];
                    }
                    measured[static_cast<size_t>(r)] = true;
                }
                std::vector<std::array<float, 4>> filled(static_cast<size_t>(rings), std::array<float, 4>{});
                for (int r = 0; r < rings; ++r)
                {
                    int lo = r, hi = r;
                    while (lo >= 0 && !measured[static_cast<size_t>(lo)])
                        --lo;
                    while (hi < rings && !measured[static_cast<size_t>(hi)])
                        ++hi;
                    if (lo >= 0 && hi < rings)
                    {
                        const float t = hi == lo ? 0.0f : static_cast<float>(r - lo) / static_cast<float>(hi - lo);
                        for (int c = 0; c < 4; ++c)
                            filled[static_cast<size_t>(r)][static_cast<size_t>(c)] =
                                known[static_cast<size_t>(lo)][static_cast<size_t>(c)] * (1.0f - t) + known[static_cast<size_t>(hi)][static_cast<size_t>(c)] * t;
                    }
                    else if (lo >= 0 || hi < rings)
                        filled[static_cast<size_t>(r)] = known[static_cast<size_t>(lo >= 0 ? lo : hi)];
                }
                profile[static_cast<size_t>(half)] = filled;
                for (int r = 1; r + 1 < rings; ++r)
                    for (int c = 0; c < 4; ++c)
                        profile[static_cast<size_t>(half)][static_cast<size_t>(r)][static_cast<size_t>(c)] =
                            (filled[static_cast<size_t>(r - 1)][static_cast<size_t>(c)] + 2.0f * filled[static_cast<size_t>(r)][static_cast<size_t>(c)] +
                             filled[static_cast<size_t>(r + 1)][static_cast<size_t>(c)]) * 0.25f;
            }
            for (size_t i = 0; i < count; ++i)
            {
                if ((kept && (*kept)[i]) || (!marked[i] && distance[i] >= fillRadius))
                    continue;
                const float t = std::clamp((height[i] / std::max(distance[i], 1e-3f) + 1.0f) * 0.5f, 0.0f, 1.0f);
                for (int c = 0; c < 4; ++c)
                    img.px[i * 4u + static_cast<size_t>(c)] = profile[0][static_cast<size_t>(ring[i])][static_cast<size_t>(c)] * (1.0f - t) +
                                                              profile[1][static_cast<size_t>(ring[i])][static_cast<size_t>(c)] * t;
            }
        }

        // A disc without its mark: the mark's strokes (saturated), what is light within a texel of their reach from the
        // centre (cx, cy), and a texel round them, refilled from the disc's rings (refillRound). Light beyond that is the
        // disc's own rim (a disc lit along its edge), kept as it is. `box`: the disc's size, texels. `limit`: pixels
        // farther than that from the centre are neither the mark nor measured (a disc painted over a background).
        void removeDiscMark(Image &img, float cx, float cy, float box, float pixelsPerTexel,
                            float limit = std::numeric_limits<float>::max())
        {
            const size_t count = static_cast<size_t>(img.w) * img.h;
            std::vector<uint8_t> marked(count, 0u), rim(count, 0u), light(count, 0u);
            float reach = 0.0f;
            bool strokes = false;
            for (int y = 0; y < img.h; ++y)
                for (int x = 0; x < img.w; ++x)
                {
                    float rgb[3];
                    straightColour(img.at(x, y), rgb);
                    const float high = std::max({rgb[0], rgb[1], rgb[2]});
                    const size_t i = static_cast<size_t>(y) * img.w + x;
                    if (std::hypot(x + 0.5f - cx, y + 0.5f - cy) >= limit)
                        rim[i] = 1u;
                    else if (high - std::min({rgb[0], rgb[1], rgb[2]}) > 0.06f)
                    {
                        marked[i] = 1u;
                        strokes = true;
                        reach = std::max(reach, std::hypot(x + 0.5f - cx, y + 0.5f - cy));
                    }
                    else if (high > 0.40f)
                        light[i] = 1u;
                }
            // (a light mark with no colour: all of it)
            reach = strokes ? reach + pixelsPerTexel : std::numeric_limits<float>::max();
            for (int y = 0; y < img.h; ++y)
                for (int x = 0; x < img.w; ++x)
                {
                    const size_t i = static_cast<size_t>(y) * img.w + x;
                    if (light[i])
                        (std::hypot(x + 0.5f - cx, y + 0.5f - cy) < reach ? marked : rim)[i] = 1u;
                }
            marked = grow(std::move(marked), img.w, img.h, static_cast<int>(std::lround(pixelsPerTexel)));
            refillRound(img, marked, cx, cy, (box * 0.5f - 1.5f) * pixelsPerTexel, pixelsPerTexel, &rim);
        }

        // A light label with its dark outline removed from a flat shape (the game's L2/R2 shield, R1 block): the label's
        // box (its light pixels' bounds, grown by a texel) refilled along each row between the shape's pixels just
        // outside the box (the prototype's erase_rect).
        void eraseLabel(Image &img, float pixelsPerTexel)
        {
            std::vector<uint8_t> inside(static_cast<size_t>(img.w) * img.h, 0u);
            Bounds label{img.w, img.h, 0, 0};
            for (int y = 0; y < img.h; ++y)
                for (int x = 0; x < img.w; ++x)
                {
                    const float *p = img.at(x, y);
                    if (p[3] <= 0.6f)
                        continue;
                    inside[static_cast<size_t>(y) * img.w + x] = 1u;
                    float rgb[3];
                    straightColour(p, rgb);
                    const float lum = (rgb[0] + rgb[1] + rgb[2]) / 3.0f;
                    const float sat = std::max({rgb[0], rgb[1], rgb[2]}) - std::min({rgb[0], rgb[1], rgb[2]});
                    if (lum > 0.5f && sat < 0.3f)
                    {
                        label.x0 = std::min(label.x0, x);
                        label.y0 = std::min(label.y0, y);
                        label.x1 = std::max(label.x1, x + 1);
                        label.y1 = std::max(label.y1, y + 1);
                    }
                }
            if (label.empty())
                return;
            const int margin = static_cast<int>(std::lround(pixelsPerTexel));
            label = {std::max(0, label.x0 - margin), std::max(0, label.y0 - margin), std::min(img.w, label.x1 + margin), std::min(img.h, label.y1 + margin)};
            for (int y = label.y0; y < label.y1; ++y)
            {
                int left = -1, right = -1;
                for (int x = label.x0 - 1; x >= 0 && left < 0; --x)
                    if (inside[static_cast<size_t>(y) * img.w + x])
                        left = x;
                for (int x = label.x1; x < img.w && right < 0; ++x)
                    if (inside[static_cast<size_t>(y) * img.w + x])
                        right = x;
                if (left < 0 && right < 0)
                    continue;
                for (int x = label.x0; x < label.x1; ++x)
                {
                    if (!inside[static_cast<size_t>(y) * img.w + x])
                        continue;
                    float *o = img.at(x, y);
                    if (left >= 0 && right >= 0)
                    {
                        const float t = static_cast<float>(x - left) / static_cast<float>(right - left);
                        for (int c = 0; c < 4; ++c)
                            o[c] = img.at(left, y)[c] * (1.0f - t) + img.at(right, y)[c] * t;
                    }
                    else
                        std::memcpy(o, img.at(left >= 0 ? left : right, y), 4u * sizeof(float));
                }
            }
        }

        // A light label removed from a dark shape painted over a light background (a shield in a picture): the label is the
        // light texels the shape encloses (those the image's border cannot reach through light texels) and a texel round
        // them inside the shape, refilled along each row between the shape's texels beside them.
        void eraseEnclosedLabel(Image &img)
        {
            const size_t count = static_cast<size_t>(img.w) * img.h;
            std::vector<uint8_t> light(count, 0u), outside(count, 0u), label(count, 0u);
            for (size_t i = 0; i < count; ++i)
            {
                float rgb[3];
                straightColour(&img.px[i * 4u], rgb);
                light[i] = (rgb[0] + rgb[1] + rgb[2]) / 3.0f > 0.45f ? 1u : 0u;
            }
            std::vector<size_t> stack;
            const auto reach = [&](int x, int y)
            {
                const size_t i = static_cast<size_t>(y) * img.w + x;
                if (light[i] && !outside[i])
                {
                    outside[i] = 1u;
                    stack.push_back(i);
                }
            };
            for (int x = 0; x < img.w; ++x)
            {
                reach(x, 0);
                reach(x, img.h - 1);
            }
            for (int y = 0; y < img.h; ++y)
            {
                reach(0, y);
                reach(img.w - 1, y);
            }
            while (!stack.empty())
            {
                const size_t i = stack.back();
                stack.pop_back();
                const int x = static_cast<int>(i % img.w), y = static_cast<int>(i / img.w);
                if (x > 0) reach(x - 1, y);
                if (x + 1 < img.w) reach(x + 1, y);
                if (y > 0) reach(x, y - 1);
                if (y + 1 < img.h) reach(x, y + 1);
            }
            for (size_t i = 0; i < count; ++i)
                label[i] = light[i] && !outside[i] ? 1u : 0u;
            // the label's anti-aliased edge: a texel round it, not the background's
            std::vector<uint8_t> grown = grow(label, img.w, img.h, 1);
            for (size_t i = 0; i < count; ++i)
                label[i] = grown[i] && !outside[i] ? 1u : 0u;
            for (int y = 0; y < img.h; ++y)
                for (int x = 0; x < img.w; ++x)
                {
                    if (!label[static_cast<size_t>(y) * img.w + x])
                        continue;
                    int left = x - 1, right = x + 1;
                    while (left >= 0 && (label[static_cast<size_t>(y) * img.w + left] || outside[static_cast<size_t>(y) * img.w + left]))
                        --left;
                    while (right < img.w && (label[static_cast<size_t>(y) * img.w + right] || outside[static_cast<size_t>(y) * img.w + right]))
                        ++right;
                    float *o = img.at(x, y);
                    if (left >= 0 && right < img.w)
                    {
                        const float t = static_cast<float>(x - left) / static_cast<float>(right - left);
                        for (int c = 0; c < 4; ++c)
                            o[c] = img.at(left, y)[c] * (1.0f - t) + img.at(right, y)[c] * t;
                    }
                    else if (left >= 0 || right < img.w)
                        std::memcpy(o, img.at(left >= 0 ? left : right, y), 4u * sizeof(float));
                }
        }

        // A word of the font's own capitals (read from the base), tight, scaled by `scale` of the font's size; its
        // white turned to `rgb` with its dark outline kept when rgb is given (the prototype's letters and tint_letter).
        Image capitals(const Font &font, const ps2x::gs::GeneratedBase &base, std::string_view text, float scale, const uint8_t *rgb,
                       float gapTexels)
        {
            std::vector<std::pair<Image, Bounds>> parts;
            for (char ch : text)
            {
                const Letter *letter = nullptr;
                for (size_t i = 0; i < font.letterCount; ++i)
                    if (font.letters[i].ch == ch)
                        letter = &font.letters[i];
                if (!letter)
                    return {};
                Image img = readBase(base, letter->x, letter->y, letter->w + 1.0, letter->h + 1.0);
                const Bounds b = opaqueBounds(img, 0.05f);
                if (b.empty())
                    return {};
                parts.emplace_back(std::move(img), b);
            }
            if (parts.empty())
                return {};
            int top = parts[0].second.y0, bottom = parts[0].second.y1, width = 0;
            const int gap = static_cast<int>(std::lround(gapTexels * base.scaleX));
            for (const auto &[img, b] : parts)
            {
                top = std::min(top, b.y0);
                bottom = std::max(bottom, b.y1);
                width += b.x1 - b.x0;
            }
            width += gap * static_cast<int>(parts.size() - 1u);
            Image word(width, bottom - top);
            int x = 0;
            for (const auto &[img, b] : parts)
            {
                over(word, crop(img, b.x0, top, b.x1 - b.x0, bottom - top), x, 0);
                x += b.x1 - b.x0 + gap;
            }
            if (rgb)
                for (size_t i = 0; i < word.px.size(); i += 4u)
                {
                    float *p = &word.px[i];
                    if (p[3] <= 0.0f)
                        continue;
                    float col[3];
                    straightColour(p, col);
                    const float lum = (col[0] + col[1] + col[2]) / 3.0f;
                    for (int c = 0; c < 3; ++c)
                        p[c] = (lum * rgb[c] / 255.0f + (1.0f - lum) * col[c] * 0.6f) * p[3];
                }
            return resize(word, std::max(1, static_cast<int>(std::lround(word.w * scale))), std::max(1, static_cast<int>(std::lround(word.h * scale))));
        }

        // An 8-bit straight-alpha buffer as an Image.
        Image fromRgba8(const std::vector<uint8_t> &rgba, uint32_t width, uint32_t height)
        {
            Image img(static_cast<int>(width), static_cast<int>(height));
            for (size_t i = 0; i < img.px.size(); i += 4u)
            {
                const float a = rgba[i + 3u] / 255.0f;
                for (size_t c = 0; c < 3u; ++c)
                    img.px[i + c] = rgba[i + c] / 255.0f * a;
                img.px[i + 3u] = a;
            }
            return img;
        }

        void toRgba8(const Image &img, uint8_t *rgba, uint32_t width, uint32_t height, uint32_t pitch)
        {
            for (uint32_t y = 0; y < height && static_cast<int>(y) < img.h; ++y)
                for (uint32_t x = 0; x < width && static_cast<int>(x) < img.w; ++x)
                {
                    const float *p = img.at(static_cast<int>(x), static_cast<int>(y));
                    uint8_t *o = rgba + static_cast<size_t>(y) * pitch + static_cast<size_t>(x) * 4u;
                    const float a = std::clamp(p[3], 0.0f, 1.0f);
                    for (int c = 0; c < 3; ++c)
                        o[c] = static_cast<uint8_t>(std::clamp(a > 1e-4f ? p[c] / a : 0.0f, 0.0f, 1.0f) * 255.0f + 0.5f);
                    o[3] = static_cast<uint8_t>(a * 255.0f + 0.5f);
                }
        }

        // The Menu button's three bars, the + button's cross, the View button's two overlapping frames or the - button's
        // bar, light with the letters' dark outline, drawn at the texture's own resolution and scaled up the way the
        // texture is (renderRect): a texW x texH texel rectangle at width x height pixels, the icon centred on (cx, cy)
        // texels of it.
        Image icon(std::string_view name, int texW, int texH, float cx, float cy, uint32_t width, uint32_t height, uint32_t flags)
        {
            struct Bar
            {
                float x, y, w, h;
                bool frame = false; // its outline only, 1.6 texels wide
            };
            std::vector<Bar> bars;
            if (name == "menu")
                bars = {{0.0f, -3.3f, 10.0f, 1.7f}, {0.0f, 0.0f, 10.0f, 1.7f}, {0.0f, 3.3f, 10.0f, 1.7f}};
            else if (name == "view")
                bars = {{-1.6f, -1.4f, 7.6f, 6.2f, true}, {1.6f, 1.4f, 7.6f, 6.2f, true}};
            else if (name == "minus")
                bars = {{0.0f, 0.0f, 11.0f, 2.6f}};
            else
                bars = {{0.0f, 0.0f, 11.0f, 2.6f}, {0.0f, 0.0f, 2.6f, 11.0f}};
            constexpr float kDark[3] = {0.04f, 0.06f, 0.12f};
            const float light[3] = {kLight[0] / 255.0f, kLight[1] / 255.0f, kLight[2] / 255.0f};
            std::vector<uint8_t> rgba(static_cast<size_t>(width) * height * 4u, 0u);
            renderRect(rgba.data(), width, height, width * 4u, flags, texW, texH, kDark,
                       [&](Canvas &canvas, NSVGrasterizer *, float texel)
                       {
                           for (int y = 0; y < canvas.height; ++y)
                               for (int x = 0; x < canvas.width; ++x)
                               {
                                   const float px = (x + 0.5f) / texel, py = (y + 0.5f) / texel;
                                   float d = 1e9f;
                                   for (const Bar &bar : bars)
                                   {
                                       const float e = roundedRectDistance(px, py, cx + bar.x - bar.w * 0.5f, cy + bar.y - bar.h * 0.5f,
                                                                           cx + bar.x + bar.w * 0.5f, cy + bar.y + bar.h * 0.5f, 0.0f);
                                       d = std::min(d, bar.frame ? std::fabs(e) - 0.8f : e);
                                   }
                                   if (d <= 0.0f)
                                       canvas.over(x, y, light, 1.0f);
                                   else if (d <= 1.1f)
                                       canvas.over(x, y, kDark, 1.0f);
                               }
                       });
            return fromRgba8(rgba, width, height);
        }

        // An Xbox or Nintendo symbol (padSpecFor: "pad:<style>:<shape>:<element>") into its rectangle, from the
        // composition's base: false when it cannot be made (the cell keeps the free texels).
        bool drawPadPiece(const Font &font, const Piece &piece, uint8_t *rgba, uint32_t width, uint32_t height, uint32_t pitch,
                          uint32_t flags, const ps2x::gs::GeneratedBase &base)
        {
            const std::string_view spec = piece.spec;
            const size_t a = spec.find(':', 4u), b = a == std::string_view::npos ? a : spec.find(':', a + 1u);
            if (spec.rfind("pad:", 0) != 0 || b == std::string_view::npos)
                return false;
            const Style style = spec.substr(4u, a - 4u) == "xbox" ? Style::Xbox : Style::Nintendo;
            const uint16_t shapeCode = static_cast<uint16_t>(std::strtoul(std::string(spec.substr(a + 1u, b - a - 1u)).c_str(), nullptr, 16));
            const PadLabel label = padLabel(style, spec.substr(b + 1u));
            const Cell *shape = cellOf(font, shapeCode);
            if (label.text.empty() || !shape || base.scaleX <= 0.0 || base.scaleY <= 0.0)
                return false;
            const float sx = static_cast<float>(base.scaleX), sy = static_cast<float>(base.scaleY);
            // The cell's origin in this rectangle (it starts a texel in), in pixels.
            const int cellX = basePixel(piece.rect.x + 1.0, base.scaleX) - static_cast<int>(base.cellX);
            const int cellY = basePixel(piece.rect.y + 1.0, base.scaleY) - static_cast<int>(base.cellY);
            Image out(static_cast<int>(width), static_cast<int>(height));
            Image img = readBase(base, shape->x, shape->y, shape->w + 1.0, shape->h + 1.0);
            float cx = 0.0f, cy = 0.0f; // the label's centre, pixels of the rectangle
            const bool disc = shapeCode == kCross;
            if (disc)
            {
                const float boxCx = (shape->box.x + shape->box.w * 0.5f) * sx, boxCy = (shape->box.y + shape->box.h * 0.5f) * sy;
                removeDiscMark(img, boxCx, boxCy, std::min(shape->box.w, shape->box.h), sx);
                // where the piece's box is (a face cell's box may sit a texel off the ✕'s)
                over(out, img, cellX + basePixel(static_cast<double>(piece.box.x) - shape->box.x, base.scaleX),
                     cellY + basePixel(static_cast<double>(piece.box.y) - shape->box.y, base.scaleY));
                cx = cellX + (piece.box.x + piece.box.w * 0.5f) * sx;
                cy = cellY + (piece.box.y + piece.box.h * 0.5f) * sy;
            }
            else
            {
                eraseLabel(img, sx);
                over(out, img, cellX, cellY);
                const Bounds bounds = opaqueBounds(img, 0.5f);
                cx = cellX + (bounds.x0 + bounds.x1) * 0.5f;
                cy = cellY + (bounds.y0 + bounds.y1) * 0.5f - 0.5f * sy;
            }
            if (label.text == "menu" || label.text == "plus" || label.text == "view" || label.text == "minus")
                over(out, icon(label.text, static_cast<int>(piece.rect.width), static_cast<int>(piece.rect.height), cx / sx, cy / sy, width, height, flags), 0, 0);
            else
            {
                const bool one = label.text.size() == 1u;
                const float scale = disc ? (one ? font.letterScale : font.letterScale * 0.72f) : (one ? 0.8f : 0.7f);
                const Image word = capitals(font, base, label.text, scale, disc ? label.rgb : nullptr, one ? -1.0f : -1.5f);
                if (word.w == 0)
                    return false;
                over(out, word, static_cast<int>(std::lround(cx - word.w * 0.5f)), static_cast<int>(std::lround(cy - word.h * 0.5f)));
            }
            toRgba8(out, rgba, width, height, pitch);
            return true;
        }

        // ps2x::gs::DrawGeneratedRect for a font: rectangle `index` of composition `variant` (fontVariantOf), the piece
        // of that style there if there is one (a worker thread of the GS).
        int drawPiece(void *user, uint32_t index, uint32_t variant, uint8_t *rgba, uint32_t width, uint32_t height, uint32_t pitch,
                      uint32_t flags, const ps2x::gs::GeneratedBase *base)
        {
            const FontPlan &plan = *static_cast<const FontPlan *>(user);
            if (variant >= kFontVariants || width == 0u || height == 0u)
                return 0;
            // One composition of every style's pieces (shared), or the variant's style's.
            for (size_t v = plan.shared ? 0u : variant; v < (plan.shared ? kFontVariants : variant + 1u); ++v)
                for (const Piece &piece : plan.pieces[v])
                {
                    if (!piece.placed || piece.rectIndex != index)
                        continue;
                    if (kVariantStyles[v] == Style::Keys)
                    {
                        drawKeyPiece(piece, rgba, width, height, pitch, flags);
                        return 1;
                    }
                    return base && drawPadPiece(*plan.font, piece, rgba, width, height, pitch, flags, *base) ? 1 : 0;
                }
            return 0;
        }

        // ---- A game's interact bubble (GamePrompts::bubble) ----
        //
        // The GS keeps a composition of it per style (variant = the Style's number: 0 the game's), and the frame hook picks
        // one by the style in use. The keyboard's key is drawn like the font keys but in the bubble's own colours, in the
        // box its disc fills. A controller's is the game's own bubble with its mark removed (refilled from its rings, as
        // the font discs) and the interact button's letter in the style's colour (Kenney's letter shapes, as the
        // keyboard's keys; the bubble's texture has no font).
        Palette bubblePalette()
        {
            const Bubble &b = g_game.bubble;
            return {{b.edge[0], b.edge[1], b.edge[2]}, {b.fill[0], b.fill[1], b.fill[2]}, {b.shade[0], b.shade[1], b.shade[2]},
                    {b.label[0], b.label[1], b.label[2]}};
        }

        struct BubblePlan
        {
            std::string keySpec; // the interact key's art in the keyboard style (Square in gameplay), empty: none
            // Per style: the interact button's letter art (Kenney's xbox_button_<letter>) and colour; empty: the game's.
            std::array<std::string, kStyleCount> letterArt;
            std::array<std::array<uint8_t, 3>, kStyleCount> letterRgb{};
            bool registered = false;
            uint32_t variant = 0u; // the one asked for last (frame hook)
        };

        bool bubbleHas(const BubblePlan &plan, Style style)
        {
            return style == Style::Keys ? !plan.keySpec.empty() : !plan.letterArt[static_cast<size_t>(style)].empty();
        }

        // ps2x::gs::DrawGeneratedRect for the bubble: variant 0 keeps the game's texture, the others are the styles'.
        int drawBubble(void *user, uint32_t, uint32_t variant, uint8_t *rgba, uint32_t width, uint32_t height, uint32_t pitch,
                       uint32_t flags, const ps2x::gs::GeneratedBase *base)
        {
            const BubblePlan &plan = *static_cast<const BubblePlan *>(user);
            if (variant == 0u || variant >= kStyleCount || width == 0u || height == 0u)
                return 0;
            if (static_cast<Style>(variant) == Style::Keys)
            {
                if (plan.keySpec.empty())
                    return 0;
                const Bubble &b = g_game.bubble;
                const Palette palette = bubblePalette();
                renderRect(rgba, width, height, pitch, flags, b.size, b.size, palette.edge,
                           [&](Canvas &canvas, NSVGrasterizer *rasterizer, float texel)
                           {
                               drawKeySpec(canvas, rasterizer, plan.keySpec, b.box.x * texel, b.box.y * texel, b.box.w * texel,
                                           b.box.h * texel, palette);
                           });
                return 1;
            }
            const std::string &art = plan.letterArt[variant];
            if (art.empty() || !base || base->scaleX <= 0.0)
                return 0;
            const float s = static_cast<float>(base->scaleX);
            const Bubble &b = g_game.bubble;
            Image bubble = readBase(*base, 0.0, 0.0, b.size, b.size);
            // The □ and its fringe (pinker than the bubble's mauve: red over green by more than its 31/255), two texels
            // round them, and everything inside the ring refilled from the bubble's rings.
            std::vector<uint8_t> marked(static_cast<size_t>(bubble.w) * bubble.h, 0u);
            for (int y = 0; y < bubble.h; ++y)
                for (int x = 0; x < bubble.w; ++x)
                {
                    float rgb[3];
                    straightColour(bubble.at(x, y), rgb);
                    const float sat = std::max({rgb[0], rgb[1], rgb[2]}) - std::min({rgb[0], rgb[1], rgb[2]});
                    const float r = std::hypot(x + 0.5f - b.centreX * s, y + 0.5f - b.centreY * s) / s;
                    marked[static_cast<size_t>(y) * bubble.w + x] = (sat > 0.2f || (rgb[0] - rgb[1] > 34.0f / 255.0f && r < 28.0f)) ? 1u : 0u;
                }
            marked = grow(std::move(marked), bubble.w, bubble.h, static_cast<int>(std::lround(2.0f * s)));
            refillRound(bubble, marked, b.centreX * s, b.centreY * s, 26.0f * s, s);
            // The letter, 26 texels high, drawn at the texture's own resolution and scaled up as the texture is.
            const auto &c = plan.letterRgb[variant];
            const float rgb[3] = {c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f};
            std::vector<uint8_t> letter(static_cast<size_t>(width) * height * 4u, 0u);
            renderRect(letter.data(), width, height, width * 4u, flags, b.size, b.size, rgb,
                       [&](Canvas &canvas, NSVGrasterizer *rasterizer, float texel)
                       {
                           const Mask mask = labelMask(rasterizer, art, b.centreX * texel, b.centreY * texel, 40.0f * texel, 26.0f * texel, 0);
                           for (int y = 0; y < mask.h; ++y)
                               for (int x = 0; x < mask.w; ++x)
                                   canvas.over(mask.x + x, mask.y + y, rgb, mask.a[static_cast<size_t>(y) * mask.w + x]);
                       });
            over(bubble, fromRgba8(letter, width, height), 0, 0);
            toRgba8(bubble, rgba, width, height, pitch);
            return 1;
        }

        // ---- A picture of the game's with symbols painted in (repaintPicture) ----
        //
        // Painted on the EE side, at the picture's own resolution, before the game hands it to the GS: the symbol's place
        // (its box grown by two texels) is first refilled from the background beside it, row by row (a key does not cover
        // a round symbol's whole cell), then the key is drawn there; a controller's letters go on the symbol's own disc or
        // shape, its mark removed as for the fonts (within the disc only: the background round it is no mark) or its
        // label (the light texels the shape encloses).

        // Straight RGBA with the GS's alpha (0x80 opaque) as an Image, and back.
        Image fromGsRgba(const uint8_t *rgba, uint32_t width, uint32_t height)
        {
            Image img(static_cast<int>(width), static_cast<int>(height));
            for (size_t i = 0; i < img.px.size(); i += 4u)
            {
                const float a = std::min(1.0f, rgba[i + 3u] / 128.0f);
                for (size_t c = 0; c < 3u; ++c)
                    img.px[i + c] = rgba[i + c] / 255.0f * a;
                img.px[i + 3u] = a;
            }
            return img;
        }

        void toGsRgba(const Image &img, uint8_t *rgba)
        {
            for (size_t i = 0; i < img.px.size(); i += 4u)
            {
                const float a = std::clamp(img.px[i + 3u], 0.0f, 1.0f);
                for (size_t c = 0; c < 3u; ++c)
                    rgba[i + c] = static_cast<uint8_t>(std::clamp(a > 1e-4f ? img.px[i + c] / a : 0.0f, 0.0f, 1.0f) * 255.0f + 0.5f);
                rgba[i + 3u] = static_cast<uint8_t>(a * 128.0f + 0.5f);
            }
        }

        // The texels of x0..x1 x y0..y1 (exclusive) refilled along each row between the texels just outside it.
        void refillRows(Image &img, int x0, int y0, int x1, int y1)
        {
            x0 = std::max(0, x0);
            y0 = std::max(0, y0);
            x1 = std::min(img.w, x1);
            y1 = std::min(img.h, y1);
            for (int y = y0; y < y1; ++y)
            {
                const int left = x0 - 1, right = x1;
                if (left < 0 && right >= img.w)
                    continue;
                for (int x = x0; x < x1; ++x)
                {
                    float *o = img.at(x, y);
                    if (left >= 0 && right < img.w)
                    {
                        const float t = static_cast<float>(x - left) / static_cast<float>(right - left);
                        for (int c = 0; c < 4; ++c)
                            o[c] = img.at(left, y)[c] * (1.0f - t) + img.at(right, y)[c] * t;
                    }
                    else
                        std::memcpy(o, img.at(left >= 0 ? left : right, y), 4u * sizeof(float));
                }
            }
        }

        // A word of Kenney's letter shapes ("LT": the holes of keyboard_l and keyboard_t, side by side, a gap of a tenth of
        // their height) in `rgb`, centred on (cx, cy) and as large as fits maxW x maxH, onto the canvas.
        void drawWord(Canvas &canvas, NSVGrasterizer *rasterizer, std::string_view word, float cx, float cy, float maxW, float maxH,
                      const float rgb[3])
        {
            struct Part
            {
                Mask mask;
                Bounds ink;
            };
            const auto measure = [&](float height)
            {
                std::vector<Part> parts;
                for (char ch : word)
                {
                    Part part;
                    part.mask = labelMask(rasterizer, std::string("keyboard_") + static_cast<char>(std::tolower(static_cast<unsigned char>(ch))), 0.0f,
                                          0.0f, 4.0f * height, height, 0);
                    part.ink = {part.mask.w, part.mask.h, 0, 0};
                    for (int y = 0; y < part.mask.h; ++y)
                        for (int x = 0; x < part.mask.w; ++x)
                            if (part.mask.a[static_cast<size_t>(y) * part.mask.w + x] > 0.02f)
                            {
                                part.ink.x0 = std::min(part.ink.x0, x);
                                part.ink.y0 = std::min(part.ink.y0, y);
                                part.ink.x1 = std::max(part.ink.x1, x + 1);
                                part.ink.y1 = std::max(part.ink.y1, y + 1);
                            }
                    if (part.ink.empty())
                        return std::vector<Part>{};
                    parts.push_back(std::move(part));
                }
                return parts;
            };
            std::vector<Part> parts = measure(maxH);
            const auto widthOf = [&](const std::vector<Part> &list, float height)
            {
                float w = height * 0.1f * static_cast<float>(list.empty() ? 0u : list.size() - 1u);
                for (const Part &p : list)
                    w += static_cast<float>(p.ink.x1 - p.ink.x0);
                return w;
            };
            float height = maxH;
            if (const float w = widthOf(parts, height); w > maxW && w > 0.0f)
            {
                height *= maxW / w;
                parts = measure(height);
            }
            if (parts.empty())
                return;
            float x = cx - widthOf(parts, height) * 0.5f;
            for (const Part &p : parts)
            {
                // the letter's ink placed at x, its vertical middle on cy
                const float offsetX = x - static_cast<float>(p.mask.x + p.ink.x0);
                const float offsetY = cy - (p.mask.y + (p.ink.y0 + p.ink.y1) * 0.5f);
                for (int y = p.ink.y0; y < p.ink.y1; ++y)
                    for (int xx = p.ink.x0; xx < p.ink.x1; ++xx)
                    {
                        const float a = p.mask.a[static_cast<size_t>(y) * p.mask.w + xx];
                        if (a > 0.0f)
                            canvas.over(static_cast<int>(std::lround(p.mask.x + xx + offsetX)), static_cast<int>(std::lround(p.mask.y + y + offsetY)), rgb, a);
                    }
                x += static_cast<float>(p.ink.x1 - p.ink.x0) + height * 0.1f;
            }
        }

        // The style the frame hook used last (-1 before its first frame).
        std::atomic<int> g_styleInUse{-1};

        bool isFace(uint16_t symbol)
        {
            return symbol == kCross || symbol == kCircle || symbol == kSquare || symbol == kTriangle;
        }

        // A pad's label that is letters, not an icon (padLabel: the Menu, View, + and - buttons').
        bool hasLetters(const PadLabel &label)
        {
            return !label.text.empty() && label.text != "menu" && label.text != "plus" && label.text != "view" && label.text != "minus";
        }

        // A pad's letters on a disc or block of w x h texels centred on (cx, cy) (texels): a face button's single letter in
        // Kenney's Xbox letter shapes, as the interact bubble's; a shoulder's word at most `wordHeight` of the block high,
        // `raise` of its height above the middle.
        void drawPadLetters(Canvas &canvas, NSVGrasterizer *rasterizer, const PadLabel &label, bool face, float cx, float cy, float w, float h,
                            float wordHeight, float raise, float texel)
        {
            const float rgb[3] = {label.rgb[0] / 255.0f, label.rgb[1] / 255.0f, label.rgb[2] / 255.0f};
            if (!face)
            {
                drawWord(canvas, rasterizer, label.text, cx * texel, (cy - raise * h) * texel, 0.72f * w * texel, wordHeight * h * texel, rgb);
                return;
            }
            const float size = std::min(w, h);
            const Mask mask = labelMask(rasterizer, "xbox_button_" + lowerCase(label.text), cx * texel, cy * texel, 0.6f * size * texel,
                                        0.52f * size * texel, 0);
            for (int y = 0; y < mask.h; ++y)
                for (int x = 0; x < mask.w; ++x)
                    canvas.over(mask.x + x, mask.y + y, rgb, mask.a[static_cast<size_t>(y) * mask.w + x]);
        }

        // One symbol of a picture as `style` shows the button `element` / the key `keySpec` (repaintPicture).
        bool repaintSymbol(Image &img, const PictureSymbol &symbol, Style style, const std::string &keySpec, const std::string &element)
        {
            const Area &box = symbol.box;
            constexpr int kGrow = 2;
            if (style == Style::Keys)
            {
                if (keySpec.empty())
                    return false;
                refillRows(img, box.x - kGrow, box.y - kGrow, box.x + box.w + kGrow, box.y + box.h + kGrow);
                // The key's cell: its box a texel in from a texel's margin (drawKeyPiece's layout), drawn one pixel per texel.
                Piece cap;
                cap.spec = keySpec;
                cap.w = box.w + 1u;
                cap.h = box.h + 1u;
                cap.box = {1u, 1u, box.w, box.h};
                const uint32_t w = cap.w + 3u, h = cap.h + 3u;
                std::vector<uint8_t> key(static_cast<size_t>(w) * h * 4u, 0u);
                drawKeyPiece(cap, key.data(), w, h, w * 4u, 0u);
                over(img, fromRgba8(key, w, h), box.x - 2, box.y - 2);
                return true;
            }
            const PadLabel label = padLabel(style, element);
            if (!hasLetters(label))
                return false;
            const int x0 = std::max(0, box.x - kGrow), y0 = std::max(0, box.y - kGrow);
            const int x1 = std::min(img.w, box.x + box.w + kGrow), y1 = std::min(img.h, box.y + box.h + kGrow);
            Image part = crop(img, x0, y0, x1 - x0, y1 - y0);
            const float cx = box.x - x0 + box.w * 0.5f, cy = box.y - y0 + box.h * 0.5f;
            const bool face = isFace(symbol.symbol);
            if (face)
                removeDiscMark(part, cx, cy, std::min(box.w, box.h), 1.0f, std::min(box.w, box.h) * 0.5f + 0.5f);
            else
                eraseEnclosedLabel(part);
            const float rgb[3] = {label.rgb[0] / 255.0f, label.rgb[1] / 255.0f, label.rgb[2] / 255.0f};
            std::vector<uint8_t> letters(static_cast<size_t>(part.w) * part.h * 4u, 0u);
            renderRect(letters.data(), static_cast<uint32_t>(part.w), static_cast<uint32_t>(part.h), static_cast<uint32_t>(part.w) * 4u, 0u, part.w,
                       part.h, rgb,
                       [&](Canvas &canvas, NSVGrasterizer *rasterizer, float texel)
                       {
                           drawPadLetters(canvas, rasterizer, label, face, cx, cy, box.w, box.h, 0.42f, 0.04f, texel);
                       });
            over(part, fromRgba8(letters, static_cast<uint32_t>(part.w), static_cast<uint32_t>(part.h)), 0, 0);
            for (int y = 0; y < part.h; ++y)
                std::memcpy(img.at(x0, y0 + y), part.at(0, y), static_cast<size_t>(part.w) * 4u * sizeof(float));
            return true;
        }

        // ---- A game's pictures of one button each (GamePrompts::pictures) ----
        //
        // Drawn by the GS's worker as the interact bubble is: a composition per style (variant = the Style's number: 0 the
        // game's), the frame hook picks one by the style in use.

        struct PicturePlan
        {
            const ButtonPicture *picture = nullptr;
            std::string keySpec; // the button's key in play, empty: none
            std::string element; // the controller element it is bound to in play, empty: none
            bool registered = false;
            uint32_t variant = 0u; // the one asked for last (frame hook)
        };

        bool pictureHas(const PicturePlan &plan, Style style)
        {
            return style == Style::Keys ? !plan.keySpec.empty() : hasLetters(padLabel(style, plan.element));
        }

        // ps2x::gs::DrawGeneratedRect for a picture (the whole texture).
        int drawPicture(void *user, uint32_t, uint32_t variant, uint8_t *rgba, uint32_t width, uint32_t height, uint32_t pitch,
                        uint32_t flags, const ps2x::gs::GeneratedBase *base)
        {
            const PicturePlan &plan = *static_cast<const PicturePlan *>(user);
            const ButtonPicture &p = *plan.picture;
            const Style style = static_cast<Style>(variant);
            if (variant == 0u || variant >= kStyleCount || width == 0u || height == 0u || !pictureHas(plan, style))
                return 0;
            if (style == Style::Keys)
            {
                const Palette palette = paletteOf(p.colours);
                renderRect(rgba, width, height, pitch, flags, p.size, p.size, palette.edge,
                           [&](Canvas &canvas, NSVGrasterizer *rasterizer, float texel)
                           {
                               drawKeySpec(canvas, rasterizer, plan.keySpec, p.box.x * texel, p.box.y * texel, p.box.w * texel,
                                           p.box.h * texel, palette);
                           });
                return 1;
            }
            if (!base || base->scaleX <= 0.0)
                return 0;
            const PadLabel label = padLabel(style, plan.element);
            const float s = static_cast<float>(base->scaleX);
            const float cx = p.box.x + p.box.w * 0.5f, cy = p.box.y + p.box.h * 0.5f;
            const float size = std::min(p.box.w, p.box.h);
            Image img = readBase(*base, 0.0, 0.0, p.size, p.size);
            const bool face = isFace(p.symbol);
            if (face)
                removeDiscMark(img, cx * s, cy * s, size, s, (size * 0.5f - p.rim) * s);
            else
            {
                // the block's own lit edge is as light as a label: only what is inside it is searched
                const int x0 = basePixel(p.box.x + p.rim, s), y0 = basePixel(p.box.y + p.rim, s);
                const int x1 = basePixel(p.box.x + p.box.w - p.rim, s), y1 = basePixel(p.box.y + p.box.h - p.rim, s);
                Image inner = crop(img, x0, y0, x1 - x0, y1 - y0);
                eraseLabel(inner, s);
                for (int y = 0; y < inner.h && y0 + y < img.h; ++y)
                    std::memcpy(img.at(x0, y0 + y), inner.at(0, y), static_cast<size_t>(std::min(inner.w, img.w - x0)) * 4u * sizeof(float));
            }
            const float rgb[3] = {label.rgb[0] / 255.0f, label.rgb[1] / 255.0f, label.rgb[2] / 255.0f};
            std::vector<uint8_t> letters(static_cast<size_t>(width) * height * 4u, 0u);
            renderRect(letters.data(), width, height, width * 4u, flags, p.size, p.size, rgb,
                       [&](Canvas &canvas, NSVGrasterizer *rasterizer, float texel)
                       {
                           drawPadLetters(canvas, rasterizer, label, face, cx, cy, p.box.w, p.box.h, 0.5f, 0.0f, texel);
                       });
            over(img, fromRgba8(letters, width, height), 0, 0);
            toRgba8(img, rgba, width, height, pitch);
            return 1;
        }

        // ---- Which symbols the prompts show ----

        enum class Setting
        {
            Auto,
            Keyboard,
            Controller,
            PlayStation,
            Xbox,
            Nintendo,
            GameCube
        };

        std::optional<Setting> parseSetting(std::string_view value)
        {
            while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())))
                value.remove_prefix(1u);
            while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
                value.remove_suffix(1u);
            const std::string text = lowerCase(value);
            if (text.empty() || text == "auto")
                return Setting::Auto;
            if (text == "keyboard" || text == "keyboardmouse" || text == "mouse" || text == "keys")
                return Setting::Keyboard;
            if (text == "controller" || text == "pad")
                return Setting::Controller;
            if (text == "playstation" || text == "ps" || text == "ps2" || text == "dualshock")
                return Setting::PlayStation;
            if (text == "xbox")
                return Setting::Xbox;
            if (text == "nintendo" || text == "switch")
                return Setting::Nintendo;
            if (text == "gamecube" || text == "gc")
                return Setting::GameCube;
            return std::nullopt;
        }

        constexpr const char *kSettingNames[] = {"auto", "keyboard", "controller", "playstation", "xbox", "nintendo", "gamecube"};

        // The setting in effect: REUNITE_BUTTON_PROMPTS at start, the pad FIFO's "!prompts" after (window thread).
        std::atomic<Setting> g_setting{Setting::Auto};

        // layoutGeneration(): one more each time update() gives a glyph record another size.
        std::atomic<uint32_t> g_layoutGeneration{0u};

        // The game's fonts have GameCube symbols (a game that came out on the GameCube too); without them the GameCube
        // style is the PlayStation one.
        bool g_gameCubeArt = false;

        // The style of player 1's controller (ps2x::input::controllerType): PlayStation pads and the pads SDL cannot
        // tell keep the game's own symbols.
        Style controllerStyle()
        {
            switch (ps2x::input::controllerType(0u))
            {
            case ps2x::input::ControllerType::Xbox: return Style::Xbox;
            case ps2x::input::ControllerType::Nintendo: return Style::Nintendo;
            case ps2x::input::ControllerType::GameCube: return g_gameCubeArt ? Style::GameCube : Style::PlayStation;
            default: return Style::PlayStation;
            }
        }

        struct Policy
        {
            Style style = Style::PlayStation;
            bool reported = false;

            // Auto: the keyboard and mouse while they were player 1's last deliberate input (mouse motion never counts)
            // or no controller is connected, else the symbols of the controller (the one used last, or the connected
            // one before any input); Controller: the controller's always; the others force a style.
            Style update()
            {
                Style now = Style::PlayStation;
                switch (g_setting.load(std::memory_order_relaxed))
                {
                case Setting::Auto:
                {
                    const ps2x::input::DeviceUse use = ps2x::input::lastDevice(0u);
                    now = !ps2x::input::controllerConnected(0u) || use.device == ps2x::input::Device::KeyboardMouse ? Style::Keys : controllerStyle();
                    break;
                }
                case Setting::Keyboard: now = Style::Keys; break;
                case Setting::Controller: now = controllerStyle(); break;
                case Setting::PlayStation: now = Style::PlayStation; break;
                case Setting::Xbox: now = Style::Xbox; break;
                case Setting::Nintendo: now = Style::Nintendo; break;
                case Setting::GameCube: now = g_gameCubeArt ? Style::GameCube : Style::PlayStation; break;
                }
                if (!reported || now != style)
                    std::fprintf(stderr, "[prompts] button symbols: %s\n", kStyleNames[static_cast<size_t>(now)]);
                reported = true;
                style = now;
                return now;
            }
        };

        // ---- The texts that name a button in words (GamePrompts::words) ----
        //
        // While the keyboard and mouse, an Xbox or a Nintendo pad are in use these strings read the way the game's own
        // symbol hints do ("Press ✕ to ..."), with that Start key or button (kStart: the Return key, the Menu ≡, the +);
        // the game's text comes back for a PlayStation pad, and for a GameCube pad, whose Start button says START. Each
        // is written in its place in the string table.

        // The string at `text` is `words` and its terminator.
        bool stringIs(const uint8_t *rdram, uint32_t text, std::u16string_view words)
        {
            if (!guest::inRamRange(text, static_cast<uint32_t>((words.size() + 1u) * 2u)))
                return false;
            for (size_t i = 0; i <= words.size(); ++i)
                if (guest::readHalf(rdram, text + static_cast<uint32_t>(2u * i)) != (i < words.size() ? words[i] : 0u))
                    return false;
            return true;
        }

        void writeString(uint8_t *rdram, uint32_t text, std::u16string_view words)
        {
            for (size_t i = 0; i <= words.size(); ++i)
                guest::writeHalf(rdram, text + static_cast<uint32_t>(2u * i), i < words.size() ? words[i] : 0u);
        }

        // Points the words' strings at their symbol or back at the game's words: the symbol when the first font with its
        // cell shows the current style's own symbol there this frame (FontPlan::shown: a text never names a symbol that
        // is not drawn) and that style has one for the words' context; variant: that style's composition. True when a
        // string was rewritten (a text the game copied when it laid it out, a prompt's, keeps the old one until laid
        // out again).
        bool updateWords(uint8_t *rdram, const std::vector<std::unique_ptr<FontPlan>> &plans, int variant)
        {
            static std::array<bool, 32> logged{}; // EE thread only
            bool rewritten = false;
            for (size_t i = 0; i < g_game.words.size() && g_game.localeString; ++i)
            {
                const Words &words = g_game.words[i];
                const uint32_t text = g_game.localeString(rdram, words.id);
                if (text == 0u)
                    continue;
                const FontPlan *plan = nullptr;
                size_t cell = kMaxCells;
                for (const std::unique_ptr<FontPlan> &candidate : plans)
                {
                    for (size_t c = 0; c < candidate->font->cellCount && cell == kMaxCells; ++c)
                        if (candidate->font->cells[c].code == words.symbol)
                            cell = c;
                    if (cell != kMaxCells)
                    {
                        plan = candidate.get();
                        break;
                    }
                }
                if (!plan)
                    continue;
                const bool keys = plan->shown[cell] && variant >= 0 && !plan->loggedMismatch[cell] &&
                                  plan->use[static_cast<size_t>(variant)][cell][words.context] >= 0;
                const std::u16string_view want = keys ? words.keys : words.game;
                if (stringIs(rdram, text, want))
                    continue;
                if (stringIs(rdram, text, keys ? words.game : words.keys))
                {
                    writeString(rdram, text, want);
                    rewritten = true;
                    std::fprintf(stderr, "[prompts] string %#x: %s\n", words.id,
                                 !keys ? "the game's words" : words.symbol == kStart ? "the Start symbol" : "the symbol");
                }
                else if (i < logged.size() && !logged[i])
                {
                    std::fprintf(stderr, "[prompts] string %#x is not the text expected; left alone\n", words.id);
                    logged[i] = true;
                }
            }
            return rewritten;
        }

        // ---- The frame hook ----

        // The game's glyph data of a loaded font (GamePrompts::registry), 0 when no font of that name is loaded. A paged
        // font whose +0 is 0 keeps it in its file's record at +4, from that record's +4 (Font_FindGlyph's own choice).
        uint32_t fontGlyphData(const uint8_t *rdram, const char *name)
        {
            const FontRegistry &registry = g_game.registry;
            const size_t length = std::strlen(name);
            for (uint32_t i = 0; i < registry.entries; ++i)
            {
                const uint32_t entry = registry.address + i * registry.entryBytes;
                if (guest::readWord(rdram, entry + registry.inUse) == 0u)
                    continue;
                const uint32_t text = guest::readWord(rdram, entry);
                if (text == 0u || !guest::inRamRange(text, static_cast<uint32_t>(length + 1u)) ||
                    std::memcmp(rdram + (text & 0x1FFFFFFFu), name, length + 1u) != 0)
                    continue;
                const uint32_t font = guest::readWord(rdram, entry + 4u);
                if (font == 0u || !guest::inRamRange(font, 8u))
                    return 0u;
                const uint32_t data = guest::readWord(rdram, font);
                if (data != 0u || !registry.paged)
                    return data;
                const uint32_t file = guest::readWord(rdram, font + 4u);
                return file != 0u && guest::inRamRange(file + 4u, 0x1Cu) ? file + 4u : 0u;
            }
            return 0u;
        }

        // The address of a character's glyph record in that data (+0 the code, +2/+4 x/y in the atlas, +6/+7 w/h, +8/+9
        // spacing before/after, +10 the y offset), 0 when the font has none.
        uint32_t glyphRecord(const uint8_t *rdram, uint32_t glyphData, uint16_t code)
        {
            if (glyphData == 0u)
                return 0u;
            int32_t index = -1;
            if (g_game.registry.paged)
            {
                const uint32_t ranges = guest::readWord(rdram, glyphData + 0xCu);
                const uint32_t pages = guest::readWord(rdram, glyphData + 0x14u);
                const uint32_t high = code >> 8u;
                if (!guest::inRamRange(ranges + 4u * high, 4u) || !guest::inRamRange(pages + 4u * high, 4u))
                    return 0u;
                const uint32_t page = guest::readWord(rdram, pages + 4u * high);
                const uint16_t first = guest::readHalf(rdram, ranges + 4u * high);
                const uint16_t last = guest::readHalf(rdram, ranges + 4u * high + 2u);
                if (page == 0u || code < first || code > last || !guest::inRamRange(page + 4u * (code - first), 4u))
                    return 0u;
                index = static_cast<int32_t>(guest::readWord(rdram, page + 4u * (code - first)));
            }
            else
            {
                const uint16_t last = guest::readHalf(rdram, glyphData + 0xCu);
                const uint16_t first = guest::readHalf(rdram, glyphData + 0xEu);
                if (code < first || code > last)
                    return 0u;
                index = static_cast<int32_t>(guest::readWord(rdram, guest::readWord(rdram, glyphData + 0x14u) + 4u * (code - first)));
            }
            const uint32_t records = guest::readWord(rdram, glyphData + 0x18u);
            if (index < 0 || records == 0u)
                return 0u;
            const uint32_t record = records + 12u * static_cast<uint32_t>(index);
            return guest::inRamRange(record, 12u) && guest::readHalf(rdram, record) == code ? record : 0u;
        }

        size_t contextOf(uint32_t layers, const std::array<uint32_t, kMaxContexts> &contexts)
        {
            for (size_t i = 0; i < g_contextCount; ++i)
                if (contexts[i] == layers)
                    return i;
            return layers != 0u ? kMenus : kGameplay;
        }

        // Frames the glyph records stay off a font's pieces before the GS is asked for another style's composition
        // there: frames the EE made earlier may still be on their way to the GS.
        constexpr uint32_t kSettleFrames = 3u;

        // Points the symbols' glyph records at the current style's symbols (its pieces once the GS draws with its
        // composition, else the game's own cells), the words with them; returns the style.
        Style update(uint8_t *rdram, std::vector<std::unique_ptr<FontPlan>> &plans, Policy &policy,
                     const std::array<uint32_t, kMaxContexts> &contexts)
        {
            const Style style = policy.update();
            g_styleInUse.store(static_cast<int>(style), std::memory_order_relaxed);
            const size_t context = contextOf(g_game.activeInputLayers ? g_game.activeInputLayers(rdram) : 0u, contexts);
            const int want = fontVariantOf(style);
            bool sized = false; // a record given another size (layoutGeneration)
            for (const std::unique_ptr<FontPlan> &plan : plans)
            {
                const Font &font = *plan->font;
                const int inUse = plan->registered ? ps2x::gs::generatedVariantInUse(font.texture) : -1;
                // Whether a composed style's pieces can be pointed at: the composition holding them is the one in use.
                const auto usable = [&](int variant) { return variant >= 0 && inUse >= 0 && (plan->shared || inUse == variant); };
                if (usable(want))
                    plan->lastShown = want;
                const uint32_t data = fontGlyphData(rdram, font.name);
                bool atPiece = false;
                plan->shown.fill(false);
                for (size_t i = 0; i < font.cellCount; ++i)
                {
                    const Cell &cell = font.cells[i];
                    const uint32_t record = data != 0u ? glyphRecord(rdram, data, cell.glyph != 0u ? cell.glyph : cell.code) : 0u;
                    if (record == 0u)
                        continue;
                    const Placement now = {guest::readHalf(rdram, record + 2u), guest::readHalf(rdram, record + 4u), guest::readByte(rdram, record + 6u),
                                           guest::readByte(rdram, record + 7u), static_cast<int8_t>(guest::readByte(rdram, record + 10u)), true};
                    // Only the game's own record, as the game has it or as this hook left it.
                    if (std::find(plan->known[i].begin(), plan->known[i].end(), now) == plan->known[i].end())
                    {
                        if (!plan->loggedMismatch[i])
                            std::fprintf(stderr, "[prompts] %s %s: the glyph record at %08x is not the one expected; left alone\n", font.name,
                                         cellName(cell).c_str(), record);
                        plan->loggedMismatch[i] = true;
                        continue;
                    }
                    // The bindings it shows: the context the game is in, or the cell's own (Cell::context).
                    const size_t at = cell.context >= 0 && static_cast<size_t>(cell.context) < g_contextCount ? static_cast<size_t>(cell.context)
                                                                                                         : context;
                    Placement target = plan->remap[style == Style::GameCube ? 1u : 0u][i][at];
                    if (!target.valid)
                        target = plan->remap[0][i][at];
                    bool piece = false;
                    if (usable(want))
                        if (const int k = plan->use[static_cast<size_t>(want)][i][at]; k >= 0)
                        {
                            target = placementOf(plan->pieces[static_cast<size_t>(want)][static_cast<size_t>(k)]);
                            piece = true;
                        }
                    if (cell.code == kStart && !piece)
                    {
                        // The spare cell (its own art is the GameCube A): a text copied earlier (the title's) keeps the Start
                        // symbol of the style last shown while its composition stays in use, else nothing shows there.
                        const int last = plan->lastShown;
                        const int k = want < 0 && usable(last) ? plan->use[static_cast<size_t>(last)][i][at] : -1;
                        if (k >= 0)
                        {
                            target = placementOf(plan->pieces[static_cast<size_t>(last)][static_cast<size_t>(k)]);
                            piece = true;
                        }
                        else if (plan->blank.valid)
                            target = plan->blank;
                    }
                    plan->shown[i] = piece && usable(want);
                    atPiece = atPiece || piece;
                    if (now.x != target.x)
                        guest::writeHalf(rdram, record + 2u, target.x);
                    if (now.y != target.y)
                        guest::writeHalf(rdram, record + 4u, target.y);
                    if (now.w != target.w)
                        guest::writeByte(rdram, record + 6u, target.w);
                    if (now.h != target.h)
                        guest::writeByte(rdram, record + 7u, target.h);
                    if (now.yOffset != target.yOffset)
                        guest::writeByte(rdram, record + 10u, static_cast<uint8_t>(target.yOffset));
                    if (now.w != target.w || now.h != target.h)
                        sized = true;
                }
                // Another style's composition: asked of the GS once no record has pointed at a piece for a few frames.
                plan->framesOutside = atPiece ? 0u : plan->framesOutside + 1u;
                if (plan->registered && !plan->shared && want >= 0 && inUse != want && plan->framesOutside >= kSettleFrames &&
                    plan->requested != want)
                {
                    ps2x::gs::setGeneratedVariant(font.texture, static_cast<uint32_t>(want));
                    plan->requested = want;
                    std::fprintf(stderr, "[prompts] %s: the %s symbols asked of the GS\n", font.name, kStyleNames[static_cast<size_t>(style)]);
                }
            }
            const bool reworded = updateWords(rdram, plans, want);
            if (sized || reworded)
            {
                const uint32_t generation = g_layoutGeneration.fetch_add(1u, std::memory_order_release) + 1u;
                std::fprintf(stderr, "[prompts] %s: %s (layout generation %u)\n", kStyleNames[static_cast<size_t>(style)],
                             sized && reworded ? "symbols of other sizes, other words" : sized ? "symbols of other sizes" : "other words",
                             generation);
            }
            return style;
        }
    }

    namespace
    {
        // REUNITE_PROMPTS_SHEET=<file.bmp>: every keycap as the GS gets it over the game's own texture at 4x (bilinear),
        // one row per font, then the interact bubble (the game's and the key, the game's own texels shown as a grey
        // square) and the pictures of single buttons, on the game's blue hint box and on a grey, for reviewing the art
        // without finding each hint. The controller styles are made from the game's texture, which only the GS has: they
        // are not on the sheet.
        void writeSheet(const char *path, const std::vector<std::unique_ptr<FontPlan>> &plans, const BubblePlan &bubble,
                        const std::vector<std::unique_ptr<PicturePlan>> &pictures)
        {
            constexpr uint32_t kScale = 4u, kGap = 8u;
            constexpr uint8_t kBackgrounds[2][3] = {{40, 70, 120}, {120, 124, 120}};
            struct Item
            {
                uint32_t w = 0u, h = 0u;
                std::vector<uint8_t> rgba;
            };
            std::vector<std::vector<Item>> rows;
            for (const std::unique_ptr<FontPlan> &plan : plans)
            {
                std::vector<Item> row;
                for (const Piece &cap : plan->pieces[static_cast<size_t>(fontVariantOf(Style::Keys))])
                {
                    Item item;
                    item.w = (cap.w + 3u) * kScale;
                    item.h = (cap.h + 3u) * kScale;
                    item.rgba.assign(static_cast<size_t>(item.w) * item.h * 4u, 0u);
                    drawKeyPiece(cap, item.rgba.data(), item.w, item.h, item.w * 4u, ps2x::gs::kGeneratedLinear);
                    row.push_back(std::move(item));
                }
                rows.push_back(std::move(row));
            }
            if (!bubble.keySpec.empty())
            {
                std::vector<Item> row;
                for (const Style style : {Style::PlayStation, Style::Keys})
                {
                    Item item;
                    item.w = item.h = static_cast<uint32_t>(g_game.bubble.size) * kScale / 2u;
                    item.rgba.assign(static_cast<size_t>(item.w) * item.h * 4u, 0u);
                    if (!drawBubble(const_cast<BubblePlan *>(&bubble), 0u, static_cast<uint32_t>(style), item.rgba.data(), item.w, item.h,
                                    item.w * 4u, ps2x::gs::kGeneratedLinear, nullptr))
                        for (size_t i = 0; i < item.rgba.size(); i += 4u)
                            item.rgba[i] = item.rgba[i + 1u] = item.rgba[i + 2u] = 90u, item.rgba[i + 3u] = 255u;
                    row.push_back(std::move(item));
                }
                rows.push_back(std::move(row));
            }
            std::vector<Item> keys;
            for (const std::unique_ptr<PicturePlan> &plan : pictures)
                if (pictureHas(*plan, Style::Keys))
                {
                    Item item;
                    item.w = item.h = static_cast<uint32_t>(plan->picture->size) * kScale / 2u;
                    item.rgba.assign(static_cast<size_t>(item.w) * item.h * 4u, 0u);
                    drawPicture(plan.get(), 0u, static_cast<uint32_t>(Style::Keys), item.rgba.data(), item.w, item.h, item.w * 4u,
                                ps2x::gs::kGeneratedLinear, nullptr);
                    keys.push_back(std::move(item));
                }
            if (!keys.empty())
                rows.push_back(std::move(keys));
            uint32_t sheetW = kGap, sheetH = 0u;
            std::vector<uint32_t> bandH;
            for (const std::vector<Item> &row : rows)
            {
                uint32_t w = kGap, h = 0u;
                for (const Item &item : row)
                {
                    w += item.w + kGap;
                    h = std::max(h, item.h);
                }
                sheetW = std::max(sheetW, w);
                bandH.push_back(h + 2u * kGap);
                sheetH += 2u * bandH.back();
            }
            std::vector<uint8_t> rgb(static_cast<size_t>(sheetW) * sheetH * 3u);
            uint32_t top = 0u;
            for (size_t r = 0; r < rows.size(); ++r)
                for (uint32_t band = 0; band < 2u; ++band, top += bandH[r])
                {
                    for (uint32_t y = top; y < top + bandH[r]; ++y)
                        for (uint32_t x = 0; x < sheetW; ++x)
                            std::memcpy(&rgb[(static_cast<size_t>(y) * sheetW + x) * 3u], kBackgrounds[band], 3u);
                    uint32_t x0 = kGap;
                    for (const Item &item : rows[r])
                    {
                        for (uint32_t y = 0; y < item.h; ++y)
                            for (uint32_t x = 0; x < item.w; ++x)
                            {
                                const uint8_t *src = &item.rgba[(static_cast<size_t>(y) * item.w + x) * 4u];
                                uint8_t *dst = &rgb[(static_cast<size_t>(top + kGap + y) * sheetW + x0 + x) * 3u];
                                for (int c = 0; c < 3; ++c)
                                    dst[c] = static_cast<uint8_t>((src[c] * src[3] + dst[c] * (255u - src[3]) + 127u) / 255u);
                            }
                        x0 += item.w + kGap;
                    }
                }
            // A 24-bit BMP: bottom-up rows, BGR, each row padded to 4 bytes.
            const uint32_t rowBytes = (sheetW * 3u + 3u) & ~3u;
            const uint32_t imageBytes = rowBytes * sheetH;
            uint8_t header[54] = {'B', 'M'};
            const auto put32 = [&](size_t offset, uint32_t value) { std::memcpy(header + offset, &value, 4u); };
            put32(2, 54u + imageBytes);
            put32(10, 54u);
            put32(14, 40u);
            put32(18, sheetW);
            put32(22, sheetH);
            header[26] = 1;
            header[28] = 24;
            put32(34, imageBytes);
            std::FILE *file = std::fopen(path, "wb");
            if (!file)
            {
                std::fprintf(stderr, "[prompts] cannot write %s\n", path);
                return;
            }
            std::fwrite(header, 1u, sizeof(header), file);
            std::vector<uint8_t> row(rowBytes, 0u);
            for (uint32_t y = sheetH; y-- > 0u;)
            {
                for (uint32_t x = 0; x < sheetW; ++x)
                    for (int c = 0; c < 3; ++c)
                        row[x * 3u + c] = rgb[(static_cast<size_t>(y) * sheetW + x) * 3u + (2u - c)];
                std::fwrite(row.data(), 1u, rowBytes, file);
            }
            std::fclose(file);
            std::fprintf(stderr, "[prompts] keycap sheet written to %s\n", path);
        }
    }

    namespace
    {
        // The bubble's letter in a controller style: the interact button's (Square's, as gameplay binds it) label, in
        // Kenney's letter shapes (xbox_button_<letter>) and the style's colour; a GameCube pad's in its own buttons'
        // colours (the game's GameCube art: A green, B red, X and Y grey-blue).
        void setBubbleLetter(BubblePlan &bubble, Style style, const std::string &element)
        {
            std::string letter;
            std::array<uint8_t, 3> rgb{};
            if (style == Style::GameCube)
            {
                static constexpr struct
                {
                    std::string_view element;
                    std::string_view letter;
                    std::array<uint8_t, 3> rgb;
                } kGameCube[] = {{"FaceSouth", "a", {31, 140, 125}},
                                 {"FaceWest", "b", {219, 33, 33}},
                                 {"FaceEast", "x", {176, 186, 224}},
                                 {"FaceNorth", "y", {176, 186, 224}}};
                for (const auto &button : kGameCube)
                    if (element == button.element)
                    {
                        letter = std::string(button.letter);
                        rgb = button.rgb;
                    }
            }
            else if (const PadLabel label = padLabel(style, element);
                     label.text.size() == 1u && std::string_view("ABXY").find(label.text[0]) != std::string_view::npos)
            {
                letter = lowerCase(label.text);
                rgb = {label.rgb[0], label.rgb[1], label.rgb[2]};
            }
            const std::string art = "xbox_button_" + letter;
            if (letter.empty() || art::find(art).empty())
                return;
            bubble.letterArt[static_cast<size_t>(style)] = art;
            bubble.letterRgb[static_cast<size_t>(style)] = rgb;
        }
    }

    void install(PS2Runtime &runtime, const GamePrompts &game)
    {
        // For the life of the program: the GS's worker draws the symbols from these.
        static std::vector<std::unique_ptr<FontPlan>> plans;
        static BubblePlan bubble;
        static std::vector<std::unique_ptr<PicturePlan>> pictures;
        static Policy policy;
        static std::array<uint32_t, kMaxContexts> contexts{};
        g_game = game;
        g_contextCount = std::min(g_game.contexts.size(), kMaxContexts);
        if (g_contextCount < 2u)
        {
            std::fprintf(stderr, "[prompts] the game's description lacks its gameplay and menu contexts: the game's own symbols stay\n");
            return;
        }
        const char *value = std::getenv("REUNITE_BUTTON_PROMPTS");
        const std::optional<Setting> setting = parseSetting(value ? value : "");
        if (!setting)
            std::fprintf(stderr, "[prompts] REUNITE_BUTTON_PROMPTS=%s is not auto, keyboard, controller, playstation, xbox, nintendo or "
                                 "gamecube: using auto\n", value);
        g_setting.store(setting.value_or(Setting::Auto), std::memory_order_relaxed);
        g_gameCubeArt = std::any_of(g_game.fonts.begin(), g_game.fonts.end(), [](const Font &font) { return font.gameCubeCount != 0u; });
        contexts = contextLayers();
        for (const Font &font : g_game.fonts)
        {
            std::unique_ptr<FontPlan> plan = buildPlan(font);
            if (!plan->rects.empty())
                plan->registered = ps2x::gs::addGeneratedTexture(font.texture, plan->rects, plan->shared ? 1u : kFontVariants, drawPiece, plan.get());
            if (!plan->rects.empty() && !plan->registered)
                std::fprintf(stderr, "[prompts] %s: the keycaps and the Xbox and Nintendo symbols need PCSX2's GS; the game's own symbols "
                                     "stay (the PlayStation and GameCube ones)\n", font.name);
            plans.push_back(std::move(plan));
        }
        // The interact bubble shows the interact button in a level: gameplay's binding.
        const uint16_t button = g_game.bubble.texture ? g_game.bubble.button : 0u;
        bubble.keySpec = button ? keySpecFor(button, contexts[kGameplay]) : std::string();
        const std::string interact = button ? controllerElement(button, contexts[kGameplay]) : std::string();
        for (const Style style : {Style::Xbox, Style::Nintendo, Style::GameCube})
            setBubbleLetter(bubble, style, interact);
        std::fprintf(stderr, "[prompts] interact bubble: keyboard %s, Xbox %s, Nintendo %s, GameCube %s\n",
                     bubble.keySpec.empty() ? "(the game's)" : bubble.keySpec.c_str(),
                     bubble.letterArt[static_cast<size_t>(Style::Xbox)].empty() ? "(the game's)" : bubble.letterArt[static_cast<size_t>(Style::Xbox)].c_str(),
                     bubble.letterArt[static_cast<size_t>(Style::Nintendo)].empty() ? "(the game's)" : bubble.letterArt[static_cast<size_t>(Style::Nintendo)].c_str(),
                     bubble.letterArt[static_cast<size_t>(Style::GameCube)].empty() ? "(the game's)" : bubble.letterArt[static_cast<size_t>(Style::GameCube)].c_str());
        bool anyBubble = false;
        for (size_t style = 1; style < kStyleCount; ++style)
            anyBubble = anyBubble || bubbleHas(bubble, static_cast<Style>(style));
        if (anyBubble)
            bubble.registered = ps2x::gs::addGeneratedTexture(g_game.bubble.texture, {{0u, 0u, static_cast<uint32_t>(g_game.bubble.size), static_cast<uint32_t>(g_game.bubble.size)}},
                                                              kStyleCount, drawBubble, &bubble);
        // The pictures of single buttons: gameplay's bindings too.
        for (const ButtonPicture &picture : g_game.pictures)
        {
            auto plan = std::make_unique<PicturePlan>();
            plan->picture = &picture;
            plan->keySpec = keySpecFor(picture.symbol, contexts[kGameplay]);
            plan->element = controllerElement(picture.symbol, contexts[kGameplay]);
            const auto shown = [&](Style style) -> std::string
            {
                if (!pictureHas(*plan, style))
                    return "(the game's)";
                return style == Style::Keys ? plan->keySpec : std::string(padLabel(style, plan->element).text);
            };
            bool any = false;
            for (size_t style = 1; style < kStyleCount; ++style)
                any = any || pictureHas(*plan, static_cast<Style>(style));
            if (any)
                plan->registered = ps2x::gs::addGeneratedTexture(picture.texture, {{0u, 0u, picture.size, picture.size}}, kStyleCount,
                                                                 drawPicture, plan.get());
            std::fprintf(stderr, "[prompts] picture of %s (%s): keyboard %s, Xbox %s, Nintendo %s%s\n", symbolName(picture.symbol),
                         picture.texture, shown(Style::Keys).c_str(), shown(Style::Xbox).c_str(), shown(Style::Nintendo).c_str(),
                         any && !plan->registered ? " (needs PCSX2's GS: the game's own stays)" : "");
            pictures.push_back(std::move(plan));
        }
        if (const char *sheet = std::getenv("REUNITE_PROMPTS_SHEET"); sheet && *sheet)
            writeSheet(sheet, plans, bubble, pictures);
        ps2x::pnach::addFrameHook([&runtime]()
                                  {
                                      uint8_t *rdram = runtime.memory().getRDRAM();
                                      if (!rdram)
                                          return;
                                      const Style style = update(rdram, plans, policy, contexts);
                                      // The bubble: the style's composition (the game's when it has none).
                                      const uint32_t variant = bubbleHas(bubble, style) ? static_cast<uint32_t>(style) : 0u;
                                      if (bubble.registered && variant != bubble.variant)
                                      {
                                          bubble.variant = variant;
                                          ps2x::gs::setGeneratedVariant(g_game.bubble.texture, variant);
                                      }
                                      for (const std::unique_ptr<PicturePlan> &plan : pictures)
                                      {
                                          const uint32_t wanted = pictureHas(*plan, style) ? static_cast<uint32_t>(style) : 0u;
                                          if (!plan->registered || wanted == plan->variant)
                                              continue;
                                          plan->variant = wanted;
                                          ps2x::gs::setGeneratedVariant(plan->picture->texture, wanted);
                                      }
                                  });
    }

    bool setSetting(std::string_view value)
    {
        const std::optional<Setting> setting = parseSetting(value);
        if (!setting)
            return false;
        g_setting.store(*setting, std::memory_order_relaxed);
        std::fprintf(stderr, "[prompts] setting: %s\n", kSettingNames[static_cast<size_t>(*setting)]);
        return true;
    }

    uint32_t layoutGeneration()
    {
        return g_layoutGeneration.load(std::memory_order_acquire);
    }

    bool repaintPicture(std::span<const PictureSymbol> symbols, uint8_t *rgba, uint32_t width, uint32_t height, size_t context)
    {
        const int inUse = g_styleInUse.load(std::memory_order_relaxed);
        if (inUse < 0 || g_contextCount == 0u || !rgba)
            return false;
        const Style style = static_cast<Style>(inUse);
        if (style != Style::Keys && style != Style::Xbox && style != Style::Nintendo)
            return false;
        const uint32_t layers = contextLayers()[std::min(context, g_contextCount - 1u)];
        Image img = fromGsRgba(rgba, width, height);
        size_t painted = 0u;
        for (const PictureSymbol &symbol : symbols)
        {
            const Area &box = symbol.box;
            if (box.w == 0u || box.h == 0u || static_cast<uint32_t>(box.x) + box.w > width || static_cast<uint32_t>(box.y) + box.h > height)
                continue;
            const std::string keySpec = style == Style::Keys ? keySpecFor(symbol.symbol, layers) : std::string();
            const std::string element = style == Style::Keys ? std::string() : controllerElement(symbol.symbol, layers);
            if (repaintSymbol(img, symbol, style, keySpec, element))
                ++painted;
        }
        if (painted != 0u)
            toGsRgba(img, rgba);
        std::fprintf(stderr, "[prompts] a picture's symbols in the %s style: %zu of %zu repainted\n", kStyleNames[static_cast<size_t>(style)],
                     painted, symbols.size());
        return painted != 0u;
    }
}
