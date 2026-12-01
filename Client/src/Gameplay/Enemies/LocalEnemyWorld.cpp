#include "Gameplay/Enemies/LocalEnemyWorld.h"

#include "Common/Combat/HitValidator.h"
#include "Common/Game/CombatClass.h"

#include <algorithm>
#include <array>

namespace client::gameplay
{

namespace
{

[[nodiscard]] net::S2C_EnemySpawn MakeEnemySpawn(const game::enemy::Enemy& e) noexcept
{
    auto spawn = net::MakePacket<net::S2C_EnemySpawn>();
    spawn.enemyId = e.entityId;
    spawn.archetype = e.archetype;
    spawn.position = e.position;
    spawn.yaw = e.yaw;
    spawn.hp = e.hp;
    return spawn;
}

} // namespace

LocalEnemyWorld::LocalEnemyWorld()
{
    m_views.reserve(game::enemy::kMaxEnemies); // the only allocation; spawns and despawns reuse it
    for (const game::EnemySpawn& entry : game::kEnemySpawns)
    {
        if (const game::enemy::Enemy* e = m_pool.Spawn(entry.archetype, entry.position, entry.yaw))
        {
            OnEnemySpawn(MakeEnemySpawn(*e));
        }
    }
}

void LocalEnemyWorld::Tick(const math::Vec3& playerFeet, bool chaseEnabled, std::uint32_t tick, float dt) noexcept
{
    const game::enemy::PlayerView self{kLocalPlayerId, playerFeet};
    const game::enemy::EnemyTickContext ctx{
        chaseEnabled ? std::span<const game::enemy::PlayerView>(&self, 1) : std::span<const game::enemy::PlayerView>{},
        tick, dt};

    std::array<game::enemy::EnemyEvent, game::enemy::kMaxEnemies> events{};
    const std::size_t eventCount = m_pool.Tick(ctx, events);
    for (std::size_t i = 0; i < eventCount; ++i)
    {
        // Attack events have no effect yet (no player hp). Respawns come back like the room's S2C_EnemySpawn.
        if (events[i].kind == game::enemy::EnemyEvent::Kind::Respawned)
        {
            if (const game::enemy::Enemy* e = m_pool.Find(events[i].enemyId))
            {
                OnEnemySpawn(MakeEnemySpawn(*e));
            }
        }
    }

    for (const game::enemy::Enemy& e : m_pool.Slots())
    {
        if (!e.IsAlive())
        {
            continue; // the room sends no state for dead enemies
        }
        auto state = net::MakePacket<net::S2C_EnemyState>();
        state.enemyId = e.entityId;
        state.serverTick = tick;
        state.position = e.position;
        state.yaw = e.yaw;
        state.hp = e.hp;
        state.state = e.state;
        OnEnemyState(state);
    }
}

std::optional<net::S2C_ArrowHit> LocalEnemyWorld::FireArrow(const net::C2S_FireArrow& packet,
                                                            const math::Vec3& shooterFeet, std::uint32_t tick) noexcept
{
    std::array<combat::TargetView, game::enemy::kMaxEnemies> targets{};
    const std::size_t count = m_pool.CollectTargets(targets);
    const auto hit =
        combat::ValidateArrow(kLocalPlayerId, shooterFeet, packet.aimDirection, std::span(targets.data(), count));
    if (!hit)
    {
        return std::nullopt;
    }

    constexpr std::uint16_t kDamage = game::FrostArcherTuning::kAppliedDamage;
    if (m_pool.ApplyDamage(hit->targetId, kDamage, tick) == game::enemy::DamageResult::Killed)
    {
        auto despawn = net::MakePacket<net::S2C_EnemyDespawn>();
        despawn.enemyId = hit->targetId;
        OnEnemyDespawn(despawn); // removal happens only through the despawn packet, as online
    }

    auto result = net::MakePacket<net::S2C_ArrowHit>();
    result.shooterId = kLocalPlayerId;
    result.inputSeq = packet.inputSeq;
    result.targetId = hit->targetId;
    result.damage = kDamage;
    result.impactPosition = hit->impactPosition;
    result.timeOfImpact = hit->timeOfImpact;
    return result;
}

void LocalEnemyWorld::OnEnemySpawn(const net::S2C_EnemySpawn& packet)
{
    const auto it = std::ranges::find(m_views, packet.enemyId, &EnemyBase::Id);
    if (it != m_views.end())
    {
        *it = EnemyBase(packet); // a respawn of an id we still show: start over from the spawn state
    }
    else if (m_views.size() < m_views.capacity())
    {
        m_views.emplace_back(packet);
    }
}

void LocalEnemyWorld::OnEnemyState(const net::S2C_EnemyState& packet) noexcept
{
    const auto it = std::ranges::find(m_views, packet.enemyId, &EnemyBase::Id);
    if (it != m_views.end())
    {
        it->ApplyState(packet);
    }
}

void LocalEnemyWorld::OnEnemyDespawn(const net::S2C_EnemyDespawn& packet) noexcept
{
    std::erase_if(m_views, [&](const EnemyBase& view) { return view.Id() == packet.enemyId; });
}

} // namespace client::gameplay
