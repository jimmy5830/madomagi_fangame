#include "Gameplay/Enemies/LocalEnemyWorld.h"

#include "Common/Combat/HitValidator.h"
#include "Common/Game/CombatClass.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstddef>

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

LocalEnemyWorld::LocalEnemyWorld(game::MapId map)
{
    m_views.reserve(game::enemy::kMaxEnemies); // the only allocation; spawns, despawns and map loads reuse it
    LoadMap(map);
}

void LocalEnemyWorld::LoadMap(game::MapId map)
{
    m_pool.Clear();
    m_views.clear(); // keeps the capacity
    m_playerHp = game::PlayerTuning::kMaxHp;
    m_map = map;
    m_torches.Load(game::GetMap(map).torches);
    m_darts.Load(game::GetMap(map).dartGalleries);
    for (const game::EnemySpawn& entry : game::GetMap(map).enemySpawns)
    {
        if (const game::enemy::Enemy* e = m_pool.Spawn(entry.archetype, entry.position, entry.yaw))
        {
            OnEnemySpawn(MakeEnemySpawn(*e));
        }
    }
}

void LocalEnemyWorld::Tick(const math::Vec3& playerFeet, bool chaseEnabled, std::uint32_t tick, float dt,
                           EnemyTickPackets& out) noexcept
{
    const game::enemy::PlayerView self{kLocalPlayerId, playerFeet};
    const bool visible = chaseEnabled && m_playerHp > 0; // GameRoom::TickEnemies skips downed players too
    const game::enemy::EnemyTickContext ctx{
        visible ? std::span<const game::enemy::PlayerView>(&self, 1) : std::span<const game::enemy::PlayerView>{},
        tick, dt};

    // The dart gallery (GameRoom::TickDarts): the player stepping in starts it, then its clock runs.
    if (m_darts.TryStart(playerFeet))
    {
        OutputDebugStringA("[Darts] entered the gallery: the boards fly\n");
    }
    m_darts.Tick(dt);

    std::array<game::enemy::EnemyEvent, game::enemy::kMaxEventsPerTick> events{};
    const std::size_t eventCount = m_pool.Tick(ctx, events);
    for (std::size_t i = 0; i < eventCount; ++i)
    {
        const game::enemy::EnemyEvent& event = events[i];
        switch (event.kind)
        {
        case game::enemy::EnemyEvent::Kind::Respawned: // comes back like the room's S2C_EnemySpawn
            if (const game::enemy::Enemy* e = m_pool.Find(event.enemyId))
            {
                OnEnemySpawn(MakeEnemySpawn(*e));
            }
            break;
        case game::enemy::EnemyEvent::Kind::Attack: // GameRoom::ApplyDamage for a player id
            DamagePlayer(event, out);
            break;
        case game::enemy::EnemyEvent::Kind::BoltFired:
        {
            auto fire = net::MakePacket<net::S2C_EnemyBoltFire>();
            fire.enemyId = event.enemyId;
            fire.sequence = event.sequence;
            fire.serverTick = tick;
            fire.origin = event.position;
            fire.direction = event.direction;
            out.boltFires.Push(fire);
            break;
        }
        case game::enemy::EnemyEvent::Kind::BoltHit:
        {
            auto hit = net::MakePacket<net::S2C_EnemyBoltHit>();
            hit.enemyId = event.enemyId;
            hit.sequence = event.sequence;
            hit.playerId = event.targetId;
            hit.damage = event.damage;
            hit.impactPosition = event.position;
            hit.distance = event.distance;
            out.boltHits.Push(hit);
            if (event.damage > 0) // same rule as the room: a 0-damage bolt is shown, but costs no hp
            {
                DamagePlayer(event, out);
            }
            break;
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
        state.attackPhase = e.attackPhase;
        state.attackPhaseTicks = game::enemy::AttackPhaseTicks(e, tick);
        state.aimPoint = e.aimPoint;
        OnEnemyState(state);
    }
}

void LocalEnemyWorld::DamagePlayer(const game::enemy::EnemyEvent& event, EnemyTickPackets& out) noexcept
{
    if (event.targetId != kLocalPlayerId || m_playerHp == 0)
    {
        return;
    }
    m_playerHp = static_cast<std::uint16_t>(event.damage < m_playerHp ? m_playerHp - event.damage : 0);
    auto hit = net::MakePacket<net::S2C_PlayerHit>();
    hit.playerId = kLocalPlayerId;
    hit.attackerId = event.enemyId;
    hit.damage = event.damage;
    hit.hp = m_playerHp;
    out.playerHits.Push(hit);
}

bool LocalEnemyWorld::DebugClearDarts() noexcept
{
    bool changed = false;
    if (m_darts.GetState() == game::DartGallery::State::Waiting)
    {
        m_darts.Adopt(game::DartGallery::State::Running, 0, 0.0f);
    }
    for (std::size_t i = 0; i < game::DartGallery::kCount; ++i)
    {
        changed |= m_darts.Hit(i);
    }
    if (m_torches.HasGated())
    {
        changed |= m_torches.Unlock();
    }
    return changed;
}

ArrowOutcome LocalEnemyWorld::FireArrow(const net::C2S_FireArrow& packet, const math::Vec3& shooterFeet,
                                        game::ClassType shooterClass, std::uint32_t tick) noexcept
{
    std::array<combat::TargetView, game::enemy::kMaxEnemies> targets{};
    const std::size_t count = m_pool.CollectTargets(targets);
    // Same rules as the room: the map's walls stop the arrow ...
    const auto wall = combat::ValidateArrowWalls(shooterFeet, packet.aimDirection, game::GetMap(m_map).walls);
    auto hit =
        combat::ValidateArrow(kLocalPlayerId, shooterFeet, packet.aimDirection, std::span(targets.data(), count));
    if (hit && !combat::BeforeWall(hit->timeOfImpact, wall))
    {
        hit.reset();
    }
    ArrowOutcome outcome;

    // ... a torch struck before any enemy (and any wall) stops a frost arrow and is lit (a musket ball flies through,
    // CanLightTorches) ...
    std::array<collision::Capsule, game::TorchPuzzle::kMaxTorches> torchVolumes{};
    std::array<std::uint8_t, game::TorchPuzzle::kMaxTorches> torchIndices{};
    const std::size_t torchCount =
        game::CanLightTorches(shooterClass) ? m_torches.CollectHitVolumes(torchVolumes, torchIndices) : 0;
    auto torch =
        combat::ValidateArrowStatic(shooterFeet, packet.aimDirection, std::span(torchVolumes.data(), torchCount));
    if (torch && !combat::BeforeWall(torch->timeOfImpact, wall))
    {
        torch.reset();
    }

    // ... and a musket ball breaks a dartboard it meets before anything else (arrows fly through them).
    if (game::CanHitDarts(shooterClass))
    {
        std::array<collision::Capsule, game::DartGallery::kCount> dartVolumes{};
        std::array<std::uint8_t, game::DartGallery::kCount> dartIndices{};
        const std::size_t dartCount = m_darts.CollectHitVolumes(dartVolumes, dartIndices);
        const auto dart =
            combat::ValidateArrowStatic(shooterFeet, packet.aimDirection, std::span(dartVolumes.data(), dartCount));
        if (dart && combat::BeforeWall(dart->timeOfImpact, wall) && (!hit || dart->timeOfImpact < hit->timeOfImpact) &&
            (!torch || dart->timeOfImpact < torch->timeOfImpact))
        {
            const std::uint8_t board = dartIndices[dart->index];
            (void)m_darts.Hit(board);
            if (m_darts.Cleared())
            {
                (void)m_torches.Unlock();
            }
            auto result = net::MakePacket<net::S2C_DartGallery>();
            result.shooterId = kLocalPlayerId;
            result.inputSeq = packet.inputSeq;
            result.dartIndex = board;
            result.state = static_cast<std::uint8_t>(m_darts.GetState());
            result.hitMask = m_darts.HitMask();
            result.seconds = m_darts.Seconds();
            result.impactPosition = dart->impactPosition;
            result.timeOfImpact = dart->timeOfImpact;
            outcome.dart = result;
            return outcome;
        }
    }

    if (torch && (!hit || torch->timeOfImpact < hit->timeOfImpact))
    {
        const std::uint8_t index = torchIndices[torch->index];
        auto lit = net::MakePacket<net::S2C_TorchLit>();
        lit.shooterId = kLocalPlayerId;
        lit.inputSeq = packet.inputSeq;
        lit.torchIndex = index;
        lit.newlyLit = m_torches.Light(index) ? 1 : 0;
        lit.litMask = m_torches.LitMask();
        lit.impactPosition = torch->impactPosition;
        lit.timeOfImpact = torch->timeOfImpact;
        outcome.torch = lit;
        return outcome;
    }
    if (!hit)
    {
        return outcome;
    }

    // Same rule as the room: the class's own damage on a body, kWeakPointDamage on an exposed weak point.
    const std::uint16_t damage = game::RangedDamage(shooterClass, hit->weakPoint);
    auto result = net::MakePacket<net::S2C_ArrowHit>();
    result.shooterId = kLocalPlayerId;
    result.inputSeq = packet.inputSeq;
    result.targetId = hit->targetId;
    result.damage = damage;
    result.impactPosition = hit->impactPosition;
    result.timeOfImpact = hit->timeOfImpact;
    result.weakPoint = hit->weakPoint ? 1 : 0;
    outcome.hit = result;
    const auto view = std::ranges::find(m_views, hit->targetId, &EnemyBase::Id);
    if (view != m_views.end())
    {
        outcome.targetArchetype = view->ArchetypeId();
    }

    if (m_pool.ApplyDamage(hit->targetId, damage, tick) == game::enemy::DamageResult::Killed)
    {
        m_kills.Credit(hit->targetId);
        if (view != m_views.end())
        {
            outcome.killedView = *view; // copied before the despawn below erases it
        }
        auto despawn = net::MakePacket<net::S2C_EnemyDespawn>();
        despawn.enemyId = hit->targetId;
        OnEnemyDespawn(despawn); // removal happens only through the despawn packet, as online
        outcome.despawn = despawn;
    }
    return outcome;
}

SlashOutcome LocalEnemyWorld::SwordSlash(const net::C2S_SwordSlash& packet, const math::Vec3& attackerFeet,
                                         std::uint32_t tick) noexcept
{
    std::array<combat::TargetView, game::enemy::kMaxEnemies> targets{};
    const std::size_t count = m_pool.CollectTargets(targets);
    std::array<std::uint32_t, game::enemy::kMaxEnemies> hitIds{};
    const std::size_t hits = combat::ValidateSlash(kLocalPlayerId, attackerFeet, packet.swingYaw,
                                                   std::span(targets.data(), count), hitIds);

    SlashOutcome outcome;
    const math::Vec3 pivot = attackerFeet + math::Vec3{0.0f, game::CharacterBounds::kAttackHeight, 0.0f};
    for (std::size_t i = 0; i < hits; ++i)
    {
        const std::uint32_t id = hitIds[i];
        const auto target = std::ranges::find(targets.begin(), targets.begin() + static_cast<std::ptrdiff_t>(count),
                                              id, &combat::TargetView::entityId);
        SlashStrike strike;
        strike.hit = net::MakePacket<net::S2C_SlashHit>();
        strike.hit.attackerId = kLocalPlayerId;
        strike.hit.targetId = id;
        strike.hit.damage = game::LightningSwordsmanTuning::kSlashDamage;
        // Where the blade meets the body: the point of the target's capsule axis nearest the sword pivot, pushed
        // out to its surface toward the attacker.
        math::Vec3 at = pivot;
        if (target != targets.begin() + static_cast<std::ptrdiff_t>(count))
        {
            const collision::Capsule& c = target->bounds;
            const math::Vec3 axis = c.b - c.a;
            const float lengthSq = math::LengthSq(axis);
            const float t = lengthSq > 0.0f ? std::clamp(math::Dot(pivot - c.a, axis) / lengthSq, 0.0f, 1.0f) : 0.0f;
            const math::Vec3 onAxis = c.a + axis * t;
            const math::Vec3 out = pivot - onAxis;
            at = math::LengthSq(out) > 1e-6f ? onAxis + math::Normalize(out) * c.radius : onAxis;
        }
        strike.hit.hitPosition = at;
        const auto view = std::ranges::find(m_views, id, &EnemyBase::Id);
        if (view != m_views.end())
        {
            strike.targetArchetype = view->ArchetypeId();
        }
        if (m_pool.ApplyDamage(id, strike.hit.damage, tick) == game::enemy::DamageResult::Killed)
        {
            m_kills.Credit(id);
            auto despawn = net::MakePacket<net::S2C_EnemyDespawn>();
            despawn.enemyId = id;
            OnEnemyDespawn(despawn);
            strike.despawn = despawn;
        }
        outcome.Push(strike);
    }
    return outcome;
}

net::S2C_KillCount LocalEnemyWorld::ReportKill(const net::C2S_KillReport& packet) noexcept
{
    if (!m_kills.Confirm(packet.enemyId))
    {
        OutputDebugStringA("[Room] kill report rejected (not credited, or already reported)\n");
    }
    auto count = net::MakePacket<net::S2C_KillCount>();
    count.playerId = kLocalPlayerId;
    count.killCount = m_kills.Kills();
    return count;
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
