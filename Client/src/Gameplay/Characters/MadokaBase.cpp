#include "Gameplay/Characters/MadokaBase.h"

#include "Common/Game/SimConfig.h"

namespace client::gameplay
{

const LocomotionClips& MadokaBase::Locomotion() const noexcept
{
    // Speeds match Tools/Soulgem/Assets/Player/kaname-madoka/author_locomotion.py and the gameplay speeds:
    //   M_Walk: stride at the cook scale -> MovementTuning::kWalkSpeed (default movement)
    //   M_Run:  RUN_SPEED                -> MovementTuning::kMoveSpeed (Left Shift)
    static constexpr LocomotionClips kClips{
        .idle = "M_Idle",
        .walk = "M_Walk",
        .run = "M_Run",
        .walkSpeed = game::MovementTuning::kWalkSpeed,
        .runSpeed = game::MovementTuning::kMoveSpeed,
    };
    return kClips;
}

std::string_view MadokaBase::ActionClip(ActionPose pose) const noexcept
{
    switch (pose)
    {
    case ActionPose::BowDraw:
        return "M_BowDraw";
    case ActionPose::BowHold:
        return "M_BowHold";
    case ActionPose::BowRelease:
        return "M_BowRelease";
    default:
        return {};
    }
}

float MadokaBase::ActionFadeSeconds(ActionPose pose) const noexcept
{
    // The release frame must show on the tick the arrow leaves (archer.md section 4): almost no fade into it.
    return pose == ActionPose::BowRelease ? 0.03f : 0.1f;
}

std::span<const std::string_view> MadokaBase::UpperBodyRoots() const noexcept
{
    // SpineB carries the chest, neck, head (+ hair) and both arms; the IK controls move with the hands.
    // Pelvis, the legs, the skirt and IK.Body stay on the locomotion layer.
    static constexpr std::string_view kRoots[] = {"SpineB", "IK.Hand.L", "IK.Hand.R", "IK.Elbow.L", "IK.Elbow.R"};
    return kRoots;
}

BowSockets MadokaBase::Sockets() const noexcept
{
    return {.grip = "Socket.Bow", .nock = "Socket.Nock"}; // left hand holds the bow, right hand the string
}

WeaponModels MadokaBase::Weapons() const noexcept
{
    return {.bow = L"Bow.sgm", .arrow = L"Arrow.sgm"};
}

} // namespace client::gameplay
