// ReUnite, GPL-3.0. The launcher's art, read from the player's own disc image when the
// launcher starts: nothing of the game's art is shipped. A look (launcher_look.h) names what it draws in an ArtList, all
// of it in /DATA.ISO inside the image (Blue Tongue "Toshi" files, compressed or not, decoded by launcher/toshi.h, a
// port of tools/launcher/ttl.py):
//   sections  named rectangles of /DATA/GUI/TEXSEC.TRB cut out of their atlases, looked for in the list's libraries
//   textures  whole textures of a library (a .TTL, or a later game's .TRB of `ttex` records), by name
//   fonts     the glyph tables of /DATA/GUI/FONTS.TRB with their atlases from /DATA/MATLIBS/GUI_FONTS.TTL (a later
//             game's: in FONTS.TRB itself)
//   pictures  640x448 full-screen pictures, /DATA/MATLIBS/<NAME>.TTL (a later game's: <NAME>.TRB)
//   the hint box's layout and colours, /DATA/HUDDATA.TRB (optional)
//   scenes    a later game's menus: the XUI scene of a .TRB (launcher/xui.h) with every texture its images name, from
//             the same file
// ReUnite's own look (the front door's, Nicktoons Unite!'s pages) reads launcher/reunite_art.h's list.
// No raylib here: plain RGBA8 buffers the UI turns into textures.
#pragma once

#include "launcher/xui.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace reunite::launcher
{
    // A whole texture of a library: "DATA/GUI/GUI.TTL", "VortexStreak.tga".
    struct TextureRef
    {
        std::string_view library;
        std::string_view name;
    };

    // What DiscArt::load reads from a game's disc: everything listed must be there.
    struct ArtList
    {
        std::span<const std::string_view> sectionLibraries; // the libraries a section's atlas is looked for in, in order
        std::span<const std::string_view> sections;         // TEXSEC.TRB's names
        std::span<const TextureRef> textures;
        std::span<const std::string_view> fonts;            // FONTS.TRB's names ("Rekord_16")
        std::span<const std::string_view> pictures;         // "bkg_Splash_NTU_NTSC_ENG": /DATA/MATLIBS/<NAME>.TTL or .TRB
        bool hintBlock = false;                             // /DATA/HUDDATA.TRB's hint box layout
        std::span<const std::string_view> scenes;           // "DATA/GUI/SKIN.TRB": a .TRB's `txui` scene
    };

    // RGBA8, rows top to bottom, straight alpha 0..255 (the GS's 0x80 = 255).
    struct Image
    {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> rgba;
    };

    // A scene and the textures its images name (an XuiImage's ImagePath, a figure fill's or an XuiNineGrid's
    // TextureFileName: "TGA\\Menu\\horror_4_BG_01.tga"), each a `ttex` record of the scene's file named as the path or
    // its last part (compared ignoring case).
    struct SceneArt
    {
        xui::Scene scene;
        std::map<std::string, Image, std::less<>> textures; // by the path's last part, lowercased

        // The texture an image path names, or nullptr.
        const Image *texture(std::string_view imagePath) const;
    };

    // A glyph record: its cell at (x, y) in the atlas. The game draws (w + 1) x (h + 1) texels from there, the pen moved
    // by `before` first, the cell's top at Font::cellTop. load() checks that every w x h lies inside the atlas; the
    // extra column or row may not (one CCThatsAllFolks_28 glyph has x + w = 512, its atlas's width): clamp it.
    struct Glyph
    {
        uint16_t x = 0u, y = 0u;
        uint8_t w = 0u, h = 0u;
        int8_t before = 0, after = 0, yoff = 0;
    };

    struct Font
    {
        std::string name;    // its symbol in FONTS.TRB ("Rekord_16")
        std::string texture; // its atlas in GUI_FONTS.TTL ("Fonts\\Rekord-Black_16.tga")
        int hspace = 0;      // added to every advance
        int vspace = 0;      // line spacing beyond `base`
        int base = 0;
        uint16_t first = 0u, last = 0u; // the codes `index` covers
        std::vector<int32_t> index;     // per code from `first`: a glyph number, negative for none
        std::vector<Glyph> glyphs;
        Image atlas;
        // A later game's fonts (`tfnt` records): the game draws a cell's top at the line's top + yoff, not from `base`.
        bool fromLineTop = false;

        const Glyph *glyph(uint32_t code) const; // nullptr when the font has no such code
        int advance(uint32_t code) const;        // before + w + after + hspace (FUN_003C7000), 0 without a glyph
        // The cell's top below the line's top: base - h + yoff, or yoff for a font placed from the line's top.
        int cellTop(const Glyph &g) const { return fromLineTop ? g.yoff : base - g.h + g.yoff; }
    };

    // A full-screen picture of a Blue Tongue game's disc (its /DATA.ISO's /DATA/MATLIBS/<NAME>.TTL or .TRB, 640x448,
    // compressed or not), after checking the disc is that game's: its SYSTEM.CNF boots `bootElfName` ("SLUS_212.84"). False with a
    // short reason a player can read, naming `game` ("Nicktoons Unite! (USA, SLUS-21284)"), otherwise.
    bool loadDiscPicture(const std::filesystem::path &iso, std::string_view bootElfName, std::string_view game,
                         std::string_view picture, Image &out, std::string &error);

    class DiscArt
    {
    public:
        // Reads and decodes everything `list` names from the disc image (a few files, decoding only the textures
        // drawn), after checking the disc is the game's: its SYSTEM.CNF boots `bootElfName`. False with a short reason a
        // player can read, naming `game` ("Nicktoons Unite! (USA, SLUS-21284)"), when it isn't that disc or a file is
        // missing or damaged; the art loaded before (if any) is then kept.
        bool load(const std::filesystem::path &iso, std::string_view bootElfName, std::string_view game, const ArtList &list,
                  std::string &error);
        bool loaded() const { return m_loaded; }

        // Names as in the list (case-sensitive); nullptr for anything else or before a load.
        const Image *section(std::string_view name) const;
        const Image *texture(std::string_view name) const;
        const Font *font(std::string_view name) const;
        const Image *picture(std::string_view name) const; // 640x448
        // HUDDATA.TRB Main+0x30 (FUN_0030AC58, FUN_0030B6F8; tools/launcher/launcher_art.py draws with it): [0..1] the
        // bars' (x, y) offset from the corner points, [2..5] the panel's (x, y) overhang at the top, then at the bottom,
        // [6..9] the margins around the text (top, bottom, left, right), [10] the wrap factor, [11] the bottom edge's
        // half-width factor (a trapezoid), [12..14] the panel's blue (RGB 0..1), [15..17] black, [18..20] a purple,
        // [21..22] 5 and 9 (unknown). All zero when the list did not ask for it.
        const std::array<float, 23> &hintBlock() const { return m_hint; }
        // A listed scene by its file ("DATA/GUI/SKIN.TRB"), or null. Shared: a look may keep it past the DiscArt (a
        // scene's timelines point into its own tree, so it is never copied).
        std::shared_ptr<const SceneArt> scene(std::string_view file) const;

    private:
        std::map<std::string, std::shared_ptr<const SceneArt>, std::less<>> m_scenes;
        std::map<std::string, Image, std::less<>> m_sections;
        std::map<std::string, Image, std::less<>> m_textures;
        std::map<std::string, Font, std::less<>> m_fonts;
        std::map<std::string, Image, std::less<>> m_pictures;
        std::array<float, 23> m_hint{};
        bool m_loaded = false;
    };
}
