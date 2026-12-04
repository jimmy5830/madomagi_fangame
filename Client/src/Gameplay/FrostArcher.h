#pragma once

// Frost Archer (ranged). Bow state machine (docs/archer.md section 2):
//
//         LMB press                    LMB release
//   [Idle] ────────▶ [Draw] ───────────────────────────▶ [Release] ──▶ [Recover] ──▶ [Idle]
//                      │ fully drawn (kDrawSeconds)          ▲
//                      ▼                                     │
//                   [Hold] ────────── LMB release ───────────┘
//
//   - The arrow is fired at the RELEASE, not the press; releasing before the draw completes still fires
//     (draw time changes nothing but the animation, decision 3).
//   - Cooldown (FrostArcherTuning::kCooldownMs) runs from the release. A press during the cooldown is kept while
//     the button stays down and starts the draw as soon as the cooldown ends.
//   - While drawing: walk only (no run), no jump, the character faces the camera yaw.
//   - Losing mouse capture (Esc) cancels a draw without firing.
//
// Visual side (later): FrostParticleCS.hlsl frost shards seeded at S2C_ArrowHit.impactPosition, ExecuteIndirect.

#include "Gameplay/PlayerClass.h"

namespace client::gameplay
{

enum class BowState : std::uint8_t
{
    Idle,
    Draw,    // pulling the string to the anchor
    Hold,    // fully drawn, waiting for the release
    Release, // string released, follow-through; the arrow left on entering this state
    Recover, // back to the locomotion pose
};

class FrostArcher final : public PlayerClass
{
public:
    // Clip lengths of M_BowDraw / M_BowRelease (Player/kaname-madoka/author_bow.py) and the blend back to locomotion.
    static constexpr float kDrawSeconds = 0.4f;
    static constexpr float kReleaseSeconds = 0.2f;
    static constexpr float kRecoverSeconds = 0.2f;

    [[nodiscard]] game::ClassType GetType() const noexcept override { return game::ClassType::FrostArcher; }

    [[nodiscard]] std::size_t Tick(const AttackContext& ctx, const AttackInput& input, float dt,
                                   std::span<std::byte> sendBuffer) noexcept override;

    [[nodiscard]] MovementLimits Limits() const noexcept override;
    [[nodiscard]] ActionPose Pose() const noexcept override;
    [[nodiscard]] AimState Aim() const noexcept override;

    [[nodiscard]] BowState State() const noexcept { return m_state; }
    [[nodiscard]] float StateSeconds() const noexcept { return m_stateSeconds; }
    // An arrow sits on the string (Draw / Hold): the renderer shows it nocked at the string hand.
    [[nodiscard]] bool IsArrowNocked() const noexcept { return m_state == BowState::Draw || m_state == BowState::Hold; }

private:
    void Enter(BowState state) noexcept;

    BowState m_state = BowState::Idle;
    float m_stateSeconds = 0.0f;
    bool m_drawQueued = false; // a press that is still held, waiting for Idle + cooldown
};

} // namespace client::gameplay
