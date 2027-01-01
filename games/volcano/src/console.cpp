// The game's developer console on the PC's keyboard, with [Gameplay] LevelSelect=2.
// As Globs of Doom's (games/globs/src/console.cpp), its later self: AConsoleState, a text console with a history, completion, 30
// developer variables by name and seven commands, opened over nearly every screen by the key left of 1 of a keyboard. Only a
// keyboard is missing: the game asks its input manager for a device of its keyboard class and the PS2 has none. This is that
// device: an object in the port's guest memory with the four methods the game calls. Every key's meaning stays the game's:
// ` opens and closes, Escape closes, Return runs the line, Backspace, Tab completes, Up and Down go through the history. A
// character is typed on the key it has on an American keyboard (the game's codes are the PC's scan codes + 0x20004), so that the
// path editor's own keys (C, L, + and -) are the right ones too.
// The path editor (the console's network_edit) is left by its own Quit button, which wants a PC's mouse: Escape does it here (ours).
#include "extras.h"

#include "game_state.h"
#include "guest_chain.h"
#include "guest_ram.h"
#include "ps2_runtime.h"
#include "runtime/ps2_keyboard.h"
#include "runtime/ps2_pnach.h"
#include "runtime/ps2_port_memory.h"
#include "runtime/ps2_port_message.h"

#include <chrono>
#include <cstdio>
#include <string_view>

namespace reunite::volcano
{
    namespace
    {
        using guest::readWord;
        using guest::writeWord;
        using ps2x::keyboard::Key;

        constexpr uint32_t kConsoleStateVtable = 0x2FFA58u; // AConsoleState (constructor 0x111AA0)
        constexpr uint32_t kPathEditorVtable = 0x31DCF0u;   // AAINetworkCreationState (the command network_edit)
        constexpr uint32_t kEditorUpdate = 0x258F30u;

        // Input_FindDevice 0x29B1C0 (a0 the input manager, a1 a class, a2 which one of them): v0 the device or 0.
        constexpr uint32_t kFindDevice = 0x29B1C0u;
        constexpr uint32_t kKeyboardClass = 0x359380u;
        // The methods the game calls on it: its class (vtable +0x08), a key held (+0x4C, a1 the key), the device in use (+0x58),
        // a key's text in UTF-16 (+0x70, a1 the key). KeySet_Update 0x108130 asks +0x58 first, then +0x4C for each key it
        // watches; the console's action map asks +0x4C too (0x107428).
        constexpr uint32_t kSlotClass = 0x08u;
        constexpr uint32_t kSlotHeld = 0x4Cu;
        constexpr uint32_t kSlotInUse = 0x58u;
        constexpr uint32_t kSlotText = 0x70u;
        constexpr uint32_t kVtableBytes = 0x80u;
        constexpr uint32_t kKeySetUpdate = 0x108130u;
        constexpr uint32_t kKeySetUpdateEnd = 0x1082B0u;
        // An empty function of the game's for every other method, and guest addresses for the four: the padding after 0x281920.
        constexpr uint32_t kEmptyFunction = 0x118000u;
        constexpr uint32_t kGetClass = 0x281928u;
        constexpr uint32_t kIsHeld = 0x28192Cu;
        constexpr uint32_t kIsInUse = 0x281930u;
        constexpr uint32_t kKeyText = 0x281934u;

        // A state's own key set at +0x14, watching ` alone: its keys (+0, a key and its state each), how many (+4), its device (+0xC).
        constexpr uint32_t kStateKeySet = 0x14u;

        // The game's key codes: a PC scan code + 0x20004, 0x20001-0x2007F watched by the console.
        constexpr uint32_t kScanCode = 0x20004u;
        constexpr uint32_t kFirstKey = 0x20001u;
        constexpr uint32_t kKeyCount = 0x7Fu;
        constexpr uint32_t kKeyEscape = 0x20005u;
        constexpr uint32_t kKeyBackspace = 0x20012u;
        constexpr uint32_t kKeyTab = 0x20013u;
        constexpr uint32_t kKeyReturn = 0x20020u;
        constexpr uint32_t kKeyBackquote = 0x2002Du;
        constexpr uint32_t kKeyUp = 0x20072u;
        constexpr uint32_t kKeyDown = 0x20077u;

        constexpr uint32_t kDevice = ps2x::port_memory::kBase + kPortConsole;
        constexpr uint32_t kVtable = kDevice + 0x10u;
        constexpr uint32_t kTexts = kDevice + 0x100u; // 4 bytes a key: the character last typed on it and the end
        static_assert(0x100u + 4u * kKeyCount <= kPortExtras - kPortConsole);

        PS2Runtime::RecompiledFunction g_findDevice = nullptr;
        PS2Runtime::RecompiledFunction g_editorUpdate = nullptr;
        bool g_editorOpen = false;
        bool g_leaveEditor = false;

        // The scan code of the key a character sits on (0: none; ` and ~ are the console's own key).
        uint32_t scanCode(char character)
        {
            struct Row
            {
                std::string_view plain, shifted;
                uint32_t first;
            };
            static constexpr Row kRows[] = {{"1234567890", "!@#$%^&*()", 0x02u}, {"=", "", 0x0Du},           {"qwertyuiop[]", "QWERTYUIOP{}", 0x10u},
                                            {"asdfghjkl;'", "ASDFGHJKL:\"", 0x1Eu}, {"\\zxcvbnm,./", "|ZXCVBNM<>?", 0x2Bu},
                                            {" ", "", 0x39u},                       {"_", "", 0x0Cu},          {"-", "", 0x4Au}, {"+", "", 0x4Eu}};
            for (const Row &row : kRows)
                for (const std::string_view keys : {row.plain, row.shifted})
                    if (const size_t at = keys.find(character); character != 0 && at != std::string_view::npos)
                        return row.first + static_cast<uint32_t>(at);
            return 0u;
        }

        uint32_t eventKey(const ps2x::keyboard::Event &event)
        {
            switch (event.key)
            {
            case Key::Character:
            {
                const uint32_t code = scanCode(event.character);
                return code != 0u ? kScanCode + code : 0u;
            }
            case Key::Backquote: return kKeyBackquote;
            case Key::Escape: return kKeyEscape;
            case Key::Backspace: return kKeyBackspace;
            case Key::Tab: return kKeyTab;
            case Key::Enter: return kKeyReturn;
            case Key::Up: return kKeyUp;
            case Key::Down: return kKeyDown;
            }
            return 0u;
        }

        // One press at a time, held until the game has seen it and then let go for long enough that it sees that too (its checks
        // are edge triggered, a key's four states one update apart). A round is one KeySet_Update: the console's update makes
        // two, its keys' and its state's.
        constexpr uint32_t kReleasedRounds = 4u;
        constexpr uint32_t kUnseenRounds = 240u;
        constexpr std::chrono::milliseconds kStaleOpen{500}; // a ` pressed where no console opens is not kept for later
        uint32_t g_key = 0u;
        bool g_seen = false;
        bool g_forKeySet = false; // which of the two may see it (isHeld)
        uint32_t g_rounds = 0u;
        bool g_consoleOpen = false;
        bool g_typing = false; // the console or the path editor is up: the keyboard is theirs

        void nextRound(uint8_t *rdram)
        {
            if (g_key != 0u)
            {
                if (!g_seen && ++g_rounds < kUnseenRounds)
                    return;
                g_key = 0u;
                g_rounds = kReleasedRounds;
                return;
            }
            if (g_rounds != 0u)
            {
                --g_rounds;
                return;
            }
            ps2x::keyboard::Event event;
            bool character = false;
            while (g_key == 0u && ps2x::keyboard::next(event))
                if (g_typing || std::chrono::steady_clock::now() - event.time < kStaleOpen)
                {
                    g_key = eventKey(event);
                    character = event.key == Key::Character;
                }
            if (character && g_key != 0u)
                writeWord(rdram, kTexts + 4u * (g_key - kFirstKey), static_cast<uint32_t>(static_cast<unsigned char>(event.character)));
            // The ` that opened the console is not also the one that closes it: decided once, as the press comes.
            g_forKeySet = character || (g_key == kKeyBackquote && !g_consoleOpen);
            g_seen = false;
            g_rounds = 0u;
        }

        void returnWord(R5900Context *ctx, uint32_t value)
        {
            ctx->r[2] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(value)));
            ctx->pc = getRegU32(ctx, 31);
        }

        void getClass(uint8_t *, R5900Context *ctx, PS2Runtime *) { returnWord(ctx, kKeyboardClass); }

        void isInUse(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
        {
            nextRound(rdram);
            returnWord(ctx, 1u);
        }

        // The characters and the ` that opens the console belong to the key sets, the console's own keys (` too, to close it) to
        // its action map: both ask for all of them.
        void isHeld(uint8_t *, R5900Context *ctx, PS2Runtime *)
        {
            const uint32_t key = getRegU32(ctx, 5);
            const uint32_t caller = getRegU32(ctx, 31);
            const bool keySet = caller >= kKeySetUpdate && caller < kKeySetUpdateEnd;
            const bool held = g_key != 0u && key == g_key && keySet == g_forKeySet;
            g_seen |= held;
            returnWord(ctx, held ? 1u : 0u);
        }

        void keyText(uint8_t *, R5900Context *ctx, PS2Runtime *)
        {
            const uint32_t index = getRegU32(ctx, 5) - kFirstKey;
            returnWord(ctx, kTexts + 4u * (index < kKeyCount ? index : 0u));
        }

        // The device's memory, written unless it is there (a quick state made without it comes back without it).
        void writeDevice(uint8_t *rdram)
        {
            if (readWord(rdram, kDevice) == kVtable && readWord(rdram, kVtable + kSlotText) == kKeyText)
                return;
            for (uint32_t slot = 0u; slot < kVtableBytes; slot += 4u)
                writeWord(rdram, kVtable + slot, kEmptyFunction);
            writeWord(rdram, kVtable + kSlotClass, kGetClass);
            writeWord(rdram, kVtable + kSlotHeld, kIsHeld);
            writeWord(rdram, kVtable + kSlotInUse, kIsInUse);
            writeWord(rdram, kVtable + kSlotText, kKeyText);
            for (uint32_t i = 0u; i < kKeyCount; ++i)
                writeWord(rdram, kTexts + 4u * i, 0u);
            writeWord(rdram, kDevice, kVtable);
        }

        void findDevice(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (getRegU32(ctx, 5) == kKeyboardClass)
            {
                writeDevice(rdram);
                returnWord(ctx, getRegU32(ctx, 6) == 0u ? kDevice : 0u);
                return;
            }
            ctx->pc = kFindDevice;
            g_findDevice(rdram, ctx, runtime);
        }

        void frame(uint8_t *rdram)
        {
            const uint32_t top = topState(rdram);
            const uint32_t vtable = topStateVtable(rdram);
            // A state holds the keyboard it found when it was made: in a quick state from a program without one, none.
            if (top != 0u && vtable != 0u)
            {
                const uint32_t keys = readWord(rdram, top + kStateKeySet);
                if (keys >= 0x100000u && keys < 0x2000000u - 8u && readWord(rdram, top + kStateKeySet + 4u) == 1u &&
                    readWord(rdram, keys) == kKeyBackquote && readWord(rdram, top + kStateKeySet + 0xCu) == 0u)
                {
                    writeDevice(rdram);
                    writeWord(rdram, top + kStateKeySet + 0xCu, kDevice);
                    std::fprintf(stderr, "[console] the keyboard given to the state 0x%X (table 0x%X)\n", top, vtable);
                }
            }
            const bool typing = vtable == kConsoleStateVtable || vtable == kPathEditorVtable;
            if (typing != g_typing)
                ps2x::keyboard::capture(typing);
            g_typing = typing;
            if ((vtable == kPathEditorVtable) != g_editorOpen)
            {
                g_editorOpen = !g_editorOpen;
                ps2x::message::show(g_editorOpen ? "The developers' path editor.  Its buttons want a mouse that the PS2 never had.\n"
                                                   "C: a free camera, moved with the sticks   Escape: back to the game"
                                                 : "",
                                    12.0f);
            }
            g_leaveEditor = g_editorOpen && (g_leaveEditor || g_key == kKeyEscape);
            if ((vtable == kConsoleStateVtable) != g_consoleOpen)
            {
                g_consoleOpen = !g_consoleOpen;
                std::fprintf(stderr, "[console] %s\n", g_consoleOpen ? "opened" : "closed");
            }
        }

        // The path editor's update(time, the editor), 1 when it is done.
        void editorUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_leaveEditor)
            {
                g_leaveEditor = false;
                guest::returnWord(ctx, 1u);
                return;
            }
            ctx->pc = kEditorUpdate;
            g_editorUpdate(rdram, ctx, runtime);
        }
    }

    void installConsole(PS2Runtime &runtime)
    {
        if (!extrasOn())
            return;
        g_findDevice = runtime.lookupFunction(kFindDevice);
        g_editorUpdate = runtime.lookupFunction(kEditorUpdate);
        if (!g_findDevice || !g_editorUpdate || !runtime.replaceFunction(kFindDevice, &findDevice) ||
            !runtime.replaceFunction(kEditorUpdate, &editorUpdate) || !runtime.registerFunction(kGetClass, &getClass) ||
            !runtime.registerFunction(kIsHeld, &isHeld) || !runtime.registerFunction(kIsInUse, &isInUse) ||
            !runtime.registerFunction(kKeyText, &keyText))
        {
            std::fprintf(stderr, "[console] the input manager's functions are not in the recompiled code: off\n");
            return;
        }
        ps2x::pnach::addFrameHook([&runtime]()
                                  {
                                      if (uint8_t *rdram = runtime.memory().getRDRAM())
                                          frame(rdram);
                                  });
        std::fprintf(stderr, "[console] on: the key left of 1 opens it\n");
    }
}
