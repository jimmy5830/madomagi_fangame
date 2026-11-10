// Server entry point. Until the GameRoom exists (step 3) the handler only answers pings,
// which is enough to drive the IOCP engine with a bot client.

#include "Net/NetworkServer.h"
#include "Net/PacketHandler.h"
#include "Net/Session.h"

#include "Common/Net/Packets.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

namespace
{

class PingPongHandler final : public server::network::IPacketHandler
{
public:
    void OnConnected(server::network::Session& session) override
    {
        std::printf("[Server] session %u connected (slot %u)\n", session.Id(), session.Index());
    }

    void OnPacket(server::network::Session& session, const net::PacketHeader& header,
                  std::span<const std::byte> packet) override
    {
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

    void OnDisconnected(server::network::Session& session) override
    {
        std::printf("[Server] session %u disconnected\n", session.Id());
    }
};

} // namespace

int main()
{
    PingPongHandler handler;
    server::network::NetworkServer server;

    server::network::ServerConfig config{};
    if (!server.Start(config, handler))
    {
        std::printf("[Server] failed to start on port %u (WSA error %d)\n", config.port, WSAGetLastError());
        return 1;
    }

    std::printf("[Server] listening on port %u with %u IOCP workers. Press Enter to stop.\n", server.Port(),
                server.WorkerCount());

    std::string line;
    std::getline(std::cin, line);

    server.Stop();
    std::printf("[Server] stopped\n");
    return 0;
}
