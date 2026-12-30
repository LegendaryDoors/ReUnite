// The mouse in SpongeBob SquarePants featuring Nicktoons: Globs of Doom's menus (src/menu_mouse.h
// "XUI menus", "Game layer: the mouse in the menus"). Every menu is an XUI scene (the main menu and its pages, the memory
// card's questions, the pause menu), steered by focus: the D-pad moves it along each control's navigation targets, Cross
// presses the focused control. A page is often a scene inside another (the main menu's pages inside its background
// scene), and its arrows are buttons too. The controls the mouse can point at are the focused one and those its
// navigation reaches; hovering one focuses it as the D-pad would (the scene that owns it, then the scene the game sends
// the pad to), its focus animations and sound playing; a left click then gives one Cross, and a click on a page's
// prompt text (GO BACK, CONFIRM) gives its button. A click elsewhere does nothing. The developer level list (the main
// menu's page 10, games/globs/src/level_select.cpp) has no controls, only rows of text: hovering a row chooses it as
// the list's Up and Down do, a click on it gives one Cross once it is chosen.
#include "game_options.h"

#include "game_state.h"
#include "gui_widget.h"
#include "menu_mouse.h"
#include "ps2_runtime.h"
#include "runtime/ps2_pnach.h"

#include <algorithm>
#include <cstdio>
#include <string_view>

namespace reunite::globs
{
    namespace
    {
        using guest::inRamRange;
        using guest::readFloat;
        using guest::readHalf;
        using guest::readWord;
        using guest::writeWord;

        // XUIElement_Update 0x2C9BE0 (vtable +0x14 of every XUI element, every scene class's included) rebuilds an
        // element's matrix when it is dirty. Wrapped: when the scene that owns the hovered control updates, the control is
        // focused first, as the D-pad's XUIScene_Navigate 0x2C3FC0 does it: XUIScene_SetFocus 0x2C4150 (a0 the scene, a1
        // the control; nothing for the scene itself, the control already focused or one that is not a TXUIControl able to
        // take focus, vtable +0xBC; else the old focus gets state 0 and the new one state 1, vtable +0x10C: the Normal and
        // Focus animations, and the scene's +0x134 stores it at +0x140, the game's scenes playing the move sound there),
        // then the focus handed to the manager's current scene through its +0x134 too (the scene the pad goes to: the
        // manager's dispatch 0x2ADB90 follows +0x140 from it down through scenes to the deepest focused control, then up
        // to the control that takes the key). Navigate refuses while the scene's +0x9C is 4 to 7 (moving in or out).
        constexpr uint32_t kElementUpdate = 0x2C9BE0u;
        constexpr uint32_t kSceneSetFocus = 0x2C4150u;
        constexpr uint32_t kSetFocusSlot = 0x134u;
        constexpr uint32_t kTransitionFirst = 4u;
        constexpr uint32_t kTransitionLast = 7u;

        // The pad (libpad's bits): the menus' OK and back.
        constexpr uint16_t kPadUp = 0x0010u;
        constexpr uint16_t kPadDown = 0x0040u;
        constexpr uint16_t kPadCross = 0x4000u;
        constexpr uint16_t kPadTriangle = 0x1000u;

        // The prompt texts at a menu's foot (TXUIText, by their XUI ids, each scene class naming its own: the main menu's
        // background 0x152FD0 TextGoBack and TextConfirm, the pause menu's background 0x155480 GoBackText and ConfirmText,
        // the questions' 0x144910 ConfirmText and TextCancel, 0x15C430 BackPromptText and SavePromptText; the game's
        // strings 0x27 BACK, 0x28 CONFIRM, 0x29 on them): a click gives their button. They may sit in a scene of their
        // own beside the menu's (the pause menu's background).
        struct PromptText
        {
            std::u16string_view id;
            uint16_t button;
        };
        constexpr PromptText kPromptTexts[] = {
            {u"TextGoBack", kPadTriangle}, {u"GoBackText", kPadTriangle}, {u"BackPromptText", kPadTriangle}, {u"TextCancel", kPadTriangle},
            {u"TextConfirm", kPadCross},   {u"ConfirmText", kPadCross},   {u"SavePromptText", kPadCross},
        };

        // An XUI element (the widget's flags bit 2) has its XUI interface at +0x54, whose vtable's +8 is a thunk to the
        // class getter (`j getter; addiu a0,a0,-0x54`; the getter `lui v0,hi; jr ra; addiu v0,v0,lo`); a Toshi class
        // object has its parent at +0x14 (TClass_Register 0x295D10; the game's IsA 0x295EE0 walks it).
        constexpr uint32_t kElementFlag = 4u;
        constexpr uint32_t kElementInterface = 0x54u;
        constexpr uint32_t kClassGetterSlot = 8u;
        constexpr uint32_t kClassParent = 0x14u;
        constexpr uint32_t kSceneClass = 0x4196B0u; // TXUIScene
        constexpr uint32_t kElementId = 0x5Cu;      // an XUI element's id, a UTF-16 string
        constexpr uint32_t kElementPivot = 0x60u;   // the point it turns and scales about (x, y)

        // The developer level list: the main menu's (AMainMenuState, vtable 0x3C0A20) background scene (+0x60) shows it as
        // its page (+0x180), ADebugLevelSelectMenu (vtable 0x3BF250, 0x1C4 bytes "The developer
        // level select"): one text element per level (0xD0 bytes each from *(+0x180), *(+0x18C) of them), the chosen row
        // +0x190, the first shown +0x194. Its update DebugLevelSelectMenu_Update 0x147430 (a0 the page, f12 the time step)
        // first lays the rows out (0x1477E0: from the first shown, down to the page's height, the chosen one coloured),
        // then reads Up, Down, Cross and Back from the menu map.
        constexpr uint32_t kMainMenuStateVtable = 0x3C0A20u;
        constexpr uint32_t kStateBackground = 0x60u;
        constexpr uint32_t kBackgroundPage = 0x180u;
        constexpr uint32_t kLevelListVtable = 0x3BF250u;
        constexpr uint32_t kLevelListBytes = 0x1C4u;
        constexpr uint32_t kLevelListRows = 0x180u;
        constexpr uint32_t kLevelListRowBytes = 0xD0u;
        constexpr uint32_t kLevelListCount = 0x18Cu;
        constexpr uint32_t kLevelListChosen = 0x190u;
        constexpr uint32_t kLevelListUpdate = 0x147430u;

        constexpr uint32_t kNavTargets = 4u;
        constexpr uint32_t kMaxControls = 48u;
        constexpr uint32_t kMaxDepth = 16u;
        constexpr uint32_t kMaxChain = 8u;
        constexpr uint32_t kMaxAimVblanks = 120u;
        constexpr uint32_t kMaxPromptSearch = 3000u; // widgets looked at for the prompts each vblank (the main menu has about 600)

        // What a click asks for once its control is focused.
        enum class Action
        {
            Select,  // a hover: the focus only
            Confirm, // one Cross
        };

        // What the mouse steers to (EE thread only: the frame hook sets it, the wrappers apply it): the control to focus
        // and the scene that owns it, or the developer level list's row to choose.
        struct Aim
        {
            uint32_t scene = 0u;
            uint32_t control = 0u;
            uint32_t levelList = 0u; // the list whose row `index` (the text element `control`) to choose
            uint32_t index = 0u;
            Action action = Action::Select;
            bool handOff = false; // the focus was moved: the manager's current scene is still to be told
        };
        Aim g_aim;
        uint32_t g_aimVblanks = 0u;
        PS2Runtime::RecompiledFunction g_elementUpdate = nullptr;
        PS2Runtime::RecompiledFunction g_levelListUpdate = nullptr;

        void setAim(const Aim &aim)
        {
            g_aim = aim;
            g_aimVblanks = 0u;
        }

        uint32_t xuiManager(const uint8_t *rdram)
        {
            const uint32_t manager = readWord(rdram, kXuiManagerPointer);
            return inRamRange(manager, kXuiCurrentScene + 4u) ? manager : 0u;
        }

        // XUI's top widget: the XUI root's last parent (the 640x448 frame, no parent of its own).
        uint32_t xuiTop(const uint8_t *rdram)
        {
            const uint32_t manager = xuiManager(rdram);
            uint32_t widget = manager != 0u ? readWord(rdram, manager + kXuiRoot) : 0u;
            for (uint32_t depth = 0u; depth < kMaxDepth && inRamRange(widget, kWidgetLayout.size); ++depth)
            {
                const uint32_t parent = readWord(rdram, widget + kWidgetLayout.parent);
                if (parent == 0u)
                    return widget;
                widget = parent;
            }
            return 0u;
        }

        bool isElement(const uint8_t *rdram, uint32_t widget)
        {
            return widget != 0u && inRamRange(widget, kControlNavTargets + 4u * kNavTargets) &&
                   (readWord(rdram, widget + kWidgetLayout.flags) & kElementFlag) != 0u;
        }

        // An XUI element's Toshi class, read as the game's getter returns it (0 when the code does not read as one).
        uint32_t xuiClass(const uint8_t *rdram, uint32_t element)
        {
            if (!isElement(rdram, element))
                return 0u;
            const uint32_t vtable = readWord(rdram, element + kElementInterface);
            if (!inRamRange(vtable, kClassGetterSlot + 4u))
                return 0u;
            uint32_t getter = readWord(rdram, vtable + kClassGetterSlot);
            if (!inRamRange(getter, 12u))
                return 0u;
            const uint32_t jump = readWord(rdram, getter);
            if ((jump >> 26) == 0x02u && (readWord(rdram, getter + 4u) >> 16) == 0x2484u) // j getter; addiu a0,a0,imm
                getter = (getter & 0xF0000000u) | ((jump & 0x03FFFFFFu) << 2);
            if (!inRamRange(getter, 12u))
                return 0u;
            const uint32_t lui = readWord(rdram, getter), jr = readWord(rdram, getter + 4u), addiu = readWord(rdram, getter + 8u);
            if ((lui >> 16) != 0x3C02u || jr != 0x03E00008u || (addiu >> 16) != 0x2442u)
                return 0u;
            return (lui << 16) + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(addiu & 0xFFFFu)));
        }

        bool isA(const uint8_t *rdram, uint32_t cls, uint32_t base)
        {
            for (uint32_t depth = 0u; cls != 0u && depth < kMaxDepth && inRamRange(cls, kClassParent + 4u); ++depth)
            {
                if (cls == base)
                    return true;
                cls = readWord(rdram, cls + kClassParent);
            }
            return false;
        }

        bool isScene(const uint8_t *rdram, uint32_t element)
        {
            return isA(rdram, xuiClass(rdram, element), kSceneClass);
        }

        // Drawn: the widget and every parent up to `top` have the drawn flag, and none of the XUI elements among them is
        // fully transparent (XUI skips an element whose opacity +0x90 is 0, 0x2CAB80, and everything under it).
        constexpr uint32_t kElementOpacity = 0x90u;

        bool shown(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t widget, uint32_t top)
        {
            if (!widgets.drawn(widget, top))
                return false;
            for (uint32_t depth = 0u; widget != 0u && widget != top && depth < kMaxDepth; ++depth)
            {
                if (isElement(rdram, widget) && readFloat(rdram, widget + kElementOpacity) == 0.0f)
                    return false;
                widget = readWord(rdram, widget + kWidgetLayout.parent);
            }
            return true;
        }

        // The menu the pad steers, as the manager's dispatch 0x2ADB90 finds it: from the manager's current scene, its
        // focus and on down through focused scenes to the deepest focused element, owned by its nearest scene (`owner`),
        // whose own focus the D-pad and the mouse move (`focus`). No focus when there is none (the title, the messages
        // without a choice).
        struct Menu
        {
            uint32_t current = 0u;
            uint32_t owner = 0u;
            uint32_t focus = 0u;
        };

        Menu activeMenu(const uint8_t *rdram, uint32_t top, const gui::Widgets &widgets)
        {
            Menu menu;
            const uint32_t manager = xuiManager(rdram);
            const uint32_t current = manager != 0u ? readWord(rdram, manager + kXuiCurrentScene) : 0u;
            if (!isScene(rdram, current) || !widgets.drawn(current, top))
                return menu;
            menu.current = current;
            uint32_t element = readWord(rdram, current + kSceneFocus);
            for (uint32_t depth = 0u; depth < kMaxChain && isScene(rdram, element) && readWord(rdram, element + kSceneFocus) != 0u; ++depth)
                element = readWord(rdram, element + kSceneFocus);
            if (!isElement(rdram, element) || isScene(rdram, element))
                return menu;
            // Its scene: the nearest scene above it, whose own focus (+0x140) the D-pad and the mouse move. That is the
            // control itself but for a moment after the mouse moved it (the current scene is told the next update).
            uint32_t owner = readWord(rdram, element + kWidgetLayout.parent);
            for (uint32_t depth = 0u; depth < kMaxDepth && isElement(rdram, owner) && !isScene(rdram, owner); ++depth)
                owner = readWord(rdram, owner + kWidgetLayout.parent);
            const uint32_t focus = isScene(rdram, owner) ? readWord(rdram, owner + kSceneFocus) : 0u;
            if (!isElement(rdram, focus) || isScene(rdram, focus) || !shown(rdram, widgets, owner, top))
                return menu;
            menu.owner = owner;
            menu.focus = focus;
            return menu;
        }

        // The focused control and every control its navigation reaches (breadth first).
        uint32_t reachableControls(const uint8_t *rdram, uint32_t focus, uint32_t (&out)[kMaxControls])
        {
            uint32_t count = 0u;
            out[count++] = focus;
            for (uint32_t i = 0u; i < count; ++i)
                for (uint32_t d = 0u; d < kNavTargets; ++d)
                {
                    const uint32_t target = readWord(rdram, out[i] + kControlNavTargets + 4u * d);
                    if (!isElement(rdram, target))
                        continue;
                    bool seen = false;
                    for (uint32_t j = 0u; j < count && !seen; ++j)
                        seen = out[j] == target;
                    if (!seen && count < kMaxControls)
                        out[count++] = target;
                }
            return count;
        }

        bool idIs(const uint8_t *rdram, uint32_t element, std::u16string_view id)
        {
            const uint32_t text = isElement(rdram, element) ? readWord(rdram, element + kElementId) : 0u;
            if (text == 0u || !inRamRange(text, 2u * static_cast<uint32_t>(id.size()) + 2u))
                return false;
            for (size_t i = 0u; i < id.size(); ++i)
                if (readHalf(rdram, text + 2u * static_cast<uint32_t>(i)) != id[i])
                    return false;
            return readHalf(rdram, text + 2u * static_cast<uint32_t>(id.size())) == 0u;
        }

        // An XUI element's matrix as drawn. XUIElement_Update stores T(position) R S (+0x68/+0x6C, the rotation +0x88, the
        // scale +0x70/+0x74) and pushes its pivot (+0x60/+0x64) to the renderer around it: the element turns and scales
        // about that point, T(position) T(pivot) R S T(-pivot). The frame above XUI is a plain widget (no pivot).
        void xuiMatrix(const uint8_t *rdram, uint32_t widget, gui::Affine &own)
        {
            if (!isElement(rdram, widget) || !inRamRange(widget, kElementPivot + 8u))
                return;
            const float px = readFloat(rdram, widget + kElementPivot), py = readFloat(rdram, widget + kElementPivot + 4u);
            own.m[4] += px - (own.m[0] * px + own.m[2] * py);
            own.m[5] += py - (own.m[1] * px + own.m[3] * py);
        }

        void setArgument(R5900Context *ctx, int reg, uint32_t value)
        {
            ctx->r[reg] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(value))); // sign-extended, as MIPS does
        }

        // A call into the game from a wrapper of `wrapped`, as a generated call site makes it. False when the EE thread was
        // switched away at or inside it (a scheduler safe point): the wrapper must return at once (the thread resumes in
        // the callee, which then returns to the wrapper's caller: that frame's run of the wrapped function is left out).
        bool callGame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t function, uint32_t wrapped)
        {
            return runtime->dispatchGuestBranch(rdram, ctx, function, wrapped, getRegU32(ctx, 31),
                                                PS2Runtime::GuestBranchKind::DirectCall, "menu pointer");
        }

        // XUIElement_Update(a0 the element): for the scene that owns the hovered control, the control focused first as the
        // D-pad focuses it, then the element's update. Each call into the game may switch the EE thread away (the focus
        // setters play the move sound): the wrapper then returns at once and the next update goes on from where the game
        // got to (the focus taken, the hand-off still to make).
        void elementUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t element = getRegU32(ctx, 4);
            if (g_aim.scene != 0u && element == g_aim.scene && g_aim.control != 0u)
            {
                const __m128i a0 = ctx->r[4];
                const uint32_t transition = readWord(rdram, element + kSceneTransition);
                if (readWord(rdram, element + kSceneFocus) != g_aim.control && (transition < kTransitionFirst || transition > kTransitionLast))
                {
                    g_aim.handOff = true;
                    setArgument(ctx, 5, g_aim.control);
                    if (!callGame(rdram, ctx, runtime, kSceneSetFocus, kElementUpdate))
                        return;
                    ctx->r[4] = a0;
                }
                // Taken: the scene the pad goes to is told too, through its +0x134 (a virtual: the game's scenes' own).
                if (g_aim.handOff && readWord(rdram, element + kSceneFocus) == g_aim.control)
                {
                    g_aim.handOff = false;
                    const uint32_t manager = xuiManager(rdram);
                    const uint32_t current = manager != 0u ? readWord(rdram, manager + kXuiCurrentScene) : 0u;
                    const uint32_t vtable = isElement(rdram, current) ? readWord(rdram, current) : 0u;
                    const uint32_t setter = inRamRange(vtable, kSetFocusSlot + 4u) ? readWord(rdram, vtable + kSetFocusSlot) : 0u;
                    if (setter != 0u && readWord(rdram, current + kSceneFocus) != g_aim.control)
                    {
                        setArgument(ctx, 4, current);
                        setArgument(ctx, 5, g_aim.control);
                        if (!callGame(rdram, ctx, runtime, setter, kElementUpdate))
                            return;
                        ctx->r[4] = a0;
                    }
                }
            }
            ctx->pc = kElementUpdate;
            g_elementUpdate(rdram, ctx, runtime);
        }

        // The developer level list's update: the hovered row chosen before the list lays its rows out (no call into the
        // game: the update's own layout colours it), then the list's own update.
        void levelListUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t list = getRegU32(ctx, 4);
            if (g_aim.levelList != 0u && g_aim.levelList == list && g_aim.index < readWord(rdram, list + kLevelListCount))
                writeWord(rdram, list + kLevelListChosen, g_aim.index);
            ctx->pc = kLevelListUpdate;
            g_levelListUpdate(rdram, ctx, runtime);
        }

        // The developer level list the main menu shows now, or 0.
        uint32_t shownLevelList(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t top)
        {
            if (!g_levelListUpdate || topStateVtable(rdram) != kMainMenuStateVtable)
                return 0u;
            const uint32_t state = topState(rdram);
            const uint32_t background = inRamRange(state, kStateBackground + 4u) ? readWord(rdram, state + kStateBackground) : 0u;
            const uint32_t page = inRamRange(background, kBackgroundPage + 4u) ? readWord(rdram, background + kBackgroundPage) : 0u;
            if (!inRamRange(page, kLevelListBytes) || readWord(rdram, page) != kLevelListVtable || !shown(rdram, widgets, page, top))
                return 0u;
            return page;
        }

        // Its rows on screen (the layout shows only those), with their indices in the list.
        uint32_t levelListRows(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t top, uint32_t list,
                               uint32_t (&rows)[kMaxControls], uint32_t (&index)[kMaxControls])
        {
            const uint32_t first = readWord(rdram, list + kLevelListRows);
            const uint32_t total = readWord(rdram, list + kLevelListCount);
            uint32_t count = 0u;
            for (uint32_t i = 0u; i < total && count < kMaxControls && inRamRange(first, kLevelListRowBytes * (i + 1u)); ++i)
            {
                const uint32_t row = first + kLevelListRowBytes * i;
                if (!shown(rdram, widgets, row, top))
                    continue;
                rows[count] = row;
                index[count++] = i;
            }
            return count;
        }

        // The developers' menus of extras.cpp are older than XUI: a state with a list of its own, its rows widgets of the GUI.
        // The menu itself (state +0x60, a menu widget: its rows' count +0xCC and pointers +0xD0, the chosen one +0x124), its level
        // list and movie list (an array of rows at the state's +0x165C, the chosen one and the count beside it). They take up
        // and down only and draw the choice when they do.
        struct OldList
        {
            uint32_t count = 0u;
            uint32_t chosenAt = 0u; // the address of the chosen row's number
            uint32_t rows = 0u;
            bool pointers = false; // `rows` lists the rows' addresses, else the rows follow each other
        };
        constexpr uint32_t kDeveloperMenuVtable = 0x3C0FF0u;
        constexpr uint32_t kOldLevelListVtable = 0x3BF390u;
        constexpr uint32_t kMovieListVtable = 0x3BF1F0u;
        constexpr uint32_t kMovieListPointer = 0x3D9044u;
        constexpr uint32_t kOldRowBytes = 0x8Cu;
        constexpr uint32_t kOldStateBytes = 0x1690u;

        bool oldList(const uint8_t *rdram, OldList &list)
        {
            const uint32_t state = topState(rdram);
            if (!inRamRange(state, 0x190u))
                return false;
            switch (topStateVtable(rdram))
            {
            case kDeveloperMenuVtable:
                list = {readWord(rdram, state + 0x12Cu), state + 0x184u, state + 0x130u, true};
                break;
            case kOldLevelListVtable:
            case kMovieListVtable:
            {
                if (!inRamRange(state, kOldStateBytes))
                    return false;
                const bool movies = topStateVtable(rdram) == kMovieListVtable;
                const uint32_t movieList = readWord(rdram, kMovieListPointer);
                list = {movies ? (inRamRange(movieList, 4u) ? readWord(rdram, movieList) : 0u) : readWord(rdram, state + 0x1668u),
                        state + (movies ? 0x1664u : 0x166Cu), readWord(rdram, state + 0x165Cu), false};
                break;
            }
            default:
                return false;
            }
            return list.count != 0u && list.count <= kMaxControls;
        }

        uint32_t oldRow(const uint8_t *rdram, const OldList &list, uint32_t i)
        {
            const uint32_t row = list.pointers ? readWord(rdram, list.rows + 4u * i) : list.rows + kOldRowBytes * i;
            return inRamRange(row, kWidgetLayout.size) ? row : 0u;
        }

        // A widget's box on the picture (0..1): the extent of its corners. False without a matrix.
        bool pictureBox(const gui::Widgets &widgets, uint32_t widget, float width, float height, float (&box)[4])
        {
            gui::Affine world;
            if (!widgets.worldMatrix(widget, world))
                return false;
            const gui::Point size = widgets.size(widget);
            box[0] = box[1] = 1e9f;
            box[2] = box[3] = -1e9f;
            for (const gui::Point corner : {gui::Point{-0.5f, -0.5f}, gui::Point{0.5f, -0.5f}, gui::Point{-0.5f, 0.5f}, gui::Point{0.5f, 0.5f}})
            {
                const gui::Point p = world.apply({corner.x * size.x, corner.y * size.y});
                box[0] = std::min(box[0], p.x / width + 0.5f), box[2] = std::max(box[2], p.x / width + 0.5f);
                box[1] = std::min(box[1], p.y / height + 0.5f), box[3] = std::max(box[3], p.y / height + 0.5f);
            }
            return true;
        }

        // The prompt texts shown now: searched for in every scene shown under XUI's root (the menu's and those beside it).
        struct Prompts
        {
            static constexpr uint32_t kMax = 8u;
            uint32_t widget[kMax] = {};
            uint16_t button[kMax] = {};
            uint32_t count = 0u;
        };

        void findPrompts(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t top, uint32_t widget, uint32_t depth,
                         uint32_t &budget, Prompts &found)
        {
            if (depth >= kMaxDepth)
                return;
            const uint32_t end = widget + kWidgetLayout.children;
            for (uint32_t child = readWord(rdram, widget + kWidgetLayout.firstChild); child != 0u && child != end && budget != 0u;
                 child = readWord(rdram, child + kWidgetLayout.nextSibling), --budget)
            {
                if (!inRamRange(child, kWidgetLayout.size))
                    return;
                if ((readWord(rdram, child + kWidgetLayout.flags) & 1u) == 0u)
                    continue; // not drawn, nor anything under it
                bool prompt = false;
                for (const PromptText &text : kPromptTexts)
                    if (idIs(rdram, child, text.id))
                    {
                        prompt = true;
                        if (found.count < Prompts::kMax && shown(rdram, widgets, child, top))
                        {
                            found.widget[found.count] = child;
                            found.button[found.count++] = text.button;
                        }
                        break;
                    }
                if (!prompt)
                    findPrompts(rdram, widgets, top, child, depth + 1u, budget, found);
            }
        }

        Prompts shownPrompts(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t top)
        {
            Prompts found;
            const uint32_t manager = xuiManager(rdram);
            const uint32_t root = manager != 0u ? readWord(rdram, manager + kXuiRoot) : 0u;
            uint32_t budget = kMaxPromptSearch;
            if (inRamRange(root, kWidgetLayout.size))
                findPrompts(rdram, widgets, top, root, 0u, budget, found);
            return found;
        }

        // The menus: the game reads the menu map (its input mode 0), and not for the gadget combo's prompts (they read it
        // over gameplay), nor while a movie plays.
        bool inMenus(const uint8_t *rdram)
        {
            return inputMode(rdram) == kModeMenus && topStateVtable(rdram) != kComboSequenceStateVtable && !moviePlaying(rdram);
        }

        class Pointer
        {
        public:
            explicit Pointer(PS2Runtime &runtime) : m_runtime(runtime), m_log(menu_mouse::logging()) {}

            void frame()
            {
                uint8_t *rdram = m_runtime.memory().getRDRAM();
                if (!rdram)
                    return;
                const ps2x::pointer::Frame mouse = menu_mouse::poll();
                if (m_presence.track(mouse))
                    aimAt({});
                const gui::Widgets widgets(rdram, kWidgetLayout, nullptr, &xuiMatrix);
                if (OldList list; inMenus(rdram) && !mouse.hostUi && oldList(rdram, list))
                {
                    oldListFrame(rdram, widgets, mouse, list);
                    return;
                }
                m_oldTarget = -1;
                const uint32_t top = inMenus(rdram) && !mouse.hostUi ? xuiTop(rdram) : 0u;
                const Menu menu = top != 0u ? activeMenu(rdram, top, widgets) : Menu{};
                uint32_t controls[kMaxControls];
                uint32_t rowIndex[kMaxControls];
                uint32_t count = menu.focus != 0u ? reachableControls(rdram, menu.focus, controls) : 0u;
                // No control focused: the developer level list's rows, when it is the page shown.
                const uint32_t levelList = count == 0u && top != 0u ? shownLevelList(rdram, widgets, top) : 0u;
                if (levelList != 0u)
                    count = levelListRows(rdram, widgets, top, levelList, controls, rowIndex);
                // A menu with controls, or a message whose only choice is a prompt (CONFIRM, BACK).
                const Prompts prompts = top != 0u ? shownPrompts(rdram, widgets, top) : Prompts{};
                const bool known = count != 0u || prompts.count != 0u;
                // The top widget's space (XUI's frame): its origin at the frame's centre, the picture showing all of it.
                const float width = known ? readFloat(rdram, top + kWidgetLayout.width) : 0.0f;
                const float height = known ? readFloat(rdram, top + kWidgetLayout.height) : 0.0f;
                const gui::Point point{(mouse.x - 0.5f) * width, (mouse.y - 0.5f) * height};
                // The control under the cursor. Neighbouring buttons' boxes may overlap: of those under the cursor, the one
                // whose centre is nearest.
                int32_t hovered = -1;
                if (count != 0u && mouse.inside)
                {
                    float nearest = 0.0f;
                    for (uint32_t i = 0u; i < count; ++i)
                    {
                        gui::Point centre;
                        if (!shown(rdram, widgets, controls[i], top) || !widgets.inBox(controls[i], point, &centre))
                            continue;
                        const float distance = (centre.x - point.x) * (centre.x - point.x) + (centre.y - point.y) * (centre.y - point.y);
                        if (hovered < 0 || distance < nearest)
                        {
                            hovered = static_cast<int32_t>(i);
                            nearest = distance;
                        }
                    }
                }
                const uint32_t scene = count != 0u && levelList == 0u ? menu.owner : 0u;
                if (m_log && count == 0u && m_lastScene != 0u)
                {
                    const uint32_t manager = xuiManager(rdram);
                    const uint32_t current = manager != 0u ? readWord(rdram, manager + kXuiCurrentScene) : 0u;
                    const uint32_t focus = isElement(rdram, current) ? readWord(rdram, current + kSceneFocus) : 0u;
                    std::fprintf(stderr, "[menus] no menu now: input mode %u, top %08x, current scene %08x (class %08x, drawn %d), its focus %08x "
                                         "(class %08x, \"%s\"), the menu's owner %08x focus %08x\n",
                                 inputMode(rdram), top, current, xuiClass(rdram, current), top != 0u && widgets.drawn(current, top) ? 1 : 0,
                                 focus, xuiClass(rdram, focus), idText(rdram, focus).text, menu.owner, menu.focus);
                }
                // Listed when the menu (or the prompts) appear and again once settled (menus slide or swing in).
                const uint32_t listed = scene != 0u ? scene : levelList != 0u ? levelList : prompts.widget[0];
                m_sceneVblanks = listed != m_lastListed ? 0u : m_sceneVblanks + 1u;
                if (m_log && known && (listed != m_lastListed || m_sceneVblanks == kSettledVblanks) && width > 0.0f && height > 0.0f)
                    logControls(rdram, widgets, top, width, height, menu, levelList, controls, rowIndex, count, prompts,
                                m_sceneVblanks == kSettledVblanks);
                m_lastListed = listed;
                if (count == 0u || g_aim.scene != scene || g_aim.levelList != levelList)
                    aimAt({});
                // Moving onto another control aims the focus there (moving off every one leaves it as it is).
                Aim over;
                if (hovered >= 0)
                {
                    over.scene = scene;
                    over.control = controls[hovered];
                    over.levelList = levelList;
                    over.index = levelList != 0u ? rowIndex[hovered] : 0u;
                }
                if (mouse.moved && hovered >= 0 && over.control != g_aim.control)
                    aimAt(over);
                for (uint32_t i = 0u; known && i < mouse.presses[ps2x::pointer::Left]; ++i)
                {
                    m_presence.clicked();
                    if (hovered < 0)
                    {
                        clickPrompt(rdram, widgets, prompts, point); // else a click on nothing does nothing
                        continue;
                    }
                    Aim click = over;
                    click.action = Action::Confirm;
                    aimAt(click);
                    if (m_log)
                        std::fprintf(stderr, "[menus] click on %s %08x of %08x\n", levelList != 0u ? "row" : "control", controls[hovered],
                                     scene | levelList);
                }
                // Focused, and the scene the pad goes to told (else a Cross could still reach the control focused before);
                // a level list's row chosen.
                const bool reached = g_aim.levelList != 0u
                                         ? readWord(rdram, g_aim.levelList + kLevelListChosen) == g_aim.index
                                         : g_aim.scene != 0u && readWord(rdram, g_aim.scene + kSceneFocus) == g_aim.control && !g_aim.handOff;
                if (m_log && reached && !m_reachedLogged)
                    std::fprintf(stderr, "[menus] control %08x focused after %u vblank(s); the current scene's focus %08x\n", g_aim.control,
                                 g_aimVblanks, readWord(rdram, menu.current + kSceneFocus));
                m_reachedLogged = reached;
                if (reached)
                    act();
                // An aim the game never took (a control that cannot take the focus now) is dropped after a while.
                if ((g_aim.scene | g_aim.levelList) != 0u && ++g_aimVblanks > kMaxAimVblanks)
                {
                    if (m_log && g_aim.action != Action::Select)
                        std::fprintf(stderr, "[menus] click on %08x dropped after %u vblank(s)\n", g_aim.control, g_aimVblanks);
                    aimAt({});
                }
                const uint32_t hoveredWidget = hovered < 0 ? 0u : controls[hovered];
                if (m_log && ((scene | levelList) != m_lastScene || hoveredWidget != m_lastHovered))
                    std::fprintf(stderr, "[menus] cursor %.3f,%.3f%s over %s %08x \"%s\" of %08x (%u, state %08x)\n", mouse.x, mouse.y,
                                 mouse.inside ? "" : " (off the picture)", levelList != 0u ? "row" : "control", hoveredWidget,
                                 idText(rdram, hoveredWidget).text, scene | levelList, count, topStateVtable(rdram));
                m_lastScene = scene | levelList;
                m_lastHovered = hoveredWidget;
                // Shown over a menu the hook knows; the left button's own binding held back there (a click).
                m_presence.show(known, ps2x::pointer::kBindLeft, m_log);
            }

        private:
            void aimAt(const Aim &aim) { setAim(aim); }

            // The developers' menus: the row under the mouse chosen with the game's own up and down, a click one Cross once it is.
            void oldListFrame(uint8_t *rdram, const gui::Widgets &widgets, const ps2x::pointer::Frame &mouse, const OldList &list)
            {
                int32_t hovered = -1;
                for (uint32_t i = 0u; i < list.count && hovered < 0 && mouse.inside; ++i)
                {
                    const uint32_t row = oldRow(rdram, list, i);
                    uint32_t top = row;
                    for (uint32_t depth = 0u; top != 0u && depth < kMaxDepth && readWord(rdram, top + kWidgetLayout.parent) != 0u; ++depth)
                        top = readWord(rdram, top + kWidgetLayout.parent);
                    if (top == 0u || !inRamRange(top, kWidgetLayout.size) || !widgets.drawn(row, top))
                        continue;
                    const gui::Point point{(mouse.x - 0.5f) * readFloat(rdram, top + kWidgetLayout.width),
                                           (mouse.y - 0.5f) * readFloat(rdram, top + kWidgetLayout.height)};
                    if (widgets.inBox(row, point))
                        hovered = static_cast<int32_t>(i);
                }
                if (m_log && hovered != m_oldHovered)
                    std::fprintf(stderr, "[menus] cursor %.3f,%.3f over row %d of %u (row %u chosen)\n", mouse.x, mouse.y, hovered, list.count,
                                 readWord(rdram, list.chosenAt));
                m_oldHovered = hovered;
                if (!m_presence.mouseInUse())
                    m_oldTarget = -1;
                if (mouse.moved && hovered >= 0 && hovered != m_oldTarget)
                    steerOldList(hovered, false);
                for (uint32_t i = 0u; i < mouse.presses[ps2x::pointer::Left]; ++i)
                {
                    m_presence.clicked();
                    if (hovered >= 0)
                        steerOldList(hovered, true);
                }
                if (m_oldTarget >= 0 && ps2x::pointer::pendingPadPresses() == 0u)
                {
                    const uint32_t target = static_cast<uint32_t>(m_oldTarget);
                    const uint32_t chosen = readWord(rdram, list.chosenAt);
                    if (chosen == target || target >= list.count || ++m_oldTries > kMaxOldTries)
                    {
                        if (chosen == target && m_oldClick)
                            ps2x::pointer::pressPadButtons(kPadCross);
                        m_oldTarget = -1;
                    }
                    else
                    {
                        // The long lists are taken next to the row first: one press, whatever the distance.
                        const bool down = list.pointers ? target > chosen : target != 0u;
                        if (!list.pointers)
                            writeWord(rdram, list.chosenAt, down ? target - 1u : 1u);
                        ps2x::pointer::pressPadButtons(down ? kPadDown : kPadUp);
                    }
                }
                m_presence.show(true, ps2x::pointer::kBindLeft, m_log);
            }

            void steerOldList(int32_t row, bool click)
            {
                m_oldTarget = row;
                m_oldClick = click;
                m_oldTries = 0u;
            }

            // Once the aim's control is focused: what the click asked for, through the pad.
            void act()
            {
                if (ps2x::pointer::pendingPadPresses() != 0u)
                    return; // the previous press still plays
                if (g_aim.action == Action::Select)
                    return;
                ps2x::pointer::pressPadButtons(kPadCross);
                if (m_log)
                    std::fprintf(stderr, "[menus] Cross on %08x after %u vblank(s)\n", g_aim.control, g_aimVblanks);
                g_aim.action = Action::Select;
                g_aimVblanks = 0u;
            }

            // A click on a prompt text shown gives its button.
            void clickPrompt(const uint8_t *rdram, const gui::Widgets &widgets, const Prompts &prompts, gui::Point point)
            {
                for (uint32_t i = 0u; i < prompts.count; ++i)
                    if (widgets.inBox(prompts.widget[i], point))
                    {
                        if (ps2x::pointer::pendingPadPresses() == 0u)
                            ps2x::pointer::pressPadButtons(prompts.button[i]);
                        if (m_log)
                            std::fprintf(stderr, "[menus] click on the prompt %08x \"%s\": button %04x\n", prompts.widget[i],
                                         idText(rdram, prompts.widget[i]).text, prompts.button[i]);
                        return;
                    }
            }

            // REUNITE_MENU_POINTER_LOG: a new menu's controls and prompts, each with its centre on the picture (0..1), for
            // tests that aim at them; once it has settled, the current scene's whole tree too (what its controls are made of).
            static void logControls(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t top, float width, float height,
                                    const Menu &menu, uint32_t levelList, const uint32_t *controls, const uint32_t *rowIndex,
                                    uint32_t count, const Prompts &prompts, bool tree)
            {
                if (levelList != 0u)
                    std::fprintf(stderr, "[menus] level list %08x (%u rows, row %u chosen), its rows on screen:\n", levelList,
                                 readWord(rdram, levelList + kLevelListCount), readWord(rdram, levelList + kLevelListChosen));
                else
                    std::fprintf(stderr, "[menus] XUI scene %08x (class %08x, \"%s\"), the pad's scene %08x (\"%s\"):\n", menu.owner,
                                 readWord(rdram, menu.owner + kWidgetLayout.vtable), idText(rdram, menu.owner).text, menu.current,
                                 idText(rdram, menu.current).text);
                for (uint32_t i = 0u; i < count; ++i)
                {
                    float box[4];
                    if (!pictureBox(widgets, controls[i], width, height, box))
                        continue;
                    const bool current = levelList != 0u ? rowIndex[i] == readWord(rdram, levelList + kLevelListChosen)
                                                         : controls[i] == menu.focus;
                    std::fprintf(stderr, "[menus]   %u: %08x (class %08x, \"%s\") at %.3f,%.3f, x %.3f..%.3f, y %.3f..%.3f%s%s\n",
                                 levelList != 0u ? rowIndex[i] : i, controls[i], readWord(rdram, controls[i] + kWidgetLayout.vtable),
                                 idText(rdram, controls[i]).text, 0.5f * (box[0] + box[2]), 0.5f * (box[1] + box[3]), box[0], box[2],
                                 box[1], box[3], shown(rdram, widgets, controls[i], top) ? "" : " (not drawn)", current ? " (current)" : "");
                }
                for (uint32_t i = 0u; i < prompts.count; ++i)
                {
                    float box[4];
                    if (pictureBox(widgets, prompts.widget[i], width, height, box))
                        std::fprintf(stderr, "[menus]   prompt %08x \"%s\" (button %04x) at %.3f,%.3f\n", prompts.widget[i],
                                     idText(rdram, prompts.widget[i]).text, prompts.button[i], 0.5f * (box[0] + box[2]), 0.5f * (box[1] + box[3]));
                }
                if (tree && menu.current != 0u)
                {
                    std::fprintf(stderr, "[menus] the scene %08x's tree:\n", menu.current);
                    uint32_t budget = kMaxTreeWidgets;
                    logTree(rdram, widgets, top, width, height, menu.current, 0u, budget);
                }
            }

            struct IdText
            {
                char text[33] = {};
            };

            // An element's XUI id (+0x5C, a UTF-16 string), in ASCII.
            static IdText idText(const uint8_t *rdram, uint32_t element)
            {
                IdText id;
                const uint32_t text = isElement(rdram, element) ? readWord(rdram, element + kElementId) : 0u;
                for (uint32_t i = 0u; text != 0u && i + 1u < sizeof(id.text) && inRamRange(text, 2u * i + 2u); ++i)
                {
                    const uint16_t c = readHalf(rdram, text + 2u * i);
                    if (c == 0u)
                        break;
                    id.text[i] = c >= 0x20u && c < 0x7Fu ? static_cast<char>(c) : '?';
                }
                return id;
            }

            static void logTree(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t top, float width, float height,
                                uint32_t widget, uint32_t depth, uint32_t &budget)
            {
                if (depth >= kMaxDepth)
                    return;
                const uint32_t end = widget + kWidgetLayout.children;
                for (uint32_t child = readWord(rdram, widget + kWidgetLayout.firstChild); child != 0u && child != end && budget != 0u;
                     child = readWord(rdram, child + kWidgetLayout.nextSibling))
                {
                    --budget;
                    if (!inRamRange(child, kWidgetLayout.size))
                        return;
                    float box[4] = {};
                    const bool placed = pictureBox(widgets, child, width, height, box);
                    std::fprintf(stderr, "[menus]   %*s%08x class %08x \"%s\", x %.3f..%.3f, y %.3f..%.3f%s\n", static_cast<int>(2u * depth),
                                 "", child, readWord(rdram, child + kWidgetLayout.vtable), idText(rdram, child).text, placed ? box[0] : 0.0f,
                                 placed ? box[2] : 0.0f, placed ? box[1] : 0.0f, placed ? box[3] : 0.0f,
                                 widgets.drawn(child, top) ? "" : " (not drawn)");
                    logTree(rdram, widgets, top, width, height, child, depth + 1u, budget);
                }
            }

            static constexpr uint32_t kMaxTreeWidgets = 600u;
            static constexpr uint32_t kSettledVblanks = 90u;
            PS2Runtime &m_runtime;
            const bool m_log;
            menu_mouse::Presence m_presence;
            uint32_t m_sceneVblanks = 0u;
            uint32_t m_lastListed = 0u;
            uint32_t m_lastScene = 0u;
            uint32_t m_lastHovered = 0u;
            bool m_reachedLogged = false;
            static constexpr uint32_t kMaxOldTries = 12u;
            int32_t m_oldTarget = -1; // the developers' menus: the row to choose
            int32_t m_oldHovered = -1;
            bool m_oldClick = false;
            uint32_t m_oldTries = 0u;
        };
    }

    void installMenuPointer(PS2Runtime &runtime)
    {
        if (!menu_mouse::enabled())
        {
            std::fprintf(stderr, "[menus] mouse pointer off (REUNITE_MENU_POINTER=0)\n");
            return;
        }
        g_elementUpdate = runtime.lookupFunction(kElementUpdate);
        if (!g_elementUpdate || !runtime.replaceFunction(kElementUpdate, &elementUpdate))
        {
            std::fprintf(stderr, "[menus] XUIElement_Update 0x%x is not in the recompiled code: mouse pointer off\n", kElementUpdate);
            return;
        }
        g_levelListUpdate = runtime.lookupFunction(kLevelListUpdate);
        if (!g_levelListUpdate || !runtime.replaceFunction(kLevelListUpdate, &levelListUpdate))
        {
            g_levelListUpdate = nullptr;
            std::fprintf(stderr, "[menus] the developer level list's update 0x%x is not in the recompiled code: the mouse does not choose there\n",
                         kLevelListUpdate);
        }
        ps2x::pointer::setCursorHidden(true);
        static Pointer pointer(runtime);
        ps2x::pnach::addFrameHook([]() { pointer.frame(); });
        std::fprintf(stderr, "[menus] mouse pointer on: hovering a button picks it out, a click presses it\n");
    }
}
