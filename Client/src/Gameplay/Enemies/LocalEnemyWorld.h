#pragma once

// Offline stand-in for the server room's enemies, used until the client has a network worker.
// It owns the SAME fixed pool, FSM and hit validation as the server (game::enemy::EnemyPool, combat::ValidateArrow)
// and feeds the result through the real replication path: S2C_EnemySpawn / S2C_EnemyState / S2C_EnemyDespawn
// into the EnemyBase views the renderer reads. When the client is networked, this class is dropped and the same
// three On* handlers are fed by packets from the room instead.

#include "Common/Game/EnemyPool.h"
#include "Common/Net/Packets.h"
#include "Gameplay/Enemies/EnemyBase.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace client::gameplay
{

class LocalEnemyWorld
{
public:
    static constexpr std::uint32_t kLocalPlayerId = 1; // what the room would assign the first player

    // Spawns game::kEnemySpawns exactly like GameRoom does (same ids, same S2C_EnemySpawn path).
    LocalEnemyWorld();

    // One fixed tick. With `chaseEnabled` false the player is hidden from the AI, so enemies drop their
    // target and walk back to their spawn point.
    void Tick(const math::Vec3& playerFeet, bool chaseEnabled, std::uint32_t tick, float dt) noexcept;

    // What the room does with a C2S_FireArrow (GameRoom::HandleFireArrow): validates the shot from the shooter's
    // feet with the shared combat::ValidateArrow and kills the first enemy on the path. Returns the S2C_ArrowHit the
    // room would broadcast (nullopt on a miss); the S2C_EnemyDespawn of a kill is applied to the views here.
    [[nodiscard]] std::optional<net::S2C_ArrowHit> FireArrow(const net::C2S_FireArrow& packet,
                                                             const math::Vec3& shooterFeet,
                                                             std::uint32_t tick) noexcept;

    [[nodiscard]] std::span<const EnemyBase> Enemies() const noexcept { return m_views; }

private:
    // Client replication handlers (the network worker will call these with received packets).
    void OnEnemySpawn(const net::S2C_EnemySpawn& packet);
    void OnEnemyState(const net::S2C_EnemyState& packet) noexcept;
    void OnEnemyDespawn(const net::S2C_EnemyDespawn& packet) noexcept;

    game::enemy::EnemyPool m_pool; // authority (offline)
    std::vector<EnemyBase> m_views; // what the renderer reads; capacity reserved once, never grows past it
};

} // namespace client::gameplay
