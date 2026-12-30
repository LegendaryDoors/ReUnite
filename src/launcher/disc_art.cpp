// ReUnite, GPL-3.0. See disc_art.h.
#include "launcher/disc_art.h"

#include "iso9660.h"
#include "launcher/toshi.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <memory>
#include <utility>

namespace reunite::launcher
{
    namespace
    {
        // Files of /DATA.ISO.
        constexpr std::string_view kSectionsFile = "DATA/GUI/TEXSEC.TRB";
        constexpr std::string_view kFontsFile = "DATA/GUI/FONTS.TRB";
        constexpr std::string_view kHudDataFile = "DATA/HUDDATA.TRB";
        constexpr std::string_view kFontLibrary = "DATA/MATLIBS/GUI_FONTS.TTL";

        // The biggest file read is about 1 MB (the splash): a size far past that is damage, not something to allocate.
        constexpr uint32_t kMaxFileBytes = 16u << 20;

        struct Library
        {
            std::vector<uint8_t> file; // the textures' data views point into it
            std::vector<toshi::Texture> textures;
        };

        class Reader
        {
        public:
            explicit Reader(std::string &error) : m_error(error) {}

            bool fail(std::string message)
            {
                m_error = std::move(message);
                return false;
            }

            bool damaged(std::string_view path, std::string_view detail)
            {
                return fail("the disc image looks damaged (" + std::string(path) + ": " + std::string(detail) + ")");
            }

            // The game's disc: its SYSTEM.CNF boots `bootElfName` (the check findDiscImage makes, src/game_disc.cpp; the
            // executable's SHA-256 is checked when the game starts).
            bool open(const std::filesystem::path &iso, std::string_view bootElfName, std::string_view game)
            {
                std::string reason;
                Iso9660 disc;
                if (!disc.open(iso, reason))
                    return fail(reason);
                const std::string notOurs = "this is not " + std::string(game);
                const Iso9660::Entry *cnfEntry = disc.find("SYSTEM.CNF");
                std::vector<uint8_t> cnf;
                if (!cnfEntry)
                    return fail(notOurs + ": it has no SYSTEM.CNF");
                if (!disc.read(*cnfEntry, cnf, 64u << 10))
                    return fail("the disc image looks damaged (SYSTEM.CNF is cut short or unreadable)");
                if (std::string(cnf.begin(), cnf.end()).find(bootElfName) == std::string::npos || !disc.find(bootElfName))
                    return fail(notOurs);
                if (!m_data.openNested(disc, "DATA.ISO", reason))
                    return fail("the disc image looks damaged (" + reason + ")");
                return true;
            }

            bool read(std::string_view path, std::vector<uint8_t> &out)
            {
                const Iso9660::Entry *entry = m_data.find(path);
                if (!entry || entry->directory)
                    return fail("the disc image has no " + std::string(path) + " (a damaged or modified copy?)");
                if (!m_data.read(*entry, out, kMaxFileBytes))
                    return damaged(path, "cut short or unreadable");
                return true;
            }

            bool library(std::string_view path, Library &out)
            {
                std::string reason;
                if (!read(path, out.file))
                    return false;
                if (!toshi::parseTextureLibrary(out.file, out.textures, reason))
                    return damaged(path, reason);
                return true;
            }

            bool decode(std::string_view path, const toshi::Texture &texture, Image &out)
            {
                std::string reason;
                return toshi::decodeTexture(texture, out, reason) || damaged(path, reason);
            }

            // A full-screen picture's library: /DATA/MATLIBS/<NAME>.TTL, or a later game's <NAME>.TRB of `ttex` records.
            std::string pictureLibrary(std::string_view picture)
            {
                const std::string stem = "DATA/MATLIBS/" + upper(picture);
                const Iso9660::Entry *trb = m_data.find(stem + ".TRB");
                return (!m_data.find(stem + ".TTL") && trb && !trb->directory) ? stem + ".TRB" : stem + ".TTL";
            }

        private:
            static std::string upper(std::string_view s)
            {
                std::string out(s);
                std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return char(std::toupper(c)); });
                return out;
            }

            std::string &m_error;
            Iso9660 m_data; // /DATA.ISO
        };

        std::string lowered(std::string_view s)
        {
            std::string out(s);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            return out;
        }

        // An image path's last part, lowercased: "TGA\\Menu\\Logo_1.tga" -> "logo_1.tga".
        std::string lastPart(std::string_view path)
        {
            const size_t cut = path.find_last_of("\\/");
            return lowered(cut == std::string_view::npos ? path : path.substr(cut + 1u));
        }

        // Every image path a scene's elements name: ImagePath and TextureFileName (a figure's fill's too).
        void imagePaths(const xui::Properties &props, std::vector<std::string> &out)
        {
            for (const xui::Property &p : props)
            {
                if ((p.name == "ImagePath" || p.name == "TextureFileName") && p.value.type == xui::Type::String &&
                    !p.value.s.empty())
                    out.push_back(p.value.s);
                else if (p.value.type == xui::Type::Object && p.value.object)
                    imagePaths(*p.value.object, out);
            }
        }

        void imagePaths(const xui::Element &e, std::vector<std::string> &out)
        {
            imagePaths(e.props, out);
            for (const xui::Element &c : e.children)
                imagePaths(c, out);
        }
    }

    const Image *SceneArt::texture(std::string_view imagePath) const
    {
        const auto it = textures.find(lastPart(imagePath));
        return it == textures.end() ? nullptr : &it->second;
    }

    std::shared_ptr<const SceneArt> DiscArt::scene(std::string_view file) const
    {
        const auto it = m_scenes.find(file);
        return it == m_scenes.end() ? nullptr : it->second;
    }

    const Glyph *Font::glyph(uint32_t code) const
    {
        if (code < first || code > last || code - first >= index.size())
            return nullptr;
        const int32_t i = index[code - first];
        return i >= 0 && size_t(i) < glyphs.size() ? &glyphs[size_t(i)] : nullptr;
    }

    int Font::advance(uint32_t code) const
    {
        const Glyph *g = glyph(code);
        return g ? g->before + g->w + g->after + hspace : 0;
    }

    bool loadDiscPicture(const std::filesystem::path &iso, std::string_view bootElfName, std::string_view game,
                         std::string_view picture, Image &out, std::string &error)
    {
        Reader reader(error);
        if (!reader.open(iso, bootElfName, game))
            return false;
        const std::string path = reader.pictureLibrary(picture);
        Library library;
        std::string reason;
        if (!reader.library(path, library))
            return false;
        Image decoded;
        if (!toshi::decodePicture(library.textures, picture, decoded, reason))
            return reader.damaged(path, reason);
        out = std::move(decoded);
        return true;
    }

    bool DiscArt::load(const std::filesystem::path &iso, std::string_view bootElfName, std::string_view game, const ArtList &list,
                       std::string &error)
    {
        Reader reader(error);
        if (!reader.open(iso, bootElfName, game))
            return false;
        DiscArt art; // committed only when everything loaded
        std::string reason;

        // Each library read once (the textures' data views point into its file), each atlas decoded once.
        std::map<std::string, std::unique_ptr<Library>, std::less<>> libraries;
        const auto libraryOf = [&](std::string_view path) -> const Library *
        {
            if (const auto found = libraries.find(path); found != libraries.end())
                return found->second.get();
            auto library = std::make_unique<Library>();
            if (!reader.library(path, *library))
                return nullptr;
            return libraries.emplace(std::string(path), std::move(library)).first->second.get();
        };
        std::map<std::pair<std::string, std::string>, Image> atlases;
        const auto decodedOf = [&](std::string_view path, const toshi::Texture &texture) -> const Image *
        {
            const auto key = std::make_pair(std::string(path), texture.name);
            if (const auto found = atlases.find(key); found != atlases.end())
                return &found->second;
            Image decoded;
            if (!reader.decode(path, texture, decoded))
                return nullptr;
            return &atlases.emplace(key, std::move(decoded)).first->second;
        };

        // TEXSEC sections, cut out of their atlases: the first of the list's libraries that has the atlas.
        std::vector<uint8_t> file;
        if (!list.sections.empty())
        {
            toshi::TextureSections sections;
            if (!reader.read(kSectionsFile, file))
                return false;
            if (!toshi::parseTextureSections(file, sections, reason))
                return reader.damaged(kSectionsFile, reason);
            for (std::string_view path : list.sectionLibraries)
            {
                if (!libraryOf(path))
                    return false;
            }
            for (std::string_view name : list.sections)
            {
                const auto section = sections.find(name);
                if (section == sections.end())
                    return reader.damaged(kSectionsFile, "no section " + std::string(name));
                std::string_view from;
                const toshi::Texture *texture = nullptr;
                for (size_t i = 0u; i < list.sectionLibraries.size() && !texture; ++i)
                {
                    from = list.sectionLibraries[i];
                    texture = toshi::findTexture(libraryOf(from)->textures, section->second.texture);
                }
                if (!texture)
                    return reader.damaged(kSectionsFile, "no texture " + section->second.texture + " for " + std::string(name));
                const Image *atlas = decodedOf(from, *texture);
                if (!atlas)
                    return false;
                const toshi::TextureSection &s = section->second;
                Image cut;
                if (!toshi::crop(*atlas, s.x, s.y, s.w, s.h, cut))
                    return reader.damaged(kSectionsFile, "section " + std::string(name) + " lies outside its texture");
                art.m_sections.emplace(std::string(name), std::move(cut));
            }
        }

        // Whole textures.
        for (const TextureRef &ref : list.textures)
        {
            const Library *library = libraryOf(ref.library);
            if (!library)
                return false;
            const toshi::Texture *texture = toshi::findTexture(library->textures, std::string(ref.name));
            if (!texture)
                return reader.damaged(ref.library, "no texture " + std::string(ref.name));
            const Image *decoded = decodedOf(ref.library, *texture);
            if (!decoded)
                return false;
            art.m_textures.emplace(std::string(ref.name), *decoded);
        }

        // Fonts: FONTS.TRB's glyph tables (what the game draws from) with their atlases: GUI_FONTS.TTL's, or a later
        // game's in FONTS.TRB itself (parseFonts decodes those).
        std::map<std::string, Font, std::less<>> fonts;
        if (!list.fonts.empty())
        {
            if (!reader.read(kFontsFile, file))
                return false;
            if (!toshi::parseFonts(file, fonts, reason))
                return reader.damaged(kFontsFile, reason);
        }
        for (std::string_view name : list.fonts)
        {
            const auto found = fonts.find(name);
            if (found == fonts.end())
                return reader.damaged(kFontsFile, "no font " + std::string(name));
            Font font = std::move(found->second);
            for (const int32_t i : font.index)
            {
                if (i >= 0 && size_t(i) >= font.glyphs.size())
                    return reader.damaged(kFontsFile, "font " + font.name + " indexes a glyph it lacks");
            }
            std::string_view atlasFile = kFontsFile;
            if (font.atlas.rgba.empty())
            {
                atlasFile = kFontLibrary;
                const Library *fontLibrary = libraryOf(kFontLibrary);
                if (!fontLibrary)
                    return false;
                const toshi::Texture *texture = toshi::findTexture(fontLibrary->textures, font.texture);
                if (!texture)
                    return reader.damaged(kFontLibrary, "no texture " + font.texture);
                if (!reader.decode(kFontLibrary, *texture, font.atlas))
                    return false;
            }
            // Every glyph's w x h lies inside the atlas on the disc (only the extra texel the draw adds may not), so
            // the UI can cut cells without checking each one.
            for (const Glyph &g : font.glyphs)
            {
                if (font.atlas.width <= 0 || font.atlas.height <= 0 || g.x + g.w > font.atlas.width ||
                    g.y + g.h > font.atlas.height)
                    return reader.damaged(atlasFile, "font " + font.name + "'s glyphs lie outside its atlas");
            }
            art.m_fonts.emplace(std::string(name), std::move(font));
        }

        // Full-screen pictures.
        for (std::string_view name : list.pictures)
        {
            const std::string path = reader.pictureLibrary(name);
            Library library;
            Image picture;
            if (!reader.library(path, library))
                return false;
            if (!toshi::decodePicture(library.textures, name, picture, reason))
                return reader.damaged(path, reason);
            art.m_pictures.emplace(std::string(name), std::move(picture));
        }

        // The hint box's layout and colours.
        if (list.hintBlock)
        {
            if (!reader.read(kHudDataFile, file))
                return false;
            if (!toshi::parseHintBlock(file, art.m_hint, reason))
                return reader.damaged(kHudDataFile, reason);
        }

        // Scenes, each with the textures its images name (from the same file).
        for (std::string_view path : list.scenes)
        {
            auto made = std::make_shared<SceneArt>();
            SceneArt &scene = *made;
            if (!reader.read(path, file))
                return false;
            if (!xui::parseSceneFile(file, scene.scene, reason))
                return reader.damaged(path, reason);
            std::vector<std::string> names;
            imagePaths(scene.scene.root, names);
            if (!names.empty())
            {
                const Library *library = libraryOf(path);
                if (!library)
                    return false;
                for (const std::string &name : names)
                {
                    const std::string key = lastPart(name);
                    if (scene.textures.count(key))
                        continue;
                    const toshi::Texture *texture = nullptr;
                    const std::string whole = lowered(name);
                    for (const toshi::Texture &t : library->textures) // the last of that name, as findTexture
                    {
                        const std::string n = lowered(t.name);
                        if (n == whole || n == key)
                            texture = &t;
                    }
                    if (!texture)
                        return reader.damaged(path, "no texture " + name);
                    const Image *decoded = decodedOf(path, *texture);
                    if (!decoded)
                        return false;
                    scene.textures.emplace(key, *decoded);
                }
            }
            art.m_scenes.emplace(std::string(path), std::move(made));
        }

        art.m_loaded = true;
        *this = std::move(art);
        return true;
    }

    const Image *DiscArt::section(std::string_view name) const
    {
        const auto it = m_sections.find(name);
        return it == m_sections.end() ? nullptr : &it->second;
    }

    const Image *DiscArt::texture(std::string_view name) const
    {
        const auto it = m_textures.find(name);
        return it == m_textures.end() ? nullptr : &it->second;
    }

    const Font *DiscArt::font(std::string_view name) const
    {
        const auto it = m_fonts.find(name);
        return it == m_fonts.end() ? nullptr : &it->second;
    }

    const Image *DiscArt::picture(std::string_view name) const
    {
        const auto it = m_pictures.find(name);
        return it == m_pictures.end() ? nullptr : &it->second;
    }
}
