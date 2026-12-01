#pragma once

// Enemy behaviour as a finite state machine (State pattern).
//
//            player within aggroRadius            within attackRange
//   [Idle] ───────────────────────────▶ [Chase] ─────────────────────▶ [Attack]
//     ▲  ◀── target lost (> loseRadius) ──┘  ▲ ◀── target steps out (> 1.25 x range) ─┘
//     │                                       │
//     └──── respawnTicks elapsed ── [Dead] ◀──┴── hp reaches 0 (ApplyDamage, any state)
//
// Shared by Server (authoritative room tick) and Client (offline stand-in), like game::StepVertical.
// Each state is a STATELESS object (one shared instance per state, like a flyweight). All per-enemy data
// lives in Enemy, so the FSM allocates nothing and any number of enemies share the four state objects.

#include "Common/Game/Enemy.h"

namespace game::enemy
{

class EnemyStateBase
{
public:
    virtual ~EnemyStateBase() = default;

    // Runs once when an enemy enters this state.
    virtual void Enter(Enemy& enemy, const EnemyTickContext& ctx) const noexcept;
    // Advances the enemy one tick and returns the state it should be in next (itself to stay).
    [[nodiscard]] virtual game::EnemyStateId Update(Enemy& enemy, const EnemyTickContext& ctx,
                                                    EnemyEventSink& events) const noexcept = 0;
};

// The shared state object for an id.
[[nodiscard]] const EnemyStateBase& StateFor(game::EnemyStateId id) noexcept;

// One fixed tick for one enemy: runs the current state, then performs at most one transition (Enter).
void StepEnemy(Enemy& enemy, const EnemyTickContext& ctx, EnemyEventSink& events) noexcept;

// Forces a transition from outside the tick (damage -> Dead). Runs Enter like a normal transition.
void ChangeState(Enemy& enemy, game::EnemyStateId next, const EnemyTickContext& ctx) noexcept;

} // namespace game::enemy
