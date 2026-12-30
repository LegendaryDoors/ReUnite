# Modified by ReUnite (2026-10-23): options renamed URBAN_BUILD_RECOMP/URBAN_BUILD_TOOLS -> PS2X_BUILD_RECOMP/PS2X_BUILD_TOOLS.
# The PS2Recomp parts the port uses (runtime/README.md). Replaces upstream's top-level CMakeLists.txt, which also
# builds the analyzer, the studio, the unit tests and the Android/Vita targets.

if(PS2X_BUILD_RECOMP)
    add_subdirectory(ps2xRecomp)
endif()

add_subdirectory(ps2xIOP)
add_subdirectory(ps2xRuntime)

if(PS2X_BUILD_TOOLS)
    add_subdirectory(ps2xTest)
endif()
