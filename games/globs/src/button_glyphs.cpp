// SpongeBob SquarePants featuring Nicktoons: Globs of Doom's description for the button symbols (src/button_glyphs.h;
//).
#include "button_glyphs.h"

#include "game_options.h"
#include "guest_ram.h"
#include "ps2_runtime.h"

#include <cstdio>
#include <iterator>
#include <string_view>

namespace reunite::globs
{
    namespace
    {
        using namespace reunite::prompts;

        // The symbols are characters U+0100-U+010B of Realpolitik_Condensed (Attack of the Toybots' codes; Boogers_BB, the
        // other font, has accented capitals there): each cell names its own (Cell::glyph).
        constexpr Cell symbolCell(uint16_t symbol, uint16_t glyph, uint16_t x, uint16_t y, uint8_t w, uint8_t h, Area box)
        {
            return {symbol, x, y, w, h, box, 0, 0u, 0u, nullptr, glyph};
        }

        // The shape of the labels' keys in Boogers_BB: a cell of a code the font has no glyph at and no button is, so no
        // record and no key of its own: 30 x 35 like a capital's cell (35 high, the line's height), the key over the
        // capitals' height (their ink is rows 7-29) and a little more.
        constexpr uint16_t kLabelKeyShapeCode = 0x1FFu;
        constexpr Cell kLabelKeyShape = {kLabelKeyShapeCode, 0, 456, 30, 35, {1, 5, 28, 26}, 0};

        // CONTROL SETTINGS (ControlSettingsMenu_SetUp 0x144EE0) is a picture of the DualShock 2 with lines to its labels,
        // XUI texts in words in Boogers_BB. While the keyboard and mouse are in use each label names its key after its
        // words ("JUMP [the jump key]"), the key of play, not of the menu the page is: a spare cell of that font (an
        // accented capital, in no text of the English version; its record as the loaded font has it) standing for the
        // button, shaped as a key of the font's capitals' height (kLabelKeyShape) and showing gameplay's bindings
        // (Cell::context). Boogers_BB has no controller symbols to make an Xbox or Nintendo one from: in those styles,
        // as in the PlayStation one, the labels keep the game's words.
        constexpr Cell gameplayCell(uint16_t glyph, uint16_t x, uint16_t y, uint8_t w, uint8_t h, uint16_t symbol)
        {
            return {glyph, x, y, w, h, {}, 0, kLabelKeyShapeCode, symbol, nullptr, glyph, 0};
        }
        constexpr uint16_t kAttackKey = 0x10Cu;
        constexpr uint16_t kJumpKey = 0x10Du;
        constexpr uint16_t kInteractKey = 0x10Eu;
        constexpr uint16_t kGadgetComboKey = 0x10Fu;
        constexpr uint16_t kGadgetAttackKey = 0x110u;
        constexpr uint16_t kSwapKey = 0x111u;
        constexpr uint16_t kDropOutKey = 0x112u;
        constexpr uint16_t kMoveKey = 0x113u;
        constexpr uint16_t kPauseKey = 0x114u;

        // The font (DATA/GUI/FONTS.TRB, its atlas an 8-bit indexed texture of the same file). Cells from the loaded font's
        // glyph records (read in a RAM dump, the font registry at 0x412770: no symbol has a y
        // offset or spacing); boxes from the dumped atlas (texels of alpha above
        // 64 of 128).
        constexpr Font kFonts[] = {
            // 512x512: □ ○ △ ✕, the D-pad's four arrows (U+0104; U+0105, the D-pad as a cross, is in no text), L2, R2,
            // Select, L1 and R1 (51 wide), the left stick (U+010B, "MOVE CHARACTER"), and the PS2's START button (U+0117,
            // 51 wide, in no text): the Start key of the title's "Press START button" (kWords). Free: rows 451-511, and the
            // Wii version's symbols (① ② Ⓐ Ⓑ C, its stick, U+010C-U+0111 at x 241-511 of rows 332-377), which no text of
            // this version uses (the loaded string table has only U+0100-U+010B and the collectables' icons U+0119 and
            // U+011A).
            {"Realpolitik_Condensed",
             "b784706729055f8f-d677724e142c89f-00002653",
             {{symbolCell(kSquare, 0x100u, 257, 295, 32, 32, {3, 3, 27, 27}),
               symbolCell(kCircle, 0x101u, 292, 295, 32, 32, {3, 3, 27, 27}),
               symbolCell(kTriangle, 0x102u, 327, 295, 32, 32, {2, 3, 27, 27}),
               symbolCell(kCross, 0x103u, 362, 295, 32, 32, {2, 3, 27, 27}),
               symbolCell(kDpad, 0x104u, 397, 295, 32, 32, {2, 4, 28, 24}),
               symbolCell(kL2, 0x106u, 467, 295, 32, 32, {3, 1, 26, 24}),
               symbolCell(kR2, 0x107u, 1, 332, 32, 32, {3, 1, 26, 24}),
               symbolCell(kSelect, 0x108u, 36, 332, 51, 32, {3, 1, 45, 29}),
               symbolCell(kL1, 0x109u, 90, 332, 51, 32, {7, 3, 38, 20}),
               symbolCell(kR1, 0x10Au, 144, 332, 51, 32, {6, 3, 38, 20}),
               symbolCell(kLeftStick, 0x10Bu, 198, 332, 40, 41, {4, 2, 34, 34}),
               symbolCell(kStart, 0x117u, 196, 379, 51, 32, {3, 1, 45, 29})}},
             12u,
             {{{0, 451, 512, 61}, {241, 332, 271, 46}}},
             2u,
             {},
             0u, // no GameCube symbols: a GameCube pad shows the game's own (the PlayStation ones)
             {{{'A', 101, 38, 16, 32}, {'B', 122, 38, 16, 32}, {'L', 332, 38, 17, 32}, {'R', 459, 38, 16, 32},
               {'T', 2, 73, 15, 32}, {'X', 84, 73, 17, 32}, {'Y', 106, 73, 15, 32}, {'Z', 125, 73, 17, 32}}},
             8u,
             // The capitals' ink is 20 texels high (Attack of the Toybots' 14-15, drawn at 1): about its size on a disc.
             0.72f},
            // 512x512, no button symbols: CONTROL SETTINGS' labels' keys only (the gameplay cells above, U+010C-U+0114:
            // Č č Ď ď Đ đ Ē ē Ĕ, which no English text uses). Free: rows 456-511 and x 253-511 of rows 416-455.
            {"Boogers_BB",
             "96b0b3d4b7fc5519-cb0232ce52feb6fc-00002653",
             {{kLabelKeyShape,
               gameplayCell(kAttackKey, 26, 383, 22, 35, kSquare),
               gameplayCell(kJumpKey, 51, 383, 22, 35, kCross),
               gameplayCell(kInteractKey, 76, 383, 20, 35, kTriangle),
               gameplayCell(kGadgetComboKey, 99, 383, 22, 35, kL1),
               gameplayCell(kGadgetAttackKey, 124, 383, 23, 35, kR1),
               gameplayCell(kSwapKey, 150, 383, 23, 35, kDpad),
               gameplayCell(kDropOutKey, 176, 383, 18, 35, kSelect),
               gameplayCell(kMoveKey, 197, 383, 17, 35, kLeftStick),
               gameplayCell(kPauseKey, 217, 383, 17, 35, kStart)}},
             10u,
             {{{0, 456, 512, 56}, {253, 416, 259, 40}}},
             2u,
             {},
             0u,
             {},
             0u,
             1.0f,
             false},
        };

        // The buttons the game shows as pictures, not glyphs (8-bit textures of its GUI files): the △ of the hand's icon
        // over what can be interacted with (FG_ICONS.TRB's PS2Interact1/2), the L1 of the "COMBO" prompt
        // (FG_COMBO_PROMPTS.TRB, FG_ICONS' PS2Combo1/2), and the gadget combo's steps, normal and pressed
        // (FG_COMBO_SEQUENCE_MENU.TRB; the combo reads the face buttons with gameplay's bindings, no layer on). Those
        // files' Wii remote, C button and D-pad are in groups this version never shows. Each a disc of 52 texels lit from
        // above with a grey rim (54 and a yellow ring once pressed), its mark's reach 21.8 at most, L1 a block of 54 x 28;
        // the colours measured on the discs.
        constexpr uint16_t kPictureSize = 64u;
        constexpr KeyColours keyOn(const float (&edge)[3], float fill, float shade, const float (&label)[3])
        {
            return {{edge[0] / 255.0f, edge[1] / 255.0f, edge[2] / 255.0f},
                    {fill / 255.0f, fill / 255.0f, fill / 255.0f},
                    {shade / 255.0f, shade / 255.0f, shade / 255.0f},
                    {label[0] / 255.0f, label[1] / 255.0f, label[2] / 255.0f}};
        }
        constexpr float kDiscFill = 70.0f, kDiscShade = 56.0f;
        constexpr float kBlockFill = 48.0f, kBlockShade = 41.0f;
        constexpr float kRimGrey[3] = {106.0f, 106.0f, 106.0f};
        constexpr float kPressedYellow[3] = {187.0f, 176.0f, 52.0f};
        constexpr float kTeal[3] = {87.0f, 254.0f, 243.0f};
        constexpr float kPink[3] = {254.0f, 137.0f, 191.0f};
        constexpr float kBlue[3] = {125.0f, 135.0f, 166.0f};
        constexpr float kRed[3] = {218.0f, 110.0f, 87.0f};
        constexpr float kLabelLight[3] = {234.0f, 234.0f, 234.0f};
        constexpr ButtonPicture step(const char *texture, uint16_t symbol, const float (&mark)[3])
        {
            return {texture, kPictureSize, symbol, {6, 6, 52, 52}, 4u, keyOn(kRimGrey, kDiscFill, kDiscShade, mark)};
        }
        constexpr ButtonPicture pressed(const char *texture, uint16_t symbol, const float (&mark)[3])
        {
            return {texture, kPictureSize, symbol, {6, 6, 54, 54}, 5u, keyOn(kPressedYellow, kDiscFill, kDiscShade, mark)};
        }
        constexpr ButtonPicture kPictures[] = {
            step("403c834626293e8b-2d6b00c63fd68784-00001993", kTriangle, kTeal), // the interact icon's too
            step("6e56ba678da77212-8064aa91084cc854-00001993", kSquare, kPink),
            step("c233f56fa8cc2e29-ade497f45f680cad-00001993", kCross, kBlue),
            step("192259e068de1ede-b70ec1fe56adfdc6-00001993", kCircle, kRed),
            pressed("5f1a1b47f9c16c66-6f44fd9aa80b2479-00001993", kTriangle, kTeal),
            pressed("3819d5bad54c65-5cfce53dd293877d-00001993", kSquare, kPink),
            pressed("eb619e373748802c-640a860ff5e57762-00001993", kCross, kBlue),
            pressed("36786de4d5f70710-1fc1ccca956e5fdf-00001993", kCircle, kRed),
            {"a7c26516b2c98181-ecdb2c6381c7dc84-00001993", kPictureSize, kL1, {5, 18, 54, 28}, 5u, keyOn(kRimGrey, kBlockFill, kBlockShade, kLabelLight)},
        };

        // The binding layers the game can be in (activeInputLayers).
        constexpr Context kContexts[] = {
            {"gameplay", {}},
            {"menus", {"Menus"}},
            {"title", {"Menus", "Title"}}, // the logos' movies and the title ("Press START button")
        };

        // The texts that name a button in words: the title's "Press START button" (string 0x225, Realpolitik_Condensed)
        // reads "Press [the Start key]" while the style in use draws Start as a symbol of its own. "Press START button to
        // Join" (0x2C, 0x1CB) speaks to a second player, whose controller it names: left as it is. Then CONTROL SETTINGS'
        // labels (strings 0x17A-0x187, fetched only by its set-up, which joins some of them and lets the text wrap in its
        // box: "PAUSE" " / " "JOIN GAME" " " "(PLAYER 2)"): each with its key of play after its words (the gameplay cells
        // above).
        constexpr Words kWords[] = {
            {0x225u, 2u, u"Press START button", u"Press \x0117"},
            {0x187u, 0u, u"ATTACK", u"ATTACK \x010C", kAttackKey},
            {0x184u, 0u, u"JUMP", u"JUMP \x010D", kJumpKey},
            {0x183u, 0u, u"INTERACT", u"INTERACT \x010E", kInteractKey},
            {0x17Au, 0u, u"GADGET COMBO", u"GADGET COMBO \x010F", kGadgetComboKey},
            {0x17Bu, 0u, u"GADGET ATTACK", u"GADGET ATTACK \x0110", kGadgetAttackKey},
            // "CHARACTER SWAP" " " "(SINGLE PLAYER)", wrapped in its box after SWAP: the key after the second line's words
            // (wrapped below them), not the first's (which split "(SINGLE PLAYER)" in two).
            {0x182u, 0u, u"(SINGLE PLAYER)", u"(SINGLE PLAYER) \x0111", kSwapKey},
            {0x17Du, 0u, u"DROP OUT", u"DROP OUT \x0112", kDropOutKey},
            {0x17Eu, 0u, u"MOVE CHARACTER", u"MOVE CHARACTER \x0113", kMoveKey},
            {0x17Fu, 0u, u"PAUSE", u"PAUSE \x0114", kPauseKey},
        };
        constexpr size_t kFirstLabel = 1u;

        // The text system *(0x3D9494) (gp-0x745C; the menus fetch their strings with Locale_GetString 0x298B40(it, id)):
        // +0x20 the string table, +0 its count, +4 a pointer per string (UTF-16).
        constexpr uint32_t kTextSystemPointer = 0x3D9494u;
        constexpr uint32_t kStringTable = 0x20u;

        // The labels' strings are as long as their words, so each gets a copy in the runtime's own guest memory with room
        // for the key, and the table's entry points at it before the page fetches it (the shared module writes the words
        // or the key into the string the table names).
        constexpr uint32_t kLabelChars = 32u;
        PS2Runtime *g_runtime = nullptr;
        uint32_t g_labelCopies[std::size(kWords)] = {};

        bool stringIs(const uint8_t *rdram, uint32_t text, std::u16string_view words)
        {
            if (!guest::inRamRange(text, static_cast<uint32_t>(2u * words.size() + 2u)))
                return false;
            for (size_t i = 0; i <= words.size(); ++i)
                if (guest::readHalf(rdram, text + static_cast<uint32_t>(2u * i)) != (i < words.size() ? words[i] : 0u))
                    return false;
            return true;
        }

        uint32_t localeString(const uint8_t *rdram, uint32_t id)
        {
            const uint32_t system = guest::readWord(rdram, kTextSystemPointer);
            if (!guest::inRamRange(system, kStringTable + 4u))
                return 0u;
            const uint32_t table = guest::readWord(rdram, system + kStringTable);
            if (!guest::inRamRange(table, 8u) || id >= guest::readWord(rdram, table))
                return 0u;
            const uint32_t strings = guest::readWord(rdram, table + 4u);
            if (!guest::inRamRange(strings, 4u * (id + 1u)))
                return 0u;
            const uint32_t entry = strings + 4u * id;
            const uint32_t text = guest::readWord(rdram, entry);
            if (!guest::inRamRange(text, 2u))
                return 0u;
            size_t label = std::size(kWords);
            for (size_t i = kFirstLabel; i < std::size(kWords); ++i)
                if (kWords[i].id == id)
                    label = i;
            if (label == std::size(kWords))
                return text;
            // A label: its copy, made (and the table pointed at it) while the table still names the game's string.
            uint32_t &copy = g_labelCopies[label];
            if (text == copy && copy != 0u)
                return copy;
            if (!stringIs(rdram, text, kWords[label].game) || !g_runtime)
                return 0u;
            if (copy == 0u)
                copy = g_runtime->guestMalloc(2u * kLabelChars, 16u);
            if (copy == 0u)
                return 0u;
            uint8_t *writable = const_cast<uint8_t *>(rdram);
            const std::u16string_view words = kWords[label].game;
            for (size_t i = 0; i <= words.size(); ++i)
                guest::writeHalf(writable, copy + static_cast<uint32_t>(2u * i), i < words.size() ? words[i] : 0u);
            guest::writeWord(writable, entry, copy);
            std::fprintf(stderr, "[prompts] string %#x (CONTROL SETTINGS' label): a copy at %08x with room for its key\n", id, copy);
            return copy;
        }
    }

    void installButtonPrompts(PS2Runtime &runtime)
    {
        g_runtime = &runtime;
        GamePrompts d;
        d.fonts = kFonts;
        // The GUI's font registry (0x255F50 finds a font by name in it): 16 entries of 16 bytes at 0x412770, +0 the name,
        // +4 the font, +8 its owner, +0xC a reference count; the index paged (the glyph lookup 0x255800).
        d.registry = {0x412770u, 16u, 16u, 0xCu, true};
        d.contexts = kContexts;
        d.words = kWords;
        d.pictures = kPictures;
        d.localeString = &localeString;
        d.activeInputLayers = &activeInputLayers;
        prompts::install(runtime, d);
    }
}
