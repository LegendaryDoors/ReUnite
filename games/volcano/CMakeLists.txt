# Nicktoons: Battle for Volcano Island (PS2, NTSC-U SLUS-21469): Volcano.exe.
#   recomp/   ps2_recomp's config (volcano.toml), the Ghidra function map and the SDK map
#   src/      the game's description, SDK bindings, launcher look and game layer
#   shadercache/  PCSX2's Direct3D 11 shader cache from a play-through of the story at the default settings (the bonus
#             levels compile nothing more), the seed of bin/Volcano/shadercache_pcsx2 (reunite_game_program)
#   tools/    the launcher mockup
# The recompiled code is generated/volcano (tools/generate.py --game volcano); the code libraries and the program are the
# root CMakeLists.txt's reunite_game_code / reunite_game_program.
set(REUNITE_VOLCANO_GENERATED_DIR "${CMAKE_SOURCE_DIR}/generated/volcano" CACHE PATH
    "Nicktoons: Battle for Volcano Island's recompiled code (tools/generate.py --game volcano)")
set(gen "${REUNITE_VOLCANO_GENERATED_DIR}")
if(NOT EXISTS "${gen}/register_functions.cpp")
    message(STATUS "No recompiled code for Battle for Volcano Island in ${gen}: Volcano.exe is not configured. Build "
                   "ps2_recomp, run tools/generate.py --game volcano with your disc image, then configure again.")
    return()
endif()

reunite_game_code(volcano "${gen}")
if(REUNITE_GAME_CODE_ONLY)
    return()
endif()

reunite_game_program(Volcano volcano "${gen}" src/main.cpp src/hle_bindings.cpp src/game_state.cpp src/game_options.cpp
                     src/widescreen.cpp src/menu_pointer.cpp src/button_glyphs.cpp src/level_select.cpp
                     src/upscale_fixes.cpp src/extras.cpp src/console.cpp)
# The launcher (src/launcher), shown in the game's window before the game, in the game's look.
reunite_launcher(Volcano src/launcher_look.cpp)
# Its slot in the front door (ReUnite.exe, src/frontdoor/game_entry.h): its logo from the player's disc, PLAY starts it.
set_property(GLOBAL APPEND PROPERTY REUNITE_FRONTDOOR_GAME_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/frontdoor_entry.cpp")
