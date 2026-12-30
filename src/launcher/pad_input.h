// ReUnite, GPL-3.0. Controllers for the launcher, through SDL3 as the runtime reads them
// (runtime/ps2xRuntime/src/lib/ps2_host_gamepads.cpp): the same numbering (SDL-<n>: an Xbox controller keeps its XInput
// number, the others take the lowest free one, in the order SDL adds them), the same hints, so a binding captured here
// names the controller the game will read.
//
// SDL is reference counted (SDL_Init / SDL_QuitSubSystem) and the runtime opens it again at its first input sample
// (PS2Runtime::run): close() before the runtime starts. It must be a real close, not a nested open, because the
// runtime numbers the controllers from the SDL_EVENT_GAMEPAD_ADDED events it reads, which SDL sends only when its
// gamepad subsystem starts; were the launcher's SDL still open, those events would already be gone and the game would
// see no controller. The destructor closes too. Without SDL3 in the build, open() returns false and nothing happens.
// Everything here runs on the launcher's (window) thread.
#pragma once

#include <memory>
#include <string>
#include <vector>

namespace reunite::launcher
{
    // One frame of controller input for the pages (any controller counts).
    struct PadFrame
    {
        bool up = false, down = false, left = false, right = false; // a press, then repeats while held (D-pad, left stick)
        bool confirm = false; // Cross / A (the bottom face button) or Start
        bool back = false;    // Circle / B (right) or Triangle / Y (top: the game's own "back")
        bool restore = false; // Square / X (left): the Controls page's DEFAULT
        bool active = false;  // any controller input this frame: the pages can switch their key hints to the pad
        std::string captured; // in capture mode, once: the binding pressed ("SDL-0/FaceSouth", "SDL-1/+LeftTrigger",
                              // "SDL-0/-LeftY"); capture mode then ends
    };

    struct PadDevice
    {
        int slot = -1;    // SDL-<slot>
        std::string name; // SDL's name of the controller
    };

    class PadInput
    {
    public:
        PadInput();
        ~PadInput();
        PadInput(const PadInput &) = delete;
        PadInput &operator=(const PadInput &) = delete;

        bool open(); // SDL_Init(SDL_INIT_GAMEPAD) with the runtime's hints; false without SDL3 or when it fails
        void close(); // closes the controllers and SDL's gamepad subsystem (back to the count before open)
        [[nodiscard]] bool isOpen() const;

        PadFrame poll(); // once per frame: SDL's events (controllers plugged in and out), then the controllers' state
        [[nodiscard]] std::vector<PadDevice> devices() const;

        // Capture mode: the next button, stick direction or trigger (past half way) pressed on any controller becomes
        // PadFrame::captured; no navigation meanwhile. What is already held when it starts must be let go first, so the
        // press that chose "rebind" is not taken. The Guide button is never taken (it belongs to the system).
        void beginCapture();
        void cancelCapture();
        [[nodiscard]] bool capturing() const;

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
