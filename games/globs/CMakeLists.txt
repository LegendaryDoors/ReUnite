# SpongeBob SquarePants featuring Nicktoons: Globs of Doom (PS2, NTSC-U SLUS-21818): Globs.exe.
#   recomp/   ps2_recomp's config (globs.toml), the Ghidra function map and the SDK map
#   src/      the game's description, SDK bindings, game layer, launcher look and front door slot
#   shadercache/  PCSX2's Direct3D 11 shader cache from a sweep of every level and a play-through (upscaled, the other shader settings at
#             their defaults), the seed of bin/Globs/shadercache_pcsx2 (reunite_game_program)
# The recompiled code is generated/globs (tools/generate.py --game globs); the code libraries and the program are the
# root CMakeLists.txt's reunite_game_code / reunite_game_program.
set(REUNITE_GLOBS_GENERATED_DIR "${CMAKE_SOURCE_DIR}/generated/globs" CACHE PATH
    "SpongeBob SquarePants featuring Nicktoons: Globs of Doom's recompiled code (tools/generate.py --game globs)")
set(gen "${REUNITE_GLOBS_GENERATED_DIR}")
if(NOT EXISTS "${gen}/register_functions.cpp")
    message(STATUS "No recompiled code for Globs of Doom in ${gen}: Globs.exe is not configured. Build ps2_recomp, run "
                   "tools/generate.py --game globs with your disc image, then configure again.")
    return()
endif()

reunite_game_code(globs "${gen}")
if(REUNITE_GAME_CODE_ONLY)
    return()
endif()

reunite_game_program(Globs globs "${gen}" src/main.cpp src/hle_bindings.cpp src/game_state.cpp src/game_options.cpp src/widescreen.cpp
                     src/menu_pointer.cpp src/button_glyphs.cpp src/level_select.cpp
                     src/extras.cpp src/console.cpp src/photo_mode.cpp src/cheats.cpp)
# The Cheats page draws with the GS DLL's interface table.
target_link_libraries(Globs PRIVATE pcsx2gs_api)
# The launcher (src/launcher), shown in the game's window before the game, in the game's look.
reunite_launcher(Globs src/launcher_look.cpp src/title_logo.cpp)
# Its slot in the front door (ReUnite.exe, src/frontdoor/game_entry.h): its logo from the player's disc, PLAY starts it.
set_property(GLOBAL APPEND PROPERTY REUNITE_FRONTDOOR_GAME_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/frontdoor_entry.cpp"
             "${CMAKE_CURRENT_SOURCE_DIR}/src/title_logo.cpp")
