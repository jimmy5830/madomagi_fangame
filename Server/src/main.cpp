// Server entry point (stub). The IOCP engine, session pool and GameRoom come next.

#include "Common/Packets.h"
#include "Common/Protocol.h"

#include <cstdio>
#include <thread>

int main()
{
    const unsigned workerCount = std::thread::hardware_concurrency() * 2;
    std::printf("[Server] port=%u, IOCP workers=%u, max packet=%u bytes\n", net::kDefaultPort, workerCount,
                net::kMaxPacketSize);
    return 0;
}
