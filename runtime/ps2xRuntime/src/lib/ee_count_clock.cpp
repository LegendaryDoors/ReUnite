// ReUnite (2026-10-23): the EE's COP0 Count register from the host clock.
#include "runtime/ee_count_clock.h"

#include <chrono>

namespace ps2x
{
    EeCountClock::EeCountClock()
    {
        reset();
    }

    int64_t EeCountClock::nowNanoseconds() noexcept
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    uint64_t EeCountClock::ticksFromNanoseconds(int64_t ns) noexcept
    {
        if (ns <= 0)
            return 0u;
        const uint64_t value = static_cast<uint64_t>(ns);
        return (value / 15625u) * 4608u + ((value % 15625u) * 4608u) / 15625u;
    }

    uint32_t EeCountClock::readLocked(int64_t now) const noexcept
    {
        const int64_t counted = (m_paused ? m_pauseStartNs : now) - m_originNs;
        return static_cast<uint32_t>(ticksFromNanoseconds(counted)) + m_bias;
    }

    void EeCountClock::reset() noexcept
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_originNs = nowNanoseconds();
        m_pauseStartNs = m_originNs;
        m_bias = 0u;
        m_paused = false;
    }

    uint32_t EeCountClock::read() const noexcept
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return readLocked(nowNanoseconds());
    }

    void EeCountClock::write(uint32_t value) noexcept
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const int64_t now = nowNanoseconds();
        const int64_t counted = (m_paused ? m_pauseStartNs : now) - m_originNs;
        m_bias = value - static_cast<uint32_t>(ticksFromNanoseconds(counted));
    }

    void EeCountClock::pause() noexcept
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_paused)
            return;
        m_pauseStartNs = nowNanoseconds();
        m_paused = true;
    }

    void EeCountClock::resume() noexcept
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_paused)
            return;
        m_originNs += nowNanoseconds() - m_pauseStartNs;
        m_paused = false;
    }

    bool EeCountClock::paused() const noexcept
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_paused;
    }
}
