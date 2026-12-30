// Nicktoons: Attack of the Toybots' description for the button symbols (src/button_glyphs.h;
//).
#include "button_glyphs.h"

#include "game_options.h"
#include "menu_mouse.h"

#include <iterator>

namespace reunite::toybots
{
    namespace
    {
        using namespace reunite::prompts;

        // The symbols are characters U+0100-U+010B of VAGRounded_12 (the other two fonts have none), not the codes of the
        // engine's earlier games: each cell names its own (Cell::glyph).
        constexpr Cell symbolCell(uint16_t symbol, uint16_t glyph, uint16_t x, uint16_t y, uint8_t w, uint8_t h, Area box, int8_t yOffset)
        {
            return {symbol, x, y, w, h, box, yOffset, 0u, 0u, nullptr, glyph};
        }

        // The font (DATA/GUI/FONTS.TRB, its atlas a 4-bit texture of the same file). Cells and y offsets from the loaded
        // font's glyph records (read in a RAM dump); boxes from the dumped atlas (texels of
        // alpha above 64 of 128).
        constexpr Font kFonts[] = {
            // vagrounded_12.tga, 512x256: □ ○ △ ✕, the D-pad's four arrows (U+0104; U+0105, the D-pad as a cross, is in no
            // text), L2, R2, Select (50 wide), L1 and R1 (50 wide), the left stick (U+010B, "Steer", "Roll": the keyboard's
            // move keys). Free: rows 219-255, and the Wii version's symbols beside the left stick (x 82-511 of rows
            // 134-218: ① ② Ⓐ Ⓑ C Z +, -, Home, its D-pad and its stick, U+010C-U+0116, which no text of this version uses;
            // the loaded string table has only U+0100-U+010B).
            {"VAGRounded_12",
             "18091e5691c17ac6-a8cf00fec3b4f4ec-00002254",
             {{symbolCell(kSquare, 0x100u, 28, 100, 32, 32, {3, 3, 27, 27}, -4),
               symbolCell(kCircle, 0x101u, 60, 100, 32, 32, {3, 3, 27, 27}, -4),
               symbolCell(kTriangle, 0x102u, 92, 100, 32, 32, {3, 3, 27, 27}, -4),
               symbolCell(kCross, 0x103u, 124, 100, 32, 32, {3, 3, 27, 27}, -4),
               symbolCell(kDpad, 0x104u, 156, 100, 32, 32, {3, 4, 28, 25}, -4),
               symbolCell(kL2, 0x106u, 220, 100, 32, 32, {2, 1, 26, 24}, 0),
               symbolCell(kR2, 0x107u, 252, 100, 32, 32, {2, 1, 26, 24}, 0),
               symbolCell(kSelect, 0x108u, 284, 100, 50, 32, {2, 1, 45, 29}, -2),
               symbolCell(kL1, 0x109u, 344, 100, 50, 32, {6, 1, 38, 20}, 2),
               symbolCell(kR1, 0x10Au, 408, 100, 50, 32, {6, 1, 38, 20}, 2),
               symbolCell(kLeftStick, 0x10Bu, 40, 143, 40, 41, {4, 4, 34, 34}, -8)}},
             11u,
             {{{82, 134, 430, 85}, {0, 219, 512, 37}}},
             2u,
             {},
             0u, // no GameCube symbols: a GameCube pad shows the game's own (the PlayStation ones)
             {{{'A', 53, 1, 13, 24}, {'B', 67, 1, 10, 24}, {'L', 177, 1, 9, 24}, {'R', 258, 1, 10, 24},
               {'T', 280, 1, 11, 24}, {'X', 339, 1, 13, 24}, {'Y', 353, 1, 12, 24}, {'Z', 366, 1, 12, 24}}},
             8u,
             1.0f},
        };

        // The binding layers the game can be in (activeInputLayers).
        constexpr Context kContexts[] = {
            {"gameplay", {}},
            {"menus", {"Menus"}},
            {"title", {"Menus", "Title"}}, // the boot screens and the title
            {"mech", {"Mech"}},            // kMechPromptContext: a mech level's gameplay (the mouse aims there)
        };
        static_assert(std::size(kContexts) == kMechPromptContext + 1u);
    }

    void installButtonPrompts(PS2Runtime &runtime)
    {
        GamePrompts d;
        d.fonts = kFonts;
        // The GUI's font registry (Font_AcquireByName 0x252C68, FontRegistry_Find 0x252D38): 16 entries of 16 bytes at
        // 0x3EE130, +0 the name, +4 the font, +8 its owner, +0xC a reference count; the index paged (Font_FindGlyph
        // 0x252AE0).
        d.registry = {0x3EE130u, 16u, 16u, 0xCu, true};
        d.contexts = kContexts;
        // No texts to reword: the title's "Press START button" is CgBetonExtraBold_26's, a font without symbols or a spare
        // glyph; "Press START to join" speaks to a second player.
        // No interact bubble: the world prompts are Volcano's (WorldPrompt_Acquire 0x175F98), which draw a glyph.
        d.activeInputLayers = &activeInputLayers;
        // In the mech levels the mouse's left button aims the right stick (mech_aim.h, part of the mouse in menus).
        d.rightStickAim = menu_mouse::enabled() ? "Pointer-0/LeftButton" : nullptr;
        prompts::install(runtime, d);
        // The CONTROL SETTINGS diagram: a picture with the symbols painted in, rebuilt as it loads.
        installControllerDiagrams(runtime);
    }
}
