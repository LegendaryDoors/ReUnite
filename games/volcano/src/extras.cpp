// Two screens of the developers' that nothing in the retail game opens, as two more rows of its own Extras menu, under
// Trailers and Cheats:
//   Sound Player   ASoundDebugState: every sound bank, loaded or not, and a player of the game's 1172 sounds by name. Its
//                  last rows, the player among them, lie below the edge of the screen: the list is moved up under the row
//                  that is lit (ours)
//   Test Screen    ATestState: a green square and the game's working title, "Nicktoons06". Nothing in it leads back: Back or
//                  OK does here, and its two widgets, which it leaves behind, are taken away (ours)
// Everything they show is the game's own code. The sound player closes on Start; Back does it here too.
#include "extras.h"

#include "game_state.h"
#include "guest_chain.h"
#include "guest_ram.h"
#include "ps2_runtime.h"
#include "runtime/ps2_port_memory.h"
#include "runtime/ps2_port_message.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace reunite::volcano
{
    namespace
    {
        using guest::Chain;
        using guest::inRamRange;
        using guest::readWord;
        using guest::setArgument;
        using guest::writeFloat;
        using guest::writeHalf;
        using guest::writeWord;

        // The Extras menu (AExtrasMenuState): its build (0x1564F8) adds Trailers and Cheats, then calls 0x1755D8(list, style,
        // ..., ...) before the layout, as the main menu's does (level_select.cpp). A choice closes the menu, and its closing
        // (0x1565F0, called as it leaves the stack of states) opens the page of the row at +0x159C or, for any other number,
        // the menu above.
        constexpr uint32_t kExtrasBuild = 0x1564F8u, kExtrasBuildEnd = 0x1565F0u;
        constexpr uint32_t kExtrasClose = 0x1565F0u;
        constexpr uint32_t kListStyles = 0x1755D8u;
        constexpr uint32_t kAddTextItem = 0x1749E0u; // (list, text, style, highlight style)
        constexpr uint32_t kTextStyle = 0x374u;      // in the GUI's style block
        constexpr uint32_t kHighlightStyle = 0x10Cu;
        constexpr uint32_t kMenuChoice = 0x159Cu;
        constexpr uint32_t kOwnRows = 2u;

        struct Row
        {
            std::u16string_view text;
            uint32_t make; // the function that makes its state
            const char *help;
        };
        constexpr Row kRows[] = {
            {u"Sound Player", 0x117B60u,
             "The developers' sound player.  Press Up once to get to it, past the banks\n"
             "SoundId: Left, Right choose a sound (held: faster)\n"
             "Test Status: Enter or Cross plays it and stops it\n"
             "No sound? Load its bank: Enter or Cross on the bank's row\n"
             "Escape or Triangle: back"},
            {u"Test Screen", 0x14E3F8u,
             "A test screen of the developers', with the game's working title.  Escape or Triangle: back"}};
        constexpr uint32_t kRowCount = static_cast<uint32_t>(std::size(kRows));

        constexpr uint32_t kPushState = 0x14FD10u; // (the state manager, a state)
        // Menu_OpenParentOf(id): the menu above `id`; above Trailers, 0x12, is Extras. The two screens' own closings open
        // nothing, and with nothing left on the stack the game ends.
        constexpr uint32_t kOpenParentOf = 0x159BF0u;
        constexpr uint32_t kTrailersMenu = 0x12u;

        // ASoundDebugState (vtable 0x300640): update 0x117C90, 1 when it is done. Its list (+0x2C) updates in 0x1173A0(time,
        // list): 53 rows of 0x16C bytes from +0x54, a row's place down the screen at its +0x24, the row lit (1 to 52) +0x4BB0.
        constexpr uint32_t kSoundUpdate = 0x117C90u;
        constexpr uint32_t kSoundClose = 0x117D50u;
        constexpr uint32_t kSoundListUpdate = 0x1173A0u;
        constexpr uint32_t kSoundRows = 53u;
        constexpr uint32_t kSoundFirstRow = 0x54u;
        constexpr uint32_t kSoundRowBytes = 0x16Cu;
        constexpr uint32_t kRowPlace = 0x24u;
        constexpr uint32_t kSoundLit = 0x4BB0u;
        constexpr float kRowHeight = 10.0f;
        constexpr float kLowestRow = 400.0f; // of the screen's 448

        // ATestState (vtable 0x304630): create 0x14E4E0, which adds its two widgets to the GUI (0x29D4B0(parent, child)),
        // update 0x14E4C0, closing 0x14E5D0.
        constexpr uint32_t kTestCreate = 0x14E4E0u, kTestCreateEnd = 0x14E5D0u;
        constexpr uint32_t kTestUpdate = 0x14E4C0u;
        constexpr uint32_t kTestClose = 0x14E5D0u;
        constexpr uint32_t kAddChild = 0x29D4B0u;
        constexpr uint32_t kWidgetParent = 0x0Cu;

        // Input_IsActionPressed(the input manager, action): in the menus' context 0 is Back (Triangle), 1 is OK (Cross).
        constexpr uint32_t kIsActionPressed = 0x109150u;
        constexpr uint32_t kInputManagerPointer = 0x326BBCu;
        constexpr uint32_t kBack = 0u;
        constexpr uint32_t kOk = 1u;

        constexpr uint32_t kTexts = ps2x::port_memory::kBase + kPortExtras;
        constexpr uint32_t kTextBytes = 0x40u;
        constexpr uint32_t kTestWidgets = kTexts + kTextBytes * kRowCount; // how many, then each
        constexpr uint32_t kMostWidgets = 2u;

        PS2Runtime::RecompiledFunction g_listStyles = nullptr;
        PS2Runtime::RecompiledFunction g_extrasClose = nullptr;
        PS2Runtime::RecompiledFunction g_soundUpdate = nullptr;
        PS2Runtime::RecompiledFunction g_soundListUpdate = nullptr;
        PS2Runtime::RecompiledFunction g_testUpdate = nullptr;
        PS2Runtime::RecompiledFunction g_soundClose = nullptr;
        PS2Runtime::RecompiledFunction g_testClose = nullptr;
        PS2Runtime::RecompiledFunction g_addChild = nullptr;
        Chain g_rows{kListStyles};
        Chain g_open{kExtrasClose};
        Chain g_sound{kSoundUpdate};
        Chain g_test{kTestUpdate};
        Chain g_soundBack{kSoundClose};
        Chain g_testBack{kTestClose};
        bool g_released = false; // the press that opened the screen has been let go

        void listStyles(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t from = getRegU32(ctx, 31);
            if (from >= kExtrasBuild && from < kExtrasBuildEnd)
                g_rows.begin(ctx);
            else if (!g_rows.resumed(ctx))
            {
                ctx->pc = kListStyles;
                g_listStyles(rdram, ctx, runtime);
                return;
            }
            if (g_rows.step < kRowCount)
            {
                const uint32_t row = g_rows.step;
                const uint32_t text = kTexts + kTextBytes * row;
                const std::u16string_view words = kRows[row].text;
                for (uint32_t i = 0u; i <= words.size(); ++i)
                    writeHalf(rdram, text + 2u * i, i < words.size() ? words[i] : 0u);
                const uint32_t styles = g_rows.given(1) - kTextStyle;
                setArgument(ctx, 4, g_rows.given(0));
                setArgument(ctx, 5, text);
                setArgument(ctx, 6, styles + kTextStyle);
                setArgument(ctx, 7, styles + kHighlightStyle);
                g_rows.call(ctx, kAddTextItem);
                return;
            }
            g_rows.end(ctx);
            ctx->pc = kListStyles;
            g_listStyles(rdram, ctx, runtime);
        }

        // The menu closes for one of the two: its state is made and pushed, as the menu does for its own pages.
        void extrasClose(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const bool resumed = g_open.resumed(ctx);
            const uint32_t menu = resumed ? g_open.given(0) : getRegU32(ctx, 4);
            const uint32_t row = inRamRange(menu, kMenuChoice + 4u) ? readWord(rdram, menu + kMenuChoice) - kOwnRows : ~0u;
            if (!resumed && row >= kRowCount)
            {
                ctx->pc = kExtrasClose;
                g_extrasClose(rdram, ctx, runtime);
                return;
            }
            if (!resumed)
            {
                g_open.begin(ctx);
                writeWord(rdram, kTestWidgets, 0u);
                g_open.call(ctx, kRows[row].make);
                return;
            }
            if (g_open.step == 1u)
            {
                g_released = false;
                setArgument(ctx, 5, getRegU32(ctx, 2));
                setArgument(ctx, 4, readWord(rdram, kStateManagerPointer));
                g_open.call(ctx, kPushState);
                return;
            }
            g_open.end(ctx);
            if (row < kRowCount)
            {
                ps2x::message::show(kRows[row].help, 20.0f);
                std::fprintf(stderr, "[extras] row %u opened\n", row);
            }
            ctx->pc = getRegU32(ctx, 31);
        }

        // One of the two screens' updates: done when Back (or, where `ok`, OK) is pressed, else its own. True: `ctx` is set.
        bool leave(uint8_t *rdram, R5900Context *ctx, Chain &chain, bool ok)
        {
            if (!chain.resumed(ctx))
                chain.begin(ctx);
            else
            {
                const bool pressed = getRegU32(ctx, 2) != 0u;
                if (pressed && g_released && (chain.step == 1u || ok))
                {
                    chain.end(ctx);
                    guest::returnWord(ctx, 1u);
                    return true;
                }
                if (pressed)
                    chain.step = 3u; // still down from before
            }
            if (chain.step < 2u)
            {
                setArgument(ctx, 4, readWord(rdram, kInputManagerPointer));
                setArgument(ctx, 5, chain.step == 0u ? kBack : kOk);
                chain.call(ctx, kIsActionPressed);
                return true;
            }
            if (chain.step == 2u)
                g_released = true;
            chain.end(ctx);
            return false;
        }

        void soundUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (leave(rdram, ctx, g_sound, false))
                return;
            ctx->pc = kSoundUpdate;
            g_soundUpdate(rdram, ctx, runtime);
        }

        void soundListUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (const uint32_t list = getRegU32(ctx, 4); inRamRange(list, kSoundLit + 4u))
            {
                const float lit = kRowHeight * static_cast<float>(readWord(rdram, list + kSoundLit) + 1u);
                const float up = std::max(0.0f, lit - kLowestRow);
                for (uint32_t i = 0u; i < kSoundRows; ++i)
                    writeFloat(rdram, list + kSoundFirstRow + kSoundRowBytes * i + kRowPlace, kRowHeight * static_cast<float>(i + 1u) - up);
            }
            ctx->pc = kSoundListUpdate;
            g_soundListUpdate(rdram, ctx, runtime);
        }

        void addChild(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (const uint32_t from = getRegU32(ctx, 31); from >= kTestCreate && from < kTestCreateEnd)
                if (const uint32_t count = readWord(rdram, kTestWidgets); count < kMostWidgets)
                {
                    writeWord(rdram, kTestWidgets + 4u + 4u * count, getRegU32(ctx, 5));
                    writeWord(rdram, kTestWidgets, count + 1u);
                }
            ctx->pc = kAddChild;
            g_addChild(rdram, ctx, runtime);
        }

        void testUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (leave(rdram, ctx, g_test, true))
                return;
            ctx->pc = kTestUpdate;
            g_testUpdate(rdram, ctx, runtime);
        }

        // One of the two closes: back to Extras, then its own closing.
        void backToExtras(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, Chain &chain, PS2Runtime::RecompiledFunction original)
        {
            if (!chain.resumed(ctx))
            {
                chain.begin(ctx);
                setArgument(ctx, 4, kTrailersMenu);
                chain.call(ctx, kOpenParentOf);
                return;
            }
            chain.end(ctx);
            ps2x::message::show({});
            ctx->pc = chain.self;
            original(rdram, ctx, runtime);
        }

        void soundClose(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            backToExtras(rdram, ctx, runtime, g_soundBack, g_soundClose);
        }

        void testClose(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            // Its widgets out of the GUI's ring (+0 the one before, +4 the one after; 0x29D370).
            for (uint32_t i = 0u; i < std::min(readWord(rdram, kTestWidgets), kMostWidgets); ++i)
            {
                const uint32_t widget = readWord(rdram, kTestWidgets + 4u + 4u * i);
                if (!inRamRange(widget, 0x10u))
                    continue;
                const uint32_t before = readWord(rdram, widget), after = readWord(rdram, widget + 4u);
                if (!inRamRange(before, 8u) || !inRamRange(after, 8u))
                    continue;
                writeWord(rdram, before + 4u, after);
                writeWord(rdram, after, before);
                writeWord(rdram, widget, widget);
                writeWord(rdram, widget + 4u, widget);
                writeWord(rdram, widget + kWidgetParent, 0u);
            }
            writeWord(rdram, kTestWidgets, 0u);
            backToExtras(rdram, ctx, runtime, g_testBack, g_testClose);
        }
    }

    bool extrasOn()
    {
        static const bool on = []
        {
            const char *setting = std::getenv("REUNITE_LEVEL_SELECT");
            return setting && *setting == '2';
        }();
        return on;
    }

    void installExtras(PS2Runtime &runtime)
    {
        if (!extrasOn())
            return;
        struct Hook
        {
            uint32_t address;
            PS2Runtime::RecompiledFunction *original;
            PS2Runtime::RecompiledFunction hook;
        };
        const Hook hooks[] = {{kListStyles, &g_listStyles, &listStyles},          {kExtrasClose, &g_extrasClose, &extrasClose},
                              {kSoundUpdate, &g_soundUpdate, &soundUpdate},       {kSoundListUpdate, &g_soundListUpdate, &soundListUpdate},
                              {kTestUpdate, &g_testUpdate, &testUpdate},          {kAddChild, &g_addChild, &addChild},
                              {kSoundClose, &g_soundClose, &soundClose},          {kTestClose, &g_testClose, &testClose}};
        for (const Hook &hook : hooks)
            if (*hook.original = runtime.lookupFunction(hook.address); !*hook.original)
            {
                std::fprintf(stderr, "[extras] 0x%X is not in the recompiled code: off\n", hook.address);
                return;
            }
        for (const uint32_t called : {kAddTextItem, kPushState, kOpenParentOf, kIsActionPressed, kRows[0].make, kRows[1].make})
            if (!runtime.hasFunction(called))
            {
                std::fprintf(stderr, "[extras] 0x%X is not in the recompiled code: off\n", called);
                return;
            }
        for (const Hook &hook : hooks)
            runtime.replaceFunction(hook.address, hook.hook);
        std::fprintf(stderr, "[extras] on: the Extras menu has the Sound Player and the Test Screen\n");
    }
}
