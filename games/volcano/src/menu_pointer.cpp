// The mouse in Nicktoons: Battle for Volcano Island's menus (src/menu_mouse.h "Input and
// menus"). Every menu page, the pause menu and the yes/no and memory card questions are the engine's menu list: hovering
// an entry selects it through the list's own selection and highlight; a left click on an entry then does what the pad
// would: one Cross on a text entry, one Left or Right on a choice row's arrows, Left or Right presses until a volume
// row's value is the one clicked on its bar (or dragged to). The rewards' pages (Select in a level) are grids of their
// own: hovering a cell selects it as the D-pad would, a click gives one Cross there, a click on an arrow turns the page.
#include "game_options.h"

#include "game_state.h"
#include "gui_widget.h"
#include "menu_mouse.h"
#include "ps2_runtime.h"
#include "runtime/ps2_pnach.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <utility>

namespace reunite::volcano
{
    namespace
    {
        using guest::readFloat;
        using guest::readWord;
        using guest::writeWord;

        // The menu list (constructor 0x174528, 0x264 bytes, its GUI class 0x3097B8): a widget in the GUI tree whose
        // children are its entries. A menu state holds one at +0x2C, a question (Dialog_BuildChoice 0x1B4DA0) at +0x20.
        // +0xC8 non-zero: it takes input; +0xDC the number of entries, +0xE0 one word per entry (at most 21); +0x134 the
        // selected entry. MenuList_HandleUpDown 0x175398 (from MenuList_Update 0x1748D0, every frame) moves the selection
        // on the up and down actions when the list takes input and 0x175C88 says it is at rest (+0x148 == 1: +0x25C == 3;
        // else +0x25C 0 or 3), skipping entries whose +0xC8 is 0; then MenuList_RefreshHighlight 0x175298 highlights it
        // (each entry's vtable +0x54 / +0x58) and 0x1756B0(list, 2) plays the move sound.
        constexpr uint32_t kMenuListClass = 0x3097B8u;
        constexpr uint32_t kListTakesInput = 0xC8u;
        constexpr uint32_t kListCount = 0xDCu;
        constexpr uint32_t kListEntries = 0xE0u;
        constexpr uint32_t kListMaxEntries = 21u;
        constexpr uint32_t kListSelected = 0x134u;
        constexpr uint32_t kListMode = 0x148u;
        constexpr uint32_t kListPhase = 0x25Cu;
        constexpr uint32_t kListSize = 0x264u;
        constexpr uint32_t kEntrySelectable = 0xC8u;
        constexpr uint32_t kHandleUpDown = 0x175398u;
        constexpr uint32_t kRefreshHighlight = 0x175298u;
        constexpr uint32_t kListSound = 0x1756B0u;
        constexpr uint32_t kMoveSound = 2u;

        // The entries a click does more than confirm (the Controls and Audio pages):
        // - A choice row (class 0x309990, MenuList_AddChoiceItem 0x174BC8): its choice (class 0x309C68, anchored to the
        //   row's right) shows the value between two arrows (class 0x309D40, 10x10, at the choice's left and right edge);
        //   left and right step it. A click on the choice's left half is one Left, on its right half one Right.
        // - A volume row (class 0x309AB0): its stepped value (class 0x309ED8, update 0x17A5B0) is three widgets side by
        //   side, embedded at +0x54, +0x1C0 (the bar the knob travels along) and +0x32C, its size their widths' sum and
        //   their heights' maximum (its size virtual 0x17A8A8); the value 0..1 at +0x610, which left and right step by
        //   the game's 0.1 (0x17AA38, the step at gp-0x7E1C = 0x325FD4), the knob at +0x4B8 = value x the bar's width.
        constexpr uint32_t kChoiceRowClass = 0x309990u;
        constexpr uint32_t kChoiceClass = 0x309C68u;
        constexpr uint32_t kVolumeRowClass = 0x309AB0u;
        constexpr uint32_t kSteppedValueClass = 0x309ED8u;
        constexpr uint32_t kSteppedValueParts[] = {0x54u, 0x1C0u, 0x32Cu};
        constexpr uint32_t kSteppedValueBar = 0x1C0u;
        constexpr uint32_t kSteppedValue = 0x610u;
        constexpr uint32_t kSteppedValueSize = 0x620u;
        constexpr uint32_t kValueStep = 0x325FD4u;

        // The pad (libpad's bits): the menus' OK (MenuTextItem_Update 0x171A00 confirms a highlighted entry on Cross)
        // and the D-pad's left and right (the menu map's actions 4 and 5).
        constexpr uint16_t kPadCross = 0x4000u;
        constexpr uint16_t kPadLeft = 0x80u;
        constexpr uint16_t kPadRight = 0x20u;
        constexpr uint32_t kStepPressVblanks = 4u; // one step: the stepped value repeats only after 0.2 s held

        constexpr uint32_t kMaxDepth = 16u;
        constexpr uint32_t kMaxWidgets = 4096u;

        // The rewards' pages (ATrophyViewerState, Select in a level): four
        // pages in one frame, one shown at a time (the state's +0xE0; the pages at +0xB8 + 12 n), turned with L2 and R2
        // (the L2 arrow and its text at +0xA0 / +0xA4, R2's at +0xA8 / +0xAC). Each page is a grid the D-pad moves
        // through, its selection kept by the page; its update (in the page's GUI class, vtable +0xC) reads the D-pad and
        // after a move calls the functions that light the new cell:
        // - Medals (class 0x307CE8, update 0x16ABE8): 4 rows of 5 (+0x20B0 the row, +0x20AC the column), the cells in the
        //   grid widget at +0x2038 (class 0x309C00: +0x58 its rows, +0x5C its columns, +0x70 the cells, 0x178818); after a
        //   move 0x16B678, 0x16B368 and 0x16B7C8. Nothing listens for Cross there.
        // - Places Discovered (class 0x307AA8, update 0x1694C0): three rows of their own lengths (*(+0x54) + 8 r: the
        //   row's places, 0x108 bytes each, their picture widget first, and how many), +0x5C the row, +0x58 the column;
        //   0x169F30(page, column, row) selects (and gives the cell selected before its size back), 0x169EE8 follows a
        //   move. Cross plays the place's level when it can be played.
        // - Bonus Levels (class 0x307488, update 0x1652E8): 2 rows of 4 (+0x54 the row, +0x58 the column), the cells at
        //   +0x5C + 0x348 i (i = 4 r + c); 0x165568(page, 0) unlights the selection, 0x165910 shows the new one's text,
        //   0x165568(page, 1) lights it. Cross plays the bonus level (the first six).
        // - Secret Costumes (class 0x307760, update 0x166EF0): 2 rows of 3 (+0x54, +0x58), the cells at +0x5C + 0x348 i
        //   (i = 3 r + c); 0x167248(page, 0|1) unlights / lights, 0x1676B0 shows its text, 0x167218 whether the costume
        //   can be chosen (the D-pad skips the others). Cross puts the costume on or off.
        // Hovering a cell selects it as the D-pad would: the wrapper of the page's update calls the game's own functions
        // before the update runs; a call the EE thread is switched away in (the thread then resumes inside it and returns
        // to the update's caller) is tried again at the next update, three times at most. Secret Costumes' functions all
        // start with the costume's check, which builds a string and is switched away in every time: there the mouse
        // presses the D-pad towards the cell instead (the page's own moves and skips), and stops once a press brings the
        // selection no nearer (a costume that cannot be chosen). A left click on a cell selects it and gives one Cross; a
        // click on an arrow one L2 or R2.
        constexpr uint32_t kViewerPages = 0xB8u;
        constexpr uint32_t kViewerPageStride = 0xCu;
        constexpr uint32_t kViewerPageShown = 0xE0u;
        constexpr uint32_t kViewerPageCount = 4u;
        constexpr uint32_t kViewerArrowsL2[] = {0xA0u, 0xA4u};
        constexpr uint32_t kViewerArrowsR2[] = {0xA8u, 0xACu};
        constexpr uint16_t kPadL2 = 0x100u;
        constexpr uint16_t kPadR2 = 0x200u;

        enum class PageKind
        {
            Medals,
            Places,
            Bonus,
            Fourth
        };

        struct RewardsPage
        {
            PageKind kind;
            uint32_t vtable;  // the page's GUI class
            uint32_t update;  // its update (wrapped)
            uint32_t row;     // the selection's row
            uint32_t column;  // and column
            bool confirms;    // Cross does something there
            bool steered;     // selected through D-pad presses (not the page's functions)
        };

        constexpr RewardsPage kRewardsPages[] = {
            {PageKind::Medals, 0x307CE8u, 0x16ABE8u, 0x20B0u, 0x20ACu, false, false},
            {PageKind::Places, 0x307AA8u, 0x1694C0u, 0x5Cu, 0x58u, true, false},
            {PageKind::Bonus, 0x307488u, 0x1652E8u, 0x54u, 0x58u, true, false},
            {PageKind::Fourth, 0x307760u, 0x166EF0u, 0x54u, 0x58u, true, true},
        };
        constexpr uint16_t kPadUp = 0x10u;
        constexpr uint16_t kPadDown = 0x40u;
        constexpr uint32_t kMaxPageAttempts = 3u;

        // The cheat code entry (Extras -> Cheats -> Enter Cheat Code..., the state 0x308B40, input context 9): a widget of
        // class 0x307988 (constructor 0x168C78, set-up 0x168E30) holding the keypad at +0x2A0 and five prompt bars at
        // +0x3D48 + 0x130C i, the sets 5-9 (Choose Number, Enter Number ○, Erase Number □, Accept Code ✕, Cancel △). The
        // keypad (class 0x3078A8, update 0x1688B8): keys 1-9 at +0xC8 + 0x45C i (i = 3 row + column), the selection
        // +0x2804 (row) / +0x2808 (column), which the D-pad and the left stick move (0x1689E0) and 0x168900 lights every
        // frame; ○ enters the selected digit (+0x282C = i + 1, read by the widget above). Hovering a key selects it (the
        // fields written: the keypad lights it at its next update); a click selects it and gives one ○; a click on a
        // prompt gives its button.
        constexpr uint32_t kCheatEntryStateVtable = 0x308B40u;
        constexpr uint32_t kCheatEntryClass = 0x307988u;
        constexpr uint32_t kCheatKeypad = 0x2A0u;
        constexpr uint32_t kKeypadClass = 0x3078A8u;
        constexpr uint32_t kKeypadKeys = 0xC8u;
        constexpr uint32_t kKeypadKeyBytes = 0x45Cu;
        constexpr uint32_t kKeypadRow = 0x2804u;
        constexpr uint32_t kKeypadColumn = 0x2808u;
        constexpr uint32_t kKeypadBytes = 0x2830u;
        constexpr uint32_t kCheatBars = 0x3D48u;
        constexpr uint32_t kCheatBarBytes = 0x130Cu;
        constexpr uint32_t kCheatBarSet = 0x1300u;
        constexpr uint32_t kCheatFirstSet = 5u;
        constexpr uint16_t kPadCircle = 0x2000u;
        constexpr uint16_t kPadSquare = 0x8000u;
        constexpr uint16_t kPadTriangle = 0x1000u;
        // What a click on each prompt bar presses (Choose Number: nothing).
        constexpr uint16_t kCheatBarButtons[] = {0u, kPadCircle, kPadSquare, 0x4000u /* Cross */, kPadTriangle};

        // The first widget of class `vtable` in the GUI tree under `widget` (any depth).
        uint32_t findWidget(const uint8_t *rdram, uint32_t widget, uint32_t vtable, uint32_t depth, uint32_t &budget)
        {
            if (depth >= kMaxDepth)
                return 0u;
            const gui::WidgetLayout &w = kWidgetLayout;
            const uint32_t end = widget + w.children;
            for (uint32_t child = readWord(rdram, widget + w.firstChild); child != 0u && child != end && budget != 0u;
                 child = readWord(rdram, child + w.nextSibling))
            {
                --budget;
                if (!guest::inRamRange(child, w.size))
                    return 0u;
                if (readWord(rdram, child + w.vtable) == vtable)
                    return child;
                if (const uint32_t found = findWidget(rdram, child, vtable, depth + 1u, budget))
                    return found;
            }
            return 0u;
        }
        constexpr uint32_t kMedalsGrid = 0x2038u;
        constexpr uint32_t kGridRows = 0x58u;
        constexpr uint32_t kGridColumns = 0x5Cu;
        constexpr uint32_t kGridCells = 0x70u;
        constexpr uint32_t kMedalsRefresh[] = {0x16B678u, 0x16B368u, 0x16B7C8u};
        constexpr uint32_t kPlacesRows = 0x54u;
        constexpr uint32_t kPlacesRowCount = 3u;
        constexpr uint32_t kPlaceBytes = 0x108u;
        constexpr uint32_t kPlacesSelect = 0x169F30u;
        constexpr uint32_t kPlacesMoved = 0x169EE8u;
        constexpr uint32_t kCellsAt = 0x5Cu;
        constexpr uint32_t kCellBytes = 0x348u;
        constexpr uint32_t kBonusLight = 0x165568u;
        constexpr uint32_t kBonusText = 0x165910u;

        const RewardsPage *rewardsPage(const uint8_t *rdram, uint32_t page)
        {
            const uint32_t vtable = guest::inRamRange(page, kWidgetLayout.size) ? readWord(rdram, page + kWidgetLayout.vtable) : 0u;
            for (const RewardsPage &desc : kRewardsPages)
                if (desc.vtable == vtable)
                    return &desc;
            return nullptr;
        }

        // Calls f(row, column, widget) for each cell of the page.
        template <typename F>
        void forEachCell(const uint8_t *rdram, uint32_t page, PageKind kind, F &&f)
        {
            switch (kind)
            {
            case PageKind::Medals:
            {
                const uint32_t grid = page + kMedalsGrid;
                const uint32_t rows = readWord(rdram, grid + kGridRows), columns = readWord(rdram, grid + kGridColumns);
                const uint32_t cells = readWord(rdram, grid + kGridCells);
                if (rows > 8u || columns > 8u || !guest::inRamRange(cells, 4u * rows * columns))
                    return;
                for (uint32_t r = 0u; r < rows; ++r)
                    for (uint32_t c = 0u; c < columns; ++c)
                        f(r, c, readWord(rdram, cells + 4u * (r * columns + c)));
                return;
            }
            case PageKind::Places:
            {
                const uint32_t table = readWord(rdram, page + kPlacesRows);
                if (!guest::inRamRange(table, 8u * kPlacesRowCount))
                    return;
                for (uint32_t r = 0u; r < kPlacesRowCount; ++r)
                {
                    const uint32_t places = readWord(rdram, table + 8u * r), count = readWord(rdram, table + 8u * r + 4u);
                    if (count > 16u || !guest::inRamRange(places, kPlaceBytes * count))
                        continue;
                    for (uint32_t c = 0u; c < count; ++c)
                        f(r, c, places + kPlaceBytes * c);
                }
                return;
            }
            case PageKind::Bonus:
            case PageKind::Fourth:
            {
                const uint32_t columns = kind == PageKind::Bonus ? 4u : 3u;
                for (uint32_t i = 0u; i < 2u * columns; ++i)
                    f(i / columns, i % columns, page + kCellsAt + kCellBytes * i);
                return;
            }
            }
        }

        // What the mouse steers a rewards page to (EE thread: the frame hook sets it, the wrapper of the page's update
        // applies the selection, the frame hook then gives the Cross).
        struct PageAim
        {
            uint32_t page = 0u;
            uint32_t row = 0u;
            uint32_t column = 0u;
            bool confirm = false;   // a click: one Cross once the cell is selected
            bool applied = false;   // the wrapper has made the selection through the page's functions
            uint32_t attempts = 0u; // the wrapper's tries (switched away inside a call: tried again)
            uint32_t vblanks = 0u;
            // A steered page: the presses made, and the axis and distance to the cell before the last one.
            uint32_t presses = 0u;
            bool columnPressed = false;
            uint32_t distance = 0u;
        };
        PageAim g_pageAim;
        PS2Runtime::RecompiledFunction g_pageUpdates[std::size(kRewardsPages)] = {};

        bool pageSelected(const uint8_t *rdram, const PageAim &aim, const RewardsPage &desc)
        {
            return readWord(rdram, aim.page + desc.row) == aim.row && readWord(rdram, aim.page + desc.column) == aim.column;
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

        // The widgets' sizes as the game's size virtuals give them (the stored one, but for the stepped values).
        gui::Point widgetSize(const uint8_t *rdram, uint32_t widget)
        {
            const gui::WidgetLayout &w = kWidgetLayout;
            if (readWord(rdram, widget + w.vtable) == kSteppedValueClass && guest::inRamRange(widget, kSteppedValueSize))
            {
                gui::Point size;
                for (const uint32_t part : kSteppedValueParts)
                {
                    size.x += readFloat(rdram, widget + part + w.width);
                    size.y = std::max(size.y, readFloat(rdram, widget + part + w.height));
                }
                return size;
            }
            return {readFloat(rdram, widget + w.width), readFloat(rdram, widget + w.height)};
        }

        // The first widget of class `vtable` under `widget` (breadth not needed: the rows are small).
        uint32_t findDescendant(const uint8_t *rdram, uint32_t widget, uint32_t vtable, uint32_t depth = 0u)
        {
            if (depth >= 6u)
                return 0u;
            const gui::WidgetLayout &w = kWidgetLayout;
            const uint32_t end = widget + w.children;
            uint32_t count = 0u;
            for (uint32_t child = readWord(rdram, widget + w.firstChild); child != 0u && child != end && count < 64u;
                 child = readWord(rdram, child + w.nextSibling), ++count)
            {
                if (!guest::inRamRange(child, w.size))
                    return 0u;
                if (readWord(rdram, child + w.vtable) == vtable)
                    return child;
                if (const uint32_t found = findDescendant(rdram, child, vtable, depth + 1u))
                    return found;
            }
            return 0u;
        }

        // The menu list that takes input, drawn last (on top) in the GUI tree under `widget`: `found` stays 0 when there is
        // none.
        void findList(const uint8_t *rdram, uint32_t widget, uint32_t depth, uint32_t &budget, uint32_t &found)
        {
            if (depth >= kMaxDepth)
                return;
            const gui::WidgetLayout &w = kWidgetLayout;
            const uint32_t end = widget + w.children;
            for (uint32_t child = readWord(rdram, widget + w.firstChild); child != 0u && child != end && budget != 0u;
                 child = readWord(rdram, child + w.nextSibling))
            {
                --budget;
                if (!guest::inRamRange(child, w.size))
                    return;
                if ((readWord(rdram, child + w.flags) & 1u) == 0u)
                    continue; // not drawn, nor anything under it
                if (readWord(rdram, child + w.vtable) == kMenuListClass && guest::inRamRange(child, kListSize) &&
                    readWord(rdram, child + kListTakesInput) != 0u)
                    found = child;
                findList(rdram, child, depth + 1u, budget, found);
            }
        }

        // What a click on an entry asks for, once the entry is selected.
        enum class Action
        {
            Select,  // a hover, or a click on a row's label: the selection only
            Confirm, // one Cross
            Left,    // one Left
            Right,   // one Right
            Value    // Left or Right presses until the volume row's value is `value`
        };

        // What the highlight steers to (EE thread only: the frame hook sets it, the wrapper of MenuList_HandleUpDown
        // applies the selection at the list's next update, the frame hook then does the action).
        struct Aim
        {
            uint32_t list = 0u;
            uint32_t index = 0u;
            Action action = Action::Select;
            uint32_t stepped = 0u; // Value: the volume row's stepped value
            float value = 0.0f;    // Value: the value asked for
        };
        Aim g_aim;
        uint32_t g_aimVblanks = 0u;
        bool g_log = false;
        PS2Runtime::RecompiledFunction g_handleUpDown = nullptr;

        void setAim(const Aim &aim)
        {
            g_aim = aim;
            g_aimVblanks = 0u;
        }

        // A call into the game from a wrapper, as a generated call site makes it, the wrapped function's return address as
        // the callee's. False when the EE thread was switched away inside it: the wrapper must return at once (the thread
        // resumes inside the callee, which then returns to the wrapper's caller).
        bool callGame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t function)
        {
            return runtime->dispatchGuestBranch(rdram, ctx, function, kHandleUpDown, getRegU32(ctx, 31),
                                                PS2Runtime::GuestBranchKind::DirectCall, "menu pointer");
        }

        // MenuList_HandleUpDown(dt in f12, list in a0): the hover's selection first, as an up or down press would make
        // it, then the game's own handling of the pad.
        void handleUpDown(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t list = getRegU32(ctx, 4);
            if (g_aim.list != 0u && g_aim.list == list && readWord(rdram, list + kListTakesInput) != 0u && listAtRest(rdram, list) &&
                readWord(rdram, list + kListSelected) != g_aim.index)
            {
                const uint32_t entry = listEntry(rdram, list, g_aim.index);
                if (entry != 0u && readWord(rdram, entry + kEntrySelectable) != 0u)
                {
                    const __m128i a0 = ctx->r[4];
                    const float f12 = ctx->f[12];
                    writeWord(rdram, list + kListSelected, g_aim.index);
                    if (!callGame(rdram, ctx, runtime, kRefreshHighlight))
                        return;
                    ctx->r[4] = a0;
                    ctx->r[5] = _mm_set_epi64x(0, static_cast<int64_t>(kMoveSound)); // a1, as a 32-bit argument sign-extended
                    if (!callGame(rdram, ctx, runtime, kListSound))
                        return;
                    ctx->r[4] = a0;
                    ctx->f[12] = f12;
                    if (g_log)
                        std::fprintf(stderr, "[menus] entry %u of the list %08x selected after %u vblank(s)\n", g_aim.index, list,
                                     g_aimVblanks);
                }
            }
            ctx->pc = kHandleUpDown;
            g_handleUpDown(rdram, ctx, runtime);
        }

        void setArgument(R5900Context *ctx, int reg, uint32_t value)
        {
            ctx->r[reg] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(value))); // sign-extended, as MIPS does
        }

        // A rewards page's update (dt in f12, the page in a0): the hover's selection first, made the way the page makes a
        // D-pad move, then the page's own update.
        template <size_t N>
        void pageUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const RewardsPage &desc = kRewardsPages[N];
            const uint32_t page = getRegU32(ctx, 4);
            if (!desc.steered && g_pageAim.page == page && !g_pageAim.applied && g_pageAim.attempts < kMaxPageAttempts)
            {
                // Counted before the calls: the EE thread may be switched away inside one; it then resumes there and
                // returns to this function's caller (this frame's update of the page is left out), and the next update
                // makes the selection again (each step can be made twice).
                ++g_pageAim.attempts;
                const __m128i a0 = ctx->r[4];
                const float f12 = ctx->f[12];
                const uint32_t row = g_pageAim.row, column = g_pageAim.column;
                const auto call = [&](uint32_t function, int argument = -1, int argument2 = -1)
                {
                    ctx->r[4] = a0;
                    if (argument >= 0)
                        setArgument(ctx, 5, static_cast<uint32_t>(argument));
                    if (argument2 >= 0)
                        setArgument(ctx, 6, static_cast<uint32_t>(argument2));
                    if (runtime->dispatchGuestBranch(rdram, ctx, function, desc.update, getRegU32(ctx, 31),
                                                     PS2Runtime::GuestBranchKind::DirectCall, "rewards pointer"))
                        return true;
                    if (g_log)
                        std::fprintf(stderr, "[menus] rewards page %08x: the EE thread was switched away in 0x%x\n", page, function);
                    return false;
                };
                const auto select = [&](uint32_t r, uint32_t c)
                {
                    writeWord(rdram, page + desc.row, r);
                    writeWord(rdram, page + desc.column, c);
                };
                switch (desc.kind)
                {
                case PageKind::Medals:
                    select(row, column);
                    for (const uint32_t function : kMedalsRefresh)
                        if (!call(function))
                            return;
                    break;
                case PageKind::Places:
                    if (!call(kPlacesSelect, static_cast<int>(column), static_cast<int>(row)) || !call(kPlacesMoved))
                        return;
                    break;
                case PageKind::Bonus:
                    if (!call(kBonusLight, 0))
                        return;
                    select(row, column);
                    if (!call(kBonusText) || !call(kBonusLight, 1))
                        return;
                    break;
                case PageKind::Fourth:
                    break; // steered (kRewardsPages)
                }
                g_pageAim.applied = true;
                ctx->r[4] = a0;
                ctx->f[12] = f12;
                if (g_log)
                    std::fprintf(stderr, "[menus] rewards page %08x: row %u column %u asked, now %u, %u\n", page, row, column,
                                 readWord(rdram, page + desc.row), readWord(rdram, page + desc.column));
            }
            ctx->pc = desc.update;
            g_pageUpdates[N](rdram, ctx, runtime);
        }

        template <size_t... I>
        bool installPageUpdates(PS2Runtime &runtime, std::index_sequence<I...>)
        {
            bool ok = true;
            ((kRewardsPages[I].steered ||
              (g_pageUpdates[I] = runtime.lookupFunction(kRewardsPages[I].update),
               ok = ok && g_pageUpdates[I] != nullptr && runtime.replaceFunction(kRewardsPages[I].update, &pageUpdate<I>))),
             ...);
            return ok;
        }

        // The value a point on a volume row's bar stands for (the game's steps), or -1 off the stepped value.
        float valueAt(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t stepped, gui::Point point, bool anywhere)
        {
            gui::Point local;
            const uint32_t bar = stepped + kSteppedValueBar;
            const float width = readFloat(rdram, bar + kWidgetLayout.width);
            if (!(width > 1.0f) || (!anywhere && !widgets.inBox(stepped, point)) || !widgets.localPoint(bar, point, local))
                return -1.0f;
            const float step = readFloat(rdram, kValueStep);
            float value = std::clamp(local.x / width + 0.5f, 0.0f, 1.0f);
            if (step > 0.0f)
                value = std::round(value / step) * step;
            return value;
        }

        // What a click at `point` on the entry asks for.
        Aim clickAim(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t list, uint32_t index, uint32_t entry,
                     gui::Point point)
        {
            Aim aim{list, index, Action::Confirm};
            const uint32_t vtable = readWord(rdram, entry + kWidgetLayout.vtable);
            if (vtable == kChoiceRowClass)
            {
                aim.action = Action::Select;
                const uint32_t choice = findDescendant(rdram, entry, kChoiceClass);
                gui::Point local;
                if (choice != 0u && widgets.inBox(choice, point) && widgets.localPoint(choice, point, local))
                    aim.action = local.x < 0.0f ? Action::Left : Action::Right;
            }
            else if (vtable == kVolumeRowClass)
            {
                aim.action = Action::Select;
                const uint32_t stepped = findDescendant(rdram, entry, kSteppedValueClass);
                const float value = stepped == 0u ? -1.0f : valueAt(rdram, widgets, stepped, point, false);
                if (value >= 0.0f)
                {
                    aim.action = Action::Value;
                    aim.stepped = stepped;
                    aim.value = value;
                }
            }
            return aim;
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
                {
                    setAim({});
                    g_pageAim = {};
                }
                const bool menus = !inGameplay(rdram) && !moviePlaying(rdram);
                const uint32_t root = guiRoot(rdram);
                const gui::Widgets widgets(rdram, kWidgetLayout, &widgetSize);
                uint32_t list = 0u;
                int32_t index = -1;
                gui::Point point;
                if (menus && root != 0u && !mouse.hostUi)
                {
                    uint32_t budget = kMaxWidgets;
                    findList(rdram, root, 0u, budget, list);
                    // The cursor in the root's space: its origin at the screen's centre, the picture showing all of it.
                    point = {(mouse.x - 0.5f) * readFloat(rdram, root + kWidgetLayout.width),
                             (mouse.y - 0.5f) * readFloat(rdram, root + kWidgetLayout.height)};
                    const uint32_t count = list == 0u ? 0u : readWord(rdram, list + kListCount);
                    for (uint32_t i = 0u; mouse.inside && i < count && i < kListMaxEntries; ++i)
                    {
                        const uint32_t entry = listEntry(rdram, list, i);
                        if (entry != 0u && readWord(rdram, entry + kEntrySelectable) != 0u && widgets.hit(entry, root, point))
                        {
                            index = static_cast<int32_t>(i);
                            break;
                        }
                    }
                }
                // The screens that are not menu lists: the rewards' pages and the cheat code entry's keypad.
                bool ownScreen = false;
                if (list == 0u && menus && root != 0u && !mouse.hostUi && topStateVtable(rdram) == kTrophyViewerStateVtable)
                    ownScreen = rewardsFrame(rdram, widgets, root, point, mouse);
                if (!ownScreen)
                    g_pageAim = {};
                if (list == 0u && menus && root != 0u && !mouse.hostUi && topStateVtable(rdram) == kCheatEntryStateVtable)
                    ownScreen = keypadFrame(rdram, widgets, root, point, mouse);
                const bool known = list != 0u;
                if (!known || (g_aim.list != 0u && g_aim.list != list))
                    setAim({});
                // Dragging along a volume row's bar moves the value with the cursor; otherwise moving onto another entry
                // (or off every entry) aims the highlight there.
                const bool dragging = (mouse.held & (1u << ps2x::pointer::Left)) != 0u && g_aim.action == Action::Value;
                if (dragging && mouse.moved)
                {
                    const float value = valueAt(rdram, widgets, g_aim.stepped, point, true);
                    if (value >= 0.0f)
                        g_aim.value = value;
                }
                else if (mouse.moved && known && (list != g_aim.list || index != static_cast<int32_t>(g_aim.index) || g_aim.list == 0u))
                    setAim(index >= 0 ? Aim{list, static_cast<uint32_t>(index)} : Aim{});
                for (uint32_t i = 0u; known && i < mouse.presses[ps2x::pointer::Left]; ++i)
                {
                    m_presence.clicked();
                    if (index < 0)
                        continue; // a click on nothing does nothing
                    const uint32_t entry = listEntry(rdram, list, static_cast<uint32_t>(index));
                    setAim(clickAim(rdram, widgets, list, static_cast<uint32_t>(index), entry, point));
                    if (m_log)
                        std::fprintf(stderr, "[menus] click on entry %d of the list %08x: action %d (value %.2f)\n", index, list,
                                     static_cast<int>(g_aim.action), g_aim.value);
                }
                // Held on a volume row's bar, the press of this frame included: a press on the knob itself (the value it
                // asks for already there) starts a drag rather than ending as a click.
                steer(rdram, (mouse.held & (1u << ps2x::pointer::Left)) != 0u && g_aim.action == Action::Value);

                if (m_log && (list != m_lastList || index != m_lastIndex))
                    std::fprintf(stderr, "[menus] cursor %.3f,%.3f%s over %s %d of the list %08x (state %08x)\n", mouse.x, mouse.y,
                                 mouse.inside ? "" : " (off the picture)", known ? "entry" : "no menu list", index, list,
                                 topStateVtable(rdram));
                m_lastList = list;
                m_lastIndex = index;
                m_presence.show(known || ownScreen, ps2x::pointer::kBindLeft, m_log);
            }

        private:
            // The rewards' pages (kRewardsPages): the cell under the cursor aimed at, a click's Cross once it is selected,
            // the arrows' page turns. False when the page shown is none of the four.
            bool rewardsFrame(const uint8_t *rdram, const gui::Widgets &widgets, uint32_t root, gui::Point point,
                              const ps2x::pointer::Frame &mouse)
            {
                const uint32_t viewer = topState(rdram);
                const uint32_t shown = readWord(rdram, viewer + kViewerPageShown);
                if (shown >= kViewerPageCount)
                    return false;
                const uint32_t page = readWord(rdram, viewer + kViewerPages + kViewerPageStride * shown);
                const RewardsPage *desc = rewardsPage(rdram, page);
                if (!desc)
                    return false;
                if (g_pageAim.page != 0u && g_pageAim.page != page)
                    g_pageAim = {};
                int32_t row = -1, column = -1;
                if (mouse.inside)
                    forEachCell(rdram, page, desc->kind,
                                [&](uint32_t r, uint32_t c, uint32_t cell)
                                {
                                    if (row < 0 && cell != 0u && guest::inRamRange(cell, kWidgetLayout.size) && widgets.hit(cell, root, point))
                                    {
                                        row = static_cast<int32_t>(r);
                                        column = static_cast<int32_t>(c);
                                    }
                                });
                const auto aimAt = [&](bool confirm)
                {
                    g_pageAim = {page, static_cast<uint32_t>(row), static_cast<uint32_t>(column), confirm};
                };
                if (mouse.moved && row >= 0 &&
                    (g_pageAim.page != page || g_pageAim.row != static_cast<uint32_t>(row) || g_pageAim.column != static_cast<uint32_t>(column)))
                    aimAt(false);
                for (uint32_t i = 0u; i < mouse.presses[ps2x::pointer::Left]; ++i)
                {
                    m_presence.clicked();
                    if (row >= 0)
                    {
                        aimAt(desc->confirms);
                        continue;
                    }
                    const auto onArrow = [&](const uint32_t(&parts)[2])
                    {
                        for (const uint32_t part : parts)
                        {
                            const uint32_t widget = readWord(rdram, viewer + part);
                            if (guest::inRamRange(widget, kWidgetLayout.size) && widgets.hit(widget, root, point))
                                return true;
                        }
                        return false;
                    };
                    if (onArrow(kViewerArrowsL2))
                        ps2x::pointer::pressPadButtons(kPadL2);
                    else if (onArrow(kViewerArrowsR2))
                        ps2x::pointer::pressPadButtons(kPadR2);
                }
                if (g_pageAim.page == page)
                {
                    ++g_pageAim.vblanks;
                    if (pageSelected(rdram, g_pageAim, *desc))
                    {
                        if (g_pageAim.confirm && ps2x::pointer::pendingPadPresses() == 0u)
                        {
                            ps2x::pointer::pressPadButtons(kPadCross);
                            g_pageAim.confirm = false;
                            if (m_log)
                                std::fprintf(stderr, "[menus] rewards page %08x: Cross on row %u column %u\n", page, g_pageAim.row,
                                             g_pageAim.column);
                        }
                    }
                    else if (desc->steered)
                        steerPage(rdram, page, *desc);
                    else if (g_pageAim.applied || g_pageAim.attempts >= kMaxPageAttempts || g_pageAim.vblanks > kMaxAimVblanks)
                        g_pageAim = {}; // the page did not take it
                }
                if (m_log && (page != m_lastPage || row != m_lastRow || column != m_lastColumn))
                    std::fprintf(stderr, "[menus] cursor %.3f,%.3f over rewards page %u (%08x) row %d column %d\n", mouse.x, mouse.y,
                                 shown, page, row, column);
                m_lastPage = page;
                m_lastRow = row;
                m_lastColumn = column;
                return true;
            }

            // The cheat code entry's keypad (kKeypadClass): the key under the cursor selected, a click's ○ on a key and a
            // click's button on a prompt. False when the keypad is not found.
            bool keypadFrame(uint8_t *rdram, const gui::Widgets &widgets, uint32_t root, gui::Point point,
                             const ps2x::pointer::Frame &mouse)
            {
                uint32_t budget = kMaxWidgets;
                const uint32_t keypad = findWidget(rdram, root, kKeypadClass, 0u, budget);
                if (keypad == 0u || !guest::inRamRange(keypad, kKeypadBytes))
                    return false;
                int32_t key = -1;
                for (uint32_t i = 0u; mouse.inside && i < 9u && key < 0; ++i)
                    if (widgets.hit(keypad + kKeypadKeys + kKeypadKeyBytes * i, root, point))
                        key = static_cast<int32_t>(i);
                const auto select = [&]()
                {
                    writeWord(rdram, keypad + kKeypadRow, static_cast<uint32_t>(key) / 3u);
                    writeWord(rdram, keypad + kKeypadColumn, static_cast<uint32_t>(key) % 3u);
                };
                if (mouse.moved && key >= 0 &&
                    readWord(rdram, keypad + kKeypadRow) * 3u + readWord(rdram, keypad + kKeypadColumn) != static_cast<uint32_t>(key))
                    select();
                const uint32_t entry = keypad - kCheatKeypad;
                const bool entryKnown = guest::inRamRange(entry, kCheatBars + kCheatBarBytes * 5u) &&
                                        readWord(rdram, entry + kWidgetLayout.vtable) == kCheatEntryClass;
                for (uint32_t i = 0u; i < mouse.presses[ps2x::pointer::Left]; ++i)
                {
                    m_presence.clicked();
                    if (key >= 0)
                    {
                        select();
                        ps2x::pointer::pressPadButtons(kPadCircle);
                        if (m_log)
                            std::fprintf(stderr, "[menus] cheat keypad: digit %d entered\n", key + 1);
                        continue;
                    }
                    for (uint32_t b = 0u; entryKnown && b < std::size(kCheatBarButtons); ++b)
                    {
                        const uint32_t bar = entry + kCheatBars + kCheatBarBytes * b;
                        if (kCheatBarButtons[b] != 0u && readWord(rdram, bar + kCheatBarSet) == kCheatFirstSet + b &&
                            widgets.hit(bar, root, point))
                        {
                            ps2x::pointer::pressPadButtons(kCheatBarButtons[b]);
                            if (m_log)
                                std::fprintf(stderr, "[menus] cheat entry: prompt %u clicked\n", b);
                            break;
                        }
                    }
                }
                if (m_log && key != m_lastKey)
                    std::fprintf(stderr, "[menus] cursor %.3f,%.3f over cheat key %d\n", mouse.x, mouse.y, key + 1);
                m_lastKey = key;
                return true;
            }

            // A steered rewards page: one D-pad press towards the aimed cell at a time (columns first), as long as each
            // brings the selection nearer along its axis (the page skips the cells that cannot be chosen: a press past
            // the cell, or one that leaves the selection where it was, ends it).
            void steerPage(const uint8_t *rdram, uint32_t page, const RewardsPage &desc)
            {
                if (ps2x::pointer::pendingPadPresses() != 0u)
                    return;
                const uint32_t r = readWord(rdram, page + desc.row), c = readWord(rdram, page + desc.column);
                const auto gap = [](uint32_t a, uint32_t b) { return a > b ? a - b : b - a; };
                if (g_pageAim.presses != 0u)
                {
                    const uint32_t now = g_pageAim.columnPressed ? gap(c, g_pageAim.column) : gap(r, g_pageAim.row);
                    if (now >= g_pageAim.distance || g_pageAim.presses >= kMaxSteerPresses)
                    {
                        if (m_log)
                            std::fprintf(stderr, "[menus] rewards page %08x: row %u column %u not reached (at %u, %u)\n", page,
                                         g_pageAim.row, g_pageAim.column, r, c);
                        g_pageAim = {};
                        return;
                    }
                }
                g_pageAim.columnPressed = c != g_pageAim.column;
                if (g_pageAim.columnPressed)
                {
                    g_pageAim.distance = gap(c, g_pageAim.column);
                    ps2x::pointer::pressPadButtons(g_pageAim.column > c ? kPadRight : kPadLeft, kStepPressVblanks);
                }
                else
                {
                    g_pageAim.distance = gap(r, g_pageAim.row);
                    ps2x::pointer::pressPadButtons(g_pageAim.row > r ? kPadDown : kPadUp, kStepPressVblanks);
                }
                ++g_pageAim.presses;
            }

            // Once the aim's entry is selected (the wrapper's part), what the click asked for, through the pad.
            void steer(const uint8_t *rdram, bool dragging)
            {
                if (g_aim.list == 0u)
                    return;
                ++g_aimVblanks;
                if (readWord(rdram, g_aim.list + kListSelected) != g_aim.index)
                {
                    if (g_aimVblanks > kMaxAimVblanks)
                        setAim({}); // the list did not take it (moving, or the entry cannot be picked)
                    return;
                }
                if (ps2x::pointer::pendingPadPresses() != 0u)
                    return; // the previous press still plays
                switch (g_aim.action)
                {
                case Action::Select:
                    break;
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
                {
                    const float value = readFloat(rdram, g_aim.stepped + kSteppedValue);
                    const float step = readFloat(rdram, kValueStep);
                    if (!(step > 0.0f) || std::fabs(value - g_aim.value) <= 0.5f * step)
                    {
                        if (dragging)
                            return; // keep following the cursor while the button is down
                        break;
                    }
                    if (!dragging && g_aimVblanks > kMaxValueVblanks)
                        break; // a value that does not move
                    ps2x::pointer::pressPadButtons(g_aim.value < value ? kPadLeft : kPadRight, kStepPressVblanks);
                    return; // the next step once this one has played
                }
                }
                if (m_log && g_aim.action != Action::Select)
                    std::fprintf(stderr, "[menus] entry %u of the list %08x: action %d done after %u vblank(s)\n", g_aim.index,
                                 g_aim.list, static_cast<int>(g_aim.action), g_aimVblanks);
                setAim({});
            }

            static constexpr uint32_t kMaxAimVblanks = 120u;
            static constexpr uint32_t kMaxSteerPresses = 6u; // a steered page's cells (2 x 3)
            static constexpr uint32_t kMaxValueVblanks = 300u; // ten steps take about 80
            PS2Runtime &m_runtime;
            const bool m_log;
            menu_mouse::Presence m_presence;
            uint32_t m_lastList = 0u;
            int32_t m_lastIndex = -1;
            uint32_t m_lastPage = 0u;
            int32_t m_lastRow = -1;
            int32_t m_lastColumn = -1;
            int32_t m_lastKey = -1;
        };
    }

    void installMenuPointer(PS2Runtime &runtime)
    {
        if (!menu_mouse::enabled())
        {
            std::fprintf(stderr, "[menus] mouse pointer off (REUNITE_MENU_POINTER=0)\n");
            return;
        }
        g_log = menu_mouse::logging();
        g_handleUpDown = runtime.lookupFunction(kHandleUpDown);
        if (!g_handleUpDown || !runtime.replaceFunction(kHandleUpDown, &handleUpDown))
        {
            std::fprintf(stderr, "[menus] MenuList_HandleUpDown 0x%x is not in the recompiled code: mouse pointer off\n", kHandleUpDown);
            g_handleUpDown = nullptr;
            return;
        }
        if (!installPageUpdates(runtime, std::make_index_sequence<std::size(kRewardsPages)>{}))
            std::fprintf(stderr, "[menus] a rewards page's update is not in the recompiled code: the mouse does not select there\n");
        ps2x::pointer::setCursorHidden(true);
        static Pointer pointer(runtime);
        ps2x::pnach::addFrameHook([]() { pointer.frame(); });
        std::fprintf(stderr, "[menus] mouse pointer on: hover highlights, a click on an entry picks it\n");
    }
}
