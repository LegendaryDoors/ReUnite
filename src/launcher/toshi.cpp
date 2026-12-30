// ReUnite, GPL-3.0. See toshi.h; each function names the ttl.py function it ports.
#include "launcher/toshi.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace reunite::launcher::toshi
{
    namespace
    {
        // Little-endian reads that fail instead of leaving the bytes (ttl.py's struct.error / IndexError).
        bool u8At(Bytes b, uint64_t offset, uint8_t &out)
        {
            if (offset >= b.size())
                return false;
            out = b[size_t(offset)];
            return true;
        }

        bool u16At(Bytes b, uint64_t offset, uint16_t &out)
        {
            if (offset > b.size() || b.size() - offset < 2u)
                return false;
            const uint8_t *p = b.data() + offset;
            out = uint16_t(p[0] | (p[1] << 8));
            return true;
        }

        bool u32At(Bytes b, uint64_t offset, uint32_t &out)
        {
            if (offset > b.size() || b.size() - offset < 4u)
                return false;
            const uint8_t *p = b.data() + offset;
            out = uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
            return true;
        }

        // A NUL-terminated string (ttl.py _cstr: an error without the NUL).
        bool stringAt(Bytes b, uint64_t offset, std::string &out)
        {
            if (offset >= b.size())
                return false;
            const auto begin = b.begin() + ptrdiff_t(offset);
            const auto end = std::find(begin, b.end(), uint8_t(0));
            if (end == b.end())
                return false;
            out.assign(reinterpret_cast<const char *>(b.data() + offset), size_t(end - begin));
            return true;
        }

        // Python's b[offset:offset + size]: cut at the end, empty past it.
        Bytes slice(Bytes b, uint64_t offset, uint64_t size)
        {
            if (offset >= b.size())
                return {};
            return b.subspan(size_t(offset), size_t(std::min<uint64_t>(size, b.size() - offset)));
        }

        // GS alpha (0x80 = opaque) on 0..255, with ttl.py's rounding.
        uint8_t gsAlpha(uint8_t a)
        {
            return a >= 0x80u ? uint8_t(255u) : uint8_t((a * 255u + 64u) / 128u);
        }

        // PSMCT16: A1 B5 G5 R5 (ttl.py _rgba16).
        std::array<uint8_t, 4> rgba16(uint16_t v)
        {
            const uint32_t r = v & 31u, g = (v >> 5) & 31u, b = (v >> 10) & 31u;
            return {uint8_t((r << 3) | (r >> 2)), uint8_t((g << 3) | (g >> 2)), uint8_t((b << 3) | (b >> 2)),
                    uint8_t((v & 0x8000u) ? 255u : 0u)};
        }

        std::string lower(std::string_view s)
        {
            std::string out(s);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            return out;
        }

        bool fail(std::string &error, std::string message)
        {
            error = std::move(message);
            return false;
        }
    }

    // ttl.py btec()
    bool expandSection(Bytes block, uint64_t capacity, std::vector<uint8_t> &out, std::string &error, uint64_t *blockBytes)
    {
        uint32_t version = 0u, packed = 0u, unpacked = 0u;
        if (block.size() < 16u || std::memcmp(block.data(), "BTEC", 4) != 0 || !u32At(block, 4u, version) ||
            (version != 0x10002u && version != 0x10003u) || !u32At(block, 8u, packed) || !u32At(block, 12u, unpacked) ||
            unpacked > capacity)
            return fail(error, "damaged compressed section");
        const size_t headerBytes = version == 0x10003u ? 20u : 16u;
        uint8_t key = 0u;
        if (block.size() < headerBytes || packed > block.size() - headerBytes ||
            (version == 0x10003u && !u8At(block, 16u, key)))
            return fail(error, "damaged compressed section");
        std::vector<uint8_t> o;
        o.reserve(unpacked);
        const Bytes src = block.subspan(headerBytes, packed);
        size_t pos = 0u;
        const auto next = [&](uint8_t &b)
        {
            if (pos >= src.size())
                return false;
            b = src[pos++];
            return true;
        };
        while (pos < src.size())
        {
            uint8_t b0 = 0u, b1 = 0u;
            next(b0);
            size_t length = (b0 & 0x3Fu) + 1u;
            if (b0 & 0x40u)
            {
                if (!next(b1))
                    return fail(error, "damaged compressed section");
                length = ((size_t(b0 & 0x3Fu) << 8) | b1) + 1u;
            }
            if (o.size() + length > unpacked)
                return fail(error, "damaged compressed section");
            if (b0 & 0x80u)
            {
                if (src.size() - pos < length)
                    return fail(error, "damaged compressed section");
                for (size_t i = 0u; i < length; ++i)
                    o.push_back(uint8_t(src[pos + i] ^ key));
                pos += length;
                continue;
            }
            uint8_t c0 = 0u, c1 = 0u;
            if (!next(c0))
                return fail(error, "damaged compressed section");
            size_t distance = (c0 & 0x7Fu) + 1u;
            if (c0 & 0x80u)
            {
                if (!next(c1))
                    return fail(error, "damaged compressed section");
                distance = ((size_t(c0 & 0x7Fu) << 8) | c1) + 1u;
            }
            if (distance > o.size())
                return fail(error, "damaged compressed section");
            const size_t start = o.size() - distance;
            for (size_t i = 0u; i < length; ++i)
                o.push_back(o[start + i]); // byte by byte: the copy may overlap what it writes
        }
        if (o.size() != unpacked)
            return fail(error, "damaged compressed section");
        out = std::move(o);
        if (blockBytes)
            *blockBytes = headerBytes + uint64_t(packed);
        return true;
    }

    // ttl.py tsfl()
    bool parseContainer(Bytes file, Container &out, std::string &error)
    {
        if (file.size() < 12u || std::memcmp(file.data(), "TSFL", 4) != 0 || std::memcmp(file.data() + 8, "TRBF", 4) != 0)
            return fail(error, "not a TSFL/TRBF file");
        uint32_t length = 0u;
        u32At(file, 4u, length);
        const uint64_t end = std::min<uint64_t>(8u + uint64_t(length), file.size());
        Container c;
        bool haveSection = false, compressed = false;
        Bytes relc, header, packed, sect;
        bool haveRelc = false;
        for (uint64_t pos = 12u; pos + 8u <= end;)
        {
            uint32_t size = 0u;
            u32At(file, pos + 4u, size);
            // ttl.py would cut such a chunk short; nothing on the disc has one, so it can only be damage.
            if (size > file.size() - (pos + 8u))
                return fail(error, "a chunk runs past the end of the file");
            const Bytes body = file.subspan(size_t(pos + 8u), size);
            const uint8_t *tag = file.data() + pos;
            // A later chunk of the same tag replaces an earlier one, as in ttl.py's dict.
            if (std::memcmp(tag, "SECT", 4) == 0)
            {
                sect = body;
                haveSection = true;
            }
            else if (std::memcmp(tag, "RELC", 4) == 0)
            {
                relc = body;
                haveRelc = true;
            }
            else if (std::memcmp(tag, "SYMB", 4) == 0)
            {
                c.symbols = body;
                c.hasSymbols = true;
            }
            else if (std::memcmp(tag, "SECC", 4) == 0)
            {
                packed = body;
                compressed = true;
            }
            else if (std::memcmp(tag, "HDRX", 4) == 0)
                header = body;
            pos += 8u + ((uint64_t(size) + 3u) & ~uint64_t(3u)); // chunks start 4-byte aligned (the game's loader)
        }
        // The section table: +4 the count, then 16 bytes a section from +8, +0 its flags, +4 its size (every entry's two
        // words inside the table, which also bounds the count).
        struct Entry
        {
            uint32_t flags = 0u, size = 0u;
        };
        std::vector<Entry> table;
        uint32_t count = 0u;
        bool tableRead = u32At(header, 4u, count);
        for (uint32_t i = 0u; tableRead && i < count; ++i)
        {
            Entry e;
            tableRead = u32At(header, 8u + 16u * uint64_t(i), e.flags) && u32At(header, 12u + 16u * uint64_t(i), e.size);
            table.push_back(e);
        }
        if (!tableRead)
            table.clear();
        if (compressed)
        {
            // Each section one BTEC block, the blocks back to back, expanded to at most the table's size. No file the
            // PS2 loads exceeds its 32 MB.
            constexpr uint64_t kMaxExpanded = 32ull << 20;
            if (table.empty())
                return fail(error, "damaged compressed file");
            uint64_t total = 0u;
            for (const Entry &e : table)
                total += e.size;
            if (total > kMaxExpanded)
                return fail(error, "damaged compressed file");
            auto expanded = std::make_shared<std::vector<uint8_t>>();
            expanded->reserve(size_t(total));
            std::vector<std::pair<size_t, size_t>> spans; // each section's place in `expanded`
            uint64_t pos = 0u;
            for (const Entry &e : table)
            {
                std::vector<uint8_t> one;
                uint64_t used = 0u;
                if (pos > packed.size())
                    return fail(error, "damaged compressed file");
                if (!expandSection(packed.subspan(size_t(pos)), e.size, one, error, &used))
                    return false;
                spans.emplace_back(expanded->size(), one.size());
                expanded->insert(expanded->end(), one.begin(), one.end());
                pos += used;
            }
            for (size_t i = 0u; i < table.size(); ++i)
                c.sections.push_back({table[i].flags, Bytes(expanded->data() + spans[i].first, spans[i].second)});
            c.expanded = std::move(expanded);
            haveSection = true;
        }
        else if (haveSection && table.size() > 1u)
        {
            // Several sections back to back, each starting 4-byte aligned.
            uint64_t pos = 0u;
            for (const Entry &e : table)
            {
                if (pos > sect.size() || e.size > sect.size() - pos)
                    return fail(error, "a section runs past the end of the file");
                c.sections.push_back({e.flags, sect.subspan(size_t(pos), e.size)});
                pos += (uint64_t(e.size) + 3u) & ~uint64_t(3u);
            }
        }
        else if (haveSection)
            c.sections.push_back({table.empty() ? 0u : table[0].flags, sect}); // one section: the whole chunk
        if (haveRelc)
        {
            uint32_t relocations = 0u;
            if (!u32At(relc, 0u, relocations) || uint64_t(relocations) * 8u > relc.size() - 4u)
                return fail(error, "damaged relocation table");
            c.relocations.resize(relocations);
            for (uint32_t i = 0u; i < relocations; ++i)
            {
                Relocation &r = c.relocations[i];
                const uint64_t at = 4u + 8u * uint64_t(i);
                u16At(relc, at, r.from);
                u16At(relc, at + 2u, r.to);
                u32At(relc, at + 4u, r.offset);
            }
        }
        if (!haveSection)
            return fail(error, "no SECT chunk");
        c.section = c.sections.front().bytes;
        out = std::move(c);
        return true;
    }

    bool parseSymbols(const Container &c, std::vector<Symbol> &out, std::string &error)
    {
        const Bytes sy = c.symbols;
        uint32_t count = 0u;
        if (!c.hasSymbols || !u32At(sy, 0u, count) || uint64_t(count) * 12u > sy.size() - 4u)
            return fail(error, "damaged symbol table");
        const uint64_t names = 4u + 12u * uint64_t(count);
        std::vector<Symbol> symbols(count);
        for (uint32_t i = 0u; i < count; ++i)
        {
            const uint64_t s = 4u + 12u * uint64_t(i);
            uint16_t nameOffset = 0u;
            Symbol &symbol = symbols[i];
            u16At(sy, s, symbol.section);
            u16At(sy, s + 2u, nameOffset);
            u32At(sy, s + 8u, symbol.offset);
            if (!stringAt(sy, names + nameOffset, symbol.name))
                return fail(error, "damaged symbol name");
        }
        out = std::move(symbols);
        return true;
    }

    namespace
    {
        // The container's relocated pointers: the word at a section's offset and the section it points into.
        class Pointers
        {
        public:
            explicit Pointers(const Container &c) : m_c(c)
            {
                for (const Relocation &r : c.relocations)
                    m_to.emplace(std::make_pair(uint32_t(r.from), r.offset), r.to);
            }

            // False unless a relocation names the word and it points into a section.
            bool at(size_t section, uint64_t offset, size_t &to, uint32_t &target) const
            {
                bool present = false;
                return optional(section, offset, present, to, target) && present;
            }

            // A slot that may hold no pointer: 0 without a relocation is none (`present` false).
            bool optional(size_t section, uint64_t offset, bool &present, size_t &to, uint32_t &target) const
            {
                if (section >= m_c.sections.size() || offset > UINT32_MAX ||
                    !u32At(m_c.sections[section].bytes, offset, target))
                    return false;
                const auto found = m_to.find(std::make_pair(uint32_t(section), uint32_t(offset)));
                if (found == m_to.end())
                {
                    present = false;
                    return target == 0u;
                }
                if (found->second >= m_c.sections.size())
                    return false;
                to = found->second;
                present = true;
                return true;
            }

            Bytes bytes(size_t section) const { return m_c.sections[section].bytes; }

        private:
            const Container &m_c;
            std::map<std::pair<uint32_t, uint32_t>, uint16_t> m_to;
        };

        // The symbols of a TRB of typed records naming `type`, or none (a .TTL, Unite's FONTS.TRB).
        std::vector<Symbol> recordsOf(const Container &c, std::string_view type)
        {
            std::vector<Symbol> symbols, found;
            std::string ignored;
            if (c.hasSymbols && parseSymbols(c, symbols, ignored))
            {
                for (Symbol &s : symbols)
                {
                    if (s.name == type)
                        found.push_back(std::move(s));
                }
            }
            return found;
        }

        // ttl.py ttex(): one `ttex` record (toshi.h parseTextureLibrary).
        bool readTtex(const Container &c, const Pointers &p, const Symbol &s, Texture &t, std::string &error)
        {
            const size_t si = s.section;
            const uint64_t o = s.offset;
            size_t nameSection = 0u;
            uint32_t nameAt = 0u, format = 0u, width = 0u, height = 0u, kind = 0u, entries = 0u;
            if (si >= c.sections.size())
                return fail(error, "damaged texture record");
            const Bytes rec = c.sections[si].bytes;
            if (!p.at(si, o + 4u, nameSection, nameAt) || !stringAt(p.bytes(nameSection), nameAt, t.name) ||
                !u32At(rec, o + 8u, format) || !u32At(rec, o + 0xCu, width) || !u32At(rec, o + 0x10u, height) ||
                !u32At(rec, o + 0x1Cu, kind) || !u32At(rec, o + 0x20u, entries))
                return fail(error, "damaged texture record");
            t.ttex = true;
            t.ttexFormat = format;
            t.ttexPaletteKind = kind;
            t.width = width;
            t.height = height;
            t.keep = c.expanded;
            uint32_t entryBytes = 0u;
            if (format == 4u && kind == 0u)
            {
                t.format = 0x07u;
                entryBytes = 4u;
            }
            else if (format == 3u && kind == 0u)
            {
                t.format = 0x04u; // 8-bit indices, linear rows, + 256 RGBA32 colours in linear order
                entryBytes = 4u;
            }
            else if (format == 7u && kind <= 1u)
            {
                t.format = 0x0Eu;
                entryBytes = kind == 0u ? 16u : 12u; // a 2x2 block of RGBA32 or RGB24 colours
            }
            else
                return true; // listed, not decoded
            size_t paletteSection = 0u, pixelSection = 0u;
            uint32_t paletteAt = 0u, pixelsAt = 0u;
            if (!p.at(si, o + 0xF8u, paletteSection, paletteAt) || !p.at(si, o + 0xFCu, pixelSection, pixelsAt))
                return fail(error, t.name + ": damaged texture record");
            t.paletteCount = entries;
            t.paletteEntryBytes = entryBytes;
            t.palette = slice(p.bytes(paletteSection), paletteAt, uint64_t(entries) * entryBytes);
            t.data = slice(p.bytes(pixelSection), pixelsAt, UINT64_MAX); // to the section's end
            return true;
        }

        // ttl.py tfnt(): one `tfnt` record with its atlas from `textures` (toshi.h parseFonts).
        bool readTfnt(const Container &c, const Pointers &p, const Symbol &s, const std::vector<Texture> &textures, Font &f,
                      std::string &error)
        {
            const size_t si = s.section;
            const uint64_t o = s.offset;
            size_t nameSection = 0u, atlasSection = 0u, rangesSection = 0u, pagesSection = 0u, recordsSection = 0u;
            uint32_t nameAt = 0u, atlasAt = 0u, rangesAt = 0u, pagesAt = 0u, recordsAt = 0u;
            uint8_t hspace = 0u, vspace = 0u, base = 0u, atlases = 0u;
            std::string atlas;
            if (si >= c.sections.size())
                return fail(error, "damaged font record");
            const Bytes rec = c.sections[si].bytes;
            if (!p.at(si, o + 4u, nameSection, nameAt) || !stringAt(p.bytes(nameSection), nameAt, f.name) ||
                !p.at(si, o + 8u, atlasSection, atlasAt) || !stringAt(p.bytes(atlasSection), atlasAt, atlas) ||
                !u8At(rec, o + 0xCu, hspace) || !u8At(rec, o + 0xDu, vspace) || !u8At(rec, o + 0xEu, base) ||
                !u8At(rec, o + 0xFu, atlases) || !p.at(si, o + 0x10u, rangesSection, rangesAt) ||
                !p.at(si, o + 0x18u, pagesSection, pagesAt) || !p.at(si, o + 0x1Cu, recordsSection, recordsAt))
                return fail(error, "damaged font record");
            const std::string what = "font " + f.name;
            if (atlases > 1u) // the set-up reads 0 as 1
                return fail(error, what + ": a font of several atlases is not handled");
            f.texture = lower(std::string_view(atlas).substr(atlas.rfind('\\') + 1u)); // npos + 1 = 0: the whole name
            f.hspace = int8_t(hspace);
            f.vspace = int8_t(vspace);
            f.base = base;
            f.fromLineTop = true;

            // The paged index, flattened: per code from the first one covered to the last, a glyph number (-1 none).
            struct Page
            {
                uint32_t first, from, to; // the range's first code; the codes of this high byte it covers
                size_t section;
                uint32_t at;
            };
            std::vector<Page> pages;
            uint32_t lo = UINT32_MAX, hi = 0u;
            for (uint32_t high = 0u; high < 256u; ++high)
            {
                bool present = false;
                size_t section = 0u;
                uint32_t at = 0u;
                uint16_t first = 0u, last = 0u;
                if (!p.optional(pagesSection, uint64_t(pagesAt) + 4u * high, present, section, at))
                    return fail(error, what + ": damaged glyph index");
                if (!present)
                    continue;
                if (!u16At(p.bytes(rangesSection), uint64_t(rangesAt) + 4u * high, first) ||
                    !u16At(p.bytes(rangesSection), uint64_t(rangesAt) + 4u * high + 2u, last))
                    return fail(error, what + ": damaged glyph index");
                const uint32_t from = std::max<uint32_t>(first, high << 8), to = std::min<uint32_t>(last, (high << 8) | 0xFFu);
                if (from > to)
                    continue;
                pages.push_back({first, from, to, section, at});
                lo = std::min(lo, from);
                hi = std::max(hi, to);
            }
            f.index.clear();
            f.glyphs.clear();
            f.first = f.last = 0u;
            if (!pages.empty())
            {
                f.first = uint16_t(lo);
                f.last = uint16_t(hi);
                f.index.assign(size_t(hi - lo + 1u), -1);
            }
            int64_t most = -1;
            for (const Page &page : pages)
            {
                for (uint32_t code = page.from; code <= page.to; ++code)
                {
                    uint32_t v = 0u;
                    if (!u32At(p.bytes(page.section), uint64_t(page.at) + 4u * uint64_t(code - page.first), v))
                        return fail(error, what + ": damaged glyph index");
                    f.index[code - lo] = int32_t(v) < 0 ? -1 : int32_t(v);
                    most = std::max<int64_t>(most, int32_t(v));
                }
            }
            // The records the index names, 12 bytes each (+0xB the atlas: the only one).
            const Bytes records = p.bytes(recordsSection);
            if (most >= 0 && uint64_t(recordsAt) + 12u * uint64_t(most + 1) > records.size())
                return fail(error, what + ": damaged glyph records");
            f.glyphs.resize(size_t(most + 1));
            for (size_t k = 0u; k < f.glyphs.size(); ++k)
            {
                const uint8_t *r = records.data() + recordsAt + 12u * k;
                Glyph &g = f.glyphs[k];
                g.x = uint16_t(r[2] | (r[3] << 8));
                g.y = uint16_t(r[4] | (r[5] << 8));
                g.w = r[6];
                g.h = r[7];
                g.before = int8_t(r[8]);
                g.after = int8_t(r[9]);
                g.yoff = int8_t(r[10]);
            }
            for (const int32_t i : f.index)
            {
                if (i >= 0 && records[recordsAt + 12u * size_t(i) + 11u] != 0u)
                    return fail(error, what + ": a glyph on another atlas");
            }
            const Texture *texture = findTexture(textures, f.texture);
            if (!texture)
                return fail(error, what + ": no texture " + f.texture);
            return decodeTexture(*texture, f.atlas, error);
        }
    }

    // ttl.py ttl()
    bool parseTextureLibrary(Bytes file, std::vector<Texture> &out, std::string &error)
    {
        Container c;
        if (!parseContainer(file, c, error))
            return false;
        if (const std::vector<Symbol> records = recordsOf(c, "ttex"); !records.empty())
        {
            const Pointers pointers(c);
            std::vector<Texture> textures(records.size());
            for (size_t i = 0u; i < records.size(); ++i)
            {
                if (!readTtex(c, pointers, records[i], textures[i], error))
                    return false;
            }
            out = std::move(textures);
            return true;
        }
        const Bytes sec = c.section;
        std::vector<Texture> textures;
        if (sec.size() < 8u)
        {
            out.clear();
            return true;
        }
        uint32_t count = 0u, table = 0u;
        u32At(sec, 0u, count);
        u32At(sec, 4u, table);
        // The entry stride: 44 everywhere but BKG_BLUETONGUE.TTL (40, an older tool's file the game never loads). The
        // relocations list the table pointer, then each entry's three pointers (name +4, data +0x14, palette +0x1C).
        int64_t stride = 44;
        if (count > 1u && c.relocations.size() >= 5u)
            stride = int64_t(c.relocations[4].offset) - int64_t(c.relocations[1].offset);
        // An entry is 40 bytes: a smaller step is damage (and would let a huge count walk the same bytes for ever).
        if (count > 1u && stride < 40)
            return fail(error, "damaged texture table");
        for (uint32_t i = 0u; i < count; ++i)
        {
            const uint64_t entry = uint64_t(table) + uint64_t(stride) * i;
            uint32_t f[10];
            for (uint32_t k = 0u; k < 10u; ++k)
            {
                if (!u32At(sec, entry + 4u * k, f[k]))
                    return fail(error, "the texture table runs past the end of the file");
            }
            Texture t;
            t.format = f[0];
            t.width = f[2];
            t.height = f[3];
            if (!stringAt(sec, f[1], t.name))
                return fail(error, "damaged texture name");
            t.data = slice(sec, f[5], f[6]);
            t.palette = slice(sec, f[7], uint64_t(f[8]) * f[9]);
            t.paletteCount = f[8];
            t.paletteEntryBytes = f[9];
            t.keep = c.expanded;
            textures.push_back(std::move(t));
        }
        out = std::move(textures);
        return true;
    }

    // ttl.py decode() (csm1=False: the palettes are stored in linear order)
    bool decodeTexture(const Texture &t, Image &out, std::string &error)
    {
        // Far beyond the GS's 1024: only a damaged entry is bigger, and it must not make us allocate gigabytes.
        constexpr uint32_t kMaxSide = 4096u;
        if (t.width > kMaxSide || t.height > kMaxSide)
            return fail(error, t.name + ": damaged size");
        const size_t w = t.width, h = t.height, n = w * h;
        const Bytes d = t.data;
        const Bytes pal = t.palette;
        std::vector<uint8_t> px(n * 4u, uint8_t(0));
        const auto cut = [&](const char *what) { return fail(error, t.name + ": its " + what + " is cut short"); };
        switch (t.format & 0xFFu)
        {
        case 0x01u: // RGBA32 (R, G, B, A on the GS scale), linear rows: a later game's pictures with alpha
            if (d.size() < 4u * n)
                return cut("pixel data");
            for (size_t i = 0u; i < n; ++i)
            {
                px[4u * i + 0u] = d[4u * i + 0u];
                px[4u * i + 1u] = d[4u * i + 1u];
                px[4u * i + 2u] = d[4u * i + 2u];
                px[4u * i + 3u] = gsAlpha(d[4u * i + 3u]);
            }
            break;
        case 0x02u: // RGB24 (PSMCT24's order R, G, B), linear rows
            if (d.size() < 3u * n)
                return cut("pixel data");
            for (size_t i = 0u; i < n; ++i)
            {
                px[4u * i + 0u] = d[3u * i + 0u];
                px[4u * i + 1u] = d[3u * i + 1u];
                px[4u * i + 2u] = d[3u * i + 2u];
                px[4u * i + 3u] = 255u;
            }
            break;
        case 0x04u: // 8-bit indices, linear rows, + RGBA32 colours in linear order (not the GS's CSM1 order)
        {
            if (t.paletteCount > 256u)
                return fail(error, t.name + ": damaged palette");
            if (pal.size() < 4u * size_t(t.paletteCount))
                return cut("palette");
            if (d.size() < n)
                return cut("pixel data");
            std::array<std::array<uint8_t, 4>, 256> clut{}; // past paletteCount: transparent black, as ttl.py pads
            for (size_t k = 0u; k < t.paletteCount; ++k)
                clut[k] = {pal[4u * k], pal[4u * k + 1u], pal[4u * k + 2u], gsAlpha(pal[4u * k + 3u])};
            for (size_t i = 0u; i < n; ++i)
                std::memcpy(&px[4u * i], clut[d[i]].data(), 4u);
            break;
        }
        case 0x05u: // 8-bit indices, linear rows, + RGB24 colours (R, G, B) in linear order: no alpha, opaque
        {
            if (t.paletteCount > 256u)
                return fail(error, t.name + ": damaged palette");
            if (pal.size() < 3u * size_t(t.paletteCount))
                return cut("palette");
            if (d.size() < n)
                return cut("pixel data");
            std::array<std::array<uint8_t, 4>, 256> clut{}; // past paletteCount: transparent black, as ttl.py pads
            for (size_t k = 0u; k < t.paletteCount; ++k)
                clut[k] = {pal[3u * k], pal[3u * k + 1u], pal[3u * k + 2u], uint8_t(255u)};
            for (size_t i = 0u; i < n; ++i)
                std::memcpy(&px[4u * i], clut[d[i]].data(), 4u);
            break;
        }
        case 0x07u: // 4-bit indices (the low nibble is the left texel) + RGBA32 colours
        {
            if (pal.size() < 4u * uint64_t(t.paletteCount))
                return cut("palette");
            if (d.size() < (n + 1u) / 2u)
                return cut("pixel data");
            const size_t colours = std::min<size_t>(t.paletteCount, 16u);
            std::array<std::array<uint8_t, 4>, 16> clut{};
            for (size_t k = 0u; k < colours; ++k)
                clut[k] = {pal[4u * k], pal[4u * k + 1u], pal[4u * k + 2u], gsAlpha(pal[4u * k + 3u])};
            for (size_t i = 0u; i < n; ++i)
            {
                const uint8_t v = d[i >> 1];
                const size_t c = (i & 1u) ? size_t(v >> 4) : size_t(v & 15u);
                if (c >= colours)
                    return fail(error, t.name + ": an index past its palette");
                std::memcpy(&px[4u * i], clut[c].data(), 4u);
            }
            break;
        }
        case 0x0Eu: // vector quantised: one index byte per 2x2 block into a codebook of 2x2 blocks: RGBA32,
        case 0x0Fu: // RGB24
        case 0x10u: // or A1B5G5R5 texels, by the codebook's entry size (bytes per texel = entry / 4)
        {
            const uint32_t entryBytes = t.paletteEntryBytes, bpp = entryBytes / 4u;
            if (bpp < 2u)
                return fail(error, t.name + ": damaged codebook");
            const uint32_t entries = t.paletteCount;
            if (entries > 0u)
            {
                // The bytes ttl.py reads: up to the last entry's fourth texel.
                const uint64_t used = (bpp == 3u || bpp == 4u) ? bpp : 2u;
                if (pal.size() < uint64_t(entries - 1u) * entryBytes + 3u * bpp + used)
                    return cut("codebook");
            }
            // Only 256 entries can be indexed by a byte.
            const size_t usable = std::min<size_t>(entries, 256u);
            std::vector<std::array<uint8_t, 16>> book(usable);
            for (size_t k = 0u; k < usable; ++k)
            {
                for (size_t j = 0u; j < 4u; ++j)
                {
                    const uint8_t *p = pal.data() + k * entryBytes + j * bpp;
                    std::array<uint8_t, 4> c;
                    if (bpp == 4u)
                        c = {p[0], p[1], p[2], gsAlpha(p[3])};
                    else if (bpp == 3u)
                        c = {p[0], p[1], p[2], 255u};
                    else
                        c = rgba16(uint16_t(p[0] | (p[1] << 8)));
                    std::memcpy(&book[k][4u * j], c.data(), 4u);
                }
            }
            const size_t bw = w / 2u, bh = h / 2u;
            if (d.size() < bw * bh)
                return cut("pixel data");
            for (size_t by = 0u; by < bh; ++by)
            {
                for (size_t bx = 0u; bx < bw; ++bx)
                {
                    const size_t k = d[by * bw + bx];
                    if (k >= usable)
                        return fail(error, t.name + ": an index past its codebook");
                    for (size_t j = 0u; j < 4u; ++j) // a block's texels: top-left, top-right, bottom-left, bottom-right
                    {
                        const size_t x = 2u * bx + (j & 1u), y = 2u * by + (j >> 1);
                        std::memcpy(&px[4u * (y * w + x)], &book[k][4u * j], 4u);
                    }
                }
            }
            break;
        }
        default:
        {
            char format[48];
            if (t.ttex)
                std::snprintf(format, sizeof(format), "ttex format %u (palette kind %u)", t.ttexFormat, t.ttexPaletteKind);
            else
                std::snprintf(format, sizeof(format), "format %#x", t.format);
            return fail(error, t.name + ": " + format + " not handled");
        }
        }
        out.width = int(w);
        out.height = int(h);
        out.rgba = std::move(px);
        return true;
    }

    const Texture *findTexture(const std::vector<Texture> &library, std::string_view name)
    {
        const Texture *found = nullptr;
        for (const Texture &t : library)
        {
            if (t.name == name)
                found = &t;
        }
        return found;
    }

    // ttl.py picture()
    bool decodePicture(const std::vector<Texture> &library, std::string_view name, Image &out, std::string &error)
    {
        constexpr int kWidth = 640, kHeight = 448;
        Image picture;
        picture.width = kWidth;
        picture.height = kHeight;
        picture.rgba.assign(size_t(kWidth) * kHeight * 4u, uint8_t(0));
        const std::string base = lower(name);
        for (int i = 0; i < 6; ++i)
        {
            const std::string tileName = base + "_" + std::to_string(i + 1) + ".tga";
            const Texture *tile = nullptr;
            for (const Texture &t : library)
            {
                if (lower(t.name) == tileName)
                    tile = &t;
            }
            if (!tile)
                return fail(error, "no tile " + tileName);
            Image px;
            if (!decodeTexture(*tile, px, error))
                return false;
            const int x0 = 256 * (i % 3), y0 = 256 * (i / 3);
            // The bottom row's last 64 lines are unused (the 0..0.7 T range).
            const int rows = std::min(px.height, kHeight - y0);
            if (px.width > kWidth - x0)
                return fail(error, tile->name + ": a tile wider than the picture");
            if (px.width == 0)
                continue; // nothing to copy (ttl.py's blit copies empty rows)
            for (int r = 0; r < rows; ++r)
            {
                std::memcpy(&picture.rgba[(size_t(y0 + r) * kWidth + size_t(x0)) * 4u], &px.rgba[size_t(r) * px.width * 4u],
                            size_t(px.width) * 4u);
            }
        }
        out = std::move(picture);
        return true;
    }

    // ttl.py texsec(): records of 0x3C bytes, +0 name, +4 texture, +8 x0, +0xC y0, +0x10 x1, +0x14 y1 (the rest is
    // filled at load, FUN_003C80F0).
    bool parseTextureSections(Bytes file, TextureSections &out, std::string &error)
    {
        Container c;
        if (!parseContainer(file, c, error))
            return false;
        const Bytes sec = c.section;
        uint32_t records = 0u, count = 0u;
        if (!u32At(sec, 0u, records) || !u32At(sec, 4u, count))
            return fail(error, "damaged section table");
        TextureSections sections;
        for (uint32_t i = 0u; i < count; ++i)
        {
            const uint64_t r = uint64_t(records) + 0x3Cu * uint64_t(i);
            uint32_t f[6];
            for (uint32_t k = 0u; k < 6u; ++k)
            {
                if (!u32At(sec, r + 4u * k, f[k]))
                    return fail(error, "the section table runs past the end of the file");
            }
            std::string name;
            TextureSection s;
            if (!stringAt(sec, f[0], name) || !stringAt(sec, f[1], s.texture))
                return fail(error, "damaged section name");
            const int64_t x0 = int32_t(f[2]), y0 = int32_t(f[3]), x1 = int32_t(f[4]), y1 = int32_t(f[5]);
            s.x = x0;
            s.y = y0;
            s.w = x1 - x0;
            s.h = y1 - y0;
            sections[name] = std::move(s);
        }
        out = std::move(sections);
        return true;
    }

    // ttl.py fonts(): per font +0 name, +4 texture name, +8 s8 horizontal and +9 s8 vertical spacing, +0xA u8 base,
    // +0xC/+0xE u16 last/first code, +0x10 glyph count, +0x14 an s32 per code, +0x18 12-byte records (u16 code, u16 x,
    // u16 y, u8 w, u8 h, s8 before, s8 after, s8 y offset, pad).
    bool parseFonts(Bytes file, std::map<std::string, Font, std::less<>> &out, std::string &error)
    {
        Container c;
        if (!parseContainer(file, c, error))
            return false;
        if (!c.hasSymbols)
            return fail(error, "no symbol table");
        // A later game's: `tfnt` records, their atlases `ttex` records of the same file.
        if (const std::vector<Symbol> records = recordsOf(c, "tfnt"); !records.empty())
        {
            const Pointers pointers(c);
            std::vector<Texture> textures;
            for (const Symbol &s : recordsOf(c, "ttex"))
            {
                textures.emplace_back();
                if (!readTtex(c, pointers, s, textures.back(), error))
                    return false;
            }
            std::map<std::string, Font, std::less<>> fonts;
            for (const Symbol &s : records)
            {
                Font f;
                if (!readTfnt(c, pointers, s, textures, f, error))
                    return false;
                fonts[f.name] = std::move(f);
            }
            out = std::move(fonts);
            return true;
        }
        const Bytes sec = c.section, sy = c.symbols;
        uint32_t symbolCount = 0u;
        if (!u32At(sy, 0u, symbolCount))
            return fail(error, "damaged symbol table");
        // Symbols: 12 bytes each ({u16, u16 name offset, u16, u16, u32 section offset}), then their names.
        const uint64_t names = 4u + 12u * uint64_t(symbolCount);
        std::map<std::string, Font, std::less<>> fonts;
        for (uint32_t i = 0u; i < symbolCount; ++i)
        {
            const uint64_t s = 4u + 12u * uint64_t(i);
            uint16_t nameOffset = 0u;
            uint32_t offset = 0u;
            if (!u16At(sy, s + 2u, nameOffset) || !u32At(sy, s + 8u, offset))
                return fail(error, "damaged symbol table");
            Font f;
            if (!stringAt(sy, names + nameOffset, f.name))
                return fail(error, "damaged symbol name");
            uint32_t nameAt = 0u, textureAt = 0u, count = 0u, indexAt = 0u, recordsAt = 0u;
            uint8_t hspace = 0u, vspace = 0u, base = 0u;
            if (!u32At(sec, offset, nameAt) || !u32At(sec, uint64_t(offset) + 4u, textureAt) ||
                !u8At(sec, uint64_t(offset) + 8u, hspace) || !u8At(sec, uint64_t(offset) + 9u, vspace) ||
                !u8At(sec, uint64_t(offset) + 0xAu, base) || !u16At(sec, uint64_t(offset) + 0xCu, f.last) ||
                !u16At(sec, uint64_t(offset) + 0xEu, f.first) || !u32At(sec, uint64_t(offset) + 0x10u, count) ||
                !u32At(sec, uint64_t(offset) + 0x14u, indexAt) || !u32At(sec, uint64_t(offset) + 0x18u, recordsAt))
                return fail(error, "damaged font " + f.name);
            if (!stringAt(sec, textureAt, f.texture))
                return fail(error, "damaged font " + f.name);
            f.hspace = int8_t(hspace);
            f.vspace = int8_t(vspace);
            f.base = base;
            const int64_t codes = int64_t(f.last) - int64_t(f.first) + 1;
            if (codes < 0 || uint64_t(indexAt) + 4u * uint64_t(codes) > sec.size())
                return fail(error, "damaged font " + f.name);
            f.index.resize(size_t(codes));
            for (size_t k = 0u; k < f.index.size(); ++k)
            {
                uint32_t v = 0u;
                u32At(sec, uint64_t(indexAt) + 4u * k, v);
                f.index[k] = int32_t(v);
            }
            // A record is read as 11 bytes (its 12th is padding).
            if (count > 0u && uint64_t(recordsAt) + 12u * (uint64_t(count) - 1u) + 11u > sec.size())
                return fail(error, "damaged font " + f.name);
            f.glyphs.resize(count);
            for (size_t k = 0u; k < f.glyphs.size(); ++k)
            {
                const uint8_t *p = sec.data() + recordsAt + 12u * k;
                Glyph &g = f.glyphs[k];
                g.x = uint16_t(p[2] | (p[3] << 8));
                g.y = uint16_t(p[4] | (p[5] << 8));
                g.w = p[6];
                g.h = p[7];
                g.before = int8_t(p[8]);
                g.after = int8_t(p[9]);
                g.yoff = int8_t(p[10]);
            }
            fonts[f.name] = std::move(f);
        }
        out = std::move(fonts);
        return true;
    }

    // ttl.py hud_hint_block(): the only symbol, Main; its +0x30 (the 13th pointer) is the hint box's block (read by
    // FUN_0030AC58 for the layout and FUN_0030B6F8 for the colours).
    bool parseHintBlock(Bytes file, std::array<float, 23> &out, std::string &error)
    {
        Container c;
        if (!parseContainer(file, c, error))
            return false;
        uint32_t main = 0u, block = 0u;
        if (!c.hasSymbols || !u32At(c.symbols, 4u + 8u, main) || !u32At(c.section, uint64_t(main) + 0x30u, block))
            return fail(error, "damaged Main block");
        std::array<float, 23> values{};
        for (size_t i = 0u; i < values.size(); ++i)
        {
            uint32_t bits = 0u;
            if (!u32At(c.section, uint64_t(block) + 4u * i, bits))
                return fail(error, "damaged hint box block");
            values[i] = std::bit_cast<float>(bits);
        }
        out = values;
        return true;
    }

    bool crop(const Image &source, int64_t x, int64_t y, int64_t w, int64_t h, Image &out)
    {
        if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > source.width || y + h > source.height ||
            source.rgba.size() != size_t(source.width) * size_t(source.height) * 4u)
            return false;
        Image image;
        image.width = int(w);
        image.height = int(h);
        image.rgba.resize(size_t(w) * size_t(h) * 4u);
        for (int64_t r = 0; r < h; ++r)
        {
            std::memcpy(&image.rgba[size_t(r) * size_t(w) * 4u], &source.rgba[(size_t(y + r) * source.width + size_t(x)) * 4u],
                        size_t(w) * 4u);
        }
        out = std::move(image);
        return true;
    }
}
