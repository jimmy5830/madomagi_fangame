// Minimal self-contained test runner (no third-party framework).

#include "Common/Packets.h"
#include "Common/Protocol.h"
#include "Common/SpscRingBuffer.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <thread>

namespace
{

int g_failures = 0;

#define CHECK(expr)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(expr))                                                                                                   \
        {                                                                                                              \
            std::printf("  FAILED: %s (%s:%d)\n", #expr, __FILE__, __LINE__);                                          \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (false)

template <typename T>
std::array<std::byte, sizeof(T)> ToBytes(const T& value)
{
    std::array<std::byte, sizeof(T)> bytes{};
    std::memcpy(bytes.data(), &value, sizeof(T));
    return bytes;
}

void TestMakePacket()
{
    const auto p = net::MakePacket<net::C2S_MoveInput>();
    CHECK(p.header.size == sizeof(net::C2S_MoveInput));
    CHECK(p.header.id == static_cast<std::uint16_t>(net::PacketId::C2S_MoveInput));
    CHECK(p.inputSeq == 0);
}

void TestParseHeader()
{
    net::PacketHeader out{};

    auto packet = net::MakePacket<net::S2C_PlayerState>();
    packet.playerId = 42;
    const auto bytes = ToBytes(packet);

    // Full packet present.
    CHECK(net::TryParseHeader(bytes, out) == net::ParseResult::Ok);
    CHECK(out.size == sizeof(net::S2C_PlayerState));

    // Partial header, partial body.
    CHECK(net::TryParseHeader(std::span(bytes).first(2), out) == net::ParseResult::NeedMoreData);
    CHECK(net::TryParseHeader(std::span(bytes).first(sizeof(bytes) - 1), out) == net::ParseResult::NeedMoreData);

    // Malformed headers.
    net::PacketHeader bad{2, static_cast<std::uint16_t>(net::PacketId::C2S_Ping)};
    CHECK(net::TryParseHeader(ToBytes(bad), out) == net::ParseResult::InvalidSize);

    bad = {static_cast<std::uint16_t>(net::kMaxPacketSize + 1), static_cast<std::uint16_t>(net::PacketId::C2S_Ping)};
    CHECK(net::TryParseHeader(ToBytes(bad), out) == net::ParseResult::InvalidSize);

    bad = {net::kHeaderSize, 1500};
    CHECK(net::TryParseHeader(ToBytes(bad), out) == net::ParseResult::InvalidId);
}

void TestSpscSingleThread()
{
    core::SpscRingBuffer<int, 4> ring;
    int value = 0;

    CHECK(!ring.TryPop(value));
    CHECK(ring.TryPush(1));
    CHECK(ring.TryPush(2));
    CHECK(ring.TryPush(3));
    CHECK(ring.TryPush(4));
    CHECK(!ring.TryPush(5)); // full

    CHECK(ring.TryPop(value) && value == 1);
    CHECK(ring.TryPush(5)); // wraps around
    CHECK(ring.TryPop(value) && value == 2);
    CHECK(ring.TryPop(value) && value == 3);
    CHECK(ring.TryPop(value) && value == 4);
    CHECK(ring.TryPop(value) && value == 5);
    CHECK(!ring.TryPop(value));
}

void TestSpscTwoThreads()
{
    constexpr std::uint32_t kCount = 1'000'000;
    static core::SpscRingBuffer<std::uint32_t, 1024> ring; // static: keep the 4 KB buffer off the stack

    std::thread producer([] {
        for (std::uint32_t i = 0; i < kCount; ++i)
        {
            while (!ring.TryPush(i))
            {
                std::this_thread::yield();
            }
        }
    });

    bool inOrder = true;
    std::uint32_t expected = 0;
    while (expected < kCount)
    {
        std::uint32_t value = 0;
        if (ring.TryPop(value))
        {
            inOrder = inOrder && (value == expected);
            ++expected;
        }
        else
        {
            std::this_thread::yield();
        }
    }
    producer.join();

    CHECK(inOrder);
    CHECK(ring.SizeApprox() == 0);
}

} // namespace

int main()
{
    struct
    {
        const char* name;
        void (*fn)();
    } const tests[] = {
        {"MakePacket", TestMakePacket},
        {"ParseHeader", TestParseHeader},
        {"SpscSingleThread", TestSpscSingleThread},
        {"SpscTwoThreads", TestSpscTwoThreads},
    };

    for (const auto& t : tests)
    {
        const int before = g_failures;
        t.fn();
        std::printf("[%s] %s\n", g_failures == before ? "PASS" : "FAIL", t.name);
    }

    std::printf("%d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
