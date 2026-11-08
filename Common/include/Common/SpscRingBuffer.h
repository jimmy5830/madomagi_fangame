#pragma once

// Bounded, wait-free single-producer / single-consumer ring buffer.
//
// Used to hand packets from the network thread to the game/render thread without locks.
// - Exactly ONE thread may call TryPush, exactly ONE (other) thread may call TryPop.
// - Head/tail are monotonically increasing counters; index = counter & (Capacity - 1).
// - Each side caches the other side's counter to avoid touching the shared cache line
//   on every call (only re-read when the cached value says "full"/"empty").

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace core
{

inline constexpr std::size_t kCacheLineSize = 64;

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // padding from alignas is intentional (false-sharing guard)
#endif

template <typename T, std::size_t Capacity>
class SpscRingBuffer
{
    static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");
    static_assert(std::is_nothrow_default_constructible_v<T>, "T must be nothrow default constructible");
    static_assert(std::is_nothrow_move_assignable_v<T>, "T must be nothrow move assignable");

public:
    SpscRingBuffer() = default;
    SpscRingBuffer(const SpscRingBuffer&) = delete;
    SpscRingBuffer& operator=(const SpscRingBuffer&) = delete;

    // Producer thread only.
    template <typename U>
    [[nodiscard]] bool TryPush(U&& value) noexcept(std::is_nothrow_assignable_v<T&, U&&>)
    {
        const std::size_t tail = m_tail.load(std::memory_order_relaxed);
        if (tail - m_cachedHead == Capacity)
        {
            m_cachedHead = m_head.load(std::memory_order_acquire);
            if (tail - m_cachedHead == Capacity)
            {
                return false; // full
            }
        }

        m_buffer[tail & kMask] = std::forward<U>(value);
        m_tail.store(tail + 1, std::memory_order_release); // publish the slot
        return true;
    }

    // Consumer thread only.
    [[nodiscard]] bool TryPop(T& out) noexcept
    {
        const std::size_t head = m_head.load(std::memory_order_relaxed);
        if (head == m_cachedTail)
        {
            m_cachedTail = m_tail.load(std::memory_order_acquire);
            if (head == m_cachedTail)
            {
                return false; // empty
            }
        }

        out = std::move(m_buffer[head & kMask]);
        m_head.store(head + 1, std::memory_order_release); // release the slot to the producer
        return true;
    }

    // Approximate; exact only when called from a quiescent state.
    [[nodiscard]] std::size_t SizeApprox() const noexcept
    {
        return m_tail.load(std::memory_order_acquire) - m_head.load(std::memory_order_acquire);
    }

    [[nodiscard]] static constexpr std::size_t GetCapacity() noexcept { return Capacity; }

private:
    static constexpr std::size_t kMask = Capacity - 1;

    // Consumer-owned line.
    alignas(kCacheLineSize) std::atomic<std::size_t> m_head{0};
    std::size_t m_cachedTail = 0;

    // Producer-owned line.
    alignas(kCacheLineSize) std::atomic<std::size_t> m_tail{0};
    std::size_t m_cachedHead = 0;

    alignas(kCacheLineSize) std::array<T, Capacity> m_buffer{};
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace core
