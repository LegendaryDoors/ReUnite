// The mouse in Nicktoons: Attack of the Toybots' menus (src/menu_mouse.h, "Game
// layer: the mouse in the menus"). Three kinds of menu:
// - The menus, the options pages, the character selects and the pause menu are XUI scenes, steered by focus: the
//   D-pad moves it along each control's navigation targets, Cross presses the focused control. The controls the mouse
//   can point at are the scene's focused one and those its navigation reaches; hovering one (or a chooser's arrow)
//   focuses it through the scene's own XUIScene_SetFocus (its focus animations play as for the D-pad). A left click
//   then does what the pad would: one Cross on a button or a character, one Left or Right on a chooser's arrow or an
//   option's half, Left or Right presses until a slider's bar ends at the cursor (also while dragged); a click on a
//   page's prompt text (BACK, CONFIRM) gives its button.
// - The memory card questions are the engine's menu list in the GUI tree (Battle for Volcano Island's): hovering an entry
//   selects it as the list's up and down do; a click gives one Cross.
// - The developer level list is the engine's older GUI: hovering a row chooses it as the list's up and down do; a click
//   gives one Cross.
// A click elsewhere does nothing.
#include "game_options.h"

#include "game_state.h"
#include "gui_widget.h"
#include "mech_aim.h"
#include "menu_mouse.h"
#include "ps2_runtime.h"
#include "runtime/ps2_pnach.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string_view>
#include <utility>

namespace reunite::toybots
{
    namespace
    {
        using guest::inRamRange;
        using guest::readFloat;
        using guest::readHalf;
        using guest::readWord;
        using guest::writeWord;

        // XUIElement_Update 0x2B9138 (vtable +0x10 of every XUI element, the scenes' included: the menu scenes' vtable
        // 0x37CA90 and TXUIScene's 0x3A0DF8 both hold it) rebuilds an element's matrix when it is dirty. Wrapped: when the
        // scene the mouse steers updates, the hovered control is focused first. XUIScene_SetFocus 0x2B4198 (a0 the scene,
        // a1 the control; a TXUIScene vtable slot): does nothing while the scene moves in or out (+0x9C 4 or 6), for a
        // control already focused or one that is not a control able to take focus (class 0x3F5D50, vtable +0x98); else the
        // old focus gets state 0 and the new one state 1 (vtable +0xEC: the Normal and Focus animations) and +0x144 the
        // control.
        constexpr uint32_t kElementUpdate = 0x2B9138u;
        constexpr uint32_t kSceneSetFocus = 0x2B4198u;

        // The XUI controls a click does more than press:
        // - XuiSlider (vtable 0x3A1198, 0x318 bytes; the volume bars): its value +0x2EC between +0x2F0 and +0x2F4 in
        //   steps of +0x2F8, vertical when +0x304 is 1; left and right step a horizontal one (0x2B5FC8, clamped). It shows
        //   the value through its visual's SliderBody, whose timeline it sets to the value's fraction of the range
        //   (0x2B5F00, only while its state +0x9C is 0 or 2: at rest or focused; while its focus animation plays the
        //   visual is the animation's): +0x310 SliderBody, +0x314 its first child, the part whose left edge is where the bar
        //   ends (the volume's arrow head). Where that edge stands for each value is the visual's timeline, so the mouse
        //   presses left or right until the edge is as near the cursor as a step allows, measuring a step's distance as it
        //   goes.
        // - The choosers (AXUIChooser, on XuiList; the game's kinds have vtables of their own): the list's left and right
        //   change the value; its scroll ends (XuiScrollEnd, vtable 0x3A0F98) are the arrows on either side, outside the
        //   chooser's box. A click on an arrow is one Left or Right. A click on the value: on the options pages' choosers,
        //   where Cross keeps the page and closes it, one Left or Right by the half clicked; elsewhere (the character and
        //   mech selects: the choice) one Cross.
        constexpr uint32_t kSliderClass = 0x3A1198u;
        constexpr uint32_t kSliderValue = 0x2ECu;
        constexpr uint32_t kSliderMin = 0x2F0u;
        constexpr uint32_t kSliderMax = 0x2F4u;
        constexpr uint32_t kSliderStep = 0x2F8u;
        constexpr uint32_t kSliderVertical = 0x304u;
        constexpr uint32_t kSliderBarEnd = 0x314u;
        constexpr uint32_t kSliderBytes = 0x318u;
        constexpr uint32_t kControlState = 0x9Cu;
        constexpr uint32_t kScrollEndClass = 0x3A0F98u;
        // AXUISubtitlesChooser, AXUIControllerSchemeChooser, AXUIVibrationChooser, AXUISoundModeChooser.
        constexpr uint32_t kOptionChoosers[] = {0x37D038u, 0x375E28u, 0x37D350u, 0x37CEB0u};

        // The pad (libpad's bits): the menus' OK (action 1 of the menu map) and back, the D-pad's left and right.
        constexpr uint16_t kPadCross = 0x4000u;
        constexpr uint16_t kPadTriangle = 0x1000u;
        constexpr uint16_t kPadLeft = 0x80u;
        constexpr uint16_t kPadRight = 0x20u;

        // The prompt texts at a page's foot (XuiText, by their XUI ids): a click gives their button.
        struct PromptText
        {
            std::u16string_view id;
            uint16_t button;
        };
        constexpr PromptText kPromptTexts[] = {
            {u"BackPromptText", kPadTriangle}, {u"SavePromptText", kPadCross}, {u"ConfirmText", kPadCross},
            {u"BackLevelText", kPadTriangle},  {u"EnterLevelText", kPadCross},
        };
        constexpr uint32_t kElementId = 0x5Cu; // an XUI element's id, a UTF-16 string

        // The menu list (Volcano's, at other addresses): a widget in the GUI tree whose entries are widgets too. Two
        // classes share its update 0x168EF0: vtables 0x37E068 and 0x37E950. +0xC8 non-zero: it takes input; +0xDC the
        // number of entries, +0xE0 one word per entry; +0x134 the selected entry; at rest when 0x169F60 says so (+0x148 ==
        // 1: +0x25C == 3; else +0x25C 0 or 3). MenuList_HandleUpDown 0x1696D0 (f12 the time step, a0 the list; called by
        // the update) moves the selection on the menu map's up and down (actions 2, 3) when the list takes input and is at
        // rest, skipping entries whose +0xC8 is 0, then MenuList_RefreshHighlight 0x1695D0(list) lights the selected entry
        // and unlights the others (0x1694B8). The GUI tree's root: *(0x3ABE4C) + 4.
        constexpr uint32_t kMenuListVtables[] = {0x37E068u, 0x37E950u};
        constexpr uint32_t kListTakesInput = 0xC8u;
        constexpr uint32_t kListCount = 0xDCu;
        constexpr uint32_t kListEntries = 0xE0u;
        constexpr uint32_t kListMaxEntries = 21u;
        constexpr uint32_t kListSelected = 0x134u;
        constexpr uint32_t kListMode = 0x148u;
        constexpr uint32_t kListPhase = 0x25Cu;
        constexpr uint32_t kListSize = 0x264u;
        constexpr uint32_t kEntrySelectable = 0xC8u;
        constexpr uint32_t kHandleUpDown = 0x1696D0u;
        constexpr uint32_t kRefreshHighlight = 0x1695D0u;
        constexpr uint32_t kGuiContextPointer = 0x3ABE4Cu;
        constexpr uint32_t kGuiRoot = 0x04u;

        // The developer level list (ADebugLevelSelectState, vtable 0x372C70, 0x1660 bytes "The
        // developer level select"): one text widget of the older GUI per row (0x84 bytes each from *(+0x1620), +0x162C of
        // them) under its box (+0x5C, in the GUI tree), shown (flags bit 0) for the rows in the box; +0x1630 the chosen row.
        // Its update 0x149468 (a0 the state, f12 the time step) moves the choice on up and down, then lays the rows out
        // again with 0x149678(state) (the rows from the first visible one, +0x1634, shown, the chosen one coloured); Cross
        // takes the chosen row. Wrapped: a hovered row shown is chosen first, then laid out as the update's moves do.
        constexpr uint32_t kLevelListVtable = 0x372C70u;
        constexpr uint32_t kLevelListBytes = 0x1660u;
        constexpr uint32_t kLevelListRows = 0x1620u;
        constexpr uint32_t kLevelListRowBytes = 0x84u;
        constexpr uint32_t kLevelListCount = 0x162Cu;
        constexpr uint32_t kLevelListChosen = 0x1630u;
        constexpr uint32_t kLevelListUpdate = 0x149468u;
        constexpr uint32_t kLevelListLayout = 0x149678u;

        constexpr uint32_t kNavTargets = 4u;
        constexpr uint32_t kMaxControls = 48u;
        constexpr uint32_t kMaxDepth = 16u;
        constexpr uint32_t kMaxWidgets = 4096u;
        constexpr uint32_t kMaxAimVblanks = 120u;
        constexpr uint32_t kMaxValueVblanks = 600u; // a slider's ten steps take about 150
        constexpr uint32_t kStepPressVblanks = 4u;
        // A slider's steps: the menus run at 30 frames a second (two vblanks a frame), so a press of two vblanks and as
        // long a release is one step the game sees; the bar then follows a drag at about ten steps a second.
        constexpr uint32_t kSliderPressVblanks = 2u;

        // What a click asks for once its control is focused, its entry selected or its row chosen.
        enum class Action
        {
            Select,  // a hover: the focus or selection only
            Confirm, // one Cross
            Left,    // one Left
            Right,   // one Right
            Value    // Left or Right presses until the slider's bar ends nearest the cursor
        };

        // What the mouse steers to (EE thread only: the frame hook sets it, the wrappers apply it). An XUI scene's control
        // to focus, a menu list's entry to select, or the developer list's row to choose.
        struct Aim
        {
            uint32_t scene = 0u;
            uint32_t control = 0u;
            uint32_t list = 0u;
            uint32_t levelList = 0u;
            uint32_t index = 0u;
            Action action = Action::Select;
            float target = 0.0f; // Value: the cursor's x on the picture (0..1)
        };
        Aim g_aim;
        uint32_t g_aimVblanks = 0u;
        PS2Runtime::RecompiledFunction g_elementUpdate = nullptr;
        PS2Runtime::RecompiledFunction g_handleUpDown = nullptr;
        PS2Runtime::RecompiledFunction g_levelListUpdate = nullptr;

        void setAim(const Aim &aim)
        {
            g_aim = aim;
            g_aimVblanks = 0u;
        }

        uint32_t xuiRoot(const uint8_t *rdram)
        {
            const uint32_t manager = readWord(rdram, kXuiManagerPointer);
            if (!inRamRange(manager, kXuiRoot + 4u))
                return 0u;
            const uint32_t root = readWord(rdram, manager + kXuiRoot);
            return inRamRange(root, kWidgetLayout.size) ? root : 0u;
        }

        // XUI's top widget: the XUI root's last parent (the 640x448 frame, centred, no parent of its own).
        uint32_t xuiTop(const uint8_t *rdram)
        {
            uint32_t widget = xuiRoot(rdram);
            for (uint32_t depth = 0u; depth < kMaxDepth && inRamRange(widget, kWidgetLayout.size); ++depth)
            {
                const uint32_t parent = readWord(rdram, widget + kWidgetLayout.parent);
                if (parent == 0u)
                    return widget;
                widget = parent;
            }
            return 0u;
        }

        // The scene the player is steering: the XUI root's children are the scenes (a scene stays there hidden, its drawn
        // flag clear, while a question of the GUI tree is up; the manager's current scene, +0x13C, still names it), and the
        // one in use is the last drawn whose focused control is one of its own widgets. 0 when none has a focus (the
        // title, the messages without a choice).
        uint32_t activeScene(const uint8_t *rdram)
        {
            const uint32_t root = xuiRoot(rdram);
            if (root == 0u)
                return 0u;
            uint32_t active = 0u;
            uint32_t budget = 64u;
            const uint32_t end = root + kWidgetLayout.children;
            for (uint32_t scene = readWord(rdram, root + kWidgetLayout.firstChild); scene != 0u && scene != end && budget != 0u;
                 scene = readWord(rdram, scene + kWidgetLayout.nextSibling), --budget)
            {
                if (!inRamRange(scene, kSceneFocus + 4u))
                    break;
                if ((readWord(rdram, scene + kWidgetLayout.flags) & 1u) == 0u)
                    continue;
                const uint32_t focus = readWord(rdram, scene + kSceneFocus);
                if (focus == 0u || !inRamRange(focus, kControlNavTargets + 4u * kNavTargets))
                    continue;
                uint32_t parent = readWord(rdram, focus + kWidgetLayout.parent);
                for (uint32_t depth = 0u; depth < kMaxDepth && parent != 0u && parent != scene && inRamRange(parent, kWidgetLayout.size); ++depth)
                    parent = readWord(rdram, parent + kWidgetLayout.parent);
                if (parent == scene)
                    active = scene;
            }
            return active;
        }

        // The scene's focused control and every control its navigation reaches (breadth first).
        uint32_t reachableControls(const uint8_t *rdram, uint32_t scene, uint32_t (&out)[kMaxControls])
        {
            uint32_t count = 0u;
            const uint32_t focus = readWord(rdram, scene + kSceneFocus);
            if (focus == 0u || !inRamRange(focus, kControlNavTargets + 4u * kNavTargets))
                return 0u;
            out[count++] = focus;
            for (uint32_t i = 0u; i < count; ++i)
                for (uint32_t d = 0u; d < kNavTargets; ++d)
                {
                    const uint32_t target = readWord(rdram, out[i] + kControlNavTargets + 4u * d);
                    if (target == 0u || !inRamRange(target, kControlNavTargets + 4u * kNavTargets))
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
            const uint32_t text = inRamRange(element, kElementId + 4u) ? readWord(rdram, element + kElementId) : 0u;
            if (text == 0u || !inRamRange(text, 2u * static_cast<uint32_t>(id.size()) + 2u))
                return false;
            for (size_t i = 0u; i < id.size(); ++i)
                if (readHalf(rdram, text + 2u * static_cast<uint32_t>(i)) != id[i])
                    return false;
            return readHalf(rdram, text + 2u * static_cast<uint32_t>(id.size())) == 0u;
        }

        // A control's scroll ends (its chooser's arrows), the left one first; 0s when it has none.
        void scrollEnds(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t control, uint32_t (&ends)[2])
        {
            ends[0] = ends[1] = 0u;
            uint32_t found = 0u;
            // The chooser's visual, then its children: two levels down.
            const uint32_t end = control + kWidgetLayout.children;
            for (uint32_t visual = readWord(rdram, control + kWidgetLayout.firstChild); visual != 0u && visual != end && found < 2u;
                 visual = readWord(rdram, visual + kWidgetLayout.nextSibling))
            {
                if (!inRamRange(visual, kWidgetLayout.size))
                    return;
                const uint32_t visualEnd = visual + kWidgetLayout.children;
                uint32_t budget = 32u;
                for (uint32_t child = readWord(rdram, visual + kWidgetLayout.firstChild);
                     child != 0u && child != visualEnd && found < 2u && budget != 0u; child = readWord(rdram, child + kWidgetLayout.nextSibling), --budget)
                {
                    if (!inRamRange(child, kWidgetLayout.size))
                        return;
                    if (readWord(rdram, child + kWidgetLayout.vtable) == kScrollEndClass)
                        ends[found++] = child;
                }
            }
            // Ordered by their places (the mech select's right arrow sits left of its chooser's centre).
            gui::Affine a, b;
            if (found == 2u && widgets.worldMatrix(ends[0], a) && widgets.worldMatrix(ends[1], b) &&
                a.apply({0.0f, 0.0f}).x > b.apply({0.0f, 0.0f}).x)
                std::swap(ends[0], ends[1]);
            if (found < 2u)
                ends[0] = ends[1] = 0u;
        }

        bool isOptionChooser(const uint8_t *rdram, uint32_t control)
        {
            const uint32_t vtable = readWord(rdram, control + kWidgetLayout.vtable);
            return std::find(std::begin(kOptionChoosers), std::end(kOptionChoosers), vtable) != std::end(kOptionChoosers);
        }

        bool isSlider(const uint8_t *rdram, uint32_t control)
        {
            return inRamRange(control, kSliderBytes) && readWord(rdram, control + kWidgetLayout.vtable) == kSliderClass &&
                   readWord(rdram, control + kSliderVertical) == 0u;
        }

        uint32_t guiRoot(const uint8_t *rdram)
        {
            const uint32_t context = readWord(rdram, kGuiContextPointer);
            const uint32_t root = context == 0u || !inRamRange(context, kGuiRoot + 4u) ? 0u : readWord(rdram, context + kGuiRoot);
            return inRamRange(root, kWidgetLayout.size) ? root : 0u;
        }

        bool isMenuList(const uint8_t *rdram, uint32_t widget)
        {
            const uint32_t vtable = readWord(rdram, widget + kWidgetLayout.vtable);
            for (const uint32_t list : kMenuListVtables)
                if (vtable == list)
                    return inRamRange(widget, kListSize);
            return false;
        }

        // The last drawn menu list that takes input and has entries under `widget`. (An empty one stays in the GUI tree in
        // the developer level list and in levels, the pause menu's XUI scene over it: not a menu.)
        void findList(const uint8_t *rdram, uint32_t widget, uint32_t depth, uint32_t &budget, uint32_t &found)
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
                if ((readWord(rdram, child + kWidgetLayout.flags) & 1u) == 0u)
                    continue; // not drawn, nor anything under it
                if (isMenuList(rdram, child) && readWord(rdram, child + kListTakesInput) != 0u && readWord(rdram, child + kListCount) != 0u)
                    found = child;
                findList(rdram, child, depth + 1u, budget, found);
            }
        }

        bool listAtRest(const uint8_t *rdram, uint32_t list)
        {
            const uint32_t phase = readWord(rdram, list + kListPhase);
            return readWord(rdram, list + kListMode) == 1u ? phase == 3u : phase == 3u || phase == 0u;
        }

        uint32_t listEntry(const uint8_t *rdram, uint32_t list, uint32_t index)
        {
            return index < readWord(rdram, list + kListCount) && index < kListMaxEntries ? readWord(rdram, list + kListEntries + 4u * index)
                                                                                         : 0u;
        }

        uint32_t levelRow(const uint8_t *rdram, uint32_t state, uint32_t row)
        {
            const uint32_t rows = readWord(rdram, state + kLevelListRows);
            return row < readWord(rdram, state + kLevelListCount) && inRamRange(rows, kLevelListRowBytes * (row + 1u))
                       ? rows + kLevelListRowBytes * row
                       : 0u;
        }

        // An XUI element's matrix as drawn. XUIElement_Update stores T(position) R S (+0x68/+0x6C, the rotation +0x88, the
        // scale +0x70/+0x74) and hands its pivot (+0x60/+0x64) to the renderer: the element turns and scales about it,
        // T(position) T(pivot) R S T(-pivot). XUI's top widget has no parent and is a plain widget (no pivot).
        constexpr uint32_t kElementPivot = 0x60u;

        void xuiMatrix(const uint8_t *rdram, uint32_t widget, gui::Affine &own)
        {
            if (readWord(rdram, widget + kWidgetLayout.parent) == 0u || !inRamRange(widget, kElementPivot + 8u))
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

        // XUIElement_Update(a0 the element): for the scene the mouse steers, the hovered control focused first, as the
        // scene's own SetFocus makes it, then the element's update.
        void elementUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t element = getRegU32(ctx, 4);
            if (g_aim.scene != 0u && element == g_aim.scene && g_aim.control != 0u &&
                readWord(rdram, element + kSceneFocus) != g_aim.control)
            {
                const uint32_t transition = readWord(rdram, element + kSceneTransition);
                if (transition != 4u && transition != 6u)
                {
                    const __m128i a0 = ctx->r[4];
                    setArgument(ctx, 5, g_aim.control);
                    if (!callGame(rdram, ctx, runtime, kSceneSetFocus, kElementUpdate))
                        return;
                    ctx->r[4] = a0;
                }
            }
            ctx->pc = kElementUpdate;
            g_elementUpdate(rdram, ctx, runtime);
        }

        // MenuList_HandleUpDown(f12 the time step, a0 the list): the hover's selection first, as an up or down press would
        // make it, then the game's own handling of the pad.
        void handleUpDown(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t list = getRegU32(ctx, 4);
            if (g_aim.list != 0u && g_aim.list == list && readWord(rdram, list + kListTakesInput) != 0u && listAtRest(rdram, list) &&
                readWord(rdram, list + kListSelected) != g_aim.index)
            {
                const uint32_t entry = listEntry(rdram, list, g_aim.index);
                if (entry != 0u && inRamRange(entry, kEntrySelectable + 4u) && readWord(rdram, entry + kEntrySelectable) != 0u)
                {
                    const __m128i a0 = ctx->r[4];
                    const float f12 = ctx->f[12];
                    writeWord(rdram, list + kListSelected, g_aim.index);
                    if (!callGame(rdram, ctx, runtime, kRefreshHighlight, kHandleUpDown))
                        return;
                    ctx->r[4] = a0;
                    ctx->f[12] = f12;
                }
            }
            ctx->pc = kHandleUpDown;
            g_handleUpDown(rdram, ctx, runtime);
        }

        // The developer level list's update (a0 the state, f12 the time step): the hovered row chosen and the rows laid
        // out again first, as the update does after an up or down, then the update.
        void levelListUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t state = getRegU32(ctx, 4);
            if (g_aim.levelList != 0u && g_aim.levelList == state && readWord(rdram, state + kLevelListChosen) != g_aim.index)
            {
                const uint32_t row = levelRow(rdram, state, g_aim.index);
                if (row != 0u && (readWord(rdram, row + kWidgetLayout.flags) & 1u) != 0u)
                {
                    const __m128i a0 = ctx->r[4];
                    const float f12 = ctx->f[12];
                    writeWord(rdram, state + kLevelListChosen, g_aim.index);
                    if (!callGame(rdram, ctx, runtime, kLevelListLayout, kLevelListUpdate))
                        return;
                    ctx->r[4] = a0;
                    ctx->f[12] = f12;
                }
            }
            ctx->pc = kLevelListUpdate;
            g_levelListUpdate(rdram, ctx, runtime);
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
                // A mech level's gameplay: the mouse aims the mech (mech_aim.h) while the keys move it, so a key press
                // leaves the cursor shown.
                const bool aiming = !mouse.hostUi && mech_aim::active(rdram);
                if (m_log && aiming != m_aiming)
                    std::fprintf(stderr, "[mech aim] %s\n", aiming ? "on: the left button shoots towards the cursor" : "off");
                m_aiming = aiming;
                if (m_presence.track(mouse, aiming))
                    aimAt({});
                if (aiming)
                {
                    for (uint32_t i = 0u; i < mouse.presses[ps2x::pointer::Left]; ++i)
                        m_presence.clicked();
                    mech_aim::aim(rdram, mouse, m_log);
                }
                else
                    mech_aim::release();
                // Not in a level's loading either: its screen is an XUI scene with one focused control and no choice.
                const bool menus = !inGameplay(rdram) && !moviePlaying(rdram) && !loadingLevel(rdram) && !mouse.hostUi;
                const gui::Widgets guiWidgets(rdram, kWidgetLayout);
                const gui::Widgets xuiWidgets(rdram, kWidgetLayout, nullptr, &xuiMatrix);

                // The developer level list, else a menu list of the GUI tree (a question over a hidden XUI scene), else
                // the XUI scene.
                uint32_t levelList = 0u, list = 0u, scene = 0u, top = 0u;
                const uint32_t root = menus ? guiRoot(rdram) : 0u;
                if (root != 0u && g_levelListUpdate && topStateVtable(rdram) == kLevelListVtable && inRamRange(topState(rdram), kLevelListBytes))
                    levelList = topState(rdram);
                else if (root != 0u)
                {
                    uint32_t budget = kMaxWidgets;
                    findList(rdram, root, 0u, budget, list);
                }
                uint32_t controls[kMaxControls];
                uint32_t count = 0u;
                if (levelList != 0u)
                {
                    top = root;
                    for (uint32_t i = 0u; i < readWord(rdram, levelList + kLevelListCount) && count < kMaxControls; ++i)
                        controls[count++] = levelRow(rdram, levelList, i);
                }
                else if (list != 0u)
                {
                    top = root;
                    count = std::min(readWord(rdram, list + kListCount), kListMaxEntries);
                    for (uint32_t i = 0u; i < count; ++i)
                        controls[i] = listEntry(rdram, list, i);
                }
                else if (menus && (scene = activeScene(rdram)) != 0u && (top = xuiTop(rdram)) != 0u)
                    count = reachableControls(rdram, scene, controls);
                const bool known = count != 0u;
                const gui::Widgets &widgets = scene != 0u ? xuiWidgets : guiWidgets;
                // The top widget's space (the GUI root's, or XUI's frame): its origin at the frame's centre, the picture
                // showing all of it.
                const float width = known ? readFloat(rdram, top + kWidgetLayout.width) : 0.0f;
                const float height = known ? readFloat(rdram, top + kWidgetLayout.height) : 0.0f;
                const gui::Point point{(mouse.x - 0.5f) * width, (mouse.y - 0.5f) * height};
                // The control (or a chooser's arrow: part -1 left, +1 right) under the cursor. Neighbouring buttons' boxes
                // overlap (an XUI button's box reaches above its label): of those under the cursor, the one whose centre is
                // nearest.
                int32_t hovered = -1;
                int32_t part = 0;
                if (known && mouse.inside)
                {
                    float nearest = 0.0f;
                    const auto consider = [&](uint32_t widget, int32_t index, int32_t which)
                    {
                        gui::Point centre;
                        if (widget == 0u || !widgets.hit(widget, top, point, &centre))
                            return;
                        const float distance = (centre.x - point.x) * (centre.x - point.x) + (centre.y - point.y) * (centre.y - point.y);
                        if (hovered < 0 || distance < nearest)
                        {
                            hovered = index;
                            part = which;
                            nearest = distance;
                        }
                    };
                    for (uint32_t i = 0u; i < count; ++i)
                    {
                        if (controls[i] == 0u || (list != 0u && readWord(rdram, controls[i] + kEntrySelectable) == 0u))
                            continue;
                        consider(controls[i], static_cast<int32_t>(i), 0);
                        if (scene != 0u)
                        {
                            uint32_t ends[2];
                            scrollEnds(rdram, widgets, controls[i], ends);
                            consider(ends[0], static_cast<int32_t>(i), -1);
                            consider(ends[1], static_cast<int32_t>(i), 1);
                        }
                    }
                }
                const uint32_t owner = levelList | list | scene;
                // Listed when the menu appears and again once it has settled (menus slide or swing in).
                m_ownerVblanks = owner != m_lastOwner ? 0u : m_ownerVblanks + 1u;
                if (m_log && known && (owner != m_lastOwner || m_ownerVblanks == kSettledVblanks) && width > 0.0f && height > 0.0f)
                    logControls(rdram, widgets, top, width, height, levelList, list, scene, controls, count, m_ownerVblanks == kSettledVblanks);
                if (!known || (g_aim.levelList | g_aim.list | g_aim.scene) != owner)
                    aimAt({});
                // Dragging along a slider moves its value with the cursor; otherwise moving onto another control or entry
                // aims the focus or highlight there (moving off every one leaves it as it is).
                const bool held = (mouse.held & (1u << ps2x::pointer::Left)) != 0u;
                // The frame the button is let go still moves the drag (where it was let go).
                const bool dragging = (held || m_wasHeld) && g_aim.action == Action::Value;
                if (m_log && dragging && !held)
                    std::fprintf(stderr, "[menus] slider %08x let go at %.3f\n", g_aim.control, mouse.x);
                m_wasHeld = held;
                Aim over;
                if (hovered >= 0)
                {
                    over.levelList = levelList;
                    over.list = list;
                    over.scene = scene;
                    over.index = static_cast<uint32_t>(hovered);
                    over.control = scene != 0u ? controls[hovered] : 0u;
                }
                if (dragging && mouse.moved)
                    g_aim.target = mouse.x;
                else if (mouse.moved && hovered >= 0 && (over.control != g_aim.control || over.list != g_aim.list ||
                                                         over.levelList != g_aim.levelList || over.index != g_aim.index))
                    aimAt(over);
                for (uint32_t i = 0u; known && i < mouse.presses[ps2x::pointer::Left]; ++i)
                {
                    m_presence.clicked();
                    if (hovered < 0)
                    {
                        if (scene != 0u)
                            clickPrompt(rdram, widgets, scene, top, point); // else a click on nothing does nothing
                        continue;
                    }
                    Aim click = over;
                    click.action = clickAction(rdram, widgets, scene != 0u ? controls[hovered] : 0u, part, point);
                    click.target = mouse.x;
                    aimAt(click);
                    if (m_log)
                        std::fprintf(stderr, "[menus] click on %s %08x of %08x: action %d\n", scene != 0u ? "control" : "entry",
                                     controls[hovered], owner, static_cast<int>(click.action));
                }
                const bool reached = g_aim.levelList != 0u ? readWord(rdram, g_aim.levelList + kLevelListChosen) == g_aim.index
                                   : g_aim.list != 0u    ? readWord(rdram, g_aim.list + kListSelected) == g_aim.index
                                   : g_aim.scene != 0u && readWord(rdram, g_aim.scene + kSceneFocus) == g_aim.control;
                if (m_log && reached && !m_reachedLogged)
                    std::fprintf(stderr, "[menus] %s of %08x after %u vblank(s)\n",
                                 g_aim.scene != 0u ? "control focused" : g_aim.list != 0u ? "entry selected" : "row chosen", owner, g_aimVblanks);
                m_reachedLogged = reached;
                if (reached)
                    act(rdram, widgets, width, height, held);
                // An aim the game never took (an entry or control that cannot be chosen now) is dropped, a hover's after a
                // while too, a slider's steering once it stops getting anywhere.
                if ((g_aim.levelList | g_aim.list | g_aim.scene) != 0u)
                {
                    ++g_aimVblanks;
                    const bool steering = g_aim.action == Action::Value;
                    if ((!steering && g_aimVblanks > kMaxAimVblanks) || (steering && !held && g_aimVblanks > kMaxValueVblanks))
                    {
                        if (m_log && g_aim.action != Action::Select)
                            std::fprintf(stderr, "[menus] action %d on %08x dropped after %u vblank(s)\n", static_cast<int>(g_aim.action),
                                         g_aim.control | g_aim.list | g_aim.levelList, g_aimVblanks);
                        aimAt({});
                    }
                }
                const uint32_t hoveredWidget = hovered < 0 ? 0u : controls[hovered];
                if (m_log && (owner != m_lastOwner || hoveredWidget != m_lastHovered || part != m_lastPart))
                    std::fprintf(stderr, "[menus] cursor %.3f,%.3f%s over %s %08x%s of %08x (%u, state %08x)\n", mouse.x, mouse.y,
                                 mouse.inside ? "" : " (off the picture)", scene != 0u ? "control" : levelList != 0u ? "row" : "entry",
                                 hoveredWidget, part < 0 ? " (left arrow)" : part > 0 ? " (right arrow)" : "", owner, count,
                                 topStateVtable(rdram));
                m_lastOwner = owner;
                m_lastHovered = hoveredWidget;
                m_lastPart = part;
                // Shown over a menu the hook knows and while aiming; the left button's own binding held back there (a
                // click, the aim's fire).
                m_presence.show(known || aiming, ps2x::pointer::kBindLeft, m_log);
            }

        private:
            // A slider's steering (Action::Value): the press made and what it is to be measured against.
            struct Steer
            {
                bool pressed = false;
                int32_t pressValue = 0;
                float pressEnd = 0.0f;
                float lastEnd = 0.0f;
                uint32_t still = 0u;    // vblanks the bar's end has not moved since the press
                float stepWidth = 0.0f; // a step's distance on the picture, once measured
                uint32_t presses = 0u;
                uint32_t misses = 0u;   // presses that left the value as it was
                uint32_t unplaced = 0u; // vblanks waited for the slider's state to place the bar
            };
            static constexpr uint32_t kMaxUnplacedVblanks = 60u;

            void aimAt(const Aim &aim)
            {
                setAim(aim);
                m_steer = {};
            }

            // What a click on the control (or its arrow, `part`) asks for once the control has the focus.
            static Action clickAction(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t control, int32_t part, gui::Point point)
            {
                if (control == 0u)
                    return Action::Confirm; // a menu list's entry, a level list's row
                if (part != 0)
                    return part < 0 ? Action::Left : Action::Right;
                if (isSlider(rdram, control))
                    return Action::Value;
                if (inRamRange(control, kSliderBytes) && readWord(rdram, control + kWidgetLayout.vtable) == kSliderClass)
                    return Action::Select; // a vertical slider: none in this game's pages
                gui::Point local;
                if (isOptionChooser(rdram, control))
                    return widgets.localPoint(control, point, local) && local.x < 0.0f ? Action::Left : Action::Right;
                return Action::Confirm;
            }

            // A click on a prompt text of the scene (kPromptTexts) gives its button.
            void clickPrompt(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t scene, uint32_t top, gui::Point point)
            {
                const uint32_t end = scene + kWidgetLayout.children;
                uint32_t budget = 256u;
                for (uint32_t child = readWord(rdram, scene + kWidgetLayout.firstChild); child != 0u && child != end && budget != 0u;
                     child = readWord(rdram, child + kWidgetLayout.nextSibling), --budget)
                {
                    if (!inRamRange(child, kWidgetLayout.size))
                        return;
                    for (const PromptText &prompt : kPromptTexts)
                        if (idIs(rdram, child, prompt.id) && widgets.hit(child, top, point))
                        {
                            ps2x::pointer::pressPadButtons(prompt.button);
                            if (m_log)
                                std::fprintf(stderr, "[menus] click on the prompt %08x: button %04x\n", child, prompt.button);
                            return;
                        }
                }
            }

            // Once the aim's control is focused (its entry selected, its row chosen): what the click asked for, through the
            // pad.
            void act(const uint8_t *rdram, const gui::Widgets &widgets, float width, float height, bool held)
            {
                if (ps2x::pointer::pendingPadPresses() != 0u)
                    return; // the previous press still plays
                switch (g_aim.action)
                {
                case Action::Select:
                    return;
                case Action::Confirm:
                    ps2x::pointer::pressPadButtons(kPadCross);
                    break;
                case Action::Left:
                    ps2x::pointer::pressPadButtons(kPadLeft, kStepPressVblanks);
                    break;
                case Action::Right:
                    ps2x::pointer::pressPadButtons(kPadRight, kStepPressVblanks);
                    break;
                case Action::Value:
                    if (steerSlider(rdram, widgets, width, height, held))
                        return;
                    break;
                }
                if (m_log)
                    std::fprintf(stderr, "[menus] action %d on %08x done after %u vblank(s)\n", static_cast<int>(g_aim.action),
                                 g_aim.scene != 0u ? g_aim.control : g_aim.levelList | g_aim.list, g_aimVblanks);
                g_aim.action = Action::Select;
                g_aimVblanks = 0u;
            }

            // Action::Value: one Left or Right at a time (each played out and the bar settled before the next) until the
            // bar ends as near the cursor as a step allows; while the button is held it keeps following the cursor. False
            // once there is nothing more to do.
            bool steerSlider(const uint8_t *rdram, const gui::Widgets &widgets, float width, float height, bool held)
            {
                const uint32_t slider = g_aim.control;
                if (!isSlider(rdram, slider))
                    return false;
                const int32_t value = static_cast<int32_t>(readWord(rdram, slider + kSliderValue));
                const int32_t low = static_cast<int32_t>(readWord(rdram, slider + kSliderMin));
                const int32_t high = static_cast<int32_t>(readWord(rdram, slider + kSliderMax));
                const int32_t step = static_cast<int32_t>(readWord(rdram, slider + kSliderStep));
                const uint32_t barEnd = readWord(rdram, slider + kSliderBarEnd);
                float bar[4], box[4];
                if (step <= 0 || high <= low || !inRamRange(barEnd, kWidgetLayout.size) || !pictureBox(widgets, barEnd, width, height, bar) ||
                    !pictureBox(widgets, slider, width, height, box))
                {
                    if (m_log)
                        std::fprintf(stderr, "[menus] slider %08x: value %d of %d..%d step %d, bar end %08x: cannot steer\n", slider, value,
                                     low, high, step, barEnd);
                    return false;
                }
                const float end = bar[0];
                // The bar stands for the value only at rest or focused (+0x9C 0 or 2: while the focus animation plays it
                // is the animation's, starting at the left), and once it has settled after a press: still for two vblanks.
                const uint32_t state = readWord(rdram, slider + kControlState);
                const bool placed = state == 0u || state == 2u || ++m_steer.unplaced > kMaxUnplacedVblanks;
                if (std::fabs(end - m_steer.lastEnd) > 1e-5f || !placed)
                {
                    m_steer.lastEnd = end;
                    m_steer.still = 0u;
                    return true;
                }
                if (++m_steer.still < 2u)
                    return true;
                if (m_steer.pressed)
                {
                    m_steer.pressed = false;
                    if (value != m_steer.pressValue)
                    {
                        const float measured = std::fabs(end - m_steer.pressEnd) * static_cast<float>(step) /
                                               static_cast<float>(std::abs(value - m_steer.pressValue));
                        if (measured > 1e-4f)
                            m_steer.stepWidth = measured;
                    }
                    else if (++m_steer.misses >= 3u)
                        return held; // the value does not move
                }
                // A step's distance: measured, else the slider's width over its steps.
                const float stepWidth = m_steer.stepWidth > 0.0f ? m_steer.stepWidth
                                                                 : (box[2] - box[0]) * static_cast<float>(step) / static_cast<float>(high - low);
                int32_t steps = static_cast<int32_t>(std::lround((g_aim.target - end) / stepWidth));
                if ((steps < 0 && value <= low) || (steps > 0 && value >= high))
                    steps = 0;
                if (m_log && (steps != 0 || !held))
                    std::fprintf(stderr, "[menus] slider %08x (state %u): value %d, bar end %.4f (x %.4f..%.4f), cursor %.4f, a step %.4f%s: %d step(s)%s\n",
                                 slider, state, value, end, bar[0], bar[2], g_aim.target, stepWidth, m_steer.stepWidth > 0.0f ? " (measured)" : "",
                                 steps, m_steer.misses != 0u ? " (a press missed)" : "");
                if (steps == 0 || m_steer.presses >= kMaxSteerPresses)
                    return held && steps == 0; // keep following while the button is down
                ps2x::pointer::pressPadButtons(steps < 0 ? kPadLeft : kPadRight, kSliderPressVblanks);
                m_steer.pressed = true;
                m_steer.pressValue = value;
                m_steer.pressEnd = end;
                m_steer.still = 0u;
                ++m_steer.presses;
                return true;
            }

            // REUNITE_MENU_POINTER_LOG: a new menu's entries, rows or controls, each with its centre on the picture (0..1),
            // for tests that aim at them; once the menu has settled, an XUI scene's whole tree too (what its controls are
            // made of).
            static void logControls(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t top, float width, float height,
                                    uint32_t levelList, uint32_t list, uint32_t scene, const uint32_t *controls, uint32_t count, bool tree)
            {
                std::fprintf(stderr, "[menus] %s %08x:\n", levelList != 0u ? "level list" : list != 0u ? "menu list" : "XUI scene",
                             levelList | list | scene);
                for (uint32_t i = 0u; i < count; ++i)
                {
                    float box[4];
                    if (controls[i] == 0u || !pictureBox(widgets, controls[i], width, height, box))
                        continue;
                    const bool current = levelList != 0u ? readWord(rdram, levelList + kLevelListChosen) == i
                                       : list != 0u      ? readWord(rdram, list + kListSelected) == i
                                                         : readWord(rdram, scene + kSceneFocus) == controls[i];
                    std::fprintf(stderr, "[menus]   %u: %08x (class %08x) at %.3f,%.3f, x %.3f..%.3f, y %.3f..%.3f%s%s\n", i,
                                 controls[i], readWord(rdram, controls[i] + kWidgetLayout.vtable), 0.5f * (box[0] + box[2]),
                                 0.5f * (box[1] + box[3]), box[0], box[2], box[1], box[3], widgets.drawn(controls[i], top) ? "" : " (not drawn)",
                                 current ? " (current)" : "");
                }
                if (tree && scene != 0u)
                {
                    std::fprintf(stderr, "[menus] the scene %08x's tree:\n", scene);
                    uint32_t budget = kMaxTreeWidgets;
                    logTree(rdram, widgets, top, width, height, scene, 0u, budget);
                }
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
                    // Its XUI id (+0x5C, a UTF-16 string), in ASCII.
                    char id[33] = {};
                    const uint32_t text = inRamRange(child, kElementId + 4u) ? readWord(rdram, child + kElementId) : 0u;
                    for (uint32_t i = 0u; text != 0u && i + 1u < sizeof(id) && inRamRange(text, 2u * i + 2u); ++i)
                    {
                        const uint16_t c = readHalf(rdram, text + 2u * i);
                        if (c == 0u)
                            break;
                        id[i] = c >= 0x20u && c < 0x7Fu ? static_cast<char>(c) : '?';
                    }
                    std::fprintf(stderr, "[menus]   %*s%08x class %08x \"%s\", x %.3f..%.3f, y %.3f..%.3f%s\n", static_cast<int>(2u * depth),
                                 "", child, readWord(rdram, child + kWidgetLayout.vtable), id, placed ? box[0] : 0.0f,
                                 placed ? box[2] : 0.0f, placed ? box[1] : 0.0f, placed ? box[3] : 0.0f,
                                 widgets.drawn(child, top) ? "" : " (not drawn)");
                    logTree(rdram, widgets, top, width, height, child, depth + 1u, budget);
                }
            }

            static constexpr uint32_t kMaxTreeWidgets = 600u;
            static constexpr uint32_t kSettledVblanks = 90u;
            static constexpr uint32_t kMaxSteerPresses = 40u;
            PS2Runtime &m_runtime;
            const bool m_log;
            menu_mouse::Presence m_presence;
            Steer m_steer;
            uint32_t m_ownerVblanks = 0u;
            uint32_t m_lastOwner = 0u;
            uint32_t m_lastHovered = 0u;
            int32_t m_lastPart = 0;
            bool m_reachedLogged = false;
            bool m_aiming = false;
            bool m_wasHeld = false;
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
        g_handleUpDown = runtime.lookupFunction(kHandleUpDown);
        if (!g_elementUpdate || !g_handleUpDown || !runtime.replaceFunction(kElementUpdate, &elementUpdate) ||
            !runtime.replaceFunction(kHandleUpDown, &handleUpDown))
        {
            std::fprintf(stderr, "[menus] XUIElement_Update 0x%x or MenuList_HandleUpDown 0x%x is not in the recompiled code: mouse pointer off\n",
                         kElementUpdate, kHandleUpDown);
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
        std::fprintf(stderr, "[menus] mouse pointer on: hovering a button or an entry picks it out, a click presses it\n");
    }
}
