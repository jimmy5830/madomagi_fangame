#pragma once

// Client view of one server-owned enemy. Type Object: everything kind-specific (hp, size, speed) comes from
// the shared game::EnemyArchetype row, so there is no subclass per kind. The client never runs enemy AI;
// it is created from S2C_EnemySpawn and overwritten by each S2C_EnemyState.

#include "Common/Game/EnemyArchetype.h"
#include "Common/Math/MathTypes.h"
#include "Common/Net/Packets.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace client::gameplay
{

// Which cooked model draws an enemy kind. Client-only render data, so it lives here and not in the shared
// archetype table (the server never needs it).
enum class EnemyModel : std::uint8_t
{
    Cube,      // white cube filling the hit capsule footprint (kinds without a model yet)
    Walpurgis, // WalpurgisBody.sgm + WalpurgisGear.sgm (the gear spins under the skirt)
    Monster1,  // Monster1.sgm: skinned cut-paper familiar, M1_Idle / M1_Walk (EnemyAnimations)
    Monster2,  // Monster2.sgm: the same familiar repainted (yellow rings, green body), M2_Idle / M2_Walk
};

inline constexpr std::array<EnemyModel, static_cast<std::size_t>(game::EnemyArchetypeId::Count)> kEnemyModels{
    EnemyModel::Monster1,  // Grunt: the melee chaser
    EnemyModel::Monster2,  // Ranged: keeps its distance
    EnemyModel::Walpurgis, // Walpurgis
};

// How an enemy is drawn. A model kind whose .sgm did not load falls back to the cube.
struct EnemyAppearance
{
    EnemyModel model;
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
    // Multi-tick attack in progress (boss laser): phase, ticks into it as of the last update, and its aim point.
    [[nodiscard]] game::EnemyAttackPhase AttackPhase() const noexcept { return m_attackPhase; }
    [[nodiscard]] std::uint16_t AttackPhaseTicks() const noexcept { return m_attackPhaseTicks; }
    [[nodiscard]] const math::Vec3& AimPoint() const noexcept { return m_aimPoint; }

    // The archetype's model (kEnemyModels) plus the cube stand-in sized to its capsule.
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
    game::EnemyAttackPhase m_attackPhase = game::EnemyAttackPhase::None;
    std::uint16_t m_attackPhaseTicks = 0;
    math::Vec3 m_aimPoint{};
};

} // namespace client::gameplay
