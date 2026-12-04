#pragma once

// Bridges the IOCP engine and the GameRoom.
//
//   IOCP worker threads ──(lock-free MPMC queue of copied events)──▶ room thread (60 Hz fixed tick)
//
// Workers only copy what arrived into a fixed-size event and push it; they never touch room
// state. The room thread is the single owner of GameRoom, so the simulation needs no locks.

#include "Game/Room/GameRoom.h"

#include "Common/Core/BoundedMpmcQueue.h"
#include "Common/Net/Protocol.h"
#include "Net/PacketHandler.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <thread>

namespace server::room
{

// One network event, copied out of the IOCP callback (its packet span dies when the callback returns).
struct RoomEvent
{
    enum class Kind : std::uint8_t
    {
        Connected,
        Packet,
        Disconnected,
    };

    Kind kind = Kind::Connected;
    Connection conn{};
    std::uint16_t length = 0;
    std::array<std::byte, ::net::kMaxPacketSize> payload{};
};

class GameRoomHandler final : public network::IPacketHandler
{
public:
    static constexpr std::size_t kEventQueueCapacity = 1024;

    // The room plays `map` (default: the game's start map, game::kDefaultMap).
    explicit GameRoomHandler(game::MapId map = game::kDefaultMap) : m_room(map) {}
    ~GameRoomHandler() { Stop(); }
    GameRoomHandler(const GameRoomHandler&) = delete;
    GameRoomHandler& operator=(const GameRoomHandler&) = delete;

    // Starts the room thread. Call before NetworkServer::Start.
    void Start();
    // Stops the room thread. Events raised after this are dropped, so it is safe to call
    // before NetworkServer::Stop (which disconnects everyone and would otherwise flood the queue).
    void Stop();

    // Stats published by the room thread; safe to read from any thread.
    [[nodiscard]] std::uint32_t PlayerCount() const noexcept { return m_playerCount.load(std::memory_order_relaxed); }
    [[nodiscard]] std::uint32_t HostCount() const noexcept { return m_hostCount.load(std::memory_order_relaxed); }

    // IPacketHandler (IOCP worker threads)
    void OnConnected(network::Session& session) override;
    void OnPacket(network::Session& session, const ::net::PacketHeader& header,
                  std::span<const std::byte> packet) override;
    void OnDisconnected(network::Session& session) override;

private:
    void Enqueue(const RoomEvent& event) noexcept;
    void RoomLoop();
    void Dispatch(const RoomEvent& event);

    GameRoom m_room; // room thread only
    core::BoundedMpmcQueue<RoomEvent, kEventQueueCapacity> m_queue;
    std::atomic<bool> m_running{false};
    std::atomic<std::uint32_t> m_playerCount{0};
    std::atomic<std::uint32_t> m_hostCount{0};
    std::thread m_thread;
};

} // namespace server::room
