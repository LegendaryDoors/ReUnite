// The mouse in Nicktoons Unite!'s menus (see menu_pointer.h). Every address and layout below is the game's, from
// Ghidra and RAM dumps of each screen.
#include "menu_pointer.h"

#include "game_state.h"
#include "gui_widget.h"
#include "menu_mouse.h"
#include "ps2_runtime.h"
#include "runtime/ps2_pnach.h"
#include "runtime/ps2_pointer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace reunite::menus
{
    namespace
    {
        using game::readFloat;
        using game::readWord;

        // The engine's GUI (Blue Tongue's Toshi). DAT_0048a1f8 is the GUI context (FUN_003c5270): +4 its root widget,
        // 640x480 placed at (320, 240) (FUN_003c5690), whose space the whole GUI is laid out in; the renderer draws that
        // space over the game's 640x448 picture (x as is, y scaled by 448/480: checked against snapshots of the pause
        // menu).
        constexpr uint32_t kGuiContextPointer = 0x48A1F8u;
        constexpr uint32_t kGuiRoot = 0x04u;
        // A widget's fields (game::kWidgetLayout; its place on screen: src/gui_widget.h).
        constexpr uint32_t kWidgetParent = game::kWidgetLayout.parent;
        constexpr uint32_t kWidgetAnchor = game::kWidgetLayout.anchor;
        constexpr uint32_t kWidgetWidth = game::kWidgetLayout.width;
        constexpr uint32_t kWidgetHeight = game::kWidgetLayout.height;
        constexpr uint32_t kWidgetFlags = game::kWidgetLayout.flags;
        constexpr uint32_t kWidgetVtable = game::kWidgetLayout.vtable;
        constexpr uint32_t kWidgetDrawn = 1u;

        // The menus' list page (FUN_00303890, 0x74 bytes; its event interface at +0x70 is 0x474E60), used by the front
        // end (main menu, Play menu, game files, level select, options), the pause menu, the yes/no dialog, the save slot
        // list and the memory card screens (below). +0x0C is its frame widget
        // (FUN_00135218): +0xB4 the first entry of the ring of entries (linked by +0x50), +0xB8 the selected entry.
        // An entry's +0x54 is non-zero when it can be picked. +0x14 holds the page's requests for its next update
        // (FUN_00304818 sets 1 up, 2 down, 0x10 OK, 0x20 cancel), which FUN_00304770 hands to FUN_00135448 and then
        // clears. FUN_00135448 also takes request 0x40 with a point at +0x18/+0x1C in the root's space: it selects
        // the entry under the point through the entry's own transform (FUN_003c5ff0) and FUN_00135610, the game's
        // select. Nothing in this build sets 0x40 (the engine's pointer support, unused on the PS2): the hover feeds it.
        constexpr uint32_t kListPageInterface = 0x70u;
        constexpr uint32_t kListPageInterfaceVtable = 0x474E60u;
        constexpr uint32_t kListPageFrame = 0x0Cu;
        constexpr uint32_t kListPageRequests = 0x14u;
        constexpr uint32_t kListPagePointX = 0x18u;
        constexpr uint32_t kListPagePointY = 0x1Cu;
        constexpr uint32_t kListRequestPoint = 0x40u;
        constexpr uint32_t kListFrameFirst = 0xB4u;
        constexpr uint32_t kListFrameSelected = 0xB8u;
        constexpr uint32_t kListEntryPrevious = 0x4Cu;
        constexpr uint32_t kListEntryNext = 0x50u;
        constexpr uint32_t kListEntryEnabled = 0x54u;
        constexpr uint32_t kMaxListEntries = 64u;
        // Up (1) moves the selection to the previous entry that can be picked (+0x4C, skipping +0x54 = 0), down (2) to
        // the next (+0x50), when the selected entry's own handler does not take the request (FUN_00135448).
        constexpr uint32_t kListRequestUp = 0x01u;
        constexpr uint32_t kListRequestDown = 0x02u;
        // A request of exactly 4 (left) or 8 (right) reaches the selected entry's own handler (virtual +0x40, called by
        // FUN_00135448 with the request word): the option entries compare it for equality.
        constexpr uint32_t kListRequestLeft = 0x04u;
        constexpr uint32_t kListRequestRight = 0x08u;
        // The option entries (the Options pages): their size is their row's, the widget at +0x64. A toggle
        // (vtable 0x474EC8; "ON OFF", "STEREO MONO") keeps its two words at +0x70/+0x74 and the value at +0x7C (0 the
        // first word, 1 the second; FUN_00305b40), and left or right flips it (FUN_00305a88). A slider (0x4751E8) keeps
        // its knob at +0x7C, the knob's travel from +0x9C to +0xA0 on the knob's parent and the value 0..1 at +0xA4,
        // which left and right move by the step at 0x484BE0 (0.05; FUN_003090e0).
        constexpr uint32_t kToggleEntryVtable = 0x474EC8u;
        constexpr uint32_t kSliderEntryVtable = 0x4751E8u;
        constexpr uint32_t kOptionEntryRow = 0x64u;
        constexpr uint32_t kToggleFirstWord = 0x70u;
        constexpr uint32_t kToggleValue = 0x7Cu;
        constexpr uint32_t kSliderKnob = 0x7Cu;
        constexpr uint32_t kSliderTravelStart = 0x9Cu;
        constexpr uint32_t kSliderTravelEnd = 0xA0u;
        constexpr uint32_t kSliderValue = 0xA4u;
        constexpr uint32_t kSliderStep = 0x484BE0u;
        // The states that show list pages, and where each keeps its menu controller, whose +4 is the page on screen:
        // the front end (vtable 0x4334E8: main menu, Play menu, game files, level select; controller at +0x58) and the
        // pause menu (0x46E3C0, FUN_002c34d0; controller at +0x5C, FUN_002c7008).
        struct ListState
        {
            uint32_t vtable;
            uint32_t controller;
            const char *screen;
        };
        constexpr ListState kListStates[] = {{0x4334E8u, 0x58u, "front end"}, {0x46E3C0u, 0x5Cu, "pause menu"}};
        constexpr uint32_t kControllerPage = 0x04u;
        // The game file slots (vtable 0x475138, FUN_003064c8: the front end's game files and the save slot list): their
        // size virtual (FUN_003074d0, which the page's hit test FUN_003c6460 uses) is their backdrop's (+0x9C, a
        // rectangle with its stored size) times the GUI's slot scale *(*(0x485574) + 0x3C) + 0x5C, the product
        // FUN_00306858 also stores as their own size when it builds them.
        constexpr uint32_t kSlotEntryVtable = 0x475138u;
        constexpr uint32_t kSlotEntryBackdrop = 0x9Cu;
        constexpr uint32_t kGuiStylePointer = 0x485574u;
        constexpr uint32_t kGuiStyleSlots = 0x3Cu;
        constexpr uint32_t kSlotScale = 0x5Cu;

        // The other screens that show a list page (the same class, so the same pointer request, entries and prompts):
        // - A state's child states (FUN_0010f0f8 links one into its parent's ring at parent+0x30 through the child's +4;
        //   the parent's update runs theirs, FUN_0010ea58, and its event handler offers them each event first,
        //   FUN_0010e700). The yes/no dialog (FUN_00112f00, vtable 0x435600, input map FrontEndInputMap) is one: its
        //   list page at +0x60 holds the message (not selectable) and Yes/No (string 0x156/0x157; one OK, string 0, when
        //   +0x6C != 2), whose callbacks (0x113678/0x113688) set +0x5C (2 while open) to 0 or 1; it consumes every event
        //   (FUN_00113608). Its users: the ending's "save your progress?" (FUN_00106668), the save state's "No save data
        //   ... Create?" (FUN_002d0438, string 0x3C7) and the save slot list's "save/overwrite?" (FUN_002d0ac0, 0x3C2 and
        //   0x3D6).
        constexpr uint32_t kStateChildren = 0x30u;
        constexpr uint32_t kStateChildLink = 0x04u;
        constexpr uint32_t kMaxStateChildren = 16u;
        constexpr uint32_t kYesNoDialogVtable = 0x435600u;
        constexpr uint32_t kYesNoDialogPage = 0x60u;
        constexpr uint32_t kYesNoDialogAnswer = 0x5Cu;
        constexpr uint32_t kYesNoDialogOpen = 2u;
        // - The save slot list (AGoddardSlotSelect, vtable 0x46F5B0, FUN_002d0888; input map FrontEndInputMap): what
        //   saving at Goddard (FUN_002cf9c8 puts FUN_002c9960's placeholder page, 0x46EB20, at Goddard's +0x60, which
        //   pushes the save state) or at the ending shows after the memory card check (the save state 0x46F480,
        //   FUN_002d0260, pushes the check FUN_002d0020, whose end FUN_002d0080 pushes this). Its list page at +0x148
        //   holds the three game files (FUN_003041e0, callback 0x2d16a8 → +0x64 the slot, +0x144 the step), its update
        //   FUN_002d0ac0 runs the page and hides it while its yes/no dialog is up; its event handler FUN_002d1530 offers
        //   its children the event first, then the page.
        constexpr uint32_t kSlotSelectVtable = 0x46F5B0u;
        constexpr uint32_t kSlotSelectPage = 0x148u;
        // - The memory card manager (FUN_00332360) and its states, whose event handler is FUN_00332fa0 and update
        //   FUN_00332c38 (vtables checked): the boot check 0x432F40 (FUN_00102668), the front end's 0x434368 (0x1090f8),
        //   0x4345F0 (FUN_00109ce8), 0x4348F0 (FUN_0010b6d8), 0x434D78 (FUN_0010d6c8), the save write 0x434E28
        //   (FUN_0010d860), 0x46E548 (FUN_002c4da0) and the save's check 0x46F390 (FUN_002d0020). The manager runs one
        //   step object at +0x5C (+0x60 holds the next while a timed message shows; its text widget +0x90, timer +0x9C)
        //   and hands it every event (FUN_00332fa0; input map MemoryCardInputMap, OK = Cross). A step (FUN_00336138, 0x30
        //   bytes and up: +0 the manager, DAT_004891d4 = the last one built, +0x28 its vtable, all 13 of whose event
        //   handlers are FUN_00336d00) shows a question as a list page at +0x20 (FUN_003362b8/FUN_003366b8: the message,
        //   not selectable, then two or three choices named by input actions, Yes/No, Retry/Cancel, Retry/"Continue
        //   without saving"/Cancel; callbacks 0x336c40/70/a0 set the step's +4 to 1/2/3), which its update runs
        //   (FUN_00336cd0 → FUN_00304770), with the manager's "CONFIRM" prompt (+0x8C, OK) hung on the page's frame
        //   (FUN_00336d38).
        constexpr uint32_t kMemoryCardStateVtables[] = {0x432F40u, 0x434368u, 0x4345F0u, 0x4348F0u,
                                                        0x434D78u, 0x434E28u, 0x46E548u, 0x46F390u};
        constexpr uint32_t kMemoryCardStep = 0x5Cu;
        constexpr uint32_t kMemoryCardStepManager = 0x00u;
        constexpr uint32_t kMemoryCardStepPage = 0x20u;
        // The front end's idle time (seconds, +0x68): every input event zeroes it (FUN_00105960) and past 30 s its update
        // (FUN_00105478) goes back to the attract demo. The mouse is input too.
        constexpr uint32_t kFrontEndStateVtable = 0x4334E8u;
        constexpr uint32_t kFrontEndIdleTime = 0x68u;

        // Goddard's interface (AWeaponUpgradeState, vtable 0x46F2F0, FUN_002cef20; input map GoddardInterfaceMap) shows
        // its page at +0x60 (the page's vtable at its +0x48).
        constexpr uint32_t kGoddardStateVtable = 0x46F2F0u;
        constexpr uint32_t kGoddardPage = 0x60u;
        // Its lists (FUN_002c8240: the first page, 0x46EA80, whose entries open the upgrades, go back to the game,
        // save, and save and quit (FUN_002c9478; the two saves lead to the save slot list above), and the list
        // FUN_002cf8c8 opens, 0x46EA38) keep their entries at +0x58 (+0x5C of them) and the selected one at +0x60,
        // which their update follows (FUN_002c8fa8 moves the highlight to it every frame); +0x88 is 2 while the list
        // takes input (FUN_002c8800 handles Yes, Up and Down only then).
        constexpr uint32_t kGoddardListVtables[] = {0x46EA80u, 0x46EA38u};
        constexpr uint32_t kGoddardListEntries = 0x58u;
        constexpr uint32_t kGoddardListCount = 0x5Cu;
        constexpr uint32_t kGoddardListSelected = 0x60u;
        constexpr uint32_t kGoddardListMode = 0x88u;
        constexpr uint32_t kGoddardListIdle = 2u;
        constexpr uint32_t kMaxGoddardEntries = 16u;
        // The upgrade page (FUN_002cd2a0, 0x46EEF8; FUN_002cf5c0 opens it): four hero panels at +0x50..+0x5C, top-left,
        // top-right, bottom-right and bottom-left (Danny, SpongeBob, Timmy, Jimmy), and the prompts under them (below). A
        // panel (FUN_002c9b10, 0xCC bytes) keeps its abilities at +0 (+4 of them: widgets, of which FUN_002caec0 hangs
        // the two in view on the panel's list widget +0x80, scrolling them), its own widget at +0x78, +0x9C = 1 while the
        // player's cursor is on it, +0xB8 = 5 while it takes input and the selected ability at +0xC4. The page moves the
        // cursor between panels with SelectUp/Down/Left/Right (the D-pad; FUN_002cdd40, the table at 0x46EF40: the
        // panel's own activation, which the hook drives with D-pad presses) and the panel the selection with Up/Down (the
        // left stick; FUN_002cb2e8, which skips abilities not yet on offer; the hook selects directly, below).
        // Its yes/no dialog (FUN_002ce268, 0x46EFE0; what Done and Cancel on the upgrade page ask, FUN_002cf6b0 and
        // FUN_002cf7b8): a message and two prompts, Yes and Cancel (FUN_002ce308), so a click on either answers it.
        constexpr uint32_t kGoddardDialogVtable = 0x46EFE0u;
        constexpr uint32_t kUpgradePageVtable = 0x46EEF8u;
        constexpr uint32_t kUpgradePanels = 0x50u;
        constexpr uint32_t kUpgradePanelCount = 4u;
        constexpr uint32_t kUpgradePrompts = 0x60u;
        constexpr uint32_t kPanelAbilities = 0x00u;
        constexpr uint32_t kPanelAbilityCount = 0x04u;
        constexpr uint32_t kPanelWidget = 0x78u;
        constexpr uint32_t kPanelList = 0x80u;
        constexpr uint32_t kPanelCursor = 0x9Cu;
        constexpr uint32_t kPanelMode = 0xB8u;
        constexpr uint32_t kPanelSelected = 0xC4u;
        constexpr uint32_t kPanelHasCursor = 1u;
        constexpr uint32_t kPanelIdle = 5u;
        constexpr uint32_t kMaxAbilities = 8u;
        // The panel's update lights the ability at +0xC4 every frame (FUN_002ca938 → FUN_002cb260 → FUN_002cc6a8(item,
        // 1)) and only the event path puts the previous one out (FUN_002caec0: FUN_002cc6a8(item, 0) clears the drawn
        // flag of the ability's highlight +0x58 and its +0x8C): so the hover selects an ability in view by those writes,
        // at once. An ability's id is at +0x9C; it is on offer (FUN_002cca08, which the stick's Up/Down respect) when the
        // word at *(0x487FBC) + the hero's block (FUN_00293480 → FUN_00291e20) + 0x24 × its slot (FUN_00298908) is set.
        constexpr uint32_t kAbilityHighlight = 0x58u;
        constexpr uint32_t kAbilityLit = 0x8Cu;
        constexpr uint32_t kAbilityId = 0x9Cu;
        constexpr uint32_t kOfferPointer = 0x487FBCu;
        constexpr uint32_t kOfferStride = 0x24u;
        // The presses that still drive the upgrade page (a panel change, a wheel step): three vblanks held, three let go.
        // The menus run at flip interval 2 (game_options.cpp, an even 30), so a frame reads the pad every two vblanks or
        // more: three keeps a press and its release in view of a frame that takes three.
        constexpr uint32_t kUpgradePressVblanks = 3u;

        // libpad's buttons (ps2x::iop::PadButton) and what GoddardInterfaceMap / the menus' maps make of them
        // (CONTROLS_PS2.INI).
        constexpr uint16_t kPadStart = 0x0008u;
        constexpr uint16_t kPadUp = 0x0010u;
        constexpr uint16_t kPadRight = 0x0020u;
        constexpr uint16_t kPadDown = 0x0040u;
        constexpr uint16_t kPadLeft = 0x0080u;
        constexpr uint16_t kPadTriangle = 0x1000u; // Context1: Cancel
        constexpr uint16_t kPadCircle = 0x2000u;   // Context2: ExtraInfo
        constexpr uint16_t kPadCross = 0x4000u;    // Context3: OK / Yes
        // The upgrade page's prompts (+0x60..+0x6C): BUY (Yes), INFO (ExtraInfo), CANCEL (Cancel) and "SELECT CHARACTER"
        // with the D-pad's glyph (a text, no action: not clickable); +0x70 is the line "Press the START button when
        // ready" (the page ends when the player's panel is done: Start, FUN_002cb2e8), which a click answers with Start.
        constexpr uint32_t kUpgradePromptCount = 4u;
        constexpr uint32_t kUpgradeReadyText = 0x70u;
        // A button prompt ("CONFIRM ✕", "CANCEL △": FUN_002f87f0, vtable 0x474380) names the input action it stands for
        // at +0x68 (the ids FUN_00126f50 registers); FUN_002f8898's prompts show a text
        // instead (+0x70 = 1, no action). The list pages hang theirs under their frame, Goddard's lists under the list.
        constexpr uint32_t kPromptVtable = 0x474380u;
        constexpr uint32_t kPromptAction = 0x68u;
        constexpr uint32_t kPromptOwnText = 0x70u;
        constexpr uint32_t kMaxPromptDepth = 4u;
        constexpr uint32_t kMaxPromptWidgets = 256u;
        // A widget's children: a ring from +0x28 through each child's +4 back to the parent's +0x24 (FUN_003c59e8,
        // FUN_003c5a00).
        constexpr uint32_t kWidgetChildren = 0x24u;
        constexpr uint32_t kWidgetFirstChild = 0x28u;
        constexpr uint32_t kWidgetNextSibling = 0x04u;

        // The pad button the game's maps bind to an action in its menus (CONTROLS_PS2.INI: OK and Yes are Context3 =
        // Cross, Cancel, No and Back Context1 = Triangle, Quit and Goddard's ExtraInfo Context2 = Circle, Start).
        uint16_t actionButton(uint32_t action)
        {
            switch (action)
            {
            case 0x01u: // OK
            case 0x0Au: // Yes
                return kPadCross;
            case 0x02u: // Cancel
            case 0x04u: // Back
            case 0x0Bu: // No
                return kPadTriangle;
            case 0x06u: // Quit
            case 0x3Fu: // ExtraInfo
                return kPadCircle;
            case 0x07u: // Start
                return kPadStart;
            default:
                return 0u;
            }
        }

        using gui::Affine;
        using gui::boxPoint;
        using gui::Point;

        // A widget's size, as its size virtual (+0x1C) gives it: the stored one, except for the option entries, which
        // take their row's (+0x64; FUN_00305a40, FUN_00309020), and the game file slots, their backdrop's times the slot
        // scale (FUN_003074d0, see kSlotEntryVtable). The text entries' own (FUN_00309b50) is the stored size for the
        // menus checked (the pause menu's entries land on their pixels).
        Point widgetSize(const uint8_t *rdram, uint32_t widget)
        {
            const uint32_t vtable = readWord(rdram, widget + kWidgetVtable);
            if (vtable == kToggleEntryVtable || vtable == kSliderEntryVtable)
                widget = readWord(rdram, widget + kOptionEntryRow);
            if (vtable == kSlotEntryVtable)
            {
                const uint32_t backdrop = readWord(rdram, widget + kSlotEntryBackdrop);
                const uint32_t gui = readWord(rdram, kGuiStylePointer);
                const uint32_t style = gui == 0u ? 0u : readWord(rdram, gui + kGuiStyleSlots);
                if (backdrop != 0u && style != 0u)
                {
                    const float scale = readFloat(rdram, style + kSlotScale);
                    return {readFloat(rdram, backdrop + kWidgetWidth) * scale, readFloat(rdram, backdrop + kWidgetHeight) * scale};
                }
            }
            return {readFloat(rdram, widget + kWidgetWidth), readFloat(rdram, widget + kWidgetHeight)};
        }

        // Where the game's widgets are on screen (src/gui_widget.h), with this game's fields and sizes.
        gui::Widgets widgetsOf(const uint8_t *rdram)
        {
            return gui::Widgets(rdram, game::kWidgetLayout, &widgetSize);
        }

        // The widget's place in the root's space: FUN_003c5ff0's product, parent * T(anchor point of the parent's box)
        // * own matrix * T(-pivot point of the own box).
        bool worldMatrix(const uint8_t *rdram, uint32_t widget, Affine &out)
        {
            return widgetsOf(rdram).worldMatrix(widget, out);
        }

        // Drawn: the widget and every parent up to the GUI's root have the drawn flag (a detached widget is not drawn).
        bool drawn(const uint8_t *rdram, uint32_t widget, uint32_t root)
        {
            return widgetsOf(rdram).drawn(widget, root);
        }

        // The point (root space) in the widget's own space (its centre at 0, 0).
        bool localPoint(const uint8_t *rdram, uint32_t widget, Point point, Point &local)
        {
            return widgetsOf(rdram).localPoint(widget, point, local);
        }

        // Whether the point (root space) is on the drawn widget's box; `centre` gets the box's centre.
        bool hit(const uint8_t *rdram, uint32_t widget, uint32_t root, Point point, Point *centre = nullptr)
        {
            return widgetsOf(rdram).hit(widget, root, point, centre);
        }

        // The game's own hit test of a widget (its virtual +0x30, FUN_003c6460: ±size/2 in its own space), drawn or not.
        bool inBox(const uint8_t *rdram, uint32_t widget, Point point)
        {
            return widgetsOf(rdram).inBox(widget, point);
        }

        // What the cursor is over on the current screen.
        struct Target
        {
            enum class Kind
            {
                None,           // a screen the hook does not know: the mouse stays the bindings
                Nothing,        // a known screen, the cursor on nothing it can pick
                ListEntry,      // owner = list page, entry = the entry widget
                GoddardEntry,   // owner = Goddard list, entry = index
                UpgradePanel,   // owner = upgrade page, panel = index, row = the ability (or -1: the panel elsewhere)
                Prompt          // a button prompt: button = the pad button it names
            } kind = Kind::None;
            uint32_t owner = 0u;
            uint32_t entry = 0u;
            uint32_t panel = 0u;
            int32_t row = -1;
            uint16_t button = 0u;
            bool selected = false; // the game's highlight is on it already
            bool covered = false;  // a list entry the page's pointer request cannot reach (requestPoint)
            Point centre;
            Point point;                  // the cursor (root space)
            const char *screen = nullptr; // the list page's screen (for the log)

            bool pickable() const
            {
                return kind == Kind::ListEntry || kind == Kind::GoddardEntry || kind == Kind::UpgradePanel || kind == Kind::Prompt;
            }

            bool same(const Target &other) const
            {
                return kind == other.kind && owner == other.owner && entry == other.entry && panel == other.panel &&
                       row == other.row && button == other.button;
            }
        };

        // What a click asks for once the highlight is on its entry.
        struct Action
        {
            enum class Kind
            {
                None,    // only the highlight
                Confirm, // one Cross: the game's own pick
                Toggle,  // an option toggle to `toggle`
                Slider   // an option slider to `slider` (0..1)
            } kind = Kind::None;
            uint32_t toggle = 0u;
            float slider = 0.0f;
        };

        // The value of the slider entry under the point (root space): the knob's travel (+0x9C..+0xA0) runs along its
        // parent, the bar, from the point it hangs on (FUN_003090e0 moves it by the bar's width +0x94 times the step).
        // `onBar` asks for the point to be on the bar's frame (the knob's grandparent) as well.
        bool sliderValueAt(const uint8_t *rdram, uint32_t entry, uint32_t root, Point point, bool onBar, float &value)
        {
            constexpr uint32_t kSliderBarWidth = 0x94u;
            const uint32_t knob = readWord(rdram, entry + kSliderKnob);
            const uint32_t bar = knob == 0u ? 0u : readWord(rdram, knob + kWidgetParent);
            const uint32_t frame = bar == 0u ? 0u : readWord(rdram, bar + kWidgetParent);
            Point local;
            if (bar == 0u || (onBar && (frame == 0u || !hit(rdram, frame, root, point))) || !localPoint(rdram, bar, point, local))
                return false;
            const float start = readFloat(rdram, entry + kSliderTravelStart);
            const float end = readFloat(rdram, entry + kSliderTravelEnd);
            if (!(end - start > 1e-3f))
                return false;
            const float anchor = boxPoint(readWord(rdram, knob + kWidgetAnchor), readFloat(rdram, entry + kSliderBarWidth), 0.0f).x;
            value = std::fmin(1.0f, std::fmax(0.0f, (local.x - anchor - start) / (end - start)));
            return true;
        }

        // A click on a list entry: an option toggle takes the word under the cursor (on its label it flips), an option
        // slider the value under the cursor on its bar (elsewhere on the row only the highlight), any other entry is
        // picked.
        Action clickAction(const uint8_t *rdram, uint32_t entry, uint32_t root, Point point)
        {
            const uint32_t vtable = readWord(rdram, entry + kWidgetVtable);
            if (vtable == kToggleEntryVtable)
            {
                const uint32_t first = readWord(rdram, entry + kToggleFirstWord);
                const uint32_t words = first == 0u ? 0u : readWord(rdram, first + kWidgetParent);
                Point local;
                if (words != 0u && hit(rdram, words, root, point) && localPoint(rdram, words, point, local))
                    return {Action::Kind::Toggle, local.x < 0.0f ? 0u : 1u};
                return {Action::Kind::Toggle, readWord(rdram, entry + kToggleValue) == 0u ? 1u : 0u};
            }
            if (vtable == kSliderEntryVtable)
            {
                float value = 0.0f;
                if (sliderValueAt(rdram, entry, root, point, true, value))
                    return {Action::Kind::Slider, 0u, value};
                return {};
            }
            return {Action::Kind::Confirm};
        }

        bool isListPage(const uint8_t *rdram, uint32_t page)
        {
            return page != 0u && readWord(rdram, page + kListPageInterface) == kListPageInterfaceVtable;
        }

        // The state's open yes/no dialog among its child states (the ring at +0x30 of the children's +4 links,
        // FUN_0010e700's walk), or 0.
        uint32_t yesNoDialog(const uint8_t *rdram, uint32_t state)
        {
            const uint32_t head = state + kStateChildren;
            uint32_t node = readWord(rdram, head);
            for (uint32_t i = 0u; node != 0u && node != head && i < kMaxStateChildren; ++i, node = readWord(rdram, node))
            {
                const uint32_t child = node - kStateChildLink;
                if (readWord(rdram, child) == kYesNoDialogVtable && readWord(rdram, child + kYesNoDialogAnswer) == kYesNoDialogOpen)
                    return child;
            }
            return 0u;
        }

        bool memoryCardState(uint32_t vtable)
        {
            return std::find(std::begin(kMemoryCardStateVtables), std::end(kMemoryCardStateVtables), vtable) !=
                   std::end(kMemoryCardStateVtables);
        }

        // The list page that takes the input on the current screen (0: none) and what the screen is (null: a screen
        // without list pages).
        struct ListPage
        {
            uint32_t page = 0u;
            const char *screen = nullptr;
        };

        // An open yes/no dialog of the top state first (it gets every event before its parent), then the save slot
        // list, the memory card manager's current step (no page between its questions), the front end's and the pause
        // menu's pages.
        ListPage activeListPage(const uint8_t *rdram, uint32_t state, uint32_t vtable)
        {
            if (state == 0u)
                return {};
            if (const uint32_t dialog = yesNoDialog(rdram, state))
            {
                const uint32_t page = readWord(rdram, dialog + kYesNoDialogPage);
                return {isListPage(rdram, page) ? page : 0u, "yes/no dialog"};
            }
            if (vtable == kSlotSelectVtable)
            {
                const uint32_t page = readWord(rdram, state + kSlotSelectPage);
                return {isListPage(rdram, page) ? page : 0u, "save slot list"};
            }
            if (memoryCardState(vtable))
            {
                const uint32_t step = readWord(rdram, state + kMemoryCardStep);
                const uint32_t page = step == 0u || readWord(rdram, step + kMemoryCardStepManager) != state
                                          ? 0u
                                          : readWord(rdram, step + kMemoryCardStepPage);
                return {isListPage(rdram, page) ? page : 0u, "memory card screen"};
            }
            for (const ListState &known : kListStates)
            {
                if (known.vtable != vtable)
                    continue;
                const uint32_t controller = readWord(rdram, state + known.controller);
                const uint32_t page = controller == 0u ? 0u : readWord(rdram, controller + kControllerPage);
                if (isListPage(rdram, page))
                    return {page, known.screen};
            }
            return {};
        }

        // A button prompt under the point among the widget's descendants (a few levels down); its button, or 0.
        uint16_t findPrompt(const uint8_t *rdram, uint32_t widget, uint32_t root, Point point, uint32_t depth, uint32_t &budget)
        {
            if (widget == 0u || depth > kMaxPromptDepth)
                return 0u;
            const uint32_t end = widget + kWidgetChildren;
            for (uint32_t child = readWord(rdram, widget + kWidgetFirstChild); child != 0u && child != end && budget != 0u;
                 child = readWord(rdram, child + kWidgetNextSibling))
            {
                --budget;
                // A row of prompts chains each to the right of the one before, as its child.
                if (readWord(rdram, child + kWidgetVtable) == kPromptVtable && readWord(rdram, child + kPromptOwnText) == 0u &&
                    hit(rdram, child, root, point))
                    return actionButton(readWord(rdram, child + kPromptAction));
                if (const uint16_t button = findPrompt(rdram, child, root, point, depth + 1u, budget))
                    return button;
            }
            return 0u;
        }

        // The prompt target under the point among the widget's descendants, else `fallback`.
        Target promptOr(const uint8_t *rdram, uint32_t widget, uint32_t root, Point point, const Target &fallback)
        {
            uint32_t budget = kMaxPromptWidgets;
            const uint16_t button = findPrompt(rdram, widget, root, point, 0u, budget);
            if (button == 0u)
                return fallback;
            Target target;
            target.kind = Target::Kind::Prompt;
            target.owner = fallback.owner;
            target.button = button;
            return target;
        }

        Target findListEntry(const uint8_t *rdram, uint32_t page, uint32_t root, Point point)
        {
            Target target;
            target.kind = Target::Kind::Nothing;
            target.owner = page;
            const uint32_t frame = readWord(rdram, page + kListPageFrame);
            const uint32_t first = frame == 0u ? 0u : readWord(rdram, frame + kListFrameFirst);
            const uint32_t selected = frame == 0u ? 0u : readWord(rdram, frame + kListFrameSelected);
            uint32_t entry = first;
            for (uint32_t i = 0u; entry != 0u && i < kMaxListEntries; ++i)
            {
                Point centre;
                if (readWord(rdram, entry + kListEntryEnabled) != 0u && hit(rdram, entry, root, point, &centre))
                {
                    target.kind = Target::Kind::ListEntry;
                    target.entry = entry;
                    target.selected = entry == selected;
                    target.centre = centre;
                    return target;
                }
                entry = readWord(rdram, entry + kListEntryNext);
                if (entry == first)
                    break;
            }
            return frame == 0u ? target : promptOr(rdram, frame, root, point, target);
        }

        // The point (root space) to hand a list page's pointer request so that it selects `entry`. The request
        // (FUN_00135448) selects the first entry in ring order (+0xB4, then +0x50) whose box holds the point, the ones
        // that cannot be picked (+0x54 = 0) included, so the point must lie in no earlier entry's box. The box's centre
        // when no earlier box holds it, else the first such point of a grid over the box; false when every point of
        // the grid is in an earlier box (the yes/no dialog's message, 115 high from its top, holds the whole of Yes's
        // box), `point` then the centre: the page's up/down requests reach it instead (stepTowards).
        bool requestPoint(const uint8_t *rdram, uint32_t page, uint32_t entry, Point &point)
        {
            Affine world;
            if (!worldMatrix(rdram, entry, world))
                return false;
            const uint32_t frame = readWord(rdram, page + kListPageFrame);
            const uint32_t first = frame == 0u ? 0u : readWord(rdram, frame + kListFrameFirst);
            const Point size = widgetSize(rdram, entry);
            constexpr float kSteps[] = {0.0f, 0.25f, -0.25f, 0.4f, -0.4f};
            for (const float fy : kSteps)
                for (const float fx : kSteps)
                {
                    const Point candidate = world.apply({fx * size.x, fy * size.y});
                    bool free = true;
                    uint32_t other = first;
                    for (uint32_t i = 0u; other != 0u && other != entry && i < kMaxListEntries; ++i)
                    {
                        if (inBox(rdram, other, candidate))
                        {
                            free = false;
                            break;
                        }
                        other = readWord(rdram, other + kListEntryNext);
                        if (other == first)
                            break;
                    }
                    if (free)
                    {
                        point = candidate;
                        return true;
                    }
                }
            point = world.apply({0.0f, 0.0f});
            return false;
        }

        // The page's request (up or down) that moves its selection from `selected` one pickable entry towards `entry`
        // the shorter way round the ring (FUN_00135448 skips the entries that cannot be picked), or 0.
        uint32_t stepTowards(const uint8_t *rdram, uint32_t selected, uint32_t entry)
        {
            const auto hops = [rdram, selected, entry](uint32_t link)
            {
                uint32_t count = 0u;
                uint32_t at = selected;
                for (uint32_t i = 0u; at != 0u && i < kMaxListEntries; ++i)
                {
                    at = readWord(rdram, at + link);
                    if (at == 0u || at == selected)
                        return kMaxListEntries;
                    if (readWord(rdram, at + kListEntryEnabled) != 0u)
                        ++count;
                    if (at == entry)
                        return count;
                }
                return kMaxListEntries;
            };
            if (selected == 0u || selected == entry)
                return 0u;
            const uint32_t down = hops(kListEntryNext);
            const uint32_t up = hops(kListEntryPrevious);
            if (down == kMaxListEntries && up == kMaxListEntries)
                return 0u;
            return down <= up ? kListRequestDown : kListRequestUp;
        }

        Target findGoddardEntry(const uint8_t *rdram, uint32_t list, uint32_t root, Point point)
        {
            Target target;
            target.kind = Target::Kind::Nothing;
            target.owner = list;
            if (readWord(rdram, list + kGoddardListMode) != kGoddardListIdle)
                return target;
            const uint32_t entries = readWord(rdram, list + kGoddardListEntries);
            const uint32_t count = readWord(rdram, list + kGoddardListCount);
            if (entries == 0u || count > kMaxGoddardEntries)
                return target;
            const uint32_t selected = readWord(rdram, list + kGoddardListSelected);
            for (uint32_t i = 0u; i < count; ++i)
                if (hit(rdram, readWord(rdram, entries + 4u * i), root, point))
                {
                    target.kind = Target::Kind::GoddardEntry;
                    target.entry = i;
                    target.selected = i == selected;
                    return target;
                }
            return promptOr(rdram, list, root, point, target);
        }

        uint32_t upgradePanel(const uint8_t *rdram, uint32_t page, uint32_t index)
        {
            return readWord(rdram, page + kUpgradePanels + 4u * index);
        }

        // Whether the ability is on offer (FUN_002cca08's data, see kOfferPointer).
        bool abilityOnOffer(const uint8_t *rdram, uint32_t ability)
        {
            const uint32_t id = readWord(rdram, ability + kAbilityId);
            if (id > 15u)
                return false;
            constexpr uint32_t kHeroBlock[] = {0x4u, 0x94u, 0x124u, 0x1B4u}; // FUN_00291e20
            constexpr uint32_t kHeroOf[] = {3u, 2u, 0u, 1u};                // FUN_00293480, per group of four ids
            const uint32_t offers = readWord(rdram, kOfferPointer);
            return offers != 0u && readWord(rdram, offers + kHeroBlock[kHeroOf[id / 4u]] + kOfferStride * (id & 3u)) != 0u;
        }

        // The panel the player's cursor is on (kUpgradePanelCount when none).
        uint32_t upgradeCursorPanel(const uint8_t *rdram, uint32_t page)
        {
            for (uint32_t i = 0u; i < kUpgradePanelCount; ++i)
                if (readWord(rdram, upgradePanel(rdram, page, i) + kPanelCursor) == kPanelHasCursor)
                    return i;
            return kUpgradePanelCount;
        }

        Target findUpgradeTarget(const uint8_t *rdram, uint32_t page, uint32_t root, Point point)
        {
            Target target;
            target.kind = Target::Kind::Nothing;
            target.owner = page;
            for (uint32_t i = 0u; i < kUpgradePanelCount; ++i)
            {
                const uint32_t panel = upgradePanel(rdram, page, i);
                if (panel == 0u || !hit(rdram, readWord(rdram, panel + kPanelWidget), root, point))
                    continue;
                target.kind = Target::Kind::UpgradePanel;
                target.panel = i;
                const uint32_t abilities = readWord(rdram, panel + kPanelAbilities);
                const uint32_t count = readWord(rdram, panel + kPanelAbilityCount);
                const uint32_t list = readWord(rdram, panel + kPanelList);
                for (uint32_t a = 0u; abilities != 0u && a < count && a < kMaxAbilities; ++a)
                {
                    const uint32_t ability = readWord(rdram, abilities + 4u * a);
                    if (readWord(rdram, ability + kWidgetParent) == list && hit(rdram, ability, root, point))
                        target.row = static_cast<int32_t>(a);
                }
                target.selected = upgradeCursorPanel(rdram, page) == i &&
                                  (target.row < 0 || readWord(rdram, panel + kPanelSelected) == static_cast<uint32_t>(target.row));
                return target;
            }
            for (uint32_t i = 0u; i < kUpgradePromptCount; ++i)
            {
                const uint32_t prompt = readWord(rdram, page + kUpgradePrompts + 4u * i);
                const uint16_t button = readWord(rdram, prompt + kPromptOwnText) == 0u ? actionButton(readWord(rdram, prompt + kPromptAction)) : 0u;
                if (button != 0u && hit(rdram, prompt, root, point))
                {
                    target.kind = Target::Kind::Prompt;
                    target.button = button;
                    return target;
                }
            }
            if (hit(rdram, readWord(rdram, page + kUpgradeReadyText), root, point))
            {
                target.kind = Target::Kind::Prompt;
                target.button = kPadStart;
            }
            return target;
        }

        Target findTarget(const uint8_t *rdram, uint32_t root, Point point)
        {
            const uint32_t state = game::topState(rdram);
            const uint32_t vtable = state == 0u ? 0u : readWord(rdram, state);
            const ListPage list = activeListPage(rdram, state, vtable);
            if (list.screen != nullptr)
            {
                Target target;
                if (list.page != 0u)
                    target = findListEntry(rdram, list.page, root, point);
                else
                {
                    // A memory card screen between its questions (a timed message: nothing to pick, the left button
                    // still the hook's).
                    target.kind = Target::Kind::Nothing;
                    target.owner = state;
                }
                target.screen = list.screen;
                return target;
            }
            if (vtable == kGoddardStateVtable)
            {
                const uint32_t page = readWord(rdram, state + kGoddardPage);
                const uint32_t pageVtable = page == 0u ? 0u : readWord(rdram, page + kWidgetVtable);
                for (const uint32_t known : kGoddardListVtables)
                    if (pageVtable == known)
                        return findGoddardEntry(rdram, page, root, point);
                if (pageVtable == kUpgradePageVtable)
                    return findUpgradeTarget(rdram, page, root, point);
                if (pageVtable == kGoddardDialogVtable)
                {
                    Target nothing;
                    nothing.kind = Target::Kind::Nothing;
                    nothing.owner = page;
                    return promptOr(rdram, page, root, point, nothing);
                }
            }
            return {};
        }

        // The D-pad press that moves the upgrade page's cursor from panel `from` towards panel `to` (0 top-left, 1
        // top-right, 2 bottom-right, 3 bottom-left: the table at 0x46EF40), across first.
        uint16_t upgradePanelStep(uint32_t from, uint32_t to)
        {
            const auto column = [](uint32_t panel) { return panel == 1u || panel == 2u ? 1u : 0u; };
            const auto line = [](uint32_t panel) { return panel >= 2u ? 1u : 0u; };
            if (column(from) != column(to))
                return column(to) > column(from) ? kPadRight : kPadLeft;
            if (line(from) != line(to))
                return line(to) > line(from) ? kPadDown : kPadUp;
            return 0u;
        }

        const char *kindName(Target::Kind kind)
        {
            switch (kind)
            {
            case Target::Kind::None:
                return "unknown screen";
            case Target::Kind::Nothing:
                return "nothing";
            case Target::Kind::ListEntry:
                return "list entry";
            case Target::Kind::GoddardEntry:
                return "Goddard entry";
            case Target::Kind::UpgradePanel:
                return "upgrade panel";
            case Target::Kind::Prompt:
                return "prompt";
            }
            return "?";
        }

        // The hook's state between frames (EE thread only).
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
                // The last device used wins: the mouse counts from its first move, any key or controller press hands the
                // menus back to them (and drops what the mouse was still steering towards).
                if (m_presence.track(mouse))
                    setAim({}, {});
                const bool menus = !game::inGameplay(rdram) && !game::moviePlaying(rdram);
                if ((mouse.moved || mouse.presses[ps2x::pointer::Left] != 0u || mouse.presses[ps2x::pointer::Right] != 0u ||
                     mouse.wheel != 0) && game::topStateVtable(rdram) == kFrontEndStateVtable)
                    game::writeFloat(rdram, game::topState(rdram) + kFrontEndIdleTime, 0.0f);

                Target target;
                const uint32_t context = readWord(rdram, kGuiContextPointer);
                const uint32_t root = context == 0u ? 0u : readWord(rdram, context + kGuiRoot);
                if (menus && root != 0u && !mouse.hostUi)
                {
                    // The cursor in the root's space (the picture shows all of it).
                    const Point point{mouse.x * readFloat(rdram, root + kWidgetWidth), mouse.y * readFloat(rdram, root + kWidgetHeight)};
                    target = findTarget(rdram, root, point);
                    if (!mouse.inside && target.kind != Target::Kind::None)
                        target = {Target::Kind::Nothing};
                    target.point = point;
                }
                const bool known = target.kind != Target::Kind::None;

                // A click on an entry picks it (highlight it, then one Cross press through the game's own confirm). On the
                // upgrade page the wheel scrolls the hero's abilities (the left stick's Up/Down there).
                const bool upgrade = known && game::upgradePageOpen(rdram);
                if (!known)
                    setAim({}, {});
                if (upgrade && mouse.wheel != 0)
                {
                    setAim({}, {});
                    const int32_t steps = mouse.wheel > 0 ? std::min(mouse.wheel, 4) : std::max(mouse.wheel, -4);
                    for (int32_t i = 0; i < (steps > 0 ? steps : -steps); ++i)
                        ps2x::pointer::pressPadButtons(0u, kUpgradePressVblanks, 0u,
                                                       steps > 0 ? ps2x::pointer::Stick::LeftUp : ps2x::pointer::Stick::LeftDown);
                }
                // Hovering sets the aim the highlight steers to; it stays when the mouse rests. Dragging a slider
                // moves the value with the cursor.
                const bool dragging = (mouse.held & (1u << ps2x::pointer::Left)) != 0u && m_action.kind == Action::Kind::Slider;
                if (dragging && mouse.moved)
                {
                    float value = 0.0f;
                    if (sliderValueAt(rdram, m_aim.entry, root, target.point, false, value))
                        m_action.slider = value;
                }
                else if (mouse.moved && known && !target.same(m_aim))
                    setAim(target.pickable() && target.kind != Target::Kind::Prompt ? target : Target{}, {});
                for (uint32_t i = 0u; known && i < mouse.presses[ps2x::pointer::Left]; ++i)
                {
                    m_presence.clicked();
                    if (target.kind == Target::Kind::Prompt)
                    {
                        ps2x::pointer::pressPadButtons(target.button);
                        if (m_log)
                            std::fprintf(stderr, "[menus] click on the prompt for pad button %04x\n", target.button);
                        continue;
                    }
                    if (!target.pickable())
                        continue;
                    const Action action = target.kind == Target::Kind::ListEntry ? clickAction(rdram, target.entry, root, target.point)
                                                                                 : Action{Action::Kind::Confirm};
                    setAim(target, action);
                    if (m_log)
                        std::fprintf(stderr, "[menus] click on %s %08x/%u row %d of %08x: action %d (%u, %.2f)\n", kindName(target.kind),
                                     target.entry, target.panel, target.row, target.owner, static_cast<int>(action.kind), action.toggle,
                                     action.slider);
                }
                // Held on a slider, the press of this frame included: a press on the knob itself (the value it asks for
                // already there) starts a drag rather than ending as a click.
                steer(rdram, root, (mouse.held & (1u << ps2x::pointer::Left)) != 0u && m_action.kind == Action::Kind::Slider);

                if (m_log && !target.same(m_last))
                    std::fprintf(stderr, "[menus] cursor %.3f,%.3f%s over %s %08x/%u row %d of %08x%s%s%s\n", mouse.x, mouse.y,
                                 mouse.inside ? "" : " (off the picture)", kindName(target.kind), target.entry, target.panel,
                                 target.row, target.owner, target.selected ? " (highlighted)" : "", target.screen ? " on the " : "",
                                 target.screen ? target.screen : "");
                m_last = target;

                // The cursor shows only on a screen the hook knows (a menu the mouse can point at; not an in-game cutscene,
                // a dialog box, a loading screen or the title), and only while the mouse is the device in use. On such a
                // screen the left button is the hook's (a click on an entry picks it, a click elsewhere does nothing; elsewhere
                // it stays the binding), and on the upgrade page the wheel too (it scrolls the hero's abilities: the left
                // stick's Up/Down there; its D-pad, which the menus' wheel binding presses, changes hero).
                m_presence.show(known, ps2x::pointer::kBindLeft | (upgrade ? ps2x::pointer::kBindWheel : 0u), m_log);
            }

        private:
            // Moves the game's highlight towards the aim the way the game itself would, then confirms it if a click
            // asked for it: a list page through its own pointer request (its update selects the entry under the point),
            // a Goddard list through its selected index (its update moves the highlight there), the upgrade page through
            // pad presses, one at a time, each after the game took the previous one.
            void steer(uint8_t *rdram, uint32_t root, bool dragging)
            {
                if (m_aim.kind == Target::Kind::None)
                    return;
                ++m_aimFrames;
                if (ps2x::pointer::pendingPadPresses() != 0u)
                    return;
                // The screen may have changed under a resting mouse: steer by what is there now.
                const Target now = refresh(rdram, root);
                if (now.kind != m_aim.kind || now.owner != m_aim.owner)
                {
                    setAim({}, {});
                    return;
                }
                switch (m_aim.kind)
                {
                case Target::Kind::ListEntry:
                    if (!now.selected && now.covered)
                    {
                        // An earlier entry's box holds all of this one's: one up/down request a frame, as the page's
                        // own event handler would set it.
                        const uint32_t frame = readWord(rdram, m_aim.owner + kListPageFrame);
                        const uint32_t step = stepTowards(rdram, readWord(rdram, frame + kListFrameSelected), m_aim.entry);
                        if (step != 0u && readWord(rdram, m_aim.owner + kListPageRequests) == 0u)
                            game::writeWord(rdram, m_aim.owner + kListPageRequests, step);
                        return;
                    }
                    if (!now.selected)
                    {
                        game::writeFloat(rdram, m_aim.owner + kListPagePointX, now.centre.x);
                        game::writeFloat(rdram, m_aim.owner + kListPagePointY, now.centre.y);
                        game::writeWord(rdram, m_aim.owner + kListPageRequests,
                                        readWord(rdram, m_aim.owner + kListPageRequests) | kListRequestPoint);
                        return; // its update takes the request; act on a later frame
                    }
                    if (!adjustOption(rdram, dragging))
                        return;
                    break;
                case Target::Kind::GoddardEntry:
                    if (!now.selected)
                    {
                        game::writeWord(rdram, m_aim.owner + kGoddardListSelected, m_aim.entry);
                        return;
                    }
                    break;
                case Target::Kind::UpgradePanel:
                    if (!steerUpgrade(rdram))
                        return;
                    break;
                default:
                    setAim({}, {});
                    return;
                }
                if (m_log)
                    std::fprintf(stderr, "[menus] highlight on the target after %u vblank(s)\n", m_aimFrames);
                if (m_action.kind == Action::Kind::Confirm)
                {
                    ps2x::pointer::pressPadButtons(kPadCross);
                    if (m_log)
                        std::fprintf(stderr, "[menus] confirm (Cross)\n");
                }
                setAim({}, {});
            }

            // A selected option entry towards the clicked value, one left/right request per update (the entry's own
            // handler moves it); true once there (or for any other action).
            bool adjustOption(uint8_t *rdram, bool dragging)
            {
                const uint32_t page = m_aim.owner;
                const uint32_t entry = m_aim.entry;
                uint32_t request = 0u;
                if (m_action.kind == Action::Kind::Toggle)
                {
                    if (readWord(rdram, entry + kToggleValue) != m_action.toggle)
                        request = kListRequestRight;
                }
                else if (m_action.kind == Action::Kind::Slider)
                {
                    const float value = readFloat(rdram, entry + kSliderValue);
                    const float step = readFloat(rdram, kSliderStep);
                    if (step > 0.0f && std::fabs(value - m_action.slider) > 0.5f * step)
                        request = m_action.slider < value ? kListRequestLeft : kListRequestRight;
                    else if (dragging)
                        return false; // keep following the cursor while the button is down
                }
                if (request == 0u)
                    return true;
                if (!dragging && ++m_actionFrames > kMaxActionFrames)
                {
                    setAim({}, {});
                    return false;
                }
                // The handlers compare the whole request word: only when nothing else is asked this update.
                if (readWord(rdram, page + kListPageRequests) == 0u)
                    game::writeWord(rdram, page + kListPageRequests, request);
                return false;
            }

            void setAim(const Target &aim, const Action &action)
            {
                m_aim = aim;
                m_action = action;
                m_actionFrames = 0u;
                m_aimFrames = 0u;
                m_lastStep = {};
            }

            // The aim's entry as the game shows it now (its centre, whether it is highlighted).
            Target refresh(const uint8_t *rdram, uint32_t root) const
            {
                Target now = m_aim;
                now.kind = Target::Kind::Nothing;
                switch (m_aim.kind)
                {
                case Target::Kind::ListEntry:
                {
                    const uint32_t state = game::topState(rdram);
                    if (activeListPage(rdram, state, state == 0u ? 0u : readWord(rdram, state)).page != m_aim.owner)
                        return now;
                    const uint32_t frame = readWord(rdram, m_aim.owner + kListPageFrame);
                    Point centre;
                    if (!drawn(rdram, m_aim.entry, root))
                        return now;
                    Affine world;
                    if (!worldMatrix(rdram, m_aim.entry, world))
                        return now;
                    now.covered = !requestPoint(rdram, m_aim.owner, m_aim.entry, centre);
                    now.kind = m_aim.kind;
                    now.centre = centre; // where the page's pointer request selects the entry (requestPoint)
                    now.selected = readWord(rdram, frame + kListFrameSelected) == m_aim.entry;
                    return now;
                }
                case Target::Kind::GoddardEntry:
                {
                    const uint32_t state = game::topState(rdram);
                    if (readWord(rdram, state) != kGoddardStateVtable || readWord(rdram, state + kGoddardPage) != m_aim.owner ||
                        readWord(rdram, m_aim.owner + kGoddardListMode) != kGoddardListIdle)
                        return now;
                    now.kind = m_aim.kind;
                    now.selected = readWord(rdram, m_aim.owner + kGoddardListSelected) == m_aim.entry;
                    return now;
                }
                case Target::Kind::UpgradePanel:
                {
                    const uint32_t state = game::topState(rdram);
                    if (readWord(rdram, state) != kGoddardStateVtable || readWord(rdram, state + kGoddardPage) != m_aim.owner)
                        return now;
                    now.kind = m_aim.kind;
                    return now;
                }
                default:
                    return now;
                }
            }

            // One step of the upgrade page towards the aim's panel and ability; true once the highlight is on it.
            bool steerUpgrade(uint8_t *rdram)
            {
                const uint32_t page = m_aim.owner;
                const uint32_t cursor = upgradeCursorPanel(rdram, page);
                if (cursor >= kUpgradePanelCount)
                    return false; // between panels
                if (cursor != m_aim.panel)
                {
                    const uint16_t step = upgradePanelStep(cursor, m_aim.panel);
                    if (step == 0u || m_lastStep.panel == cursor + 1u)
                    {
                        // The previous press did not move the cursor (that panel has another player's cursor): give up.
                        setAim({}, {});
                        return false;
                    }
                    m_lastStep = {cursor + 1u, 0u};
                    ps2x::pointer::pressPadButtons(step, kUpgradePressVblanks);
                    return false;
                }
                const uint32_t panel = upgradePanel(rdram, page, cursor);
                if (m_aim.row < 0)
                {
                    m_action = {}; // a click on the panel off its abilities only moves the cursor there
                    return true;
                }
                if (readWord(rdram, panel + kPanelMode) != kPanelIdle)
                    return false;
                const uint32_t selected = readWord(rdram, panel + kPanelSelected);
                const uint32_t row = static_cast<uint32_t>(m_aim.row);
                if (selected == row)
                    return true;
                // An ability in view and on offer: select it the way the panel's update shows it (see kAbilityHighlight).
                const uint32_t abilities = readWord(rdram, panel + kPanelAbilities);
                const uint32_t count = readWord(rdram, panel + kPanelAbilityCount);
                const uint32_t ability = row < count ? readWord(rdram, abilities + 4u * row) : 0u;
                if (ability == 0u || readWord(rdram, ability + kWidgetParent) != readWord(rdram, panel + kPanelList) ||
                    !abilityOnOffer(rdram, ability))
                {
                    setAim({}, {});
                    return false;
                }
                if (selected < count)
                {
                    const uint32_t previous = readWord(rdram, abilities + 4u * selected);
                    const uint32_t highlight = readWord(rdram, previous + kAbilityHighlight);
                    if (highlight != 0u)
                    {
                        game::writeWord(rdram, highlight + kWidgetFlags, readWord(rdram, highlight + kWidgetFlags) & ~kWidgetDrawn);
                        game::writeWord(rdram, previous + kAbilityLit, 0u);
                    }
                }
                game::writeWord(rdram, panel + kPanelSelected, row);
                return true;
            }

            struct Step
            {
                uint32_t panel = 0u;    // 1 + the panel the previous press started from (0: none)
                uint32_t selected = 0u; // 1 + the ability selected then (0: a panel move)
            };

            PS2Runtime &m_runtime;
            const bool m_log;
            menu_mouse::Presence m_presence; // the device in use, the cursor, the bindings held back
            static constexpr uint32_t kMaxActionFrames = 120u; // an option that does not move gives up after two seconds

            Target m_aim;   // what the highlight steers to (kind None: nothing)
            Action m_action; // what a click asked for once the highlight is on it
            uint32_t m_actionFrames = 0u;
            uint32_t m_aimFrames = 0u; // vblanks since the aim was set (the log's measure of how fast hover lands)
            Step m_lastStep;
            Target m_last;
        };
    }

    void installPointer(PS2Runtime &runtime)
    {
        if (!menu_mouse::enabled())
        {
            std::fprintf(stderr, "[menus] mouse pointer off (REUNITE_MENU_POINTER=0)\n");
            return;
        }
        ps2x::pointer::setCursorHidden(true);
        static Pointer pointer(runtime);
        ps2x::pnach::addFrameHook([]() { pointer.frame(); });
        std::fprintf(stderr, "[menus] mouse pointer on: hover highlights, a click on an entry picks it\n");
    }
}
