#include "Net/NetworkServer.h"

#include <WS2tcpip.h>

#include <chrono>
#include <thread>

namespace server::network
{

bool NetworkServer::Start(const ServerConfig& config, IPacketHandler& handler)
{
    if (m_running.load() || config.maxSessions == 0 || config.sendBufferCount == 0)
    {
        return false;
    }

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
    {
        return false;
    }
    m_wsaStarted = true;

    m_config = config;
    m_handler = &handler;
    m_connectedCount.store(0);
    m_acceptsInFlight.store(0);

    // Pools are sized once here; nothing below allocates per connection or per packet.
    m_sessions = std::make_unique<Session[]>(config.maxSessions);
    for (std::uint32_t i = 0; i < config.maxSessions; ++i)
    {
        m_sessions[i].Init(*this, i);
    }
    m_freeSessions.Init(config.maxSessions);
    m_sendPool.Init(config.sendBufferCount);

    if (!m_iocp.Start(config.workerThreads, &NetworkServer::DispatchThunk, this) || !CreateListenSocket(config.port))
    {
        Cleanup();
        return false;
    }

    m_running.store(true);
    for (std::uint32_t i = 0; i < config.pendingAccepts; ++i)
    {
        PostAccept();
    }
    return true;
}

void NetworkServer::Stop()
{
    if (!m_running.exchange(false))
    {
        return;
    }

    // 1) No new connections: closing the listen socket aborts every pending AcceptEx.
    closesocket(m_listenSocket);
    m_listenSocket = INVALID_SOCKET;

    // 2) Kick everyone and wait until every slot is back in the pool. Repeat the sweep because
    //    an accept that completed just before step 1 may still be turning into a connection.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (m_freeSessions.SizeApprox() < m_config.maxSessions && std::chrono::steady_clock::now() < deadline)
    {
        for (std::uint32_t i = 0; i < m_config.maxSessions; ++i)
        {
            m_sessions[i].Disconnect();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // 3) Workers are idle now; shut them down and release resources.
    Cleanup();
}

void NetworkServer::Cleanup()
{
    m_iocp.Stop();
    if (m_listenSocket != INVALID_SOCKET)
    {
        closesocket(m_listenSocket);
        m_listenSocket = INVALID_SOCKET;
    }
    m_sessions.reset();
    if (m_wsaStarted)
    {
        WSACleanup();
        m_wsaStarted = false;
    }
    m_handler = nullptr;
}

bool NetworkServer::CreateListenSocket(std::uint16_t port)
{
    m_listenSocket = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED);
    if (m_listenSocket == INVALID_SOCKET)
    {
        return false;
    }

    SOCKADDR_IN addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(m_listenSocket, reinterpret_cast<const SOCKADDR*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(m_listenSocket, SOMAXCONN) == SOCKET_ERROR ||
        !m_iocp.Register(reinterpret_cast<HANDLE>(m_listenSocket)))
    {
        return false;
    }

    int addrLen = sizeof(addr);
    if (getsockname(m_listenSocket, reinterpret_cast<SOCKADDR*>(&addr), &addrLen) == SOCKET_ERROR)
    {
        return false;
    }
    m_port = ntohs(addr.sin_port);

    GUID guid = WSAID_ACCEPTEX;
    DWORD bytes = 0;
    return WSAIoctl(m_listenSocket, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof(guid), &m_acceptEx,
                    sizeof(m_acceptEx), &bytes, nullptr, nullptr) != SOCKET_ERROR;
}

// ---------------------------------------------------------------------------
// Completion dispatch (IOCP worker threads)
// ---------------------------------------------------------------------------
void NetworkServer::DispatchThunk(void* context, OVERLAPPED* overlapped, DWORD bytes, bool success)
{
    static_cast<NetworkServer*>(context)->Dispatch(*reinterpret_cast<OverlappedEx*>(overlapped), bytes, success);
}

void NetworkServer::Dispatch(OverlappedEx& op, DWORD bytes, bool success)
{
    Session& session = *op.owner;
    switch (op.type)
    {
    case IoType::Accept:
        OnAcceptCompleted(session, success);
        break;
    case IoType::Recv:
        session.OnRecvCompleted(bytes, success);
        break;
    case IoType::Send:
        session.OnSendCompleted(bytes, success);
        break;
    }
    session.OnOperationDone(); // the completed op's own reference, always last
}

// ---------------------------------------------------------------------------
// Accept
// ---------------------------------------------------------------------------
void NetworkServer::PostAccept()
{
    if (!m_running.load(std::memory_order_acquire))
    {
        return;
    }

    // Keep at most `pendingAccepts` AcceptEx in flight.
    if (m_acceptsInFlight.fetch_add(1, std::memory_order_acq_rel) >= m_config.pendingAccepts)
    {
        m_acceptsInFlight.fetch_sub(1, std::memory_order_acq_rel);
        return;
    }

    std::uint32_t index = 0;
    if (!m_freeSessions.Pop(index))
    {
        m_acceptsInFlight.fetch_sub(1, std::memory_order_acq_rel);
        return; // pool exhausted; the next released session re-arms an accept
    }

    Session& session = m_sessions[index];
    const SOCKET socket = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED);
    if (socket == INVALID_SOCKET)
    {
        m_freeSessions.Push(index);
        m_acceptsInFlight.fetch_sub(1, std::memory_order_acq_rel);
        return;
    }

    session.BeginAccept(socket);
    session.AddPendingOp();

    DWORD bytes = 0;
    if (!m_acceptEx(m_listenSocket, socket, session.AcceptBuffer(), 0, Session::kAcceptAddrLen,
                    Session::kAcceptAddrLen, &bytes, session.AcceptOverlapped()) &&
        WSAGetLastError() != ERROR_IO_PENDING)
    {
        // Synchronous failure: no completion will arrive, roll back by hand.
        session.m_pendingOps.store(0, std::memory_order_release);
        session.Disconnect();
        m_freeSessions.Push(index);
        m_acceptsInFlight.fetch_sub(1, std::memory_order_acq_rel);
    }
}

void NetworkServer::OnAcceptCompleted(Session& session, bool success)
{
    m_acceptsInFlight.fetch_sub(1, std::memory_order_acq_rel);

    const SOCKET socket = session.Socket();
    if (!success || socket == INVALID_SOCKET)
    {
        session.Disconnect(); // OnOperationDone will recycle the slot
        PostAccept();         // keep the accept backlog armed (no-op while stopping)
        return;
    }

    SOCKET listenSocket = m_listenSocket;
    BOOL noDelay = TRUE;
    if (setsockopt(socket, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT, reinterpret_cast<const char*>(&listenSocket),
                   sizeof(listenSocket)) == SOCKET_ERROR ||
        setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay)) ==
            SOCKET_ERROR ||
        !m_iocp.Register(reinterpret_cast<HANDLE>(socket)))
    {
        session.Disconnect();
        PostAccept();
        return;
    }

    SOCKADDR_IN peer{};
    int peerLen = sizeof(peer);
    const std::uint32_t remoteIPv4 =
        getpeername(socket, reinterpret_cast<SOCKADDR*>(&peer), &peerLen) == 0 ? peer.sin_addr.S_un.S_addr : 0;

    session.MarkConnected(m_nextSessionId.fetch_add(1, std::memory_order_relaxed), remoteIPv4);
    m_connectedCount.fetch_add(1, std::memory_order_relaxed);
    m_handler->OnConnected(session);
    (void)session.PostRecv();
    PostAccept();
}

void NetworkServer::ReleaseSession(Session& session) noexcept
{
    const bool wasConnected = session.m_notified;
    session.m_notified = false;
    if (wasConnected)
    {
        m_connectedCount.fetch_sub(1, std::memory_order_relaxed);
    }

    m_freeSessions.Push(session.Index());

    // A slot came back: if the backlog drained because the pool was empty, re-arm it
    // (capped by m_acceptsInFlight, no-op while stopping).
    PostAccept();
}

} // namespace server::network
