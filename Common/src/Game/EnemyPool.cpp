#include "Common/Game/EnemyPool.h"

#include "Common/Collision/Intersect.h"
#include "Common/Game/CombatClass.h"
#include "Common/Game/EnemyBolt.h"
#include "Common/Game/EnemyFsm.h"

#include <cmath>

namespace game::enemy
{

Enemy* EnemyPool::Spawn(game::EnemyArchetypeId archetype, const math::Vec3& position, float yaw) noexcept
{
    if (!game::IsValidArchetype(static_cast<std::uint8_t>(archetype)))
    {
        return nullptr;
    }
    for (Enemy& slot : m_enemies)
    {
        if (slot.active)
        {
            continue;
        }
        slot = game::enemy::MakeEnemy(game::MakeEnemyId(m_nextSerial++), archetype, position, yaw);
        return &slot;
    }
    return nullptr;
}

std::size_t EnemyPool::Tick(const EnemyTickContext& ctx, std::span<EnemyEvent> out) noexcept
{
    game::enemy::EnemyEventSink events(out);
    StepBolts(ctx, events); // bolts fired on earlier ticks; this tick's shots start at the muzzle and move next tick
    for (Enemy& enemy : m_enemies)
    {
        if (enemy.active)
        {
            game::enemy::StepEnemy(enemy, ctx, events);
        }
    }
    return LaunchBolts(out.first(events.Count()));
}

void EnemyPool::StepBolts(const EnemyTickContext& ctx, EnemyEventSink& events) noexcept
{
    for (const game::Projectile& bolt : m_bolts.Slots())
    {
        if (!bolt.active || bolt.stopped)
        {
            continue;
        }
        // This tick's step as a swept sphere; the earliest player capsule it touches stops the bolt there.
        const float step = std::fmin(bolt.speed * ctx.dt, bolt.endDistance - bolt.travelled);
        const collision::Segment path{bolt.position, bolt.position + bolt.direction * step};
        const PlayerView* victim = nullptr;
        collision::SweepHit first{2.0f, {}};
        for (const PlayerView& player : ctx.players)
        {
            collision::SweepHit hit{};
            if (collision::SweptSphereVsCapsule(path, game::EnemyBoltTuning::kRadius,
                                                game::MakeCharacterCapsule(player.position), hit) &&
                hit.t < first.t)
            {
                first = hit;
                victim = &player;
            }
        }
        if (victim == nullptr)
        {
            continue;
        }
        const float distance = bolt.travelled + first.t * step;
        const Enemy* owner = Find(bolt.ownerId);
        EnemyEvent hit{EnemyEvent::Kind::BoltHit, bolt.ownerId, victim->playerId,
                       owner != nullptr ? owner->Type().attackDamage : std::uint16_t{0}};
        hit.sequence = bolt.sequence;
        hit.position = first.position;
        hit.direction = bolt.direction;
        hit.distance = distance;
        events.Push(hit);
        (void)m_bolts.SetImpact(bolt.ownerId, bolt.sequence, distance);
    }
    m_bolts.Tick(ctx.dt);
}

std::size_t EnemyPool::LaunchBolts(std::span<EnemyEvent> events) noexcept
{
    std::size_t kept = 0;
    for (const EnemyEvent& event : events)
    {
        if (event.kind == EnemyEvent::Kind::BoltFired &&
            m_bolts.Fire(event.enemyId, event.sequence, event.position, event.direction,
                         game::EnemyBoltTuning::kSpeed, game::EnemyBoltTuning::kMaxRange) == nullptr)
        {
            continue; // every bolt slot is in flight: the shot is dropped, and nobody is told it was fired
        }
        events[kept++] = event;
    }
    return kept;
}

DamageResult EnemyPool::ApplyDamage(std::uint32_t enemyId, std::uint16_t damage, std::uint32_t tick) noexcept
{
    Enemy* enemy = Find(enemyId);
    if (enemy == nullptr || !enemy->IsAlive())
    {
        return DamageResult::Ignored;
    }
    if (damage < enemy->hp)
    {
        enemy->hp = static_cast<std::uint16_t>(enemy->hp - damage);
        return DamageResult::Damaged;
    }
    game::enemy::ChangeState(*enemy, game::EnemyStateId::Dead, EnemyTickContext{{}, tick, 0.0f});
    return DamageResult::Killed;
}

std::size_t EnemyPool::CollectTargets(std::span<combat::TargetView> out) const noexcept
{
    std::size_t count = 0;
    for (const Enemy& enemy : m_enemies)
    {
        if (!enemy.IsAlive() || count >= out.size())
        {
            continue;
        }
        combat::TargetView& view = out[count++];
        view = {enemy.entityId, enemy.position, game::MakeEnemyCapsule(enemy.archetype, enemy.position)};
        if (enemy.attackPhase == game::EnemyAttackPhase::Exposed)
        {
            view.hasWeakPoint = true;
            view.weakPoint = game::LaserWeakPoint(enemy.position, enemy.yaw);
        }
    }
    return count;
}

Enemy* EnemyPool::Find(std::uint32_t enemyId) noexcept
{
    for (Enemy& enemy : m_enemies)
    {
        if (enemy.active && enemy.entityId == enemyId)
        {
            return &enemy;
        }
    }
    return nullptr;
}

const Enemy* EnemyPool::Find(std::uint32_t enemyId) const noexcept
{
    return const_cast<EnemyPool*>(this)->Find(enemyId);
}

std::uint32_t EnemyPool::AliveCount() const noexcept
{
    std::uint32_t count = 0;
    for (const Enemy& enemy : m_enemies)
    {
        count += enemy.IsAlive() ? 1u : 0u;
    }
    return count;
}

} // namespace game::enemy
