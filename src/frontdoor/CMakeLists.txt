# ReUnite.exe, the front door: the games side by side (picker.h), then
# the chosen game's own program (Unite.exe, ...), which shows its settings pages. No runtime, no game code: the
# launcher's painter (raylib) and disc art reader draw the picker with the player's Nicktoons Unite! disc, SDL3 reads
# the controllers.
# The other games' slots: each game's folder adds its source to REUNITE_FRONTDOOR_GAME_SOURCES (game_entry.h).
get_property(REUNITE_FRONTDOOR_GAME_SOURCES GLOBAL PROPERTY REUNITE_FRONTDOOR_GAME_SOURCES)
add_executable(ReUnite frontdoor.cpp picker.cpp unite_logo.cpp alpha_logo.cpp game_entry.cpp game_process.cpp
    "${CMAKE_SOURCE_DIR}/src/data_dir.cpp" "${CMAKE_SOURCE_DIR}/src/iso9660.cpp"
    "${CMAKE_SOURCE_DIR}/src/launcher/disc_art.cpp" "${CMAKE_SOURCE_DIR}/src/launcher/toshi.cpp"
    "${CMAKE_SOURCE_DIR}/src/launcher/xui.cpp"
    "${CMAKE_SOURCE_DIR}/src/launcher/launcher_draw.cpp" "${CMAKE_SOURCE_DIR}/src/launcher/pad_input.cpp"
    "${CMAKE_SOURCE_DIR}/src/launcher/file_dialog.cpp"
    ${REUNITE_FRONTDOOR_GAME_SOURCES})
reunite_program(ReUnite)
# The picker reads Nicktoons Unite!'s disc (games/unite/src/disc.h).
target_include_directories(ReUnite PRIVATE "${CMAKE_SOURCE_DIR}/games/unite/src")
target_link_libraries(ReUnite PRIVATE raylib)
if(TARGET SDL3::SDL3-shared)
    target_link_libraries(ReUnite PRIVATE SDL3::SDL3-shared)
    target_compile_definitions(ReUnite PRIVATE REUNITE_HAS_SDL3=1)
endif()
