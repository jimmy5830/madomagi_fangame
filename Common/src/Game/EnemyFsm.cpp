#include "Common/Game/EnemyFsm.h"

#include "Common/Game/EnemyBolt.h"
#include "Common/Game/SimConfig.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace game::enemy
{

using game::EnemyStateId;
using math::Vec3;

namespace
{

constexpr float kHomeTolerance = 0.1f;      // m: close enough to the spawn point to stand still
constexpr float kAttackExitFactor = 1.25f;  // hysteresis: leave Attack only beyond 1.25 x attackRange

[[nodiscard]] float PlanarDistance(const Vec3& a, const Vec3& b) noexcept
{
    const float dx = b.x - a.x;
    const float dz = b.z - a.z;
    return std::sqrt(dx * dx + dz * dz);
}

void FaceToward(Enemy& enemy, const Vec3& point) noexcept
{
    const float dx = point.x - enemy.position.x;
    const float dz = point.z - enemy.position.z;
    if (dx * dx + dz * dz > math::kEpsilon)
    {
        enemy.yaw = std::atan2(dx, dz); // yaw 0 faces +Z, same convention as players
    }
}

// Moves on the ground toward `goal`, stopping `stopDistance` short of it; never overshoots.
void MoveToward(Enemy& enemy, const Vec3& goal, float stopDistance, float dt) noexcept
{
    constexpr float kEdge = game::MovementTuning::kArenaHalfExtent;

    FaceToward(enemy, goal);
    const float distance = PlanarDistance(enemy.position, goal);
    const float step = std::fmin(enemy.Type().moveSpeed * dt, distance - stopDistance);
    if (step <= 0.0f)
    {
        return;
    }
    enemy.position.x = math::Clamp(enemy.position.x + (goal.x - enemy.position.x) / distance * step, -kEdge, kEdge);
    enemy.position.z = math::Clamp(enemy.position.z + (goal.z - enemy.position.z) / distance * step, -kEdge, kEdge);
    enemy.position.y = 0.0f;
}

[[nodiscard]] const PlayerView* FindPlayer(std::span<const PlayerView> players, std::uint32_t id) noexcept
{
    for (const PlayerView& player : players)
    {
        if (player.playerId == id)
        {
            return &player;
        }
    }
    return nullptr;
}

[[nodiscard]] const PlayerView* NearestPlayerWithin(std::span<const PlayerView> players, const Vec3& from,
                                                    float radius) noexcept
{
    const PlayerView* best = nullptr;
    float bestDistance = radius;
    for (const PlayerView& player : players)
    {
        const float distance = PlanarDistance(from, player.position);
        if (distance <= bestDistance)
        {
            best = &player;
            bestDistance = distance;
        }
    }
    return best;
}

// ----- States -------------------------------------------------------------------------------------------
class IdleState final : public EnemyStateBase
{
public:
    void Enter(Enemy& enemy, const EnemyTickContext&) const noexcept override { enemy.targetPlayerId = 0; }

    EnemyStateId Update(Enemy& enemy, const EnemyTickContext& ctx, EnemyEventSink&) const noexcept override
    {
        if (const PlayerView* player = NearestPlayerWithin(ctx.players, enemy.position, enemy.Type().aggroRadius))
        {
            enemy.targetPlayerId = player->playerId;
            return EnemyStateId::Chase;
        }
        MoveToward(enemy, enemy.home, kHomeTolerance, ctx.dt); // walk back after losing a target
        return EnemyStateId::Idle;
    }
};

class ChaseState final : public EnemyStateBase
{
public:
    EnemyStateId Update(Enemy& enemy, const EnemyTickContext& ctx, EnemyEventSink&) const noexcept override
    {
        const PlayerView* target = FindPlayer(ctx.players, enemy.targetPlayerId);
        if (target == nullptr || PlanarDistance(enemy.position, target->position) > enemy.Type().loseRadius)
        {
            return EnemyStateId::Idle; // target left the room or ran away
        }
        if (PlanarDistance(enemy.position, target->position) <= enemy.Type().attackRange)
        {
            return EnemyStateId::Attack;
        }
        MoveToward(enemy, target->position, enemy.Type().attackRange * 0.9f, ctx.dt);
        return EnemyStateId::Chase;
    }
};

void EnterAttackPhase(Enemy& enemy, game::EnemyAttackPhase phase, std::uint32_t tick) noexcept
{
    enemy.attackPhase = phase;
    enemy.attackPhaseTick = tick;
}

// Slides the laser's ground aim point after the target, no faster than `speed` (m/s), and turns the boss to face
// it. Does nothing to the aim when the target has left the room (the shot carries on where it was).
void TrackAim(Enemy& enemy, const EnemyTickContext& ctx, float speed) noexcept
{
    if (const PlayerView* target = FindPlayer(ctx.players, enemy.targetPlayerId))
    {
        constexpr float kEdge = game::MovementTuning::kArenaHalfExtent;
        const Vec3 goal{target->position.x, 0.0f, target->position.z};
        const float gap = PlanarDistance(enemy.aimPoint, goal);
        const float step = std::fmin(speed * ctx.dt, gap);
        if (gap > math::kEpsilon)
        {
            enemy.aimPoint.x = math::Clamp(enemy.aimPoint.x + (goal.x - enemy.aimPoint.x) / gap * step, -kEdge, kEdge);
            enemy.aimPoint.z = math::Clamp(enemy.aimPoint.z + (goal.z - enemy.aimPoint.z) / gap * step, -kEdge, kEdge);
        }
    }
    FaceToward(enemy, enemy.aimPoint);
}

// Laser pattern, one tick of a shot already started (BossLaser.h). The boss holds still and is committed:
// the shot finishes even if the target runs off or leaves the room.
void StepLaser(Enemy& enemy, const EnemyTickContext& ctx, EnemyEventSink& events) noexcept
{
    using Tuning = game::BossLaserTuning;
    using Phase = game::EnemyAttackPhase;
    const std::uint32_t elapsed = ctx.tick - enemy.attackPhaseTick;
    switch (enemy.attackPhase)
    {
    case Phase::Charge:
        // The aim slides after the target, no faster than kTrackSpeed, and the boss turns to follow it.
        TrackAim(enemy, ctx, Tuning::kTrackSpeed);
        if (elapsed + 1 >= Tuning::kChargeTicks)
        {
            EnterAttackPhase(enemy, Phase::Lock, ctx.tick + 1);
        }
        break;
    case Phase::Lock:
        if (elapsed + 1 >= Tuning::kLockTicks)
        {
            EnterAttackPhase(enemy, Phase::Fire, ctx.tick + 1);
            enemy.laserVictimCount = 0;
        }
        break;
    case Phase::Fire:
    {
        // The live beam crawls after the target at kFireTrackSpeed (the boss turns with it, so the emitter swings
        // too), then every tick anyone inside it is hit, each player once per shot.
        TrackAim(enemy, ctx, Tuning::kFireTrackSpeed);
        const Vec3 emitter = game::LaserEmitter(enemy.position, enemy.yaw);
        for (const PlayerView& player : ctx.players)
        {
            const auto victims = std::span(enemy.laserVictims.data(), enemy.laserVictimCount);
            if (std::ranges::find(victims, player.playerId) != victims.end() ||
                enemy.laserVictimCount >= enemy.laserVictims.size() ||
                !game::LaserHitsPlayer(emitter, enemy.aimPoint, player.position))
            {
                continue;
            }
            enemy.laserVictims[enemy.laserVictimCount++] = player.playerId;
            events.Push({EnemyEvent::Kind::Attack, enemy.entityId, player.playerId, enemy.Type().attackDamage});
        }
        if (elapsed + 1 >= Tuning::kFireTicks)
        {
            EnterAttackPhase(enemy, Phase::Exposed, ctx.tick + 1);
        }
        break;
    }
    case Phase::Exposed:
        // The spent orb is the weak point (EnemyPool::CollectTargets): the boss holds still, so it stays where
        // the players saw the beam leave.
        if (elapsed + 1 >= Tuning::kExposedTicks)
        {
            EnterAttackPhase(enemy, Phase::None, ctx.tick + 1);
            enemy.nextAttackTick = ctx.tick + 1 + enemy.Type().attackCooldownTicks;
        }
        break;
    case Phase::None:
    case Phase::Count:
        break;
    }
}

class AttackState final : public EnemyStateBase
{
public:
    void Enter(Enemy& enemy, const EnemyTickContext& ctx) const noexcept override
    {
        EnterAttackPhase(enemy, game::EnemyAttackPhase::None, ctx.tick);
    }

    EnemyStateId Update(Enemy& enemy, const EnemyTickContext& ctx, EnemyEventSink& events) const noexcept override
    {
        const game::EnemyArchetype& type = enemy.Type();
        if (enemy.attackPhase != game::EnemyAttackPhase::None)
        {
            StepLaser(enemy, ctx, events); // a shot in progress always runs to its end
            return EnemyStateId::Attack;
        }

        const PlayerView* target = FindPlayer(ctx.players, enemy.targetPlayerId);
        if (target == nullptr)
        {
            return EnemyStateId::Idle;
        }
        if (PlanarDistance(enemy.position, target->position) > type.attackRange * kAttackExitFactor)
        {
            return EnemyStateId::Chase;
        }

        FaceToward(enemy, target->position);
        if (ctx.tick < enemy.nextAttackTick)
        {
            return EnemyStateId::Attack;
        }
        switch (type.attackPattern)
        {
        case game::EnemyAttackPattern::None:
            break;
        case game::EnemyAttackPattern::Strike:
            events.Push({EnemyEvent::Kind::Attack, enemy.entityId, target->playerId, type.attackDamage});
            enemy.nextAttackTick = ctx.tick + type.attackCooldownTicks;
            break;
        case game::EnemyAttackPattern::Bolt:
        {
            // A straight shot at where the target stands now (not homing); EnemyPool flies it and reports the hit.
            const Vec3 muzzle = game::BoltMuzzle(enemy.position, enemy.yaw);
            EnemyEvent shot{EnemyEvent::Kind::BoltFired, enemy.entityId, target->playerId, type.attackDamage};
            shot.sequence = ++enemy.boltSequence;
            shot.position = muzzle;
            shot.direction = math::Normalize(game::BoltAimPoint(target->position) - muzzle);
            events.Push(shot);
            enemy.nextAttackTick = ctx.tick + type.attackCooldownTicks;
            break;
        }
        case game::EnemyAttackPattern::Laser:
            // The charge starts on the target's feet; from the next tick the aim chases it at a limited speed.
            enemy.aimPoint = {target->position.x, 0.0f, target->position.z};
            EnterAttackPhase(enemy, game::EnemyAttackPhase::Charge, ctx.tick);
            StepLaser(enemy, ctx, events);
            break;
        }
        return EnemyStateId::Attack;
    }
};

class DeadState final : public EnemyStateBase
{
public:
    void Enter(Enemy& enemy, const EnemyTickContext&) const noexcept override
    {
        enemy.hp = 0;
        enemy.targetPlayerId = 0;
        enemy.attackPhase = game::EnemyAttackPhase::None; // a shot in progress dies with the boss
    }

    EnemyStateId Update(Enemy& enemy, const EnemyTickContext& ctx, EnemyEventSink& events) const noexcept override
    {
        if (ctx.tick - enemy.stateEnterTick < enemy.Type().respawnTicks)
        {
            return EnemyStateId::Dead;
        }
        enemy.hp = enemy.Type().maxHp;
        enemy.position = enemy.home;
        enemy.nextAttackTick = 0;
        events.Push({EnemyEvent::Kind::Respawned, enemy.entityId, 0, 0});
        return EnemyStateId::Idle;
    }
};

const IdleState kIdle;
const ChaseState kChase;
const AttackState kAttack;
const DeadState kDead;

constexpr std::array<const EnemyStateBase*, static_cast<std::size_t>(EnemyStateId::Count)> kStates{
    &kIdle, &kChase, &kAttack, &kDead};

} // namespace

void EnemyStateBase::Enter(Enemy&, const EnemyTickContext&) const noexcept {}

const EnemyStateBase& StateFor(EnemyStateId id) noexcept
{
    return *kStates[static_cast<std::size_t>(id)];
}

void ChangeState(Enemy& enemy, EnemyStateId next, const EnemyTickContext& ctx) noexcept
{
    enemy.state = next;
    enemy.stateEnterTick = ctx.tick;
    StateFor(next).Enter(enemy, ctx);
}

void StepEnemy(Enemy& enemy, const EnemyTickContext& ctx, EnemyEventSink& events) noexcept
{
    const EnemyStateId next = StateFor(enemy.state).Update(enemy, ctx, events);
    if (next != enemy.state)
    {
        ChangeState(enemy, next, ctx);
    }
}

} // namespace game::enemy
