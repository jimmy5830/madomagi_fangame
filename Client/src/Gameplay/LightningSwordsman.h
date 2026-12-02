#pragma once

// Lightning Swordsman (melee). Slash state machine:
//
//          LMB press (grounded, off cooldown)       kImpactSeconds              kSlashSeconds
//   [Idle] ──────────────────────────────────▶ [Windup] ──────────▶ [Strike] ──────────────▶ [Idle]
//                                                         C2S_SwordSlash sent here
//
//   - The slash packet leaves at the IMPACT, when the blade comes down in the animation (s_attack), not at the press,
//     so the room's hit (OBB sweep, combat::ValidateSlash) lands as the sword visibly does.
//   - Cooldown (LightningSwordsmanTuning::kCooldownMs) runs from the press. A press during the slash or the cooldown
//     is kept while the button stays down and starts the next slash as soon as both allow (hold LMB = keep slashing).
//   - While slashing: rooted (the clip is whole-body: the lunge moves the legs), no jump, the character turns toward
//     the camera yaw. Only grounded: a press mid-jump waits for the landing.
//   - Losing mouse capture (Esc) before the impact cancels the slash without a hit.
//
// Visual side (later): procedural zigzag arcs (L-System branching + 3D Perlin noise) between the targets listed in
// S2C_ChainLightning; Dynamic Octree used client-side for predicted chain previews.

#include "Gameplay/PlayerClass.h"

namespace client::gameplay
{

enum class SlashState : std::uint8_t
{
    Idle,
    Windup, // the sword is raised; the hit has not happened yet
    Strike, // the packet left on entering this state; follow-through back to the ready pose
};

class LightningSwordsman final : public PlayerClass
{
public:
    // s_attack (Player/sayaka-miki/author_clips.py: S_Attack01 x1.25, 1.21 s): the blade comes down ~0.30 s in. The
    // slash ends a little before the clip does, so the layer fades out over its last stretch (back to idle anyway).
    static constexpr float kImpactSeconds = 0.30f;
    static constexpr float kSlashSeconds = 1.0f;

    [[nodiscard]] game::ClassType GetType() const noexcept override
    {
        return game::ClassType::LightningSwordsman;
    }

    [[nodiscard]] std::size_t Tick(const AttackContext& ctx, const AttackInput& input, float dt,
                                   std::span<std::byte> sendBuffer) noexcept override;

    [[nodiscard]] MovementLimits Limits() const noexcept override;
    [[nodiscard]] ActionPose Pose() const noexcept override;

    [[nodiscard]] SlashState State() const noexcept { return m_state; }

private:
    void Enter(SlashState state) noexcept;

    SlashState m_state = SlashState::Idle;
    float m_stateSeconds = 0.0f;
    bool m_slashQueued = false; // a press that is still held, waiting for Idle + cooldown + ground
};

} // namespace client::gameplay
