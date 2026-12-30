// The game's developer level select, offered on the main menu (REUNITE_LEVEL_SELECT=1, config.ini [Gameplay]
// LevelSelect). The retail game still has it: a list of every
// level of LEVELS.TRB that is marked for it (the story's ten, the three bonus levels, the four hero zones and the three
// multiplayer arenas), started through the game's own loading (with its character or mech select first where the level
// asks for one). The main menu's scene even keeps the button that led to it, "PreProd Menu" (under the prompt strip,
// outside the list's navigation), but the menu hides it as it loads and its press handler knows only the five retail
// buttons. With the setting on, the button stays shown as the list's sixth entry, below CREDITS, with the developer
// menu's own text in capitals, "LEVEL SELECT", takes the press slot the scene class has spare, and opens that list as the
// developer menu's "Level Select" entry does; Back on the list returns to the main menu (in the game it returns to the
// developer menu, whose other entries are a model viewer of a file not on the disc and the cutscene browser).
#include "game_options.h"

#include "game_state.h"
#include "ps2_runtime.h"

#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace reunite::toybots
{
    namespace
    {
        using guest::inRamRange;
        using guest::readFloat;
        using guest::readHalf;
        using guest::readWord;
        using guest::writeFloat;
        using guest::writeHalf;
        using guest::writeWord;

        // The main menu (AMainMenuState, vtable 0x374008): its update 0x14EA30 (a0 the state, f12 the time step; only
        // the main menu's) calls AXUIMenuState_Update. Its scene is the state's +0x5C. AMainMenuState_LoadScene 0x14EA50
        // loads it, finds "PreProdButton" and hides it: the widget's flags +0x48 bit 0 cleared (vtable +0x48, 0x251608
        // with 0). The scene's setup 0x158700 keeps its buttons at +0x180 (New Game), +0x184, +0x188, +0x18C (Options),
        // +0x194 (Credits); +0x190, a sixth button (choice 4, the menu of trailers; its text id 0x1C3 is "TRAILERS") is
        // never filled. MainMenuScene_OnPress 0x158888 turns the pressed button into its index at +0x17C,
        // which the update makes the menu's choice (+0x2C); AMainMenuState_OpenChoice 0x14E8B0 (vtable +0x20) opens it.
        constexpr uint32_t kMainMenuUpdate = 0x14EA30u;
        constexpr uint32_t kMainMenuOpenChoice = 0x14E8B0u;
        constexpr uint32_t kMenuScene = 0x5Cu;
        constexpr uint32_t kMenuChoice = 0x2Cu;
        constexpr uint32_t kSceneSpareButton = 0x190u;
        constexpr uint32_t kSceneNewGameButton = 0x180u;
        constexpr uint32_t kSceneOptionsButton = 0x18Cu;
        constexpr uint32_t kSceneCreditsButton = 0x194u;
        constexpr uint32_t kSpareChoice = 4u;
        constexpr uint32_t kNoChoice = 6u; // none of OpenChoice's cases: it resets the session and closes the menu only
        constexpr std::u16string_view kPreProdButtonId = u"PreProdButton";
        constexpr uint32_t kWidgetShown = 1u; // the widget flags' bit 0: drawn (and focusable)
        // An XUI element: its id +0x5C, a UTF-16 string (what XUI's
        // find-a-control-by-name 0x2B8FB0 compares); its position +0x68/+0x6C on XUI's 910x586 canvas (the top left of its
        // box), redrawn when bit 0 of +0xA4 is set (XUIElement_Update 0x2B9138). A control's navigation targets: +0xD8 up,
        // +0xDC down (their names at +0xC8/+0xCC were resolved as the scene loaded). The scene puts the developer button
        // under the prompt strip, outside the list, which is New Game ... Credits, 50 units apart below Multiplayer, Credits'
        // down wrapping to New Game and New Game's up to Credits.
        constexpr uint32_t kElementId = 0x5Cu;
        constexpr uint32_t kElementX = 0x68u;
        constexpr uint32_t kElementY = 0x6Cu;
        constexpr uint32_t kElementDirty = 0xA4u;
        constexpr uint32_t kDirtyPosition = 1u;
        constexpr uint32_t kNavUp = 0xD8u;
        constexpr uint32_t kNavDown = 0xDCu;
        constexpr uint32_t kMaxDepth = 8u;
        constexpr uint32_t kMaxElements = 1024u;
        // A button's SetText at its vtable +0xD8 (a1 a UTF-16 string), as the scene's setup names its buttons.
        constexpr uint32_t kSetText = 0xD8u;
        // The developer menu's (APreProdMenu, id 0x38; its build 0x152550) "Level Select" entry, UTF-16, written in
        // capitals as the main menu's buttons are (that menu is never opened while this is on).
        constexpr uint32_t kLevelSelectText = 0x374C08u;
        constexpr std::u16string_view kDeveloperText = u"Level Select";
        constexpr std::u16string_view kButtonText = u"LEVEL SELECT";
        // Menu_CreateById 0x14F010(id) creates a menu and pushes it; 0x37 is the level select (ADebugLevelSelectState, its
        // constructor 0x148E68). Menu_OpenParentOf 0x14F588(id), what Back opens: 0x37's parent is the developer menu
        // 0x38, whose own parent is the main menu.
        constexpr uint32_t kCreateMenuById = 0x14F010u;
        constexpr uint32_t kOpenParentOf = 0x14F588u;
        constexpr uint32_t kLevelSelectMenuId = 0x37u;
        constexpr uint32_t kDeveloperMenuId = 0x38u;

        PS2Runtime::RecompiledFunction g_mainMenuUpdate = nullptr;
        PS2Runtime::RecompiledFunction g_openChoice = nullptr;
        PS2Runtime::RecompiledFunction g_openParentOf = nullptr;
        PS2Runtime::RecompiledFunction g_createMenuById = nullptr;
        uint32_t g_sceneWithoutButton = 0u; // the last scene searched in vain (searched once)
        uint32_t g_closeReturn = 0u;        // while the main menu closes for the level select: where its close returns to

        void setArgument(R5900Context *ctx, int reg, uint32_t value)
        {
            ctx->r[reg] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(value))); // sign-extended, as MIPS does
        }

        // The UTF-16 string at `text` is `expected`.
        bool textIs(const uint8_t *rdram, uint32_t text, std::u16string_view expected)
        {
            if (!inRamRange(text, 2u * static_cast<uint32_t>(expected.size() + 1u)))
                return false;
            for (size_t i = 0; i < expected.size(); ++i)
                if (readHalf(rdram, text + 2u * static_cast<uint32_t>(i)) != expected[i])
                    return false;
            return readHalf(rdram, text + 2u * static_cast<uint32_t>(expected.size())) == 0u;
        }

        bool hasId(const uint8_t *rdram, uint32_t element, std::u16string_view id)
        {
            return textIs(rdram, readWord(rdram, element + kElementId), id);
        }

        // The control of the scene's tree whose id is `id`, read in place. (The game's own find, 0x2B8FB0, walks the same
        // tree, but called from a wrapper it is long enough for the EE thread's time slice to end inside it nearly every
        // frame, which leaves the rest of the wrapper out.)
        uint32_t findById(const uint8_t *rdram, uint32_t widget, std::u16string_view id, uint32_t depth, uint32_t &budget)
        {
            const uint32_t end = widget + kWidgetLayout.children;
            for (uint32_t child = readWord(rdram, widget + kWidgetLayout.firstChild); child != 0u && child != end && budget != 0u;
                 child = readWord(rdram, child + kWidgetLayout.nextSibling), --budget)
            {
                if (!inRamRange(child, kElementId + 4u))
                    return 0u;
                if (hasId(rdram, child, id))
                    return child;
                if (depth < kMaxDepth)
                    if (const uint32_t found = findById(rdram, child, id, depth + 1u, budget); found != 0u)
                        return found;
            }
            return 0u;
        }

        // The developer button as the list's sixth entry: one step below Credits (the step from Options to Credits), and
        // between Credits and New Game on the way down and up.
        void addToList(uint8_t *rdram, uint32_t scene, uint32_t button)
        {
            const uint32_t newGame = readWord(rdram, scene + kSceneNewGameButton);
            const uint32_t options = readWord(rdram, scene + kSceneOptionsButton);
            const uint32_t credits = readWord(rdram, scene + kSceneCreditsButton);
            if (!inRamRange(newGame, kNavDown + 4u) || !inRamRange(options, kNavDown + 4u) || !inRamRange(credits, kNavDown + 4u) ||
                !inRamRange(button, kNavDown + 4u))
                return;
            const float x = 2.0f * readFloat(rdram, credits + kElementX) - readFloat(rdram, options + kElementX);
            const float y = 2.0f * readFloat(rdram, credits + kElementY) - readFloat(rdram, options + kElementY);
            writeFloat(rdram, button + kElementX, x);
            writeFloat(rdram, button + kElementY, y);
            writeWord(rdram, button + kElementDirty, readWord(rdram, button + kElementDirty) | kDirtyPosition);
            writeWord(rdram, credits + kNavDown, button);
            writeWord(rdram, button + kNavUp, credits);
            writeWord(rdram, button + kNavDown, newGame);
            writeWord(rdram, newGame + kNavUp, button);
        }

        // The main menu's update: the developer button found, put in the list, named and given the spare slot once per
        // scene, and kept shown (the scene's load hides it again), then the menu's own update. SetText is called as a
        // generated call site calls it; when the EE thread's time slice ends inside it, it finishes when the thread
        // resumes and returns to the update's caller, so this frame's update of the menu is left out (the button is
        // already recorded: no second call).
        void mainMenuUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t menu = getRegU32(ctx, 4);
            const uint32_t scene = inRamRange(menu, kMenuScene + 4u) ? readWord(rdram, menu + kMenuScene) : 0u;
            if (scene != 0u && inRamRange(scene, kSceneSpareButton + 4u))
            {
                uint32_t button = readWord(rdram, scene + kSceneSpareButton);
                if (button == 0u && scene != g_sceneWithoutButton)
                {
                    uint32_t budget = kMaxElements;
                    const uint32_t found = findById(rdram, scene, kPreProdButtonId, 0u, budget);
                    const uint32_t vtable = found != 0u ? readWord(rdram, found + kWidgetLayout.vtable) : 0u;
                    const uint32_t setText = inRamRange(vtable, kSetText + 4u) ? readWord(rdram, vtable + kSetText) : 0u;
                    if (setText == 0u || !runtime->hasFunction(setText))
                    {
                        g_sceneWithoutButton = scene;
                        std::fprintf(stderr, "[level select] the main menu has no developer button: not offered\n");
                    }
                    else
                    {
                        writeWord(rdram, scene + kSceneSpareButton, found);
                        writeWord(rdram, found + kWidgetLayout.flags, readWord(rdram, found + kWidgetLayout.flags) | kWidgetShown);
                        addToList(rdram, scene, found);
                        if (textIs(rdram, kLevelSelectText, kDeveloperText))
                            for (size_t i = 0; i < kButtonText.size(); ++i)
                                writeHalf(rdram, kLevelSelectText + 2u * static_cast<uint32_t>(i), kButtonText[i]);
                        const __m128i a0 = ctx->r[4];
                        const float f12 = ctx->f[12];
                        setArgument(ctx, 4, found);
                        setArgument(ctx, 5, kLevelSelectText);
                        if (!runtime->dispatchGuestBranch(rdram, ctx, setText, kMainMenuUpdate, getRegU32(ctx, 31),
                                                          PS2Runtime::GuestBranchKind::DirectCall, "level select"))
                            return;
                        ctx->r[4] = a0;
                        ctx->f[12] = f12;
                        button = found;
                    }
                }
                if (button != 0u)
                {
                    const uint32_t flags = readWord(rdram, button + kWidgetLayout.flags);
                    if ((flags & kWidgetShown) == 0u)
                        writeWord(rdram, button + kWidgetLayout.flags, flags | kWidgetShown);
                }
            }
            ctx->pc = kMainMenuUpdate;
            g_mainMenuUpdate(rdram, ctx, runtime);
        }

        // The main menu's choice. The developer button's: the menu closes as for any choice (the session reset, its
        // teardown), the choice being none of its cases, then the level select opens, pushed before the state manager
        // goes on (as the cases push theirs: a pop that leaves the bottom state alone marks the application to quit,
        // 0x2917E8). Both run as the game's own calls, chained by return addresses, so a thread switch inside either is
        // resumed by the game: the close returns to Menu_OpenParentOf's entry (this file's wrapper, which knows it by that
        // return address), which goes on into Menu_CreateById(0x37) returning where the close was called from.
        void openChoice(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t menu = getRegU32(ctx, 4);
            const uint32_t scene = readWord(rdram, menu + kMenuScene);
            if (readWord(rdram, menu + kMenuChoice) == kSpareChoice && scene != 0u && inRamRange(scene, kSceneSpareButton + 4u) &&
                readWord(rdram, scene + kSceneSpareButton) != 0u)
            {
                writeWord(rdram, menu + kMenuChoice, kNoChoice);
                g_closeReturn = getRegU32(ctx, 31);
                setArgument(ctx, 31, kOpenParentOf);
            }
            ctx->pc = kMainMenuOpenChoice;
            g_openChoice(rdram, ctx, runtime);
        }

        // Back on the level select: the main menu (the developer menu's parent). Entered by the main menu's close
        // returning here (see openChoice): the level select, returning where the close was called from.
        void openParentOf(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_closeReturn != 0u && getRegU32(ctx, 31) == kOpenParentOf)
            {
                setArgument(ctx, 4, kLevelSelectMenuId);
                setArgument(ctx, 31, g_closeReturn);
                g_closeReturn = 0u;
                ctx->pc = kCreateMenuById;
                g_createMenuById(rdram, ctx, runtime);
                return;
            }
            if (getRegU32(ctx, 4) == kLevelSelectMenuId)
                setArgument(ctx, 4, kDeveloperMenuId);
            ctx->pc = kOpenParentOf;
            g_openParentOf(rdram, ctx, runtime);
        }
    }

    void installLevelSelect(PS2Runtime &runtime)
    {
        const char *setting = std::getenv("REUNITE_LEVEL_SELECT");
        if (!setting || *setting != '1')
            return;
        g_mainMenuUpdate = runtime.lookupFunction(kMainMenuUpdate);
        g_openChoice = runtime.lookupFunction(kMainMenuOpenChoice);
        g_openParentOf = runtime.lookupFunction(kOpenParentOf);
        g_createMenuById = runtime.lookupFunction(kCreateMenuById);
        if (!g_mainMenuUpdate || !g_openChoice || !g_openParentOf || !g_createMenuById)
        {
            std::fprintf(stderr, "[level select] the menus' functions are not in the recompiled code: off\n");
            return;
        }
        runtime.replaceFunction(kMainMenuUpdate, &mainMenuUpdate);
        runtime.replaceFunction(kMainMenuOpenChoice, &openChoice);
        runtime.replaceFunction(kOpenParentOf, &openParentOf);
        std::fprintf(stderr, "[level select] on: the main menu has Level Select\n");
    }
}
