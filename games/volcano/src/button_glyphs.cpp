// Nicktoons: Battle for Volcano Island's description for the button symbols (src/button_glyphs.h;
//).
#include "button_glyphs.h"

#include "game_options.h"
#include "game_state.h"
#include "guest_ram.h"
#include "ps2_runtime.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace reunite::volcano
{
    namespace
    {
        using namespace reunite::prompts;

        // The floating prompt over what can be picked up, used or talked to ( "Button
        // symbols"): the game draws it with △'s glyph, the symbol alone in Rekord_16, so its key would be the plain one of
        // every text. It gets a cell of its own, the unused GameCube B (no string uses U+0168), which shows what △ shows
        // in every style but draws the keyboard's key in △'s colours, as Unite's interact bubble draws its key in the
        // bubble's: a dark outline, a muted green fill and a light green label (the game's △ is (51, 171, 98) on the
        // dumped atlas; the label is it 40% of the way to white, the fill and its rim its hue, a little more saturated than
        // Unite's mauve, at the lightness of that bubble's).
        constexpr uint16_t kWorldPrompt = 0x168u;
        constexpr KeyColours kWorldPromptColours = {{18.0f / 255.0f, 18.0f / 255.0f, 18.0f / 255.0f},
                                                    {83.0f / 255.0f, 118.0f / 255.0f, 96.0f / 255.0f},
                                                    {53.0f / 255.0f, 76.0f / 255.0f, 61.0f / 255.0f},
                                                    {133.0f / 255.0f, 205.0f / 255.0f, 161.0f / 255.0f}};

        // The fonts (DATA/GUI/FONTS.TRB, the atlases in DATA/MATLIBS/GUI_FONTS.TTL). Cells and y offsets from the loaded
        // fonts' glyph records (a RAM dump); boxes and the GameCube arts' centres from the dumped atlases (texels of
        // alpha above 64 of 128, the measure that gives Unite's table from Unite's atlas).
        constexpr Font kFonts[] = {
            // Fonts\Rekord-Black_16.tga, 512x512 (not Unite's: SELECT, L1, an analog stick, a "Save" badge and a picture
            // were added): the eight symbols, Select (U+017C, the rewards prompt), the spare cell U+0167 for the Start key
            // (the title's words are in this font), the floating prompt's own cell U+0168 (its record as the loaded font
            // has it). Free: rows 321-511 and columns 360-511 of rows 236-318 (the empty texels have alpha 1 of 128,
            // invisible).
            {"Rekord_16",
             "4675c97a0fd09815-925641798a2e2fa1-00002653",
             {{{kCross, 355, 157, 29, 30, {1, 2, 27, 27}, 4},
               {kCircle, 390, 157, 29, 30, {1, 2, 27, 27}, 4},
               {kSquare, 423, 157, 29, 30, {1, 2, 27, 27}, 4},
               {kTriangle, 457, 157, 29, 30, {1, 2, 27, 27}, 4},
               {kDpad, 88, 191, 29, 25, {1, 0, 28, 24}, 4},
               {kR2, 202, 194, 29, 24, {1, 0, 26, 24}, 3},
               {kL2, 234, 194, 27, 24, {1, 0, 26, 24}, 3},
               {kR1, 402, 195, 38, 20, {0, 0, 38, 20}, 0},
               {kSelect, 269, 228, 48, 31, {2, 2, 45, 29}, 2},
               {kStart, 150, 191, 27, 25, {}, 3, kCross},
               {kWorldPrompt, 451, 199, 25, 25, {}, 3, kTriangle, kTriangle, &kWorldPromptColours}}},
             11u,
             {{{0, 321, 512, 191}, {360, 236, 152, 83}}},
             2u,
             {{{"FaceSouth", 150, 191, 27, 25, 13.0f},        // A, U+0167
               {"FaceEast", 480, 195, 24, 37, 18.5f},         // X, U+0169
               {"FaceWest", 451, 199, 25, 25, 12.5f},         // B, U+0168
               {"FaceNorth", 352, 194, 41, 28, 14.0f},        // Y, U+0170
               {"+LeftTrigger", 266, 194, 39, 26, 14.0f},     // L, U+0173
               {"+RightTrigger", 309, 194, 38, 27, 14.0f},    // R, U+0174
               {"RightShoulder", 1, 218, 49, 17, 8.5f},       // Z, U+0176
               {"dpad", 119, 190, 28, 26, 13.0f}}},           // the D-pad, U+0175
             8u,
             {{{'A', 452, 33, 16, 29}, {'B', 2, 2, 14, 29}, {'L', 154, 2, 13, 29}, {'R', 260, 2, 16, 29},
               {'T', 295, 2, 14, 29}, {'X', 368, 2, 17, 29}, {'Y', 387, 2, 15, 29}, {'Z', 404, 2, 14, 29}}},
             8u,
             0.78f},
            // Fonts\CCThatsAllFolks_17.tga, 512x256: Nicktoons Unite!'s atlas texel for texel (the same PCSX2 name) and the
            // same glyph records: the face buttons and the D-pad. Free: columns 0-248 of rows 181-255.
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

        // The binding layers the game can be in (activeInputLayers).
        constexpr Context kContexts[] = {
            {"gameplay", {}},
            {"menus", {"Menus"}},
            {"title", {"Menus", "Title"}}, // the boot sequence, the title ("Press START button")
            {"pages", {"Menus", "Pages"}}, // the rewards' pages (L2 and R2 turn them)
        };

        // The texts that name a button in words: the title's "Press START
        // button" (string 0x21B, fetched by the title's set-up 0x15AD68). "Press the START button to join" (0x1CA) speaks to
        // a second player, whose controller it names: left as it is. The cheat code entry's "Choose Number" names the left
        // stick (its action 0x2C is the element 0x10019, whose name is string 0x1C5, "left analog stick"); the D-pad
        // moves the keypad too, so while the keyboard draws the D-pad as its arrow keys the prompt shows them. A
        // controller has a left stick: its words stay.
        constexpr Words kWords[] = {
            {0x21Bu, 2u, u"Press START button", u"Press \x0167"},
            {0x1C5u, 1u, u"left analog stick", u"\x0171", kDpad},
        };

        // WorldPrompt_Acquire(manager, kind) 0x183920 hands out a floating prompt (a pooled widget; the six kinds of
        // object that show one call it when they start to) and builds its symbol: PromptSymbol_Build(1.0, prompt + 0xC,
        // the action, 2) 0x171EB8 copies the action's element name (△, U+0165: the action is 0xF) to the widget's +0x1C8,
        // then takes that text's width (0x29E3F0(scale in f12, font, text), returning to 0x171F88) for the label's
        // layout; the label keeps a pointer to the text. Nothing else builds these widgets (the pool's constructor
        // 0x183408 makes them through 0x171DE0 without a text), so the text is pointed at the prompt's own cell there,
        // before its first use: the width, the layout and every frame drawn see the prompt's cell. (A wrapper that runs
        // before the game's function: a call is a point where the EE thread may be switched away, and it resumes in the
        // game's own code, past anything a wrapper would do after the call.)
        constexpr uint32_t kTextWidth = 0x29E3F0u;
        constexpr uint32_t kPromptBuildTextWidthReturn = 0x171F88u;
        PS2Runtime::RecompiledFunction g_textWidth = nullptr;

        void textWidth(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (getRegU32(ctx, 31) == kPromptBuildTextWidthReturn)
            {
                const uint32_t text = getRegU32(ctx, 5);
                if (guest::inRamRange(text, 4u) && guest::readHalf(rdram, text) == kTriangle && guest::readHalf(rdram, text + 2u) == 0u)
                    guest::writeHalf(rdram, text, kWorldPrompt);
                else
                {
                    static bool logged = false; // EE thread only
                    if (!logged)
                        std::fprintf(stderr, "[prompts] a floating prompt's text is not the triangle (U+%04X): left alone\n",
                                     guest::inRamRange(text, 2u) ? static_cast<unsigned>(guest::readHalf(rdram, text)) : 0u);
                    logged = true;
                }
            }
            ctx->pc = kTextWidth;
            g_textWidth(rdram, ctx, runtime);
        }

        // The prompt bars ("✕ Confirm △ Cancel"): PromptBar_Show(bar, set) 0x172490 builds up to five prompts embedded in
        // the bar at +0x54, 0x3BC bytes apart, each a symbol and its label side by side (Prompt_Build 0x172168, laid out by
        // 0x1722D8 from the two texts' widths: the symbol on the left, the label on the right), puts them side by side and
        // sizes the bar; +0x1300 the set shown (one of the 12 at 0x3095B0, 0xD none), +0x1308 how many prompts; the bar's
        // GUI class 0x309460 (its destructor 0x172400). The game shows a set again on the same bar to change it (the cheat
        // entry, 0x169090...), measuring the symbols as they are then. A style whose symbols have other sizes (the
        // GameCube's own art: its Y is 41 texels wide against △'s 29) left the bars already on screen laid out for the old
        // one, the symbol running into its label; and a prompt keeps the text it copied (+0x33C: a button named in words,
        // kWords, stays as it was). After either change (prompts::layoutGeneration) each bar in the GUI tree shows its set
        // again, once, before the states' update (StateMgr_Update 0x14FB70, its only caller App_FrameUpdate; the states
        // are where the game shows its bars).
        constexpr uint32_t kStateMgrUpdate = 0x14FB70u;
        constexpr uint32_t kPromptBarShow = 0x172490u;
        constexpr uint32_t kPromptBarClass = 0x309460u;
        constexpr uint32_t kPromptBarSet = 0x1300u;
        constexpr uint32_t kPromptBarCount = 0x1308u;
        constexpr uint32_t kPromptBarSets = 12u;
        constexpr uint32_t kPromptBarBytes = 0x130Cu;
        constexpr uint32_t kMaxDepth = 16u;
        constexpr uint32_t kMaxWidgets = 4096u;
        PS2Runtime::RecompiledFunction g_stateMgrUpdate = nullptr;
        uint32_t g_laidOutGeneration = 0u;     // EE thread: the layout generation every bar was shown again for
        std::vector<uint32_t> g_barsShownAgain; // EE thread: the bars shown again for the generation being caught up

        // Every prompt bar in the GUI tree under `widget` that shows a set (drawn or not: a hidden page's bar shows again
        // without being laid out again).
        void findBars(const uint8_t *rdram, uint32_t widget, uint32_t depth, uint32_t &budget, std::vector<uint32_t> &bars)
        {
            if (depth >= kMaxDepth)
                return;
            const gui::WidgetLayout &w = kWidgetLayout;
            const uint32_t end = widget + w.children;
            for (uint32_t child = guest::readWord(rdram, widget + w.firstChild); child != 0u && child != end && budget != 0u;
                 child = guest::readWord(rdram, child + w.nextSibling))
            {
                --budget;
                if (!guest::inRamRange(child, w.size))
                    return;
                if (guest::readWord(rdram, child + w.vtable) == kPromptBarClass && guest::inRamRange(child, kPromptBarBytes) &&
                    guest::readWord(rdram, child + kPromptBarSet) < kPromptBarSets && guest::readWord(rdram, child + kPromptBarCount) != 0u)
                    bars.push_back(child);
                findBars(rdram, child, depth + 1u, budget, bars);
            }
        }

        // StateMgr_Update(dt in f12, the state manager in a0).
        void stateMgrUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t generation = prompts::layoutGeneration();
            if (generation != g_laidOutGeneration)
            {
                std::vector<uint32_t> bars;
                uint32_t budget = kMaxWidgets;
                if (const uint32_t root = guiRoot(rdram))
                    findBars(rdram, root, 0u, budget, bars);
                const __m128i a0 = ctx->r[4];
                const float f12 = ctx->f[12];
                for (const uint32_t bar : bars)
                {
                    if (std::find(g_barsShownAgain.begin(), g_barsShownAgain.end(), bar) != g_barsShownAgain.end())
                        continue;
                    // Counted before the call: the dispatch is a point where the EE thread may be switched away, before
                    // or inside PromptBar_Show; it then resumes there and returns to this function's caller (this
                    // frame's state update is left out), and the next frame goes on with the bars not shown again yet.
                    g_barsShownAgain.push_back(bar);
                    ctx->r[4] = _mm_set_epi64x(0, static_cast<int64_t>(bar));
                    ctx->r[5] = _mm_set_epi64x(0, static_cast<int64_t>(guest::readWord(rdram, bar + kPromptBarSet)));
                    if (!runtime->dispatchGuestBranch(rdram, ctx, kPromptBarShow, kStateMgrUpdate, getRegU32(ctx, 31),
                                                      PS2Runtime::GuestBranchKind::DirectCall, "prompt bars"))
                        return;
                }
                ctx->r[4] = a0;
                ctx->f[12] = f12;
                g_laidOutGeneration = generation;
                std::fprintf(stderr, "[prompts] the symbols' sizes or words changed: %zu prompt bar(s) laid out again\n", g_barsShownAgain.size());
                g_barsShownAgain.clear();
            }
            ctx->pc = kStateMgrUpdate;
            g_stateMgrUpdate(rdram, ctx, runtime);
        }
    }

    void installButtonPrompts(PS2Runtime &runtime)
    {
        GamePrompts d;
        d.fonts = kFonts;
        // The GUI's font registry (Gui_LookupFonts 0x16F5C0, FontRegistry_Find 0x29F008): 16 entries of 16 bytes at
        // 0x3595E8, +0 the name, +4 the font, +8 its owner, +0xC a reference count (non-zero while in use).
        d.registry = {0x3595E8u, 16u, 16u, 0xCu};
        d.contexts = kContexts;
        d.words = kWords;
        // No interact bubble: the △ over what can be picked up or talked to is a Rekord_16 glyph (PromptSymbol_Build
        // 0x171EB8), so it follows the glyph records; its own cell gives it △'s colours on the keyboard.
        d.activeInputLayers = &activeInputLayers;
        d.localeString = &localeString;
        prompts::install(runtime, d);
        g_textWidth = runtime.lookupFunction(kTextWidth);
        if (g_textWidth)
            runtime.replaceFunction(kTextWidth, &textWidth);
        else
            std::fprintf(stderr, "[prompts] the text width function is not in the recompiled code: the floating prompt keeps the plain key\n");
        g_stateMgrUpdate = runtime.lookupFunction(kStateMgrUpdate);
        if (!g_stateMgrUpdate || !runtime.lookupFunction(kPromptBarShow) || !runtime.replaceFunction(kStateMgrUpdate, &stateMgrUpdate))
            std::fprintf(stderr, "[prompts] the state update or the prompt bar is not in the recompiled code: bars keep their layout "
                                 "after a style with other symbol sizes\n");
    }
}
