// ReUnite, GPL-3.0. Installing an HD texture pack from the launcher: what a folder or .zip the player chose holds, and
// the copy into the game's own textures folder, on a thread of its own so the window keeps drawing.
//
// A pack is PCSX2's: a folder named "replacements" (any case) holding PNG or DDS files named as PCSX2 dumps them
// (<texture hash>-[<palette hash>-][r<w>x<h>-]<bits>.png), in subfolders or not, next to optional files the runtime also
// reads (palette_rgb.txt). Packs are shared as <serial>\replacements\..., as replacements\... or inside a folder named
// after the pack; the check looks a few folders deep and prefers one under this game's serial. Only the replacements
// folder is copied, into <data folder>\textures\<serial>\replacements, where the runtime looks first.
//
// Installing goes to <serial>.installing beside the pack folder; only a complete copy takes the place of the pack
// there (whose dumps\ folder, the runtime's texture dumps, moves into the new one). A cancelled or failed copy is
// removed and leaves the old pack as it was. A pack anywhere else (next to the program, or the folder [Video]
// HDTexturesFolder names) is never touched: the installed one is used before it.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace reunite::launcher::pack
{
    // What a pack holds.
    struct Contents
    {
        size_t textures = 0; // the files the runtime loads: PNG and DDS files with a replacement name
        size_t files = 0;    // every file in the replacements folder (what is copied)
        uint64_t bytes = 0;  // their size
    };

    // The pack in a folder or .zip the player chose.
    struct Source
    {
        std::filesystem::path path;         // as chosen
        bool zip = false;
        std::filesystem::path replacements; // a folder: its replacements folder
        std::string prefix;                 // a .zip: the entry names' prefix up to and including "replacements/"
        Contents contents;
        std::string name; // the file or folder name, UTF-8
    };

    enum class Problem
    {
        None,
        Missing,          // the path is gone
        SevenZip,         // a .7z
        OtherArchive,     // a .rar or another archive the launcher cannot open
        Unreadable,       // a .zip that cannot be read (damaged, not finished downloading, an unsupported method)
        NotAPack,         // no replacements folder with replacement textures
        OtherGame,        // only replacements under another game's serial (detail: that serial)
        AlreadyInstalled, // the installed pack itself
    };

    struct Inspection
    {
        Problem problem = Problem::None;
        std::string detail;
        Source source;
    };

    // True for what the launcher treats as a pack when it is dropped on the window: a folder, or a .zip / .7z / .rar.
    bool looksLikePack(const std::filesystem::path &path);

    // The pack folder the launcher installs into: <data folder>\textures\<serial> (the game's: "SLUS-21284"). Job::inspect
    // prefers a pack under a folder of that folder's name.
    std::filesystem::path installFolder(const std::filesystem::path &dataDir, std::string_view serial);

    // What a pack folder (the folder holding replacements) holds; all zero when it has no replacements folder.
    Contents survey(const std::filesystem::path &packFolder);

    // A replacement texture's file name as PCSX2 accepts it (its name formats, a .png or .dds extension).
    bool isReplacementName(std::string_view fileName);

    // For the player: "1.4 GB", "850 MB"; "6,034".
    std::string sizeText(uint64_t bytes);
    std::string countText(size_t count);

    // One job at a time on a thread of its own: checking a chosen pack, installing it, or removing the installed one.
    // Progress is readable while it runs; the outcome once finished() is true.
    class Job
    {
    public:
        enum class Kind
        {
            Inspect,
            Install,
            Remove
        };
        enum class Outcome
        {
            Running,
            Done,
            Failed,
            Cancelled
        };

        Job() = default;
        ~Job(); // cancels and waits
        Job(const Job &) = delete;
        Job &operator=(const Job &) = delete;

        void inspect(const std::filesystem::path &chosen, const std::filesystem::path &packFolder);
        void install(const Source &source, const std::filesystem::path &packFolder);
        void remove(const std::filesystem::path &packFolder);
        void cancel() { m_cancel.store(true); }
        void wait();

        [[nodiscard]] Kind kind() const { return m_kind; }
        [[nodiscard]] bool finished() const { return m_finished.load(std::memory_order_acquire); }
        // While installing: the textures and bytes written so far.
        [[nodiscard]] size_t texturesDone() const { return m_texturesDone.load(std::memory_order_relaxed); }
        [[nodiscard]] uint64_t bytesDone() const { return m_bytesDone.load(std::memory_order_relaxed); }

        // Once finished().
        [[nodiscard]] Outcome outcome() const { return m_outcome; }
        [[nodiscard]] const Inspection &inspection() const { return m_inspection; } // Inspect
        [[nodiscard]] const std::string &error() const { return m_error; }          // Failed: what went wrong, for the player
        [[nodiscard]] double seconds() const { return m_seconds; }

    private:
        Kind m_kind = Kind::Inspect;
        std::thread m_thread;
        std::atomic<bool> m_cancel{false};
        std::atomic<bool> m_finished{false};
        std::atomic<size_t> m_texturesDone{0};
        std::atomic<uint64_t> m_bytesDone{0};
        Outcome m_outcome = Outcome::Running;
        Inspection m_inspection;
        std::string m_error;
        double m_seconds = 0.0;

        template <typename Work>
        void start(Kind kind, Work work);
        Outcome runInstall(const Source &source, const std::filesystem::path &packFolder);
        Outcome runRemove(const std::filesystem::path &packFolder);
    };
}
