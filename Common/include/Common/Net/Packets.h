#pragma once

// Fixed-layout POD packets. Each struct begins with a PacketHeader so it can be sent
// with a single memcpy into a pooled send buffer (no per-packet heap allocation).
//
// Authority model: clients send INTENT (input, aim direction, swing yaw); the server
// rebuilds the hit volume from its own authoritative transform and validates it.

#include "Common/Game/CombatClass.h"
#include "Common/Game/EnemyArchetype.h"
#include "Common/Math/MathTypes.h"
#include "Common/Net/Protocol.h"

#include <concepts>
#include <cstdint>
#include <type_traits>

namespace net
{

using math::Vec3;
using game::ClassType;

#pragma pack(push, 1)

// ---------------------------------------------------------------------------
// Session / room
// ---------------------------------------------------------------------------
struct C2S_Login
{
    static constexpr PacketId kId = PacketId::C2S_Login;
    PacketHeader header;
    char nickname[16]; // null-terminated if shorter than 16
    ClassType classType;
};

struct S2C_LoginResult
{
    static constexpr PacketId kId = PacketId::S2C_LoginResult;
    PacketHeader header;
    std::uint8_t success;
    std::uint32_t playerId;
    ClassType classType;
    Vec3 spawnPosition;
};

struct S2C_PlayerSpawn
{
    static constexpr PacketId kId = PacketId::S2C_PlayerSpawn;
    PacketHeader header;
    std::uint32_t playerId;
    ClassType classType;
    Vec3 position;
    float yaw;
};

// ---------------------------------------------------------------------------
// Movement (client prediction + server reconciliation)
// ---------------------------------------------------------------------------
struct C2S_MoveInput
{
    static constexpr PacketId kId = PacketId::C2S_MoveInput;
    PacketHeader header;
    std::uint32_t inputSeq;
    float moveX; // [-1, 1]
    float moveZ; // [-1, 1]
    float yaw;   // radians
    std::uint8_t buttons; // MoveButton bits; edge-triggered actions (jump) are set only on the press
};

// C2S_MoveInput::buttons bits.
enum MoveButton : std::uint8_t
{
    kMoveButtonJump = 1u << 0,   // edge: set on the tick Space was pressed
    kMoveButtonSprint = 1u << 1, // level: set while Left Shift is held (run instead of walk)
};

struct S2C_PlayerState
{
    static constexpr PacketId kId = PacketId::S2C_PlayerState;
    PacketHeader header;
    std::uint32_t playerId;
    std::uint32_t lastProcessedInputSeq;
    std::uint32_t serverTick;
    Vec3 position;
    Vec3 velocity; // used by remote clients for dead reckoning
    float yaw;
};

struct S2C_PlayerDespawn
{
    static constexpr PacketId kId = PacketId::S2C_PlayerDespawn;
    PacketHeader header;
    std::uint32_t playerId; // the player left the room; remove its entity
};

// ---------------------------------------------------------------------------
// Enemies (server-owned; ids carry game::kEnemyIdFlag)
// ---------------------------------------------------------------------------
struct S2C_EnemySpawn
{
    static constexpr PacketId kId = PacketId::S2C_EnemySpawn;
    PacketHeader header;
    std::uint32_t enemyId;
    game::EnemyArchetypeId archetype; // everything kind-specific is looked up in game::kEnemyArchetypes
    Vec3 position;                    // feet
    float yaw;
    std::uint16_t hp;
};

struct S2C_EnemyState
{
    static constexpr PacketId kId = PacketId::S2C_EnemyState;
    PacketHeader header;
    std::uint32_t enemyId;
    std::uint32_t serverTick;
    Vec3 position;
    float yaw;
    std::uint16_t hp;
    game::EnemyStateId state;
};

struct S2C_EnemyDespawn
{
    static constexpr PacketId kId = PacketId::S2C_EnemyDespawn;
    PacketHeader header;
    std::uint32_t enemyId;
};

// ---------------------------------------------------------------------------
// Frost Archer
// ---------------------------------------------------------------------------
struct C2S_FireArrow
{
    static constexpr PacketId kId = PacketId::C2S_FireArrow;
    PacketHeader header;
    std::uint32_t inputSeq;
    std::uint32_t clientTick; // for server-side lag compensation (rewind)
    Vec3 aimDirection;        // normalized; origin is taken from the server transform
};

struct S2C_ArrowHit
{
    static constexpr PacketId kId = PacketId::S2C_ArrowHit;
    PacketHeader header;
    std::uint32_t shooterId;
    std::uint32_t inputSeq; // the shooter's C2S_FireArrow::inputSeq: which predicted arrow this is
    std::uint32_t targetId;
    std::uint16_t damage;
    Vec3 impactPosition; // spawn point of the GPU frost shard burst
    float timeOfImpact;  // [0, 1] along the kMaxRange path; flight time = timeOfImpact * kMaxRange / kArrowSpeed
};

// ---------------------------------------------------------------------------
// Lightning Swordsman
// ---------------------------------------------------------------------------
struct C2S_SwordSlash
{
    static constexpr PacketId kId = PacketId::C2S_SwordSlash;
    PacketHeader header;
    std::uint32_t inputSeq;
    std::uint32_t clientTick;
    float swingYaw; // slash OBB is rebuilt server-side from position + yaw
};

struct S2C_SlashHit
{
    static constexpr PacketId kId = PacketId::S2C_SlashHit;
    PacketHeader header;
    std::uint32_t attackerId;
    std::uint32_t targetId;
    std::uint16_t damage;
    Vec3 hitPosition;
};

struct S2C_ChainLightning
{
    static constexpr PacketId kId = PacketId::S2C_ChainLightning;
    static constexpr std::uint8_t kMaxTargets = game::LightningSwordsmanTuning::kMaxChainTargets;

    PacketHeader header;
    std::uint32_t attackerId;
    std::uint32_t originTargetId; // first target hit by the slash
    std::uint8_t count;           // valid entries in the arrays below
    std::uint32_t targetIds[kMaxTargets];
    std::uint16_t damages[kMaxTargets];
};

// ---------------------------------------------------------------------------
// Utility
// ---------------------------------------------------------------------------
struct C2S_Ping
{
    static constexpr PacketId kId = PacketId::C2S_Ping;
    PacketHeader header;
    std::uint64_t clientTimeUs;
};

struct S2C_Pong
{
    static constexpr PacketId kId = PacketId::S2C_Pong;
    PacketHeader header;
    std::uint64_t clientTimeUs; // echoed back for RTT
    std::uint32_t serverTick;
};

#pragma pack(pop)

// Every packet type must be trivially copyable, carry its id, and fit in one slab.
template <typename T>
concept Packet = std::is_trivially_copyable_v<T> && std::is_standard_layout_v<T> &&
                 requires { { T::kId } -> std::convertible_to<PacketId>; } &&
                 (sizeof(T) >= sizeof(PacketHeader)) && (sizeof(T) <= kMaxPacketSize);

// Value-initialises the packet and fills in its header.
template <Packet T>
[[nodiscard]] constexpr T MakePacket() noexcept
{
    T packet{};
    packet.header.size = static_cast<std::uint16_t>(sizeof(T));
    packet.header.id = static_cast<std::uint16_t>(T::kId);
    return packet;
}

static_assert(Packet<C2S_Login>);
static_assert(Packet<S2C_LoginResult>);
static_assert(Packet<S2C_PlayerSpawn>);
static_assert(Packet<S2C_PlayerDespawn>);
static_assert(Packet<C2S_MoveInput>);
static_assert(Packet<S2C_PlayerState>);
static_assert(Packet<S2C_EnemySpawn>);
static_assert(Packet<S2C_EnemyState>);
static_assert(Packet<S2C_EnemyDespawn>);
static_assert(Packet<C2S_FireArrow>);
static_assert(Packet<S2C_ArrowHit>);
static_assert(Packet<C2S_SwordSlash>);
static_assert(Packet<S2C_SlashHit>);
static_assert(Packet<S2C_ChainLightning>);
static_assert(Packet<C2S_Ping>);
static_assert(Packet<S2C_Pong>);

} // namespace net
