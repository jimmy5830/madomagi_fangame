#pragma once

// Client view of one server-owned enemy. Type Object: everything kind-specific (hp, size, speed) comes from
// the shared game::EnemyArchetype row, so there is no subclass per kind. The client never runs enemy AI;
// it is created from S2C_EnemySpawn and overwritten by each S2C_EnemyState.

#include "Common/Game/EnemyArchetype.h"
#include "Common/Math/MathTypes.h"
#include "Common/Net/Packets.h"

#include <cstdint>

namespace client::gameplay
{

// How an enemy is drawn. Default: a white cube filling the archetype's hit capsule footprint.
struct EnemyAppearance
{
    math::Vec3 size; // cube extents in metres (x, y, z); the cube stands on the feet position
    float color[4];
};

class EnemyBase
{
public:
    explicit EnemyBase(const net::S2C_EnemySpawn& spawn) noexcept;

    void ApplyState(const net::S2C_EnemyState& state) noexcept;

    [[nodiscard]] std::uint32_t Id() const noexcept { return m_id; }
    [[nodiscard]] game::EnemyArchetypeId ArchetypeId() const noexcept { return m_archetype; }
    [[nodiscard]] const game::EnemyArchetype& Archetype() const noexcept { return game::GetArchetype(m_archetype); }
    [[nodiscard]] const math::Vec3& Position() const noexcept { return m_position; }
    [[nodiscard]] float Yaw() const noexcept { return m_yaw; }
    // State before the last ApplyState, so rendering can interpolate between two updates.
    [[nodiscard]] const math::Vec3& PreviousPosition() const noexcept { return m_previousPosition; }
    [[nodiscard]] float PreviousYaw() const noexcept { return m_previousYaw; }
    [[nodiscard]] std::uint16_t Hp() const noexcept { return m_hp; }
    [[nodiscard]] game::EnemyStateId State() const noexcept { return m_state; }

    // Default appearance until enemy models exist: a white cube sized to the archetype's capsule.
    [[nodiscard]] EnemyAppearance Appearance() const noexcept;

private:
    std::uint32_t m_id;
    game::EnemyArchetypeId m_archetype;
    math::Vec3 m_position;
    float m_yaw;
    math::Vec3 m_previousPosition;
    float m_previousYaw;
    std::uint16_t m_hp;
    game::EnemyStateId m_state = game::EnemyStateId::Idle;
};

} // namespace client::gameplay
