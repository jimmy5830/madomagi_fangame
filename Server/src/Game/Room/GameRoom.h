#pragma once

// Authoritative single-room world. Mutated by ONE thread only (the room thread, see
// GameRoomHandler), so none of its members need locks. IOCP workers never touch it directly.

#include "Common/Game/CombatClass.h"
#include "Common/Math/MathTypes.h"
#include "Common/Net/Packets.h"
#include "Common/Net/Protocol.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

namespace server::network
{
class Session;
}

namespace server::room
{

inline constexpr std::uint32_t kMaxPlayers = 8;
inline constexpr std::uint32_t kMaxTrackedHosts = 32;
inline constexpr std::uint32_t kStateBroadcastEveryTicks = 2; // 60 Hz simulation, 30 Hz state send
inline constexpr std::uint32_t kInputTimeoutTicks = 10;       // ~167 ms without input -> stop moving

// A connection as seen by the room. `id` disambiguates reuse of the same pooled Session object.
struct Connection
{
    network::Session* session = nullptr;
    std::uint32_t id = 0;
    std::uint32_t remoteIPv4 = 0; // network byte order
};

struct Kinematics
{
    math::Vec3 position{};
    math::Vec3 velocity{};
    float yaw = 0.0f;
};

// Advances `k` by one fixed tick. Client-supplied values are sanitized here (NaN/inf -> 0,
// out-of-range -> clamped), so no packet can push a player faster than MovementTuning allows.
void Integrate(Kinematics& k, float moveX, float moveZ, float yaw, float dt) noexcept;

// Spawn point for a slot: evenly spaced on a circle around the arena centre.
[[nodiscard]] math::Vec3 SpawnPoint(std::uint32_t slot) noexcept;

struct RoomPlayer
{
    bool active = false;
    std::uint32_t playerId = 0;
    Connection conn{};
    char nickname[16]{};
    game::ClassType classType = game::ClassType::FrostArcher;
    Kinematics kin{};

    bool hasInput = false;
    std::uint32_t lastInputSeq = 0;     // latest sequence number received from the client
    std::uint32_t lastProcessedSeq = 0; // sequence applied by the most recent tick
    std::uint32_t ticksSinceInput = kInputTimeoutTicks;
    float inputX = 0.0f;
    float inputZ = 0.0f;
    float inputYaw = 0.0f;
};

class GameRoom
{
public:
    void OnConnected(const Connection& conn);
    void OnPacket(const Connection& conn, std::span<const std::byte> packet);
    void OnDisconnected(const Connection& conn);

    // Advances the world by exactly one fixed tick and broadcasts state on schedule.
    void Tick();

    [[nodiscard]] std::uint32_t PlayerCount() const noexcept;
    [[nodiscard]] std::uint32_t HostCount() const noexcept;
    [[nodiscard]] std::uint32_t TickIndex() const noexcept { return m_tickIndex; }

private:
    struct HostEntry
    {
        std::uint32_t ip = 0;
        std::uint32_t sessions = 0; // 0 = free entry
    };

    [[nodiscard]] RoomPlayer* FindPlayer(const Connection& conn) noexcept;
    [[nodiscard]] int FindFreeSlot() const noexcept;
    void AddHost(std::uint32_t ip);
    void RemoveHost(std::uint32_t ip);

    void HandleLogin(const Connection& conn, std::span<const std::byte> packet);
    void HandleMoveInput(const Connection& conn, std::span<const std::byte> packet);
    void HandlePing(const Connection& conn, std::span<const std::byte> packet);

    std::array<RoomPlayer, kMaxPlayers> m_players{};
    std::array<HostEntry, kMaxTrackedHosts> m_hosts{};
    std::uint32_t m_nextPlayerId = 1;
    std::uint32_t m_tickIndex = 0;
};

} // namespace server::room
