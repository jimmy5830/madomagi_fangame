#pragma once

// Sayaka (Tools/Soulgem/Assets/Player/sayaka-miki). Starts as a Lightning Swordsman. Her clips are the s_* ones
// author_clips.py derives from the imported S_* clips (only those are cooked), and her sabre is a separate asset
// (Tools/Soulgem/Assets/sabre/Sabre.blend) held on Socket.Sabre in her right fist.
//
// Unlike Madoka's bow poses, the slash (s_attack) is whole-body: the lunge moves the legs, so the action layer masks
// the whole skeleton and the swordsman roots her while it plays (MovementLimits::allowMove).

#include "Gameplay/Characters/CharacterBase.h"

namespace client::gameplay
{

class SayakaBase : public CharacterBase
{
public:
    [[nodiscard]] CharacterId GetId() const noexcept override { return CharacterId::Sayaka; }
    [[nodiscard]] std::wstring_view DisplayName() const noexcept override { return L"Sayaka"; }
    [[nodiscard]] std::wstring_view ModelFile() const noexcept override { return L"Sayaka.sgm"; }
    [[nodiscard]] game::ClassType DefaultClass() const noexcept override
    {
        return game::ClassType::LightningSwordsman;
    }
    [[nodiscard]] const LocomotionClips& Locomotion() const noexcept override;
    [[nodiscard]] std::string_view JumpClip() const noexcept override { return "s_jump"; }
    // author_import.py grounds her standing pose on the Blender origin; cooked with --pivot object.
    [[nodiscard]] bool OriginAtFeet() const noexcept override { return true; }

    [[nodiscard]] std::string_view ActionClip(ActionPose pose) const noexcept override;
    [[nodiscard]] float ActionFadeSeconds(ActionPose pose) const noexcept override;
    [[nodiscard]] std::span<const std::string_view> UpperBodyRoots() const noexcept override;
    [[nodiscard]] std::string_view SwordSocket() const noexcept override { return "Socket.Sabre"; }
    [[nodiscard]] WeaponModels Weapons() const noexcept override;
};

} // namespace client::gameplay
