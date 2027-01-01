// Calls into the game from a hook of one of its functions, one after another. Any of the game's functions can switch the EE
// thread away in the middle; a hook that calls one and waits for it on the host's stack is then left half done. In a chain
// each call returns to the hooked function's own address instead: the hook runs again from its start, sees that it was
// resumed, and goes on with the next step, whatever happened in between.
//
//   void hook(rdram, ctx, runtime)
//   {
//       if (!chain.resumed(ctx))            // a call by the game
//           chain.begin(ctx);               // keeps its arguments and return address
//       if (chain.step == 0u) { ...; chain.call(ctx, kFirst); return; }
//       if (chain.step == 1u) { ...; chain.call(ctx, kSecond); return; }
//       chain.end(ctx);                     // the game's arguments and return address again
//       ctx->pc = kHooked; g_hooked(rdram, ctx, runtime);
//   }
#pragma once

#include "ps2_runtime.h"

#include <cstdint>

namespace reunite::guest
{
    // Register `reg` as lw and addiu leave it: sign-extended.
    inline void setArgument(R5900Context *ctx, int reg, uint32_t value)
    {
        ctx->r[reg] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(value)));
    }

    // The hooked function returns `value` without running.
    inline void returnWord(R5900Context *ctx, uint32_t value)
    {
        setArgument(ctx, 2, value);
        ctx->pc = getRegU32(ctx, 31);
    }

    struct Chain
    {
        uint32_t self; // the hooked function
        bool running = false;
        uint32_t step = 0u; // calls made
        __m128i argument[4]{};
        float number[4]{}; // f12-f15
        uint32_t returnTo = 0u;

        void begin(const R5900Context *ctx)
        {
            running = true;
            step = 0u;
            for (int i = 0; i < 4; ++i)
            {
                argument[i] = ctx->r[4 + i];
                number[i] = ctx->f[12 + i];
            }
            returnTo = getRegU32(ctx, 31);
        }

        // One of the chain's calls has just returned.
        [[nodiscard]] bool resumed(const R5900Context *ctx) const { return running && getRegU32(ctx, 31) == self; }

        // What the hooked function was called with (a0-a3).
        [[nodiscard]] uint32_t given(int i) const { return static_cast<uint32_t>(_mm_cvtsi128_si32(argument[i])); }

        // The next call: the thread goes on at `function` and comes back to the hook. Return at once after it.
        void call(R5900Context *ctx, uint32_t function)
        {
            ++step;
            setArgument(ctx, 31, self);
            ctx->pc = function;
        }

        void end(R5900Context *ctx)
        {
            running = false;
            for (int i = 0; i < 4; ++i)
            {
                ctx->r[4 + i] = argument[i];
                ctx->f[12 + i] = number[i];
            }
            setArgument(ctx, 31, returnTo);
        }
    };
}
