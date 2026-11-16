#pragma once

// Bounded lock-free MPMC queue (Dmitry Vyukov's array design).
//
// Each cell carries a sequence number that encodes whose turn it is (producer or consumer),
// so producers and consumers only CAS their own position counter and never block each other.
// Zero heap allocation after construction. Capacity must be a power of two.
//
// Used by the server: many IOCP workers push network events, one GameRoom thread pops.

#include <atomic>
#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

namespace core
{

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // padding from alignas is intentional (false-sharing guard)
#endif

template <typename T, std::size_t Capacity>
class BoundedMpmcQueue
{
    static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");
    static_assert(std::is_nothrow_move_assignable_v<T>, "T must be nothrow move assignable");

public:
    BoundedMpmcQueue() : m_cells(std::make_unique<Cell[]>(Capacity))
    {
        for (std::size_t i = 0; i < Capacity; ++i)
        {
            m_cells[i].sequence.store(i, std::memory_order_relaxed);
        }
    }
    BoundedMpmcQueue(const BoundedMpmcQueue&) = delete;
    BoundedMpmcQueue& operator=(const BoundedMpmcQueue&) = delete;

    // Returns false when full (the caller decides whether to retry or drop).
    template <typename U>
    [[nodiscard]] bool TryPush(U&& value) noexcept
    {
        std::size_t pos = m_enqueuePos.load(std::memory_order_relaxed);
        for (;;)
        {
            Cell& cell = m_cells[pos & kMask];
            const std::size_t seq = cell.sequence.load(std::memory_order_acquire);
            const auto diff = static_cast<std::ptrdiff_t>(seq) - static_cast<std::ptrdiff_t>(pos);
            if (diff == 0)
            {
                if (m_enqueuePos.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed))
                {
                    cell.value = std::forward<U>(value);
                    cell.sequence.store(pos + 1, std::memory_order_release); // publish to consumers
                    return true;
                }
            }
            else if (diff < 0)
            {
                return false; // full: the cell has not been released by a consumer yet
            }
            else
            {
                pos = m_enqueuePos.load(std::memory_order_relaxed);
            }
        }
    }

    // Returns false when empty.
    [[nodiscard]] bool TryPop(T& out) noexcept
    {
        std::size_t pos = m_dequeuePos.load(std::memory_order_relaxed);
        for (;;)
        {
            Cell& cell = m_cells[pos & kMask];
            const std::size_t seq = cell.sequence.load(std::memory_order_acquire);
            const auto diff = static_cast<std::ptrdiff_t>(seq) - static_cast<std::ptrdiff_t>(pos + 1);
            if (diff == 0)
            {
                if (m_dequeuePos.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed))
                {
                    out = std::move(cell.value);
                    cell.sequence.store(pos + Capacity, std::memory_order_release); // free for the next lap
                    return true;
                }
            }
            else if (diff < 0)
            {
                return false; // empty
            }
            else
            {
                pos = m_dequeuePos.load(std::memory_order_relaxed);
            }
        }
    }

    [[nodiscard]] static constexpr std::size_t GetCapacity() noexcept { return Capacity; }

private:
    static constexpr std::size_t kMask = Capacity - 1;

    struct Cell
    {
        std::atomic<std::size_t> sequence{0};
        T value{};
    };

    alignas(64) std::atomic<std::size_t> m_enqueuePos{0};
    alignas(64) std::atomic<std::size_t> m_dequeuePos{0};
    std::unique_ptr<Cell[]> m_cells;
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace core
