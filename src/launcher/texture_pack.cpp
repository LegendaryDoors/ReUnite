// ReUnite, GPL-3.0. See texture_pack.h.
#include "launcher/texture_pack.h"


#include "miniz.h"

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <map>
#include <string_view>
#include <system_error>
#include <vector>

namespace reunite::launcher::pack
{
    namespace
    {
        namespace fs = std::filesystem;

        constexpr int kSearchDepth = 3;           // folders below the chosen one a replacements folder may be in
        constexpr size_t kSearchFolders = 4000u;  // and the most folders looked at (a whole drive chosen by mistake)
        constexpr uint64_t kSpareBytes = 64u << 20; // free space left on the drive after a pack is installed

        char lowerAscii(char c)
        {
            return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        }

        std::string lower(std::string_view text)
        {
            std::string out(text);
            std::transform(out.begin(), out.end(), out.begin(), lowerAscii);
            return out;
        }

        bool equalsNoCase(std::string_view a, std::string_view b)
        {
            return a.size() == b.size() && lower(a) == lower(b);
        }

        std::string u8(const fs::path &path)
        {
            const std::u8string text = path.u8string();
            return std::string(text.begin(), text.end());
        }

        fs::path fromU8(std::string_view text)
        {
            return fs::path(std::u8string(text.begin(), text.end()));
        }

        // A disc's serial as PS2 games are named by it: four letters, a dash, five digits (SLUS-21284).
        bool isSerial(std::string_view name)
        {
            if (name.size() != 10u || name[4] != '-')
                return false;
            for (size_t i = 0; i < 10u; ++i)
            {
                const char c = name[i];
                if (i < 4u && !((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')))
                    return false;
                if (i > 4u && !(c >= '0' && c <= '9'))
                    return false;
            }
            return true;
        }

        std::string upper(std::string_view text)
        {
            std::string out(text);
            for (char &c : out)
                if (c >= 'a' && c <= 'z')
                    c = static_cast<char>(c - 'a' + 'A');
            return out;
        }

        // A replacements folder found in the chosen folder or .zip.
        struct Candidate
        {
            fs::path folder;    // a folder's
            std::string prefix; // a .zip's, as its entries spell it
            std::string parent; // the name of the folder holding it ("" at the top of a .zip)
            Contents contents;
            bool unsupported = false; // a .zip entry miniz cannot extract (encrypted, an unknown method)
        };

        // Which one to install: under this game's serial first, then under a folder that is not a serial (a pack's own
        // name), the one with the most textures; only other games' serials left: that game's pack.
        Inspection choose(std::vector<Candidate> found, Source source, const std::string &serial)
        {
            Inspection result;
            found.erase(std::remove_if(found.begin(), found.end(), [](const Candidate &c) { return c.contents.textures == 0u; }),
                        found.end());
            if (found.empty())
            {
                result.problem = Problem::NotAPack;
                result.source = std::move(source);
                return result;
            }
            const auto tier = [&serial](const Candidate &c) { return equalsNoCase(c.parent, serial) ? 0 : !isSerial(c.parent) ? 1 : 2; };
            const Candidate &best = *std::min_element(found.begin(), found.end(), [&](const Candidate &a, const Candidate &b)
                                                      { return tier(a) != tier(b) ? tier(a) < tier(b) : a.contents.textures > b.contents.textures; });
            if (tier(best) == 2)
            {
                result.problem = Problem::OtherGame;
                result.detail = upper(best.parent);
            }
            else if (best.unsupported)
                result.problem = Problem::Unreadable;
            source.replacements = best.folder;
            source.prefix = best.prefix;
            source.contents = best.contents;
            result.source = std::move(source);
            return result;
        }

        Contents count(const fs::path &replacements, const std::atomic<bool> &cancel)
        {
            Contents contents;
            std::error_code ec;
            for (fs::recursive_directory_iterator it(replacements, fs::directory_options::skip_permission_denied, ec), end;
                 !ec && it != end && !cancel.load(); it.increment(ec))
            {
                std::error_code fileError;
                if (!it->is_regular_file(fileError))
                    continue;
                ++contents.files;
                contents.bytes += it->file_size(fileError);
                if (isReplacementName(u8(it->path().filename())))
                    ++contents.textures;
            }
            return contents;
        }

        // The chosen folder, a replacements folder itself or holding one up to kSearchDepth folders down.
        std::vector<Candidate> searchFolder(const fs::path &chosen, const std::atomic<bool> &cancel)
        {
            std::vector<Candidate> found;
            const auto add = [&](const fs::path &folder, const fs::path &holder)
            {
                Candidate c;
                c.folder = folder;
                c.parent = u8(holder.filename());
                c.contents = count(folder, cancel);
                found.push_back(std::move(c));
            };
            if (equalsNoCase(u8(chosen.filename()), "replacements"))
            {
                add(chosen, chosen.parent_path());
                return found;
            }
            std::vector<std::pair<fs::path, int>> queue{{chosen, 0}};
            for (size_t i = 0; i < queue.size() && !cancel.load(); ++i)
            {
                const auto [folder, depth] = queue[i];
                std::error_code ec;
                for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
                     it.increment(ec))
                {
                    std::error_code typeError;
                    if (!it->is_directory(typeError) || it->is_symlink(typeError))
                        continue;
                    const std::string name = u8(it->path().filename());
                    if (equalsNoCase(name, "replacements"))
                        add(it->path(), folder);
                    else if (depth < kSearchDepth && !equalsNoCase(name, "dumps") && queue.size() < kSearchFolders)
                        queue.emplace_back(it->path(), depth + 1);
                }
            }
            return found;
        }

        // A .zip entry's path below the replacements folder, as a relative path; empty when it could leave the folder.
        fs::path safeRelative(std::string_view rel)
        {
            fs::path out;
            size_t start = 0u;
            while (start <= rel.size())
            {
                const size_t slash = std::min(rel.find('/', start), rel.size());
                const std::string_view part = rel.substr(start, slash - start);
                if (part.empty() || part == "." || part == ".." || part.find(':') != std::string_view::npos)
                    return {};
                out /= fromU8(part);
                start = slash + 1u;
            }
            return out;
        }

        // An entry's name with forward slashes.
        std::string entryName(const mz_zip_archive_file_stat &stat)
        {
            std::string name = stat.m_filename;
            std::replace(name.begin(), name.end(), '\\', '/');
            return name;
        }

        std::vector<Candidate> searchZip(const fs::path &file, bool &readable, const std::atomic<bool> &cancel)
        {
            std::vector<Candidate> found;
            mz_zip_archive zip{};
            readable = mz_zip_reader_init_file(&zip, u8(file).c_str(), 0) != 0;
            if (!readable)
                return found;
            std::map<std::string, Candidate> byPrefix; // by the prefix in lower case: entries may differ in case
            const mz_uint entries = mz_zip_reader_get_num_files(&zip);
            for (mz_uint i = 0; i < entries && !cancel.load(); ++i)
            {
                mz_zip_archive_file_stat stat{};
                if (!mz_zip_reader_file_stat(&zip, i, &stat) || stat.m_is_directory)
                    continue;
                const std::string name = entryName(stat);
                // The first folder named replacements on the entry's path.
                size_t start = 0u;
                std::string parent;
                size_t end = std::string::npos;
                for (size_t slash = name.find('/'); slash != std::string::npos; slash = name.find('/', start))
                {
                    const std::string_view component(name.data() + start, slash - start);
                    if (equalsNoCase(component, "replacements"))
                    {
                        end = slash + 1u;
                        break;
                    }
                    parent = std::string(component);
                    start = slash + 1u;
                }
                if (end == std::string::npos || safeRelative(std::string_view(name).substr(end)).empty())
                    continue; // not in a replacements folder, or a path that would leave it (never extracted)
                Candidate &c = byPrefix[lower(name.substr(0u, end))];
                if (c.prefix.empty())
                {
                    c.prefix = name.substr(0u, end);
                    c.parent = parent;
                }
                ++c.contents.files;
                c.contents.bytes += stat.m_uncomp_size;
                const size_t slash = name.rfind('/');
                if (isReplacementName(std::string_view(name).substr(slash + 1u)))
                    ++c.contents.textures;
                if (!stat.m_is_supported || stat.m_is_encrypted)
                    c.unsupported = true;
            }
            mz_zip_reader_end(&zip);
            for (auto &[key, c] : byPrefix)
                found.push_back(std::move(c));
            return found;
        }

        // path inside folder (or folder itself), compared on the resolved paths.
        bool inside(const fs::path &path, const fs::path &folder)
        {
            std::error_code ec;
            const fs::path a = fs::weakly_canonical(path, ec);
            if (ec)
                return false;
            const fs::path b = fs::weakly_canonical(folder, ec);
            if (ec)
                return false;
            const fs::path rel = a.lexically_relative(b);
            return !rel.empty() && *rel.begin() != "..";
        }

        std::FILE *openForWriting(const fs::path &file)
        {
#if defined(_WIN32)
            return _wfopen(file.c_str(), L"wb");
#else
            return std::fopen(file.c_str(), "wb");
#endif
        }

        struct Sink
        {
            std::FILE *file = nullptr;
            const std::atomic<bool> *cancel = nullptr;
            std::atomic<uint64_t> *bytes = nullptr;
            bool cancelled = false;
            bool writeFailed = false;
        };

        size_t writeEntry(void *opaque, mz_uint64, const void *data, size_t size)
        {
            Sink &sink = *static_cast<Sink *>(opaque);
            if (sink.cancel->load())
            {
                sink.cancelled = true;
                return 0u;
            }
            if (std::fwrite(data, 1u, size, sink.file) != size)
            {
                sink.writeFailed = true;
                return 0u;
            }
            sink.bytes->fetch_add(size, std::memory_order_relaxed);
            return size;
        }

        std::string writeError(const std::error_code &ec, const fs::path &folder)
        {
            if (ec == std::errc::no_space_on_device)
                return "The drive is full.";
            return "ReUnite can't write to " + u8(folder) + ".";
        }
    }

    std::string sizeText(uint64_t bytes)
    {
        char text[32];
        if (bytes >= (1ull << 30))
            std::snprintf(text, sizeof(text), "%.1f GB", static_cast<double>(bytes) / static_cast<double>(1ull << 30));
        else
            std::snprintf(text, sizeof(text), "%llu MB", static_cast<unsigned long long>((bytes + (1u << 19)) >> 20));
        return text;
    }

    std::string countText(size_t count)
    {
        std::string digits = std::to_string(count);
        for (size_t i = digits.size(); i > 3u; i -= 3u)
            digits.insert(i - 3u, ",");
        return digits;
    }

    bool isReplacementName(std::string_view fileName)
    {
        const size_t dot = fileName.rfind('.');
        if (dot == std::string_view::npos)
            return false;
        const std::string extension = lower(fileName.substr(dot + 1u));
        if (extension != "png" && extension != "dds")
            return false;
        // PCSX2's GSTextureReplacements::ParseReplacementName: its name formats, each ending at the extension's dot.
        const std::string name(fileName);
        const char *s = name.c_str();
        uint64_t texture = 0, palette = 0, region = 0;
        unsigned width = 0, height = 0, bits = 0;
        char point = 0;
        return (std::sscanf(s, "%" SCNx64 "-%" SCNx64 "-r%ux%u-%08x%c", &texture, &palette, &width, &height, &bits, &point) == 6 && point == '.') ||
               (std::sscanf(s, "%" SCNx64 "-r%ux%u-%08x%c", &texture, &width, &height, &bits, &point) == 5 && point == '.') ||
               (std::sscanf(s, "%" SCNx64 "-%" SCNx64 "-r%" SCNx64 "-%08x%c", &texture, &palette, &region, &bits, &point) == 5 && point == '.') ||
               (std::sscanf(s, "%" SCNx64 "-r%" SCNx64 "-%08x%c", &texture, &region, &bits, &point) == 4 && point == '.') ||
               (std::sscanf(s, "%" SCNx64 "-%" SCNx64 "-%08x%c", &texture, &palette, &bits, &point) == 4 && point == '.') ||
               (std::sscanf(s, "%" SCNx64 "-%08x%c", &texture, &bits, &point) == 3 && point == '.');
    }

    bool looksLikePack(const std::filesystem::path &path)
    {
        std::error_code ec;
        if (fs::is_directory(path, ec))
            return true;
        const std::string extension = lower(u8(path.extension()));
        return extension == ".zip" || extension == ".7z" || extension == ".rar";
    }

    std::filesystem::path installFolder(const std::filesystem::path &dataDir, std::string_view serial)
    {
        // The runtime's PS2X_DATA_DIR (main.cpp sets it to the data folder unless the environment has its own).
        const char *data = std::getenv("PS2X_DATA_DIR");
        return ((data && *data) ? fs::path(data) : dataDir) / "textures" / fs::path(std::u8string(serial.begin(), serial.end()));
    }

    Contents survey(const std::filesystem::path &packFolder)
    {
        const std::atomic<bool> never{false};
        std::error_code ec;
        const fs::path replacements = packFolder / "replacements";
        return fs::is_directory(replacements, ec) ? count(replacements, never) : Contents{};
    }

    // ---- Job ----------------------------------------------------------------------------------------------------------

    Job::~Job()
    {
        cancel();
        wait();
    }

    void Job::wait()
    {
        if (m_thread.joinable())
            m_thread.join();
    }

    template <typename Work>
    void Job::start(Kind kind, Work work)
    {
        cancel();
        wait();
        m_kind = kind;
        m_cancel.store(false);
        m_finished.store(false);
        m_texturesDone.store(0u);
        m_bytesDone.store(0u);
        m_outcome = Outcome::Running;
        m_inspection = {};
        m_error.clear();
        m_seconds = 0.0;
        m_thread = std::thread([this, work = std::move(work)]() mutable
                               {
                                   const auto begin = std::chrono::steady_clock::now();
                                   Outcome outcome = Outcome::Failed;
                                   try
                                   {
                                       outcome = work();
                                   }
                                   catch (const std::exception &e)
                                   {
                                       m_error = std::string("Something went wrong: ") + e.what() + ".";
                                   }
                                   m_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
                                   m_outcome = outcome;
                                   m_finished.store(true, std::memory_order_release);
                               });
    }

    void Job::inspect(const std::filesystem::path &chosen, const std::filesystem::path &packFolder)
    {
        start(Kind::Inspect, [this, chosen, packFolder]
              {
                  Inspection &result = m_inspection;
                  const std::string serial = u8(packFolder.filename()); // installFolder(): textures\<serial>
                  Source source;
                  source.path = chosen;
                  source.name = u8(chosen.filename());
                  if (source.name.empty())
                      source.name = u8(chosen);
                  std::error_code ec;
                  if (!fs::exists(chosen, ec))
                  {
                      result.problem = Problem::Missing;
                      result.source = std::move(source);
                      return Outcome::Done;
                  }
                  const std::string extension = lower(u8(chosen.extension()));
                  if (fs::is_directory(chosen, ec))
                  {
                      result = choose(searchFolder(chosen, m_cancel), std::move(source), serial);
                      if (result.problem == Problem::None && inside(result.source.replacements, packFolder))
                          result.problem = Problem::AlreadyInstalled;
                  }
                  else if (extension == ".zip")
                  {
                      source.zip = true;
                      bool readable = false;
                      std::vector<Candidate> found = searchZip(chosen, readable, m_cancel);
                      if (!readable)
                      {
                          result.problem = Problem::Unreadable;
                          result.source = std::move(source);
                      }
                      else
                          result = choose(std::move(found), std::move(source), serial);
                  }
                  else
                  {
                      result.problem = extension == ".7z"                                      ? Problem::SevenZip
                                       : extension == ".rar" || extension == ".tar" || extension == ".gz" ||
                                               extension == ".xz" || extension == ".bz2" || extension == ".zst"
                                           ? Problem::OtherArchive
                                           : Problem::NotAPack;
                      result.detail = extension;
                      result.source = std::move(source);
                  }
                  return m_cancel.load() ? Outcome::Cancelled : Outcome::Done;
              });
    }

    void Job::install(const Source &source, const std::filesystem::path &packFolder)
    {
        start(Kind::Install, [this, source, packFolder] { return runInstall(source, packFolder); });
    }

    void Job::remove(const std::filesystem::path &packFolder)
    {
        start(Kind::Remove, [this, packFolder] { return runRemove(packFolder); });
    }

    Job::Outcome Job::runInstall(const Source &source, const std::filesystem::path &packFolder)
    {
        std::error_code ec;
        const fs::path parent = packFolder.parent_path();
        fs::create_directories(parent, ec);
        if (ec)
        {
            m_error = writeError(ec, parent);
            return Outcome::Failed;
        }
        const fs::space_info space = fs::space(parent, ec);
        if (!ec && space.available < source.contents.bytes + kSpareBytes)
        {
            m_error = "The drive is full: the pack needs " + sizeText(source.contents.bytes) + ", " + sizeText(space.available) +
                      " is free.";
            return Outcome::Failed;
        }
        fs::path staging = packFolder;
        staging += ".installing";
        fs::remove_all(staging, ec); // what a run that was stopped left
        const fs::path target = staging / "replacements";
        fs::create_directories(target, ec);
        if (ec)
        {
            m_error = writeError(ec, parent);
            return Outcome::Failed;
        }
        const auto abandon = [&](Outcome outcome)
        {
            std::error_code ignored;
            fs::remove_all(staging, ignored);
            return outcome;
        };

        if (source.zip)
        {
            mz_zip_archive zip{};
            if (!mz_zip_reader_init_file(&zip, u8(source.path).c_str(), 0))
            {
                m_error = "The .zip file can't be read any more.";
                return abandon(Outcome::Failed);
            }
            const std::string prefix = lower(source.prefix);
            const mz_uint entries = mz_zip_reader_get_num_files(&zip);
            Outcome outcome = Outcome::Done;
            for (mz_uint i = 0; i < entries && outcome == Outcome::Done; ++i)
            {
                mz_zip_archive_file_stat stat{};
                if (!mz_zip_reader_file_stat(&zip, i, &stat) || stat.m_is_directory)
                    continue;
                const std::string name = entryName(stat);
                if (name.size() <= prefix.size() || lower(name.substr(0u, prefix.size())) != prefix)
                    continue;
                const fs::path rel = safeRelative(std::string_view(name).substr(prefix.size()));
                if (rel.empty())
                {
                    std::fprintf(stderr, "[launcher] HD pack: %s skipped (its path leaves the folder)\n", name.c_str());
                    continue;
                }
                const fs::path file = target / rel;
                fs::create_directories(file.parent_path(), ec);
                Sink sink;
                sink.file = openForWriting(file);
                sink.cancel = &m_cancel;
                sink.bytes = &m_bytesDone;
                if (!sink.file)
                {
                    m_error = "ReUnite can't write to " + u8(packFolder.parent_path()) + ".";
                    outcome = Outcome::Failed;
                    break;
                }
                const bool ok = mz_zip_reader_extract_to_callback(&zip, i, writeEntry, &sink, 0) != 0;
                sink.writeFailed = std::fclose(sink.file) != 0 || sink.writeFailed;
                if (sink.cancelled || m_cancel.load())
                    outcome = Outcome::Cancelled;
                else if (sink.writeFailed)
                {
                    m_error = "The drive is full, or the textures folder can't be written to.";
                    outcome = Outcome::Failed;
                }
                else if (!ok)
                {
                    m_error = "Part of the .zip file is damaged. Download it again.";
                    outcome = Outcome::Failed;
                }
                else if (isReplacementName(std::string_view(name).substr(name.rfind('/') + 1u)))
                    m_texturesDone.fetch_add(1u, std::memory_order_relaxed);
            }
            mz_zip_reader_end(&zip);
            if (outcome != Outcome::Done)
                return abandon(outcome);
        }
        else
        {
            for (fs::recursive_directory_iterator it(source.replacements, fs::directory_options::skip_permission_denied, ec), end;
                 it != end; it.increment(ec))
            {
                if (ec)
                    break;
                if (m_cancel.load())
                    return abandon(Outcome::Cancelled);
                std::error_code fileError;
                if (!it->is_regular_file(fileError))
                    continue;
                const fs::path file = target / it->path().lexically_relative(source.replacements);
                fs::create_directories(file.parent_path(), fileError);
                if (!fs::copy_file(it->path(), file, fs::copy_options::overwrite_existing, fileError))
                {
                    m_error = fileError == std::errc::no_space_on_device ? "The drive is full."
                                                                         : "A file of the pack could not be copied: " +
                                                                               u8(it->path().filename()) + ".";
                    return abandon(Outcome::Failed);
                }
                m_bytesDone.fetch_add(it->file_size(fileError), std::memory_order_relaxed);
                if (isReplacementName(u8(it->path().filename())))
                    m_texturesDone.fetch_add(1u, std::memory_order_relaxed);
            }
            if (ec)
            {
                m_error = "The pack's folder could not be read to the end.";
                return abandon(Outcome::Failed);
            }
        }

        // The copy is complete: it takes the old pack's place, which keeps its texture dumps.
        fs::path old = packFolder;
        old += ".old";
        fs::remove_all(old, ec);
        const bool hadOld = fs::exists(packFolder, ec);
        if (hadOld)
        {
            fs::rename(packFolder, old, ec);
            if (ec)
            {
                m_error = "The pack in use could not be replaced. Close the game if it is running, then try again.";
                return abandon(Outcome::Failed);
            }
        }
        fs::rename(staging, packFolder, ec);
        if (ec)
        {
            std::error_code ignored;
            if (hadOld)
                fs::rename(old, packFolder, ignored);
            m_error = writeError(ec, parent);
            return abandon(Outcome::Failed);
        }
        if (hadOld)
        {
            std::error_code ignored;
            if (fs::is_directory(old / "dumps", ignored))
                fs::rename(old / "dumps", packFolder / "dumps", ignored);
            fs::remove_all(old, ignored);
        }
        return Outcome::Done;
    }

    Job::Outcome Job::runRemove(const std::filesystem::path &packFolder)
    {
        // Everything but the texture dumps; the folder too when nothing else is left in it.
        std::error_code ec;
        std::vector<fs::path> entries;
        for (fs::directory_iterator it(packFolder, ec), end; !ec && it != end; it.increment(ec))
            if (!equalsNoCase(u8(it->path().filename()), "dumps"))
                entries.push_back(it->path());
        for (const fs::path &entry : entries)
        {
            fs::remove_all(entry, ec);
            if (ec)
            {
                m_error = "Some of the pack's files could not be removed. Close the game if it is running, then try again.";
                return Outcome::Failed;
            }
        }
        if (fs::is_empty(packFolder, ec) && !ec)
            fs::remove(packFolder, ec);
        return Outcome::Done;
    }
}
