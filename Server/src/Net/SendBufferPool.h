#pragma once

// Pre-allocated slabs of kMaxPacketSize bytes. Acquire/Release are lock-free, so sending a
// packet never touches the heap.

#include "Common/Core/LockFreeIndexStack.h"
#include "Common/Net/Protocol.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace server::network
{

class SendBufferPool
{
public:
    void Init(std::uint32_t count)
    {
        m_storage = std::make_unique<std::byte[]>(static_cast<std::size_t>(count) * ::net::kMaxPacketSize);
        m_free.Init(count);
    }

    [[nodiscard]] bool Acquire(std::uint32_t& outIndex) noexcept { return m_free.Pop(outIndex); }
    void Release(std::uint32_t index) noexcept { m_free.Push(index); }

    [[nodiscard]] std::byte* Data(std::uint32_t index) noexcept
    {
        return m_storage.get() + static_cast<std::size_t>(index) * ::net::kMaxPacketSize;
    }

    [[nodiscard]] std::uint32_t FreeCount() const noexcept { return m_free.SizeApprox(); }
    [[nodiscard]] std::uint32_t Capacity() const noexcept { return m_free.Capacity(); }

private:
    std::unique_ptr<std::byte[]> m_storage;
    core::LockFreeIndexStack m_free;
};

} // namespace server::network
