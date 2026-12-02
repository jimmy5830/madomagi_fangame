#pragma once

// Fixed-capacity storage for every enemy in a room. Slots are reused; nothing is allocated after
// construction. Owned and mutated by one thread only (no locks): the server room thread, or the client's
// sim thread in the offline stand-in (LocalEnemyWorld) until the client is networked.

#include "Common/Combat/HitValidator.h"
#include "Common/Game/Enemy.h"
#include "Common/Game/Projectile.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace game::enemy
{

inline constexpr std::uint32_t kMaxEnemies = 32;
inline constexpr std::size_t kMaxBolts = game::ProjectilePool::kCapacity; // ranged enemy bolts in flight per room
// Room-side event buffer for one Tick: every enemy's FSM event plus a hit for every bolt in flight.
inline constexpr std::size_t kMaxEventsPerTick = kMaxEnemies + kMaxBolts;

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

    // Removes every enemy and every bolt in flight (a map unload). The id serial keeps counting, so an id from before
    // the clear (a kill ledger entry, an arrow in flight) can never name an enemy spawned after it.
    void Clear() noexcept
    {
        m_enemies.fill(Enemy{});
        m_bolts = game::ProjectilePool{};
    }

    // One tick: first the bolts already in flight move and are swept against ctx.players (BoltHit), then every
    // active enemy's FSM runs and the bolts it fired are launched (BoltFired; a shot with no free bolt slot is
    // dropped without an event). Returns the number of events written to `out` (size it kMaxEventsPerTick).
    std::size_t Tick(const EnemyTickContext& ctx, std::span<EnemyEvent> out) noexcept;

    // Ranged enemy bolts (EnemyBolt.h) in flight, ownerId = enemy id, sequence = its shot number.
    [[nodiscard]] std::span<const game::Projectile> Bolts() const noexcept { return m_bolts.Slots(); }

    DamageResult ApplyDamage(std::uint32_t enemyId, std::uint16_t damage, std::uint32_t tick) noexcept;

    // Hit volumes of the living enemies, for HitValidator. Returns the number written to `out`.
    std::size_t CollectTargets(std::span<combat::TargetView> out) const noexcept;

    [[nodiscard]] Enemy* Find(std::uint32_t enemyId) noexcept;
    [[nodiscard]] const Enemy* Find(std::uint32_t enemyId) const noexcept;
    [[nodiscard]] std::span<const Enemy> Slots() const noexcept { return m_enemies; }
    [[nodiscard]] std::uint32_t AliveCount() const noexcept;

private:
    void StepBolts(const EnemyTickContext& ctx, EnemyEventSink& events) noexcept;
    [[nodiscard]] std::size_t LaunchBolts(std::span<EnemyEvent> events) noexcept;

    std::array<Enemy, kMaxEnemies> m_enemies{};
    game::ProjectilePool m_bolts;
    std::uint32_t m_nextSerial = 1; // ids are never reused, so a stale id can't hit a newer enemy
};

} // namespace game::enemy
