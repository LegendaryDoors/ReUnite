// ReUnite, GPL-3.0. See sdk_bindings.h. The mechanism (a trampoline that returns to $ra around a runtime handler,
// handlers resolved by name through the runtime's call lists) follows urban-reign-recomp's src/urban/hle_bindings.cpp
// (GPL-3.0; CREDITS.md). Each game's table is its own (games/<game>/src/hle_bindings.cpp).
#include "sdk_bindings.h"

#include "ps2_runtime.h"
#include "ps2_runtime_calls.h"
#include "ps2_stubs.h"
#include "ps2_syscalls.h"

#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <unordered_map>

namespace reunite
{
    namespace
    {
        std::span<const HleBinding> g_bindings;
        bool g_logCalls = false;

        const HleBinding *bindingAt(uint32_t address)
        {
            for (const HleBinding &binding : g_bindings)
            {
                if (binding.address == address)
                    return &binding;
            }
            return nullptr;
        }

        // The generated stub's shape: return to $ra unless the handler changes pc (a blocking RPC call transfers to
        // the scheduler and resumes here). pc still names the SDK function on entry, which the log uses.
        template <PS2Runtime::RecompiledFunction Handler>
        void hleTrampoline(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const HleBinding *binding = g_logCalls ? bindingAt(ctx->pc) : nullptr;
            if (binding)
            {
                std::fprintf(stderr, "[hle] %.*s(0x%x, 0x%x, 0x%x, 0x%x) ra=0x%x\n", static_cast<int>(binding->name.size()),
                             binding->name.data(), getRegU32(ctx, 4), getRegU32(ctx, 5), getRegU32(ctx, 6), getRegU32(ctx, 7),
                             getRegU32(ctx, 31));
            }
            ctx->pc = getRegU32(ctx, 31);
            Handler(rdram, ctx, runtime);
            if (binding)
            {
                std::fprintf(stderr, "[hle]   -> 0x%x\n", getRegU32(ctx, 2));
            }
        }

        using HandlerMap = std::unordered_map<std::string_view, PS2Runtime::RecompiledFunction>;

        const HandlerMap &syscallHandlers()
        {
            static const HandlerMap handlers = {
#define REUNITE_SYSCALL_ENTRY(name) {#name, &hleTrampoline<&ps2_syscalls::name>},
                PS2_SYSCALL_LIST(REUNITE_SYSCALL_ENTRY)
#undef REUNITE_SYSCALL_ENTRY
            };
            return handlers;
        }

        const HandlerMap &stubHandlers()
        {
            static const HandlerMap handlers = {
#define REUNITE_STUB_ENTRY(name) {#name, &hleTrampoline<&ps2_stubs::name>},
                PS2_STUB_LIST(REUNITE_STUB_ENTRY)
#undef REUNITE_STUB_ENTRY
            };
            return handlers;
        }

        // The recompiler's resolution order: the syscall list, then the stubs.
        PS2Runtime::RecompiledFunction resolveHandler(std::string_view name, std::string &resolvedName)
        {
            if (const std::string_view syscall = ps2_runtime_calls::resolveSyscallName(name); !syscall.empty())
            {
                resolvedName = "ps2_syscalls::" + std::string(syscall);
                return syscallHandlers().at(syscall);
            }
            if (const std::string_view stub = ps2_runtime_calls::resolveStubName(name); !stub.empty())
            {
                resolvedName = "ps2_stubs::" + std::string(stub);
                return stubHandlers().at(stub);
            }
            return nullptr;
        }

        std::set<std::string, std::less<>> skippedByEnvironment()
        {
            std::set<std::string, std::less<>> skipped;
            const char *value = std::getenv("REUNITE_HLE_SKIP");
            std::string_view list = value ? value : "";
            while (!list.empty())
            {
                const size_t comma = list.find(',');
                if (const std::string_view token = list.substr(0, comma); !token.empty())
                    skipped.emplace(token);
                list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
            }
            return skipped;
        }
    }

    bool installHleBindings(PS2Runtime &runtime, std::span<const HleBinding> bindings)
    {
        g_bindings = bindings;
        if (const char *log = std::getenv("REUNITE_HLE_LOG"); log && *log == '1')
            g_logCalls = true;
        const auto skipped = skippedByEnvironment();
        size_t bound = 0;
        bool ok = true;
        for (const HleBinding &binding : bindings)
        {
            if (skipped.count(binding.name))
            {
                std::fprintf(stderr, "[hle] %.*s left recompiled (REUNITE_HLE_SKIP)\n", static_cast<int>(binding.name.size()),
                             binding.name.data());
                continue;
            }
            std::string resolvedName;
            const PS2Runtime::RecompiledFunction handler = resolveHandler(binding.handler, resolvedName);
            if (!handler)
            {
                std::fprintf(stderr, "[hle] no runtime handler named %.*s (for %.*s)\n", static_cast<int>(binding.handler.size()),
                             binding.handler.data(), static_cast<int>(binding.name.size()), binding.name.data());
                ok = false;
                continue;
            }
            if (!runtime.hasFunction(binding.address))
            {
                std::fprintf(stderr, "[hle] no recompiled function at 0x%08x (%.*s): the binding table is stale\n", binding.address,
                             static_cast<int>(binding.name.size()), binding.name.data());
                ok = false;
                continue;
            }
            if (!runtime.replaceFunction(binding.address, handler))
            {
                ok = false;
                continue;
            }
            if (g_logCalls)
            {
                std::fprintf(stderr, "[hle] 0x%08x %.*s -> %s\n", binding.address, static_cast<int>(binding.name.size()),
                             binding.name.data(), resolvedName.c_str());
            }
            ++bound;
        }
        std::fprintf(stderr, "[hle] bound %zu SDK functions\n", bound);
        return ok;
    }
}
