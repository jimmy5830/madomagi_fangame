#include "Common/Game/EnemyPool.h"

#include "Common/Game/EnemyFsm.h"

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
    for (Enemy& enemy : m_enemies)
    {
        if (enemy.active)
        {
            game::enemy::StepEnemy(enemy, ctx, events);
        }
    }
    return events.Count();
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
        out[count++] = {enemy.entityId, enemy.position, game::MakeEnemyCapsule(enemy.archetype, enemy.position)};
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
