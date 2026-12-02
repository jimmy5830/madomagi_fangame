#pragma once

// The local player's monster kill count, as shown on the HUD ("Count : N").
//
//   S2C_ArrowHit / S2C_SlashHit (attacker = me) ──▶ remember the target
//   S2C_EnemyDespawn of a remembered target ──▶ my kill: count + 1, send C2S_KillReport to the room
//   S2C_KillCount (player = me) ──▶ adopt the room's authoritative count
//
// The +1 on the despawn is a prediction so the HUD reacts at once; the room's S2C_KillCount always wins.
// Fixed size, no allocation.

#include "Common/Net/Packets.h"

#include <array>
#include <cstdint>
#include <optional>

namespace client::gameplay
{

class KillCounter
{
public:
    explicit KillCounter(std::uint32_t localPlayerId) noexcept : m_localPlayerId(localPlayerId) {}

    void OnArrowHit(const net::S2C_ArrowHit& hit) noexcept;
    void OnSlashHit(const net::S2C_SlashHit& hit) noexcept;
    // Returns the report to send when the despawned enemy was hit by this player.
    [[nodiscard]] std::optional<net::C2S_KillReport> OnEnemyDespawn(const net::S2C_EnemyDespawn& despawn) noexcept;
    void OnKillCount(const net::S2C_KillCount& count) noexcept;

    [[nodiscard]] std::uint32_t Count() const noexcept { return m_count; }

private:
    void Remember(std::uint32_t attackerId, std::uint32_t targetId) noexcept;

    static constexpr std::size_t kRecentHits = 8;

    std::uint32_t m_localPlayerId;
    std::array<std::uint32_t, kRecentHits> m_recentTargets{}; // 0 = empty
    std::size_t m_nextTarget = 0;
    std::uint32_t m_count = 0;
};

} // namespace client::gameplay
