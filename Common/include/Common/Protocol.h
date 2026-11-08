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
    C2S_Login = 1000,
    C2S_MoveInput,
    C2S_CastSpell,
    C2S_Ping,

    // Server -> Client : 2000 range
    S2C_LoginResult = 2000,
    S2C_PlayerState,
    S2C_SpellHit,
    S2C_Pong,

    Max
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
    return (id >= static_cast<std::uint16_t>(PacketId::C2S_Login) &&
            id <= static_cast<std::uint16_t>(PacketId::C2S_Ping)) ||
           (id >= static_cast<std::uint16_t>(PacketId::S2C_LoginResult) &&
            id <= static_cast<std::uint16_t>(PacketId::S2C_Pong));
}

} // namespace net
