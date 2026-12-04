#include "Gameplay/Characters/MamiBase.h"

#include "Common/Game/SimConfig.h"

namespace client::gameplay
{

const LocomotionClips& MamiBase::Locomotion() const noexcept
{
    // author_clips.py retimes Mami_Walk / Mami_Dash so the planted foot slides back at exactly these speeds.
    static constexpr LocomotionClips kClips{
        .idle = "mami_idle",
        .walk = "mami_walk",
        .run = "mami_run",
        .walkSpeed = game::MovementTuning::kWalkSpeed,
        .runSpeed = game::MovementTuning::kMoveSpeed,
    };
    return kClips;
}

std::string_view MamiBase::ActionClip(ActionPose pose) const noexcept
{
    switch (pose)
    {
    case ActionPose::MusketRaise:
        return "mami_musket_raise";
    case ActionPose::MusketAim:
        return "mami_musket_aim";
    case ActionPose::MusketFire:
        return "mami_musket_fire";
    default:
        return {};
    }
}

float MamiBase::ActionFadeSeconds(ActionPose pose) const noexcept
{
    // The recoil must show on the tick the ball leaves (like the bow's release): almost no fade into it. Out of the
    // aim she settles back into idle / walk more slowly.
    switch (pose)
    {
    case ActionPose::MusketFire:
        return 0.03f;
    case ActionPose::MusketRaise:
    case ActionPose::MusketAim:
        return 0.08f;
    default:
        return 0.2f;
    }
}

std::span<const std::string_view> MamiBase::UpperBodyRoots() const noexcept
{
    // Spine1_05 carries the chest, neck, head (+ hair), both arms and the musket socket. Hips_027 (legs, skirt, the
    // waist ribbons) is its sibling under All_04, so it stays on the locomotion layer.
    static constexpr std::string_view kRoots[] = {"Spine1_05"};
    return kRoots;
}

std::span<const std::string_view> MamiBase::WholeBodyRoots() const noexcept
{
    // The rig's top bone: the ribbon throw drives the whole skeleton.
    static constexpr std::string_view kRoots[] = {"_rootJoint"};
    return kRoots;
}

} // namespace client::gameplay
