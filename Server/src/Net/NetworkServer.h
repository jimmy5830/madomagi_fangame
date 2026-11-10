#pragma once

// IOCP TCP server: AcceptEx pre-posting, fixed session pool, pooled send slabs.
//
//   Start ─▶ listen socket ─▶ N × AcceptEx (one pooled Session each)
//   accept done ─▶ register socket in IOCP ─▶ OnConnected ─▶ WSARecv ─▶ re-post AcceptEx
//   recv done   ─▶ frame via net::TryParseHeader ─▶ OnPacket × k ─▶ WSARecv
//   send done   ─▶ release slab ─▶ next queued slab (one WSASend in flight per session)

#include "Net/IocpCore.h"
#include "Net/PacketHandler.h"
#include "Net/SendBufferPool.h"
#include "Net/Session.h"

#include "Common/Core/LockFreeIndexStack.h"
#include "Common/Net/Protocol.h"

#include <WinSock2.h>
#include <MSWSock.h>

#include <atomic>
#include <cstdint>
#include <memory>

namespace server::network
{

struct ServerConfig
{
    std::uint16_t port = ::net::kDefaultPort; // 0 = OS-assigned (tests)
    std::uint32_t maxSessions = 1024;
    std::uint32_t workerThreads = 0; // 0 = NumCores * 2
    std::uint32_t sendBufferCount = 16384;
    std::uint32_t pendingAccepts = 16;
};

class NetworkServer
{
public:
    NetworkServer() = default;
    ~NetworkServer() { Stop(); }
    NetworkServer(const NetworkServer&) = delete;
    NetworkServer& operator=(const NetworkServer&) = delete;

    [[nodiscard]] bool Start(const ServerConfig& config, IPacketHandler& handler);
    void Stop();

    [[nodiscard]] std::uint16_t Port() const noexcept { return m_port; }
    [[nodiscard]] std::uint32_t ConnectedCount() const noexcept
    {
        return m_connectedCount.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint32_t FreeSessionCount() const noexcept { return m_freeSessions.SizeApprox(); }
    [[nodiscard]] std::uint32_t FreeSendBufferCount() const noexcept { return m_sendPool.FreeCount(); }
    [[nodiscard]] unsigned WorkerCount() const noexcept { return m_iocp.WorkerCount(); }

private:
    friend class Session;

    static void DispatchThunk(void* context, OVERLAPPED* overlapped, DWORD bytes, bool success);
    void Dispatch(OverlappedEx& op, DWORD bytes, bool success);

    void PostAccept();
    void OnAcceptCompleted(Session& session, bool success);
    void ReleaseSession(Session& session) noexcept; // from Session::Finalize

    [[nodiscard]] bool CreateListenSocket(std::uint16_t port);
    void Cleanup();

    ServerConfig m_config{};
    IPacketHandler* m_handler = nullptr;

    IocpCore m_iocp;
    SOCKET m_listenSocket = INVALID_SOCKET;
    LPFN_ACCEPTEX m_acceptEx = nullptr;
    std::uint16_t m_port = 0;
    bool m_wsaStarted = false;

    std::unique_ptr<Session[]> m_sessions;
    core::LockFreeIndexStack m_freeSessions;
    SendBufferPool m_sendPool;

    std::atomic<bool> m_running{false};
    std::atomic<std::uint32_t> m_nextSessionId{1};
    std::atomic<std::uint32_t> m_connectedCount{0};
    std::atomic<std::uint32_t> m_acceptsInFlight{0};
};

} // namespace server::network
