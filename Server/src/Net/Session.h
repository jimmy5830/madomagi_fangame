#pragma once

// One TCP connection slot. Sessions live in a fixed pool owned by NetworkServer and are
// recycled; nothing here allocates after NetworkServer::Start.
//
// Lifetime rule (see NetworkServer for the full flow):
//   - Every posted overlapped op (accept / recv / send) increments m_pendingOps.
//   - NetworkServer::Dispatch decrements it after handling the completion.
//   - The thread that moves m_pendingOps 1 -> 0 while the session is disconnected runs
//     Finalize() exactly once: OnDisconnected, release send slabs, return slot to the pool.
//   - While connected a recv is always outstanding, so the count cannot reach 0 early.

#include "Common/Net/Packets.h"
#include "Common/Net/Protocol.h"

#include <WinSock2.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>

namespace server::network
{

class NetworkServer;
class Session;

enum class IoType : std::uint8_t
{
    Accept,
    Recv,
    Send,
};

struct OverlappedEx
{
    OVERLAPPED overlapped; // must stay the first member: OVERLAPPED* <-> OverlappedEx*
    IoType type;
    Session* owner;
};

class Session
{
public:
    static constexpr std::uint32_t kSendQueueCapacity = 256; // packets; overflow = slow client -> kick
    static constexpr std::size_t kRecvBufferSize = ::net::kMaxPacketSize * 2;

    Session() = default;
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    [[nodiscard]] std::uint32_t Index() const noexcept { return m_index; }
    // Unique per connection (never reused while the server runs); 0 = not connected yet.
    [[nodiscard]] std::uint32_t Id() const noexcept { return m_id.load(std::memory_order_acquire); }
    [[nodiscard]] bool IsConnected() const noexcept { return m_connected.load(std::memory_order_acquire); }
    // Peer IPv4 address in network byte order, set once at connect. Valid while Id() != 0.
    [[nodiscard]] std::uint32_t RemoteIPv4() const noexcept { return m_remoteIPv4; }

    // Thread-safe. Copies `packet` into a pooled slab and queues it. False when disconnected,
    // when the pool is exhausted, or when the per-session queue is full (session is kicked).
    [[nodiscard]] bool Send(std::span<const std::byte> packet);

    template <::net::Packet T>
    [[nodiscard]] bool Send(const T& packet)
    {
        return Send(std::as_bytes(std::span<const T, 1>(&packet, 1)));
    }

    // Thread-safe, idempotent. Closes the socket; pending I/O completes with an error and the
    // last completion recycles the session.
    void Disconnect() noexcept;

private:
    friend class NetworkServer;

    struct SendEntry
    {
        std::uint32_t slab;
        std::uint16_t length;
    };

    // ----- called by NetworkServer only -----
    void Init(NetworkServer& server, std::uint32_t index) noexcept;
    void BeginAccept(SOCKET socket) noexcept;
    void MarkConnected(std::uint32_t id, std::uint32_t remoteIPv4) noexcept;
    [[nodiscard]] bool PostRecv() noexcept;
    void OnRecvCompleted(DWORD bytes, bool success) noexcept;
    void OnSendCompleted(DWORD bytes, bool success) noexcept;
    void AddPendingOp() noexcept { m_pendingOps.fetch_add(1, std::memory_order_acq_rel); }
    void OnOperationDone() noexcept;
    void Finalize() noexcept;

    void PostSendLocked() noexcept; // requires m_sendLock

    [[nodiscard]] SOCKET Socket() const noexcept { return m_socket.load(std::memory_order_acquire); }
    [[nodiscard]] std::byte* AcceptBuffer() noexcept { return m_acceptBuffer.data(); }
    [[nodiscard]] OVERLAPPED* AcceptOverlapped() noexcept { return &m_acceptOv.overlapped; }

    NetworkServer* m_server = nullptr;
    std::uint32_t m_index = 0;

    std::atomic<SOCKET> m_socket{INVALID_SOCKET};
    std::atomic<std::uint32_t> m_id{0};
    std::atomic<bool> m_connected{false};
    std::atomic<std::int32_t> m_pendingOps{0};
    bool m_notified = false; // OnConnected was delivered -> OnDisconnected owed
    std::uint32_t m_remoteIPv4 = 0;

    OverlappedEx m_acceptOv{};
    OverlappedEx m_recvOv{};
    OverlappedEx m_sendOv{};

    // AcceptEx needs room for local + remote address (+16 bytes each).
    static constexpr DWORD kAcceptAddrLen = sizeof(SOCKADDR_IN) + 16;
    std::array<std::byte, kAcceptAddrLen * 2> m_acceptBuffer{};

    // Recv: touched only by the single in-flight recv completion -> no lock.
    std::array<std::byte, kRecvBufferSize> m_recvBuffer{};
    std::size_t m_recvLength = 0;

    // Send: producers on any thread, one WSASend in flight at a time.
    std::mutex m_sendLock;
    std::array<SendEntry, kSendQueueCapacity> m_sendQueue{};
    std::uint32_t m_sendHead = 0;
    std::uint32_t m_sendTail = 0;
    std::uint32_t m_sendOffset = 0; // bytes of the front entry already sent
    bool m_sendInFlight = false;
};

} // namespace server::network
