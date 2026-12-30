// Photo mode (F10, or L3 and R3 together, in play): the world stands still, the game's own
// picture layers of text and gauges go, and the camera flies free. The camera is the game's: its camera manager still makes the
// developers' free camera (AFreeCamera) at every start and nothing in the retail game chooses it. It moves with the left
// stick and turns with the right one as they wrote it; the arrow keys and the mouse turn it here, E and Q raise and lower
// it. The model viewer (extras.cpp) uses the same camera, so the keys work there too.
#include "extras.h"

#include "game_state.h"
#include "ps2_runtime.h"
#include "runtime/ps2_input_options.h"
#include "runtime/ps2_keyboard.h"
#include "runtime/ps2_pnach.h"
#include "runtime/ps2_port_message.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace reunite::globs
{
    namespace
    {
        using guest::inRamRange;
        using guest::readFloat;
        using guest::readWord;
        using guest::writeByte;
        using guest::writeFloat;
        using guest::writeWord;

        // The camera manager *(0x3D8FE0) (0x126A10): the camera in use +0 (CameraManager_SelectCamera 0x126C10 writes it; 0
        // the game's, 1 a scripted scene's, 2 the free one), then the cameras. A camera's matrix from +0x10: right, down
        // (the world's y points down), forward, place; the free camera's "held still" byte +0x300, its speed +0x304.
        constexpr uint32_t kCameraManager = 0x3D8FE0u;
        constexpr uint32_t kGameCamera = 0u;
        constexpr uint32_t kFreeCamera = 2u;
        constexpr uint32_t kCameras = 4u;
        constexpr uint32_t kRight = 0x10u;
        constexpr uint32_t kDown = 0x20u;
        constexpr uint32_t kForward = 0x30u;
        constexpr uint32_t kPlace = 0x40u;
        constexpr uint32_t kMatrixEnd = 0x50u;
        constexpr uint32_t kHeldStill = 0x300u;
        constexpr uint32_t kSpeed = 0x304u;
        constexpr uint32_t kCameraBytes = 0x308u;
        // The 2D over the world: the GUI's root widget (*(0x3D9070)+0x2CC) and XUI's (kXuiRoot); a widget's flags' bit 0:
        // it and everything in it is drawn.
        constexpr uint32_t kGuiManager = 0x3D9070u;
        constexpr uint32_t kGuiRoot = 0x2CCu;
        constexpr uint32_t kWidgetShown = 1u;
        constexpr uint32_t kViewerVtable = 0x3BE2D0u; // the model viewer's state

        constexpr uint16_t kPadL3 = 0x0002u; // libpad's bits
        constexpr uint16_t kPadR3 = 0x0004u;
        constexpr float kTurnRate = 1.6f;      // radians a second, the arrow keys
        constexpr float kMouseTurn = 0.0025f;  // radians a pixel
        constexpr float kSteepest = 0.985f;    // the forward's y at most: never straight up or down
        constexpr float kFaster = 4.0f;        // Shift

        class PhotoMode
        {
        public:
            explicit PhotoMode(PS2Runtime &runtime) : m_runtime(runtime) {}

            void frame()
            {
                uint8_t *rdram = m_runtime.memory().getRDRAM();
                if (!rdram)
                    return;
                const auto now = std::chrono::steady_clock::now();
                const float seconds = std::min(std::chrono::duration<float>(now - m_last).count(), 0.1f);
                m_last = now;
                const bool pressed = toggled();
                const uint32_t manager = readWord(rdram, kCameraManager);
                if (!inRamRange(manager, kCameras + 4u * (kFreeCamera + 1u)))
                    return;
                const uint32_t camera = readWord(rdram, manager + kCameras + 4u * kFreeCamera);
                if (!inRamRange(camera, kCameraBytes))
                    return;
                const uint32_t inUse = readWord(rdram, manager);
                const uint32_t top = topStateVtable(rdram);
                // Read from the game each time, so that a save state made in photo mode comes back in it.
                bool on = inUse == kFreeCamera && top == kInGameStateVtable && guest::readByte(rdram, kAppWorldPaused) != 0u;
                if (pressed && on)
                {
                    writeWord(rdram, manager, kGameCamera);
                    writeByte(rdram, kAppWorldPaused, 0u);
                    showPictureLayers(rdram, true);
                    ps2x::message::show({});
                    std::fprintf(stderr, "[photo] off\n");
                    on = false;
                }
                else if (pressed && inUse == kGameCamera && inGameplay(rdram))
                {
                    const uint32_t from = readWord(rdram, manager + kCameras + 4u * kGameCamera);
                    if (inRamRange(from, kMatrixEnd))
                    {
                        for (uint32_t at = kRight; at < kMatrixEnd; at += 4u)
                            writeWord(rdram, camera + at, readWord(rdram, from + at));
                        writeByte(rdram, camera + kHeldStill, 0u);
                        writeWord(rdram, manager, kFreeCamera);
                        writeByte(rdram, kAppWorldPaused, 1u);
                        ps2x::message::show("Photo mode   WASD: move   Arrows, or click and move the mouse: look\n"
                                            "E, Q: up, down   Shift: faster   F10: back to the game",
                                            6.0f);
                        std::fprintf(stderr, "[photo] on\n");
                        on = true;
                    }
                }
                const bool viewer = inUse == kFreeCamera && top == kViewerVtable;
                if (on != m_wasOn)
                    ps2_host_input::setMouseCameraEnabled(on);
                m_wasOn = on;
                if (on)
                    showPictureLayers(rdram, false);
                if (on || viewer)
                    steer(rdram, camera, seconds, on);
                else
                    m_speed = 0.0f;
            }

        private:
            bool toggled()
            {
                const uint32_t presses = ps2x::keyboard::portKeyPresses();
                const bool sticks = (ps2x::keyboard::padButtons(0u) & (kPadL3 | kPadR3)) == (kPadL3 | kPadR3);
                const bool pressed = presses != m_presses || (sticks && !m_sticks);
                m_presses = presses;
                m_sticks = sticks;
                return pressed;
            }

            static void showPictureLayers(uint8_t *rdram, bool shown)
            {
                const uint32_t gui = readWord(rdram, kGuiManager);
                const uint32_t xui = readWord(rdram, kXuiManagerPointer);
                const uint32_t roots[] = {inRamRange(gui, kGuiRoot + 4u) ? readWord(rdram, gui + kGuiRoot) : 0u,
                                          inRamRange(xui, kXuiRoot + 4u) ? readWord(rdram, xui + kXuiRoot) : 0u};
                for (const uint32_t root : roots)
                    if (inRamRange(root, kWidgetLayout.size))
                    {
                        const uint32_t flags = readWord(rdram, root + kWidgetLayout.flags);
                        writeWord(rdram, root + kWidgetLayout.flags, shown ? flags | kWidgetShown : flags & ~kWidgetShown);
                    }
            }

            // The keyboard's and mouse's part of the camera; the sticks are the game's own.
            void steer(uint8_t *rdram, uint32_t camera, float seconds, bool mouse)
            {
                const uint32_t held = ps2x::keyboard::held();
                auto axis = [held](uint32_t plus, uint32_t minus)
                { return static_cast<float>((held & plus) != 0u) - static_cast<float>((held & minus) != 0u); };
                float right = axis(ps2x::keyboard::HeldRight, ps2x::keyboard::HeldLeft) * kTurnRate * seconds;
                float down = axis(ps2x::keyboard::HeldDown, ps2x::keyboard::HeldUp) * kTurnRate * seconds;
                if (mouse)
                {
                    const ps2_host_input::MouseCameraInput move = ps2_host_input::consumeMouseCameraInput();
                    right += move.x * kMouseTurn;
                    down += move.y * kMouseTurn;
                }
                if (right != 0.0f || down != 0.0f)
                    turn(rdram, camera, right, down);
                const float speed = readFloat(rdram, camera + kSpeed);
                if (m_speed == 0.0f)
                    m_speed = speed;
                const float wanted = m_speed * ((held & ps2x::keyboard::HeldShift) != 0u ? kFaster : 1.0f);
                if (speed != wanted)
                    writeFloat(rdram, camera + kSpeed, wanted);
                // In the viewer Q is the next model (its L1): up and down are photo mode's.
                if (const float lift = mouse ? axis(ps2x::keyboard::HeldQ, ps2x::keyboard::HeldE) : 0.0f; lift != 0.0f)
                    writeFloat(rdram, camera + kPlace + 4u, readFloat(rdram, camera + kPlace + 4u) + lift * wanted * seconds);
            }

            static void turn(uint8_t *rdram, uint32_t camera, float right, float down)
            {
                const float x = readFloat(rdram, camera + kForward);
                const float y = readFloat(rdram, camera + kForward + 4u);
                const float z = readFloat(rdram, camera + kForward + 8u);
                if (!(std::hypot(x, z) > 1e-4f))
                    return;
                const float heading = std::atan2(z, x) - right;
                const float slope = std::sin(std::clamp(std::asin(std::clamp(y, -1.0f, 1.0f)) + down, -std::asin(kSteepest), std::asin(kSteepest)));
                const float level = std::sqrt(1.0f - slope * slope);
                const float cx = std::cos(heading), cz = std::sin(heading);
                const float rows[3][3] = {{cz, 0.0f, -cx}, {-slope * cx, level, -slope * cz}, {level * cx, slope, level * cz}};
                const uint32_t at[3] = {kRight, kDown, kForward};
                for (uint32_t row = 0u; row < 3u; ++row)
                    for (uint32_t i = 0u; i < 3u; ++i)
                        writeFloat(rdram, camera + at[row] + 4u * i, rows[row][i]);
            }

            PS2Runtime &m_runtime;
            std::chrono::steady_clock::time_point m_last{};
            uint32_t m_presses = 0u;
            bool m_sticks = false;
            bool m_wasOn = false;
            float m_speed = 0.0f;
        };
    }

    void installPhotoMode(PS2Runtime &runtime)
    {
        static PhotoMode photo(runtime);
        ps2x::pnach::addFrameHook([]() { photo.frame(); });
    }
}
