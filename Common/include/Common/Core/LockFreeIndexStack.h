#pragma once

// Fixed-capacity lock-free LIFO of indices [0, capacity) - the backbone of the server's
// session and send-buffer pools (Treiber stack; zero heap allocation after Init).
//
// ABA protection: the head word packs {tag:32 | index:32}; the tag increments on every
// successful push/pop, so a stale CAS can never succeed.

#include <atomic>
#include <cstdint>
#include <memory>

namespace core
{

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // padding from alignas is intentional (false-sharing guard)
#endif

class LockFreeIndexStack
{
public:
    static constexpr std::uint32_t kNil = 0xFFFFFFFFu;

    LockFreeIndexStack() = default;
    LockFreeIndexStack(const LockFreeIndexStack&) = delete;
    LockFreeIndexStack& operator=(const LockFreeIndexStack&) = delete;

    // NOT thread-safe: call before sharing. Fills the stack with every index (0 pops first).
    void Init(std::uint32_t capacity)
    {
        m_capacity = capacity;
        m_next = std::make_unique<std::atomic<std::uint32_t>[]>(capacity);
        for (std::uint32_t i = 0; i < capacity; ++i)
        {
            m_next[i].store(i + 1 < capacity ? i + 1 : kNil, std::memory_order_relaxed);
        }
        m_head.store(Pack(capacity > 0 ? 0 : kNil, 0), std::memory_order_relaxed);
        m_size.store(capacity, std::memory_order_relaxed);
    }

    [[nodiscard]] bool Pop(std::uint32_t& outIndex) noexcept
    {
        std::uint64_t head = m_head.load(std::memory_order_acquire);
        for (;;)
        {
            const std::uint32_t index = IndexOf(head);
            if (index == kNil)
            {
                return false;
            }
            const std::uint32_t next = m_next[index].load(std::memory_order_relaxed);
            if (m_head.compare_exchange_weak(head, Pack(next, TagOf(head) + 1), std::memory_order_acq_rel,
                                             std::memory_order_acquire))
            {
                m_size.fetch_sub(1, std::memory_order_relaxed);
                outIndex = index;
                return true;
            }
        }
    }

    void Push(std::uint32_t index) noexcept
    {
        std::uint64_t head = m_head.load(std::memory_order_relaxed);
        for (;;)
        {
            m_next[index].store(IndexOf(head), std::memory_order_relaxed);
            if (m_head.compare_exchange_weak(head, Pack(index, TagOf(head) + 1), std::memory_order_release,
                                             std::memory_order_relaxed))
            {
                m_size.fetch_add(1, std::memory_order_relaxed);
                return;
            }
        }
    }

    [[nodiscard]] std::uint32_t SizeApprox() const noexcept { return m_size.load(std::memory_order_relaxed); }
    [[nodiscard]] std::uint32_t Capacity() const noexcept { return m_capacity; }

private:
    [[nodiscard]] static constexpr std::uint64_t Pack(std::uint32_t index, std::uint32_t tag) noexcept
    {
        return (static_cast<std::uint64_t>(tag) << 32) | index;
    }
    [[nodiscard]] static constexpr std::uint32_t IndexOf(std::uint64_t word) noexcept
    {
        return static_cast<std::uint32_t>(word);
    }
    [[nodiscard]] static constexpr std::uint32_t TagOf(std::uint64_t word) noexcept
    {
        return static_cast<std::uint32_t>(word >> 32);
    }

    std::uint32_t m_capacity = 0;
    std::unique_ptr<std::atomic<std::uint32_t>[]> m_next;
    alignas(64) std::atomic<std::uint64_t> m_head{Pack(kNil, 0)};
    alignas(64) std::atomic<std::uint32_t> m_size{0};
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace core
