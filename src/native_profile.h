// Native sampling profiler of the host threads (Windows). Adapted from urban-reign-recomp's src/urban/native_profile
// (GPL-3.0; see CREDITS.md): the same sampler and reports, with ReUnite's names, English labels and this game's layout.
#pragma once

#include <filesystem>

namespace reunite::nativeprofile
{
    // REUNITE_NATIVE_PROFILE=<start>:<duration>[:<interval_ms>] (seconds; default interval 1 ms): from <start>
    // seconds after launch, for <duration> seconds, every named thread (GameThread, GSThread, IOPThread, the VU/GIF
    // workers...) is suspended briefly and its program counter taken; the GameThread's stack is walked
    // (REUNITE_NATIVE_PROFILE_WALK=<thread name> picks another). At the end the self time per function (recompiled
    // sub_XXXXXXXX code and runtime functions alike), the inclusive time and a split by subsystem go to stderr.
    // REUNITE_NATIVE_PROFILE_STACKS=<file> writes the folded stacks ("root;...;leaf count"), _LINES=<n> the n hottest
    // source lines, _TIMELINE=<file> every walked sample with its time.
    void startFromEnvironment();

    // The same profile, started now (the test driver's "!profile <seconds> [<ms>]" pad FIFO command, games/unite/src/main.cpp).
    // One at a time: a request while one runs is ignored.
    void startNow(double durationSeconds, double intervalMs = 1.0);

    // F6 in the game window starts a capture, F6 again stops it; F7 adds a mark. profile_<n>.txt (the FPS line of every
    // second, per-thread hot spots, game-thread time per subsystem), profile_<n>_stacks.txt (folded stacks),
    // profile_<n>_frames.txt, profile_<n>_presents.txt and profile_<n>_timeline.txt are written to <directory>.
    void startCaptureHotkey(const std::filesystem::path &directory);

    // Called once per game frame from the game thread (when a frame hook exists): remembers the frame's time so a
    // capture can line the game thread's samples up with the frames.
    void noteGameFrame();

    // Seconds since the profiler clock started (process start): the time base of the timeline files.
    double elapsedSeconds();
}
