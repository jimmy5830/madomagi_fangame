#pragma once

// Fixed-capacity storage for every enemy in a room. Slots are reused; nothing is allocated after
// construction. Owned and mutated by one thread only (no locks): the server room thread, or the client's
// sim thread in the offline stand-in (LocalEnemyWorld) until the client is networked.

#include "Common/Combat/HitValidator.h"
#include "Common/Game/Enemy.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace game::enemy
{

inline constexpr std::uint32_t kMaxEnemies = 32;

enum class DamageResult : std::uint8_t
{
    Ignored, // unknown id, or already dead
    Damaged,
    Killed, // hp reached 0 -> now Dead (broadcast S2C_EnemyDespawn)
};

class EnemyPool
{
public:
    // Places a new enemy at `position` in Idle with full hp. Returns nullptr if the pool is full or the
    // archetype is invalid.
    Enemy* Spawn(game::EnemyArchetypeId archetype, const math::Vec3& position, float yaw) noexcept;

    // Runs every active enemy's FSM for one tick. Returns the number of events written to `out`.
    std::size_t Tick(const EnemyTickContext& ctx, std::span<EnemyEvent> out) noexcept;

    DamageResult ApplyDamage(std::uint32_t enemyId, std::uint16_t damage, std::uint32_t tick) noexcept;

    // Hit volumes of the living enemies, for HitValidator. Returns the number written to `out`.
    std::size_t CollectTargets(std::span<combat::TargetView> out) const noexcept;

    [[nodiscard]] Enemy* Find(std::uint32_t enemyId) noexcept;
    [[nodiscard]] const Enemy* Find(std::uint32_t enemyId) const noexcept;
    [[nodiscard]] std::span<const Enemy> Slots() const noexcept { return m_enemies; }
    [[nodiscard]] std::uint32_t AliveCount() const noexcept;

private:
    std::array<Enemy, kMaxEnemies> m_enemies{};
    std::uint32_t m_nextSerial = 1; // ids are never reused, so a stale id can't hit a newer enemy
};

} // namespace game::enemy
