// Nicktoons Unite!'s description for the button symbols (src/button_glyphs.h).
#include "button_glyphs.h"

#include "game_options.h"
#include "game_state.h"

namespace reunite::options
{
    namespace
    {
        using namespace reunite::prompts;

        // The fonts (MAIN.GUI's glyph tables, the dumped atlases).
        constexpr Font kFonts[] = {
            // Fonts\Rekord-Black_16.tga, 512x512: all eight symbols, and the spare cell U+0167 for the Start key (the
            // title's and the upgrade page's words are in this font). Free: rows 235-284 and 321-511.
            {"Rekord_16",
             "3e6c2a00cc8225d-982e731b082d343e-00002653",
             {{{kCross, 356, 157, 28, 28, {1, 2, 26, 26}, 0},
               {kCircle, 390, 157, 28, 28, {1, 2, 26, 26}, 0},
               {kSquare, 424, 157, 28, 28, {1, 2, 26, 26}, 0},
               {kTriangle, 458, 157, 28, 28, {1, 2, 26, 26}, 0},
               {kDpad, 88, 191, 29, 25, {1, 0, 28, 24}, 4},
               {kR2, 202, 194, 29, 24, {1, 0, 26, 24}, 3},
               {kL2, 234, 194, 27, 24, {1, 0, 26, 24}, 3},
               {kR1, 402, 195, 38, 20, {0, 0, 38, 20}, 0},
               {kStart, 150, 191, 27, 25, {}, 3, kCross}}},
             9u,
             {{{0, 321, 512, 191}, {0, 235, 512, 50}}},
             2u,
             {{{"FaceSouth", 150, 191, 27, 25, 13.0f},        // A, U+0167
               {"FaceEast", 179, 191, 18, 25, 13.0f},         // X, U+0169
               {"FaceWest", 451, 199, 25, 25, 12.5f},         // B, U+0168
               {"FaceNorth", 367, 195, 27, 17, 9.0f},         // Y, U+0170
               {"+LeftTrigger", 266, 194, 29, 17, 8.0f},      // L, U+0173
               {"+RightTrigger", 299, 194, 30, 17, 8.5f},     // R, U+0174
               {"RightShoulder", 1, 218, 49, 16, 8.5f},       // Z, U+0176
               {"dpad", 119, 190, 28, 26, 13.0f}}},           // the D-pad, U+0175
             8u,
             {{{'A', 452, 33, 16, 29}, {'B', 2, 2, 14, 29}, {'L', 154, 2, 13, 29}, {'R', 260, 2, 16, 29},
               {'T', 295, 2, 14, 29}, {'X', 368, 2, 17, 29}, {'Y', 387, 2, 15, 29}, {'Z', 404, 2, 14, 29}}},
             8u,
             0.78f},
            // Fonts\CCThatsAllFolks_17.tga, 512x256: the face buttons and the D-pad. Free: columns 0-248 of rows 181-255.
            {"CCThatsAllFolks_18",
             "5589cb7b3dd43fc8-e1cdaaef8e199f85-00002253",
             {{{kCross, 355, 155, 30, 32, {2, 4, 26, 26}, 0},
               {kCircle, 388, 155, 30, 32, {3, 4, 26, 26}, 0},
               {kSquare, 422, 155, 30, 32, {3, 4, 26, 26}, 0},
               {kTriangle, 455, 155, 30, 32, {4, 4, 26, 26}, 0},
               {kDpad, 282, 202, 28, 27, {0, 0, 27, 27}, 0}}},
             5u,
             {{{0, 181, 249, 75}}},
             1u,
             {{{"FaceSouth", 358, 196, 31, 32, 16.0f},        // A, U+0167
               {"FaceEast", 392, 197, 22, 32, 16.0f},         // X, U+0169
               {"FaceWest", 453, 196, 27, 32, 16.5f},         // B, U+0168
               {"FaceNorth", 418, 196, 33, 32, 17.5f},        // Y, U+0170
               {"dpad", 249, 200, 29, 29, 14.5f}}},           // the D-pad, U+0175
             5u,
             {{{'A', 64, 62, 19, 28}, {'B', 2, 2, 16, 28}, {'L', 179, 2, 13, 28}, {'R', 291, 2, 17, 28},
               {'T', 324, 2, 16, 28}, {'X', 403, 2, 17, 28}, {'Y', 422, 2, 18, 28}, {'Z', 442, 2, 15, 28}}},
             8u,
             0.66f},
        };

        // The binding layers the game can be in (options::activeInputLayers).
        constexpr Context kContexts[] = {
            {"gameplay", {}},
            {"menus", {"Menus"}},
            {"title", {"Menus", "Title"}},        // the logos, the attract demo, "Press the START button"
            {"upgrade page", {"Menus", "Upgrade"}}, // Goddard's upgrade page
        };

        // Two texts on screen name a button in words (the others in ENG.TRB are never
        // shown, and every prompt shows a symbol): the title's "Press the START button" (the title state copies it when
        // its start screen is built and lays the box and its two rivets out for that text: it follows the symbols in use
        // at that moment) and the upgrade page's "Press the START button when ready" (its line reads the string table
        // every frame, left-aligned). Each "Press [key]" is shorter than the game's.
        constexpr Words kWords[] = {
            {0x406u, 2u, u"Press the START button", u"Press \x0167"},
            {0x402u, 3u, u"Press the START button when ready", u"Press \x0167 when ready"},
        };
    }

    void installButtonPrompts(PS2Runtime &runtime)
    {
        GamePrompts d;
        d.fonts = kFonts;
        // The GUI's font registry (FUN_003c7420 looks fonts up by name in it: 16 entries of 20 bytes at 0x4C50F8, +0 the
        // name, +4 the font, +0xC non-zero while in use; FUN_003c7498 a free entry, FUN_003c75f0 the unload).
        d.registry = {0x4C50F8u, 16u, 20u, 0xCu};
        d.contexts = kContexts;
        d.words = kWords;
        // The interact bubble over Ability Pods and the heroes (prop\Interaction_PS2.tga): not a font glyph, the game draws
        // its own 64x64 texture of a □ on a disc wherever something can be interacted with (the only
        // such texture: prop\Interaction_gc.tga beside it is the GameCube's). The keyboard's key in the bubble's own colours
        // (its near-black ring, its mauve fill, the □'s pink for the label), in the box its disc fills (measured on the
        // dumped atlas); its ring's centre from the dump. Its button: Square, as gameplay binds it.
        d.bubble.texture = "e441bac66ef976fe-00001980"; // PSMCT32 64x64, the texture dumps' name
        d.bubble.size = 64;
        d.bubble.box = {1, 2, 62, 61};
        const float edge[3] = {18.0f / 255.0f, 18.0f / 255.0f, 18.0f / 255.0f};
        const float fill[3] = {123.0f / 255.0f, 94.0f / 255.0f, 118.0f / 255.0f};
        const float shade[3] = {79.0f / 255.0f, 60.0f / 255.0f, 75.0f / 255.0f};
        const float label[3] = {243.0f / 255.0f, 150.0f / 255.0f, 201.0f / 255.0f};
        for (int i = 0; i < 3; ++i)
        {
            d.bubble.edge[i] = edge[i];
            d.bubble.fill[i] = fill[i];
            d.bubble.shade[i] = shade[i];
            d.bubble.label[i] = label[i];
        }
        d.bubble.centreX = 32.0f;
        d.bubble.centreY = 32.5f;
        d.bubble.button = kSquare;
        d.activeInputLayers = &activeInputLayers;
        d.localeString = &game::localeString;
        prompts::install(runtime, d);
    }
}
