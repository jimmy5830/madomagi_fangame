#include "Gameplay/Characters/CharacterBase.h"

#include "Gameplay/Characters/MadokaBase.h"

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
    default:
        return nullptr;
    }
}

} // namespace client::gameplay
