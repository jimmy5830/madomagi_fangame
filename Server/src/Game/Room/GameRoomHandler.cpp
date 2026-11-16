#include "Game/Room/GameRoomHandler.h"

#include "Net/Session.h"

#include "Common/Game/SimConfig.h"

#include <chrono>
#include <cstring>

namespace server::room
{

namespace
{
// If the room thread falls this many ticks behind (e.g. the machine stalled), drop the backlog
// instead of running a burst of catch-up ticks.
constexpr int kMaxCatchUpTicks = 5;
} // namespace

void GameRoomHandler::Start()
{
    if (m_running.exchange(true))
    {
        return;
    }
    m_thread = std::thread([this] { RoomLoop(); });
}

void GameRoomHandler::Stop()
{
    if (!m_running.exchange(false))
    {
        return;
    }
    if (m_thread.joinable())
    {
        m_thread.join();
    }
}

// ---------------------------------------------------------------------------
// IOCP side (worker threads)
// ---------------------------------------------------------------------------
void GameRoomHandler::OnConnected(network::Session& session)
{
    RoomEvent event;
    event.kind = RoomEvent::Kind::Connected;
    event.conn = Connection{&session, session.Id(), session.RemoteIPv4()};
    Enqueue(event);
}

void GameRoomHandler::OnPacket(network::Session& session, const ::net::PacketHeader& /*header*/,
                               std::span<const std::byte> packet)
{
    // Framing guarantees packet.size() <= kMaxPacketSize; clamp anyway, never overrun the copy.
    RoomEvent event;
    event.kind = RoomEvent::Kind::Packet;
    event.conn = Connection{&session, session.Id(), session.RemoteIPv4()};
    event.length = static_cast<std::uint16_t>(packet.size() < ::net::kMaxPacketSize ? packet.size()
                                                                                    : ::net::kMaxPacketSize);
    std::memcpy(event.payload.data(), packet.data(), event.length);
    Enqueue(event);
}

void GameRoomHandler::OnDisconnected(network::Session& session)
{
    RoomEvent event;
    event.kind = RoomEvent::Kind::Disconnected;
    event.conn = Connection{&session, session.Id(), session.RemoteIPv4()};
    Enqueue(event);
}

void GameRoomHandler::Enqueue(const RoomEvent& event) noexcept
{
    // Backpressure: a full queue means the room thread is behind, so wait for it to drain.
    // After Stop() nothing will drain, so the event is dropped instead of spinning forever.
    while (m_running.load(std::memory_order_acquire))
    {
        if (m_queue.TryPush(event))
        {
            return;
        }
        std::this_thread::yield();
    }
}

// ---------------------------------------------------------------------------
// Room thread
// ---------------------------------------------------------------------------
void GameRoomHandler::RoomLoop()
{
    using Clock = std::chrono::steady_clock;
    constexpr double kTick = game::kTickSeconds;

    auto previous = Clock::now();
    double accumulator = 0.0;
    RoomEvent event;

    while (m_running.load(std::memory_order_acquire))
    {
        while (m_queue.TryPop(event))
        {
            Dispatch(event);
        }

        const auto now = Clock::now();
        accumulator += std::chrono::duration<double>(now - previous).count();
        previous = now;

        int steps = 0;
        while (accumulator >= kTick && steps < kMaxCatchUpTicks)
        {
            m_room.Tick();
            accumulator -= kTick;
            ++steps;
        }
        if (steps == kMaxCatchUpTicks)
        {
            accumulator = 0.0;
        }

        m_playerCount.store(m_room.PlayerCount(), std::memory_order_relaxed);
        m_hostCount.store(m_room.HostCount(), std::memory_order_relaxed);

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void GameRoomHandler::Dispatch(const RoomEvent& event)
{
    switch (event.kind)
    {
    case RoomEvent::Kind::Connected:
        m_room.OnConnected(event.conn);
        break;
    case RoomEvent::Kind::Packet:
        m_room.OnPacket(event.conn, std::span<const std::byte>(event.payload.data(), event.length));
        break;
    case RoomEvent::Kind::Disconnected:
        m_room.OnDisconnected(event.conn);
        break;
    }
}

} // namespace server::room
