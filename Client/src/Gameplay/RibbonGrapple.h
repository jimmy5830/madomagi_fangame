#pragma once

// Mami's ribbon: thrown at a ribbon stick, it wraps the stick and pulls her to it (rules: Common/Game/Ribbon.h).
//
//   [Idle] ──Throw()──▶ [Throw] ──kReleaseSeconds──▶ [Cast] ──tip reaches the stick──▶ [Wrap] ──kWrapSeconds──▶
//   [Pull] ──beside the stick──▶ [Release] ──kUnwindSeconds──▶ [Idle]
//
//   Throw   her throw clip (RibbonKit::throwClip, whole body); she turns toward the stick. Rooted.
//   Cast    the band flies from her hand to the stick at RibbonTuning::kCastSpeed (stretched RibbonBand).
//   Wrap    the coil winds on round the stick at the wrap point (RibbonCoil grows from flat while spinning).
//   Pull    she hangs from the ribbon (flyClip) and is pulled along game::EvaluateRibbonPull.
//   Release she is let go (falling from where the pull ended); the coil unwinds and the band reels back to her hand.
//
// Throw through Pull own the player (ControlsPlayer: main.cpp RibbonTick replaces SimTick); Release does not, so she
// can move, jump or throw again at once. Esc (mouse released) before the wrap reels the ribbon back without a pull.
// Presentation and local movement only: nothing is sent to the room yet.

#include "Animation/Animator.h"
#include "Common/Game/MapTypes.h"
#include "Common/Game/Ribbon.h"
#include "Gameplay/Characters/CharacterBase.h"
#include "Gameplay/HeldWeapon.h"
#include "Renderer/SceneRenderer.h"

#include <DirectXMath.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace client::gameplay
{

enum class RibbonPhase : std::uint8_t
{
    Idle,
    Throw,
    Cast,
    Wrap,
    Pull,
    Release,
};

class RibbonGrapple
{
public:
    static constexpr float kReleaseSeconds = 0.30f; // = mami-tomoe/author_clips.py THROW_RELEASE: the thrust's peak
    // Her right arm thrusts out ~30 degrees to her right (Mami_SupportAttack), so she faces this far to the LEFT of
    // the stick while throwing, and the arm points at it. Tune here if the throw looks off in game.
    static constexpr float kThrowYawOffset = -0.5f; // radians, added to the yaw toward the stick
    static constexpr float kUnwindSeconds = 0.3f;

    // The character's ribbon (CharacterBase::Ribbon). Resets to Idle. False (and no ribbon) for characters without
    // one, or if the hand bone is missing.
    bool Bind(const animation::Animator& animator, const CharacterBase& character);
    [[nodiscard]] bool Available() const noexcept { return m_hand.IsBound(); }
    [[nodiscard]] const RibbonKit& Kit() const noexcept { return m_kit; }

    // Drops everything at once (map change): Idle, nothing drawn.
    void Reset() noexcept;
    // A throw can start from Idle or while the last ribbon is still unwinding (Release).
    [[nodiscard]] bool CanThrow() const noexcept;
    // Starts a throw at `target`, a stick of the current map (`stick`), from `feet`. False if CanThrow() is not.
    bool Throw(const game::RibbonTarget& target, const game::StickSpot& stick, const math::Vec3& feet) noexcept;
    // Before the wrap: the ribbon reels back, no pull (Esc). Later phases finish on their own.
    void Cancel() noexcept;

    // One fixed tick. `feet` = the player's feet now (the pull starts from there when the wrap completes).
    void Tick(float dt, const math::Vec3& feet) noexcept;

    [[nodiscard]] RibbonPhase Phase() const noexcept { return m_phase; }
    [[nodiscard]] float PhaseSeconds() const noexcept { return m_phaseSeconds; }
    [[nodiscard]] bool ControlsPlayer() const noexcept;
    // While pulled: where her feet are this tick.
    [[nodiscard]] const math::Vec3& PullFeet() const noexcept { return m_pullFeet; }
    // The yaw she turns toward while ControlsPlayer: the stick (offset by kThrowYawOffset until the pull).
    [[nodiscard]] float FacingYaw(const math::Vec3& feet) const noexcept;

    // Once per rendered frame, after Animator::Evaluate: where her hand holds the ribbon.
    void Update(const animation::Animator& animator, DirectX::FXMMATRIX playerWorld) noexcept;
    [[nodiscard]] math::Vec3 HandPosition() const noexcept { return m_handPosition; }

    // The map's sticks (always, for every character), then the band and the coil if a ribbon is out.
    void AppendDraws(const renderer::SceneRenderer& scene, std::span<const game::StickSpot> sticks,
                     std::vector<renderer::DrawItem>& out) const;

private:
    void Enter(RibbonPhase phase) noexcept;
    // The ribbon's free end: in flight, at the stick, or reeling back to the hand.
    [[nodiscard]] math::Vec3 Tip() const noexcept;
    // 0..1: how much of the coil is wound on the stick.
    [[nodiscard]] float CoilAmount() const noexcept;

    RibbonKit m_kit{};
    HeldWeapon m_hand; // the hand bone, as a socket: its world translation is where the ribbon is held
    math::Vec3 m_handPosition{};

    RibbonPhase m_phase = RibbonPhase::Idle;
    float m_phaseSeconds = 0.0f;
    game::StickSpot m_stick{};
    game::RibbonTarget m_target{};
    math::Vec3 m_launch{};       // the hand when the ribbon left it
    float m_castTravel = 0.0f;   // m the tip has flown from m_launch
    bool m_wrapped = false;      // the coil is on the stick (Release unwinds it; a cancel has none)
    math::Vec3 m_releaseTip{};   // where the tip was when Release began (it reels back from there)
    game::RibbonPull m_pull{};
    math::Vec3 m_pullFeet{};
};

} // namespace client::gameplay
