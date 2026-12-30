// ReUnite (2026-10-23): the ps2x_tests runner for the suites ReUnite brings in from PS2Recomp's ps2xTest.
// Same shape as upstream's ps2xTest/src/main.cpp (ran-j/PS2Recomp, GPL-3.0): each suite
// registers itself through a register_* function and MiniTest runs them all.
#include "ps2_runtime.h" // first, as in ../tools: <windows.h> (via the GS headers) defines EXCEPTION_BREAKPOINT, which breaks PS2Exception
#include "MiniTest.h"

#include <cstdlib>
#include <iostream>

// The runtime library references the generated EE function table (a game's register_functions.cpp); these tests run
// no EE code, so they get an empty one, as the offline tools in ../tools do.
const uint32_t g_ps2RecompiledFunctionTableBase = 0u;
const uint32_t g_ps2RecompiledFunctionTableEnd = 0u;
const uint32_t g_ps2RecompiledFunctionTableSlotCount = 0u;
PS2Runtime::RecompiledFunction g_ps2RecompiledFunctionTable[1] = {};

void register_ps2_float_semantics_tests();
void register_ps2_input_bindings_tests();

int main()
{
    register_ps2_float_semantics_tests();
    register_ps2_input_bindings_tests();
    const int failed = MiniTest::Run();
    std::cout.flush();
    std::cerr.flush();
    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
