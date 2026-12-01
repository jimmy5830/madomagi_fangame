#pragma once

// Enemy kinds as DATA (Type Object pattern), shared by Client and Server.
//
//   Type is data      : an enemy kind is one EnemyArchetype row, not a subclass. Adding a kind adds a row.
//   Behaviour is FSM  : Idle / Chase / Attack / Dead, run by the server room tick (Server/Game/Enemy).
//   Memory is a pool  : every enemy instance has the same size, so the server keeps them in a fixed array.
//
// Both sides read this table, so the client draws exactly the capsule the server validates hits against.

#include "Common/Collision/Shapes.h"
#include "Common/Game/SimConfig.h"
#include "Common/Math/MathTypes.h"

#include <array>
#include <cstdint>

namespace game
{

enum class EnemyArchetypeId : std::uint8_t
{
    Grunt = 0,  // fast, fragile melee: closes right in on the player
    Ranged = 1, // weak-hitting ranged: approaches until it is within shooting range, then keeps that distance
    Count
};

// Replicated in S2C_EnemyState so clients can show what an enemy is doing.
enum class EnemyStateId : std::uint8_t
{
    Idle = 0, // waits at (or walks back to) its spawn point
    Chase,    // moves toward the target player
    Attack,   // in range: faces the target and swings on cooldown
    Dead,     // not targetable; respawns at home after respawnTicks
    Count
};

struct EnemyArchetype
{
    const char* name;
    std::uint16_t maxHp;
    float moveSpeed;      // m/s
    float aggroRadius;    // m: an Idle enemy starts chasing a player this close
    float loseRadius;     // m: a chased player farther than this is dropped (> aggroRadius, avoids flicker)
    float attackRange;    // m: planar distance at which Chase turns into Attack
    std::uint16_t attackDamage;
    std::uint32_t attackCooldownTicks; // at kTickRateHz
    std::uint32_t respawnTicks;        // Dead -> Idle at home
    float capsuleRadius;  // m: hit volume (also the client's default cube footprint)
    float capsuleHeight;  // m: total height incl. hemispheres
};

inline constexpr std::array<EnemyArchetype, static_cast<std::size_t>(EnemyArchetypeId::Count)> kEnemyArchetypes{{
    // Grunt is faster than a walking player (1.31 m/s) but slower than a running one (6 m/s): Left Shift escapes it.
    // name      hp   speed aggro  lose   range dmg cooldown               respawn          radius height
    {"Grunt",   100, 4.0f, 10.0f, 15.0f, 1.6f, 10, kTickRateHz,            5 * kTickRateHz, 0.45f, 1.6f},
    {"Ranged",   60, 2.5f, 14.0f, 20.0f, 8.0f,  5, kTickRateHz * 3 / 2,    5 * kTickRateHz, 0.4f,  1.5f},
}};

[[nodiscard]] constexpr bool IsValidArchetype(std::uint8_t value) noexcept
{
    return value < static_cast<std::uint8_t>(EnemyArchetypeId::Count);
}

[[nodiscard]] constexpr const EnemyArchetype& GetArchetype(EnemyArchetypeId id) noexcept
{
    return kEnemyArchetypes[static_cast<std::size_t>(id)];
}

// Vertical capsule from the feet, sized by the archetype.
[[nodiscard]] constexpr collision::Capsule MakeEnemyCapsule(EnemyArchetypeId id, const math::Vec3& feet) noexcept
{
    const EnemyArchetype& type = GetArchetype(id);
    return {feet + math::Vec3{0.0f, type.capsuleRadius, 0.0f},
            feet + math::Vec3{0.0f, type.capsuleHeight - type.capsuleRadius, 0.0f}, type.capsuleRadius};
}

// ----- Entity ids -------------------------------------------------------------
// Players are numbered 1, 2, 3, ... by the room. Enemies use the same 32-bit space with the top bit set,
// so one id in a hit packet or TargetView always says which kind it is and the two never collide.
inline constexpr std::uint32_t kEnemyIdFlag = 0x8000'0000u;

[[nodiscard]] constexpr bool IsEnemyId(std::uint32_t id) noexcept
{
    return (id & kEnemyIdFlag) != 0;
}

[[nodiscard]] constexpr std::uint32_t MakeEnemyId(std::uint32_t serial) noexcept
{
    return kEnemyIdFlag | (serial & ~kEnemyIdFlag);
}

// ----- Spawn table ------------------------------------------------------------
// Where the room places enemies at start-up. Radius 12 sits between the client's prop rings (8 m, 18 m)
// and outside the player spawn circle (5 m).
struct EnemySpawn
{
    EnemyArchetypeId archetype;
    math::Vec3 position; // feet
    float yaw;
};

inline constexpr std::array<EnemySpawn, 6> kEnemySpawns{{
    {EnemyArchetypeId::Grunt, {4.6f, 0.0f, 11.1f}, math::kPi},
    {EnemyArchetypeId::Grunt, {11.1f, 0.0f, -4.6f}, -math::kPi / 2.0f},
    {EnemyArchetypeId::Grunt, {-4.6f, 0.0f, -11.1f}, 0.0f},
    {EnemyArchetypeId::Grunt, {-11.1f, 0.0f, 4.6f}, math::kPi / 2.0f},
    {EnemyArchetypeId::Ranged, {0.0f, 0.0f, -24.0f}, 0.0f},
    {EnemyArchetypeId::Ranged, {-24.0f, 0.0f, 0.0f}, math::kPi / 2.0f},
}};

} // namespace game
