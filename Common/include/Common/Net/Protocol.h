#pragma once

// Wire protocol framing shared by Client and Server.
//
// Every packet on the TCP stream starts with a 4-byte header:
//   [ size : uint16 ][ id : uint16 ][ payload ... ]
// `size` is the TOTAL packet size including the header, little-endian (x86/x64 native).

#include <cstddef>
#include <cstdint>
#include <span>

namespace net
{

inline constexpr std::uint16_t kDefaultPort = 7777;
inline constexpr std::uint16_t kMaxPacketSize = 4096; // also the per-session recv/send slab size

#pragma pack(push, 1)
struct PacketHeader
{
    std::uint16_t size; // total bytes, header included
    std::uint16_t id;   // PacketId
};
#pragma pack(pop)

static_assert(sizeof(PacketHeader) == 4, "PacketHeader must be exactly 4 bytes on the wire");

inline constexpr std::uint16_t kHeaderSize = sizeof(PacketHeader);

enum class PacketId : std::uint16_t
{
    None = 0,

    // Client -> Server : 1000 range
    C2S_Begin = 1000,
    C2S_Login = C2S_Begin, // carries the selected ClassType
    C2S_MoveInput,
    C2S_FireArrow,         // Frost Archer primary attack
    C2S_SwordSlash,        // Lightning Swordsman primary attack
    C2S_Ping,
    C2S_KillReport,        // the shooter saw its kill (appended: keeps earlier wire ids stable)
    C2S_End,               // sentinel, not a real packet

    // Server -> Client : 2000 range
    S2C_Begin = 2000,
    S2C_LoginResult = S2C_Begin,
    S2C_PlayerSpawn,       // another player entered the room (with class)
    S2C_PlayerState,       // authoritative transform tick
    S2C_ArrowHit,          // validated projectile impact
    S2C_SlashHit,          // validated OBB slash hit
    S2C_ChainLightning,    // octree-resolved chain jumps after a slash hit
    S2C_Pong,
    S2C_PlayerDespawn,     // a player left the room (appended: keeps earlier wire ids stable)
    S2C_EnemySpawn,        // an enemy became visible (room start, respawn, or sent to a joining player)
    S2C_EnemyState,        // authoritative enemy transform + hp + FSM state, 30 Hz
    S2C_EnemyDespawn,      // an enemy died; it is no longer a target
    S2C_KillCount,         // a player's authoritative monster kill count
    S2C_PlayerHit,         // a player took enemy damage (+ its hp after)
    S2C_EnemyBoltFire,     // a ranged enemy shot a bolt (clients fly it themselves)
    S2C_EnemyBoltHit,      // that bolt struck a player and stopped
    S2C_TorchLit,          // an arrow struck a dungeon torch (or the puzzle state for a joiner)
    S2C_DartGallery,       // the dart minigame started, a musket ball broke a board, or its state for a joiner
    S2C_End,               // sentinel, not a real packet
};

enum class ParseResult : std::uint8_t
{
    Ok,           // a complete packet is available; header filled in
    NeedMoreData, // stream does not yet hold the full header or full packet
    InvalidSize,  // header.size < kHeaderSize or > kMaxPacketSize -> drop the session
    InvalidId,    // unknown packet id -> drop the session
};

// Inspects the front of a TCP receive buffer and decides whether a whole packet is present.
// Never allocates; never reads past `stream.size()`.
[[nodiscard]] ParseResult TryParseHeader(std::span<const std::byte> stream, PacketHeader& outHeader) noexcept;

[[nodiscard]] constexpr bool IsValidPacketId(std::uint16_t id) noexcept
{
    return (id >= static_cast<std::uint16_t>(PacketId::C2S_Begin) &&
            id < static_cast<std::uint16_t>(PacketId::C2S_End)) ||
           (id >= static_cast<std::uint16_t>(PacketId::S2C_Begin) &&
            id < static_cast<std::uint16_t>(PacketId::S2C_End));
}

} // namespace net
