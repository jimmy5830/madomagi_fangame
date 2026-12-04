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
    // Multi-tick attack in progress (boss laser, Common/Game/BossLaser.h), so clients can play its effect.
    game::EnemyAttackPhase attackPhase;
    std::uint16_t attackPhaseTicks; // ticks since the phase began (saturates)
    Vec3 aimPoint;                  // ground point the laser tracks / strikes
};

// A player took damage (an enemy attack). Sent to everyone in the room; `hp` is the room's value after it.
struct S2C_PlayerHit
{
    static constexpr PacketId kId = PacketId::S2C_PlayerHit;
    PacketHeader header;
    std::uint32_t playerId;
    std::uint32_t attackerId; // enemy id (game::kEnemyIdFlag)
    std::uint16_t damage;
    std::uint16_t hp;
};

struct S2C_EnemyDespawn
{
    static constexpr PacketId kId = PacketId::S2C_EnemyDespawn;
    PacketHeader header;
    std::uint32_t enemyId;
};

// A ranged enemy fired a bolt (Common/Game/EnemyBolt.h). Its straight flight is a pure function of these fields and
// EnemyBoltTuning, so clients fly it themselves (fast-forwarded from serverTick); a miss needs no further packet.
struct S2C_EnemyBoltFire
{
    static constexpr PacketId kId = PacketId::S2C_EnemyBoltFire;
    PacketHeader header;
    std::uint32_t enemyId;
    std::uint32_t sequence;   // the enemy's shot number: (enemyId, sequence) names the bolt
    std::uint32_t serverTick; // the tick it left the muzzle; it starts moving on the next one
    Vec3 origin;
    Vec3 direction; // unit
};

// That bolt struck a player: its flight ends `distance` along the path. Damage, if any, comes as S2C_PlayerHit.
struct S2C_EnemyBoltHit
{
    static constexpr PacketId kId = PacketId::S2C_EnemyBoltHit;
    PacketHeader header;
    std::uint32_t enemyId;
    std::uint32_t sequence;
    std::uint32_t playerId;
    std::uint16_t damage; // the archetype's attackDamage (0: the hit is shown but costs no hp)
    Vec3 impactPosition;
    float distance;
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
    std::uint8_t weakPoint; // 1: struck the target's exposed weak point (damage = kWeakPointDamage)
};

// ---------------------------------------------------------------------------
// Dungeon torch puzzle (game::TorchPuzzle)
// ---------------------------------------------------------------------------
inline constexpr std::uint8_t kNoTorch = 0xFF;

// An arrow struck a torch (it stops there; the torch lights if it was cold), or, with torchIndex = kNoTorch and
// shooterId 0, the room's puzzle state for a player who just joined. litMask always carries every torch's state.
struct S2C_TorchLit
{
    static constexpr PacketId kId = PacketId::S2C_TorchLit;
    PacketHeader header;
    std::uint32_t shooterId;
    std::uint32_t inputSeq;  // the shooter's C2S_FireArrow::inputSeq: which predicted arrow stops at the torch
    std::uint8_t torchIndex; // MapDefinition::torches index, or kNoTorch (state sync)
    std::uint8_t newlyLit;   // 1: this arrow lit it (0: it was already burning)
    std::uint8_t litMask;    // bit i = torch i burns, after this hit
    Vec3 impactPosition;
    float timeOfImpact; // [0, 1] along the kMaxRange path, as S2C_ArrowHit
};

// ---------------------------------------------------------------------------
// Dart gallery gimmick (game::DartGallery)
// ---------------------------------------------------------------------------
inline constexpr std::uint8_t kNoDart = 0xFF;

// The room's dart gallery: sent when a run starts (dartIndex = kNoDart, shooterId 0), when a musket ball breaks a board
// (dartIndex = the board; the ball stops there), and to a player who just joined (kNoDart). Always the whole state:
// once `state` is Cleared the map's gated torches stand (TorchPuzzle::Unlock).
struct S2C_DartGallery
{
    static constexpr PacketId kId = PacketId::S2C_DartGallery;
    PacketHeader header;
    std::uint32_t shooterId;
    std::uint32_t inputSeq;  // the shooter's C2S_FireArrow::inputSeq: which predicted ball stops at the board
    std::uint8_t dartIndex;  // the broken board, or kNoDart (state sync)
    std::uint8_t state;      // game::DartGallery::State
    std::uint8_t hitMask;    // bit i = board i broken, after this hit
    float seconds;           // the run's clock (the boards' positions: game::DartPositionAt)
    Vec3 impactPosition;
    float timeOfImpact;      // [0, 1] along the kMaxRange path, as S2C_ArrowHit
};

// ---------------------------------------------------------------------------
// Kill count (game::KillLedger)
// ---------------------------------------------------------------------------
// Sent by a client when an enemy its own attack hit is despawned. Informational: the room only accepts it for a
// kill it credited to this player itself, and answers with the authoritative count either way.
struct C2S_KillReport
{
    static constexpr PacketId kId = PacketId::C2S_KillReport;
    PacketHeader header;
    std::uint32_t enemyId;
    std::uint32_t clientKillCount; // the client's own tally including this kill (logged on mismatch)
};

struct S2C_KillCount
{
    static constexpr PacketId kId = PacketId::S2C_KillCount;
    PacketHeader header;
    std::uint32_t playerId;
    std::uint32_t killCount; // authoritative: kills the room itself validated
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
static_assert(Packet<S2C_PlayerHit>);
static_assert(Packet<S2C_EnemyBoltFire>);
static_assert(Packet<S2C_EnemyBoltHit>);
static_assert(Packet<C2S_FireArrow>);
static_assert(Packet<S2C_ArrowHit>);
static_assert(Packet<S2C_TorchLit>);
static_assert(Packet<S2C_DartGallery>);
static_assert(Packet<C2S_SwordSlash>);
static_assert(Packet<S2C_SlashHit>);
static_assert(Packet<S2C_ChainLightning>);
static_assert(Packet<C2S_KillReport>);
static_assert(Packet<S2C_KillCount>);
static_assert(Packet<C2S_Ping>);
static_assert(Packet<S2C_Pong>);

} // namespace net
