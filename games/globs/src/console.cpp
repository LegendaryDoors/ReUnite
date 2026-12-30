// The game's developer console on the PC's keyboard. The retail game still has all of it:
// AConsoleState, a text console with a history, completion, the developer variables by name and a few commands, opened over
// any screen that allows it by the key left of 1 of a keyboard. Only a keyboard is missing: the game asks its input
// manager for a device of its keyboard class, and the PS2 version never makes one. This is that device: an object in the
// port's guest memory with the four methods the game calls, answered here from the keys typed (ps2x::keyboard). Every key's
// meaning stays the game's: ` opens and closes, Escape closes, Return runs the line, Backspace, Tab completes, Up and Down
// go through the history.
#include "extras.h"

#include "game_state.h"
#include "ps2_runtime.h"
#include "runtime/ps2_keyboard.h"
#include "runtime/ps2_pnach.h"
#include "runtime/ps2_port_memory.h"

#include <chrono>
#include <cstdio>

namespace reunite::globs
{
    namespace
    {
        using guest::readWord;
        using guest::writeHalf;
        using guest::writeWord;
        using ps2x::keyboard::Key;

        // Input_FindDevice 0x259390 (a0 the input manager, a1 a class, a2 which one of them): v0 the device or 0. The
        // keyboard's class, its class object at 0x412940, has none on the PS2.
        constexpr uint32_t kFindDevice = 0x259390u;
        constexpr uint32_t kKeyboardClass = 0x412940u;
        // The methods of a device the game calls: its class (vtable +0x08), a key held (+0x4C, a1 the key), the device
        // in use (+0x58), a key's text in UTF-16 (+0x70, a1 the key). Every state's key check KeySet_Update 0x1075D0 asks
        // +0x58 first, then +0x4C for each key it watches; the console's action map asks +0x4C too (0x106960).
        constexpr uint32_t kSlotClass = 0x08u;
        constexpr uint32_t kSlotHeld = 0x4Cu;
        constexpr uint32_t kSlotInUse = 0x58u;
        constexpr uint32_t kSlotText = 0x70u;
        constexpr uint32_t kVtableBytes = 0x80u;
        constexpr uint32_t kKeySetUpdate = 0x1075D0u;
        constexpr uint32_t kKeySetUpdateEnd = 0x107778u;
        // An empty function of the game's (the command mem_show_stats, compiled out), for every other method; and guest
        // addresses for the four: padding after two short functions, where the game has no code.
        constexpr uint32_t kEmptyFunction = 0x119DD0u;
        constexpr uint32_t kGetClass = 0x119DD8u;
        constexpr uint32_t kIsHeld = 0x119DDCu;
        constexpr uint32_t kIsInUse = 0x12B138u;
        constexpr uint32_t kKeyText = 0x12B13Cu;

        // The game's key codes: 0x20001-0x2007F, those its console gives a meaning named here (its action map +0x20).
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
        constexpr uint32_t kTexts = kDevice + 0x100u; // 4 bytes a key: its character and the end
        static_assert(0x100u + 4u * kKeyCount <= kPortModelName - kPortConsole);

        PS2Runtime::RecompiledFunction g_findDevice = nullptr;

        bool isNamedKey(uint32_t key)
        {
            return key == kKeyEscape || key == kKeyBackspace || key == kKeyTab || key == kKeyReturn || key == kKeyBackquote ||
                   key == kKeyUp || key == kKeyDown;
        }

        // The other codes stand for characters, not keys (the PC's own layout has already made one of each press): the
        // printable ones in order, without ` and ~ (the console's own key). 0: none.
        char keyCharacter(uint32_t key)
        {
            char next = ' ';
            for (uint32_t k = kFirstKey; k < kFirstKey + kKeyCount; ++k)
            {
                if (isNamedKey(k))
                    continue;
                if (next == '`')
                    ++next;
                if (next >= '~')
                    return 0;
                if (k == key)
                    return next;
                ++next;
            }
            return 0;
        }

        uint32_t characterKey(char character)
        {
            for (uint32_t k = kFirstKey; k < kFirstKey + kKeyCount; ++k)
                if (!isNamedKey(k) && keyCharacter(k) == character)
                    return k;
            return 0u;
        }

        uint32_t eventKey(const ps2x::keyboard::Event &event)
        {
            switch (event.key)
            {
            case Key::Character: return characterKey(event.character);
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

        // One press at a time, held until the game has seen it and then let go for long enough that it sees that too (its
        // checks are edge triggered, a key's four states one update apart). A round is one KeySet_Update: the console's
        // update makes two, its keys' and its state's.
        constexpr uint32_t kReleasedRounds = 4u;
        constexpr uint32_t kUnseenRounds = 240u;
        constexpr std::chrono::milliseconds kStaleOpen{500}; // a ` pressed where no console opens is not kept for later
        uint32_t g_key = 0u;
        bool g_seen = false;
        bool g_forKeySet = false; // which of the two may see it (isHeld)
        uint32_t g_rounds = 0u;
        bool g_consoleOpen = false;

        void nextRound()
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
            while (g_key == 0u && ps2x::keyboard::next(event))
                if (g_consoleOpen || std::chrono::steady_clock::now() - event.time < kStaleOpen)
                    g_key = eventKey(event);
            // The ` that opened the console is not also the one that closes it: decided once, as the press comes.
            g_forKeySet = !isNamedKey(g_key) || (g_key == kKeyBackquote && !g_consoleOpen);
            g_seen = false;
            g_rounds = 0u;
        }

        void returnWord(R5900Context *ctx, uint32_t value)
        {
            ctx->r[2] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(value)));
            ctx->pc = getRegU32(ctx, 31);
        }

        void getClass(uint8_t *, R5900Context *ctx, PS2Runtime *)
        {
            returnWord(ctx, kKeyboardClass);
        }

        void isInUse(uint8_t *, R5900Context *ctx, PS2Runtime *)
        {
            nextRound();
            returnWord(ctx, 1u);
        }

        // The characters and the ` that opens the console belong to the key sets, the console's own keys (` too, to close
        // it) to its action map: both ask for all of them.
        void isHeld(uint8_t *, R5900Context *ctx, PS2Runtime *)
        {
            const uint32_t key = getRegU32(ctx, 5);
            const uint32_t caller = getRegU32(ctx, 31);
            const bool keySet = caller >= kKeySetUpdate && caller < kKeySetUpdateEnd;
            const bool held = key == g_key && keySet == g_forKeySet && extrasOn();
            g_seen |= held;
            returnWord(ctx, held ? 1u : 0u);
        }

        void keyText(uint8_t *, R5900Context *ctx, PS2Runtime *)
        {
            const uint32_t index = getRegU32(ctx, 5) - kFirstKey;
            returnWord(ctx, kTexts + 4u * (index < kKeyCount ? index : 0u));
        }

        // The device's memory, written unless it is there (a save state made without it comes back without it).
        void writeDevice(uint8_t *rdram)
        {
            if (readWord(rdram, kDevice) == kVtable && readWord(rdram, kVtable + kSlotText) == kKeyText &&
                readWord(rdram, kTexts) == static_cast<uint32_t>(keyCharacter(kFirstKey)))
                return;
            for (uint32_t slot = 0u; slot < kVtableBytes; slot += 4u)
                writeWord(rdram, kVtable + slot, kEmptyFunction);
            writeWord(rdram, kVtable + kSlotClass, kGetClass);
            writeWord(rdram, kVtable + kSlotHeld, kIsHeld);
            writeWord(rdram, kVtable + kSlotInUse, kIsInUse);
            writeWord(rdram, kVtable + kSlotText, kKeyText);
            for (uint32_t i = 0u; i < kKeyCount; ++i)
                writeWord(rdram, kTexts + 4u * i, static_cast<uint32_t>(keyCharacter(kFirstKey + i)));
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
    }

    // The device is there whatever the setting (a save state made with it holds pointers to it); without EXTRAS no key is
    // ever held on it, so the console does not open.
    void installConsole(PS2Runtime &runtime)
    {
        g_findDevice = runtime.lookupFunction(kFindDevice);
        if (!g_findDevice || !runtime.replaceFunction(kFindDevice, &findDevice) || !runtime.registerFunction(kGetClass, &getClass) ||
            !runtime.registerFunction(kIsHeld, &isHeld) || !runtime.registerFunction(kIsInUse, &isInUse) ||
            !runtime.registerFunction(kKeyText, &keyText))
        {
            std::fprintf(stderr, "[console] the input manager's functions are not in the recompiled code: off\n");
            return;
        }
        ps2x::pnach::addFrameHook([&runtime]()
                                  {
                                      const uint8_t *rdram = runtime.memory().getRDRAM();
                                      const bool open = rdram && inputMode(rdram) == kModeConsole;
                                      if (open == g_consoleOpen)
                                          return;
                                      g_consoleOpen = open;
                                      ps2x::keyboard::capture(open);
                                      std::fprintf(stderr, "[console] %s\n", open ? "opened" : "closed");
                                  });
        if (extrasOn())
            std::fprintf(stderr, "[console] on: the key left of 1 opens it\n");
    }
}
