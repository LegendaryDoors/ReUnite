# Nicktoons Unite! (PS2, NTSC-U SLUS-21284): Unite.exe.
#   recomp/        ps2_recomp's config (unite.toml), the Ghidra function map and the SDK map
#   src/           the game layer: the game's description and SDK bindings, game states, frame rate, widescreen, menus
#                  by mouse, button prompts
#   shadercache/   PCSX2's shader cache from a 100% play-through and a sweep of every level, the seed
#                  of bin/Unite/shadercache_pcsx2
# The recompiled code is generated/unite (tools/generate.py). The generated-code settings follow urban-reign-recomp's
# (CREDITS.md); the code libraries and the program are the root CMakeLists.txt's reunite_game_code / reunite_game_program.
set(REUNITE_UNITE_GENERATED_DIR "${CMAKE_SOURCE_DIR}/generated/unite" CACHE PATH
    "Nicktoons Unite!'s recompiled code (tools/generate.py)")
set(gen "${REUNITE_UNITE_GENERATED_DIR}")
if(NOT EXISTS "${gen}/register_functions.cpp")
    message(STATUS "No recompiled code for Nicktoons Unite! in ${gen}: Unite.exe is not configured. Build ps2_recomp, "
                   "run tools/generate.py with your disc image, then configure again.")
    return()
endif()

reunite_game_code(unite "${gen}")
if(REUNITE_GAME_CODE_ONLY)
    return()
endif()

# --- Unite.exe -----------------------------------------------------------------------------------------------------
reunite_game_program(Unite unite "${gen}"
    src/main.cpp src/hle_bindings.cpp src/game_options.cpp src/game_state.cpp src/menu_pointer.cpp
    src/button_glyphs.cpp src/widescreen.cpp src/extras.cpp)
# Its button prompts' description is games/unite/src/button_glyphs.cpp (the shared drawing and the art: the root
# CMakeLists.txt).
# The launcher (src/launcher), shown in the game's window before the game, in the game's look.
reunite_launcher(Unite src/launcher_look.cpp)
