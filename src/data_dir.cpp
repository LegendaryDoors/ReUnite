// ReUnite, GPL-3.0. See data_dir.h.
#include "data_dir.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace reunite
{
    namespace
    {
        std::filesystem::path fromEnvironment(const char *name)
        {
            const char *value = std::getenv(name);
            return (value && *value) ? std::filesystem::path(value) : std::filesystem::path();
        }

        // The per-user folder for an install that cannot be written.
        std::filesystem::path userDataRoot()
        {
#if defined(_WIN32)
            if (std::filesystem::path local = fromEnvironment("LOCALAPPDATA"); !local.empty())
                return local / "ReUnite";
#else
            if (std::filesystem::path xdg = fromEnvironment("XDG_DATA_HOME"); !xdg.empty())
                return xdg / "ReUnite";
            if (std::filesystem::path home = fromEnvironment("HOME"); !home.empty())
                return home / ".local" / "share" / "ReUnite";
#endif
            return {};
        }

        // True when files can be created in `folder` (made if missing): a test file is written and removed.
        bool writable(const std::filesystem::path &folder)
        {
            std::error_code error;
            std::filesystem::create_directories(folder, error);
            if (error || !std::filesystem::is_directory(folder, error))
                return false;
            const std::filesystem::path probe = folder / ".reunite-write-test";
            std::FILE *file = nullptr;
#if defined(_WIN32)
            file = _wfopen(probe.c_str(), L"wb");
#else
            file = std::fopen(probe.c_str(), "wb");
#endif
            if (!file)
                return false;
            const bool written = std::fputc('x', file) != EOF;
            const bool closed = std::fclose(file) == 0;
            std::filesystem::remove(probe, error);
            return written && closed;
        }
    }

    std::filesystem::path executableDirectory()
    {
#if defined(_WIN32)
        std::wstring buffer(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
            if (length == 0)
                break;
            if (length < buffer.size())
                return std::filesystem::path(buffer.substr(0, length)).parent_path();
            buffer.resize(buffer.size() * 2);
        }
#else
        std::error_code error;
        const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", error);
        if (!error && !self.empty())
            return self.parent_path();
#endif
        return std::filesystem::current_path();
    }

    std::filesystem::path gameDataDirectory(const std::filesystem::path &installDir, std::string_view game)
    {
        if (std::filesystem::path chosen = fromEnvironment("REUNITE_DATA_DIR"); !chosen.empty())
        {
            std::error_code error;
            std::filesystem::create_directories(chosen, error);
            return chosen;
        }
        const std::filesystem::path beside = installDir / std::string(game);
        if (writable(beside))
            return beside;
        if (const std::filesystem::path root = userDataRoot(); !root.empty())
        {
            const std::filesystem::path user = root / std::string(game);
            if (writable(user))
                return user;
        }
        return beside;
    }

    std::filesystem::path existingGameDataDirectory(const std::filesystem::path &installDir, std::string_view game)
    {
        std::error_code error;
        if (std::filesystem::path chosen = fromEnvironment("REUNITE_DATA_DIR"); !chosen.empty())
            return std::filesystem::is_directory(chosen, error) ? chosen : std::filesystem::path();
        // The game's own files decide, not the folder: a release ships <install>\<game>\ with its shader cache seed.
        for (const std::filesystem::path &candidate :
             {installDir / std::string(game), userDataRoot().empty() ? std::filesystem::path()
                                                                     : userDataRoot() / std::string(game)})
        {
            if (!candidate.empty() && std::filesystem::is_regular_file(candidate / "config.ini", error))
                return candidate;
        }
        return {};
    }

    void logToFileWhenDetached(const std::filesystem::path &file)
    {
#if defined(_WIN32)
        const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
        if (handle != nullptr && handle != INVALID_HANDLE_VALUE)
            return;
        // Truncated once, then both streams append, so their lines land in order whatever each one buffers.
        if (std::FILE *fresh = _wfopen(file.c_str(), L"w"))
            std::fclose(fresh);
        else
            return;
        if (_wfreopen(file.c_str(), L"a", stderr))
            std::setvbuf(stderr, nullptr, _IONBF, 0);
        if (_wfreopen(file.c_str(), L"a", stdout))
            std::setvbuf(stdout, nullptr, _IONBF, 0);
#else
        (void)file;
#endif
    }

    int copyMissingFiles(const std::filesystem::path &from, const std::filesystem::path &to)
    {
        std::error_code error;
        if (!std::filesystem::is_directory(from, error))
            return 0;
        std::filesystem::create_directories(to, error);
        int copied = 0;
        for (const auto &entry : std::filesystem::directory_iterator(from, error))
        {
            if (!entry.is_regular_file(error))
                continue;
            const std::filesystem::path target = to / entry.path().filename();
            if (std::filesystem::exists(target, error))
                continue;
            if (std::filesystem::copy_file(entry.path(), target, error))
                ++copied;
        }
        return copied;
    }
}
