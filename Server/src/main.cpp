// Server entry point: IOCP network engine + authoritative GameRoom (60 Hz fixed tick).

#include "Game/Room/GameRoomHandler.h"
#include "Net/NetworkServer.h"

#include <cstdio>
#include <iostream>
#include <string>

int main()
{
    server::room::GameRoomHandler handler;
    server::network::NetworkServer server;

    handler.Start(); // the room thread must be running before the first event arrives

    server::network::ServerConfig config{};
    if (!server.Start(config, handler))
    {
        handler.Stop();
        std::printf("[Server] failed to start on port %u (WSA error %d)\n", config.port, WSAGetLastError());
        return 1;
    }

    std::printf("[Server] listening on port %u with %u IOCP workers. Press Enter to stop.\n", server.Port(),
                server.WorkerCount());

    std::string line;
    std::getline(std::cin, line);

    // Stop the room first: later network events are dropped, so the room thread never touches
    // sessions while NetworkServer tears them down.
    handler.Stop();
    server.Stop();
    std::printf("[Server] stopped\n");
    return 0;
}
