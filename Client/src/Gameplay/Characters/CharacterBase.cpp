#include "Gameplay/Characters/CharacterBase.h"

#include "Gameplay/Characters/MadokaBase.h"
#include "Gameplay/Characters/MamiBase.h"
#include "Gameplay/Characters/SayakaBase.h"

namespace client::gameplay
{

std::string_view CharacterBase::SelectLocomotionClip(float planarSpeed) const noexcept
{
    constexpr float kRestSpeed = 0.01f; // m/s; below this the character is standing
    const LocomotionClips& clips = Locomotion();
    if (planarSpeed <= kRestSpeed)
    {
        return clips.idle;
    }
    return planarSpeed < 0.5f * (clips.walkSpeed + clips.runSpeed) ? clips.walk : clips.run;
}

std::unique_ptr<CharacterBase> CreateCharacter(CharacterId id)
{
    switch (id)
    {
    case CharacterId::Madoka:
        return std::make_unique<MadokaBase>();
    case CharacterId::Sayaka:
        return std::make_unique<SayakaBase>();
    case CharacterId::Mami:
        return std::make_unique<MamiBase>();
    default:
        return nullptr;
    }
}

CharacterId NextCharacter(CharacterId id) noexcept
{
    const auto next = static_cast<std::uint8_t>(static_cast<std::uint8_t>(id) + 1);
    return next >= static_cast<std::uint8_t>(CharacterId::Count) ? CharacterId::Madoka : static_cast<CharacterId>(next);
}

} // namespace client::gameplay
