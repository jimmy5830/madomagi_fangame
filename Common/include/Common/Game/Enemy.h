#pragma once

// One enemy instance. Fixed size for every kind (Type Object: the kind is just `archetype`), so all enemies
// live in one fixed array with no per-spawn or per-tick heap allocation.
// Shared: the server room (EnemyPool) is the authority; the client runs the same FSM only in its offline
// stand-in until it is networked (LocalEnemyWorld).

#include "Common/Game/BossLaser.h"
#include "Common/Game/EnemyArchetype.h"
#include "Common/Math/MathTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace game::enemy
{

struct Enemy
{
    bool active = false; // slot in use (alive or waiting to respawn)
    std::uint32_t entityId = 0;
    game::EnemyArchetypeId archetype = game::EnemyArchetypeId::Grunt;
    std::uint16_t hp = 0;
    math::Vec3 position{}; // feet, on the ground (y = 0)
    math::Vec3 home{};     // spawn point: Idle walks back here, respawn happens here
    float yaw = 0.0f;

    game::EnemyStateId state = game::EnemyStateId::Idle;
    std::uint32_t stateEnterTick = 0;
    std::uint32_t targetPlayerId = 0; // 0 = none
    std::uint32_t nextAttackTick = 0;

    // Multi-tick attack pattern (EnemyAttackPattern::Laser). Fixed size like the rest: no per-shot allocation.
    game::EnemyAttackPhase attackPhase = game::EnemyAttackPhase::None;
    std::uint32_t attackPhaseTick = 0; // tick the current phase began
    math::Vec3 aimPoint{};             // ground point the beam will strike (y = 0)
    std::array<std::uint32_t, game::BossLaserTuning::kMaxVictims> laserVictims{}; // players this shot already hit
    std::uint8_t laserVictimCount = 0;
    std::uint32_t boltSequence = 0; // bolts fired so far (EnemyAttackPattern::Bolt): names each one with the owner id

    [[nodiscard]] const game::EnemyArchetype& Type() const noexcept { return game::GetArchetype(archetype); }
    [[nodiscard]] bool IsAlive() const noexcept { return active && state != game::EnemyStateId::Dead; }
};

// A freshly spawned enemy: Idle at `position` (which becomes its home) with full hp.
[[nodiscard]] inline Enemy MakeEnemy(std::uint32_t entityId, game::EnemyArchetypeId archetype,
                                     const math::Vec3& position, float yaw) noexcept
{
    Enemy enemy;
    enemy.active = true;
    enemy.entityId = entityId;
    enemy.archetype = archetype;
    enemy.hp = enemy.Type().maxHp;
    enemy.position = {position.x, 0.0f, position.z};
    enemy.home = enemy.position;
    enemy.yaw = yaw;
    enemy.state = game::EnemyStateId::Idle;
    return enemy;
}

// Ticks the enemy has spent in its current attack phase at `tick` (for S2C_EnemyState), saturating at 0xFFFF.
[[nodiscard]] inline std::uint16_t AttackPhaseTicks(const Enemy& enemy, std::uint32_t tick) noexcept
{
    const std::uint32_t elapsed = tick > enemy.attackPhaseTick ? tick - enemy.attackPhaseTick : 0u;
    return static_cast<std::uint16_t>(elapsed < 0xFFFFu ? elapsed : 0xFFFFu);
}

// What the AI may chase: the room's live players, by value (no pointers into the room).
struct PlayerView
{
    std::uint32_t playerId;
    math::Vec3 position;
};

struct EnemyTickContext
{
    std::span<const PlayerView> players;
    std::uint32_t tick;
    float dt;
};

// Things the FSM (and the pool's bolts) want the room to act on (network, damage to players).
struct EnemyEvent
{
    enum class Kind : std::uint8_t
    {
        Attack,    // targetId (a player) takes `damage`; the room applies it and broadcasts S2C_PlayerHit
        Respawned, // the enemy is alive again at home -> broadcast S2C_EnemySpawn
        BoltFired, // enemyId shot bolt `sequence` from `position` along `direction` at targetId -> S2C_EnemyBoltFire
                   // (EnemyPool only reports the shots it could launch)
        BoltHit,   // that bolt struck targetId at `position`, `distance` along its path -> S2C_EnemyBoltHit; the
                   // room applies `damage` (the owner's attackDamage) only when it is above 0
    };
    Kind kind;
    std::uint32_t enemyId;
    std::uint32_t targetId;
    std::uint16_t damage;
    // Bolt events only.
    std::uint32_t sequence = 0;
    math::Vec3 position{};
    math::Vec3 direction{}; // unit
    float distance = 0.0f;
};

// Fixed-capacity event output: drops (and counts) events past capacity instead of allocating.
class EnemyEventSink
{
public:
    explicit EnemyEventSink(std::span<EnemyEvent> storage) noexcept : m_storage(storage) {}

    void Push(const EnemyEvent& event) noexcept
    {
        if (m_count < m_storage.size())
        {
            m_storage[m_count++] = event;
        }
        else
        {
            ++m_dropped;
        }
    }

    [[nodiscard]] std::size_t Count() const noexcept { return m_count; }
    [[nodiscard]] std::size_t Dropped() const noexcept { return m_dropped; }

private:
    std::span<EnemyEvent> m_storage;
    std::size_t m_count = 0;
    std::size_t m_dropped = 0;
};

} // namespace game::enemy
