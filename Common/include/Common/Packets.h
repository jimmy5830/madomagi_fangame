#pragma once

// Fixed-layout POD packets. Each struct begins with a PacketHeader so it can be sent
// with a single memcpy into a pooled send buffer (no per-packet heap allocation).

#include "Common/Protocol.h"

#include <concepts>
#include <cstdint>
#include <type_traits>

namespace net
{

#pragma pack(push, 1)

struct Vec3
{
    float x;
    float y;
    float z;
};

struct C2S_Login
{
    static constexpr PacketId kId = PacketId::C2S_Login;
    PacketHeader header;
    char nickname[16]; // null-terminated if shorter than 16
};

struct S2C_LoginResult
{
    static constexpr PacketId kId = PacketId::S2C_LoginResult;
    PacketHeader header;
    std::uint8_t success;
    std::uint32_t playerId;
    Vec3 spawnPosition;
};

// Client sends INPUT, not position: the server stays authoritative and the client
// reconciles its prediction against `lastProcessedInputSeq` in S2C_PlayerState.
struct C2S_MoveInput
{
    static constexpr PacketId kId = PacketId::C2S_MoveInput;
    PacketHeader header;
    std::uint32_t inputSeq;
    float moveX; // [-1, 1]
    float moveZ; // [-1, 1]
    float yaw;   // radians
};

enum class SpellType : std::uint8_t
{
    Frost = 0,
    Lightning = 1,
};

struct C2S_CastSpell
{
    static constexpr PacketId kId = PacketId::C2S_CastSpell;
    PacketHeader header;
    std::uint32_t inputSeq;
    SpellType spell;
    Vec3 origin;
    Vec3 direction;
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

struct S2C_SpellHit
{
    static constexpr PacketId kId = PacketId::S2C_SpellHit;
    PacketHeader header;
    std::uint32_t casterId;
    std::uint32_t targetId;
    SpellType spell;
    std::uint16_t damage;
    Vec3 hitPosition;
};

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
static_assert(Packet<C2S_MoveInput>);
static_assert(Packet<C2S_CastSpell>);
static_assert(Packet<S2C_PlayerState>);
static_assert(Packet<S2C_SpellHit>);
static_assert(Packet<C2S_Ping>);
static_assert(Packet<S2C_Pong>);

} // namespace net
