// The button symbols of Blue Tongue's engine's games as the player's own keys while the keyboard and mouse are in use,
// and as an Xbox, Nintendo Switch or GameCube pad's buttons while one is. The
// controller symbols are made from the game's own: its ✕ disc, R1/L2/R2 shapes and font capitals (Xbox, Switch), its
// unused GameCube symbols (GameCube); a symbol follows the button its action is bound to, for a PlayStation pad too.
//
// The symbols (✕ ○ □ △, the D-pad, R2, L2, R1, L1, Select, the left stick) are characters of the game's fonts, drawn from their glyph records
// every frame. At start this works out, for each symbol and each set of binding layers the game can be in (gameplay,
// menus, the title screens, ...), the key or mouse button controls.ini binds to that pad button there, and draws each one
// as a keycap in the game's own style (a charcoal key with a soft outline and a light label, in the box and at the
// softness of the game's symbols; labels and mouse from Kenney's Input Prompts) into an empty part of the font's atlas,
// through PCSX2's GS (ps2x::gs::addGeneratedTexture). Each vblank a frame hook points the symbols' glyph records at the
// keycaps of the current layers while the keyboard and mouse are the prompt device, and back at the game's own symbols
// otherwise: the same texture both ways, the text's layout untouched. The texts that name the Start button in words read
// "Press [key]" then, the key being a spare glyph pointed at the Start key's keycap; a game's in-world interact bubble
// (a texture, not a glyph) switches between compositions of its texture, and so do its pictures of single buttons.
//
// The prompt device: REUNITE_BUTTON_PROMPTS (config.ini [Gameplay] ButtonPrompts) = auto (default: player 1's last
// deliberate input, ps2x::input::lastDevice, and its controller's kind, ps2x::input::controllerType; a controller
// until then if one is connected; the keyboard and mouse whenever none is), keyboard, controller, or one of
// playstation, xbox, nintendo, gamecube. In a game whose fonts have no GameCube symbols (it never came out on the
// GameCube) a GameCube pad and the gamecube setting get the PlayStation ones.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

class PS2Runtime;

namespace reunite::prompts
{
    // The button symbols, named by their character codes in the fonts of the engine's first games (L1 only in some of
    // them). A font that numbers its symbols otherwise gives each cell the code it has it at (Cell::glyph).
    constexpr uint16_t kCross = 0x163u;
    constexpr uint16_t kSquare = 0x164u;
    constexpr uint16_t kTriangle = 0x165u;
    constexpr uint16_t kCircle = 0x166u;
    constexpr uint16_t kDpad = 0x171u;
    constexpr uint16_t kR2 = 0x172u;
    constexpr uint16_t kL2 = 0x177u;
    constexpr uint16_t kR1 = 0x178u;
    constexpr uint16_t kL1 = 0x179u;
    constexpr uint16_t kLeftStick = 0x17Bu; // the keyboard shows the keys of its four directions; a controller its own stick
    constexpr uint16_t kSelect = 0x17Cu;
    // The right stick, in pictures only (no font has it: a private-use code): the keyboard style shows the mouse button
    // a game's layer aims it with (GamePrompts::rightStickAim); a controller its own stick.
    constexpr uint16_t kRightStick = 0xE001u;
    // A spare cell (a GameCube symbol's code no string uses) that stands for the Start key in the texts that name the
    // Start button in words (Words).
    constexpr uint16_t kStart = 0x167u;

    // A rectangle of texels.
    struct Area
    {
        uint16_t x;
        uint16_t y;
        uint16_t w;
        uint16_t h;
    };

    // A keyboard key's colours, 0..1: its outline, its fill, the darker fill at its rim, its label.
    struct KeyColours
    {
        float edge[3]{};
        float fill[3]{};
        float shade[3]{};
        float label[3]{};
    };

    // A symbol's glyph as the font has it: the record's +2/+4 x/y in the atlas and +6/+7 w/h. The text draw covers
    // (w + 1) x (h + 1) texels from x/y. `box`: where the game's own symbol is drawn inside that cell (its texels of
    // alpha above 64 of 128 in the dumped atlas): the keycap takes the same box, so it sits exactly where the game puts
    // that symbol: on the text's baseline, as the game sits all its button symbols. `yOffset`: the record's +10, the
    // glyph's vertical offset as the loaded font has it (a RAM dump): with x/y/w/h it identifies the game's own record
    // before the hook touches it. `shape`: a spare cell (a GameCube symbol) shows its keycap with this symbol's record
    // geometry (w, h, y offset; both have no spacing) and box, so it looks and sits like it; 0 = its own.
    // `stands`: a spare cell that stands for that symbol's button in one text of the game, written there by the game
    // layer instead of the symbol (a game's in-world interact prompt, drawn with the button's glyph like any text). It
    // shows what that symbol shows in every style (give it the symbol as its `shape` too), except that the keyboard
    // style draws its key in `colours`, as an interact bubble's key is drawn in the bubble's colours: that prompt keeps
    // the colour of the game's own symbol. 0 = none. `glyph`: the character code the font and the game's texts have this
    // symbol at, when it is not `code` (0: `code`). `context`: a cell that always shows the bindings of this context
    // (GamePrompts::contexts) whatever the game is in, as a page that lists the controls in play shows them while it is
    // up (a spare cell standing for a symbol, written by the game layer into that page's texts); -1: the game's own.
    struct Cell
    {
        uint16_t code;
        uint16_t x;
        uint16_t y;
        uint8_t w;
        uint8_t h;
        Area box;
        int8_t yOffset;
        uint16_t shape = 0u;
        uint16_t stands = 0u;
        const KeyColours *colours = nullptr;
        uint16_t glyph = 0u;
        int8_t context = -1;
    };

    constexpr size_t kMaxCells = 24u;

    // One of the game's GameCube symbols: the controller element it is on a GameCube pad (as the bindings name SDL's
    // buttons: SDL's GameCube faces are A X B Y south/east/west/north, the triggers L R, Z its right shoulder), its
    // cell (x, y, w, h as its glyph record has them) and the vertical centre of its art in the cell (texels from the
    // cell's top: the middle of its texels of alpha above 64).
    struct GameCubeArt
    {
        const char *element;
        uint16_t x;
        uint16_t y;
        uint8_t w;
        uint8_t h;
        float centre;
    };

    // A capital of the font (its glyph record's cell): the Xbox and Nintendo symbols' letters are the font's own, as the
    // game's R1/R2/L2 symbols' are.
    struct Letter
    {
        char ch;
        uint16_t x;
        uint16_t y;
        uint8_t w;
        uint8_t h;
    };

    // A font with button symbols. Free atlas texels (`areas`): rows and columns no glyph uses (one texel of them may be
    // sampled by a neighbouring glyph's filtering: the keycaps keep a transparent texel round them). `padSymbols` false:
    // a font without the game's controller symbols, whose cells only stand for buttons in texts the game layer writes
    // (Cell::stands, shaped by a cell of a code no glyph of the font has): they show the keys in the keyboard style and
    // their own glyphs in the others (no Xbox or Nintendo symbol is made without the game's art to make it from).
    struct Font
    {
        const char *name;    // in the GUI's font registry
        const char *texture; // the atlas's PCSX2 replacement name (the texture dumps)
        std::array<Cell, kMaxCells> cells;
        size_t cellCount;
        std::array<Area, 2> areas;
        size_t areaCount;
        std::array<GameCubeArt, 8> gameCube;
        size_t gameCubeCount;
        std::array<Letter, 8> letters; // A B L R T X Y Z
        size_t letterCount;
        float letterScale; // a single capital on a disc, of the font's size
        bool padSymbols = true;
    };

    // The binding layers the game can be in (the game layer switches them on): 0 must be gameplay (no layer) and 1 the
    // menus; a layer set that is none of them counts as the menus.
    constexpr size_t kMaxContexts = 4u;
    struct Context
    {
        const char *name;                     // for the log
        std::array<const char *, 2> layers{}; // the binding layers on (ps2_host_input::inputLayerBit names)
    };

    // A text that names a button in words, rewritten in place in the string table while the style in use draws that
    // button's symbol as a symbol of its own (the Start key or button: "Press [key]"; the D-pad as the keyboard's arrow
    // keys) and given back otherwise; `keys` must not be longer than `game`. The symbol's cell decides: the first font
    // with a cell of that code.
    struct Words
    {
        uint32_t id;     // in the game's string table
        size_t context;  // where it shows: whose bindings it names
        std::u16string_view game;
        std::u16string_view keys;
        uint16_t symbol = kStart; // the button's symbol (its cell)
    };

    // A game's interact bubble (a texture drawn in the world over what can be interacted with, not a glyph): a
    // composition per style. The keyboard's key is drawn like the font keys but in the bubble's colours, in the box its
    // disc fills; a controller's is the game's own bubble with its mark removed (refilled from its rings) and the
    // interact button's letter in the style's colour.
    struct Bubble
    {
        const char *texture = nullptr; // its PCSX2 replacement name; nullptr: the game has none
        int size = 0;                  // square, texels
        Area box{};                    // the disc
        float edge[3]{}, fill[3]{}, shade[3]{}, label[3]{}; // the keycap's colours
        float centreX = 0.0f, centreY = 0.0f;               // its ring's centre, texels
        uint16_t button = 0u;                               // the symbol of its interact button (its gameplay binding)
    };

    // A texture of the game's GUI that is one button's picture and nothing else (an icon over what can be interacted
    // with, a step of a button sequence, normal or pressed), not a glyph: a composition per style. The keyboard's key
    // is drawn like the font keys, in the box of the game's disc or block; an Xbox or Switch pad's is that disc or block
    // with its mark or label removed and the pad's own on it. The PlayStation and GameCube styles keep the game's
    // picture, and so does a button without a key or label.
    struct ButtonPicture
    {
        const char *texture; // its PCSX2 replacement name
        uint16_t size;       // square, texels
        uint16_t symbol;     // the button (kCross...): its gameplay binding is shown
        Area box;            // the disc (a face button) or the block (a shoulder), texels
        uint8_t rim;         // texels of the disc's or block's edge that are neither mark nor label (its lit rim, the
                             // ring of a pressed button): kept in the controller styles
        KeyColours colours;  // the key's: the disc's or block's own, the label in the mark's colour
    };

    // The game's GUI font registry: `entries` entries of `entryBytes` at `address`, each +0 the name, +4 the font (whose +0
    // is its glyph data: +0xC the last code, +0xE the first, +0x14 an index per code, +0x18 the 12-byte glyph records),
    // `inUse` non-zero while the entry is in use. `paged`: the font's index is a page per high byte of the code (+0xC 256
    // ranges of a u16 first and last code, +0x14 256 pages of an index per code from its range's first, 0 = none), and a
    // font whose +0 is 0 keeps its glyph data in the font file's record at its +4, from that record's +4.
    struct FontRegistry
    {
        uint32_t address = 0u;
        uint32_t entries = 0u;
        uint32_t entryBytes = 0u;
        uint32_t inUse = 0u;
        bool paged = false;
    };

    struct GamePrompts
    {
        std::span<const Font> fonts;
        FontRegistry registry;
        std::span<const Context> contexts;
        std::span<const Words> words;
        Bubble bubble;
        std::span<const ButtonPicture> pictures; // for the life of the program
        // The binding layers on now (the game layer's), and a string of the game's string table (UTF-16; 0 when it has
        // none or none is loaded yet).
        uint32_t (*activeInputLayers)(const uint8_t *rdram) = nullptr;
        uint32_t (*localeString)(const uint8_t *rdram, uint32_t id) = nullptr;
        // The binding ("Pointer-0/LeftButton") with which the game layer aims player 1's right stick itself (the mouse
        // pointing it), shown for kRightStick in the keyboard style; nullptr: none (the game's own stick stays).
        const char *rightStickAim = nullptr;
    };

    // Hands the keycaps to the GS and installs the frame hook. After the runtime exists and before it runs (the GS opens
    // at its first command and takes the keycaps then).
    void install(PS2Runtime &runtime, const GamePrompts &game);

    // The setting from now on ("auto", "keyboard", "controller", "playstation", "xbox", "nintendo" or "gamecube", any
    // case; the pad FIFO's "!prompts"). Any thread. False for another value.
    bool setSetting(std::string_view value);

    // A picture of the game's with button symbols painted in, which the GS gets in a form the generated replacements
    // cannot reach (a controls diagram stored compressed, rebuilt by the game layer as the game loads it): where each
    // symbol is.
    struct PictureSymbol
    {
        uint16_t symbol; // kCross...
        Area box;        // the symbol's disc or shape (its dark texels), texels of the picture
    };

    // Repaints a picture's symbols as the style in use shows them for the bindings of `context` (GamePrompts::contexts;
    // 0 = gameplay): the bound key over the symbol's place (refilled from the background beside it), or an Xbox or Switch
    // pad's letters on the symbol's own disc or shape, its mark or label removed. The PlayStation and GameCube styles
    // leave the picture as it is, and so does a symbol without a key or label. `rgba`: straight RGBA with the GS's alpha
    // (0x80 opaque), `width` x `height` texels, rows top to bottom. Returns whether anything changed. The EE thread, after
    // install (the style is the frame hook's).
    bool repaintPicture(std::span<const PictureSymbol> symbols, uint8_t *rgba, uint32_t width, uint32_t height, size_t context = 0u);

    // A number that changes whenever a symbol's glyph record takes another size (a style whose symbols have sizes of
    // their own: the GameCube's, the game's own art) or a text naming a button (Words) is rewritten. What the game laid
    // out before (a prompt's symbol and label side by side, the text it copied for it) overlaps, leaves a gap or names
    // the button the old way until laid out again: a game layer that can lay its prompts out again does it when this
    // changes. Any thread.
    uint32_t layoutGeneration();
}
