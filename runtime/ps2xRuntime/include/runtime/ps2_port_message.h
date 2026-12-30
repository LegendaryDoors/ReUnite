// Added by ReUnite (2026-12-26): a line of text over the picture from a port.
#pragma once

#include <string>

namespace ps2x::message
{
    // Shows `text` in the picture's top left corner, where the save states' messages appear, for `seconds` (the last
    // half second fades). Another call replaces it, an empty text clears it. Any thread.
    void show(std::string text, float seconds = 2.5f);

    // The text shown now and how opaque it is; false when there is none. The host's presenter.
    [[nodiscard]] bool overlayMessage(std::string &text, float &alpha);
}
