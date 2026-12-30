# ReUnite: static recompilations of the Nicktoons games (PS2) for PC.
#
#   runtime/          reused PS2Recomp-based runtime, IOP emulation and recompiler (see CREDITS.md)
#   thirdparty/       reused PCSX2 GS integration
#   src/              what every program shares (settings, the launcher, data folders) and the front door, ReUnite.exe
#   games/<game>/     one game: its recompiler data (recomp/), its game layer (src/) and its program (Unite.exe, ...)
#   generated/<game>/ that game's recompiled code, made from your disc by tools/generate.py (never committed)
#
# Without a game's generated/ folder only the recompiler (ps2_recomp), the tools and the front door are configured:
# build ps2_recomp, run tools/generate.py, then configure again. The generated-code settings follow
# urban-reign-recomp's (CREDITS.md).
cmake_minimum_required(VERSION 3.21)
project(ReUnite LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# The recompiled code assumes MSVC's semantics: no type-based aliasing, wrapping signed arithmetic, no FMA contraction.
# The runtime uses SSE4.1 intrinsics, which Clang and GCC only accept with the ISA enabled.
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(REUNITE_CL ON)
else()
    set(REUNITE_CL OFF)
    if(MSVC) # clang-cl
        add_compile_options(-msse4.1 /clang:-fno-strict-aliasing /clang:-fwrapv /clang:-ffp-contract=off)
    else()
        add_compile_options(-msse4.1 -fno-strict-aliasing -fwrapv -ffp-contract=off)
        # The program finds the libraries built next to it (SDL3, the PCSX2 GS) in its own folder.
        set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
        set(CMAKE_BUILD_RPATH "$ORIGIN")
        set(CMAKE_INSTALL_RPATH "$ORIGIN")
    endif()
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # PCSX2's GS renders into an X11 child window of the game window (XWayland on a Wayland desktop).
    set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_X11 ON CACHE BOOL "" FORCE)
endif()

option(REUNITE_BUILD_RECOMP "Build the recompiler (ps2_recomp)" ON)
option(REUNITE_BUILD_TOOLS "Build the offline tools (vu1_recomp, gs_replay)" OFF)
option(REUNITE_DEBUG_UI "Build the ImGui runtime debugger into ReUnite (F1)" ON)
if(WIN32)
    option(REUNITE_FFMPEG "FFmpeg for the runtime's libmpeg HLE (prebuilt LGPL build, downloaded at configure)" ON)
else()
    option(REUNITE_FFMPEG "FFmpeg for the runtime's libmpeg HLE (the system's, via pkg-config)" OFF)
endif()
option(REUNITE_PCSX2_GS "Build PCSX2's GS (pcsx2gs.dll / libpcsx2gs.so)" ON)
option(REUNITE_GAME_CODE_ONLY "Only compile the generated code against the runtime headers (no runtime, no link)" OFF)
set(REUNITE_GAME_CODE_LIBRARY_DIR "" CACHE PATH
    "Link the game code libraries built elsewhere (e.g. by clang-cl with REUNITE_GAME_CODE_ONLY) instead of compiling generated/<game>")

set(REUNITE_RUNTIME_INCLUDE "${CMAKE_SOURCE_DIR}/runtime/ps2xRuntime/include")

# --- Runtime, recompiler, PCSX2 GS ---------------------------------------------------------------------------------
if(REUNITE_GAME_CODE_ONLY)
    # What ps2_runtime passes on to the code that uses it (its PUBLIC includes and definitions).
    add_library(reunite_runtime_headers INTERFACE)
    target_include_directories(reunite_runtime_headers INTERFACE
        "${REUNITE_RUNTIME_INCLUDE}" "${CMAKE_SOURCE_DIR}/runtime/ps2xRuntime/src/lib/Kernel"
        "${CMAKE_SOURCE_DIR}/runtime/ps2xIOP/include")
    target_compile_definitions(reunite_runtime_headers INTERFACE PS2_RUNTIME_LOGS=1 PS2X_ENABLE_IOP_RPC_TRACE=1)
    set(REUNITE_RUNTIME_TARGET reunite_runtime_headers)
else()
    set(PS2X_BUILD_RECOMP ${REUNITE_BUILD_RECOMP})
    set(PS2X_BUILD_TOOLS ${REUNITE_BUILD_TOOLS})
    set(PS2X_ENABLE_DEBUG_UI ${REUNITE_DEBUG_UI} CACHE BOOL "" FORCE)
    set(PS2X_ENABLE_FFMPEG ${REUNITE_FFMPEG} CACHE BOOL "" FORCE)
    set(PS2X_ENABLE_AGRESSIVE_LOGS OFF CACHE BOOL "" FORCE)
    set(PS2X_ENABLE_SCCACHE OFF CACHE BOOL "" FORCE)
    add_subdirectory(runtime EXCLUDE_FROM_ALL)
    # runtime/ is EXCLUDE_FROM_ALL so only what ReUnite links gets built; the recompiler and the tools are programs of
    # their own and belong to the default build.
    foreach(program ps2_recomp vu1_recomp gs_replay ps2x_tests)
        if(TARGET ${program})
            set_target_properties(${program} PROPERTIES EXCLUDE_FROM_ALL OFF)
        endif()
    endforeach()
    if(REUNITE_PCSX2_GS AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
        add_subdirectory(thirdparty/pcsx2-gs EXCLUDE_FROM_ALL)
        target_link_libraries(ps2_runtime PRIVATE pcsx2gs_api)
    endif()
    set(REUNITE_RUNTIME_TARGET ps2_runtime)
    if(REUNITE_BUILD_TOOLS)
        # VU microcode disassembler on PCSX2's tables (tools/vu_disasm/vu_disasm.cpp): vu_disasm <image.bin> [first [last]]
        add_executable(vu_disasm tools/vu_disasm/vu_disasm.cpp)
        target_include_directories(vu_disasm PRIVATE "${CMAKE_SOURCE_DIR}/thirdparty/pcsx2/pcsx2/DebugTools")
        target_compile_features(vu_disasm PRIVATE cxx_std_20)
        # The launcher's disc art decoder against tools/launcher/ttl.py (tools/launcher/disc_art_check.py runs both):
        # disc_art_check <image> <out dir> | --load <image>... | --fuzz <image> <iterations> [seed]. No runtime needed.
        add_executable(disc_art_check tools/launcher/disc_art_check.cpp src/iso9660.cpp src/launcher/disc_art.cpp
                       src/launcher/toshi.cpp src/launcher/xui.cpp src/sha256.cpp)
        target_include_directories(disc_art_check PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/games/unite/src")
        target_compile_features(disc_art_check PRIVATE cxx_std_20)
        if(MSVC)
            target_compile_options(disc_art_check PRIVATE /W3 /utf-8)
            target_compile_definitions(disc_art_check PRIVATE _CRT_SECURE_NO_WARNINGS)
        endif()
    endif()
endif()

# --- Programs ------------------------------------------------------------------------------------------------------
# What every ReUnite program shares (the front door ReUnite.exe and each game's exe): the bin/ folder, MSVC's options,
# a Windows program (no console window; started with redirected output, as the tools do, stdout and stderr still go
# there), UTF-8 as the process's code page (src/ReUnite.manifest: paths with any characters through narrow strings;
# Windows 10 1903 and later), the application icon (src/ReUnite.rc.in: the exe's, the window's and the taskbar's) and
# the Visual C++ runtime next to the exes (app-local deployment of Microsoft's redistributable files, so a release runs
# on a PC without the redistributable installed; tools/release.py ships what is in the folder).
if(MSVC)
    set(REUNITE_ICON "${CMAKE_SOURCE_DIR}/assets/icon/reunite.ico")
    configure_file(src/ReUnite.rc.in "${CMAKE_BINARY_DIR}/ReUnite.rc" @ONLY)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    include(InstallRequiredSystemLibraries)
    set(REUNITE_VC_RUNTIME_DLLS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS})
endif()
function(reunite_program target)
    target_include_directories(${target} PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_compile_features(${target} PRIVATE cxx_std_20)
    set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    if(MSVC)
        target_compile_options(${target} PRIVATE /W3 /utf-8)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
        set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE ON)
        target_link_options(${target} PRIVATE /ENTRY:mainCRTStartup)
        target_sources(${target} PRIVATE "${CMAKE_SOURCE_DIR}/src/ReUnite.manifest" "${CMAKE_BINARY_DIR}/ReUnite.rc")
        set_source_files_properties("${CMAKE_BINARY_DIR}/ReUnite.rc" TARGET_DIRECTORY ${target}
                                    PROPERTIES OBJECT_DEPENDS "${REUNITE_ICON}")
        foreach(runtime_dll ${REUNITE_VC_RUNTIME_DLLS})
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${runtime_dll}" "$<TARGET_FILE_DIR:${target}>")
        endforeach()
    endif()
endfunction()

# miniz (thirdparty/miniz, MIT): the launcher reads HD texture packs out of .zip files with it
# (src/launcher/texture_pack.cpp). Reading only, and without zlib's names (a zlib may be linked as well).
if(NOT REUNITE_GAME_CODE_ONLY)
    add_library(reunite_miniz STATIC thirdparty/miniz/miniz.c)
    target_include_directories(reunite_miniz PUBLIC "${CMAKE_SOURCE_DIR}/thirdparty/miniz")
    target_compile_definitions(reunite_miniz PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES MINIZ_NO_DEFLATE_APIS)
    if(MSVC)
        target_compile_definitions(reunite_miniz PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()
endif()

# The generated code of every game: files above this size are compiled without MSVC's /d2OptimizeHugeFunctions (it can
# take tens of minutes on one function) and in their own job pool, because each needs several GB in MSVC's pass 2
# (C1002).
set(REUNITE_HUGE_SOURCE_BYTES 900000 CACHE STRING "Generated files larger than this go to <game>_game_code_huge")
set(REUNITE_HUGE_JOBS 6 CACHE STRING "Concurrent compiles of the huge generated files (Ninja)")
set_property(GLOBAL APPEND PROPERTY JOB_POOLS reunite_huge=${REUNITE_HUGE_JOBS})

# A game's recompiled code (generated/<game>, `gen`) as two static libraries, <game>_game_code and
# <game>_game_code_huge (only when some generated file is over REUNITE_HUGE_SOURCE_BYTES), or the ones built elsewhere
# (REUNITE_GAME_CODE_LIBRARY_DIR/games/<game>).
function(reunite_game_code game gen)
    if(REUNITE_GAME_CODE_LIBRARY_DIR AND NOT REUNITE_GAME_CODE_ONLY)
        set(lib "${REUNITE_GAME_CODE_LIBRARY_DIR}/games/${game}/${CMAKE_STATIC_LIBRARY_PREFIX}${game}_game_code${CMAKE_STATIC_LIBRARY_SUFFIX}")
        set(hugeLib "${REUNITE_GAME_CODE_LIBRARY_DIR}/games/${game}/${CMAKE_STATIC_LIBRARY_PREFIX}${game}_game_code_huge${CMAKE_STATIC_LIBRARY_SUFFIX}")
        if(NOT EXISTS "${lib}")
            message(FATAL_ERROR "No prebuilt game code for ${game} in ${REUNITE_GAME_CODE_LIBRARY_DIR}/games/${game}")
        endif()
        add_library(${game}_game_code STATIC IMPORTED GLOBAL)
        set_target_properties(${game}_game_code PROPERTIES IMPORTED_LOCATION "${lib}")
        target_include_directories(${game}_game_code INTERFACE "${gen}")
        if(EXISTS "${hugeLib}")
            target_link_libraries(${game}_game_code INTERFACE "${hugeLib}")
        endif()
        target_link_libraries(${game}_game_code INTERFACE ${REUNITE_RUNTIME_TARGET})
        return()
    endif()
    file(GLOB generatedSources CONFIGURE_DEPENDS "${gen}/*.cpp")
    set(hugeSources "")
    foreach(source IN LISTS generatedSources)
        file(SIZE "${source}" sourceBytes)
        if(sourceBytes GREATER REUNITE_HUGE_SOURCE_BYTES AND NOT source MATCHES "register_functions\\.cpp$")
            list(APPEND hugeSources "${source}")
        endif()
    endforeach()
    list(REMOVE_ITEM generatedSources ${hugeSources})

    # A game whose generated files are all below the limit has no huge library (a static library needs sources).
    if(hugeSources)
        add_library(${game}_game_code_huge STATIC ${hugeSources})
        target_include_directories(${game}_game_code_huge PUBLIC "${gen}")
        target_link_libraries(${game}_game_code_huge PUBLIC ${REUNITE_RUNTIME_TARGET})
        set_property(TARGET ${game}_game_code_huge PROPERTY JOB_POOL_COMPILE reunite_huge)
        if(REUNITE_CL)
            target_compile_options(${game}_game_code_huge PRIVATE /bigobj /fp:precise /GS- /W0)
        elseif(MSVC) # clang-cl
            target_compile_options(${game}_game_code_huge PRIVATE /bigobj /GS- /W0 /clang:-g0)
        else()
            target_compile_options(${game}_game_code_huge PRIVATE -w -g0)
        endif()
    endif()

    add_library(${game}_game_code STATIC ${generatedSources})
    if(hugeSources)
        target_link_libraries(${game}_game_code PUBLIC ${game}_game_code_huge)
    endif()
    target_include_directories(${game}_game_code PUBLIC "${gen}")
    target_link_libraries(${game}_game_code PUBLIC ${REUNITE_RUNTIME_TARGET})
    set_target_properties(${game}_game_code PROPERTIES UNITY_BUILD OFF)
    target_precompile_headers(${game}_game_code PRIVATE
        "${REUNITE_RUNTIME_INCLUDE}/ps2_runtime_macros.h"
        "${REUNITE_RUNTIME_INCLUDE}/ps2_runtime.h"
        "${gen}/ps2_recompiled_functions.h"
        "${gen}/ps2_recompiled_stubs.h"
        "${REUNITE_RUNTIME_INCLUDE}/ps2_syscalls.h"
        "${REUNITE_RUNTIME_INCLUDE}/ps2_stubs.h")
    # register_functions.cpp is one huge table initializer that runs once at start-up: seconds without the PCH and the
    # optimizer, hours with them.
    if(REUNITE_CL)
        target_compile_options(${game}_game_code PRIVATE
            /bigobj /fp:precise /GS- /d2OptimizeHugeFunctions /W0 /MP $<$<CONFIG:RelWithDebInfo>:/Ob2>)
        set_source_files_properties("${gen}/register_functions.cpp" PROPERTIES
            COMPILE_OPTIONS "/Od" SKIP_PRECOMPILE_HEADERS ON)
    elseif(MSVC) # clang-cl: no debug info for ~19k files, no warnings
        target_compile_options(${game}_game_code PRIVATE /bigobj /GS- /W0 /clang:-g0)
        set_source_files_properties("${gen}/register_functions.cpp" PROPERTIES
            COMPILE_OPTIONS "/Od" SKIP_PRECOMPILE_HEADERS ON)
    else()
        target_compile_options(${game}_game_code PRIVATE -w -g0)
        set_source_files_properties("${gen}/register_functions.cpp" PROPERTIES
            COMPILE_OPTIONS "-O0" SKIP_PRECOMPILE_HEADERS ON)
    endif()
endfunction()

# The button prompts' keyboard and mouse art (src/button_glyphs.cpp): Kenney's Input
# Prompts 1.5A (CC0, assets/button_prompts/License.txt), built into every game's program as text (src/button_art.h) and
# drawn with nanosvg (thirdparty/nanosvg). Configuring again picks up a changed SVG.
file(GLOB REUNITE_BUTTON_ART CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/assets/button_prompts/*.svg")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${REUNITE_BUTTON_ART})
set(REUNITE_BUTTON_ART_SOURCE "// Generated by CMakeLists.txt from assets/button_prompts (Kenney's Input Prompts 1.5A, CC0).\n#include \"button_art.h\"\n\nnamespace reunite::art\n{\n    const File kFiles[] = {\n")
foreach(svg IN LISTS REUNITE_BUTTON_ART)
    get_filename_component(name "${svg}" NAME_WE)
    file(READ "${svg}" text)
    string(APPEND REUNITE_BUTTON_ART_SOURCE "        {\"${name}\", R\"svg(${text})svg\"},\n")
endforeach()
string(APPEND REUNITE_BUTTON_ART_SOURCE "    };\n    const size_t kFileCount = sizeof(kFiles) / sizeof(kFiles[0]);\n}\n")
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/button_art_data.cpp" CONTENT "${REUNITE_BUTTON_ART_SOURCE}" @ONLY)

# A game's program `target` (Unite.exe, ...): the start-up every game shares (src/game_program.h) and the game's own
# sources (the arguments after `gen`), linked with its recompiled code, the runtime, its VU1 programs
# (generated/<game>/vu1) and its shader cache seed (games/<game>/shadercache).
function(reunite_game_program target game gen)
    add_executable(${target} ${ARGN}
        "${CMAKE_SOURCE_DIR}/src/game_program.cpp" "${CMAKE_SOURCE_DIR}/src/game_disc.cpp"
        "${CMAKE_SOURCE_DIR}/src/sdk_bindings.cpp" "${CMAKE_SOURCE_DIR}/src/data_dir.cpp"
        "${CMAKE_SOURCE_DIR}/src/sha256.cpp" "${CMAKE_SOURCE_DIR}/src/native_profile.cpp"
        "${CMAKE_SOURCE_DIR}/src/watchpoint.cpp" "${CMAKE_SOURCE_DIR}/src/crash_dump.cpp" "${CMAKE_SOURCE_DIR}/src/settings.cpp"
        "${CMAKE_SOURCE_DIR}/src/iso9660.cpp" "${CMAKE_SOURCE_DIR}/src/guest_ram.cpp"
        "${CMAKE_SOURCE_DIR}/src/frame_rate.cpp" "${CMAKE_SOURCE_DIR}/src/widescreen.cpp"
        "${CMAKE_SOURCE_DIR}/src/gui_widget.cpp" "${CMAKE_SOURCE_DIR}/src/menu_mouse.cpp"
        "${CMAKE_SOURCE_DIR}/src/button_glyphs.cpp" "${CMAKE_BINARY_DIR}/button_art_data.cpp")
    reunite_program(${target})
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/thirdparty/nanosvg")
    target_link_libraries(${target} PRIVATE ${game}_game_code ps2_runtime)
    if(MSVC)
        target_compile_options(${target} PRIVATE /fp:precise)
        # /FORCE:MULTIPLE: WinAPI vs raylib CloseWindow. /LTCG: ps2_runtime is built with /GL. A 16 MB stack: deep guest
        # call chains run on the host stack.
        target_link_options(${target} PRIVATE /FORCE:MULTIPLE /STACK:16777216 $<$<CONFIG:RelWithDebInfo>:/LTCG>)
        target_link_libraries(${target} PRIVATE dbghelp winmm)
    else()
        # The 16 MB thread stack is set at run time (src/game_program.cpp); dl: the PCSX2 GS is loaded with dlopen.
        find_package(Threads REQUIRED)
        target_link_options(${target} PRIVATE -rdynamic)
        target_link_libraries(${target} PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
    endif()
    if(REUNITE_DEBUG_UI AND TARGET rlImGui)
        target_sources(${target} PRIVATE "${CMAKE_SOURCE_DIR}/runtime/ps2xRuntime/src/lib/ps2_debug_panel.cpp")
        target_include_directories(${target} PRIVATE "${CMAKE_SOURCE_DIR}/runtime/ps2xRuntime/src/lib")
        target_link_libraries(${target} PRIVATE rlImGui imgui)
        target_compile_definitions(${target} PRIVATE PS2X_ENABLE_DEBUG_UI=1)
    endif()
    if(TARGET pcsx2gs)
        add_dependencies(${target} pcsx2gs)
    endif()
    if(COMMAND ps2x_stage_ffmpeg_runtime_dlls)
        ps2x_stage_ffmpeg_runtime_dlls(${target})
    endif()
    # The game's shader cache seed into its data folder next to the exe (bin/<target>/shadercache_pcsx2), only where
    # that has no file of the name: a player's own cache, which grows as they play, is never replaced.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/shadercache")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/shadercache"
                    "-DDST=$<TARGET_FILE_DIR:${target}>/${target}/shadercache_pcsx2"
                    -P "${CMAKE_SOURCE_DIR}/thirdparty/pcsx2-gs/tools/copy_if_missing.cmake"
            VERBATIM) # paths with spaces
    endif()
    # VU1/VU0 microcode compiled ahead of time: the game's code images captured with PS2X_VU1_CAPTURE/PS2X_VU0_CAPTURE
    # and compiled by vu1_recomp into generated/<game>/vu1 (game data, not committed; built here with the runtime's
    # compiler whatever builds the EE code). Images not compiled stay interpreted.
    file(GLOB vu1Sources CONFIGURE_DEPENDS "${gen}/vu1/*.cpp")
    if(vu1Sources)
        add_library(${game}_vu1_code STATIC ${vu1Sources})
        target_include_directories(${game}_vu1_code PRIVATE "${CMAKE_SOURCE_DIR}/runtime/ps2xRuntime/src/lib/vu")
        target_link_libraries(${game}_vu1_code PUBLIC ps2_runtime)
        target_link_libraries(${target} PRIVATE ${game}_vu1_code)
        target_compile_definitions(${target} PRIVATE REUNITE_HAS_VU1_PROGRAMS=1)
        if(MSVC)
            # /d2OptimizeHugeFunctions: without it MSVC leaves the big block functions unoptimized (C4883) with huge
            # stack frames (UR's finding on its vertex program).
            target_compile_options(${game}_vu1_code PRIVATE /bigobj /fp:precise /W0 /MP /d2OptimizeHugeFunctions
                                   $<$<CONFIG:RelWithDebInfo>:/Ob2>)
        else()
            target_compile_options(${game}_vu1_code PRIVATE -w)
        endif()
        list(LENGTH vu1Sources vu1Count)
        message(STATUS "${target} VU1 programs: ${vu1Count} generated files from ${gen}/vu1")
    endif()
endfunction()

# The launcher (src/launcher: the pages shown in the game's window before the game) in a game's program `target`, with
# the game's description and look (the arguments after `target`: games/<game>/src/launcher_look.cpp). It reads HD texture
# packs out of .zip files (miniz), the controllers through the runtime's SDL3 (src/launcher/pad_input.cpp; ps2_runtime
# links it privately) and opens Windows' Open dialog (ole32 / uuid, src/launcher/file_dialog.cpp).
function(reunite_launcher target)
    target_sources(${target} PRIVATE ${ARGN}
        "${CMAKE_SOURCE_DIR}/src/launcher/disc_art.cpp" "${CMAKE_SOURCE_DIR}/src/launcher/toshi.cpp"
        "${CMAKE_SOURCE_DIR}/src/launcher/xui.cpp"
        "${CMAKE_SOURCE_DIR}/src/launcher/launcher_settings.cpp" "${CMAKE_SOURCE_DIR}/src/launcher/pad_input.cpp"
        "${CMAKE_SOURCE_DIR}/src/launcher/launcher.cpp" "${CMAKE_SOURCE_DIR}/src/launcher/launcher_look.cpp"
        "${CMAKE_SOURCE_DIR}/src/launcher/launcher_draw.cpp" "${CMAKE_SOURCE_DIR}/src/launcher/file_dialog.cpp"
        "${CMAKE_SOURCE_DIR}/src/launcher/texture_pack.cpp" "${CMAKE_SOURCE_DIR}/src/launcher/canvas.cpp"
        "${CMAKE_SOURCE_DIR}/src/launcher/xui_draw.cpp")
    target_link_libraries(${target} PRIVATE reunite_miniz)
    if(TARGET SDL3::SDL3-shared)
        target_link_libraries(${target} PRIVATE SDL3::SDL3-shared)
        target_compile_definitions(${target} PRIVATE REUNITE_HAS_SDL3=1)
    endif()
    if(MSVC)
        target_link_libraries(${target} PRIVATE ole32 uuid)
    endif()
endfunction()

# The games, each with its own program: every games/<game>/CMakeLists.txt.
file(GLOB REUNITE_GAME_LISTS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/games/*/CMakeLists.txt")
foreach(gameList IN LISTS REUNITE_GAME_LISTS)
    get_filename_component(gameDir "${gameList}" DIRECTORY)
    add_subdirectory("${gameDir}")
endforeach()

# ReUnite.exe, the front door: the games' logos, then the chosen game's program (src/frontdoor/CMakeLists.txt).
if(NOT REUNITE_GAME_CODE_ONLY)
    add_subdirectory(src/frontdoor)
endif()
