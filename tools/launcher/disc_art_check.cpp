// ReUnite, GPL-3.0. Checks the launcher's disc art decoder (src/launcher/disc_art,
// src/launcher/toshi, src/iso9660) against tools/launcher/ttl.py: tools/launcher/disc_art_check.py compares what this
// writes with the Python decoder's output. Decoded art is the game's: write it outside the repository (a temporary folder) or in build\.
//
//   disc_art_check <image> <out dir>          everything DiscArt loads (raw RGBA: u32 width, u32 height, the pixels),
//                                             every TEXSEC record, every font table, the hint block, and a SHA-256 of
//                                             every texture of every .TTL on the disc (and of every .TRB of `ttex`
//                                             records, a later game's) and of every BKG_ picture; every XUI scene
//                                             (a .TRB's `txui` record) as text lines (scenes.txt)
//   disc_art_check --load <image>...          load each: "ok" and the time, or "fail" and the reason
//   disc_art_check --fuzz <image> <iterations> [seed]
//                                             loads a copy of <image> (a small test disc: the copy goes to the temporary folder) with
//                                             a few bytes of its file lists or the launcher's files changed, again and
//                                             again: every damaged copy must load or fail with a reason, never crash
//   disc_art_check --fuzz-file <image> <file in DATA.ISO> <iterations> [seed]
//                                             the same for one file read in memory (any disc): its textures (each
//                                             decoded), fonts and picture parsed from damaged copies, never a crash
#include "iso9660.h"
#include "disc.h"
#include "launcher/disc_art.h"
#include "launcher/reunite_art.h"
#include "launcher/toshi.h"
#include "launcher/xui.h"
#include "sha256.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <string>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <crtdbg.h>
#endif

using namespace reunite;
using namespace reunite::launcher;

namespace
{
    void seek(std::FILE *file, uint64_t offset)
    {
#if defined(_WIN32)
        _fseeki64(file, int64_t(offset), SEEK_SET);
#else
        fseeko(file, off_t(offset), SEEK_SET);
#endif
    }

    // DiscArt::load with ReUnite's own look's list (launcher/reunite_art.h) from Nicktoons Unite!'s disc.
    bool loadArt(DiscArt &art, const std::filesystem::path &image, std::string &error)
    {
        return art.load(image, kBootElfName, std::string("Nicktoons Unite! (USA, ") + kSerial + ")", kReUniteArt, error);
    }

    // The files DiscArt reads in /DATA.ISO for that list (src/launcher/disc_art.cpp).
    constexpr const char *kLauncherFiles[] = {"DATA/GUI/TEXSEC.TRB", "DATA/GUI/FONTS.TRB", "DATA/HUDDATA.TRB",
                                              "DATA/MATLIBS/GUI_HUD.TTL", "DATA/MATLIBS/GUI_PLASMA.TTL",
                                              "DATA/MATLIBS/GUI_FONTS.TTL", "DATA/MATLIBS/BKG_SPLASH_NTU_NTSC_ENG.TTL"};

    double msSince(std::chrono::steady_clock::time_point start)
    {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }

    bool writeRaw(const std::filesystem::path &path, const Image &image)
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        const uint32_t header[2] = {uint32_t(image.width), uint32_t(image.height)};
        out.write(reinterpret_cast<const char *>(header), sizeof(header));
        out.write(reinterpret_cast<const char *>(image.rgba.data()), std::streamsize(image.rgba.size()));
        return bool(out);
    }

    std::string hashOf(const Image &image)
    {
        return Sha256::hex(image.rgba.data(), image.rgba.size());
    }

    // Field by field, in the order disc_art_check.py writes ttl.py's; with `atlas`, the atlas parseFonts decoded (a font
    // file that holds it). DiscArt's atlases are compared as images instead.
    void writeFont(std::FILE *out, const Font &f, bool atlas)
    {
        if (atlas && !f.atlas.rgba.empty())
            std::fprintf(out, "atlas\t%s\t%d\t%d\t%s\t%d\n", f.name.c_str(), f.atlas.width, f.atlas.height,
                         hashOf(f.atlas).c_str(), f.fromLineTop ? 1 : 0);
        std::fprintf(out, "font\t%s\t%s\t%d\t%d\t%d\t%u\t%u\t%zu\t%zu\n", f.name.c_str(), f.texture.c_str(), f.hspace,
                     f.vspace, f.base, unsigned(f.first), unsigned(f.last), f.index.size(), f.glyphs.size());
        std::fprintf(out, "index");
        for (const int32_t i : f.index)
            std::fprintf(out, "\t%d", i);
        std::fprintf(out, "\n");
        for (const Glyph &g : f.glyphs)
        {
            std::fprintf(out, "glyph\t%u\t%u\t%u\t%u\t%d\t%d\t%d\n", unsigned(g.x), unsigned(g.y), unsigned(g.w),
                         unsigned(g.h), int(g.before), int(g.after), int(g.yoff));
        }
    }

    // ---- A scene as text lines (disc_art_check.py scene_lines() writes xui.py's the same way) ----

    std::string hexOf(float f)
    {
        uint32_t bits;
        std::memcpy(&bits, &f, 4u);
        char text[16];
        std::snprintf(text, sizeof(text), "%08x", bits);
        return text;
    }

    // Backslash, tab, CR, LF and the other control characters escaped; the rest as is (UTF-8).
    std::string escaped(std::string_view s)
    {
        std::string out;
        for (const char ch : s)
        {
            const unsigned char c = static_cast<unsigned char>(ch);
            if (c == '\\')
                out += "\\\\";
            else if (c == '\t')
                out += "\\t";
            else if (c == '\n')
                out += "\\n";
            else if (c == '\r')
                out += "\\r";
            else if (c < 0x20u || c == 0x7Fu)
            {
                char text[8];
                std::snprintf(text, sizeof(text), "\\x%02x", c);
                out += text;
            }
            else
                out += ch;
        }
        return out;
    }

    constexpr const char *kTypeNames[] = {"bool", "int", "unsigned", "string", "float", "vector", "quat", "colour",
                                          "custom", "object"};

    std::string valueText(const xui::Value &v);

    std::string propertiesText(const xui::Properties &props)
    {
        std::string out = "{";
        for (size_t i = 0u; i < props.size(); ++i)
            out += (i ? ";" : "") + props[i].name + "=" + valueText(props[i].value);
        return out + "}";
    }

    std::string valueText(const xui::Value &v)
    {
        if (v.indexed)
        {
            std::string out = "[";
            for (size_t i = 0u; i < v.items.size(); ++i)
                out += (i ? "|" : "") + valueText(v.items[i]);
            return out + "]";
        }
        switch (v.type)
        {
        case xui::Type::Bool:
            return v.b ? "b1" : "b0";
        case xui::Type::Int:
            return "n" + std::to_string(v.i);
        case xui::Type::Unsigned:
            return "n" + std::to_string(v.u);
        case xui::Type::String:
            return "s" + escaped(v.s);
        case xui::Type::Float:
            return "f" + hexOf(v.f);
        case xui::Type::Vector:
            return "v" + hexOf(v.v[0]) + "," + hexOf(v.v[1]) + "," + hexOf(v.v[2]);
        case xui::Type::Quat:
            return "v" + hexOf(v.v[0]) + "," + hexOf(v.v[1]) + "," + hexOf(v.v[2]) + "," + hexOf(v.v[3]);
        case xui::Type::Colour:
            return "c" + std::to_string(v.colour[0]) + "," + std::to_string(v.colour[1]) + "," + std::to_string(v.colour[2]) +
                   "," + std::to_string(v.colour[3]);
        case xui::Type::Custom:
            return "x" + std::to_string(v.u);
        case xui::Type::Object:
            return "o" + (v.object ? propertiesText(*v.object) : std::string("{}"));
        }
        return "?";
    }

    void elementText(const xui::Element &e, int depth, std::string &out)
    {
        out += "e\t" + std::to_string(depth) + "\t" + escaped(e.cls) + "\n";
        for (const xui::Property &p : e.props)
            out += "p\t" + p.name + "\t" + valueText(p.value) + "\n";
        for (const xui::NamedFrame &f : e.frames)
            out += "f\t" + escaped(f.name) + "\t" + std::to_string(f.frame) + "\t" + std::to_string(f.command) + "\t" +
                   escaped(f.target) + "\n";
        for (const xui::Element &c : e.children)
            elementText(c, depth + 1, out);
        for (const xui::Timeline &t : e.timelines) // after the children, as they are read
        {
            out += "t\t" + escaped(t.target ? t.target->id() : std::string_view()) + "\t" +
                   escaped(t.target ? std::string_view(t.target->cls) : std::string_view()) + "\n";
            for (const xui::TimelineProperty &p : t.properties)
                out += "tp\t" + p.path + "\t" + kTypeNames[size_t(p.type)] + "\t" +
                       (p.indexed ? std::to_string(p.slot) : std::string("-")) + "\n";
            for (const xui::Keyframe &k : t.keys)
            {
                out += "k\t" + std::to_string(k.frame) + "\t" + std::to_string(k.interpolation) + "\t" +
                       std::to_string(k.easeIn) + "\t" + std::to_string(k.easeOut) + "\t" + std::to_string(k.easeScale);
                for (const xui::Value &v : k.values)
                    out += "\t" + valueText(v);
                out += "\n";
            }
        }
    }

    // Everything the reader gives of a scene: its header, strings, vectors, quaternions, paths, then the tree.
    std::string sceneText(const xui::Scene &s)
    {
        std::string out = "h\t" + std::to_string(s.version) + "\t" + std::to_string(s.flags) + "\t" + std::to_string(s.tool) +
                          "\t" + std::to_string(s.strings.size()) + "\t" + std::to_string(s.vectors.size()) + "\t" +
                          std::to_string(s.quats.size()) + "\t" + std::to_string(s.paths.size()) + "\n";
        for (const std::string &str : s.strings)
            out += "str\t" + escaped(str) + "\n";
        for (const auto &v : s.vectors)
            out += "vec\t" + hexOf(v[0]) + "\t" + hexOf(v[1]) + "\t" + hexOf(v[2]) + "\n";
        for (const auto &q : s.quats)
            out += "quat\t" + hexOf(q[0]) + "\t" + hexOf(q[1]) + "\t" + hexOf(q[2]) + "\t" + hexOf(q[3]) + "\n";
        for (const auto &[offset, path] : s.paths)
        {
            out += "path\t" + std::to_string(offset) + "\t" + hexOf(path.width) + "\t" + hexOf(path.height) + "\t" +
                   std::to_string(path.points.size());
            for (const xui::PathPoint &p : path.points)
                out += "\t" + hexOf(p.x) + "," + hexOf(p.y) + "," + hexOf(p.inX) + "," + hexOf(p.inY) + "," + hexOf(p.outX) +
                       "," + hexOf(p.outY);
            out += "\n";
        }
        elementText(s.root, 0, out);
        return out;
    }

    bool openData(const std::filesystem::path &image, Iso9660 &disc, Iso9660 &data)
    {
        std::string error;
        if (!disc.open(image, error) || !data.openNested(disc, "DATA.ISO", error))
        {
            std::fprintf(stderr, "cannot open the disc's DATA.ISO: %s\n", error.c_str());
            return false;
        }
        return true;
    }

    int dumpDiscArt(const DiscArt &art, const std::filesystem::path &image, const std::filesystem::path &outDir,
                    std::chrono::steady_clock::time_point start, size_t &written);
    int formatLayer(Iso9660 &data, const std::filesystem::path &outDir, size_t written);

    int dump(const std::filesystem::path &image, const std::filesystem::path &outDir)
    {
        std::error_code ec;
        std::filesystem::create_directories(outDir / "art", ec);

        // DiscArt::load: the first run (what a player waits for, file cache warm or not), then the best of 20.
        DiscArt art;
        std::string error;
        auto start = std::chrono::steady_clock::now();
        size_t written = 0u;
        // Another game's disc (DiscArt reads Nicktoons Unite!'s): only the format layer below is compared.
        if (!loadArt(art, image, error))
            std::printf("DiscArt::load: %s; the format layer only\n", error.c_str());
        else if (int failed = dumpDiscArt(art, image, outDir, start, written); failed != 0)
            return failed;
        if (Iso9660 disc, data; openData(image, disc, data))
            return formatLayer(data, outDir, written);
        return 1;
    }

    int dumpDiscArt(const DiscArt &art, const std::filesystem::path &image, const std::filesystem::path &outDir,
                    std::chrono::steady_clock::time_point start, size_t &written)
    {
        std::string error;
        const double first = msSince(start);
        std::vector<double> times;
        for (int i = 0; i < 20; ++i)
        {
            DiscArt again;
            start = std::chrono::steady_clock::now();
            if (!loadArt(again, image, error))
            {
                std::fprintf(stderr, "load %d failed: %s\n", i, error.c_str());
                return 1;
            }
            times.push_back(msSince(start));
        }
        std::sort(times.begin(), times.end());
        std::printf("DiscArt::load: first %.1f ms, then min %.1f / median %.1f / max %.1f ms over %zu runs\n", first,
                    times.front(), times[times.size() / 2], times.back(), times.size());

        // What DiscArt exposes.
        for (std::string_view name : kReUniteSections)
        {
            const Image *s = art.section(name);
            if (!s || !writeRaw(outDir / "art" / ("section_" + std::string(name) + ".rgba"), *s))
                return std::fprintf(stderr, "section %.*s missing\n", int(name.size()), name.data()), 1;
            ++written;
        }
        std::FILE *fonts = std::fopen((outDir / "fonts_discart.txt").string().c_str(), "wb");
        for (std::string_view name : kReUniteFonts)
        {
            const Font *f = art.font(name);
            if (!f || !writeRaw(outDir / "art" / ("font_" + std::string(name) + ".rgba"), f->atlas))
                return std::fprintf(stderr, "font %.*s missing\n", int(name.size()), name.data()), 1;
            writeFont(fonts, *f, false);
            ++written;
        }
        std::fclose(fonts);
        for (std::string_view name : kReUnitePictures)
        {
            const Image *p = art.picture(name);
            if (!p || !writeRaw(outDir / "art" / ("picture_" + std::string(name) + ".rgba"), *p))
                return std::fprintf(stderr, "picture %.*s missing\n", int(name.size()), name.data()), 1;
            ++written;
        }
        std::FILE *hint = std::fopen((outDir / "hint.txt").string().c_str(), "wb");
        for (const float v : art.hintBlock())
        {
            uint32_t bits;
            std::memcpy(&bits, &v, 4);
            std::fprintf(hint, "%08x\n", bits);
        }
        std::fclose(hint);
        return 0;
    }

    bool endsWith(const std::string &s, std::string_view end)
    {
        return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
    }

    // A .TRB the format layer lists: a container of `ttex` records (disc_art_check.py's rule).
    bool hasTextureRecords(const std::vector<uint8_t> &file)
    {
        toshi::Container c;
        std::vector<toshi::Symbol> symbols;
        std::string error;
        if (!toshi::parseContainer(file, c, error) || !c.hasSymbols || !toshi::parseSymbols(c, symbols, error))
            return false;
        return std::any_of(symbols.begin(), symbols.end(), [](const toshi::Symbol &s) { return s.name == "ttex"; });
    }

    // The format layer on the whole disc: TEXSEC, every font table, every texture library and picture.
    int formatLayer(Iso9660 &data, const std::filesystem::path &outDir, size_t written)
    {
        std::string error;
        std::vector<uint8_t> file;
        // A later game has no TEXSEC.TRB: an empty list.
        toshi::TextureSections sections;
        std::FILE *texsec = std::fopen((outDir / "texsec.txt").string().c_str(), "wb");
        if (data.find("DATA/GUI/TEXSEC.TRB"))
        {
            if (!data.readFile("DATA/GUI/TEXSEC.TRB", file, 64u << 20))
                return std::fprintf(stderr, "TEXSEC.TRB: unreadable\n"), 1;
            if (!toshi::parseTextureSections(file, sections, error))
                return std::fprintf(stderr, "TEXSEC.TRB: %s\n", error.c_str()), 1;
        }
        for (const auto &[name, s] : sections)
            std::fprintf(texsec, "%s\t%s\t%lld\t%lld\t%lld\t%lld\n", name.c_str(), s.texture.c_str(), (long long)s.x,
                         (long long)s.y, (long long)s.w, (long long)s.h);
        std::fclose(texsec);

        if (!data.readFile("DATA/GUI/FONTS.TRB", file, 64u << 20))
            return std::fprintf(stderr, "no FONTS.TRB\n"), 1;
        std::map<std::string, Font, std::less<>> allFonts;
        if (!toshi::parseFonts(file, allFonts, error))
            return std::fprintf(stderr, "FONTS.TRB: %s\n", error.c_str()), 1;
        std::FILE *fonts = std::fopen((outDir / "fonts_all.txt").string().c_str(), "wb");
        for (const auto &[name, f] : allFonts)
            writeFont(fonts, f, true);
        std::fclose(fonts);

        // Every texture library and every picture library.
        std::vector<std::string> libraries;
        for (const auto &[path, entry] : data.entries())
        {
            if (!entry.directory && (endsWith(path, ".TTL") || endsWith(path, ".TRB")))
                libraries.push_back(path);
        }
        std::sort(libraries.begin(), libraries.end());
        std::FILE *list = std::fopen((outDir / "textures.txt").string().c_str(), "wb");
        std::FILE *sceneList = std::fopen((outDir / "scenes.txt").string().c_str(), "wb");
        size_t textures = 0u, decoded = 0u, failedFiles = 0u, pictures = 0u, recordFiles = 0u, listed = 0u;
        size_t scenes = 0u, scenesRead = 0u;
        const auto start = std::chrono::steady_clock::now();
        for (const std::string &path : libraries)
        {
            std::vector<toshi::Texture> library;
            if (!data.readFile(path, file, 256u << 20))
                return std::fprintf(stderr, "%s: unreadable\n", path.c_str()), 1;
            // A .TRB's XUI scene (a later game's menus), as text.
            if (endsWith(path, ".TRB") && xui::hasScene(file))
            {
                xui::Scene scene;
                ++scenes;
                if (xui::parseSceneFile(file, scene, error))
                {
                    const std::string text = "scene\t" + path + "\n" + sceneText(scene);
                    std::fwrite(text.data(), 1u, text.size(), sceneList);
                    ++scenesRead;
                }
                else
                    std::fprintf(sceneList, "scene\t%s\tERROR\n", path.c_str());
            }
            if (endsWith(path, ".TRB"))
            {
                if (!hasTextureRecords(file))
                    continue;
                ++recordFiles;
            }
            ++listed;
            if (!toshi::parseTextureLibrary(file, library, error))
            {
                std::fprintf(list, "%s\tERROR\n", path.c_str());
                ++failedFiles;
                continue;
            }
            for (size_t i = 0u; i < library.size(); ++i)
            {
                const toshi::Texture &t = library[i];
                Image px;
                const bool ok = toshi::decodeTexture(t, px, error);
                std::fprintf(list, "%s\t%zu\t%s\t0x%x\t%u\t%u\t%s\n", path.c_str(), i, t.name.c_str(), t.format, t.width,
                             t.height, ok ? hashOf(px).c_str() : "ERROR");
                ++textures;
                decoded += ok ? 1u : 0u;
            }
            // A full-screen picture: the base name of its first tile.
            if (path.rfind("DATA/MATLIBS/BKG_", 0) == 0)
            {
                std::string base;
                for (const toshi::Texture &t : library)
                {
                    std::string lowered = t.name;
                    std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                    if (base.empty() && lowered.size() > 6u && lowered.compare(lowered.size() - 6u, 6u, "_1.tga") == 0)
                        base = t.name.substr(0, t.name.size() - 6u);
                }
                Image picture;
                const bool ok = !base.empty() && toshi::decodePicture(library, base, picture, error);
                std::fprintf(list, "picture\t%s\t%s\t%s\n", path.c_str(), base.c_str(), ok ? hashOf(picture).c_str() : "ERROR");
                ++pictures;
            }
        }
        std::fclose(list);
        std::fclose(sceneList);
        std::printf("%zu art images written; %zu libraries (%zu of them .TRB of records, %zu not parsed), %zu textures "
                    "(%zu decoded), %zu pictures, %zu scenes (%zu read), %.0f ms\n", written, listed, recordFiles,
                    failedFiles, textures, decoded, pictures, scenes, scenesRead, msSince(start));
        return 0;
    }

    int loadEach(int argc, char **argv)
    {
        for (int i = 2; i < argc; ++i)
        {
            DiscArt art;
            std::string error;
            const auto start = std::chrono::steady_clock::now();
            const bool ok = loadArt(art, argv[i], error);
            if (ok)
                std::printf("%s\tok\t%.1f ms\n", argv[i], msSince(start));
            else
                std::printf("%s\tfail\t%s\n", argv[i], error.c_str());
        }
        return 0;
    }

    // A digest of everything a DiscArt holds (the fuzz run's last check: the restored copy loads as before).
    std::string digest(const DiscArt &art)
    {
        Sha256 sha;
        for (std::string_view name : kReUniteSections)
        {
            if (const Image *s = art.section(name))
                sha.update(s->rgba.data(), s->rgba.size());
        }
        for (std::string_view name : kReUniteFonts)
        {
            if (const Font *f = art.font(name))
            {
                sha.update(f->atlas.rgba.data(), f->atlas.rgba.size());
                sha.update(f->index.data(), f->index.size() * sizeof(int32_t));
                for (const Glyph &g : f->glyphs) // field by field: the struct has padding
                {
                    const int32_t fields[7] = {g.x, g.y, g.w, g.h, g.before, g.after, g.yoff};
                    sha.update(fields, sizeof(fields));
                }
            }
        }
        for (std::string_view name : kReUnitePictures)
        {
            if (const Image *p = art.picture(name))
                sha.update(p->rgba.data(), p->rgba.size());
        }
        sha.update(art.hintBlock().data(), sizeof(float) * art.hintBlock().size());
        return sha.finishHex();
    }

    // Every image a successful load hands out must be whole (the UI uploads width x height x 4 bytes).
    bool consistent(const DiscArt &art)
    {
        const auto whole = [](const Image *i) { return i && i->width > 0 && i->height > 0 && i->rgba.size() == size_t(i->width) * i->height * 4u; };
        for (std::string_view name : kReUniteSections)
            if (!whole(art.section(name)))
                return false;
        for (std::string_view name : kReUniteFonts)
        {
            const Font *f = art.font(name);
            if (!f || !whole(&f->atlas))
                return false;
            for (uint32_t code = 0u; code < 0x10000u; ++code)
                (void)f->advance(code); // every lookup in range
        }
        for (std::string_view name : kReUnitePictures)
        {
            const Image *p = art.picture(name);
            if (!whole(p) || p->width != 640 || p->height != 448)
                return false;
        }
        return true;
    }

    int fuzz(const std::filesystem::path &image, uint64_t iterations, uint32_t seed)
    {
        DiscArt reference;
        std::string error;
        if (!loadArt(reference, image, error))
            return std::fprintf(stderr, "the test disc must load first: %s\n", error.c_str()), 1;
        Iso9660 disc, data;
        if (!openData(image, disc, data))
            return 1;
        struct Region
        {
            uint64_t offset, size;
            std::string name;
        };
        // The volume descriptors and directories of both volumes (they follow sector 16 on a real disc and on the
        // test disc), and the files DiscArt reads.
        std::vector<Region> regions;
        const uint64_t dataStart = disc.fileOffset(*disc.find("DATA.ISO"));
        regions.push_back({16u * Iso9660::kSectorSize, 16u * Iso9660::kSectorSize, "disc file list"});
        regions.push_back({dataStart + 16u * Iso9660::kSectorSize, 16u * Iso9660::kSectorSize, "DATA.ISO file list"});
        for (const char *path : kLauncherFiles)
        {
            const Iso9660::Entry *entry = data.find(path);
            if (!entry)
                return std::fprintf(stderr, "the test disc has no %s\n", path), 1;
            regions.push_back({data.fileOffset(*entry), entry->size, path});
        }
        const std::filesystem::path copy = std::filesystem::temp_directory_path() / "reunite_disc_art_fuzz.iso";
        std::error_code ec;
        std::filesystem::copy_file(image, copy, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec)
            return std::fprintf(stderr, "cannot copy the test disc to %s\n", copy.string().c_str()), 1;
        const uint64_t imageSize = std::filesystem::file_size(copy);
#if defined(_WIN32)
        std::FILE *file = _wfopen(copy.c_str(), L"r+b");
#else
        std::FILE *file = std::fopen(copy.c_str(), "r+b");
#endif
        if (!file)
            return std::fprintf(stderr, "cannot open %s\n", copy.string().c_str()), 1;

        std::mt19937 rng(seed);
        const auto random64 = [&rng]() { return (uint64_t(rng()) << 32) | rng(); };
        std::map<std::string, size_t> failures;
        size_t loaded = 0u, inconsistent = 0u;
        double slowest = 0.0;
        for (uint64_t it = 0u; it < iterations; ++it)
        {
            const Region &region = regions[rng() % regions.size()];
            struct Saved
            {
                uint64_t offset;
                uint8_t bytes[4];
                size_t size;
            };
            std::vector<Saved> saved;
            const uint32_t changes = 1u + rng() % 8u;
            for (uint32_t c = 0u; c < changes; ++c)
            {
                // Mostly the first bytes (headers, chunk and entry tables), else anywhere.
                const uint64_t span = std::min<uint64_t>(region.size, (rng() % 10u < 6u) ? 512u : region.size);
                if (span == 0u)
                    continue;
                const uint64_t offset = region.offset + random64() % span;
                const uint32_t kind = rng() % 6u;
                Saved s{offset, {}, kind == 5u ? 4u : 1u};
                if (offset + s.size > imageSize)
                    continue;
                seek(file, offset);
                if (std::fread(s.bytes, 1u, s.size, file) != s.size)
                    continue;
                uint8_t value[4];
                std::memcpy(value, s.bytes, 4u);
                switch (kind)
                {
                case 0: value[0] = uint8_t(rng()); break;
                case 1: value[0] = 0u; break;
                case 2: value[0] = 0xFFu; break;
                case 3: value[0] = uint8_t(value[0] + 1u); break;
                case 4: value[0] = uint8_t(value[0] - 1u); break;
                default:
                {
                    // A 32-bit field set to a size or an offset that cannot be.
                    static const uint32_t kWords[] = {0u, 0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u, 0x10000u, 0x1000u, 40u, 44u};
                    const uint32_t w = (rng() % 3u == 0u) ? rng() : kWords[rng() % std::size(kWords)];
                    std::memcpy(value, &w, 4u);
                    break;
                }
                }
                seek(file, offset);
                std::fwrite(value, 1u, s.size, file);
                saved.push_back(s);
            }
            std::fflush(file);

            DiscArt art;
            const auto start = std::chrono::steady_clock::now();
            if (loadArt(art, copy, error))
            {
                ++loaded;
                if (!consistent(art))
                    ++inconsistent;
            }
            else
            {
                ++failures[error];
            }
            slowest = std::max(slowest, msSince(start));

            for (auto s = saved.rbegin(); s != saved.rend(); ++s)
            {
                seek(file, s->offset);
                std::fwrite(s->bytes, 1u, s->size, file);
            }
            std::fflush(file);
        }
        std::fclose(file);

        DiscArt restored;
        const bool same = loadArt(restored, copy, error) && digest(restored) == digest(reference);
        std::filesystem::remove(copy, ec);
        std::printf("fuzz: %llu loads of damaged copies (seed %u): %zu loaded (%zu with an incomplete image), %zu failed "
                    "with a reason; slowest %.1f ms; the restored copy %s\n",
                    (unsigned long long)iterations, seed, loaded, inconsistent, iterations - loaded, slowest,
                    same ? "loads as the original" : "DIFFERS");
        std::vector<std::pair<size_t, std::string>> byCount;
        for (const auto &[message, count] : failures)
            byCount.emplace_back(count, message);
        std::sort(byCount.rbegin(), byCount.rend());
        for (size_t i = 0u; i < byCount.size() && i < 25u; ++i)
            std::printf("  %6zu  %s\n", byCount[i].first, byCount[i].second.c_str());
        if (byCount.size() > 25u)
            std::printf("  ... %zu other reasons\n", byCount.size() - 25u);
        return (same && inconsistent == 0u) ? 0 : 1;
    }
}

namespace
{
    // What the launcher can read from one file, as one string: each texture's name and decoded SHA-256 (or the
    // reason), each font's table and atlas, the picture of a BKG_ library, the XUI scene. `reasons` counts the failures.
    std::string readAll(const std::vector<uint8_t> &file, const std::string &path, std::map<std::string, size_t> &reasons)
    {
        std::string out, error;
        std::vector<toshi::Texture> library;
        if (toshi::parseTextureLibrary(file, library, error))
        {
            for (const toshi::Texture &t : library)
            {
                Image px;
                out += t.name + (toshi::decodeTexture(t, px, error) ? hashOf(px) : "ERROR " + error) + "\n";
            }
            std::string base;
            for (const toshi::Texture &t : library)
            {
                std::string lowered = t.name;
                std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                if (base.empty() && endsWith(lowered, "_1.tga"))
                    base = t.name.substr(0, t.name.size() - 6u);
            }
            Image picture;
            if (path.rfind("DATA/MATLIBS/BKG_", 0) == 0 && !base.empty())
                out += toshi::decodePicture(library, base, picture, error) ? hashOf(picture) : "ERROR " + error;
        }
        else
        {
            ++reasons["textures: " + error];
        }
        std::map<std::string, Font, std::less<>> fonts;
        if (toshi::parseFonts(file, fonts, error))
        {
            for (const auto &[name, f] : fonts)
            {
                out += name + " " + std::to_string(f.index.size()) + " " + std::to_string(f.glyphs.size()) + " " +
                       (f.atlas.rgba.empty() ? "" : hashOf(f.atlas)) + "\n";
                for (const Glyph &g : f.glyphs)
                    out += std::to_string(g.x) + "," + std::to_string(g.y) + "," + std::to_string(g.w) + "," + std::to_string(g.h) + " ";
                for (uint32_t code = 0u; code < 0x10000u; ++code)
                    (void)f.advance(code); // every lookup in range
            }
        }
        else
        {
            ++reasons["fonts: " + error];
        }
        // A later game's menu file: its XUI scene, the whole tree as text.
        xui::Scene scene;
        if (xui::parseSceneFile(file, scene, error))
            out += sceneText(scene);
        else
            ++reasons["scene: " + error];
        return out;
    }

    // The same file with its sections stored uncompressed (SECT, each 4-byte aligned, the table's sizes those of the
    // expanded sections): damage then reaches the records instead of stopping in the decompression. Empty when the
    // file has no SECC chunk.
    std::vector<uint8_t> uncompressed(const std::vector<uint8_t> &file)
    {
        toshi::Container c;
        std::string error;
        if (!toshi::parseContainer(file, c, error) || !c.expanded)
            return {};
        std::vector<uint8_t> out = {'T', 'S', 'F', 'L', 0, 0, 0, 0, 'T', 'R', 'B', 'F'};
        const auto put32 = [&out](uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i))); };
        const auto chunk = [&](const char *tag, const std::vector<uint8_t> &body)
        {
            out.insert(out.end(), tag, tag + 4);
            put32(uint32_t(body.size()));
            out.insert(out.end(), body.begin(), body.end());
            out.resize((out.size() + 3u) & ~size_t(3u), 0u);
        };
        std::vector<uint8_t> header = {1, 0, 1, 0};
        std::vector<uint8_t> sect;
        const auto add32 = [](std::vector<uint8_t> &v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back(uint8_t(x >> (8 * i))); };
        add32(header, uint32_t(c.sections.size()));
        for (const toshi::Section &s : c.sections)
        {
            add32(header, s.flags);
            add32(header, uint32_t(s.bytes.size()));
            add32(header, 0u);
            add32(header, 0u);
            sect.insert(sect.end(), s.bytes.begin(), s.bytes.end());
            sect.resize((sect.size() + 3u) & ~size_t(3u), 0u);
        }
        std::vector<uint8_t> relc;
        add32(relc, uint32_t(c.relocations.size()));
        for (const toshi::Relocation &r : c.relocations)
        {
            add32(relc, uint32_t(r.from) | (uint32_t(r.to) << 16));
            add32(relc, r.offset);
        }
        chunk("HDRX", header);
        chunk("SECT", sect);
        chunk("RELC", relc);
        chunk("SYMB", std::vector<uint8_t>(c.symbols.begin(), c.symbols.end()));
        const uint32_t length = uint32_t(out.size() - 8u);
        std::memcpy(out.data() + 4, &length, 4);
        return out;
    }

    int fuzzFile(const std::filesystem::path &image, const std::string &path, uint64_t iterations, uint32_t seed)
    {
        Iso9660 disc, data;
        std::vector<uint8_t> original;
        if (!openData(image, disc, data))
            return 1;
        if (!data.readFile(path, original, 256u << 20))
            return std::fprintf(stderr, "no %s\n", path.c_str()), 1;
        std::map<std::string, size_t> reasons;
        const std::string reference = readAll(original, path, reasons);
        if (!reasons.empty())
            std::printf("the undamaged file: %s\n", reasons.begin()->first.c_str());
        std::vector<std::vector<uint8_t>> forms = {original};
        if (std::vector<uint8_t> plain = uncompressed(original); !plain.empty())
        {
            std::map<std::string, size_t> plainReasons;
            if (readAll(plain, path, plainReasons) != reference)
                return std::fprintf(stderr, "the uncompressed copy does not read as the file\n"), 1;
            forms.push_back(std::move(plain));
        }
        reasons.clear();
        std::mt19937 rng(seed);
        const auto random64 = [&rng]() { return (uint64_t(rng()) << 32) | rng(); };
        size_t same = 0u;
        double slowest = 0.0;
        for (uint64_t it = 0u; it < iterations; ++it)
        {
            std::vector<uint8_t> copy = forms[it % forms.size()];
            const uint32_t changes = 1u + rng() % 8u;
            for (uint32_t k = 0u; k < changes && !copy.empty(); ++k)
            {
                const uint64_t span = (rng() % 10u < 4u) ? std::min<uint64_t>(copy.size(), 512u) : copy.size();
                const uint64_t offset = random64() % span;
                const uint32_t kind = rng() % 6u;
                switch (kind)
                {
                case 0: copy[offset] = uint8_t(rng()); break;
                case 1: copy[offset] = 0u; break;
                case 2: copy[offset] = 0xFFu; break;
                case 3: ++copy[offset]; break;
                case 4: --copy[offset]; break;
                default:
                {
                    static const uint32_t kWords[] = {0u, 0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u, 0x10000u, 0x1000u, 0x100u, 0xFFu, 12u};
                    const uint32_t w = (rng() % 3u == 0u) ? rng() : kWords[rng() % std::size(kWords)];
                    const uint64_t at = offset & ~uint64_t(3u);
                    if (at + 4u <= copy.size())
                        std::memcpy(copy.data() + at, &w, 4u);
                    break;
                }
                }
            }
            const auto start = std::chrono::steady_clock::now();
            if (readAll(copy, path, reasons) == reference)
                ++same;
            slowest = std::max(slowest, msSince(start));
        }
        std::map<std::string, size_t> restoredReasons;
        const bool restored = readAll(original, path, restoredReasons) == reference;
        std::printf("fuzz %s: %llu damaged copies (seed %u, %zu forms): %zu read as the original; slowest %.1f ms; the "
                    "file again %s\n", path.c_str(), (unsigned long long)iterations, seed, forms.size(), same, slowest,
                    restored ? "reads as before" : "DIFFERS");
        std::vector<std::pair<size_t, std::string>> byCount;
        for (const auto &[message, count] : reasons)
            byCount.emplace_back(count, message);
        std::sort(byCount.rbegin(), byCount.rend());
        for (size_t i = 0u; i < byCount.size() && i < 20u; ++i)
            std::printf("  %6zu  %s\n", byCount[i].first, byCount[i].second.c_str());
        if (byCount.size() > 20u)
            std::printf("  ... %zu other reasons\n", byCount.size() - 20u);
        return restored ? 0 : 1;
    }
}

int main(int argc, char **argv)
{
#if defined(_WIN32)
    // A test never opens a window: a crash ends the process, and a failed check of a debug build (its iterator checks
    // catch out-of-range indexing under --fuzz) is printed to stderr.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#if defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
#endif
    if (argc >= 3 && std::strcmp(argv[1], "--load") == 0)
        return loadEach(argc, argv);
    if (argc >= 4 && std::strcmp(argv[1], "--fuzz") == 0)
        return fuzz(argv[2], std::strtoull(argv[3], nullptr, 10), argc >= 5 ? uint32_t(std::strtoul(argv[4], nullptr, 10)) : 1u);
    if (argc >= 5 && std::strcmp(argv[1], "--fuzz-file") == 0)
        return fuzzFile(argv[2], argv[3], std::strtoull(argv[4], nullptr, 10),
                        argc >= 6 ? uint32_t(std::strtoul(argv[5], nullptr, 10)) : 1u);
    if (argc == 3 && argv[1][0] != '-')
        return dump(argv[1], argv[2]);
    std::fprintf(stderr, "usage: disc_art_check <image> <out dir> | --load <image>... | --fuzz <image> <iterations> [seed]"
                         " | --fuzz-file <image> <file in DATA.ISO> <iterations> [seed]\n");
    return 2;
}
