// The Cheats page: F2 opens it over the game at any time, which stands still meanwhile. Two kinds:
// - the game's own, six of the eight that change the play (their codes are dialled as faces on the Hub's Upgrade Machine). The
//   game asks Cheats_IsOn for each; the page answers in its place, so the saved game never holds a cheat switched on here. The two
//   left out, all the coins and all the levels, are not switches but gifts, which the saved game would keep.
// - variables of the developers' that the game still reads (console_vars.py lists them) and that were seen to work, written at
//   every vblank while they are not at their usual value, and set back once.
// Everything is off when the program starts.
#include "cheats.h"

#include "game_state.h"
#include "guest_chain.h"
#include "ps2_runtime.h"
#include "runtime/ps2_game_menu.h"
#include "runtime/ps2_pnach.h"

#include <pcsx2gs_api.h>

#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <string>

namespace reunite::globs
{
    namespace
    {
        using guest::inRamRange;
        using guest::writeByte;
        using guest::writeWord;

        // Cheats_IsOn 0x11A410(the cheats, one's number): its entry of the disc's CHEATS.TRB, +0x1C. The order is that file's.
        constexpr uint32_t kCheatIsOn = 0x11A410u;
        struct Cheat
        {
            uint32_t number;
            const char *text;
        };
        constexpr Cheat kCheats[] = {{0u, "You are invincible"},
                                     {4u, "Your gadget meter is always full"},
                                     {1u, "More time for gadget combos"},
                                     {3u, "Coins are drawn to you"},
                                     {5u, "You don't lose coins when you get knocked out"},
                                     {6u, "Goo does not slow you down"}};
        constexpr size_t kCheatCount = std::size(kCheats);
        constexpr uint32_t kCheatNumbers = 8u; // those the page could answer for

        // A variable of the developers': its name in their console, its address, its choices (the first the usual value).
        struct Choice
        {
            const char *text;
            uint32_t value; // a float's or a whole number's bits
        };
        struct Variable
        {
            const char *name;
            const char *text;
            uint32_t address;
            bool byte; // a switch: one byte
            std::array<Choice, 5> choices;
            int count;
        };
        constexpr uint32_t bits(float value) { return std::bit_cast<uint32_t>(value); }
        constexpr Variable kVariables[] = {
            {"slow_time", "Speed of the game", 0x3DA454u, false,
             {{{"Normal", bits(1.0f)}, {"A quarter", bits(0.25f)}, {"Half", bits(0.5f)}, {"One and a half", bits(1.5f)}, {"Double", bits(2.0f)}}}, 5},
            {"player_speed_boost", "Running speed", 0x40F3D4u, false,
             {{{"Normal", bits(1.0f)}, {"One and a half", bits(1.5f)}, {"Double", bits(2.0f)}, {"Triple", bits(3.0f)}}}, 4},
            {"enemy_takedamagemultiplier", "Strength of your hits", 0x3DA9D4u, false,
             {{{"Normal", 1u}, {"Double", 2u}, {"Five times", 5u}, {"Twenty times", 20u}}}, 4},
            {"enemy_disable_ai", "Enemies do nothing", 0x3DAB14u, true, {{{"Off", 0u}, {"On", 1u}}}, 2}};
        constexpr size_t kVariableCount = std::size(kVariables);

        // pause_game, another of them: everything stands still while it is 1.
        constexpr uint32_t kPauseGame = 0x3DA4D4u;

        std::array<std::atomic<bool>, kCheatNumbers> g_cheats{};         // by the cheat's number
        std::array<std::atomic<int>, kVariableCount> g_choices{};        // what the page says (the GS thread's)
        std::array<int, kVariableCount> g_written{};                     // what the game has (the EE thread's)
        bool g_wasOpen = false;
        bool g_held = false; // the page holds the game still
        PS2Runtime::RecompiledFunction g_cheatIsOn = nullptr;

        void cheatIsOn(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (const uint32_t number = getRegU32(ctx, 5); number < kCheatNumbers && g_cheats[number].load(std::memory_order_relaxed))
            {
                guest::returnWord(ctx, 1u);
                return;
            }
            ctx->pc = kCheatIsOn;
            g_cheatIsOn(rdram, ctx, runtime);
        }

        void set(size_t entry, int value)
        {
            if (entry < kCheatCount)
            {
                g_cheats[kCheats[entry].number].store(value != 0, std::memory_order_relaxed);
                std::fprintf(stderr, "[cheats] %s: %s\n", kCheats[entry].text, value != 0 ? "on" : "off");
                return;
            }
            const Variable &variable = kVariables[entry - kCheatCount];
            const int choice = value < 0 || value >= variable.count ? 0 : value;
            g_choices[entry - kCheatCount].store(choice, std::memory_order_relaxed);
            std::fprintf(stderr, "[cheats] %s: %s\n", variable.name, variable.choices[static_cast<size_t>(choice)].text);
        }

        void allOff()
        {
            for (size_t i = 0; i < kCheatCount + kVariableCount; ++i)
                set(i, 0);
        }

        // The GS thread, at every present while the page is open.
        void draw(const Pcsx2GsUi *ui)
        {
            ui->separator_text("The game's own cheats");
            for (size_t i = 0; i < kCheatCount; ++i)
            {
                int on = g_cheats[kCheats[i].number].load(std::memory_order_relaxed) ? 1 : 0;
                if (ui->checkbox(kCheats[i].text, &on))
                    set(i, on);
            }
            ui->separator_text("The developers' switches");
            for (size_t i = 0; i < kVariableCount; ++i)
            {
                const Variable &variable = kVariables[i];
                int choice = g_choices[i].load(std::memory_order_relaxed);
                if (variable.count == 2)
                {
                    if (ui->checkbox(variable.text, &choice))
                        set(kCheatCount + i, choice);
                    continue;
                }
                const char *items[5] = {};
                for (int c = 0; c < variable.count; ++c)
                    items[c] = variable.choices[static_cast<size_t>(c)].text;
                ui->set_next_width(200.0f);
                if (ui->combo(variable.text, &choice, items, variable.count))
                    set(kCheatCount + i, choice);
            }
            ui->spacing();
            if (ui->button("All off"))
                allOff();
            ui->text_disabled("Nothing here is saved: all of it is off again when you start the game.");
        }

        void write(uint8_t *rdram, const Variable &variable, int choice)
        {
            const uint32_t value = variable.choices[static_cast<size_t>(choice)].value;
            if (variable.byte)
                writeByte(rdram, variable.address, static_cast<uint8_t>(value));
            else
                writeWord(rdram, variable.address, value);
        }

        void frame(uint8_t *rdram)
        {
            for (size_t i = 0; i < kVariableCount; ++i)
            {
                const int choice = g_choices[i].load(std::memory_order_relaxed);
                if (choice != 0 || g_written[i] != 0)
                    write(rdram, kVariables[i], choice);
                g_written[i] = choice;
            }
            const bool open = ps2x::menu::isOpen();
            if (open && !g_wasOpen && inGameplay(rdram))
                g_held = true;
            else if (!open && g_held)
            {
                g_held = false;
                writeByte(rdram, kPauseGame, 0u);
            }
            if (g_held)
                writeByte(rdram, kPauseGame, 1u);
            g_wasOpen = open;
        }
    }

    void installCheats(PS2Runtime &runtime)
    {
        g_cheatIsOn = runtime.lookupFunction(kCheatIsOn);
        if (!g_cheatIsOn || !runtime.replaceFunction(kCheatIsOn, &cheatIsOn))
        {
            std::fprintf(stderr, "[cheats] 0x%X is not in the recompiled code: off\n", kCheatIsOn);
            return;
        }
        ps2x::menu::setTitle("Cheats", "F2: back to the game   Arrows and Enter, the mouse or a controller");
        ps2x::menu::addPanel("Cheats", &draw);
        ps2x::pnach::addFrameHook([&runtime]()
                                  {
                                      if (uint8_t *rdram = runtime.memory().getRDRAM())
                                          frame(rdram);
                                  });
    }

    bool cheatCommand(std::string_view command)
    {
        if (!command.starts_with("!cheat "))
            return false;
        unsigned entry = 0u;
        int value = 0;
        if (std::sscanf(std::string(command.substr(7)).c_str(), "%u %d", &entry, &value) == 2 && entry < kCheatCount + kVariableCount)
            set(entry, value);
        return true;
    }
}
