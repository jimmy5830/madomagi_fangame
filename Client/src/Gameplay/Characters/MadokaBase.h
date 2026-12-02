#pragma once

// Madoka (Tools/Soulgem/Assets/Player/kaname-madoka). Starts as a Frost Archer; locomotion clips are the
// ones author_locomotion.py keys on the rig's IK controls, the bow clips and sockets come from author_bow.py.
// The bow and arrow models are a separate asset (Tools/Soulgem/Assets/bow/Bow.blend). Not final: variants
// (skins, an alternate class kit) derive from MadokaBase and override only what differs.

#include "Gameplay/Characters/CharacterBase.h"

namespace client::gameplay
{

class MadokaBase : public CharacterBase
{
public:
    [[nodiscard]] CharacterId GetId() const noexcept override { return CharacterId::Madoka; }
    [[nodiscard]] std::wstring_view DisplayName() const noexcept override { return L"Madoka"; }
    [[nodiscard]] std::wstring_view ModelFile() const noexcept override { return L"Madoka.sgm"; }
    [[nodiscard]] game::ClassType DefaultClass() const noexcept override { return game::ClassType::FrostArcher; }
    [[nodiscard]] const LocomotionClips& Locomotion() const noexcept override;
    // author_climb.py: one half cycle per Upstair step, at game::StairClimbTuning::kClimbSpeed.
    [[nodiscard]] std::string_view StairClimbClip() const noexcept override { return "M_StairClimb"; }

    [[nodiscard]] std::string_view ActionClip(ActionPose pose) const noexcept override;
    [[nodiscard]] float ActionFadeSeconds(ActionPose pose) const noexcept override;
    [[nodiscard]] std::span<const std::string_view> UpperBodyRoots() const noexcept override;
    [[nodiscard]] BowSockets Sockets() const noexcept override;
    [[nodiscard]] WeaponModels Weapons() const noexcept override;
};

} // namespace client::gameplay
