// ReUnite, GPL-3.0. The Blue Tongue "Toshi" files the launcher reads from the disc: a
// C++ port of tools/launcher/ttl.py (same layouts, same pixels; tools/launcher/disc_art_check.py compares the two).
// DiscArt (disc_art.h) is built on it; tools/launcher/disc_art_check.cpp uses it directly. Every read is bounds-checked:
// a damaged file gives false and a short reason, never a read outside the file.
#pragma once

#include "launcher/disc_art.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace reunite::launcher::toshi
{
    using Bytes = std::span<const uint8_t>;

    // A section of the file: its HDRX flags (0x800000 on a texture's pixel section) and bytes.
    struct Section
    {
        uint32_t flags = 0u;
        Bytes bytes;
    };

    // A RELC entry: the word at `offset` of section `from` is a pointer into section `to` (an offset there).
    struct Relocation
    {
        uint16_t from = 0u, to = 0u;
        uint32_t offset = 0u;
    };

    // The TSFL/TRBF container (ttl.py tsfl()): chunks (each starting 4-byte aligned) HDRX/HEAD (the section table: +4
    // the count, then 16 bytes a section, +0 its flags, +4 its size), SECT (the sections back to back, each 4-byte
    // aligned; pointers inside are offsets in a section, RELC says which) or SECC (each section compressed as one BTEC
    // block, the blocks back to back: a later game's files, expanded here to the sizes the table gives), RELC
    // (relocations), SYMB (symbols). A file of one section (every .TTL) takes the whole SECT chunk as it. The views
    // point into the file, or into `expanded` for compressed sections.
    struct Container
    {
        Bytes section;                  // the first section
        std::vector<Section> sections;  // every section, in the table's order
        Bytes symbols;                  // empty without a SYMB chunk
        bool hasSymbols = false;
        std::vector<Relocation> relocations;
        std::shared_ptr<const std::vector<uint8_t>> expanded; // the SECC sections, expanded; null otherwise
    };
    bool parseContainer(Bytes file, Container &out, std::string &error);

    // A SYMB entry: {u16 section, u16 name offset, u16, u16, u32 offset in the section}, the names after the entries.
    struct Symbol
    {
        std::string name;
        uint16_t section = 0u;
        uint32_t offset = 0u;
    };
    bool parseSymbols(const Container &container, std::vector<Symbol> &out, std::string &error);

    // One compressed section (ttl.py btec()): a header ("BTEC", version, compressed size, expanded size, at most
    // `capacity`), 16 bytes for version 0x10002, 20 for 0x10003, whose last word is a key: its low byte XORs every
    // literal byte (the loader treats 0x10002 as 0x10003 with key 0). Then tokens: a first byte with bit 7 set = a run of
    // literal bytes, clear = a copy of earlier output; bit 6 set = a 14-bit length (with the next byte), clear = 6 bits;
    // length + 1. A copy then gives its distance back in one byte (bit 7 clear, 7 bits) or two (15 bits), + 1, copied
    // byte by byte (it may overlap what it writes). False for anything that does not decode exactly to the header's
    // size. `blockBytes`, when given, receives the block's length (header and compressed bytes).
    bool expandSection(Bytes block, uint64_t capacity, std::vector<uint8_t> &out, std::string &error,
                       uint64_t *blockBytes = nullptr);

    // A texture library entry (.TTL, ttl.py ttl()) or a `ttex` record (ttl.py ttex()). `data` and `palette` view the
    // library's file, cut at its section's end as ttl.py's slices are: the file must outlive them (a compressed
    // section's expansion is kept by `keep`).
    struct Texture
    {
        std::string name; // "HUD\\UI_Icons01.tga"
        uint32_t format = 0u; // the .TTL format (a `ttex` record's: the .TTL format of the same layout, 0 for none)
        uint32_t width = 0u;
        uint32_t height = 0u;
        Bytes data;
        Bytes palette;
        uint32_t paletteCount = 0u;
        uint32_t paletteEntryBytes = 0u;
        std::shared_ptr<const std::vector<uint8_t>> keep;
        bool ttex = false;             // read from a `ttex` record: its own format and palette kind follow
        uint32_t ttexFormat = 0u;      // 3 = 8-bit indices, 4 = 4-bit, 7 = vector quantised (others are not mapped)
        uint32_t ttexPaletteKind = 0u; // 0 = RGBA32 colours, 1 = RGB24
    };
    // Every texture of a .TTL library (its section +0 the count, +4 the table of 44-byte entries) or, for a later game's
    // TRB of typed records (symbols named by the record type), of every `ttex` record (ttl.py ttex(): the record's
    // section +4 its name, +8 format, +0xC/+0x10 size, +0x1C palette kind, +0x20 palette entries, +0xF8 the palette,
    // +0xFC the pixels, both in the pixel section the relocations name). Format 4 with RGBA32 colours is .TTL's 0x07, 3
    // with RGBA32 colours is 0x04, 7 is 0x0E (a codebook of RGBA32 or RGB24 blocks); other `ttex` formats are listed with
    // format 0, not decoded.
    bool parseTextureLibrary(Bytes file, std::vector<Texture> &out, std::string &error);
    // RGBA8 (ttl.py decode()): 0x101 RGBA32; 0x102 RGB24; 0x104 8-bit indices + RGBA32 palette in linear order; 0x107
    // 4-bit (low nibble first) + RGBA32 palette; 0x10E/0x10F/0x110 vector-quantised (an index per 2x2 block into a
    // codebook of RGBA32 / RGB24 / A1B5G5R5 blocks). GS alpha 0..0x80 -> 0..255.
    bool decodeTexture(const Texture &texture, Image &out, std::string &error);
    // The last texture of that name (ttl.py's dicts keep the last), or nullptr.
    const Texture *findTexture(const std::vector<Texture> &library, std::string_view name);

    // A full-screen picture (ttl.py picture()): tiles <name>_1.tga.._6.tga (names compared ignoring case), 256, 256 and
    // 128 wide in two rows of 256, cut to 640x448.
    bool decodePicture(const std::vector<Texture> &library, std::string_view name, Image &out, std::string &error);

    // /DATA/GUI/TEXSEC.TRB (ttl.py texsec()): every named rectangle, in texels.
    struct TextureSection
    {
        std::string texture;
        int64_t x = 0, y = 0, w = 0, h = 0;
    };
    using TextureSections = std::map<std::string, TextureSection, std::less<>>;
    bool parseTextureSections(Bytes file, TextureSections &out, std::string &error);

    // /DATA/GUI/FONTS.TRB (ttl.py fonts()): every font's glyph table. A symbol per font (its name), the atlases in
    // GUI_FONTS.TTL: left empty. Or, a later game's, a `tfnt` record per font (ttl.py tfnt()) with its atlas as a `ttex`
    // record of the same file: decoded too. The record's +4.. is the glyph header (as that game's font set-up
    // 0x251710 and glyph lookup 0x252AE0 read it): +0 name, +4 the atlas names (+0xB of them, one handled), +8 s8 horizontal and
    // +9 s8 vertical spacing, +0xA u8 base (the line height), +0xC 256 code ranges (u16 first, u16 last per high
    // byte), +0x14 256 pages (per high byte: an s32 glyph number per code from the range's first, -1 none), +0x18 the
    // 12-byte records (+0xB the atlas); the atlas found by its name lowercased after the last backslash (the texture
    // lookup 0x2503D8). Its glyphs are placed from the line's top (Font::fromLineTop).
    bool parseFonts(Bytes file, std::map<std::string, Font, std::less<>> &out, std::string &error);

    // /DATA/HUDDATA.TRB (ttl.py hud_hint_block()): symbol Main, the block its +0x30 points at.
    bool parseHintBlock(Bytes file, std::array<float, 23> &out, std::string &error);

    // The rectangle of `source`; false unless it lies inside it and is not empty.
    bool crop(const Image &source, int64_t x, int64_t y, int64_t w, int64_t h, Image &out);
}
