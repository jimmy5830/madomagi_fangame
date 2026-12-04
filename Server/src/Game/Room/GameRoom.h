#pragma once

// Authoritative single-room world. Mutated by ONE thread only (the room thread, see
// GameRoomHandler), so none of its members need locks. IOCP workers never touch it directly.

#include "Common/Combat/HitValidator.h"
#include "Common/Game/CombatClass.h"
#include "Common/Game/DartGallery.h"
#include "Common/Game/EnemyPool.h"
#include "Common/Game/KillLedger.h"
#include "Common/Game/Map.h"
#include "Common/Math/MathTypes.h"
#include "Common/Net/Packets.h"
#include "Common/Net/Protocol.h"
#include "Common/Game/SimConfig.h"
#include "Common/Game/TorchPuzzle.h"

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
inline constexpr std::uint32_t kMaxTargets = kMaxPlayers + game::enemy::kMaxEnemies; // hit-validation candidates
// Frost Archer cooldown in room ticks (FrostArcherTuning::kCooldownMs at kTickRateHz). The client measures the same
// cooldown in its own clock, so packets may arrive a little closer together than that: allow ~100 ms of jitter.
// Ticks between two accepted ranged shots of this class (the bow's 600 ms, the musket's 450 ms).
[[nodiscard]] constexpr std::uint32_t RangedCooldownTicks(game::ClassType type) noexcept
{
    return game::RangedCooldownMs(type) * game::kTickRateHz / 1000;
}
inline constexpr std::uint32_t kArrowCooldownToleranceTicks = game::kTickRateHz / 10;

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
// `sprint` selects the run speed instead of the walk speed; `jump` only starts a jump when the player
// is on the ground (game::StepVertical). The planar move is then pushed out of the map's `walls`
// (game::ResolveWalls, the same call the client predicts with).
void Integrate(Kinematics& k, float moveX, float moveZ, float yaw, bool sprint, bool jump, float dt,
               std::span<const game::WallBox> walls = {}) noexcept;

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
    bool inputSprint = false;   // held state from the newest input (last-wins like the stick)
    bool jumpRequested = false; // latched until the next tick so a newer input cannot overwrite the press

    std::uint32_t lastAttackSeq = 0; // newest accepted attack input sequence (replays are dropped)
    std::uint32_t nextArrowTick = 0; // first tick at which another arrow is accepted
    game::KillLedger kills;          // monster kills the room credited to this player
    std::uint16_t hp = game::PlayerTuning::kMaxHp; // authoritative; 0 = down (enemies stop targeting it)
};

class GameRoom
{
public:
    // Loads `map`: places its enemy spawn table, and its walls block player movement.
    explicit GameRoom(game::MapId map = game::kDefaultMap);

    [[nodiscard]] game::MapId Map() const noexcept { return m_map; }

    void OnConnected(const Connection& conn);
    void OnPacket(const Connection& conn, std::span<const std::byte> packet);
    void OnDisconnected(const Connection& conn);

    // Advances the world by exactly one fixed tick and broadcasts state on schedule.
    void Tick();

    // Hit volumes of every player and living enemy, for HitValidator. Returns the number written.
    std::size_t CollectTargets(std::span<combat::TargetView> out) const noexcept;
    // Applies validated damage to an entity. Enemy ids (game::IsEnemyId) lose hp and may die (despawn is
    // broadcast). Players lose hp down to 0 (Killed = now down); an unknown or already downed id is Ignored.
    game::enemy::DamageResult ApplyDamage(std::uint32_t entityId, std::uint16_t damage, std::uint32_t attackerId = 0);

    [[nodiscard]] const game::enemy::EnemyPool& Enemies() const noexcept { return m_enemies; }
    // The map's torch puzzle (game::TorchPuzzle): which torches arrows have lit.
    [[nodiscard]] const game::TorchPuzzle& Torches() const noexcept { return m_torches; }
    // The map's dart gallery gimmick (game::DartGallery): started by the first player to step in, boards broken by
    // musket balls; cleared, it unlocks the gated torches.
    [[nodiscard]] const game::DartGallery& Darts() const noexcept { return m_darts; }

    // A player's authoritative monster kill count, and how many of those kills its client reported (0 if unknown).
    [[nodiscard]] std::uint32_t KillCount(std::uint32_t playerId) const noexcept;
    [[nodiscard]] std::uint32_t ConfirmedKillReports(std::uint32_t playerId) const noexcept;
    // A player's authoritative hp and feet (0 / the origin if unknown).
    [[nodiscard]] std::uint16_t PlayerHp(std::uint32_t playerId) const noexcept;
    [[nodiscard]] math::Vec3 PlayerPosition(std::uint32_t playerId) const noexcept;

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
    // Ranged classes (bow, musket): rebuilds the shot from the room's own transform, damages the first entity on the
    // path (game::RangedDamage: the class's own damage, kWeakPointDamage on an exposed weak point) and broadcasts S2C_ArrowHit (then S2C_EnemyDespawn for a kill). The client
    // only supplies the aim direction. A puzzle torch struck before any entity stops a frost arrow instead
    // (game::CanLightTorches; a musket ball flies through): it is lit and S2C_TorchLit is broadcast. A musket ball (game::CanHitDarts) that meets a whole dartboard first breaks it
    // (S2C_DartGallery); arrows fly through the boards.
    void HandleFireArrow(const Connection& conn, std::span<const std::byte> packet);
    // A client reports a kill it saw. Checked against the room's own KillLedger (never trusted), answered with the
    // authoritative S2C_KillCount.
    void HandleKillReport(const Connection& conn, std::span<const std::byte> packet);


    void TickEnemies(float dt);
    // Starts the dart gallery when a player first stands in it, and runs its clock.
    void TickDarts(float dt);
    [[nodiscard]] ::net::S2C_DartGallery MakeDartState() const noexcept;
    template <::net::Packet T>
    void Broadcast(const T& packet) const noexcept;

    game::MapId m_map;
    std::array<RoomPlayer, kMaxPlayers> m_players{};
    game::enemy::EnemyPool m_enemies; // fixed pool; Type Object archetypes + FSM behaviour (Game/Enemy)
    game::TorchPuzzle m_torches;      // the map's puzzle torches (TorchPuzzle.h)
    game::DartGallery m_darts;        // the map's dart gallery gimmick (DartGallery.h)
    std::array<HostEntry, kMaxTrackedHosts> m_hosts{};
    std::uint32_t m_nextPlayerId = 1;
    std::uint32_t m_tickIndex = 0;
};

} // namespace server::room
