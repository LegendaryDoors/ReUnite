// The keyboard and mouse art of the button prompts (button_glyphs.cpp): Kenney's "Input Prompts" 1.5A, CC0
// (assets/button_prompts/License.txt), one SVG per key or mouse element, built into the program by CMakeLists.txt
// (button_art_data.cpp in the build folder, from assets/button_prompts/*.svg).
#pragma once

#include <cstddef>
#include <string_view>

namespace reunite::art
{
    struct File
    {
        const char *name; // the file name without ".svg": keyboard_e, keyboard_arrow_up, mouse_left, ...
        const char *svg;  // its text
    };
    extern const File kFiles[];
    extern const size_t kFileCount;

    // The SVG text of a file; empty when there is none.
    inline std::string_view find(std::string_view name)
    {
        for (size_t i = 0; i < kFileCount; ++i)
            if (name == kFiles[i].name)
                return kFiles[i].svg;
        return {};
    }
}
