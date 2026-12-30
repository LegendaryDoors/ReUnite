// Added by ReUnite (2026-12-26): see runtime/ps2_port_message.h.
#include "runtime/ps2_port_message.h"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <utility>

namespace ps2x::message
{
    namespace
    {
        std::mutex g_mutex;
        std::string g_text;
        std::chrono::steady_clock::time_point g_start;
        float g_seconds = 0.0f;
    }

    void show(std::string text, float seconds)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_text = std::move(text);
        g_start = std::chrono::steady_clock::now();
        g_seconds = seconds;
    }

    bool overlayMessage(std::string &text, float &alpha)
    {
        constexpr float kFadeSeconds = 0.5f;
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_text.empty())
            return false;
        const float left = g_seconds - std::chrono::duration<float>(std::chrono::steady_clock::now() - g_start).count();
        if (left <= 0.0f)
            return false;
        text = g_text;
        alpha = std::min(1.0f, left / kFadeSeconds);
        return true;
    }
}
