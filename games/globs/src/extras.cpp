// The developers' menu behind the main menu's EXTRAS ([Gameplay] LevelSelect=2 "Cut and unused
// content"): APreProdMenu, the game's own PREPROD MENU, with its level select, model viewer and cutscene browser, titled EXTRAS
// here. The front end knows it as screen 0x13 and no menu leads there; the EXTRAS entry opens CREDITS' screen 4, and that number is
// changed on the way (level_select.cpp shows the entry). Two of its parts lost their data, given back here: the browser's list
// of movies (its loader is gone; the disc's own /DATA/CUTSCENES.TRB has the same names) and the viewer's model
// (data/WorldModel.trb is not on the disc), in whose place the characters' models are shown one after another.
#include "extras.h"

#include "game_state.h"
#include "ps2_runtime.h"
#include "runtime/ps2_pnach.h"
#include "runtime/ps2_port_memory.h"
#include "runtime/ps2_port_message.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace reunite::globs
{
    namespace
    {
        using guest::inRamRange;
        using guest::readByte;
        using guest::readHalf;
        using guest::readWord;
        using guest::writeByte;
        using guest::writeFloat;
        using guest::writeHalf;
        using guest::writeWord;

        // FrontEnd_OpenScreen 0x153EB0 (a0 the screen): 4 the credits (AMainMenuState's choice 1), 0x13 the PREPROD MENU,
        // which leads back to 1, the main menu, by the front end's own table (0x154060).
        constexpr uint32_t kOpenScreen = 0x153EB0u;
        constexpr uint32_t kCreditsScreen = 4u;
        constexpr uint32_t kPreProdScreen = 0x13u;

        // Texts: the string table (Locale_GetString 0x298B40: *(0x3D9494)+0x20 points at the count and the table of
        // UTF-16 strings), string 0x4B "LEVEL SELECT", the hidden button's; and the menu's title, in the program.
        constexpr uint32_t kLocalePointer = 0x3D9494u;
        constexpr uint32_t kLocaleStrings = 0x20u;
        constexpr uint32_t kLevelSelectString = 0x4Bu;
        constexpr std::u16string_view kLevelSelectText = u"LEVEL SELECT";
        constexpr uint32_t kPreProdTitle = 0x395CE0u;
        constexpr std::u16string_view kPreProdTitleText = u"PREPROD MENU";
        constexpr std::u16string_view kExtrasText = u"EXTRAS";

        // ADebugCutsceneViewer's list: *(0x3D9044) = {count, names}, read in 17 places and written in none. The names are
        // /DATA/CUTSCENES.TRB's, in its order: every movie of the disc.
        constexpr uint32_t kMovieListPointer = 0x3D9044u;
        constexpr std::string_view kMovies[] = {
            "Incin", "Nick", "NT08_AttractLoop", "NT08_FMV_CS01", "NT08_FMV_CS02", "NT08_FMV_CS03", "NT08_FMV_CS04",
            "NT08_FMV_CS05", "NT08_FMV_CS06", "NT08_FMV_CS07", "NT08_FMV_CS08", "NT08_FMV_CS09", "NT08_FMV_CS10",
            "NT08_FMV_CS11", "NT08_FMV_CS12", "NT08_FMV_CS13", "NT08_FMV_CS14", "NT08_FMV_CS15", "NT08_FMV_CS16", "THQ"};

        // The model viewer (state vtable 0x3BE2D0): its update loads the model named at 0x3916B0 through Models_Load
        // 0x121FA0 (a1 the name); its L1, ModelViewer_Unload 0x13E550 (a0 the state: +0x34 loaded, +0x38 the model), drops it,
        // and the next update loads it again: the next one.
        constexpr uint32_t kViewerVtable = 0x3BE2D0u;
        constexpr uint32_t kLoadModel = 0x121FA0u;
        constexpr uint32_t kUnloadModel = 0x13E550u;
        constexpr uint32_t kViewerModelName = 0x3916B0u;
        constexpr uint32_t kViewerLoaded = 0x34u;
        // ModelViewer_ResetView 0x13E650 (its start and Circle): the free camera 4 up and 4 back, looking at the feet. The
        // background's colour, set each frame through 0x131030 (a1-a3 red, green, blue): black. Both made kinder here: the
        // models stand about 1 high and most are dark.
        constexpr uint32_t kResetView = 0x13E650u;
        constexpr uint32_t kSetBackground = 0x131030u;
        constexpr uint32_t kBackground[3] = {0x30u, 0x38u, 0x48u};
        constexpr uint32_t kCameraManager = 0x3D8FE0u; // photo_mode.cpp: the free camera +0xC, its rows from +0x10
        constexpr uint32_t kFreeCameraOf = 0xCu;
        constexpr uint32_t kCameraRows = 0x10u;
        constexpr float kView[4][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 0.99504f, -0.09950f}, {0.0f, 0.09950f, 0.99504f}, {0.0f, -0.85f, -3.1f}};
        // The loader reads the file, then asks the models by name for the file's (Models_Find 0x27E100: a2 the name, the
        // file's with .txs), which only some of these packs have: it is given the one meant.
        constexpr uint32_t kFindModel = 0x27E100u;
        struct Model
        {
            const char *file;  // data/assetpacks/<file>.trb
            const char *model; // <model>.txs in it
            const char *name;
        };
        constexpr Model kModels[] = {
            {"bob", "bob", "SpongeBob"}, {"jimmy", "jimmy", "Jimmy Neutron"}, {"danny", "danny", "Danny Phantom"},
            {"tak", "tak", "Tak"}, {"zim", "invader_zim", "Zim"}, {"plankton", "plankton", "Plankton"},
            {"technus", "technus", "Technus"}, {"traloc", "traloc", "Traloc"}, {"bg", "bgorgeous", "Beautiful Gorgeous"},
            {"dib", "dib", "Dib"}, {"bobhero", "bobhero", "SpongeBob, hero"}, {"spongeglob", "spongeglob", "SpongeGlob"},
            {"portentia", "vesselofportentia", "Vessel of Portentia"},
            {"portentia_large", "vesselofportentia_large", "Vessel of Portentia, large"},
            {"dannyghostdouble", "danny_clone", "Danny's ghost double"}, {"tak", "jujubeast", "Juju beast"}, {"tak", "sheep", "Sheep"},
            {"combodannyzim", "zimpig", "Zim, pig"}, {"combobobzim", "morphoid_pig", "Morphoid pig"},
            {"comboplanktontak", "morphoid_fish", "Morphoid fish"}, {"dib", "morphoid_balloon", "Morphoid balloon"},
            {"bob", "morphoid_b_bubble", "Morphoid in a bubble"}, {"combobgbob", "morphoid_h_bubble", "Morphoid in a bubble, 2"},
            {"jimmy", "morphoid_a", "Morphoid A"}, {"combobgtechnus", "morphoid_h", "Morphoid H"},
            {"plankton", "morphoid_j", "Morphoid J"}, {"traloc", "morphoid_t", "Morphoid T"},
            {"combodannyplankton", "ghosthand", "Ghost hand"}, {"combodibtraloc", "m2_ufo_02", "UFO"},
            {"satellite", "vessel_ball", "Satellite"}, {"portentia_large", "goo_pod", "Goo pod"},
            {"combodibjimmy", "m5_jimmy_vials", "Jimmy's vials"}, {"jimmy", "jimmysracquet", "Jimmy's racquet"},
            {"plankton", "plankton_weapon", "Plankton's weapon"}, {"bg", "bgweapon", "Beautiful Gorgeous's weapon"}};
        constexpr uint32_t kModelCount = static_cast<uint32_t>(std::size(kModels));

        PS2Runtime::RecompiledFunction g_openScreen = nullptr;
        PS2Runtime::RecompiledFunction g_loadModel = nullptr;
        PS2Runtime::RecompiledFunction g_unloadModel = nullptr;
        PS2Runtime::RecompiledFunction g_findModel = nullptr;
        PS2Runtime::RecompiledFunction g_resetView = nullptr;
        PS2Runtime::RecompiledFunction g_setBackground = nullptr;
        bool g_viewReset = false; // the camera is to be placed at the next vblank
        bool g_asked = false;
        uint32_t g_model = 0u;
        bool g_inViewer = false;

        void setArgument(R5900Context *ctx, int reg, uint32_t value)
        {
            ctx->r[reg] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(value)));
        }

        // The UTF-16 string at `address` changed from `from` to a shorter one, where it reads `from`.
        void replaceText(uint8_t *rdram, uint32_t address, std::u16string_view from, std::u16string_view to)
        {
            if (!inRamRange(address, 2u * static_cast<uint32_t>(from.size() + 1u)) || readHalf(rdram, address) != from[0])
                return;
            for (uint32_t i = 0u; i <= from.size(); ++i)
                if (readHalf(rdram, address + 2u * i) != (i < from.size() ? from[i] : 0u))
                    return;
            for (uint32_t i = 0u; i <= to.size(); ++i)
                writeHalf(rdram, address + 2u * i, i < to.size() ? to[i] : 0u);
        }

        void writeText(uint8_t *rdram, uint32_t address, std::string_view text)
        {
            for (uint32_t i = 0u; i <= text.size(); ++i)
                writeByte(rdram, address + i, i < text.size() ? static_cast<uint8_t>(text[i]) : 0u);
        }

        void writeMovieList(uint8_t *rdram)
        {
            constexpr uint32_t kList = ps2x::port_memory::kBase + kPortMovieList;
            constexpr uint32_t kNames = kList + 8u;
            constexpr uint32_t kCount = static_cast<uint32_t>(std::size(kMovies));
            uint32_t text = kNames + 4u * kCount;
            writeWord(rdram, kList, kCount);
            writeWord(rdram, kList + 4u, kNames);
            for (uint32_t i = 0u; i < kCount; ++i)
            {
                writeWord(rdram, kNames + 4u * i, text);
                writeText(rdram, text, kMovies[i]);
                text += static_cast<uint32_t>(kMovies[i].size()) + 1u;
            }
            writeWord(rdram, kMovieListPointer, kList);
        }

        // The viewer pushes the input mode whose action map it reads (its buttons), then the menu it came from closes and
        // pops one: the viewer's, the last, not its own under it. So the mode left on top is made the viewer's; the
        // viewer's own end pops it.
        void keepViewerMode(uint8_t *rdram)
        {
            const uint32_t manager = readWord(rdram, kInputManagerPointer);
            if (inputMode(rdram) == kModeMenus && inRamRange(manager, kInputModes + 4u * kInputModeCapacity))
                writeWord(rdram, manager + kInputModes + 4u * readWord(rdram, manager + kInputModeTop), kModeModelViewer);
        }

        void showModelMessage()
        {
            char text[256];
            std::snprintf(text, sizeof(text), "%s (%u of %u)   Q or L1: next model   Space or Cross: next animation\n"
                                              "WASD: move   Arrows: look   G or Circle: first view   Escape or Triangle: back",
                          kModels[g_model].name, g_model + 1u, kModelCount);
            ps2x::message::show(text, 8.0f);
        }

        void openScreen(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_asked && getRegU32(ctx, 4) == kCreditsScreen)
            {
                setArgument(ctx, 4, kPreProdScreen);
                std::fprintf(stderr, "[extras] opened\n");
            }
            g_asked = false;
            ctx->pc = kOpenScreen;
            g_openScreen(rdram, ctx, runtime);
        }

        void loadModel(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (getRegU32(ctx, 5) == kViewerModelName)
            {
                constexpr uint32_t kName = ps2x::port_memory::kBase + kPortModelName;
                writeText(rdram, kName, "data/assetpacks/" + std::string(kModels[g_model].file) + ".trb");
                setArgument(ctx, 5, kName);
                showModelMessage();
                std::fprintf(stderr, "[extras] model %s in %s\n", kModels[g_model].model, kModels[g_model].file);
            }
            ctx->pc = kLoadModel;
            g_loadModel(rdram, ctx, runtime);
        }

        bool textIs(const uint8_t *rdram, uint32_t address, std::string_view text)
        {
            for (uint32_t i = 0u; i <= text.size(); ++i)
                if (readByte(rdram, address + i) != (i < text.size() ? static_cast<uint8_t>(text[i]) : 0u))
                    return false;
            return true;
        }

        void findModel(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const Model &model = kModels[g_model];
            const uint32_t name = getRegU32(ctx, 6);
            if (g_inViewer && inRamRange(name, 0x40u) && textIs(rdram, name, std::string(model.file) + ".txs"))
            {
                constexpr uint32_t kName = ps2x::port_memory::kBase + kPortModelName + 0x40u;
                writeText(rdram, kName, std::string(model.model) + ".txs");
                setArgument(ctx, 6, kName);
            }
            ctx->pc = kFindModel;
            g_findModel(rdram, ctx, runtime);
        }

        void unloadModel(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t state = getRegU32(ctx, 4);
            if (inRamRange(state, kViewerLoaded + 8u) && readWord(rdram, state + kViewerLoaded) == 1u)
                g_model = (g_model + 1u) % kModelCount;
            ctx->pc = kUnloadModel;
            g_unloadModel(rdram, ctx, runtime);
        }

        void resetView(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            g_viewReset = true;
            ctx->pc = kResetView;
            g_resetView(rdram, ctx, runtime);
        }

        void setBackground(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_inViewer && (getRegU32(ctx, 5) | getRegU32(ctx, 6) | getRegU32(ctx, 7)) == 0u)
                for (int i = 0; i < 3; ++i)
                    setArgument(ctx, 5 + i, kBackground[i]);
            ctx->pc = kSetBackground;
            g_setBackground(rdram, ctx, runtime);
        }

        void placeCamera(uint8_t *rdram)
        {
            const uint32_t manager = readWord(rdram, kCameraManager);
            const uint32_t camera = inRamRange(manager, kFreeCameraOf + 4u) ? readWord(rdram, manager + kFreeCameraOf) : 0u;
            if (!inRamRange(camera, kCameraRows + 0x40u))
                return;
            for (uint32_t row = 0u; row < 4u; ++row)
                for (uint32_t i = 0u; i < 3u; ++i)
                    writeFloat(rdram, camera + kCameraRows + 0x10u * row + 4u * i, kView[row][i]);
        }

        // Each vblank: the texts and the list in place before the menus read them (again after a save state is loaded).
        void frame(uint8_t *rdram)
        {
            if (const uint32_t locale = readWord(rdram, kLocalePointer); inRamRange(locale, kLocaleStrings + 4u))
                if (const uint32_t strings = readWord(rdram, locale + kLocaleStrings);
                    inRamRange(strings, 8u) && readWord(rdram, strings) > kLevelSelectString)
                    if (const uint32_t table = readWord(rdram, strings + 4u); inRamRange(table, 4u * (kLevelSelectString + 1u)))
                        replaceText(rdram, readWord(rdram, table + 4u * kLevelSelectString), kLevelSelectText, kExtrasText);
            replaceText(rdram, kPreProdTitle, kPreProdTitleText, kExtrasText);
            if (readWord(rdram, kMovieListPointer) == 0u)
                writeMovieList(rdram);
            const bool viewer = topStateVtable(rdram) == kViewerVtable;
            if (viewer)
                keepViewerMode(rdram);
            if (g_inViewer && !viewer)
                ps2x::message::show({});
            g_inViewer = viewer;
            if (g_viewReset && viewer)
            {
                g_viewReset = false;
                placeCamera(rdram);
            }
        }
    }

    bool extrasOn()
    {
        static const bool on = []
        {
            const char *setting = std::getenv("REUNITE_LEVEL_SELECT");
            return setting && *setting == '2';
        }();
        return on;
    }

    void askForExtras(bool asked)
    {
        g_asked = asked;
    }

    void installExtras(PS2Runtime &runtime)
    {
        if (!extrasOn())
            return;
        g_openScreen = runtime.lookupFunction(kOpenScreen);
        g_loadModel = runtime.lookupFunction(kLoadModel);
        g_unloadModel = runtime.lookupFunction(kUnloadModel);
        g_findModel = runtime.lookupFunction(kFindModel);
        g_resetView = runtime.lookupFunction(kResetView);
        g_setBackground = runtime.lookupFunction(kSetBackground);
        if (!g_openScreen || !g_loadModel || !g_unloadModel || !g_findModel || !g_resetView || !g_setBackground)
        {
            std::fprintf(stderr, "[extras] the menus' functions are not in the recompiled code: off\n");
            return;
        }
        runtime.replaceFunction(kOpenScreen, &openScreen);
        runtime.replaceFunction(kLoadModel, &loadModel);
        runtime.replaceFunction(kUnloadModel, &unloadModel);
        runtime.replaceFunction(kFindModel, &findModel);
        runtime.replaceFunction(kResetView, &resetView);
        runtime.replaceFunction(kSetBackground, &setBackground);
        ps2x::pnach::addFrameHook([&runtime]()
                                  {
                                      if (uint8_t *rdram = runtime.memory().getRDRAM())
                                          frame(rdram);
                                  });
        std::fprintf(stderr, "[extras] on: the main menu has Extras\n");
    }
}
