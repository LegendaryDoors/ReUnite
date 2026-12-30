// ReUnite, GPL-3.0. See game_process.h.
#include "frontdoor/game_process.h"

#include <cstdio>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <spawn.h>
#include <unistd.h>
extern char **environ;
#endif

namespace reunite::frontdoor
{
    namespace
    {
        // One argument as CommandLineToArgvW / the CRT read it back: quoted, backslashes doubled before a quote. The
        // rules only concern ASCII characters, so a UTF-8 string is quoted the same way as its UTF-16 form.
        template <typename String>
        void appendQuoted(String &line, const String &argument)
        {
            using Char = typename String::value_type;
            line += Char('"');
            size_t backslashes = 0;
            for (const Char c : argument)
            {
                if (c == Char('\\'))
                {
                    ++backslashes;
                    continue;
                }
                if (c == Char('"'))
                    line.append(backslashes * 2 + 1, Char('\\'));
                else
                    line.append(backslashes, Char('\\'));
                backslashes = 0;
                line += c;
            }
            line.append(backslashes * 2, Char('\\'));
            line += Char('"');
        }

        std::string utf8(const std::filesystem::path &path)
        {
            const std::u8string text = path.u8string();
            return std::string(text.begin(), text.end());
        }

#if defined(_WIN32)
        std::wstring widen(const std::string &text)
        {
            if (text.empty())
                return {};
            const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
            std::wstring wide(static_cast<size_t>(length), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
            return wide;
        }
#endif
    }

    std::string commandLine(const std::filesystem::path &exe, const std::vector<std::string> &arguments)
    {
        std::string line;
        appendQuoted(line, utf8(exe));
        for (const std::string &argument : arguments)
        {
            line += ' ';
            appendQuoted(line, argument);
        }
        return line;
    }

    bool startProgram(const std::filesystem::path &exe, const std::vector<std::string> &arguments, std::string &error)
    {
#if defined(_WIN32)
        std::wstring line;
        appendQuoted(line, exe.wstring());
        for (const std::string &argument : arguments)
        {
            line += L' ';
            appendQuoted(line, widen(argument));
        }
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        const std::wstring folder = exe.parent_path().wstring();
        if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(), &startup,
                            &process))
        {
            error = "Windows could not start " + utf8(exe.filename()) + " (error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        // The game's window comes up after the front door's has closed: let it take the foreground (the front door has
        // it, the player chose the game in it).
        AllowSetForegroundWindow(process.dwProcessId);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return true;
#else
        std::vector<std::string> owned{exe.string()};
        owned.insert(owned.end(), arguments.begin(), arguments.end());
        std::vector<char *> argv;
        for (std::string &argument : owned)
            argv.push_back(argument.data());
        argv.push_back(nullptr);
        pid_t pid = 0;
        if (posix_spawn(&pid, owned[0].c_str(), nullptr, nullptr, argv.data(), environ) != 0)
        {
            error = "could not start " + exe.filename().string();
            return false;
        }
        return true;
#endif
    }

    void showError(const std::string &text, void *owner)
    {
        std::fprintf(stderr, "[frontdoor] %s\n", text.c_str());
#if defined(_WIN32)
        MessageBoxW(static_cast<HWND>(owner), widen(text).c_str(), L"ReUnite", MB_OK | MB_ICONERROR);
#else
        (void)owner;
#endif
    }
}
