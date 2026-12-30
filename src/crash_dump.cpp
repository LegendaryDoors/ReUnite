// ReUnite, GPL-3.0. See crash_dump.h.
#include "crash_dump.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <string>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <io.h>
#endif

namespace reunite::crashdump
{
#if defined(_WIN32)
    namespace
    {
        // Set once by installFromEnvironment. The crash path below allocates nothing of its own (the heap may be what
        // broke): the dump's path is put together in fixed buffers.
        wchar_t g_prefix[MAX_PATH * 2] = L""; // <folder>\<name>
        wchar_t g_folder[MAX_PATH * 2] = L"";
        MINIDUMP_TYPE g_type = MiniDumpNormal;
        HANDLE g_log = INVALID_HANDLE_VALUE; // stderr's file or pipe, for the "[crash]" line
        HANDLE g_request = nullptr;          // auto-reset: a crashed thread wants its dump
        HANDLE g_done = nullptr;             // manual-reset: the dump is written (or could not be)
        EXCEPTION_POINTERS *g_exception = nullptr;
        DWORD g_threadId = 0;
        std::atomic<bool> g_taken{false};
        LPTOP_LEVEL_EXCEPTION_FILTER g_previous = nullptr;

        void writeLog(const char *text)
        {
            DWORD written = 0;
            if (g_log != INVALID_HANDLE_VALUE)
                WriteFile(g_log, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
        }

        // "pcsx2gs.dll+0x165b8d": the module holding `address` and the offset in it, for llvm-symbolizer or a debugger.
        void describeAddress(const void *address, char *text, size_t size)
        {
            HMODULE module = nullptr;
            char path[MAX_PATH] = "";
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   static_cast<LPCSTR>(address), &module) &&
                GetModuleFileNameA(module, path, MAX_PATH))
            {
                const char *name = std::strrchr(path, '\\');
                std::snprintf(text, size, "%s+0x%llx", name ? name + 1 : path,
                              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(address) -
                                                              reinterpret_cast<uintptr_t>(module)));
            }
            else
                std::snprintf(text, size, "0x%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(address)));
        }

        // The thread that writes the dump: it waits from the start, so it needs no stack, heap or loader work of the
        // crashed thread's to begin.
        DWORD WINAPI writeDumps(void *)
        {
            WaitForSingleObject(g_request, INFINITE);
            SYSTEMTIME now{};
            GetLocalTime(&now);
            wchar_t path[MAX_PATH * 2 + 32];
            std::swprintf(path, std::size(path), L"%ls-%04u%02u%02u-%02u%02u%02u.dmp", g_prefix, now.wYear, now.wMonth,
                          now.wDay, now.wHour, now.wMinute, now.wSecond);
            CreateDirectoryW(g_folder, nullptr);
            const HANDLE file =
                CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            BOOL written = FALSE;
            DWORD error = 0;
            if (file != INVALID_HANDLE_VALUE)
            {
                MINIDUMP_EXCEPTION_INFORMATION info{g_threadId, g_exception, FALSE};
                written = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, g_type, &info, nullptr,
                                            nullptr);
                error = written ? 0 : GetLastError();
                CloseHandle(file);
            }
            else
                error = GetLastError();

            char where[MAX_PATH + 32];
            describeAddress(g_exception->ExceptionRecord->ExceptionAddress, where, sizeof(where));
            char pathUtf8[MAX_PATH * 4];
            if (!WideCharToMultiByte(CP_UTF8, 0, path, -1, pathUtf8, sizeof(pathUtf8), nullptr, nullptr))
                pathUtf8[0] = '\0';
            char line[sizeof(where) + sizeof(pathUtf8) + 128];
            if (written)
                std::snprintf(line, sizeof(line), "[crash] exception 0x%08lx at %s on thread %lu: dump written to %s\n",
                              g_exception->ExceptionRecord->ExceptionCode, where, g_threadId, pathUtf8);
            else
                std::snprintf(line, sizeof(line), "[crash] exception 0x%08lx at %s on thread %lu: no dump (%s, error %lu)\n",
                              g_exception->ExceptionRecord->ExceptionCode, where, g_threadId, pathUtf8, error);
            writeLog(line);
            SetEvent(g_done);
            return 0;
        }

        LONG WINAPI onUnhandledException(EXCEPTION_POINTERS *exception)
        {
            if (g_taken.exchange(true))
            {
                // Another thread crashed first and its dump is being written: let it finish before this one ends the
                // process.
                WaitForSingleObject(g_done, 120000);
                return EXCEPTION_CONTINUE_SEARCH;
            }
            g_exception = exception;
            g_threadId = GetCurrentThreadId();
            SetEvent(g_request);
            WaitForSingleObject(g_done, 120000);
            return g_previous ? g_previous(exception) : EXCEPTION_CONTINUE_SEARCH;
        }
    }

    void installFromEnvironment(const std::filesystem::path &folder, std::string_view name)
    {
        const char *value = std::getenv("REUNITE_CRASH_DUMP");
        if (!value || !*value || std::string_view(value) == "0")
            return;
        const bool full = std::string_view(value) == "full";
        g_type = static_cast<MINIDUMP_TYPE>(
            full ? MiniDumpWithFullMemory | MiniDumpWithFullMemoryInfo | MiniDumpWithHandleData | MiniDumpWithThreadInfo |
                       MiniDumpWithUnloadedModules
                 : MiniDumpWithDataSegs | MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithFullMemoryInfo |
                       MiniDumpWithHandleData | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
        const std::wstring folderText = folder.wstring();
        const std::wstring prefix = (folder / std::filesystem::path(std::string(name))).wstring();
        if (folderText.size() >= std::size(g_folder) || prefix.size() >= std::size(g_prefix))
        {
            std::fprintf(stderr, "[crash] no dumps: the data folder's path is too long\n");
            return;
        }
        std::wcscpy(g_folder, folderText.c_str());
        std::wcscpy(g_prefix, prefix.c_str());
        const intptr_t log = _get_osfhandle(_fileno(stderr)); // -1 or -2 when stderr goes nowhere
        g_log = log < 0 ? INVALID_HANDLE_VALUE : reinterpret_cast<HANDLE>(log);
        g_request = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        g_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        const HANDLE thread = g_request && g_done ? CreateThread(nullptr, 256 * 1024, writeDumps, nullptr, 0, nullptr)
                                                  : nullptr;
        if (!thread)
        {
            std::fprintf(stderr, "[crash] no dumps: the writer thread could not start (error %lu)\n", GetLastError());
            return;
        }
        CloseHandle(thread);
        g_previous = SetUnhandledExceptionFilter(onUnhandledException);
        std::fprintf(stderr, "[crash] a crash writes a dump (%s) into %s\n",
                     full ? "all memory" : "stacks, the memory they point at, modules' data", folder.string().c_str());
    }
#else
    void installFromEnvironment(const std::filesystem::path &, std::string_view)
    {
    }
#endif

    void crashForTest()
    {
        std::thread(
            []
            {
                volatile std::uintptr_t address = 0x10;
                *reinterpret_cast<volatile int *>(address) = 1;
            })
            .detach();
    }
}
