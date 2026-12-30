// Modified by ReUnite (2026-10-24): new file, commands of the test-driver pad FIFO for the port's own tools.
#pragma once

#include <string_view>

// PS2X_PAD_FIFO lines that start with '!' are commands. The runtime serves "!save" and "!load"; any other command is
// offered to the handler the port registers here (ReUnite: "!profile <seconds> [<ms>]" starts a host-thread profile
// the moment the test driver sees the level on screen). Called on the input sampling thread; return true when the
// line was handled, false to have it logged as ignored.
namespace ps2x::padfifo
{
    using CommandHandler = bool (*)(std::string_view command, void *user);
    void setCommandHandler(CommandHandler handler, void *user) noexcept;
}
