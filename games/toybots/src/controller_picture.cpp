// The CONTROL SETTINGS page's diagram in the button symbols of the device in use (src/button_glyphs.h repaintPicture;
//).
//
// The diagram is a picture with the PlayStation symbols painted in (DATA/GUI/PS2_CONTROLLERA.TRB, B for the other control
// scheme, MECH for the mech's), stored vector-quantised: one byte per 2x2 block indexing a table of 256 blocks of four
// RGBA texels. The GS gets that compressed form, so PCSX2's replacements never see the picture; instead it is rebuilt in
// guest RAM as the game loads it, before the game prepares the texture: decoded, its symbols repainted, and the blocks
// that changed compressed again into the table's entries no unchanged block uses. The page loads its picture each time
// it opens, so it shows the style in use then.
#include "button_glyphs.h"
#include "game_options.h"

#include "guest_ram.h"
#include "ps2_runtime.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace reunite::toybots
{
    namespace
    {
        using prompts::PictureSymbol;

        // The 'ttex' handler of the game's resource files (the TRB symbol table 0x353770, through 0x276A40): sets up a
        // texture record right after its file is loaded (a0 the record: +4 its name, +8 format, +0xC/+0x10 width and
        // height, +0x20 the table's entries, +0xF8 the table, +0xFC the indices, both pointers into the file's texture
        // section; it then marks the indices uncached and queues the upload, after which the section's memory is reused).
        // Wrapped: the diagrams are rebuilt before the game's own set-up.
        constexpr uint32_t kTextureSetUp = 0x282BA0u;
        constexpr uint32_t kVectorQuantised = 7u;
        constexpr uint32_t kTableEntries = 256u;
        PS2Runtime::RecompiledFunction g_textureSetUp = nullptr;

        // The symbols' boxes (their dark discs and shields, measured on the decoded
        // pictures). A and B (the two control schemes) have the same symbols in the same places, only the labels beside
        // them change places; the mech's are its two sticks (the left one the keyboard's move keys; the right one the mouse
        // button that aims it, mech_aim.h) and R2. The other languages' diagrams (_DUT, _FRE, _GER, _ITA, _SPA) are a
        // picture of the whole controller with its callouts: left as they are.
        constexpr PictureSymbol kSchemeSymbols[] = {
            {prompts::kCircle, {25, 24, 27, 27}},   {prompts::kTriangle, {24, 80, 27, 27}}, {prompts::kSquare, {24, 136, 27, 27}},
            {prompts::kCross, {24, 192, 27, 27}},   {prompts::kL2, {277, 25, 30, 29}},      {prompts::kR2, {277, 82, 30, 29}},
        };
        constexpr PictureSymbol kMechSymbols[] = {
            {prompts::kLeftStick, {191, 52, 34, 34}},
            {prompts::kRightStick, {191, 108, 34, 34}},
            {prompts::kR2, {192, 167, 30, 29}},
        };

        struct Diagram
        {
            std::string_view name; // the texture's name in its file
            std::span<const PictureSymbol> symbols;
            size_t context = 0u;   // whose bindings it shows (the prompts' contexts): gameplay's, the mech's
        };
        constexpr Diagram kDiagrams[] = {
            {"ps2_controllera.tga", kSchemeSymbols},
            {"ps2_controllerb.tga", kSchemeSymbols},
            {"ps2_controllermech.tga", kMechSymbols, kMechPromptContext},
        };

        std::string guestName(const uint8_t *rdram, uint32_t address)
        {
            std::string text;
            for (uint32_t i = 0; i < 64u && guest::inRamRange(address + i, 1u); ++i)
            {
                const char c = static_cast<char>(guest::readByte(rdram, address + i));
                if (c == '\0')
                    break;
                text += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return text;
        }

        using Block = std::array<uint8_t, 16>; // four texels, RGBA, top-left, top-right, bottom-left, bottom-right

        // Two blocks' difference: the colours' squared differences, alpha counted twice (it is on the GS's 0..0x80).
        uint32_t distance(const Block &a, const Block &b)
        {
            uint32_t sum = 0u;
            for (size_t i = 0; i < 16u; ++i)
            {
                const int d = (static_cast<int>(a[i]) - static_cast<int>(b[i])) * ((i & 3u) == 3u ? 2 : 1);
                sum += static_cast<uint32_t>(d * d);
            }
            return sum;
        }

        // The picture's blocks that differ from `old` compressed again: into the table's entries no unchanged block uses
        // (k-means over the changed blocks, seeded far from the entries kept), every changed block then the nearest of all
        // entries. Returns the number of entries replaced.
        size_t recompress(std::vector<Block> &table, std::vector<uint8_t> &indices, const std::vector<Block> &old, const std::vector<Block> &now)
        {
            std::array<uint32_t, kTableEntries> used{};
            std::vector<size_t> changed;
            for (size_t b = 0; b < now.size(); ++b)
                if (now[b] != old[b])
                    changed.push_back(b);
                else
                    ++used[indices[b]];
            if (changed.empty())
                return 0u;
            std::vector<size_t> kept, spare;
            for (size_t e = 0; e < kTableEntries; ++e)
                (used[e] != 0u ? kept : spare).push_back(e);
            const auto nearest = [&](const Block &block, const std::vector<size_t> &entries, uint32_t &best)
            {
                size_t index = entries.empty() ? 0u : entries.front();
                best = std::numeric_limits<uint32_t>::max();
                for (size_t e : entries)
                    if (const uint32_t d = distance(block, table[e]); d < best)
                    {
                        best = d;
                        index = e;
                    }
                return index;
            };
            // Seeds: each the changed block farthest from the entries kept and the seeds so far.
            std::vector<uint32_t> far(changed.size());
            for (size_t i = 0; i < changed.size(); ++i)
                nearest(now[changed[i]], kept, far[i]);
            const size_t k = std::min(spare.size(), changed.size());
            for (size_t s = 0; s < k; ++s)
            {
                const size_t pick = static_cast<size_t>(std::max_element(far.begin(), far.end()) - far.begin());
                if (far[pick] == 0u)
                {
                    spare.resize(s);
                    break;
                }
                table[spare[s]] = now[changed[pick]];
                for (size_t i = 0; i < changed.size(); ++i)
                    far[i] = std::min(far[i], distance(now[changed[i]], table[spare[s]]));
            }
            spare.resize(std::min(spare.size(), k));
            std::vector<size_t> all = kept;
            all.insert(all.end(), spare.begin(), spare.end());
            std::vector<size_t> assigned(changed.size());
            for (int iteration = 0; iteration < 8; ++iteration)
            {
                std::vector<std::array<uint32_t, 16>> sums(kTableEntries, std::array<uint32_t, 16>{});
                std::vector<uint32_t> counts(kTableEntries, 0u);
                for (size_t i = 0; i < changed.size(); ++i)
                {
                    uint32_t best = 0u;
                    assigned[i] = nearest(now[changed[i]], all, best);
                    ++counts[assigned[i]];
                    for (size_t c = 0; c < 16u; ++c)
                        sums[assigned[i]][c] += now[changed[i]][c];
                }
                for (size_t e : spare)
                    if (counts[e] != 0u)
                        for (size_t c = 0; c < 16u; ++c)
                            table[e][c] = static_cast<uint8_t>((sums[e][c] + counts[e] / 2u) / counts[e]);
            }
            for (size_t i = 0; i < changed.size(); ++i)
            {
                uint32_t best = 0u;
                indices[changed[i]] = static_cast<uint8_t>(nearest(now[changed[i]], all, best));
            }
            return spare.size();
        }

        // Decodes the diagram, repaints its symbols and writes the blocks and entries that changed back.
        void rebuild(uint8_t *rdram, uint32_t record, const Diagram &diagram)
        {
            const uint32_t width = guest::readWord(rdram, record + 0xCu), height = guest::readWord(rdram, record + 0x10u);
            const uint32_t table = guest::readWord(rdram, record + 0xF8u), pixels = guest::readWord(rdram, record + 0xFCu);
            const uint32_t blocksX = width / 2u, blocksY = height / 2u, blocks = blocksX * blocksY;
            if (guest::readWord(rdram, record + 8u) != kVectorQuantised || guest::readWord(rdram, record + 0x20u) != kTableEntries ||
                width == 0u || height == 0u || width % 2u || height % 2u || width > 1024u || height > 1024u ||
                !guest::inRamRange(table, kTableEntries * 16u) || !guest::inRamRange(pixels, blocks))
            {
                std::fprintf(stderr, "[prompts] %s: not the picture expected (format %u, %ux%u): left as it is\n", std::string(diagram.name).c_str(),
                             guest::readWord(rdram, record + 8u), width, height);
                return;
            }
            const auto start = std::chrono::steady_clock::now();
            std::vector<Block> entries(kTableEntries);
            for (uint32_t e = 0; e < kTableEntries; ++e)
                for (uint32_t c = 0; c < 16u; ++c)
                    entries[e][c] = guest::readByte(rdram, table + 16u * e + c);
            std::vector<uint8_t> indices(blocks);
            for (uint32_t b = 0; b < blocks; ++b)
                indices[b] = guest::readByte(rdram, pixels + b);
            std::vector<uint8_t> rgba(static_cast<size_t>(width) * height * 4u);
            std::vector<Block> old(blocks);
            for (uint32_t b = 0; b < blocks; ++b)
            {
                old[b] = entries[indices[b]];
                const uint32_t bx = b % blocksX, by = b / blocksX;
                for (uint32_t j = 0; j < 4u; ++j)
                    std::copy_n(&old[b][4u * j], 4u, &rgba[((2u * by + (j >> 1u)) * width + 2u * bx + (j & 1u)) * 4u]);
            }
            // The diagram shows gameplay's controls: gameplay's bindings (context 0).
            if (!prompts::repaintPicture(diagram.symbols, rgba.data(), width, height, diagram.context))
                return;
            std::vector<Block> now(blocks);
            for (uint32_t b = 0; b < blocks; ++b)
            {
                const uint32_t bx = b % blocksX, by = b / blocksX;
                for (uint32_t j = 0; j < 4u; ++j)
                    std::copy_n(&rgba[((2u * by + (j >> 1u)) * width + 2u * bx + (j & 1u)) * 4u], 4u, &now[b][4u * j]);
            }
            const std::vector<Block> before = entries;
            const size_t replaced = recompress(entries, indices, old, now);
            for (uint32_t e = 0; e < kTableEntries; ++e)
                if (entries[e] != before[e])
                    for (uint32_t c = 0; c < 16u; ++c)
                        guest::writeByte(rdram, table + 16u * e + c, entries[e][c]);
            for (uint32_t b = 0; b < blocks; ++b)
                guest::writeByte(rdram, pixels + b, indices[b]);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            std::fprintf(stderr, "[prompts] %s rebuilt: %zu table entries replaced, %.1f ms\n", std::string(diagram.name).c_str(), replaced, ms);
        }

        // The texture set-up (a0 the record): a diagram is rebuilt first.
        void textureSetUp(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t record = getRegU32(ctx, 4);
            if (guest::inRamRange(record, 0x100u))
            {
                const std::string name = guestName(rdram, guest::readWord(rdram, record + 4u));
                for (const Diagram &diagram : kDiagrams)
                    if (name == diagram.name)
                        rebuild(rdram, record, diagram);
            }
            ctx->pc = kTextureSetUp;
            g_textureSetUp(rdram, ctx, runtime);
        }
    }

    void installControllerDiagrams(PS2Runtime &runtime)
    {
        g_textureSetUp = runtime.lookupFunction(kTextureSetUp);
        if (!g_textureSetUp || !runtime.replaceFunction(kTextureSetUp, &textureSetUp))
            std::fprintf(stderr, "[prompts] the texture set-up is not in the recompiled code: the controls diagram keeps the PlayStation symbols\n");
    }
}
