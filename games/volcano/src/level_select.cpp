// The game's developer level select, offered on the main menu (REUNITE_LEVEL_SELECT=1, config.ini [Gameplay]
// LevelSelect). The retail game
// still has it: a "Level Select" page (Act 1, Act 2, Act 3, Bonus 1, Bonus 2), each act a list of its levels, loaded
// through the game's normal level loader, but nothing in the retail menus opens it. With the setting on, the main menu
// gets a sixth entry, "Level Select" (the developer menu's own text), which opens that page as the developer menu's
// "Level Select" entry does; Back on the page returns to the main menu (in the game it returns to the developer menu,
// whose "Test Level Select" lists test levels that are not on the disc).
#include "game_options.h"

#include "guest_ram.h"
#include "ps2_runtime.h"

#include <cstdio>
#include <cstdlib>

namespace reunite::volcano
{
    namespace
    {
        // The main menu (AMainMenuState, vtable 0x305948): its build (0x158EC8) adds New Game, Load Game, Options,
        // Extras and Credits to its menu list (MenuList_AddTextItem 0x1749E0(list, text, style, highlight style)), then
        // calls 0x1755D8(list, style, ..., ...) from 0x159010 (it returns to 0x159018) before the list's layout
        // (0x174DD8). Its select (0x1590A8, vtable +0x24) opens the menu of the chosen entry (the state's +0x159C).
        constexpr uint32_t kAddTextItem = 0x1749E0u;
        constexpr uint32_t kListStyles = 0x1755D8u;
        constexpr uint32_t kMainMenuListStylesReturn = 0x159018u;
        constexpr uint32_t kMainMenuSelect = 0x1590A8u;
        constexpr uint32_t kMenuChoice = 0x159Cu;
        constexpr uint32_t kLevelSelectEntry = 5u; // after Credits
        // The style arguments: a1 of 0x1755D8 is the GUI style block + 0x374 (*(*(gp-0x6414) + 0x58) + 0x374), the
        // text items' highlight style is the same block + 0x10C.
        constexpr uint32_t kTextStyle = 0x374u;
        constexpr uint32_t kHighlightStyle = 0x10Cu;
        // The developer menu (0x33, DevMenu33_Construct 0x14D598): its entries' texts (UTF-16 "Level Select" at
        // 0x3043B8) and its select (DevMenu33_OnSelect 0x14D6C0), which for its entry 0 opens the level select page
        // (AArtistMenuState, menu id 0x1C) and closes the menu it was called for.
        constexpr uint32_t kLevelSelectText = 0x3043B8u;
        constexpr uint32_t kDevMenuSelect = 0x14D6C0u;
        // The menu tree (Menu_OpenParentOf 0x159BF0(id): creates the menu above `id`; Menu_Back calls it with the
        // menu's own id): 0x1C's parent is the developer menu 0x33, the main menu's (0) the main menu.
        constexpr uint32_t kOpenParentOf = 0x159BF0u;
        constexpr uint32_t kLevelSelectMenuId = 0x1Cu;
        constexpr uint32_t kMainMenuId = 0u;

        PS2Runtime::RecompiledFunction g_listStyles = nullptr;
        PS2Runtime::RecompiledFunction g_mainMenuSelect = nullptr;
        PS2Runtime::RecompiledFunction g_devMenuSelect = nullptr;
        PS2Runtime::RecompiledFunction g_openParentOf = nullptr;

        void setArgument(R5900Context *ctx, int reg, uint32_t value)
        {
            ctx->r[reg] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(value))); // sign-extended, as lw/addiu leave it
        }

        // 0x1755D8 from the main menu's build: the sixth entry first, as the build adds the others.
        void listStyles(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t returnAddress = getRegU32(ctx, 31);
            if (returnAddress == kMainMenuListStylesReturn)
            {
                const __m128i a0 = ctx->r[4], a1 = ctx->r[5], a2 = ctx->r[6], a3 = ctx->r[7];
                const uint32_t styleBlock = getRegU32(ctx, 5) - kTextStyle;
                setArgument(ctx, 5, kLevelSelectText);
                setArgument(ctx, 6, styleBlock + kTextStyle);
                setArgument(ctx, 7, styleBlock + kHighlightStyle);
                // A call as a generated call site makes it; false when the EE thread was switched away inside it (the
                // thread resumes inside the callee, which then returns to the build).
                if (!runtime->dispatchGuestBranch(rdram, ctx, kAddTextItem, kListStyles, returnAddress,
                                                  PS2Runtime::GuestBranchKind::DirectCall, "level select"))
                    return;
                ctx->r[4] = a0;
                ctx->r[5] = a1;
                ctx->r[6] = a2;
                ctx->r[7] = a3;
            }
            ctx->pc = kListStyles;
            g_listStyles(rdram, ctx, runtime);
        }

        // The main menu's select: the sixth entry is the developer menu's first.
        void mainMenuSelect(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t menu = getRegU32(ctx, 4);
            if (guest::readWord(rdram, menu + kMenuChoice) == kLevelSelectEntry)
            {
                guest::writeWord(rdram, menu + kMenuChoice, 0u);
                ctx->pc = kDevMenuSelect;
                g_devMenuSelect(rdram, ctx, runtime);
                return;
            }
            ctx->pc = kMainMenuSelect;
            g_mainMenuSelect(rdram, ctx, runtime);
        }

        // Back on the level select page: the main menu.
        void openParentOf(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (getRegU32(ctx, 4) == kLevelSelectMenuId)
                setArgument(ctx, 4, kMainMenuId);
            ctx->pc = kOpenParentOf;
            g_openParentOf(rdram, ctx, runtime);
        }

    }

    void installLevelSelect(PS2Runtime &runtime)
    {
        const char *setting = std::getenv("REUNITE_LEVEL_SELECT");
        if (!setting || (*setting != '1' && *setting != '2')) // 2: the developers' other leavings too (extras.h)
            return;
        g_listStyles = runtime.lookupFunction(kListStyles);
        g_mainMenuSelect = runtime.lookupFunction(kMainMenuSelect);
        g_devMenuSelect = runtime.lookupFunction(kDevMenuSelect);
        g_openParentOf = runtime.lookupFunction(kOpenParentOf);
        if (!g_listStyles || !g_mainMenuSelect || !g_devMenuSelect || !g_openParentOf || !runtime.hasFunction(kAddTextItem))
        {
            std::fprintf(stderr, "[level select] the menus' functions are not in the recompiled code: off\n");
            return;
        }
        runtime.replaceFunction(kListStyles, &listStyles);
        runtime.replaceFunction(kMainMenuSelect, &mainMenuSelect);
        runtime.replaceFunction(kOpenParentOf, &openParentOf);
        std::fprintf(stderr, "[level select] on: the main menu has Level Select\n");
    }
}
