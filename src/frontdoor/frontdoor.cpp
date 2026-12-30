// ReUnite, GPL-3.0. ReUnite.exe, the front door: each game's disc asked for once, then the picker of the four Nicktoons
// games (picker.h), then the chosen game's own program (Unite.exe, Volcano.exe, ... next to it) with its disc and
// ReUnite.exe's other arguments.
//
// A game's disc is found, in this order: the image given to ReUnite.exe (--iso <image>, or dropped on it: it goes to the game
// it is of), for Nicktoons Unite! REUNITE_ISO, [Game] Iso in the game's own config.ini, the one chosen here before
// (ReUnite.ini, DiscList below), the first .iso in the "game" folder next to the programs that is this game's. The games
// without one are asked for one after another, but for those skipped before; the picker can ask again. Nicktoons Unite!'s
// disc also draws the picker; without it the picker is plain.
//
// Unite.exe starts straight away, without a window here, when the run is scripted (REUNITE_START_MINIMIZED=1: tools never
// show a window) or asks for --help. The window starts as Nicktoons Unite!'s ([Video] StartMaximized / StartFullscreen, or
// REUNITE_START_MAXIMIZED / REUNITE_START_FULLSCREEN in the environment).
//
// REUNITE_FRONTDOOR_DRYRUN=1 prints the command a game would be started with (stderr) instead of starting it; the
// window's tests (REUNITE_FRONTDOOR_SNAPSHOT / _SCRIPT, picker.h) always do, so a test never shows a game's window.
#include "frontdoor/game_entry.h"
#include "frontdoor/game_process.h"
#include "frontdoor/picker.h"

#include "data_dir.h"
#include "disc.h"
#include "launcher/disc_art.h"
#include "launcher/reunite_art.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{
    using reunite::frontdoor::kGames;

#if defined(_WIN32)
    constexpr const char *kProgramSuffix = ".exe";
#else
    constexpr const char *kProgramSuffix = "";
#endif

    const char *env(const char *name)
    {
        const char *value = std::getenv(name);
        return value && *value ? value : nullptr;
    }

    std::string utf8(const std::filesystem::path &path)
    {
        const std::u8string text = path.u8string();
        return std::string(text.begin(), text.end());
    }

    std::filesystem::path pathFromUtf8(std::string_view text)
    {
        return std::filesystem::path(std::u8string(text.begin(), text.end()));
    }

    std::string trim(const std::string &text)
    {
        const size_t begin = text.find_first_not_of(" \t\r");
        const size_t end = text.find_last_not_of(" \t\r");
        return begin == std::string::npos ? std::string() : text.substr(begin, end - begin + 1);
    }

    std::string lower(std::string text)
    {
        for (char &c : text)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    }

    // A game's config.ini read as settings::load reads it (src/settings.cpp parseLine): "Key=value" lines in
    // "[Section]"s, names without case, "#" and ";" comments, a UTF-8 byte order mark skipped; a key's first non-empty
    // value counts. (settings.cpp itself needs the runtime, which the front door does not link.)
    class GameConfig
    {
    public:
        explicit GameConfig(const std::filesystem::path &file)
        {
            std::ifstream in(file, std::ios::binary);
            if (!in)
                return;
            std::ostringstream content;
            content << in.rdbuf();
            std::string text = content.str();
            if (text.rfind("\xEF\xBB\xBF", 0) == 0)
                text.erase(0, 3);
            std::istringstream lines(text);
            std::string section;
            for (std::string raw; std::getline(lines, raw);)
            {
                const std::string line = trim(raw);
                if (line.empty() || line[0] == '#' || line[0] == ';')
                    continue;
                if (line.front() == '[' && line.back() == ']')
                {
                    section = lower(trim(line.substr(1, line.size() - 2)));
                    continue;
                }
                const size_t equals = line.find('=');
                if (equals == std::string::npos)
                    continue;
                const std::string key = lower(trim(line.substr(0, equals)));
                const std::string value = trim(line.substr(equals + 1));
                if (!key.empty() && !value.empty())
                    m_values.emplace_back(section + "/" + key, value);
            }
        }

        std::optional<std::string> value(std::string_view section, std::string_view key) const
        {
            const std::string name = lower(std::string(section)) + "/" + lower(std::string(key));
            for (const auto &[k, v] : m_values)
                if (k == name)
                    return v;
            return std::nullopt;
        }

    private:
        std::vector<std::pair<std::string, std::string>> m_values;
    };

    // A setting the environment can override (settings::load: a variable already set wins): "1" is on.
    bool switchSetting(const GameConfig &config, const char *variable, std::string_view section, std::string_view key)
    {
        if (const char *value = env(variable))
            return *value == '1';
        const std::optional<std::string> value = config.value(section, key);
        return value && !value->empty() && (*value)[0] == '1';
    }

    // Unite.exe's command line as its main() reads it: the index of the disc argument (--iso <image>, -iso <image>, or
    // the first argument not starting with '-'; a later --iso wins), -1 for none; `help` for --help / -h.
    int discArgument(const std::vector<std::string> &arguments, bool &help)
    {
        int disc = -1;
        help = false;
        for (size_t i = 0; i < arguments.size(); ++i)
        {
            const std::string &arg = arguments[i];
            if ((arg == "--iso" || arg == "-iso") && i + 1 < arguments.size())
                disc = static_cast<int>(++i);
            else if (arg == "--help" || arg == "-h")
                help = true;
            else if (disc < 0 && !arg.empty() && arg[0] != '-')
                disc = static_cast<int>(i);
        }
        return disc;
    }

    // The front door's own memory (ReUnite.ini next to the program, or in %LOCALAPPDATA%\ReUnite\ when the install folder
    // cannot be written; in REUNITE_DATA_DIR's folder when that is set): the disc image chosen for each game on the front
    // door's pages, or "skip". Each game's own config.ini comes first (its settings pages may have changed the disc since).
    class DiscList
    {
    public:
        explicit DiscList(const std::filesystem::path &exeDir)
        {
            if (const char *dir = env("REUNITE_DATA_DIR"))
                m_files.push_back(pathFromUtf8(dir) / kFile);
            else
            {
                m_files.push_back(exeDir / kFile);
                if (const char *local = env("LOCALAPPDATA"))
                    m_files.push_back(pathFromUtf8(local) / "ReUnite" / kFile);
            }
            for (size_t i = m_files.size(); i-- > 0u;) // the install folder's wins
            {
                const GameConfig file(m_files[i]);
                for (size_t slot = 0; slot < kGames.size(); ++slot)
                    if (const std::optional<std::string> value = file.value("Discs", kGames[slot].program))
                        m_values[slot] = *value;
            }
        }

        [[nodiscard]] bool skipped(size_t slot) const { return m_values[slot] == kSkip; }
        [[nodiscard]] std::filesystem::path disc(size_t slot) const
        {
            return m_values[slot].empty() || skipped(slot) ? std::filesystem::path() : pathFromUtf8(m_values[slot]);
        }
        void setDisc(size_t slot, const std::filesystem::path &image) { set(slot, utf8(image)); }
        void setSkipped(size_t slot) { set(slot, kSkip); }

    private:
        static constexpr const char *kFile = "ReUnite.ini";
        static constexpr const char *kSkip = "skip";
        std::vector<std::filesystem::path> m_files;
        std::array<std::string, kGames.size()> m_values;

        void set(size_t slot, std::string value)
        {
            if (m_values[slot] == value)
                return;
            m_values[slot] = std::move(value);
            for (const std::filesystem::path &file : m_files)
            {
                std::error_code error;
                std::filesystem::create_directories(file.parent_path(), error);
                std::ofstream out(file, std::ios::binary | std::ios::trunc);
                out << "# The disc image of each game, as chosen in ReUnite.exe (\"skip\": not asked for again).\r\n[Discs]\r\n";
                for (size_t i = 0; i < kGames.size(); ++i)
                    out << kGames[i].program << '=' << m_values[i] << "\r\n";
                out.close();
                if (out)
                    return;
            }
            std::fprintf(stderr, "[frontdoor] the chosen discs could not be saved\n");
        }
    };

    // The games of the front door: their programs, their discs and what the discs give.
    struct Games
    {
        std::filesystem::path exeDir;
        reunite::frontdoor::Slots slots;
        std::array<std::filesystem::path, kGames.size()> discs;
        std::array<const reunite::frontdoor::GameEntry *, kGames.size()> entries{}; // slot 0 has none
        reunite::launcher::DiscArt art;                                             // Nicktoons Unite!'s, the picker's look

        // The programs that are here.
        explicit Games(const std::filesystem::path &folder) : exeDir(folder)
        {
            for (const reunite::frontdoor::GameEntry &entry : reunite::frontdoor::registeredGames())
                if (entry.slot > 0u && entry.slot < kGames.size())
                    entries[entry.slot] = &entry;
            for (size_t slot = 0; slot < kGames.size(); ++slot)
            {
                std::error_code error;
                slots[slot].installed = (slot == 0u || entries[slot]) && std::filesystem::is_regular_file(program(slot), error);
                if (!slots[slot].installed)
                    std::fprintf(stderr, "[frontdoor] %s: its program is not here\n", kGames[slot].name);
            }
        }

        [[nodiscard]] std::filesystem::path program(size_t slot) const
        {
            return exeDir / (std::string(kGames[slot].program) + kProgramSuffix);
        }

        // The image is the game's disc: its logo (or, for Nicktoons Unite!, the art) read from it.
        bool use(size_t slot, const std::filesystem::path &image, const char *from, std::string &reason)
        {
            if (slot == 0u)
            {
                reunite::launcher::DiscArt read;
                if (!read.load(image, reunite::kBootElfName, kGames[0].disc, reunite::launcher::kReUniteArt, reason))
                    return false;
                art = std::move(read);
            }
            else
            {
                reunite::frontdoor::LogoImage logo;
                if (!entries[slot] || !entries[slot]->loadLogo(image, logo, reason))
                    return false;
                slots[slot].logo = std::move(logo);
            }
            slots[slot].playable = true;
            discs[slot] = image;
            std::fprintf(stderr, "[frontdoor] %s's disc (%s): %s\n", kGames[slot].name, from, utf8(image).c_str());
            return true;
        }

        // A game's disc, found as its program finds it when started without an argument ([Game] Iso in its config.ini; for
        // Nicktoons Unite! REUNITE_ISO before it), else the one chosen here before, else the first image of the "game" folder
        // that is its disc. A path relative to nothing is relative to the programs' folder, where they run.
        void find(size_t slot, const DiscList &list)
        {
            if (!slots[slot].installed || slots[slot].playable)
                return;
            const auto tryDisc = [&](const std::filesystem::path &path, const char *from)
            {
                if (path.empty())
                    return false;
                const std::filesystem::path image = path.is_relative() ? exeDir / path : path;
                std::string reason;
                if (use(slot, image, from, reason))
                    return true;
                std::fprintf(stderr, "[frontdoor] %s: %s (%s): %s\n", kGames[slot].name, utf8(image).c_str(), from, reason.c_str());
                return false;
            };
            if (slot == 0u)
                if (const char *variable = env("REUNITE_ISO"); variable && tryDisc(pathFromUtf8(variable), "REUNITE_ISO"))
                    return;
            const std::filesystem::path dataDir = reunite::existingGameDataDirectory(exeDir, kGames[slot].program);
            if (!dataDir.empty())
                if (const std::optional<std::string> iso = GameConfig(dataDir / "config.ini").value("Game", "Iso");
                    iso && tryDisc(pathFromUtf8(*iso), "its config.ini [Game] Iso"))
                    return;
            if (tryDisc(list.disc(slot), "chosen before"))
                return;
            const std::filesystem::path folder = exeDir / "game";
            std::error_code error;
            if (std::filesystem::is_directory(folder, error))
                for (const auto &item : std::filesystem::directory_iterator(folder, error))
                    if (item.is_regular_file(error) && lower(utf8(item.path().extension())) == ".iso" &&
                        tryDisc(item.path(), "the game folder"))
                        return;
            std::fprintf(stderr, "[frontdoor] %s: no disc found\n", kGames[slot].name);
        }
    };
}

int main(int argc, char *argv[])
{
    const std::filesystem::path exeDir = reunite::executableDirectory();
    // UTF-8 (src/ReUnite.manifest makes it the program's code page).
    std::vector<std::string> arguments(argv + 1, argv + argc);
    const bool test = reunite::frontdoor::pickerTestMode();
    const char *dry = env("REUNITE_FRONTDOOR_DRYRUN");
    const bool dryRun = test || (dry && *dry == '1');

    bool help = false;
    const int discIndex = discArgument(arguments, help);
    // The games run in their own folder: a disc given relative to where ReUnite.exe was started is passed on whole.
    std::filesystem::path given;
    if (discIndex >= 0)
    {
        std::error_code error;
        given = std::filesystem::absolute(pathFromUtf8(arguments[static_cast<size_t>(discIndex)]), error);
        if (error)
            given = pathFromUtf8(arguments[static_cast<size_t>(discIndex)]);
        arguments[static_cast<size_t>(discIndex)] = utf8(given);
    }
    const auto startProgram = [&](const std::filesystem::path &program, const std::vector<std::string> &args, std::string &error)
    {
        if (dryRun)
        {
            std::fprintf(stderr, "[frontdoor] would start: %s\n", reunite::frontdoor::commandLine(program, args).c_str());
            return true;
        }
        std::fprintf(stderr, "[frontdoor] starting %s\n", utf8(program.filename()).c_str());
        return reunite::frontdoor::startProgram(program, args, error);
    };

    std::string why;
    const char *minimized = env("REUNITE_START_MINIMIZED");
    if (help)
        why = "--help";
    else if (minimized && *minimized == '1' && !test)
        why = "a scripted run (REUNITE_START_MINIMIZED=1)";
    else
    {
        Games games(exeDir);
        DiscList list(exeDir);
        reunite::frontdoor::PickerOptions options;
        // An image dropped on ReUnite.exe goes to the game it is of, which the picker then starts on.
        if (!given.empty())
            for (size_t slot = 0; slot < kGames.size(); ++slot)
                if (std::string reason; games.slots[slot].installed && games.use(slot, given, "argument", reason))
                {
                    options.chosen = slot;
                    break;
                }
        for (size_t slot = 0; slot < kGames.size(); ++slot)
        {
            games.find(slot, list);
            // Asked for one after another: the games without a disc, but for those skipped before. A disc chosen once
            // that is not there any more is asked for again.
            if (games.slots[slot].installed && !games.slots[slot].playable && !list.skipped(slot))
                options.ask.push_back(slot);
        }
        const GameConfig config(reunite::existingGameDataDirectory(exeDir, kGames[0].program) / "config.ini");
        options.startMaximized = switchSetting(config, "REUNITE_START_MAXIMIZED", "Video", "StartMaximized");
        options.startFullscreen = switchSetting(config, "REUNITE_START_FULLSCREEN", "Video", "StartFullscreen");

        reunite::frontdoor::Actions actions;
        actions.start = [&](size_t slot, std::string &error)
        {
            // The game gets its disc and ReUnite.exe's other options.
            std::vector<std::string> args = arguments;
            if (discIndex >= 0)
                args.erase(args.begin() + discIndex);
            args.erase(std::remove_if(args.begin(), args.end(), [](const std::string &arg) { return arg == "--iso" || arg == "-iso"; }),
                       args.end());
            args.insert(args.begin(), {"--iso", utf8(games.discs[slot])});
            return startProgram(games.program(slot), args, error);
        };
        actions.useDisc = [&](size_t slot, const std::filesystem::path &image, std::string &error)
        {
            if (!games.use(slot, image, "chosen", error))
                return false;
            list.setDisc(slot, image);
            return true;
        };
        actions.skipDisc = [&](size_t slot) { list.setSkipped(slot); };
        if (reunite::frontdoor::runPicker(games.art, games.slots, options, actions) != reunite::frontdoor::PickerResult::Unavailable)
            return 0;
        why = "its window could not be opened";
    }

    // No window: Nicktoons Unite!'s program straight away, with ReUnite.exe's own arguments.
    std::fprintf(stderr, "[frontdoor] no picker: %s\n", why.c_str());
    std::string error;
    if (startProgram(exeDir / (std::string(kGames[0].program) + kProgramSuffix), arguments, error))
        return 0;
    reunite::frontdoor::showError(error + ".", nullptr);
    return 1;
}
