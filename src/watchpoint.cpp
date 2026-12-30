// Hardware write watchpoints on guest RAM (ReUnite, GPL-3.0). See watchpoint.h.
#include "watchpoint.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>

namespace reunite::watch
{
    namespace
    {
        std::atomic<unsigned> g_hitsLeft{0};
        std::atomic<uint32_t> g_guestAddress{0};
        uint8_t *g_hostBase = nullptr;
        uint32_t g_bytes = 0;
        PVOID g_handler = nullptr;
        DWORD g_threadId = 0;

        DWORD gameThreadId()
        {
            const DWORD pid = GetCurrentProcessId();
            HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (snapshot == INVALID_HANDLE_VALUE)
                return 0;
            THREADENTRY32 entry{};
            entry.dwSize = sizeof(entry);
            DWORD found = 0;
            for (BOOL ok = Thread32First(snapshot, &entry); ok && !found; ok = Thread32Next(snapshot, &entry))
            {
                if (entry.th32OwnerProcessID != pid)
                    continue;
                HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
                if (!thread)
                    continue;
                PWSTR description = nullptr;
                if (SUCCEEDED(GetThreadDescription(thread, &description)) && description)
                {
                    if (std::wcscmp(description, L"GameThread") == 0)
                        found = entry.th32ThreadID;
                    LocalFree(description);
                }
                CloseHandle(thread);
            }
            CloseHandle(snapshot);
            return found;
        }

        std::string symbolOf(DWORD64 address)
        {
            alignas(SYMBOL_INFO) char storage[sizeof(SYMBOL_INFO) + 256]{};
            auto *symbol = reinterpret_cast<SYMBOL_INFO *>(storage);
            symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
            symbol->MaxNameLen = 255;
            DWORD64 displacement = 0;
            if (SymFromAddr(GetCurrentProcess(), address, &displacement, symbol))
                return std::string(symbol->Name) + "+0x" + std::to_string(displacement);
            char text[32];
            std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(address));
            return text;
        }

        LONG CALLBACK onException(EXCEPTION_POINTERS *info)
        {
            if (info->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP)
                return EXCEPTION_CONTINUE_SEARCH;
            CONTEXT *context = info->ContextRecord;
            const DWORD64 which = context->Dr6 & 0xFu;
            if (which == 0u)
                return EXCEPTION_CONTINUE_SEARCH;
            context->Dr6 = 0;
            // The trap comes after the write: the new bytes are in memory.
            const uint32_t guest = g_guestAddress.load(std::memory_order_relaxed);
            std::string bytes;
            for (uint32_t i = 0; i < g_bytes && i < 32u; ++i)
            {
                char text[4];
                std::snprintf(text, sizeof(text), "%02x", g_hostBase[guest + i]);
                bytes += text;
                if (i % 4u == 3u)
                    bytes += ' ';
            }
            // The call stack: the recompiled functions are named after their guest address.
            void *frames[24];
            const USHORT count = RtlCaptureStackBackTrace(0, 24, frames, nullptr);
            std::string stack;
            for (USHORT i = 0; i < count; ++i)
            {
                const std::string name = symbolOf(reinterpret_cast<DWORD64>(frames[i]));
                if (name.find("onException") != std::string::npos || name.find("RtlDispatchException") != std::string::npos ||
                    name.find("KiUserException") != std::string::npos || name.find("RtlpCallVectoredHandlers") != std::string::npos)
                    continue;
                stack += (stack.empty() ? "" : " < ") + name;
            }
            std::fprintf(stderr, "[watch] write to %08x by %s: now %s\n[watch]   stack: %s\n", guest, symbolOf(context->Rip).c_str(),
                         bytes.c_str(), stack.c_str());
            if (g_hitsLeft.fetch_sub(1u) <= 1u)
                context->Dr7 = 0; // done: the debug registers of this thread are released on continue
            return EXCEPTION_CONTINUE_EXECUTION;
        }

        bool applyDebugRegisters(DWORD threadId, uint8_t *hostAddress, uint32_t bytes)
        {
            HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, threadId);
            if (!thread)
                return false;
            bool ok = false;
            if (SuspendThread(thread) != static_cast<DWORD>(-1))
            {
                CONTEXT context{};
                context.ContextFlags = CONTEXT_DEBUG_REGISTERS;
                if (GetThreadContext(thread, &context))
                {
                    DWORD64 dr7 = 0;
                    DWORD64 *slots[4] = {&context.Dr0, &context.Dr1, &context.Dr2, &context.Dr3};
                    uint32_t offset = 0;
                    for (int slot = 0; slot < 4 && offset < bytes; ++slot)
                    {
                        // 8-byte, 8-aligned chunks (LEN = 10b); a 4-byte range on a 4-aligned address uses LEN = 11b.
                        uint8_t *at = hostAddress + offset;
                        uint32_t remaining = bytes - offset;
                        uint32_t len = 8u;
                        if ((reinterpret_cast<uintptr_t>(at) & 7u) != 0u || remaining < 8u)
                            len = 4u;
                        if ((reinterpret_cast<uintptr_t>(at) & 3u) != 0u || remaining < 4u)
                            len = remaining >= 2u && (reinterpret_cast<uintptr_t>(at) & 1u) == 0u ? 2u : 1u;
                        *slots[slot] = reinterpret_cast<DWORD64>(at);
                        const DWORD64 lenBits = len == 8u ? 2u : len == 4u ? 3u : len == 2u ? 1u : 0u;
                        dr7 |= (1ull << (slot * 2));                       // local enable
                        dr7 |= (1ull << (16 + slot * 4));                  // RW = 01: break on data writes
                        dr7 |= (lenBits << (18 + slot * 4));
                        offset += len;
                    }
                    context.Dr6 = 0;
                    context.Dr7 = dr7;
                    ok = SetThreadContext(thread, &context) != 0;
                    if (ok && offset < bytes)
                        std::fprintf(stderr, "[watch] only the first %u of %u bytes fit the four debug registers\n", offset, bytes);
                }
                ResumeThread(thread);
            }
            CloseHandle(thread);
            return ok;
        }
    }

    bool set(uint32_t guestAddress, uint32_t bytes, unsigned hits, uint8_t *hostBase)
    {
        static bool symbols = []
        {
            SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
            SymInitialize(GetCurrentProcess(), nullptr, TRUE);
            return true;
        }();
        (void)symbols;
        if (!hostBase || bytes == 0u)
            return false;
        g_threadId = gameThreadId();
        if (g_threadId == 0)
        {
            std::fprintf(stderr, "[watch] no GameThread\n");
            return false;
        }
        g_hostBase = hostBase;
        g_bytes = bytes > 32u ? 32u : bytes;
        g_guestAddress.store(guestAddress, std::memory_order_relaxed);
        g_hitsLeft.store(hits == 0u ? 1u : hits, std::memory_order_relaxed);
        if (!g_handler)
            g_handler = AddVectoredExceptionHandler(1, onException);
        const bool ok = applyDebugRegisters(g_threadId, hostBase + guestAddress, g_bytes);
        std::fprintf(stderr, "[watch] %s %u bytes at %08x on GameThread (%u hits)\n", ok ? "watching" : "failed to watch", g_bytes, guestAddress, hits);
        return ok;
    }

    void clear()
    {
        if (g_threadId)
            applyDebugRegisters(g_threadId, nullptr, 0);
    }
}
#else
namespace reunite::watch
{
    bool set(uint32_t, uint32_t, unsigned, uint8_t *) { return false; }
    void clear() {}
}
#endif
