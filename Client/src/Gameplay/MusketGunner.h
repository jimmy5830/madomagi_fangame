#pragma once

// Musket Gunner (ranged, Mami). The bow's aim-then-release scheme (FrostArcher.h) with a magic musket, so both ranged
// classes aim, show the reticle and are validated the same way (one packet, C2S_FireArrow; one hit rule,
// combat::ValidateArrow):
//
//         LMB press                    LMB release                kFireSeconds      kRecoverSeconds
//   [Idle] ────────▶ [Raise] ───────────────────────────▶ [Fire] ─────────────▶ [Recover] ──────────▶ [Idle]
//                      │ musket up (kRaiseSeconds)          ▲  │                     │
//                      ▼                                    │  └── LMB held, off ────┴──▶ [Aim] (already up: no raise)
//                    [Aim] ────────── LMB release ──────────┘      cooldown
//
//   - The shot leaves at the RELEASE, like the arrow; releasing before the musket is up still fires.
//   - No reload and no ammunition: only the cooldown (MusketTuning::kCooldownMs, from the shot) limits the rate.
//     A press held through the shot's recoil goes straight back to Aim once the cooldown allows.
//   - While raising / aiming: walk only (no run), no jump, the character faces the camera yaw (upper-body clips: the
//     legs keep walking).
//   - Losing mouse capture (Esc) lowers a raised musket without firing.
//
// Presentation (main.cpp, MusketShot.h): the musket in her left hand (Socket.Musket), a yellow tracer from its muzzle,
// a yellow spark burst where the ball lands (HitSparkEffects, SparkStyle::Musket).

#include "Gameplay/PlayerClass.h"

namespace client::gameplay
{

enum class MusketState : std::uint8_t
{
    Idle,
    Raise,   // bringing the musket up to the aim
    Aim,     // up and level, waiting for the release
    Fire,    // the shot left on entering this state; recoil
    Recover, // lowering back to the locomotion pose
};

class MusketGunner final : public PlayerClass
{
public:
    // Clip lengths of mami_musket_raise / mami_musket_fire (Player/mami-tomoe/author_clips.py RAISE_SECONDS /
    // FIRE_SECONDS) and the blend back to locomotion.
    static constexpr float kRaiseSeconds = 0.2f;
    static constexpr float kFireSeconds = 0.3f;
    static constexpr float kRecoverSeconds = 0.25f;

    [[nodiscard]] game::ClassType GetType() const noexcept override { return game::ClassType::MusketGunner; }

    [[nodiscard]] std::size_t Tick(const AttackContext& ctx, const AttackInput& input, float dt,
                                   std::span<std::byte> sendBuffer) noexcept override;

    [[nodiscard]] MovementLimits Limits() const noexcept override;
    [[nodiscard]] ActionPose Pose() const noexcept override;
    [[nodiscard]] AimState Aim() const noexcept override;

    [[nodiscard]] MusketState State() const noexcept { return m_state; }

private:
    void Enter(MusketState state) noexcept;

    MusketState m_state = MusketState::Idle;
    float m_stateSeconds = 0.0f;
    bool m_aimQueued = false; // a press that is still held, waiting for the cooldown
};

} // namespace client::gameplay
