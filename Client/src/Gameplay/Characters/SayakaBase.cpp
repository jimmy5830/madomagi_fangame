#include "Gameplay/Characters/SayakaBase.h"

#include "Common/Game/SimConfig.h"

namespace client::gameplay
{

const LocomotionClips& SayakaBase::Locomotion() const noexcept
{
    // author_clips.py retimes S_Walk / S_Dash so the planted foot slides back at exactly these speeds:
    //   s_walk -> MovementTuning::kWalkSpeed (default movement)
    //   s_run  -> MovementTuning::kMoveSpeed (Left Shift)
    static constexpr LocomotionClips kClips{
        .idle = "s_idle",
        .walk = "s_walk",
        .run = "s_run",
        .walkSpeed = game::MovementTuning::kWalkSpeed,
        .runSpeed = game::MovementTuning::kMoveSpeed,
    };
    return kClips;
}

std::string_view SayakaBase::ActionClip(ActionPose pose) const noexcept
{
    return pose == ActionPose::SwordSlash ? "s_attack" : std::string_view{};
}

float SayakaBase::ActionFadeSeconds(ActionPose pose) const noexcept
{
    // Quick into the slash (the windup is short), slower out of it so she settles back into idle / walk.
    return pose == ActionPose::SwordSlash ? 0.08f : 0.2f;
}

std::span<const std::string_view> SayakaBase::UpperBodyRoots() const noexcept
{
    // The rig's top bone: the slash drives the whole skeleton (see the header).
    static constexpr std::string_view kRoots[] = {"_rootJoint"};
    return kRoots;
}

WeaponModels SayakaBase::Weapons() const noexcept
{
    return {.sword = L"Sabre.sgm"};
}

} // namespace client::gameplay
