#include "Common/Game/EnemyFsm.h"

#include "Common/Game/SimConfig.h"

#include <array>
#include <cmath>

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

class AttackState final : public EnemyStateBase
{
public:
    EnemyStateId Update(Enemy& enemy, const EnemyTickContext& ctx, EnemyEventSink& events) const noexcept override
    {
        const game::EnemyArchetype& type = enemy.Type();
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
        if (ctx.tick >= enemy.nextAttackTick)
        {
            events.Push({EnemyEvent::Kind::Attack, enemy.entityId, target->playerId, type.attackDamage});
            enemy.nextAttackTick = ctx.tick + type.attackCooldownTicks;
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
