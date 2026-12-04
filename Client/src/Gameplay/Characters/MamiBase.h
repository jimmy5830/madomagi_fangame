#pragma once

// Mami (Tools/Soulgem/Assets/Player/mami-tomoe). Same exporter and rig layout as Sayaka; her clips are the mami_* ones
// author_clips.py derives from the imported Mami_* clips (only those are cooked).
//
// Musket Gunner: her musket (Tools/Soulgem/Assets/musket/Musket.blend) is a separate model held on Socket.Musket in
// her LEFT hand; she aims and fires it like Madoka's bow (MusketGunner.h). The musket clips are upper-body (Spine1_05
// down), so her legs keep walking while she aims; the ribbon throw (RMB) is still whole-body (WholeBodyRoots).

#include "Gameplay/Characters/CharacterBase.h"

namespace client::gameplay
{

class MamiBase : public CharacterBase
{
public:
    [[nodiscard]] CharacterId GetId() const noexcept override { return CharacterId::Mami; }
    [[nodiscard]] std::wstring_view DisplayName() const noexcept override { return L"Mami"; }
    [[nodiscard]] std::wstring_view ModelFile() const noexcept override { return L"Mami.sgm"; }
    [[nodiscard]] game::ClassType DefaultClass() const noexcept override { return game::ClassType::MusketGunner; }
    [[nodiscard]] const LocomotionClips& Locomotion() const noexcept override;
    [[nodiscard]] std::string_view JumpClip() const noexcept override { return "mami_jump"; }
    // author_import.py (idgeyoga_import) grounds her standing pose on the Blender origin; cooked with --pivot object.
    [[nodiscard]] bool OriginAtFeet() const noexcept override { return true; }

    [[nodiscard]] std::string_view ActionClip(ActionPose pose) const noexcept override;
    [[nodiscard]] float ActionFadeSeconds(ActionPose pose) const noexcept override;
    [[nodiscard]] std::span<const std::string_view> UpperBodyRoots() const noexcept override;
    [[nodiscard]] std::span<const std::string_view> WholeBodyRoots() const noexcept override;
    [[nodiscard]] std::string_view MusketSocket() const noexcept override { return "Socket.Musket"; }
    [[nodiscard]] WeaponModels Weapons() const noexcept override { return {.musket = L"Musket.sgm"}; }
    // Her yellow ribbon (RibbonGrapple): thrown from her right hand at a ribbon stick, it pulls her to it.
    [[nodiscard]] RibbonKit Ribbon() const noexcept override
    {
        return {.throwClip = "mami_ribbon_throw", .flyClip = "mami_ribbon_fly", .hand = "Eff2_019"};
    }
};

} // namespace client::gameplay
