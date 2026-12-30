# Nicktoons: Attack of the Toybots (PS2, NTSC-U SLUS-21605): Toybots.exe.
#   recomp/   ps2_recomp's config (toybots.toml), the Ghidra function map and the SDK map
#   src/      the game's description, SDK bindings, game layer, launcher look and front door slot
#   shadercache/  PCSX2's Direct3D 11 shader cache from a play of the first levels and a sweep of every level (upscaled,
#             the other shader settings at their defaults), the seed of bin/Toybots/shadercache_pcsx2 (reunite_game_program)
# The recompiled code is generated/toybots (tools/generate.py --game toybots); the code libraries and the program are the
# root CMakeLists.txt's reunite_game_code / reunite_game_program.
set(REUNITE_TOYBOTS_GENERATED_DIR "${CMAKE_SOURCE_DIR}/generated/toybots" CACHE PATH
    "Nicktoons: Attack of the Toybots' recompiled code (tools/generate.py --game toybots)")
set(gen "${REUNITE_TOYBOTS_GENERATED_DIR}")
if(NOT EXISTS "${gen}/register_functions.cpp")
    message(STATUS "No recompiled code for Attack of the Toybots in ${gen}: Toybots.exe is not configured. Build "
                   "ps2_recomp, run tools/generate.py --game toybots with your disc image, then configure again.")
    return()
endif()

reunite_game_code(toybots "${gen}")
if(REUNITE_GAME_CODE_ONLY)
    return()
endif()

reunite_game_program(Toybots toybots "${gen}" src/main.cpp src/hle_bindings.cpp src/game_state.cpp src/game_options.cpp
                     src/widescreen.cpp src/menu_pointer.cpp src/button_glyphs.cpp src/controller_picture.cpp
                     src/level_select.cpp src/mech_aim.cpp)
# The launcher (src/launcher), shown in the game's window before the game, in the game's look.
reunite_launcher(Toybots src/launcher_look.cpp src/title_sign.cpp)
# Its slot in the front door (ReUnite.exe, src/frontdoor/game_entry.h): its logo from the player's disc, PLAY starts it.
set_property(GLOBAL APPEND PROPERTY REUNITE_FRONTDOOR_GAME_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/frontdoor_entry.cpp"
             "${CMAKE_CURRENT_SOURCE_DIR}/src/title_sign.cpp")
