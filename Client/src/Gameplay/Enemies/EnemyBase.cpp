#include "Gameplay/Enemies/EnemyBase.h"

namespace client::gameplay
{

EnemyBase::EnemyBase(const net::S2C_EnemySpawn& spawn) noexcept
    : m_id(spawn.enemyId),
      // A bad archetype byte from the wire falls back to the first kind instead of indexing past the table.
      m_archetype(game::IsValidArchetype(static_cast<std::uint8_t>(spawn.archetype)) ? spawn.archetype
                                                                                       : game::EnemyArchetypeId::Grunt),
      m_position(spawn.position),
      m_yaw(spawn.yaw),
      m_previousPosition(spawn.position),
      m_previousYaw(spawn.yaw),
      m_hp(spawn.hp)
{
}

void EnemyBase::ApplyState(const net::S2C_EnemyState& state) noexcept
{
    m_previousPosition = m_position;
    m_previousYaw = m_yaw;
    m_position = state.position;
    m_yaw = state.yaw;
    m_hp = state.hp;
    m_state = state.state;
}

EnemyAppearance EnemyBase::Appearance() const noexcept
{
    const game::EnemyArchetype& type = Archetype();
    const float width = 2.0f * type.capsuleRadius;
    return {{width, type.capsuleHeight, width}, {1.0f, 1.0f, 1.0f, 1.0f}};
}

} // namespace client::gameplay
