#pragma once

// Selectable character: WHO the player is (model, cooked clips, starting class).
// PlayerClass is WHAT the player does in combat. A character only describes itself; when it is
// assigned to the player, PlayerClass builds the combat class from it (CreatePlayerClass(character)).
//
//   CharacterBase                 data + selection hooks shared by every character
//     └── MadokaBase              Madoka: Frost Archer, M_Idle / M_Walk / M_Run + M_Bow* on Madoka.sgm
//           └── (variants)        skins or alternate kits override only what differs

#include "Common/Game/CombatClass.h"
#include "Gameplay/PlayerClass.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

namespace client::gameplay
{

enum class CharacterId : std::uint8_t
{
    Madoka = 0,
    Count
};

// Clip names cooked into the character's .sgm and the ground speed each clip was authored for,
// so the planted foot does not slide when the clip plays at that speed.
struct LocomotionClips
{
    std::string_view idle;
    std::string_view walk;
    std::string_view run;
    float walkSpeed; // m/s
    float runSpeed;  // m/s
};

// Bones a held bow attaches to. Both are cooked deform bones without vertex weights (sockets):
//   grip : the bow's origin and orientation (bow-local axes = the socket's bind axes)
//   nock : where the string hand holds the string while drawing
struct BowSockets
{
    std::string_view grip;
    std::string_view nock;
};

// A held prop's own model, cooked separately from the character (<exe dir>/assets).
struct WeaponModels
{
    std::wstring_view bow;   // L"" = no bow
    std::wstring_view arrow;
};

class CharacterBase
{
public:
    virtual ~CharacterBase() = default;

    [[nodiscard]] virtual CharacterId GetId() const noexcept = 0;
    [[nodiscard]] virtual std::wstring_view DisplayName() const noexcept = 0;
    // Cooked Soulgem file (mesh + skeleton + clips), relative to <exe dir>/assets.
    [[nodiscard]] virtual std::wstring_view ModelFile() const noexcept = 0;
    // Combat class the character starts with; PlayerClass is created from this.
    [[nodiscard]] virtual game::ClassType DefaultClass() const noexcept = 0;
    [[nodiscard]] virtual const LocomotionClips& Locomotion() const noexcept = 0;
    [[nodiscard]] virtual float AnimationFadeSeconds() const noexcept { return 0.15f; }

    // Idle at rest, walk up to halfway between the authored walk and run speeds, run beyond.
    [[nodiscard]] virtual std::string_view SelectLocomotionClip(float planarSpeed) const noexcept;

    // Upper-body layer: the clip for a class action pose ("" = none), the fade into it, and the bones it drives
    // (each root plus all descendants; the legs and hips stay on locomotion).
    [[nodiscard]] virtual std::string_view ActionClip(ActionPose /*pose*/) const noexcept { return {}; }
    [[nodiscard]] virtual float ActionFadeSeconds(ActionPose /*pose*/) const noexcept { return 0.1f; }
    [[nodiscard]] virtual std::span<const std::string_view> UpperBodyRoots() const noexcept { return {}; }

    [[nodiscard]] virtual BowSockets Sockets() const noexcept { return {}; }
    [[nodiscard]] virtual WeaponModels Weapons() const noexcept { return {}; }
};

[[nodiscard]] std::unique_ptr<CharacterBase> CreateCharacter(CharacterId id);

} // namespace client::gameplay
