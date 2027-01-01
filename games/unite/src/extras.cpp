// What the developers left in the game, offered on its own Extras page
// (REUNITE_EXTRAS=1, config.ini [Gameplay] Extras). Under Cross Save Bonuses, Trailers and Credits it gets three more rows:
//   Test World          the level no menu leads to (the level table's 13th), started as New Game starts the lab
//   Developers' Note    the prison, with the heroes put into the box of its text trigger "endlevinfo" for a moment, then on the
//                       floor of the last fight. It works, but hangs in the air behind the line that ends the level, where
//                       nobody can go
//   Filming Mode        the boot option -PR: its switch set, and, repaired, the scene camera it asks for, whose model is
//                       not on the disc, answered with the ordinary one
// and Cross Save Bonuses opens all three of its pages (skins, concept art, cheats) without saves of the other games. The saved
// game is not changed: the bits that say which saves were found are put back once the page is built.
#include "extras.h"

#include "game_state.h"
#include "guest_chain.h"
#include "ps2_runtime.h"
#include "runtime/ps2_pnach.h"
#include "runtime/ps2_port_memory.h"
#include "runtime/ps2_port_message.h"

#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace reunite::unite
{
    namespace
    {
        using namespace reunite::game;
        using guest::Chain;
        using guest::setArgument;

        // A page of the front end: +0 the front end's state, +4 its list, +8 the choice made, +0x18 on its rows' contexts
        // {page, index}. The Extras page (made by 0x108E88, table 0x434408) is built by 0x108EC8: three rows, each through
        // List_AddTextItem, then the list's layout. A row's press writes its index + 1 as the choice (0x1091F0); the
        // page's update acts on 0 to 4 and leaves any other alone, 5 being "nothing yet".
        constexpr uint32_t kPageConstruct = 0x1095E0u; // (page, owner, rows)
        constexpr uint32_t kExtrasConstruct = 0x108E88u, kExtrasConstructEnd = 0x108EC8u;
        constexpr uint32_t kExtrasBuild = 0x108EC8u, kExtrasBuildEnd = 0x109020u;
        constexpr uint32_t kExtrasUpdate = 0x109050u;
        constexpr uint32_t kListLayout = 0x3042B8u; // (f12-f15 places, the list, the row lit or -1)
        constexpr uint32_t kAddTextItem = 0x303E88u; // (f12, f13: height, width or -1, list, text, callback, context, style)
        constexpr uint32_t kRowPressed = 0x1091F0u; // (context)
        constexpr uint32_t kSwapPage = 0x109880u;   // (page, the next one or 0): closes and frees the page
        constexpr uint32_t kAllocate = 0x3A7630u;   // (bytes, 0, 0, -1)
        constexpr uint32_t kPageList = 0x04u;
        constexpr uint32_t kPageChoice = 0x08u;
        constexpr uint32_t kFirstContext = 0x18u;
        constexpr uint32_t kNoChoice = 5u;
        // A list: +0 its rows, 12 bytes each, the widget at +8; +4 how many. A text row: +0xB0 the text, +0xD4 its copy.
        constexpr uint32_t kRowBytes = 0x0Cu;
        constexpr uint32_t kRowWidget = 0x08u;
        constexpr uint32_t kTextCopy = 0xD4u;

        // The Cross Save Bonuses page (0x108AE0, 0x30 bytes): its build (0x108B20) opens as many rows as the save data
        // *(*(0x48E738) + 0xC) has bits set at +0xCC, one for each other game whose save was found.
        constexpr uint32_t kBonusConstruct = 0x108AE0u; // (page, owner)
        constexpr uint32_t kBonusBuild = 0x108B20u;
        constexpr uint32_t kBonusBytes = 0x30u;
        constexpr uint32_t kSaveDataPointer = 0x48E738u;
        constexpr uint32_t kFoundSaves = 0xCCu;

        // Starting a level as New Game does (0x109360): the present game's 0x38 bytes at *(0x48E73C) made those of an empty
        // file (0x331AE8), its tokens and recalls handed on (0x2C09F0, 0x2BE540), the level given to the front end
        // (0x105A70: +0x60 the level, +0x5C 1).
        constexpr uint32_t kGameDataPointer = 0x48E73Cu;
        constexpr uint32_t kTuningPointer = 0x486794u; // +0x20 -> +100: the recalls a new game starts with
        constexpr uint32_t kTokensPointer = 0x4884C4u;
        constexpr uint32_t kRecallsPointer = 0x4884A4u;
        constexpr uint32_t kFrontEndStart = 0x5Cu;
        constexpr uint32_t kFrontEndLevel = 0x60u;
        constexpr uint32_t kPrison = 0u;
        constexpr uint32_t kTestWorld = 13u;

        // The note: the text trigger "endlevinfo" (an APropTriggerText) of the prison, AHINT_DANNYL103. Its place in the
        // level's DANNYPHANTOMLEVEL1/ENTITIES.INI is (93.68, 5.95, 212.44), its half sizes 3.4, 1.8, 3.0 (triggers far from the
        // heroes are not run, so it cannot be asked). Up is less: the floor is at 6, and it ends at about z 206, before the box.
        // So the heroes go there for a moment, which sets it off and calls Walker, and on to the floor of his fight.
        constexpr float kNotePlace[3] = {93.676598f, 5.2f, 212.442993f};
        constexpr float kFightPlace[3] = {89.0f, 5.2f, 199.5f};
        constexpr uint32_t kLevelPointer = 0x48669Cu; // +0x58 -> +8: the number of the level that runs
        constexpr uint32_t kHeroUpdate = 0x1B4990u;   // (the time in f12, the hero)
        constexpr uint32_t kHeroesPointer = 0x4884B4u; // +4: the four heroes
        // The game's own way to bring the heroes back after a fall (in the hero's update): a teleport made for the moment (0x239188, its
        // destination at +0xD0), 0x2397F8 puts every hero there, 0x239220 clears it away.
        constexpr uint32_t kTeleportConstruct = 0x239188u;
        constexpr uint32_t kTeleportHeroes = 0x2397F8u;
        constexpr uint32_t kTeleportDestroy = 0x239220u;
        constexpr uint32_t kTeleportPlace = 0xD0u;

        // A level's opening scene is left out while this is not 0 (0x18BCD8 reads it, nothing else does; the boot option -script
        // sets it). A second scene is started by a trigger around the heroes' first place (APropTriggerSS, 0x259F78 plays its
        // scene): it waits until they have been put at the note.
        constexpr uint32_t kNoOpeningScene = 0x48E76Cu;
        constexpr uint32_t kSceneTrigger = 0x259F78u;

        // -PR (0x103A98 reads it into 0x48E78C): the scenes' camera is made from "ss_cam_pr" (0x440FE0), which is not on the
        // disc, in the place of "ss_cam".
        constexpr uint32_t kFilmingSwitch = 0x48E78Cu;
        constexpr uint32_t kFilmingCamera = 0x440FE0u;
        constexpr std::string_view kFilmingCameraName = "ss_cam_pr";
        constexpr std::string_view kSceneCameraName = "ss_cam";

        enum Row : uint32_t
        {
            kRowTestWorld,
            kRowNote,
            kRowFilming,
            kRows,
            kRowBonuses = kRows // the page's own first row, sent here
        };
        constexpr uint32_t kFirstChoice = 6u;
        constexpr std::u16string_view kTestWorldText = u"Test World";
        constexpr std::u16string_view kNoteTextRow = u"Developers' Note";
        constexpr std::u16string_view kFilmingOff = u"Filming Mode: Off";
        constexpr std::u16string_view kFilmingOn = u"Filming Mode: On";

        // The port's page of guest memory: the rows' contexts, their texts, the teleport.
        constexpr uint32_t kContexts = ps2x::port_memory::kBase;
        constexpr uint32_t kTexts = ps2x::port_memory::kBase + 0x40u;
        constexpr uint32_t kTextBytes = 0x40u;
        constexpr uint32_t kTeleport = ps2x::port_memory::kBase + 0x200u;
        static_assert(0x200u + 0x140u <= ps2x::port_memory::kBytes);

        PS2Runtime::RecompiledFunction g_pageConstruct = nullptr;
        PS2Runtime::RecompiledFunction g_extrasBuild = nullptr;
        PS2Runtime::RecompiledFunction g_extrasUpdate = nullptr;
        PS2Runtime::RecompiledFunction g_listLayout = nullptr;
        PS2Runtime::RecompiledFunction g_bonusBuild = nullptr;
        PS2Runtime::RecompiledFunction g_heroUpdate = nullptr;
        PS2Runtime::RecompiledFunction g_sceneTrigger = nullptr;
        uint32_t g_page = 0u;      // the Extras page being built
        enum class Note
        {
            None,
            Wanted, // the prison was started for it
            Shown   // the heroes are in its box
        };
        Note g_note = Note::None;
        float g_inPlay = 0.0f; // for how long in that step
        constexpr float kNoteAfter = 0.5f; // the level has come into view
        constexpr float kInTheBox = 0.5f;

        Chain g_rows{kListLayout};
        Chain g_bonuses{kExtrasUpdate};
        Chain g_move{kHeroUpdate};

        void writeWide(uint8_t *rdram, uint32_t address, std::u16string_view text)
        {
            for (uint32_t i = 0u; i <= text.size(); ++i)
                writeHalf(rdram, address + 2u * i, i < text.size() ? text[i] : 0u);
        }

        void writeName(uint8_t *rdram, uint32_t address, std::string_view text)
        {
            for (uint32_t i = 0u; i <= text.size(); ++i)
                writeByte(rdram, address + i, i < text.size() ? static_cast<uint8_t>(text[i]) : 0u);
        }

        [[nodiscard]] bool filming(const uint8_t *rdram) { return readWord(rdram, kFilmingSwitch) != 0u; }

        [[nodiscard]] std::u16string_view rowText(const uint8_t *rdram, uint32_t row)
        {
            switch (row)
            {
            case kRowTestWorld:
                return kTestWorldText;
            case kRowNote:
                return kNoteTextRow;
            default:
                return filming(rdram) ? kFilmingOn : kFilmingOff;
            }
        }

        // The Extras page is made with room for the further rows.
        void pageConstruct(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t from = getRegU32(ctx, 31);
            if (from >= kExtrasConstruct && from < kExtrasConstructEnd)
                setArgument(ctx, 6, getRegU32(ctx, 6) + kRows);
            ctx->pc = kPageConstruct;
            g_pageConstruct(rdram, ctx, runtime);
        }

        void extrasBuild(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            g_page = getRegU32(ctx, 4);
            if (g_note != Note::None) // back in the menus
                writeWord(rdram, kNoOpeningScene, 0u);
            g_note = Note::None;
            ctx->pc = kExtrasBuild;
            g_extrasBuild(rdram, ctx, runtime);
        }

        // The page's layout: first the further rows, added as the page adds its own.
        void listLayout(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t from = getRegU32(ctx, 31);
            if (from >= kExtrasBuild && from < kExtrasBuildEnd)
                g_rows.begin(ctx);
            else if (!g_rows.resumed(ctx))
            {
                ctx->pc = kListLayout;
                g_listLayout(rdram, ctx, runtime);
                return;
            }
            if (g_rows.step < kRows)
            {
                const uint32_t row = g_rows.step;
                const uint32_t context = kContexts + 8u * row;
                const uint32_t text = kTexts + kTextBytes * row;
                writeWord(rdram, context, g_page);
                writeWord(rdram, context + 4u, kFirstChoice + row - 1u);
                writeWide(rdram, text, rowText(rdram, row));
                ctx->f[12] = ctx->f[13] = -1.0f;
                setArgument(ctx, 4, g_rows.given(0));
                setArgument(ctx, 5, text);
                setArgument(ctx, 6, kRowPressed);
                setArgument(ctx, 7, context);
                setArgument(ctx, 8, 0u);
                g_rows.call(ctx, kAddTextItem);
                return;
            }
            // Cross Save Bonuses (the page's first context) is answered here too: no search of the card for other saves.
            if (inRamRange(g_page, kFirstContext + 8u))
                writeWord(rdram, g_page + kFirstContext + 4u, kFirstChoice + kRowBonuses - 1u);
            g_rows.end(ctx);
            ctx->pc = kListLayout;
            g_listLayout(rdram, ctx, runtime);
        }

        void startLevel(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t level)
        {
            const uint32_t page = getRegU32(ctx, 4);
            const uint32_t data = readWord(rdram, kGameDataPointer);
            const uint32_t tuning = readWord(rdram, kTuningPointer);
            const uint32_t values = inRamRange(tuning, 0x24u) ? readWord(rdram, tuning + 0x20u) : 0u;
            const uint32_t frontEnd = readWord(rdram, page);
            if (!inRamRange(data, 0x38u) || !inRamRange(values, 102u) || !inRamRange(frontEnd, kFrontEndLevel + 4u))
                return;
            // 0x331AE8: tokens, recalls, the last level open, flags; every ability at 3 (not owned); the levels' counts.
            const uint16_t recalls = readHalf(rdram, values + 100u);
            writeHalf(rdram, data, 0u);
            writeHalf(rdram, data + 2u, recalls);
            writeHalf(rdram, data + 4u, 0u);
            writeHalf(rdram, data + 6u, 0u);
            for (uint32_t i = 0u; i < 16u; ++i)
            {
                writeByte(rdram, data + 8u + i, i == 0u || i == 7u || i == 8u || i == 12u ? 0u : 3u);
                writeHalf(rdram, data + 0x18u + 2u * i, 0u);
            }
            if (const uint32_t tokens = readWord(rdram, kTokensPointer); inRamRange(tokens, 8u))
                writeWord(rdram, tokens + 4u, 0u);
            if (const uint32_t left = readWord(rdram, kRecallsPointer); inRamRange(left, 8u))
                writeWord(rdram, left + 4u, recalls);
            writeWord(rdram, frontEnd + kFrontEndLevel, level);
            writeWord(rdram, frontEnd + kFrontEndStart, 1u);
            std::fprintf(stderr, "[extras] level %u\n", level);
            (void)runtime;
            setArgument(ctx, 5, 0u);
            ctx->pc = kSwapPage; // in the update's place: closes the page, then the front end starts the level
        }

        // Filming Mode pressed: the switch, the camera's name, and the row's text, in the page and in the row's own copy.
        void toggleFilming(uint8_t *rdram, uint32_t page)
        {
            const bool on = !filming(rdram);
            writeWord(rdram, kFilmingSwitch, on ? 1u : 0u);
            writeName(rdram, kFilmingCamera, on ? kSceneCameraName : kFilmingCameraName);
            const std::u16string_view text = rowText(rdram, kRowFilming);
            writeWide(rdram, kTexts + kTextBytes * kRowFilming, text);
            const uint32_t list = readWord(rdram, page + kPageList);
            const uint32_t count = inRamRange(list, 8u) ? readWord(rdram, list + 4u) : 0u;
            const uint32_t rows = count > kRowFilming ? readWord(rdram, list) : 0u;
            if (inRamRange(rows, kRowBytes * count))
                if (const uint32_t widget = readWord(rdram, rows + kRowBytes * (count - kRows + kRowFilming) + kRowWidget); inRamRange(widget, kTextCopy + 4u))
                    if (const uint32_t copy = readWord(rdram, widget + kTextCopy); inRamRange(copy, 2u * static_cast<uint32_t>(kFilmingOff.size() + 1u)))
                        writeWide(rdram, copy, text);
            ps2x::message::show(on ? "Filming Mode is on: the developers' own mode for filming the game.\n"
                                     "In the last level the boss stands still and the villains' glass domes are gone."
                                   : "Filming Mode is off.",
                                on ? 7.0f : 3.0f);
            std::fprintf(stderr, "[extras] filming mode %s\n", on ? "on" : "off");
        }

        // The page's update: the further rows' presses, made in the update before.
        void extrasUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_bonuses.resumed(ctx))
            {
                const uint32_t made = getRegU32(ctx, 2);
                const uint32_t page = g_bonuses.given(0);
                if (g_bonuses.step == 1u && made != 0u)
                {
                    setArgument(ctx, 4, made);
                    setArgument(ctx, 5, readWord(rdram, page));
                    g_bonuses.call(ctx, kBonusConstruct);
                    return;
                }
                g_bonuses.end(ctx);
                setArgument(ctx, 5, made);
                ctx->pc = kSwapPage;
                return;
            }
            const uint32_t page = getRegU32(ctx, 4);
            const uint32_t choice = inRamRange(page, kFirstContext) ? readWord(rdram, page + kPageChoice) : kNoChoice;
            if (choice >= kFirstChoice && choice <= kFirstChoice + kRowBonuses)
            {
                writeWord(rdram, page + kPageChoice, kNoChoice);
                switch (choice - kFirstChoice)
                {
                case kRowTestWorld:
                    startLevel(rdram, ctx, runtime, kTestWorld);
                    return;
                case kRowNote:
                    g_note = Note::Wanted;
                    g_inPlay = 0.0f;
                    writeWord(rdram, kNoOpeningScene, 1u);
                    startLevel(rdram, ctx, runtime, kPrison);
                    return;
                case kRowFilming:
                    toggleFilming(rdram, page);
                    break;
                case kRowBonuses:
                    g_bonuses.begin(ctx);
                    setArgument(ctx, 4, kBonusBytes);
                    setArgument(ctx, 5, 0u);
                    setArgument(ctx, 6, 0u);
                    setArgument(ctx, 7, ~0u);
                    g_bonuses.call(ctx, kAllocate);
                    return;
                }
            }
            ctx->pc = kExtrasUpdate;
            g_extrasUpdate(rdram, ctx, runtime);
        }

        // Cross Save Bonuses' build reads which saves were found first thing: all three, for that moment.
        void bonusBuild(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t holder = readWord(rdram, kSaveDataPointer);
            const uint32_t data = inRamRange(holder, 0x10u) ? readWord(rdram, holder + 0xCu) : 0u;
            const bool known = inRamRange(data, kFoundSaves + 1u);
            const uint8_t found = known ? readByte(rdram, data + kFoundSaves) : 0u;
            if (known)
                writeByte(rdram, data + kFoundSaves, found | 7u);
            ctx->pc = kBonusBuild;
            g_bonusBuild(rdram, ctx, runtime);
            if (known)
                writeByte(rdram, data + kFoundSaves, found);
        }

        [[nodiscard]] bool inPrison(const uint8_t *rdram)
        {
            const uint32_t holder = readWord(rdram, kLevelPointer);
            const uint32_t level = inRamRange(holder, 0x5Cu) ? readWord(rdram, holder + 0x58u) : 0u;
            return inRamRange(level, 0xCu) && readWord(rdram, level + 8u) == kPrison && inGameplay(rdram);
        }

        void sceneTrigger(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_note == Note::Wanted)
            {
                guest::returnWord(ctx, 0u);
                return;
            }
            ctx->pc = kSceneTrigger;
            g_sceneTrigger(rdram, ctx, runtime);
        }

        // A hero's update, in play in the prison started for its note: all four put into the note's box, then on the floor, each
        // time as the game itself brings them back from here after a fall.
        void heroUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const bool resumed = g_move.resumed(ctx);
            if (!resumed && g_note != Note::None)
                if (const uint32_t heroes = readWord(rdram, kHeroesPointer); inRamRange(heroes, 0x14u) && readWord(rdram, heroes + 4u) == getRegU32(ctx, 4))
                {
                    g_inPlay = inPrison(rdram) ? g_inPlay + ctx->f[12] : 0.0f;
                    if (g_inPlay >= (g_note == Note::Wanted ? kNoteAfter : kInTheBox))
                    {
                        g_move.begin(ctx);
                        setArgument(ctx, 4, kTeleport);
                        g_move.call(ctx, kTeleportConstruct);
                        return;
                    }
                }
            if (resumed && g_move.step == 1u)
            {
                for (uint32_t i = 0u; i < 3u; ++i)
                    writeFloat(rdram, kTeleport + kTeleportPlace + 4u * i, g_note == Note::Wanted ? kNotePlace[i] : kFightPlace[i]);
                writeFloat(rdram, kTeleport + kTeleportPlace + 12u, 1.0f);
                setArgument(ctx, 4, kTeleport);
                g_move.call(ctx, kTeleportHeroes);
                return;
            }
            if (resumed && g_move.step == 2u)
            {
                setArgument(ctx, 4, kTeleport);
                setArgument(ctx, 5, 2u);
                g_move.call(ctx, kTeleportDestroy);
                return;
            }
            if (resumed)
            {
                g_move.end(ctx);
                g_inPlay = 0.0f;
                writeWord(rdram, kNoOpeningScene, 0u);
                std::fprintf(stderr, "[extras] the heroes are %s\n", g_note == Note::Wanted ? "at the developers' note" : "on the floor of the fight");
                if (g_note == Note::Wanted)
                    ps2x::message::show("The developers left themselves this note. It hangs in the air behind the end of the level,\n"
                                        "where nobody can go: ReUnite has put you there for a moment.",
                                        10.0f);
                g_note = g_note == Note::Wanted ? Note::Shown : Note::None;
            }
            ctx->pc = kHeroUpdate;
            g_heroUpdate(rdram, ctx, runtime);
        }
    }

    void installExtras(PS2Runtime &runtime)
    {
        if (const char *setting = std::getenv("REUNITE_EXTRAS"); !setting || *setting != '1')
            return;
        struct Hook
        {
            uint32_t address;
            PS2Runtime::RecompiledFunction *original;
            PS2Runtime::RecompiledFunction hook;
        };
        const Hook hooks[] = {{kPageConstruct, &g_pageConstruct, &pageConstruct}, {kExtrasBuild, &g_extrasBuild, &extrasBuild},
                              {kExtrasUpdate, &g_extrasUpdate, &extrasUpdate},    {kListLayout, &g_listLayout, &listLayout},
                              {kBonusBuild, &g_bonusBuild, &bonusBuild},          {kHeroUpdate, &g_heroUpdate, &heroUpdate},
                              {kSceneTrigger, &g_sceneTrigger, &sceneTrigger}};
        for (const Hook &hook : hooks)
            if (*hook.original = runtime.lookupFunction(hook.address); !*hook.original)
            {
                std::fprintf(stderr, "[extras] 0x%X is not in the recompiled code: off\n", hook.address);
                return;
            }
        for (const uint32_t called : {kAddTextItem, kSwapPage, kAllocate, kBonusConstruct, kTeleportConstruct, kTeleportHeroes, kTeleportDestroy})
            if (!runtime.hasFunction(called))
            {
                std::fprintf(stderr, "[extras] 0x%X is not in the recompiled code: off\n", called);
                return;
            }
        for (const Hook &hook : hooks)
            runtime.replaceFunction(hook.address, hook.hook);
        std::fprintf(stderr, "[extras] on: the Extras page has Test World, Developers' Note, Filming Mode\n");
    }
}
