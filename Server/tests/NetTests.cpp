// Loopback integration tests for the IOCP engine (NetworkServer / Session).
// Real sockets on 127.0.0.1 with an OS-assigned port; blocking WinSock clients.

#include "TestHarness.h"

#include "Common/Net/Packets.h"
#include "Net/NetworkServer.h"
#include "Net/PacketHandler.h"
#include "Net/Session.h"

#include <WS2tcpip.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

namespace
{

using namespace std::chrono_literals;
namespace sn = server::network;

class PingPongHandler final : public sn::IPacketHandler
{
public:
    void OnConnected(sn::Session&) override { connected.fetch_add(1); }

    void OnPacket(sn::Session& session, const net::PacketHeader& header, std::span<const std::byte> packet) override
    {
        packets.fetch_add(1);
        if (header.id != static_cast<std::uint16_t>(net::PacketId::C2S_Ping) || packet.size() != sizeof(net::C2S_Ping))
        {
            return;
        }
        net::C2S_Ping ping{};
        std::memcpy(&ping, packet.data(), sizeof(ping));
        auto pong = net::MakePacket<net::S2C_Pong>();
        pong.clientTimeUs = ping.clientTimeUs;
        (void)session.Send(pong);
    }

    void OnDisconnected(sn::Session&) override { disconnected.fetch_add(1); }

    std::atomic<int> connected{0};
    std::atomic<int> disconnected{0};
    std::atomic<int> packets{0};
};

template <typename Pred>
bool WaitUntil(Pred pred, std::chrono::milliseconds timeout = 3000ms)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (pred())
        {
            return true;
        }
        std::this_thread::sleep_for(1ms);
    }
    return pred();
}

sn::ServerConfig TestConfig()
{
    sn::ServerConfig config{};
    config.port = 0; // OS-assigned
    config.maxSessions = 32;
    config.workerThreads = 4;
    config.sendBufferCount = 1024;
    config.pendingAccepts = 4;
    return config;
}

SOCKET Connect(std::uint16_t port)
{
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    DWORD timeoutMs = 3000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
    BOOL noDelay = TRUE;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));

    SOCKADDR_IN addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (connect(s, reinterpret_cast<const SOCKADDR*>(&addr), sizeof(addr)) == SOCKET_ERROR)
    {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

bool SendAll(SOCKET s, const void* data, int length)
{
    const char* p = static_cast<const char*>(data);
    while (length > 0)
    {
        const int sent = send(s, p, length, 0);
        if (sent <= 0)
        {
            return false;
        }
        p += sent;
        length -= sent;
    }
    return true;
}

bool RecvAll(SOCKET s, void* data, int length)
{
    char* p = static_cast<char*>(data);
    while (length > 0)
    {
        const int got = recv(s, p, length, 0);
        if (got <= 0)
        {
            return false;
        }
        p += got;
        length -= got;
    }
    return true;
}

net::C2S_Ping MakePing(std::uint64_t value)
{
    auto ping = net::MakePacket<net::C2S_Ping>();
    ping.clientTimeUs = value;
    return ping;
}

bool ExpectPong(SOCKET s, std::uint64_t value)
{
    net::S2C_Pong pong{};
    return RecvAll(s, &pong, sizeof(pong)) && pong.header.size == sizeof(net::S2C_Pong) &&
           pong.header.id == static_cast<std::uint16_t>(net::PacketId::S2C_Pong) && pong.clientTimeUs == value;
}

// ---------------------------------------------------------------------------

void TestPingPongAndRecycle()
{
    PingPongHandler handler;
    sn::NetworkServer server;
    const auto config = TestConfig();
    CHECK(server.Start(config, handler));
    CHECK(server.Port() != 0);

    const SOCKET s = Connect(server.Port());
    CHECK(s != INVALID_SOCKET);
    CHECK(WaitUntil([&] { return handler.connected.load() == 1; }));
    CHECK(server.ConnectedCount() == 1);

    const auto ping = MakePing(0xABCDEF);
    CHECK(SendAll(s, &ping, sizeof(ping)));
    CHECK(ExpectPong(s, 0xABCDEF));

    closesocket(s);
    CHECK(WaitUntil([&] { return handler.disconnected.load() == 1; }));
    CHECK(WaitUntil([&] { return server.ConnectedCount() == 0; }));
    // Every slot not holding a pre-posted AcceptEx is free again, and every send slab returned.
    CHECK(WaitUntil([&] { return server.FreeSessionCount() == config.maxSessions - config.pendingAccepts; }));
    CHECK(WaitUntil([&] { return server.FreeSendBufferCount() == config.sendBufferCount; }));

    server.Stop();
}

void TestStreamFraming()
{
    PingPongHandler handler;
    sn::NetworkServer server;
    CHECK(server.Start(TestConfig(), handler));
    const SOCKET s = Connect(server.Port());
    CHECK(s != INVALID_SOCKET);

    // Two packets glued into one send().
    const net::C2S_Ping glued[2] = {MakePing(1), MakePing(2)};
    CHECK(SendAll(s, glued, sizeof(glued)));

    // One packet dribbled byte by byte (header split across recv calls).
    const auto split = MakePing(3);
    const auto* bytes = reinterpret_cast<const char*>(&split);
    for (int i = 0; i < static_cast<int>(sizeof(split)); ++i)
    {
        CHECK(SendAll(s, bytes + i, 1));
        std::this_thread::sleep_for(2ms);
    }

    CHECK(ExpectPong(s, 1));
    CHECK(ExpectPong(s, 2));
    CHECK(ExpectPong(s, 3));
    CHECK(handler.packets.load() == 3);

    closesocket(s);
    server.Stop();
}

void TestMalformedHeaderDisconnects()
{
    PingPongHandler handler;
    sn::NetworkServer server;
    CHECK(server.Start(TestConfig(), handler));
    const SOCKET s = Connect(server.Port());
    CHECK(s != INVALID_SOCKET);
    CHECK(WaitUntil([&] { return handler.connected.load() == 1; }));

    const net::PacketHeader bad{2, static_cast<std::uint16_t>(net::PacketId::C2S_Ping)}; // size < header
    CHECK(SendAll(s, &bad, sizeof(bad)));

    char dummy = 0;
    CHECK(recv(s, &dummy, 1, 0) <= 0); // server closed the connection
    CHECK(WaitUntil([&] { return handler.disconnected.load() == 1; }));
    CHECK(handler.packets.load() == 0);

    closesocket(s);
    server.Stop();
}

void TestConcurrentClients()
{
    constexpr int kClients = 16;
    constexpr int kPingsPerClient = 200;

    PingPongHandler handler;
    sn::NetworkServer server;
    const auto config = TestConfig();
    CHECK(server.Start(config, handler));

    std::atomic<int> okClients{0};
    std::vector<std::thread> clients;
    for (int c = 0; c < kClients; ++c)
    {
        clients.emplace_back([&, c] {
            const SOCKET s = Connect(server.Port());
            if (s == INVALID_SOCKET)
            {
                return;
            }
            bool ok = true;
            for (int i = 0; i < kPingsPerClient && ok; ++i)
            {
                const std::uint64_t value = (static_cast<std::uint64_t>(c) << 32) | static_cast<std::uint32_t>(i);
                const auto ping = MakePing(value);
                ok = SendAll(s, &ping, sizeof(ping)) && ExpectPong(s, value);
            }
            closesocket(s);
            if (ok)
            {
                okClients.fetch_add(1);
            }
        });
    }
    for (auto& t : clients)
    {
        t.join();
    }

    CHECK(okClients.load() == kClients);
    CHECK(handler.packets.load() == kClients * kPingsPerClient);
    CHECK(WaitUntil([&] { return handler.disconnected.load() == kClients; }));
    CHECK(handler.connected.load() == kClients);
    CHECK(WaitUntil([&] { return server.ConnectedCount() == 0; }));
    CHECK(WaitUntil([&] { return server.FreeSessionCount() == config.maxSessions - config.pendingAccepts; }));
    CHECK(WaitUntil([&] { return server.FreeSendBufferCount() == config.sendBufferCount; }));

    server.Stop();
}

void TestStopWithLiveConnections()
{
    PingPongHandler handler;
    sn::NetworkServer server;
    CHECK(server.Start(TestConfig(), handler));

    SOCKET sockets[4];
    for (SOCKET& s : sockets)
    {
        s = Connect(server.Port());
        CHECK(s != INVALID_SOCKET);
    }
    CHECK(WaitUntil([&] { return handler.connected.load() == 4; }));

    const auto start = std::chrono::steady_clock::now();
    server.Stop();
    CHECK(std::chrono::steady_clock::now() - start < 2s); // drained, not timed out
    CHECK(handler.disconnected.load() == 4);

    for (SOCKET s : sockets)
    {
        char dummy = 0;
        CHECK(recv(s, &dummy, 1, 0) <= 0);
        closesocket(s);
    }
}

void TestRestartAfterStop()
{
    PingPongHandler handler;
    sn::NetworkServer server;
    CHECK(server.Start(TestConfig(), handler));
    server.Stop();
    CHECK(server.Start(TestConfig(), handler));

    const SOCKET s = Connect(server.Port());
    const auto ping = MakePing(7);
    CHECK(s != INVALID_SOCKET && SendAll(s, &ping, sizeof(ping)) && ExpectPong(s, 7));
    closesocket(s);
    server.Stop();
}

} // namespace

int main()
{
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    const test::TestCase tests[] = {
        {"PingPongAndRecycle", TestPingPongAndRecycle},
        {"StreamFraming", TestStreamFraming},
        {"MalformedHeaderDisconnects", TestMalformedHeaderDisconnects},
        {"ConcurrentClients", TestConcurrentClients},
        {"StopWithLiveConnections", TestStopWithLiveConnections},
        {"RestartAfterStop", TestRestartAfterStop},
    };
    const int result = test::RunAll(tests);

    WSACleanup();
    return result;
}
