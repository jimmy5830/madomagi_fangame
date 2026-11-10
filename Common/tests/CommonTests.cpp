#include "TestHarness.h"

#include "Common/Collision/Intersect.h"
#include "Common/Core/LockFreeIndexStack.h"
#include "Common/Core/SpscRingBuffer.h"
#include "Common/Game/CombatClass.h"
#include "Common/Net/Packets.h"
#include "Common/Net/Protocol.h"

#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

namespace
{

using math::Vec3;

template <typename T>
std::array<std::byte, sizeof(T)> ToBytes(const T& value)
{
    std::array<std::byte, sizeof(T)> bytes{};
    std::memcpy(bytes.data(), &value, sizeof(T));
    return bytes;
}

// ----- Net -----------------------------------------------------------------
void TestMakePacket()
{
    const auto p = net::MakePacket<net::C2S_FireArrow>();
    CHECK(p.header.size == sizeof(net::C2S_FireArrow));
    CHECK(p.header.id == static_cast<std::uint16_t>(net::PacketId::C2S_FireArrow));
    CHECK(p.inputSeq == 0);

    const auto chain = net::MakePacket<net::S2C_ChainLightning>();
    CHECK(chain.count == 0);
    CHECK(net::S2C_ChainLightning::kMaxTargets == 5);
}

void TestParseHeader()
{
    net::PacketHeader out{};

    auto packet = net::MakePacket<net::S2C_PlayerState>();
    packet.playerId = 42;
    const auto bytes = ToBytes(packet);

    CHECK(net::TryParseHeader(bytes, out) == net::ParseResult::Ok);
    CHECK(out.size == sizeof(net::S2C_PlayerState));

    CHECK(net::TryParseHeader(std::span(bytes).first(2), out) == net::ParseResult::NeedMoreData);
    CHECK(net::TryParseHeader(std::span(bytes).first(sizeof(bytes) - 1), out) == net::ParseResult::NeedMoreData);

    net::PacketHeader bad{2, static_cast<std::uint16_t>(net::PacketId::C2S_Ping)};
    CHECK(net::TryParseHeader(ToBytes(bad), out) == net::ParseResult::InvalidSize);

    bad = {static_cast<std::uint16_t>(net::kMaxPacketSize + 1), static_cast<std::uint16_t>(net::PacketId::C2S_Ping)};
    CHECK(net::TryParseHeader(ToBytes(bad), out) == net::ParseResult::InvalidSize);

    // Sentinels and gaps are not valid ids.
    bad = {net::kHeaderSize, static_cast<std::uint16_t>(net::PacketId::C2S_End)};
    CHECK(net::TryParseHeader(ToBytes(bad), out) == net::ParseResult::InvalidId);
    bad = {net::kHeaderSize, 1500};
    CHECK(net::TryParseHeader(ToBytes(bad), out) == net::ParseResult::InvalidId);
}

// ----- Core ----------------------------------------------------------------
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
    static core::SpscRingBuffer<std::uint32_t, 1024> ring;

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

void TestIndexStackSingleThread()
{
    core::LockFreeIndexStack stack;
    stack.Init(3);
    std::uint32_t a = 99, b = 99, c = 99, d = 99;

    CHECK(stack.Pop(a) && a == 0);
    CHECK(stack.Pop(b) && b == 1);
    CHECK(stack.Pop(c) && c == 2);
    CHECK(!stack.Pop(d));
    CHECK(stack.SizeApprox() == 0);

    stack.Push(b);
    CHECK(stack.Pop(d) && d == 1); // LIFO
    stack.Push(a);
    stack.Push(c);
    stack.Push(d);
    CHECK(stack.SizeApprox() == 3);
}

void TestIndexStackConcurrentOwnership()
{
    // Every index must be owned by at most one thread at any time (ABA would break this).
    constexpr std::uint32_t kCapacity = 64;
    constexpr int kThreads = 8;
    constexpr int kIterations = 200'000;

    core::LockFreeIndexStack stack;
    stack.Init(kCapacity);
    auto owned = std::make_unique<std::atomic<bool>[]>(kCapacity);
    std::atomic<bool> violation{false};

    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t)
    {
        threads.emplace_back([&] {
            for (int i = 0; i < kIterations; ++i)
            {
                std::uint32_t index = 0;
                if (!stack.Pop(index))
                {
                    continue;
                }
                if (owned[index].exchange(true))
                {
                    violation.store(true);
                }
                owned[index].store(false);
                stack.Push(index);
            }
        });
    }
    for (auto& thread : threads)
    {
        thread.join();
    }

    CHECK(!violation.load());
    CHECK(stack.SizeApprox() == kCapacity);

    // Drain: each index exactly once.
    std::array<bool, kCapacity> seen{};
    std::uint32_t index = 0;
    std::uint32_t count = 0;
    while (stack.Pop(index))
    {
        CHECK(index < kCapacity && !seen[index]);
        seen[index] = true;
        ++count;
    }
    CHECK(count == kCapacity);
}

// ----- Math / Collision ----------------------------------------------------
void TestQuatRotate()
{
    const Vec3 forward = math::Rotate(math::Quat::FromYaw(math::kPi * 0.5f), {0.0f, 0.0f, 1.0f});
    CHECK(test::Near(forward.x, 1.0f) && test::Near(forward.y, 0.0f) && test::Near(forward.z, 0.0f));
}

void TestSegmentSegment()
{
    // Perpendicular skew segments 2 units apart on Y.
    const auto cp = collision::ClosestPointsSegmentSegment({{-1, 0, 0}, {1, 0, 0}}, {{0, 2, -1}, {0, 2, 1}});
    CHECK(test::Near(cp.distanceSq, 4.0f));
    CHECK(test::Near(cp.s, 0.5f) && test::Near(cp.t, 0.5f));
}

void TestSweptSphereVsCapsule()
{
    const collision::Capsule target = game::MakeCharacterCapsule({0.0f, 0.0f, 10.0f});
    collision::SweepHit hit{};

    // Straight shot at chest height: first contact at z = 10 - (0.4 + 0.1).
    CHECK(collision::SweptSphereVsCapsule({{0, 1.3f, 0}, {0, 1.3f, 20}}, 0.1f, target, hit));
    CHECK(test::Near(hit.position.z, 9.5f));
    CHECK(test::Near(hit.t, 9.5f / 20.0f));

    // Passes 1 m to the side: miss.
    CHECK(!collision::SweptSphereVsCapsule({{1, 1.3f, 0}, {1, 1.3f, 20}}, 0.1f, target, hit));

    // Path ends before the target: miss.
    CHECK(!collision::SweptSphereVsCapsule({{0, 1.3f, 0}, {0, 1.3f, 9}}, 0.1f, target, hit));
}

void TestObbVsCapsule()
{
    const collision::Obb box =
        collision::Obb::FromRotation({0, 1, 0}, {1.0f, 0.5f, 1.0f}, math::Quat::FromYaw(math::kPi * 0.25f));

    CHECK(collision::ObbVsCapsule(box, game::MakeCharacterCapsule({0.0f, 0.0f, 0.0f})));  // inside
    CHECK(collision::ObbVsCapsule(box, game::MakeCharacterCapsule({0.0f, 0.0f, 1.6f})));  // corner reach ~1.41 + 0.4
    CHECK(!collision::ObbVsCapsule(box, game::MakeCharacterCapsule({0.0f, 0.0f, 2.0f}))); // just outside
}

} // namespace

int main()
{
    const test::TestCase tests[] = {
        {"MakePacket", TestMakePacket},
        {"ParseHeader", TestParseHeader},
        {"SpscSingleThread", TestSpscSingleThread},
        {"SpscTwoThreads", TestSpscTwoThreads},
        {"IndexStackSingleThread", TestIndexStackSingleThread},
        {"IndexStackConcurrentOwnership", TestIndexStackConcurrentOwnership},
        {"QuatRotate", TestQuatRotate},
        {"SegmentSegment", TestSegmentSegment},
        {"SweptSphereVsCapsule", TestSweptSphereVsCapsule},
        {"ObbVsCapsule", TestObbVsCapsule},
    };
    return test::RunAll(tests);
}
