#pragma once

#include "Common/Net/Protocol.h"

#include <cstddef>
#include <span>

namespace server::network
{

class Session;

// Callbacks run on IOCP worker threads, in order for any single session (one recv is
// outstanding per session, so callbacks of one session never overlap).
// Handlers must be fast and thread-safe; the GameRoom will only enqueue into a lock-free queue.
class IPacketHandler
{
public:
    virtual ~IPacketHandler() = default;

    virtual void OnConnected(Session& session) = 0;
    // `packet` spans the WHOLE packet including the header; valid only during the call.
    virtual void OnPacket(Session& session, const ::net::PacketHeader& header, std::span<const std::byte> packet) = 0;
    virtual void OnDisconnected(Session& session) = 0;
};

} // namespace server::network
