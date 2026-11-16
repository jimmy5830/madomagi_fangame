#include "Net/Session.h"

#include "Net/NetworkServer.h"

#include <cstring>

namespace server::network
{

void Session::Init(NetworkServer& server, std::uint32_t index) noexcept
{
    m_server = &server;
    m_index = index;
    m_acceptOv.type = IoType::Accept;
    m_acceptOv.owner = this;
    m_recvOv.type = IoType::Recv;
    m_recvOv.owner = this;
    m_sendOv.type = IoType::Send;
    m_sendOv.owner = this;
}

void Session::BeginAccept(SOCKET socket) noexcept
{
    m_socket.store(socket, std::memory_order_release);
    m_id.store(0, std::memory_order_relaxed);
    m_connected.store(false, std::memory_order_relaxed);
    m_pendingOps.store(0, std::memory_order_relaxed);
    m_notified = false;
    m_recvLength = 0;
    std::memset(&m_acceptOv.overlapped, 0, sizeof(OVERLAPPED));
}

void Session::MarkConnected(std::uint32_t id, std::uint32_t remoteIPv4) noexcept
{
    m_remoteIPv4 = remoteIPv4;
    m_id.store(id, std::memory_order_release);
    m_notified = true;
    m_connected.store(true, std::memory_order_release);
}

void Session::Disconnect() noexcept
{
    m_connected.store(false, std::memory_order_release);
    const SOCKET socket = m_socket.exchange(INVALID_SOCKET, std::memory_order_acq_rel);
    if (socket != INVALID_SOCKET)
    {
        // Cancels every outstanding overlapped op on this socket; each completes with an
        // error and goes through OnOperationDone, the last one recycles the session.
        closesocket(socket);
    }
}

// ---------------------------------------------------------------------------
// Recv
// ---------------------------------------------------------------------------
bool Session::PostRecv() noexcept
{
    const SOCKET socket = Socket();
    if (!IsConnected() || socket == INVALID_SOCKET)
    {
        return false;
    }

    std::memset(&m_recvOv.overlapped, 0, sizeof(OVERLAPPED));
    WSABUF buffer{static_cast<ULONG>(m_recvBuffer.size() - m_recvLength),
                  reinterpret_cast<CHAR*>(m_recvBuffer.data() + m_recvLength)};
    DWORD flags = 0;

    AddPendingOp();
    if (WSARecv(socket, &buffer, 1, nullptr, &flags, &m_recvOv.overlapped, nullptr) == SOCKET_ERROR &&
        WSAGetLastError() != WSA_IO_PENDING)
    {
        // Caller still holds its own pending op, so this cannot be the 1 -> 0 transition.
        m_pendingOps.fetch_sub(1, std::memory_order_acq_rel);
        Disconnect();
        return false;
    }
    return true;
}

void Session::OnRecvCompleted(DWORD bytes, bool success) noexcept
{
    if (!success || bytes == 0) // error, abort, or graceful close by peer
    {
        Disconnect();
        return;
    }

    m_recvLength += bytes;

    std::size_t consumed = 0;
    while (IsConnected())
    {
        const std::span<const std::byte> stream(m_recvBuffer.data() + consumed, m_recvLength - consumed);
        ::net::PacketHeader header{};
        const ::net::ParseResult result = ::net::TryParseHeader(stream, header);

        if (result == ::net::ParseResult::NeedMoreData)
        {
            break;
        }
        if (result != ::net::ParseResult::Ok)
        {
            Disconnect(); // malformed stream: never try to resync a TCP stream
            return;
        }

        m_server->m_handler->OnPacket(*this, header, stream.first(header.size));
        consumed += header.size;
    }

    // Keep the partial tail at the front. Buffer is 2x max packet, so a partial packet
    // (< kMaxPacketSize) always leaves room for the next recv.
    if (consumed > 0)
    {
        m_recvLength -= consumed;
        std::memmove(m_recvBuffer.data(), m_recvBuffer.data() + consumed, m_recvLength);
    }

    (void)PostRecv();
}

// ---------------------------------------------------------------------------
// Send
// ---------------------------------------------------------------------------
bool Session::Send(std::span<const std::byte> packet)
{
    if (packet.empty() || packet.size() > ::net::kMaxPacketSize)
    {
        return false;
    }

    std::lock_guard lock(m_sendLock);
    if (!IsConnected())
    {
        return false;
    }
    if (m_sendTail - m_sendHead == kSendQueueCapacity)
    {
        Disconnect(); // client is not draining: kick instead of buffering unboundedly
        return false;
    }

    std::uint32_t slab = 0;
    if (!m_server->m_sendPool.Acquire(slab))
    {
        return false; // global back-pressure; caller may retry next tick
    }

    std::memcpy(m_server->m_sendPool.Data(slab), packet.data(), packet.size());
    m_sendQueue[m_sendTail % kSendQueueCapacity] = {slab, static_cast<std::uint16_t>(packet.size())};
    ++m_sendTail;

    if (!m_sendInFlight)
    {
        m_sendInFlight = true;
        PostSendLocked();
    }
    return true;
}

void Session::PostSendLocked() noexcept
{
    const SOCKET socket = Socket();
    if (socket == INVALID_SOCKET)
    {
        m_sendInFlight = false; // queued slabs are released by Finalize
        return;
    }

    const SendEntry& front = m_sendQueue[m_sendHead % kSendQueueCapacity];
    std::memset(&m_sendOv.overlapped, 0, sizeof(OVERLAPPED));
    WSABUF buffer{static_cast<ULONG>(front.length - m_sendOffset),
                  reinterpret_cast<CHAR*>(m_server->m_sendPool.Data(front.slab) + m_sendOffset)};

    AddPendingOp();
    if (WSASend(socket, &buffer, 1, nullptr, 0, &m_sendOv.overlapped, nullptr) == SOCKET_ERROR &&
        WSAGetLastError() != WSA_IO_PENDING)
    {
        // While connected a recv is outstanding (or the caller is inside a completion), so this
        // never hits zero; Finalize must not run here because we hold m_sendLock.
        m_pendingOps.fetch_sub(1, std::memory_order_acq_rel);
        m_sendInFlight = false;
        Disconnect();
    }
}

void Session::OnSendCompleted(DWORD bytes, bool success) noexcept
{
    std::lock_guard lock(m_sendLock);

    if (!success || bytes == 0)
    {
        m_sendInFlight = false;
        Disconnect();
        return;
    }

    m_sendOffset += bytes;
    const SendEntry front = m_sendQueue[m_sendHead % kSendQueueCapacity];
    if (m_sendOffset < front.length)
    {
        PostSendLocked(); // partial write: send the remainder of the same slab
        return;
    }

    m_server->m_sendPool.Release(front.slab);
    ++m_sendHead;
    m_sendOffset = 0;

    if (m_sendHead != m_sendTail)
    {
        PostSendLocked();
    }
    else
    {
        m_sendInFlight = false;
    }
}

// ---------------------------------------------------------------------------
// Lifetime
// ---------------------------------------------------------------------------
void Session::OnOperationDone() noexcept
{
    const std::int32_t previous = m_pendingOps.fetch_sub(1, std::memory_order_acq_rel);
    if (previous == 1 && !IsConnected())
    {
        Finalize();
    }
}

void Session::Finalize() noexcept
{
    Disconnect(); // ensure the socket is closed (no-op if already)

    if (m_notified)
    {
        m_server->m_handler->OnDisconnected(*this);
    }

    {
        std::lock_guard lock(m_sendLock);
        for (; m_sendHead != m_sendTail; ++m_sendHead)
        {
            m_server->m_sendPool.Release(m_sendQueue[m_sendHead % kSendQueueCapacity].slab);
        }
        m_sendHead = m_sendTail = 0;
        m_sendOffset = 0;
        m_sendInFlight = false;
    }

    m_recvLength = 0;
    m_id.store(0, std::memory_order_release);
    m_server->ReleaseSession(*this);
}

} // namespace server::network
