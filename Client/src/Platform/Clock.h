#pragma once

// High-resolution monotonic clock backed by QueryPerformanceCounter.

#include <Windows.h>

#include <cstdint>

namespace client::platform
{

class Clock
{
public:
    Clock() noexcept
    {
        LARGE_INTEGER frequency{};
        QueryPerformanceFrequency(&frequency);
        m_frequency = frequency.QuadPart;
        m_start = Ticks();
    }

    // Seconds since construction.
    [[nodiscard]] double Seconds() const noexcept
    {
        return static_cast<double>(Ticks() - m_start) / static_cast<double>(m_frequency);
    }

    // Milliseconds since construction (cooldowns, packet timestamps).
    [[nodiscard]] std::uint64_t Milliseconds() const noexcept
    {
        const std::int64_t elapsed = Ticks() - m_start;
        // Split to avoid overflowing elapsed * 1000 on long uptimes.
        return static_cast<std::uint64_t>((elapsed / m_frequency) * 1000 + (elapsed % m_frequency) * 1000 / m_frequency);
    }

private:
    [[nodiscard]] static std::int64_t Ticks() noexcept
    {
        LARGE_INTEGER counter{};
        QueryPerformanceCounter(&counter);
        return counter.QuadPart;
    }

    std::int64_t m_frequency = 1;
    std::int64_t m_start = 0;
};

} // namespace client::platform
