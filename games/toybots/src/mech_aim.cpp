// Aiming the mech with the mouse (see mech_aim.h).
#include "mech_aim.h"

#include "game_state.h"
#include "guest_ram.h"
#include "widescreen.h"

#include <cmath>
#include <cstdio>

namespace reunite::toybots::mech_aim
{
    namespace
    {
        // Player 1's character: the player manager
        // *(0x3AB6DC), its players at *(+0x14) (each: +8 its controller, +0x14 its character entity, whose world
        // position is at +0x40; a mech level's is the mech).
        constexpr uint32_t kPlayerManagerPointer = 0x3AB6DCu;
        constexpr uint32_t kPlayers = 0x14u;
        constexpr uint32_t kPlayerEntity = 0x14u;
        constexpr uint32_t kEntityPosition = 0x40u;

        // The world view (gp-0x6F1C) and the camera it draws with: its viewport *(*(view + 0xC) + 4), the width and
        // height floats at +0x1C and +0x20; its cameras *(view + 0x10), up to 4 at +0x10, the current one's index at
        // +0x20. A camera (Camera_ApplyProjection 0x276F20 and its getters 0x276EE0-0x276F18): +0x08 the full angle,
        // +0x0C 0 = the angle spans the width, +0x10 non-zero = no pixel aspect, +0x14 / +0x18 the projection centre as
        // a fraction of the viewport, +0x20 its matrix to the world (rows: right, down, forward, position; the world's y
        // points down), +0x60 active. The projection of a point (X, Y, Z) in the camera's frame: x = W * (+0x14) + sx X / Z,
        // y = H * (+0x18) + sy Y / Z, with sx = (W / 2) / tan(angle / 2) and sy = sx times the pixel aspect when the
        // angle spans the width (0x12A8A8 projects a point so).
        constexpr uint32_t kWorldView = 0x3AA8D4u;
        constexpr uint32_t kViewViewport = 0x0Cu;
        constexpr uint32_t kViewportWidth = 0x1Cu;
        constexpr uint32_t kViewportHeight = 0x20u;
        constexpr uint32_t kViewCameras = 0x10u;
        constexpr uint32_t kCameraList = 0x10u;
        constexpr uint32_t kCameraIndex = 0x20u;
        constexpr uint32_t kCameraAngle = 0x08u;
        constexpr uint32_t kCameraAngleSpansHeight = 0x0Cu;
        constexpr uint32_t kCameraNoAspect = 0x10u;
        constexpr uint32_t kCameraCentreX = 0x14u;
        constexpr uint32_t kCameraCentreY = 0x18u;
        constexpr uint32_t kCameraMatrix = 0x20u;
        constexpr uint32_t kCameraActive = 0x60u;
        constexpr uint32_t kCameraSize = 0x68u;
        constexpr uint32_t kPixelAspect = 0x3F5524u; // read by the projection through the renderer's vtable +0x44

        struct Vec3
        {
            float x = 0.0f, y = 0.0f, z = 0.0f;
        };
        Vec3 readVec(const uint8_t *rdram, uint32_t address)
        {
            return {guest::readFloat(rdram, address), guest::readFloat(rdram, address + 4u), guest::readFloat(rdram, address + 8u)};
        }

        // Player 1's position in the world, false when there is no character.
        bool playerPosition(const uint8_t *rdram, Vec3 &position)
        {
            const uint32_t manager = guest::readWord(rdram, kPlayerManagerPointer);
            if (!guest::inRamRange(manager, kPlayers + 4u))
                return false;
            const uint32_t players = guest::readWord(rdram, manager + kPlayers);
            if (!guest::inRamRange(players, 4u))
                return false;
            const uint32_t player = guest::readWord(rdram, players);
            if (!guest::inRamRange(player, kPlayerEntity + 4u))
                return false;
            const uint32_t entity = guest::readWord(rdram, player + kPlayerEntity);
            if (!guest::inRamRange(entity, kEntityPosition + 12u))
                return false;
            position = readVec(rdram, entity + kEntityPosition);
            return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z);
        }

        // The world view's camera as it projects: its matrix rows, the projection's scales and centre in viewport pixels,
        // the viewport's size. False when it cannot be read.
        struct Projection
        {
            Vec3 right, down, forward, position;
            float sx = 0.0f, sy = 0.0f, cx = 0.0f, cy = 0.0f, width = 0.0f, height = 0.0f;
        };
        bool projection(const uint8_t *rdram, Projection &p)
        {
            const uint32_t view = guest::readWord(rdram, kWorldView);
            if (!guest::inRamRange(view, kViewCameras + 4u))
                return false;
            const uint32_t viewport = guest::readWord(rdram, guest::readWord(rdram, view + kViewViewport) + 4u);
            const uint32_t cameras = guest::readWord(rdram, view + kViewCameras);
            if (!guest::inRamRange(viewport, kViewportHeight + 4u) || !guest::inRamRange(cameras, kCameraIndex + 4u))
                return false;
            const uint32_t index = guest::readWord(rdram, cameras + kCameraIndex);
            const uint32_t camera = index < 4u ? guest::readWord(rdram, cameras + kCameraList + 4u * index) : 0u;
            if (!guest::inRamRange(camera, kCameraSize) || guest::readWord(rdram, camera + kCameraActive) == 0u)
                return false;
            p.width = guest::readFloat(rdram, viewport + kViewportWidth);
            p.height = guest::readFloat(rdram, viewport + kViewportHeight);
            float angle = guest::readFloat(rdram, camera + kCameraAngle);
            if (!(p.width > 0.0f && p.width < 4096.0f && p.height > 0.0f && p.height < 4096.0f && angle > 0.01f && angle < 3.1f))
                return false;
            // At 16:9 the projection draws a width-spanning camera with its angle widened for the call (src/widescreen.h).
            if (widescreen::widensCamera(rdram, camera))
                angle = 2.0f * std::atan(std::tan(0.5f * angle) * widescreen::kWiden);
            const bool spansHeight = guest::readWord(rdram, camera + kCameraAngleSpansHeight) != 0u;
            const float aspect = guest::readWord(rdram, camera + kCameraNoAspect) == 0u ? guest::readFloat(rdram, kPixelAspect) : 1.0f;
            if (!(aspect > 0.1f && aspect < 10.0f))
                return false;
            const float tangent = std::tan(0.5f * angle);
            if (spansHeight)
            {
                p.sy = 0.5f * p.height / tangent;
                p.sx = p.sy / aspect;
            }
            else
            {
                p.sx = 0.5f * p.width / tangent;
                p.sy = p.sx * aspect;
            }
            p.cx = p.width * guest::readFloat(rdram, camera + kCameraCentreX);
            p.cy = p.height * guest::readFloat(rdram, camera + kCameraCentreY);
            p.right = readVec(rdram, camera + kCameraMatrix);
            p.down = readVec(rdram, camera + kCameraMatrix + 0x10u);
            p.forward = readVec(rdram, camera + kCameraMatrix + 0x20u);
            p.position = readVec(rdram, camera + kCameraMatrix + 0x30u);
            return std::isfinite(p.sx) && std::isfinite(p.sy) && std::isfinite(p.cx) && std::isfinite(p.cy);
        }

        bool g_holding = false;
        float g_lastX = 0.0f, g_lastY = -1.0f; // the last direction aimed (up the screen before any)
        uint32_t g_logged = 0u;
    }

    bool active(const uint8_t *rdram)
    {
        return rdram && inGameplay(rdram) && inMechLevel(rdram);
    }

    void aim(const uint8_t *rdram, const ps2x::pointer::Frame &mouse, bool log)
    {
        if ((mouse.held & (1u << ps2x::pointer::Left)) == 0u)
        {
            release();
            return;
        }
        Vec3 mech;
        Projection p;
        if (mouse.inside && playerPosition(rdram, mech) && projection(rdram, p))
        {
            // The cursor's ray: from the camera through the cursor's point of the viewport (the picture shows the whole
            // viewport), in the world.
            const float lx = (mouse.x * p.width - p.cx) / p.sx, ly = (mouse.y * p.height - p.cy) / p.sy;
            const Vec3 ray{lx * p.right.x + ly * p.down.x + p.forward.x, lx * p.right.y + ly * p.down.y + p.forward.y,
                           lx * p.right.z + ly * p.down.z + p.forward.z};
            // Where it meets the ground at the mech's height (y points down: a ray going down has a positive y).
            if (ray.y > 1e-4f && mech.y > p.position.y)
            {
                const float s = (mech.y - p.position.y) / ray.y;
                const float dx = p.position.x + s * ray.x - mech.x, dz = p.position.z + s * ray.z - mech.z;
                // The stick in the camera's frame on the ground: x along the camera's right, y down the screen (towards
                // the camera), as the game reads it.
                const float rightLength = std::hypot(p.right.x, p.right.z), forwardLength = std::hypot(p.forward.x, p.forward.z);
                if (rightLength > 1e-3f && forwardLength > 1e-3f && std::hypot(dx, dz) > 0.25f)
                {
                    const float sx = (dx * p.right.x + dz * p.right.z) / rightLength;
                    const float sy = -(dx * p.forward.x + dz * p.forward.z) / forwardLength;
                    const float length = std::hypot(sx, sy);
                    g_lastX = sx / length;
                    g_lastY = sy / length;
                    if (log && g_logged++ % 30u == 0u)
                        std::fprintf(stderr, "[mech aim] cursor %.3f,%.3f -> ground %.2f,%.2f from the mech at %.2f,%.2f,%.2f: stick %.2f,%.2f\n",
                                     mouse.x, mouse.y, mech.x + dx, mech.z + dz, mech.x, mech.y, mech.z, g_lastX, g_lastY);
                }
            }
        }
        // Off the picture, over the mech itself or without a camera: the last direction.
        ps2x::pointer::holdRightStick(0u, true, g_lastX, g_lastY);
        g_holding = true;
    }

    void release()
    {
        if (!g_holding)
            return;
        ps2x::pointer::holdRightStick(0u, false);
        g_holding = false;
    }
}
