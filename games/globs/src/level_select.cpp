// The game's developer level select, offered on the main menu (REUNITE_LEVEL_SELECT=1, config.ini [Gameplay]
// LevelSelect). The retail game still has all of it: the main
// menu's start page (AStartMenu, FG_START_MENU.TRB) keeps a LevelSelectButton in its scene, in the list's navigation
// between CREDITS and NEW GAME (placed off the page), and its set-up even stores it and names it; then it hides it and
// closes the list round it, and its press handler knows only the four retail buttons. The page it led to is still the
// main menu's page 10, ADebugLevelSelectMenu, an XUI page built in code: a list of every level of LEVELS.TRB marked for
// it (the hub, the story's sections and bosses, the final bosses and the tongue-surfing runs, by their developer
// names), Cross starting the chosen one through the game's own loading, Back returning to the start page.
//
// With the setting on, the button stays shown as the list's fifth entry, one step below CREDITS, between CREDITS and
// NEW GAME on the way down and up, and its press opens page 10. Every call stays the game's own: the press is handed on
// as CREDITS' press (the page moves out as for any choice) and the choice the page then passes to the main menu's
// background, CREDITS' page 2, becomes page 10. With the setting at 2 the entry is EXTRAS (extras.cpp): the choice stays
// CREDITS' and the screen it opens is the developers' own menu.
#include "game_options.h"

#include "extras.h"
#include "game_state.h"
#include "ps2_runtime.h"

#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace reunite::globs
{
    namespace
    {
        using guest::inRamRange;
        using guest::readFloat;
        using guest::readHalf;
        using guest::readWord;
        using guest::writeFloat;
        using guest::writeWord;

        // The main menu (AMainMenuState, vtable 0x3C0A20): its update 0x1539D0 (vtable +0x24, a0 the state) runs every
        // frame of the main menu. Its background scene (AMainBackgroundMenu, bg_main_menu_invaders.xur) is the state's
        // +0x60; the background's page scene, the one shown, its +0x180 (MainBackground_ShowPage 0x152AF0 builds it).
        constexpr uint32_t kMainMenuUpdate = 0x1539D0u;
        constexpr uint32_t kStateBackground = 0x60u;
        constexpr uint32_t kBackgroundPage = 0x180u;
        // The start page (AStartMenu, vtable 0x3C1330): StartMenu_SetUp 0x1582D0 stores its buttons, +0x180 NEW GAME,
        // +0x184 LOAD GAME, +0x188 OPTIONS, +0x18C CREDITS and +0x190 the level select's, hides that one (flags bit 0
        // cleared, Widget_SetShown 0x11B200) and links CREDITS and NEW GAME. StartMenu_OnPress 0x1584D0 (vtable +0xC8:
        // a0 the page, a1 the control pressed) sets the choice +0x194 (CREDITS 2, NEW GAME 4, LOAD GAME 5, OPTIONS 6)
        // and starts the page's move-out (vtable +0x118, XUIScene_StartMoveOut 0x2C4600); when it has moved out,
        // StartMenu_PassChoiceUp 0x1585A0 (vtable +0x128, a0 the page) hands the choice to the background
        // (MainBackground_RequestPage 0x152A70), whose next update shows that page.
        constexpr uint32_t kStartMenuVtable = 0x3C1330u;
        constexpr uint32_t kStartMenuOnPress = 0x1584D0u;
        constexpr uint32_t kStartMenuPassChoiceUp = 0x1585A0u;
        constexpr uint32_t kNewGameButton = 0x180u;
        constexpr uint32_t kOptionsButton = 0x188u;
        constexpr uint32_t kCreditsButton = 0x18Cu;
        constexpr uint32_t kLevelSelectButton = 0x190u;
        constexpr uint32_t kStartMenuChoice = 0x194u;
        constexpr uint32_t kCreditsPage = 2u;
        // MainBackground_ShowPage's page 10: ADebugLevelSelectMenu (vtable 0x3BF250; DebugLevelSelectMenu_SetUp
        // 0x1470F0 lists the levels, DebugLevelSelectMenu_Update 0x147430 starts the chosen one: its name to the main
        // menu, page 0x14, then MainMenuState_OpenChoice 0x1538D0's Game_StartLevelByName 0x1865B0).
        constexpr uint32_t kLevelSelectPage = 10u;
        // An XUI element: its pivot +0x60/+0x64, position +0x68/+0x6C (in its parent's units) and scale +0x70/+0x74,
        // taken by XUIElement_Update 0x2C9BE0 when +0xA4 says so (bit 0: the position alone; bit 1: rotation, scale and
        // position, drawn as T(position) T(pivot) R S T(-pivot)); its id +0x5C. A control's navigation targets
        // +0xD4 + 4 i and their ids +0xC4 + 4 i (i: 0 left, 1 right, 2 up, 3 down; XUIControl_SetNavTarget 0x2BC8C0 writes
        // both).
        constexpr uint32_t kElementPivotY = 0x64u;
        constexpr uint32_t kElementX = 0x68u;
        constexpr uint32_t kElementY = 0x6Cu;
        constexpr uint32_t kElementScaleY = 0x74u;
        constexpr uint32_t kElementDirty = 0xA4u;
        constexpr uint32_t kDirtyPosition = 1u;
        constexpr uint32_t kDirtyTransform = 2u;
        constexpr uint32_t kElementId = 0x5Cu;
        // The goo splat behind the list (FG_START_MENU's SplatBG, 262.3 x 275.2 units, shapes only, no timeline of its
        // own: its drips are its children), a child of the buttons' parent (SplatFrame); drawn for four rows.
        constexpr std::u16string_view kSplatId = u"SplatBG";
        constexpr uint32_t kMaxChildren = 64u;
        constexpr uint32_t kNavTarget = 0xD4u;
        constexpr uint32_t kNavId = 0xC4u;
        constexpr uint32_t kNavUp = 2u;
        constexpr uint32_t kNavDown = 3u;
        constexpr uint32_t kControlSize = 0xE4u;
        constexpr uint32_t kWidgetShown = 1u; // the widget flags' bit 0: drawn (and focusable)

        PS2Runtime::RecompiledFunction g_mainMenuUpdate = nullptr;
        PS2Runtime::RecompiledFunction g_onPress = nullptr;
        PS2Runtime::RecompiledFunction g_passChoiceUp = nullptr;
        uint32_t g_pressedPage = 0u; // the start page whose level select button was pressed, until it passes its choice

        void setArgument(R5900Context *ctx, int reg, uint32_t value)
        {
            ctx->r[reg] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(value))); // sign-extended, as MIPS does
        }

        void setNavTarget(uint8_t *rdram, uint32_t control, uint32_t direction, uint32_t target)
        {
            writeWord(rdram, control + kNavTarget + 4u * direction, target);
            writeWord(rdram, control + kNavId + 4u * direction, readWord(rdram, target + kElementId));
        }

        // The UTF-16 id of an element is `id`.
        bool hasId(const uint8_t *rdram, uint32_t element, std::u16string_view id)
        {
            const uint32_t text = readWord(rdram, element + kElementId);
            if (!inRamRange(text, 2u * static_cast<uint32_t>(id.size() + 1u)))
                return false;
            for (size_t i = 0; i < id.size(); ++i)
                if (readHalf(rdram, text + 2u * static_cast<uint32_t>(i)) != id[i])
                    return false;
            return readHalf(rdram, text + 2u * static_cast<uint32_t>(id.size())) == 0u;
        }

        // The child of `parent` whose id is `id`, or 0.
        uint32_t childById(const uint8_t *rdram, uint32_t parent, std::u16string_view id)
        {
            const uint32_t end = parent + kWidgetLayout.children;
            uint32_t budget = kMaxChildren;
            for (uint32_t child = readWord(rdram, parent + kWidgetLayout.firstChild); child != 0u && child != end && budget != 0u;
                 child = readWord(rdram, child + kWidgetLayout.nextSibling), --budget)
            {
                if (!inRamRange(child, kElementDirty + 4u))
                    return 0u;
                if (hasId(rdram, child, id))
                    return child;
            }
            return 0u;
        }

        // The splat grown at its bottom by `step` units (one more row), its top where it was: scaled about its pivot,
        // then moved down by what the scale moved its top up.
        void growSplat(uint8_t *rdram, uint32_t splat, float step)
        {
            const float height = readFloat(rdram, splat + kWidgetLayout.height);
            const float scale = readFloat(rdram, splat + kElementScaleY);
            if (!(height > 1.0f) || scale != 1.0f || !(step > 0.0f))
                return;
            const float grown = (height + step) / height;
            writeFloat(rdram, splat + kElementScaleY, grown);
            writeFloat(rdram, splat + kElementY,
                       readFloat(rdram, splat + kElementY) + readFloat(rdram, splat + kElementPivotY) * (grown - 1.0f));
            writeWord(rdram, splat + kElementDirty, readWord(rdram, splat + kElementDirty) | kDirtyTransform);
        }

        // The start page the main menu shows, or 0.
        uint32_t startPage(const uint8_t *rdram, uint32_t state)
        {
            if (!inRamRange(state, kStateBackground + 4u))
                return 0u;
            const uint32_t background = readWord(rdram, state + kStateBackground);
            if (!inRamRange(background, kBackgroundPage + 4u))
                return 0u;
            const uint32_t page = readWord(rdram, background + kBackgroundPage);
            if (!inRamRange(page, kStartMenuChoice + 4u) || readWord(rdram, page) != kStartMenuVtable)
                return 0u;
            return page;
        }

        // The level select's button on the start page, shown and in the list: one step below CREDITS (the step from
        // OPTIONS to CREDITS), between CREDITS and NEW GAME, the splat behind the list grown by that step. Done again
        // whenever the page is new (its set-up hid the button and linked CREDITS to NEW GAME).
        void showButton(uint8_t *rdram, uint32_t page)
        {
            const uint32_t button = readWord(rdram, page + kLevelSelectButton);
            const uint32_t newGame = readWord(rdram, page + kNewGameButton);
            const uint32_t options = readWord(rdram, page + kOptionsButton);
            const uint32_t credits = readWord(rdram, page + kCreditsButton);
            if (!inRamRange(button, kControlSize) || !inRamRange(newGame, kControlSize) || !inRamRange(options, kControlSize) ||
                !inRamRange(credits, kControlSize))
                return;
            const uint32_t flags = readWord(rdram, button + kWidgetLayout.flags);
            if ((flags & kWidgetShown) == 0u)
                writeWord(rdram, button + kWidgetLayout.flags, flags | kWidgetShown);
            if (readWord(rdram, credits + kNavTarget + 4u * kNavDown) == button)
                return;
            const float x = 2.0f * readFloat(rdram, credits + kElementX) - readFloat(rdram, options + kElementX);
            const float y = 2.0f * readFloat(rdram, credits + kElementY) - readFloat(rdram, options + kElementY);
            writeFloat(rdram, button + kElementX, x);
            writeFloat(rdram, button + kElementY, y);
            writeWord(rdram, button + kElementDirty, readWord(rdram, button + kElementDirty) | kDirtyPosition);
            const uint32_t frame = readWord(rdram, button + kWidgetLayout.parent);
            if (inRamRange(frame, kWidgetLayout.size))
                if (const uint32_t splat = childById(rdram, frame, kSplatId); splat != 0u)
                    growSplat(rdram, splat, y - readFloat(rdram, credits + kElementY));
            setNavTarget(rdram, credits, kNavDown, button);
            setNavTarget(rdram, button, kNavUp, credits);
            setNavTarget(rdram, button, kNavDown, newGame);
            setNavTarget(rdram, newGame, kNavUp, button);
        }

        // The main menu's update: the start page's level select button kept shown and in the list, then the menu's own
        // update.
        void mainMenuUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (const uint32_t page = startPage(rdram, getRegU32(ctx, 4)); page != 0u)
                showButton(rdram, page);
            ctx->pc = kMainMenuUpdate;
            g_mainMenuUpdate(rdram, ctx, runtime);
        }

        // A press on the start page: the level select's button is handed on as CREDITS' (its choice, page 2, becomes
        // page 10 when the page passes it on).
        void startMenuOnPress(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t page = getRegU32(ctx, 4);
            const uint32_t control = getRegU32(ctx, 5);
            if (inRamRange(page, kStartMenuChoice + 4u) && readWord(rdram, page) == kStartMenuVtable)
            {
                const uint32_t button = readWord(rdram, page + kLevelSelectButton);
                const uint32_t credits = readWord(rdram, page + kCreditsButton);
                if (button != 0u && control == button && credits != 0u &&
                    (readWord(rdram, button + kWidgetLayout.flags) & kWidgetShown) != 0u)
                {
                    g_pressedPage = page;
                    setArgument(ctx, 5, credits);
                }
                else
                {
                    g_pressedPage = 0u;
                    askForExtras(false);
                }
            }
            ctx->pc = kStartMenuOnPress;
            g_onPress(rdram, ctx, runtime);
        }

        void startMenuPassChoiceUp(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t page = getRegU32(ctx, 4);
            if (page != 0u && page == g_pressedPage)
            {
                g_pressedPage = 0u;
                if (readWord(rdram, page + kStartMenuChoice) == kCreditsPage)
                {
                    // EXTRAS keeps CREDITS' page, whose screen becomes the developers' menu (extras.cpp).
                    askForExtras(extrasOn());
                    if (!extrasOn())
                    {
                        writeWord(rdram, page + kStartMenuChoice, kLevelSelectPage);
                        std::fprintf(stderr, "[level select] opened\n");
                    }
                }
            }
            ctx->pc = kStartMenuPassChoiceUp;
            g_passChoiceUp(rdram, ctx, runtime);
        }
    }

    void installLevelSelect(PS2Runtime &runtime)
    {
        const char *setting = std::getenv("REUNITE_LEVEL_SELECT");
        if (!setting || (*setting != '1' && *setting != '2'))
            return;
        g_mainMenuUpdate = runtime.lookupFunction(kMainMenuUpdate);
        g_onPress = runtime.lookupFunction(kStartMenuOnPress);
        g_passChoiceUp = runtime.lookupFunction(kStartMenuPassChoiceUp);
        if (!g_mainMenuUpdate || !g_onPress || !g_passChoiceUp)
        {
            std::fprintf(stderr, "[level select] the menus' functions are not in the recompiled code: off\n");
            return;
        }
        runtime.replaceFunction(kMainMenuUpdate, &mainMenuUpdate);
        runtime.replaceFunction(kStartMenuOnPress, &startMenuOnPress);
        runtime.replaceFunction(kStartMenuPassChoiceUp, &startMenuPassChoiceUp);
        std::fprintf(stderr, "[level select] on: the main menu has Level Select\n");
    }
}
