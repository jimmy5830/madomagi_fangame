#include "Common/Net/Protocol.h"

#include <cstring>

namespace net
{

ParseResult TryParseHeader(std::span<const std::byte> stream, PacketHeader& outHeader) noexcept
{
    if (stream.size() < kHeaderSize)
    {
        return ParseResult::NeedMoreData;
    }

    PacketHeader header;
    std::memcpy(&header, stream.data(), kHeaderSize); // avoids unaligned/aliasing UB

    if (header.size < kHeaderSize || header.size > kMaxPacketSize)
    {
        return ParseResult::InvalidSize;
    }
    if (!IsValidPacketId(header.id))
    {
        return ParseResult::InvalidId;
    }
    if (stream.size() < header.size)
    {
        return ParseResult::NeedMoreData;
    }

    outHeader = header;
    return ParseResult::Ok;
}

} // namespace net
