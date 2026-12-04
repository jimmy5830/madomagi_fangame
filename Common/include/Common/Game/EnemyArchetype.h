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
    Walpurgis = 2, // boss: a slow, towering witch (~10 m) with a huge hit volume, heavy hits and a long respawn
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

// What an enemy does in the Attack state (EnemyFsm.cpp AttackState). Data, like everything else per kind.
enum class EnemyAttackPattern : std::uint8_t
{
    None = 0, // closes in and faces the player but never deals damage
    Strike,   // instant hit on the target every attackCooldownTicks
    Laser,    // boss pattern: charge -> lock -> pillar beam at the ground (Common/Game/BossLaser.h)
    Bolt,     // ranged: a yellow ball shot at the target every attackCooldownTicks (Common/Game/EnemyBolt.h)
};

// Where a multi-tick attack pattern is (Laser). Replicated in S2C_EnemyState so clients can play its effect.
enum class EnemyAttackPhase : std::uint8_t
{
    None = 0, // no attack in progress
    Charge,   // gathering: the aim point tracks the target
    Lock,     // aim frozen: the last moment to step out of the marker
    Fire,     // beam live: anyone it touches takes the damage, once per shot
    Exposed,  // spent: the orb turns red and is a weak point (an arrow on it deals kWeakPointDamage)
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
    EnemyAttackPattern attackPattern;
    std::uint16_t attackDamage;
    std::uint32_t attackCooldownTicks; // at kTickRateHz (Laser: from the end of the exposed window to the next charge)
    std::uint32_t respawnTicks;        // Dead -> Idle at home
    float capsuleRadius;  // m: hit volume (also the client's default cube footprint)
    float capsuleHeight;  // m: total height incl. hemispheres
};

inline constexpr std::array<EnemyArchetype, static_cast<std::size_t>(EnemyArchetypeId::Count)> kEnemyArchetypes{{
    // Grunt is faster than a walking player (1.31 m/s) but slower than a running one (6 m/s): Left Shift escapes it.
    // Grunt chases and faces the player without attacking. Ranged keeps 8 m away and shoots a yellow bolt every 3 s
    // (EnemyBolt.h); for now a bolt that lands deals no damage (dmg 0: the hit is still validated and replicated).
    // name      hp   speed aggro  lose   range pattern                     dmg cooldown             respawn          radius height
    {"Grunt",   50, 4.0f, 10.0f, 15.0f, 1.6f, EnemyAttackPattern::None,  10, kTickRateHz,         5 * kTickRateHz, 0.45f, 1.6f},
    {"Ranged",   50, 2.5f, 14.0f, 20.0f, 8.0f, EnemyAttackPattern::Bolt,   0, kTickRateHz * 3,     5 * kTickRateHz, 0.4f,  1.5f},
    // Boss. Capsule = the cooked Walpurgis model (Client/CMakeLists.txt, --scale 1.2): ~10.4 m tall, the skirt
    // ~3.2 m in radius. attackRange is measured centre to centre: inside 14 m she stops and fires the laser
    // (BossLaser.h) down at the player; 30 damage per beam hit. 300 hp: six arrows on the body (50 each), or three
    // on the red weak point she exposes after every beam (100 each).
    {"Walpurgis", 1000, 1.5f, 25.0f, 40.0f, 14.0f, EnemyAttackPattern::Laser, 30, kTickRateHz * 3 / 2, 30 * kTickRateHz, 3.2f, 10.4f},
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

// ----- Spawn entry -------------------------------------------------------------
// One enemy placed when a map loads. Each map owns its table (Common/Game/Map.h, e.g. maps::kTestEnemySpawns).
struct EnemySpawn
{
    EnemyArchetypeId archetype;
    math::Vec3 position; // feet
    float yaw;
};

} // namespace game
