// Nicktoons: Battle for Volcano Island's GUI at a raised internal resolution.
#include "game_options.h"

#include "guest_ram.h"
#include "ps2_runtime.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace reunite::volcano
{
    namespace
    {
        // The popup panels (the hint box, class 0x30A010; their draw 0x17D060, the class's +0x14) are nine pieces of an
        // atlas: a translucent fill, four edges and four corners, the pieces at +0x58 (top, bottom, left, right, then the
        // corners), their sub-images' records at +0x78 (and +0x98, the top and bottom edges of a narrow panel). The draw
        // lays them out each frame (0x17C870, 0x17CAB0, 0x17CD10: corners at +0x5C, the record's texture coordinates
        // copied to +0x60, flipped for the far side) and then draws each (its class's +0x14; a sprite's 0x29F588). A
        // record: its rectangle in texels at +0x08 (x0, y0, x1, y1), the coordinates of its corners at +0x1C..+0x38. Each
        // piece's coordinates reach the sub-image's very edge: drawn at the PS2's resolution a pixel's centre stays
        // inside, but upscaled the pixels along an edge sample, with the game's bilinear filter, half the texel beyond
        // it, outside the sub-image: along the seam between the fill and the bottom edge the box lost its colour for a
        // pixel (a line of what is behind it). Above 1x, each piece's coordinates are brought half a texel inside its
        // sub-image just before it is drawn (the next frame's layout copies them afresh).
        constexpr uint32_t kSpriteDraw = 0x29F588u;
        constexpr uint32_t kPanelDraw = 0x17D060u;
        constexpr uint32_t kWidgetParent = 0x0Cu;
        constexpr uint32_t kWidgetClass = 0x08u;
        constexpr uint32_t kClassDraw = 0x14u;
        constexpr uint32_t kPanelPieces = 0x58u;
        constexpr uint32_t kPanelRecords = 0x78u;
        constexpr uint32_t kPanelNarrowRecords = 0x98u;
        constexpr uint32_t kPieceCount = 8u;
        constexpr uint32_t kPieceCoordinates = 0x60u;
        constexpr uint32_t kRecordRect = 0x08u;
        constexpr uint32_t kRecordCoordinates = 0x1Cu;

        PS2Runtime::RecompiledFunction g_spriteDraw = nullptr;

        struct Box
        {
            float u0, v0, u1, v1;
            bool operator==(const Box &) const = default;
        };

        Box boundsOf(const float (&uv)[8])
        {
            Box b{uv[0], uv[1], uv[0], uv[1]};
            for (int i = 2; i < 8; i += 2)
            {
                b.u0 = std::min(b.u0, uv[i]);
                b.u1 = std::max(b.u1, uv[i]);
                b.v0 = std::min(b.v0, uv[i + 1]);
                b.v1 = std::max(b.v1, uv[i + 1]);
            }
            return b;
        }

        void readCoordinates(const uint8_t *rdram, uint32_t address, float (&uv)[8])
        {
            for (int i = 0; i < 8; ++i)
                uv[i] = guest::readFloat(rdram, address + 4u * static_cast<uint32_t>(i));
        }

        // A piece of a popup panel about to be drawn: its coordinates half a texel inside its sub-image.
        void insetPanelPiece(uint8_t *rdram, uint32_t piece)
        {
            const uint32_t panel = guest::readWord(rdram, piece + kWidgetParent);
            if (!guest::inRamRange(panel, kPanelNarrowRecords + 4u * kPieceCount))
                return;
            const uint32_t cls = guest::readWord(rdram, panel + kWidgetClass);
            if (!guest::inRamRange(cls, kClassDraw + 4u) || guest::readWord(rdram, cls + kClassDraw) != kPanelDraw)
                return;
            uint32_t index = kPieceCount;
            for (uint32_t i = 0u; i < kPieceCount && index == kPieceCount; ++i)
                if (guest::readWord(rdram, panel + kPanelPieces + 4u * i) == piece)
                    index = i;
            const uint32_t coordinates = guest::readWord(rdram, piece + kPieceCoordinates);
            if (index == kPieceCount || !guest::inRamRange(coordinates, 32u))
                return;
            float uv[8];
            readCoordinates(rdram, coordinates, uv);
            const Box box = boundsOf(uv);
            // Its sub-image: the record whose corners these are (the panel's or its narrow form's).
            for (const uint32_t records : {kPanelRecords, kPanelNarrowRecords})
            {
                const uint32_t record = guest::readWord(rdram, panel + records + 4u * index);
                if (!guest::inRamRange(record, kRecordCoordinates + 32u))
                    continue;
                float recordUv[8];
                readCoordinates(rdram, record + kRecordCoordinates, recordUv);
                if (!(boundsOf(recordUv) == box))
                    continue;
                const int x0 = static_cast<int>(guest::readWord(rdram, record + kRecordRect));
                const int y0 = static_cast<int>(guest::readWord(rdram, record + kRecordRect + 4u));
                const int x1 = static_cast<int>(guest::readWord(rdram, record + kRecordRect + 8u));
                const int y1 = static_cast<int>(guest::readWord(rdram, record + kRecordRect + 12u));
                if (x1 <= x0 || y1 <= y0 || !(box.u1 > box.u0) || !(box.v1 > box.v0))
                    return;
                const float halfU = 0.5f * (box.u1 - box.u0) / static_cast<float>(x1 - x0);
                const float halfV = 0.5f * (box.v1 - box.v0) / static_cast<float>(y1 - y0);
                for (int i = 0; i < 8; i += 2)
                {
                    uv[i] += uv[i] == box.u0 ? halfU : -halfU;
                    uv[i + 1] += uv[i + 1] == box.v0 ? halfV : -halfV;
                    guest::writeFloat(rdram, coordinates + 4u * static_cast<uint32_t>(i), uv[i]);
                    guest::writeFloat(rdram, coordinates + 4u * static_cast<uint32_t>(i + 1), uv[i + 1]);
                }
                return;
            }
        }

        void spriteDraw(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            insetPanelPiece(rdram, getRegU32(ctx, 4));
            ctx->pc = kSpriteDraw;
            g_spriteDraw(rdram, ctx, runtime);
        }
    }

    void installUpscaleFixes(PS2Runtime &runtime)
    {
        const char *scale = std::getenv("PS2X_GS_SCALE");
        if (!scale || std::atoi(scale) <= 1)
            return;
        g_spriteDraw = runtime.lookupFunction(kSpriteDraw);
        if (!g_spriteDraw || !runtime.replaceFunction(kSpriteDraw, &spriteDraw))
            std::fprintf(stderr, "[upscale] the sprite draw 0x%x is not in the recompiled code: the popup boxes keep their seams\n",
                         kSpriteDraw);
    }
}
