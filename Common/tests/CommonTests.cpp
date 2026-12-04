#include "TestHarness.h"

#include "Common/Collision/Intersect.h"
#include "Common/Game/BossLaser.h"
#include "Common/Combat/HitValidator.h"
#include "Common/Core/LockFreeIndexStack.h"
#include "Common/Core/SpscRingBuffer.h"
#include "Common/Game/CombatClass.h"
#include "Common/Game/DartGallery.h"
#include "Common/Game/EnemyArchetype.h"
#include "Common/Game/EnemyBolt.h"
#include "Common/Game/EnemyFsm.h"
#include "Common/Game/EnemyPool.h"
#include "Common/Game/KillLedger.h"
#include "Common/Game/Map.h"
#include "Common/Game/Movement.h"
#include "Common/Game/Projectile.h"
#include "Common/Game/SimConfig.h"
#include "Common/Game/Portal.h"
#include "Common/Game/Ribbon.h"
#include "Common/Game/StairClimb.h"
#include "Common/Game/TorchPuzzle.h"
#include "Common/Net/Packets.h"
#include "Common/Net/Protocol.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <string_view>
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

// ----- Maps ----------------------------------------------------------------
void TestMapTables()
{
    CHECK(game::IsValidMap(static_cast<std::uint8_t>(game::kDefaultMap)));
    CHECK(!game::IsValidMap(static_cast<std::uint8_t>(game::MapId::Count)));
    CHECK(std::string_view(game::GetMap(game::MapId::Test).name) == "Test");
    CHECK(game::GetMap(game::MapId::Test).enemySpawns.size() == game::maps::kTestEnemySpawns.size());
    // The Test arena's only walls are the two pillars of its arrival gate.
    CHECK(game::GetMap(game::MapId::Test).walls.size() == 2);
    CHECK(game::GetMap(game::MapId::Test).portals.size() == 1);
    CHECK(game::GetMap(game::MapId::DungeonTest2).portals.empty());
    CHECK(game::GetMap(game::MapId::DungeonTest2).stairs.empty());          // left by the gate on the upper floor
    CHECK(game::GetMap(game::MapId::DungeonTest2).exitGates.size() == 1);
    CHECK(game::GetMap(game::MapId::DungeonTest2).dartGalleries.size() == 1);
    CHECK(game::GetMap(game::MapId::DungeonTest2).sticks.size() == 1);
    CHECK(game::GetMap(game::MapId::DungeonTest2).stairwells.size() == 1); // arrival from DungeonTest3
    CHECK(game::GetMap(game::MapId::DungeonTest3).portals.empty());
    CHECK(game::GetMap(game::MapId::DungeonTest3).sticks.size() == 1);

    const game::MapDefinition& dungeon = game::GetMap(game::MapId::DungeonTest2);
    CHECK(std::string_view(dungeon.name) == "DungeonTest2");
    CHECK(dungeon.enemySpawns.empty()); // the room test map starts empty
    CHECK(dungeon.rooms.size() == 8); // seven rooms + the hall's upper floor
    for (const game::MapDefinition& map : game::kMaps)
    {
        for (const game::WallBox& wall : map.walls)
        {
            CHECK(wall.min.x < wall.max.x && wall.min.y < wall.max.y && wall.min.z < wall.max.z);
            CHECK(std::fabs(wall.min.x) <= game::MovementTuning::kArenaHalfExtent);
            CHECK(std::fabs(wall.max.z) <= game::MovementTuning::kArenaHalfExtent);
        }
        // The player starts at the origin: never inside a wall, never pushed on the first tick, on the ground.
        const Vec3 start{0.0f, 0.0f, 0.0f};
        const Vec3 resolved = game::ResolveWalls(start, game::CharacterBounds::kRadius, map.walls);
        CHECK(test::Near(resolved.x, 0.0f) && test::Near(resolved.z, 0.0f));
        CHECK(game::GroundHeight(start, map.walls) == 0.0f);
        // Every exit stair and exit gate leads to another map.
        for (const game::StairSpot& stair : map.stairs)
        {
            CHECK(game::IsValidMap(stair.exitMap) && &game::GetMap(static_cast<game::MapId>(stair.exitMap)) != &map);
        }
        for (const game::ExitGateSpot& gate : map.exitGates)
        {
            CHECK(game::IsValidMap(gate.exitMap) && &game::GetMap(static_cast<game::MapId>(gate.exitMap)) != &map);
        }
    }
}

void TestWallsPushPlayersOut()
{
    constexpr float r = 0.4f;
    const std::array<game::WallBox, 2> walls{{
        {{0.0f, 0.0f, -5.0f}, {0.5f, 4.0f, 5.0f}}, // wall along Z at x in [0, 0.5]
        {{2.0f, 0.0f, 0.0f}, {3.0f, 1.0f, 1.0f}},  // 1 m tall block
    }};
    // Clear of the wall: untouched.
    Vec3 p = game::ResolveWalls({-1.0f, 0.0f, 0.0f}, r, walls);
    CHECK(test::Near(p.x, -1.0f));
    // Overlapping from the -X side: pushed back until it just touches.
    p = game::ResolveWalls({-0.2f, 0.0f, 1.0f}, r, walls);
    CHECK(test::Near(p.x, -r) && test::Near(p.z, 1.0f));
    // Centre inside the wall, nearer its +X face: leaves through that face.
    p = game::ResolveWalls({0.4f, 0.0f, 0.0f}, r, walls);
    CHECK(test::Near(p.x, 0.5f + r));
    // Past the wall's end (corner): pushed radially away from the corner.
    p = game::ResolveWalls({0.25f, 0.0f, 5.2f}, r, walls);
    CHECK(test::Near(p.z, 5.0f + r) && test::Near(p.x, 0.25f));
    // A jump above the 1 m block clears it; on the ground it blocks.
    p = game::ResolveWalls({2.5f, 1.05f, 0.5f}, r, walls);
    CHECK(test::Near(p.x, 2.5f));
    p = game::ResolveWalls({1.8f, 0.0f, 0.5f}, r, walls);
    CHECK(test::Near(p.x, 2.0f - r));
}

void TestDungeonRoomsAreWalledWithDoors()
{
    // The 3 x 3 grid: South (origin) with SouthW / SouthE beside it, the Hall above it with West / East beside it, the
    // Gallery above the hall. A door in the middle of every shared wall.
    const game::MapDefinition& dungeon = game::GetMap(game::MapId::DungeonTest2);
    const auto dt = static_cast<float>(game::kTickSeconds);
    constexpr float kSpeed = game::MovementTuning::kMoveSpeed;
    constexpr float r = game::CharacterBounds::kRadius;
    const auto walk = [&](Vec3 p, Vec3 step) {
        for (int i = 0; i < 600; ++i)
        {
            p = game::ResolveWalls(p + step * (kSpeed * dt), r, dungeon.walls);
        }
        return p;
    };
    const auto roomName = [&](const Vec3& p) {
        const game::RoomArea* room = game::FindRoom(p, dungeon.rooms);
        return room != nullptr ? std::string_view(room->name) : std::string_view("(none)");
    };
    CHECK(roomName({0.0f, 0.0f, 0.0f}) == "South");

    // Out of the middle through the side doors, into SouthE / SouthW, up against their torches (solid stands).
    const float torchStop = 14.0f - game::TorchTuning::kFootprintHalf - r;
    Vec3 p = walk({0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f});
    CHECK(roomName(p) == "SouthE" && test::Near(p.x, torchStop, 1e-3f));
    p = walk({0.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f});
    CHECK(roomName(p) == "SouthW" && test::Near(p.x, -torchStop, 1e-3f));
    // North through the door into the hall, up against its upper floor (a wall below its top).
    const game::RoomArea& upper = dungeon.rooms[0];
    CHECK(std::string_view(upper.name) == "Upper");
    p = walk({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f});
    CHECK(roomName(p) == "Hall" && test::Near(p.z, upper.min.z - r, 1e-3f));
    // From the hall: east into East, whose gated torch is not solid (she crosses its spot) to its far wall ...
    p = walk({0.0f, 0.0f, 9.0f}, {1.0f, 0.0f, 0.0f});
    p = walk({p.x, 0.0f, 14.0f}, {1.0f, 0.0f, 0.0f});
    CHECK(roomName(p) == "East" && test::Near(p.x, 20.75f - r, 1e-3f));
    p = walk({-3.0f, 0.0f, 14.0f}, {-1.0f, 0.0f, 0.0f}); // beside the upper floor, through the west door
    CHECK(roomName(p) == "West" && test::Near(p.x, -20.75f + r, 1e-3f));
    // ... beside the upper floor up to the hall's north wall, and through its door into the gallery.
    p = walk({4.5f, 0.0f, 9.0f}, {0.0f, 0.0f, 1.0f});
    CHECK(roomName(p) == "Hall" && test::Near(p.z, 20.75f - r, 1e-3f));
    p = walk({0.0f, 0.0f, 18.0f}, {0.0f, 0.0f, 1.0f});
    CHECK(roomName(p) == "Gallery" && test::Near(p.z, 34.75f - r, 1e-3f));
    // The upper floor is a wall even mid-jump (its top is 4 m up).
    CHECK(game::ResolveWalls({0.0f, 1.0f, upper.min.z - 0.1f}, r, dungeon.walls).z <= upper.min.z - r + 1e-3f);
    // Every outside wall is closed: the dungeon is sealed (South's, SouthE's, the gallery's).
    p = walk({4.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f});
    CHECK(roomName(p) == "South" && test::Near(p.z, -6.75f + r));
    p = walk({10.0f, 0.0f, 4.0f}, {1.0f, 0.0f, 0.0f});
    CHECK(roomName(p) == "SouthE" && test::Near(p.x, 20.75f - r));
    p = walk({0.0f, 0.0f, 28.0f}, {1.0f, 0.0f, 0.0f});
    CHECK(roomName(p) == "Gallery" && test::Near(p.x, 6.75f - r));
    // The stairwell's railing in South: walking south from the origin stops in front of it.
    const game::StairwellSpot& well = dungeon.stairwells[0];
    p = walk({well.position.x, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f});
    CHECK(roomName(p) == "South" && p.z > -2.0f && p.z < 0.0f);
}

// DungeonTest2's South room: the stairwell up from DungeonTest3. She starts at the bottom of the pit, climbs out of
// it toward the door and stops on the floor, clear of its railing and of every wall.
void TestStairwellArrivalClimbsOutOfThePit()
{
    using T = game::StairClimbTuning;
    using W = game::StairwellTuning;
    const game::MapDefinition& dungeon = game::GetMap(game::MapId::DungeonTest2);
    const game::StairwellSpot& well = dungeon.stairwells[0];
    CHECK(test::Near(well.position.y, -W::kDepth));
    const Vec3 up{std::sin(well.yaw), 0.0f, std::cos(well.yaw)};

    game::StairClimbPose pose = game::EvaluateStairwellArrival(well, 0.0f);
    CHECK(pose.motion == game::StairClimbMotion::Walk && test::Near(pose.feet.y, -W::kDepth));
    CHECK(test::Near(math::Dot(pose.feet - well.position, up), W::kStartZ));
    // On the flight: the climb clip, rising, below the floor until the top.
    const float approach = (T::kClimbStartZ - W::kStartZ) / T::kWalkSpeed;
    pose = game::EvaluateStairwellArrival(well, approach + 0.5f * T::kClimbEndZ / T::kClimbSpeed);
    CHECK(pose.motion == game::StairClimbMotion::Climb && pose.feet.y < 0.0f && pose.feet.y > -W::kDepth);
    // Out: on the floor (y 0) past the opening, in the South room, nothing pushes her.
    pose = game::EvaluateStairwellArrival(well, W::ArrivalSeconds() + 1.0f);
    CHECK(pose.motion == game::StairClimbMotion::Idle && test::Near(pose.feet.y, 0.0f, 1e-4f));
    CHECK(test::Near(math::Dot(pose.feet - well.position, up), W::kWalkOutZ, 1e-3f));
    const game::RoomArea* room = game::FindRoom(pose.feet, dungeon.rooms);
    CHECK(room != nullptr && std::string_view(room->name) == "South");
    const Vec3 resolved = game::ResolveWalls(pose.feet, game::CharacterBounds::kRadius, dungeon.walls);
    CHECK(test::Near(resolved.x, pose.feet.x) && test::Near(resolved.z, pose.feet.z));
    CHECK(game::GroundHeight(pose.feet, dungeon.walls) == 0.0f);
    // Just before the end she is still walking.
    CHECK(game::EvaluateStairwellArrival(well, W::ArrivalSeconds() - 0.05f).motion == game::StairClimbMotion::Walk);
}

// DungeonTest3: up to the upper floor only by Mami's ribbon, then its open stair leads to DungeonTest2.
void TestDungeonTest3UpperFloorByRibbon()
{
    using Tuning = game::RibbonTuning;
    const game::MapDefinition& map = game::GetMap(game::MapId::DungeonTest3);
    const auto dt = static_cast<float>(game::kTickSeconds);
    constexpr float r = game::CharacterBounds::kRadius;
    const game::RoomArea* upper = &map.rooms[0];
    CHECK(std::string_view(upper->name) == "Upper");
    const float floorY = upper->min.y;
    CHECK(floorY > 1.5f * game::MovementTuning::kJumpSpeed * game::MovementTuning::kJumpSpeed /
                       (2.0f * game::MovementTuning::kGravity)); // out of a jump's reach

    // Walking into it from the hall: a wall, even mid-jump.
    Vec3 p{0.0f, 0.0f, 0.75f};
    for (int i = 0; i < 600; ++i)
    {
        p = game::ResolveWalls(p + Vec3{1.0f, 0.0f, 0.0f} * (game::MovementTuning::kMoveSpeed * dt), r, map.walls);
    }
    CHECK(test::Near(p.x, upper->min.x - r));
    CHECK(game::ResolveWalls({upper->min.x + 0.1f, 1.0f, 0.75f}, r, map.walls).x < upper->min.x);

    // From the spawn, aimed at the stick: caught (the edge does not hide it), pulled up onto the upper floor without
    // passing through its edge.
    const game::StickSpot& stick = map.sticks[0];
    const Vec3 hand{0.2f, 1.35f, 0.0f};
    const Vec3 eye{-0.5f, 1.8f, 0.0f};
    const Vec3 aimAt = stick.position + Vec3{0.0f, 2.5f, 0.0f};
    const auto target = game::FindRibbonTarget(eye, math::Normalize(aimAt - eye), hand, map.sticks, map.walls);
    CHECK(target.has_value());
    if (target)
    {
        const game::RibbonPull pull = game::MakeRibbonPull({0.0f, 0.0f, 0.0f}, stick, target->wrapPoint);
        CHECK(pull.lead > 0.0f && pull.end.y >= floorY);
        for (float u = 0.0f; u <= 1.0f; u += 0.01f)
        {
            const Vec3 feet = game::EvaluateRibbonPull(pull, u * pull.seconds);
            const bool overUpper = feet.x > upper->min.x - r && feet.z > upper->min.z - r && feet.z < upper->max.z + r;
            CHECK(!overUpper || feet.y >= floorY - 1e-3f);
        }
        // Let go at the end: she lands on the upper floor and stands there.
        Vec3 feet = game::EvaluateRibbonPull(pull, pull.seconds);
        CHECK(game::FindRoom(feet, map.rooms) == upper);
        float vy = 0.0f;
        for (int i = 0; i < 120; ++i)
        {
            game::StepVertical(feet.y, vy, false, dt, game::GroundHeight(feet, map.walls));
        }
        CHECK(test::Near(feet.y, floorY) && game::IsGrounded(feet.y, vy, game::GroundHeight(feet, map.walls)));
        // A low wrap still ends her on its floor, not inside it.
        CHECK(game::MakeRibbonPull({0.0f, 0.0f, 0.0f}, stick, stick.position + Vec3{0.0f, Tuning::kWrapMinHeight, 0.0f})
                  .end.y >= floorY);
    }
    // Pressed against the edge from below, the edge hides the stick.
    CHECK(!game::FindRibbonTarget({upper->min.x - 0.9f, 1.8f, 0.75f},
                                  math::Normalize(stick.position + Vec3{0.0f, 2.0f, 0.0f} - Vec3{upper->min.x - 0.9f, 1.8f, 0.75f}),
                                  {upper->min.x - 0.5f, 1.35f, 0.75f}, map.sticks, map.walls));

    // Walking off its west edge: the floor runs out and she falls back to the hall.
    Vec3 feet{upper->min.x + 1.0f, floorY, 0.75f};
    float vy = 0.0f;
    for (int i = 0; i < 180; ++i)
    {
        feet.x -= game::MovementTuning::kWalkSpeed * dt;
        feet = game::ResolveWalls(feet, r, map.walls);
        game::StepVertical(feet.y, vy, false, dt, game::GroundHeight(feet, map.walls));
    }
    CHECK(feet.y == 0.0f && feet.x < upper->min.x);

    // The stair stands on the upper floor, open from the start (no torches), and leads to DungeonTest2.
    CHECK(map.torches.empty() && map.stairs.size() == 1);
    const game::StairSpot& stair = map.stairs[0];
    CHECK(stair.exitMap == static_cast<std::uint8_t>(game::MapId::DungeonTest2));
    CHECK(test::Near(stair.position.y, floorY));
    const Vec3 padCentre{(stair.padMin.x + stair.padMax.x) * 0.5f, floorY, (stair.padMin.z + stair.padMax.z) * 0.5f};
    CHECK(game::OnExitPad(stair, padCentre) && game::FindRoom(padCentre, map.rooms) == upper);
    const Vec3 standing = game::ResolveWalls(padCentre, r, map.walls);
    CHECK(test::Near(standing.x, padCentre.x) && test::Near(standing.z, padCentre.z));
    CHECK(test::Near(game::GroundHeight(padCentre, map.walls), floorY));
    // Its climb ends on the landing, the stair's height above the upper floor.
    const game::StairClimbPose top = game::EvaluateStairClimb(stair, padCentre, 60.0f);
    CHECK(test::Near(top.feet.y, floorY + game::StairClimbTuning::kLandingHeight));
}

// Arrows stop at walls: a torch behind one cannot be lit, the same torch seen through its door can.
void TestArrowsStopAtDungeonWalls()
{
    collision::SweepHit sweep{};
    const collision::Segment ray{{0.0f, 1.0f, 0.0f}, {10.0f, 1.0f, 0.0f}};
    CHECK(collision::SweptSphereVsAabb(ray, 0.1f, {4.0f, 0.0f, -1.0f}, {5.0f, 2.0f, 1.0f}, sweep));
    CHECK(test::Near(sweep.t, 0.39f) && test::Near(sweep.position.x, 3.9f));
    CHECK(!collision::SweptSphereVsAabb(ray, 0.1f, {4.0f, 1.2f, -1.0f}, {5.0f, 2.0f, 1.0f}, sweep)); // passes under
    CHECK(collision::SweptSphereVsAabb(ray, 0.1f, {-1.0f, 0.0f, -1.0f}, {1.0f, 2.0f, 1.0f}, sweep) && sweep.t == 0.0f);

    const game::MapDefinition& dungeon = game::GetMap(game::MapId::DungeonTest2);
    const game::TorchSpot& east = dungeon.torches[1]; // SouthE
    CHECK(test::Near(east.position.x, 14.0f) && test::Near(east.position.z, 0.0f));
    const collision::Capsule volume = game::TorchHitVolume(east);
    const auto torchPath = std::span<const collision::Capsule>(&volume, 1);
    const auto aimFrom = [&](const Vec3& feet) {
        return math::Normalize(game::TorchFlamePosition(east) -
                               (feet + Vec3{0.0f, game::CharacterBounds::kAttackHeight, 0.0f}));
    };

    // From the middle of South: straight through the east door, the torch comes before any wall.
    Vec3 feet{0.0f, 0.0f, 0.0f};
    auto torch = combat::ValidateArrowStatic(feet, aimFrom(feet), torchPath);
    auto wall = combat::ValidateArrowWalls(feet, aimFrom(feet), dungeon.walls);
    CHECK(torch.has_value() && torch && combat::BeforeWall(torch->timeOfImpact, wall));
    // From (0, 0, 4) the line to it crosses x = 7 at z = 2, beside the door: the wall takes the arrow first.
    feet = {0.0f, 0.0f, 4.0f};
    torch = combat::ValidateArrowStatic(feet, aimFrom(feet), torchPath);
    wall = combat::ValidateArrowWalls(feet, aimFrom(feet), dungeon.walls);
    CHECK(torch.has_value() && wall.has_value());
    if (torch && wall)
    {
        CHECK(!combat::BeforeWall(torch->timeOfImpact, wall));
        CHECK(test::Near(wall->impactPosition.x, 6.75f - game::FrostArcherTuning::kArrowRadius, 1e-2f));
    }
}

// ----- Dungeon torch puzzle --------------------------------------------------
void TestTorchPuzzleLightsEachOnceAndSolves()
{
    const std::array<game::TorchSpot, 3> spots{{{{5.0f, 0.0f, 0.0f}}, {{0.0f, 0.0f, 5.0f}}, {{-5.0f, 0.0f, 0.0f}}}};
    game::TorchPuzzle puzzle;
    CHECK(!puzzle.Solved()); // no torches: nothing to solve, the stair stays shut
    puzzle.Load(spots);
    CHECK(puzzle.TorchCount() == 3 && puzzle.LitCount() == 0 && !puzzle.Solved());
    CHECK(puzzle.Light(1) && puzzle.IsLit(1) && puzzle.LitMask() == 0b010);
    CHECK(!puzzle.Light(1)); // already burning
    CHECK(!puzzle.Light(3)); // no such torch
    CHECK(puzzle.Light(0) && !puzzle.Solved());
    CHECK(puzzle.Light(2) && puzzle.Solved() && puzzle.LitCount() == 3);
    puzzle.Load(spots); // reloading the map puts every fire out
    CHECK(puzzle.LitMask() == 0);
    puzzle.SetLitMask(0xFF); // a room mask: bits past the torch count are dropped
    CHECK(puzzle.LitMask() == 0b111 && puzzle.Solved());
}

void TestArrowLightsTheFirstTorchOnItsPath()
{
    // Two torches in a row along +Z from a shooter at the origin, a third off to the side.
    const std::array<game::TorchSpot, 3> spots{{{{0.0f, 0.0f, 12.0f}}, {{0.0f, 0.0f, 6.0f}}, {{6.0f, 0.0f, 0.0f}}}};
    game::TorchPuzzle puzzle;
    puzzle.Load(spots);
    std::array<collision::Capsule, game::TorchPuzzle::kMaxTorches> volumes{};
    const std::size_t count = puzzle.CollectHitVolumes(volumes);
    CHECK(count == 3);
    const auto statics = std::span<const collision::Capsule>(volumes.data(), count);

    // Level shot from the muzzle (kAttackHeight 1.3 m, inside the torch's [0.85, 2.1] band): the nearer one.
    const auto hit = combat::ValidateArrowStatic({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, statics);
    CHECK(hit.has_value() && hit->index == 1);
    if (hit)
    {
        CHECK(test::Near(hit->impactPosition.z,
                         6.0f - game::TorchTuning::kHitRadius - game::FrostArcherTuning::kArrowRadius, 1e-2f));
        // The same path parameter as ValidateArrow: comparable with an enemy hit.
        CHECK(test::Near(hit->timeOfImpact * game::FrostArcherTuning::kMaxRange, hit->impactPosition.z, 1e-2f));
    }
    // Aimed between them: nothing. Aimed high over the torch (past its flame): nothing.
    CHECK(!combat::ValidateArrowStatic({0.0f, 0.0f, 0.0f}, math::Normalize(Vec3{1.0f, 0.0f, 1.0f}), statics));
    CHECK(!combat::ValidateArrowStatic({0.0f, 0.0f, 0.0f}, math::Normalize(Vec3{0.0f, 0.5f, 1.0f}), statics));
    CHECK(!combat::ValidateArrowStatic({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, statics)); // malformed aim

    // Exit pad: XZ footprint, up to its top.
    const game::StairSpot stair{{0.0f, 0.0f, 0.0f}, 0.0f, {-1.0f, 0.0f, -2.0f}, {1.0f, 0.5f, -1.0f}, 0};
    CHECK(game::OnExitPad(stair, {0.5f, 0.0f, -1.5f}));
    CHECK(!game::OnExitPad(stair, {0.5f, 0.0f, -0.5f}));
    CHECK(!game::OnExitPad(stair, {0.5f, 1.0f, -1.5f})); // jumping over it
}

void TestDungeonTorchesGatedAndSolid()
{
    const game::MapDefinition& dungeon = game::GetMap(game::MapId::DungeonTest2);
    CHECK(dungeon.torches.size() == 4 && dungeon.torches.size() <= game::TorchPuzzle::kMaxTorches);
    std::size_t gated = 0;
    for (const game::TorchSpot& torch : dungeon.torches)
    {
        // Every torch stands inside a room; the ungated stands are solid, the gated ones are not (no wall box).
        CHECK(game::FindRoom(torch.position, dungeon.rooms) != nullptr);
        const Vec3 pushed = game::ResolveWalls(torch.position + Vec3{0.1f, 0.0f, 0.0f},
                                               game::CharacterBounds::kRadius, dungeon.walls);
        if (torch.gated != 0)
        {
            ++gated;
            CHECK(test::Near(pushed.x, torch.position.x + 0.1f));
        }
        else
        {
            CHECK(std::fabs(pushed.x - torch.position.x) >= game::TorchTuning::kFootprintHalf);
        }
    }
    CHECK(gated == 2);

    // The puzzle: gated torches are absent (no hit volume, cannot be lit) until Unlock(); Solved() wants all four.
    game::TorchPuzzle puzzle;
    puzzle.Load(dungeon.torches);
    CHECK(puzzle.TorchCount() == 4 && puzzle.HasGated() && !puzzle.Unlocked());
    CHECK(puzzle.IsPresent(0) && puzzle.IsPresent(1) && !puzzle.IsPresent(2) && !puzzle.IsPresent(3));
    std::array<collision::Capsule, game::TorchPuzzle::kMaxTorches> volumes{};
    std::array<std::uint8_t, game::TorchPuzzle::kMaxTorches> indices{};
    CHECK(puzzle.CollectHitVolumes(volumes, indices) == 2 && indices[0] == 0 && indices[1] == 1);
    CHECK(!puzzle.Light(2));
    puzzle.SetLitMask(0xFF); // a room mask never lights an absent torch
    CHECK(puzzle.LitMask() == 0b0011 && !puzzle.Solved());
    CHECK(puzzle.Unlock() && !puzzle.Unlock());
    CHECK(puzzle.CollectHitVolumes(volumes, indices) == 4 && indices[2] == 2 && indices[3] == 3);
    CHECK(puzzle.Light(2) && !puzzle.Solved() && puzzle.Light(3) && puzzle.Solved());
    puzzle.Load(dungeon.torches); // reloading the map gates them again
    CHECK(!puzzle.IsPresent(2) && puzzle.LitMask() == 0);
}

// The hall's upper floor: only Mami's ribbon gets her up; the exit gate on it, in front of the stick, leads to Test.
void TestDungeonTest2HallUpperFloorAndGate()
{
    const game::MapDefinition& map = game::GetMap(game::MapId::DungeonTest2);
    const auto dt = static_cast<float>(game::kTickSeconds);
    constexpr float r = game::CharacterBounds::kRadius;
    const game::RoomArea& upper = map.rooms[0];
    const float floorY = upper.min.y;
    CHECK(floorY > 1.5f * game::MovementTuning::kJumpSpeed * game::MovementTuning::kJumpSpeed /
                       (2.0f * game::MovementTuning::kGravity)); // out of a jump's reach

    // From just inside the hall's south door, aimed at the stick: caught over the edge, pulled up onto the floor.
    const game::StickSpot& stick = map.sticks[0];
    CHECK(test::Near(stick.position.y, floorY) && game::FindRoom(stick.position, map.rooms) == &upper);
    const Vec3 feet0{0.0f, 0.0f, 7.6f};
    const Vec3 hand{0.2f, 1.35f, 7.6f};
    const Vec3 eye{0.0f, 1.8f, 7.0f};
    const Vec3 aimAt = stick.position + Vec3{0.0f, 3.0f, 0.0f};
    const auto target = game::FindRibbonTarget(eye, math::Normalize(aimAt - eye), hand, map.sticks, map.walls);
    CHECK(target.has_value());
    if (target)
    {
        const game::RibbonPull pull = game::MakeRibbonPull(feet0, stick, target->wrapPoint);
        CHECK(pull.lead > 0.0f && pull.end.y >= floorY);
        for (float u = 0.0f; u <= 1.0f; u += 0.01f)
        {
            const Vec3 feet = game::EvaluateRibbonPull(pull, u * pull.seconds);
            const bool over = feet.x > upper.min.x - r && feet.x < upper.max.x + r && feet.z > upper.min.z - r &&
                              feet.z < upper.max.z + r;
            CHECK(!over || feet.y >= floorY - 1e-3f);
        }
        Vec3 feet = game::EvaluateRibbonPull(pull, pull.seconds);
        CHECK(game::FindRoom(feet, map.rooms) == &upper);
        float vy = 0.0f;
        for (int i = 0; i < 120; ++i)
        {
            game::StepVertical(feet.y, vy, false, dt, game::GroundHeight(feet, map.walls));
        }
        CHECK(test::Near(feet.y, floorY));
    }

    // The gate: on the upper floor north of the stick, its pillars solid, its opening free floor.
    const game::ExitGateSpot& gate = map.exitGates[0];
    CHECK(gate.exitMap == static_cast<std::uint8_t>(game::MapId::Test));
    CHECK(test::Near(gate.position.y, floorY) && gate.position.z > stick.position.z);
    CHECK(game::FindRoom(gate.position, map.rooms) == &upper);
    const Vec3 standing = game::ResolveWalls(gate.position, r, map.walls);
    CHECK(test::Near(standing.x, gate.position.x) && test::Near(standing.z, gate.position.z));
    CHECK(test::Near(game::GroundHeight(gate.position, map.walls), floorY));
    const Vec3 inStone{gate.position.x + 1.3f, floorY, gate.position.z};
    const Vec3 pushed = game::ResolveWalls(inStone, r, map.walls);
    CHECK(!(test::Near(pushed.x, inStone.x) && test::Near(pushed.z, inStone.z)));
    // Stepping into its opening triggers it; beside it, past it, or on the hall floor below it does not.
    CHECK(game::InExitGate(gate, gate.position));
    CHECK(game::InExitGate(gate, gate.position + Vec3{0.0f, 0.0f, -0.4f}));
    CHECK(!game::InExitGate(gate, gate.position + Vec3{0.0f, 0.0f, -1.0f}));
    CHECK(!game::InExitGate(gate, gate.position + Vec3{1.2f, 0.0f, 0.0f}));
    CHECK(!game::InExitGate(gate, {gate.position.x, 0.0f, gate.position.z}));

    // The walk through it: from the stick's side on through the veil, still over the upper floor at the end.
    const Vec3 start = gate.position + Vec3{0.0f, 0.0f, -0.4f};
    const float seconds = game::GateEntrySeconds(gate, start);
    game::StairClimbPose pose = game::EvaluateGateEntry(gate, start, 0.0f);
    CHECK(pose.motion == game::StairClimbMotion::Walk && test::Near(pose.feet.z, start.z) && test::Near(pose.yaw, 0.0f));
    pose = game::EvaluateGateEntry(gate, start, seconds + 1.0f);
    CHECK(pose.motion == game::StairClimbMotion::Idle && pose.feet.z > gate.position.z + 0.5f);
    CHECK(game::FindRoom(pose.feet, map.rooms) == &upper && test::Near(pose.feet.y, floorY));
    // From the far side she walks the other way.
    CHECK(test::Near(std::fabs(game::EvaluateGateEntry(gate, gate.position + Vec3{0.0f, 0.0f, 0.3f}, 0.0f).yaw),
                     math::kPi, 1e-4f));
}

// ----- Dart gallery ----------------------------------------------------------
void TestDartGalleryStartsMovesAndClears()
{
    CHECK(game::CanHitDarts(game::ClassType::MusketGunner));
    CHECK(!game::CanHitDarts(game::ClassType::FrostArcher) && !game::CanHitDarts(game::ClassType::LightningSwordsman));
    // Each ranged class deals its own damage on a body; an exposed weak point costs the same from either.
    CHECK(game::RangedDamage(game::ClassType::FrostArcher, false) == game::FrostArcherTuning::kDamage);
    CHECK(game::RangedDamage(game::ClassType::MusketGunner, false) == game::MusketTuning::kDamage);
    CHECK(game::MusketTuning::kDamage == 100);
    CHECK(game::RangedDamage(game::ClassType::MusketGunner, true) == game::FrostArcherTuning::kWeakPointDamage);
    CHECK(game::CanLightTorches(game::ClassType::FrostArcher));
    CHECK(!game::CanLightTorches(game::ClassType::MusketGunner) &&
          !game::CanLightTorches(game::ClassType::LightningSwordsman));

    game::DartGallery darts;
    darts.Load({});
    CHECK(darts.GetState() == game::DartGallery::State::Absent && !darts.TryStart({0.0f, 0.0f, 0.0f}));

    const game::MapDefinition& map = game::GetMap(game::MapId::DungeonTest2);
    const game::DartGallerySpot& spot = map.dartGalleries[0];
    const game::RoomArea* gallery = game::FindRoom(spot.centre, map.rooms);
    CHECK(gallery != nullptr && std::string_view(gallery->name) == "Gallery");
    darts.Load(map.dartGalleries);
    CHECK(darts.GetState() == game::DartGallery::State::Waiting);
    std::array<collision::Capsule, game::DartGallery::kCount> volumes{};
    std::array<std::uint8_t, game::DartGallery::kCount> indices{};
    CHECK(darts.CollectHitVolumes(volumes, indices) == 0); // no boards before the run
    CHECK(!darts.Hit(0));
    CHECK(!darts.TryStart({0.0f, 0.0f, 14.0f}));                  // the hall: not yet
    CHECK(darts.TryStart({0.0f, 0.0f, gallery->min.z + 0.3f}));  // just in through the door
    CHECK(!darts.TryStart(spot.centre) && darts.Running());

    // The boards fly inside the room (clear of its walls, under its 4 m ceiling) and move.
    constexpr float kR = game::DartTuning::kBoardRadius;
    for (float t = 0.0f; t < 60.0f; t += 0.37f)
    {
        for (std::size_t i = 0; i < game::DartGallery::kCount; ++i)
        {
            const Vec3 p = game::DartPositionAt(spot, i, t);
            CHECK(p.x - kR > gallery->min.x && p.x + kR < gallery->max.x && p.z - kR > gallery->min.z &&
                  p.z + kR < gallery->max.z && p.y - kR > 0.3f && p.y + kR < gallery->max.y);
        }
    }
    const Vec3 before = darts.Position(0);
    darts.Tick(0.5f);
    CHECK(test::Near(darts.Seconds(), 0.5f) && math::Length(darts.Position(0) - before) > 0.2f);

    // Broken one by one: each once, the last clears the gallery.
    CHECK(darts.CollectHitVolumes(volumes, indices) == 5);
    CHECK(darts.Hit(3) && !darts.Hit(3) && !darts.Hit(5));
    CHECK(darts.CollectHitVolumes(volumes, indices) == 4 && indices[3] == 4);
    for (std::size_t i = 0; i < game::DartGallery::kCount; ++i)
    {
        (void)darts.Hit(i);
    }
    CHECK(darts.Cleared() && darts.HitCount() == 5 && darts.CollectHitVolumes(volumes, indices) == 0);
    const float clock = darts.Seconds();
    darts.Tick(1.0f); // a cleared gallery's clock stops
    CHECK(darts.Seconds() == clock);

    // A shot straight at a board from the door breaks it (the shared static validation).
    darts.Load(map.dartGalleries);
    (void)darts.TryStart(spot.centre);
    darts.Tick(2.0f);
    const std::size_t count = darts.CollectHitVolumes(volumes, indices);
    const Vec3 feet{0.0f, 0.0f, gallery->min.z + 0.5f};
    const Vec3 muzzle = feet + Vec3{0.0f, game::CharacterBounds::kAttackHeight, 0.0f};
    const auto hit = combat::ValidateArrowStatic(feet, math::Normalize(darts.Position(4) - muzzle),
                                                 std::span<const collision::Capsule>(volumes.data(), count));
    CHECK(hit.has_value());

    // Adopt (client): a stray state on a map without a gallery changes nothing.
    game::DartGallery none;
    none.Load({});
    none.Adopt(game::DartGallery::State::Cleared, 0xFF, 3.0f);
    CHECK(none.GetState() == game::DartGallery::State::Absent);
}

// The exit stair's climb path: walk to the flight's foot, up it with the root riding the treads (one step per half
// cycle of M_StairClimb), across the landing into the arch, then stand there.
void TestStairClimbFollowsTheFlight()
{
    using T = game::StairClimbTuning;
    CHECK(test::Near(T::kClimbSpeed * T::kClimbCycleSeconds, 2.0f * T::kRun)); // two steps per clip cycle

    const game::MapDefinition& dungeon = game::GetMap(game::MapId::DungeonTest3); // on its upper floor
    const game::StairSpot& stair = dungeon.stairs[0];
    const Vec3 start{(stair.padMin.x + stair.padMax.x) * 0.5f, stair.position.y, stair.position.z + 0.8f}; // on the pad, off centre
    const game::StairClimbTimes times = game::StairClimbTimesFrom(stair, start);
    CHECK(times.approach > 0.0f && test::Near(times.climb, T::kClimbEndZ / T::kClimbSpeed));

    game::StairClimbPose pose = game::EvaluateStairClimb(stair, start, 0.0f);
    CHECK(test::Near(pose.feet.x, start.x) && test::Near(pose.feet.z, start.z) &&
          pose.motion == game::StairClimbMotion::Walk);

    // Climbing: over the first step's front edge at the start, the root on the treads' line all the way up.
    const Vec3 up{std::sin(stair.yaw), 0.0f, std::cos(stair.yaw)};
    for (float u : {0.0f, 0.25f, 0.5f, 0.75f, 0.99f})
    {
        pose = game::EvaluateStairClimb(stair, start, times.approach + u * times.climb);
        const float along = math::Dot(pose.feet - stair.position, up);
        CHECK(pose.motion == game::StairClimbMotion::Climb && test::Near(along, T::kClimbEndZ * u, 1e-3f));
        CHECK(test::Near(pose.feet.y - stair.position.y,
                         std::min(along * T::kRise / T::kRun + T::kRootLift, T::kLandingHeight), 1e-3f));
        CHECK(test::Near(pose.feet.z, stair.position.z, 1e-3f) && test::Near(pose.yaw, stair.yaw));
    }

    // Arrived: on the landing in the arch, still over the upper floor (the arch stands against the east wall).
    pose = game::EvaluateStairClimb(stair, start, times.Total() + 5.0f);
    CHECK(pose.motion == game::StairClimbMotion::Idle && test::Near(pose.feet.y - stair.position.y, T::kLandingHeight));
    CHECK(test::Near(math::Dot(pose.feet - stair.position, up), T::kArchZ, 1e-3f));
    const game::RoomArea* room = game::FindRoom(pose.feet, dungeon.rooms);
    CHECK(room != nullptr && std::string_view(room->name) == "Upper");
}

// ----- Ribbon (Mami) ---------------------------------------------------------
void TestRibbonTargetsTheStickInView()
{
    using Tuning = game::RibbonTuning;
    const std::array<game::StickSpot, 2> sticks{{{{0.0f, 0.0f, 10.0f}}, {{6.0f, 0.0f, 10.0f}}}};
    const Vec3 eye{0.0f, 1.5f, 0.0f};
    const Vec3 hand{0.3f, 1.3f, 0.2f};

    // Straight at the first stick: caught, wrapped on its axis at the ray's height.
    auto target = game::FindRibbonTarget(eye, {0.0f, 0.0f, 1.0f}, hand, sticks, {});
    CHECK(target.has_value() && target->stick == 0);
    CHECK(target.has_value() && test::Near(target->wrapPoint.x, 0.0f) && test::Near(target->wrapPoint.z, 10.0f));
    CHECK(target.has_value() && test::Near(target->wrapPoint.y, 1.5f));
    // A little beside it still catches it (aim tolerance); looking down at its foot wraps no lower than the minimum.
    target = game::FindRibbonTarget(eye, math::Normalize(Vec3{0.05f, -0.08f, 1.0f}), hand, sticks, {});
    CHECK(target.has_value() && target->stick == 0);
    CHECK(target.has_value() && target->wrapPoint.y >= Tuning::kWrapMinHeight - 1e-3f);
    // Between the two sticks, far from both: nothing.
    CHECK(!game::FindRibbonTarget(eye, math::Normalize(Vec3{0.3f, 0.0f, 1.0f}), hand, sticks, {}).has_value());
    // Out of range.
    const std::array<game::StickSpot, 1> far{{{{0.0f, 0.0f, Tuning::kMaxRange + 2.0f}}}};
    CHECK(!game::FindRibbonTarget(eye, {0.0f, 0.0f, 1.0f}, hand, far, {}).has_value());
    // Behind a wall.
    const std::array<game::WallBox, 1> wall{{{{-2.0f, 0.0f, 5.0f}, {2.0f, 4.0f, 5.5f}}}};
    CHECK(!game::FindRibbonTarget(eye, {0.0f, 0.0f, 1.0f}, hand, sticks, wall).has_value());
}

void TestRibbonPullEndsBesideTheStick()
{
    using Tuning = game::RibbonTuning;
    const game::StickSpot stick{{0.0f, 0.0f, 10.0f}};
    const Vec3 feet{0.0f, 0.0f, 0.0f};
    const Vec3 wrap{0.0f, 3.0f, 10.0f};
    const game::RibbonPull pull = game::MakeRibbonPull(feet, stick, wrap);
    // Starts where she stands, ends on her side of the stick, under the wrap point.
    const Vec3 start = game::EvaluateRibbonPull(pull, 0.0f);
    CHECK(test::Near(start.x, 0.0f) && test::Near(start.y, 0.0f) && test::Near(start.z, 0.0f));
    const Vec3 end = game::EvaluateRibbonPull(pull, pull.seconds + 1.0f);
    CHECK(test::Near(end.z, 10.0f - Tuning::kStopDistance) && test::Near(end.x, 0.0f));
    CHECK(test::Near(end.y, 3.0f - Tuning::kHangBelowWrap));
    // Flies above the straight line midway, never below the floor.
    const Vec3 mid = game::EvaluateRibbonPull(pull, pull.seconds * 0.5f);
    CHECK(mid.y > 0.5f * (start.y + end.y));
    CHECK(pull.seconds >= Tuning::kMinPullSeconds);
    // A wrap low on the stick never ends her under the floor.
    CHECK(game::MakeRibbonPull(feet, stick, {0.0f, 1.2f, 10.0f}).end.y == 0.0f);

    // Every map's sticks stand inside the arena, clear of its walls.
    for (const game::MapDefinition& map : game::kMaps)
    {
        for (const game::StickSpot& spot : map.sticks)
        {
            CHECK(std::fabs(spot.position.x) < game::MovementTuning::kArenaHalfExtent);
            CHECK(std::fabs(spot.position.z) < game::MovementTuning::kArenaHalfExtent);
            const Vec3 resolved = game::ResolveWalls(spot.position, Tuning::kStopDistance, map.walls);
            CHECK(test::Near(resolved.x, spot.position.x) && test::Near(resolved.z, spot.position.z));
        }
    }
}

void TestPortalArrivalWalksOutOfTheGate()
{
    using T = game::PortalTuning;
    const game::MapDefinition& map = game::GetMap(game::MapId::Test);
    const game::PortalSpot& gate = map.portals[0];
    const Vec3 forward{std::sin(gate.yaw), 0.0f, std::cos(gate.yaw)};

    // She starts inside the veil, walks straight out along the opening, and stops on the spawn (the origin).
    game::StairClimbPose pose = game::EvaluatePortalArrival(gate, 0.0f);
    CHECK(pose.motion == game::StairClimbMotion::Walk && test::Near(pose.yaw, gate.yaw));
    CHECK(test::Near(math::Dot(pose.feet - gate.position, forward), T::kArrivalStart));
    pose = game::EvaluatePortalArrival(gate, T::ArrivalSeconds() + 1.0f);
    CHECK(pose.motion == game::StairClimbMotion::Idle);
    CHECK(test::Near(pose.feet.x, 0.0f, 1e-4f) && test::Near(pose.feet.y, 0.0f) && test::Near(pose.feet.z, 0.0f, 1e-4f));

    // Every step of the way she is clear of the pillars: the walls never shove her sideways out of the opening.
    for (float u = 0.0f; u <= 1.0f; u += 0.1f)
    {
        pose = game::EvaluatePortalArrival(gate, u * T::ArrivalSeconds());
        const Vec3 resolved = game::ResolveWalls(pose.feet, game::CharacterBounds::kRadius, map.walls);
        CHECK(test::Near(resolved.x, pose.feet.x) && test::Near(resolved.z, pose.feet.z));
    }

    // The pillars stand either side of the opening, as deep as the gate, and block walking through the stone.
    for (const game::WallBox& pillar : map.walls)
    {
        CHECK(test::Near(pillar.max.z - pillar.min.z, 2.0f * T::kDepthHalf));
        CHECK(std::fabs(pillar.min.x - gate.position.x) >= T::kOpeningHalf - 1e-4f ||
              std::fabs(pillar.max.x - gate.position.x) >= T::kOpeningHalf - 1e-4f);
    }
    const Vec3 inStone{gate.position.x + 0.5f * (T::kOpeningHalf + T::kPillarOuter), 0.0f, gate.position.z};
    const Vec3 pushed = game::ResolveWalls(inStone, game::CharacterBounds::kRadius, map.walls);
    CHECK(!(test::Near(pushed.x, inStone.x) && test::Near(pushed.z, inStone.z)));

    // A gate turned a quarter: pillars line up along z, she walks out along +x.
    const game::PortalSpot side = game::PortalBehindSpawn({5.0f, 0.0f, 5.0f}, 1);
    CHECK(test::Near(side.position.x, 5.0f - T::kArrivalEnd) && test::Near(side.position.z, 5.0f));
    const auto sidePillars = game::PortalPillars(side, 1);
    CHECK(test::Near(sidePillars[0].max.x - sidePillars[0].min.x, 2.0f * T::kDepthHalf));
    pose = game::EvaluatePortalArrival(side, T::ArrivalSeconds());
    CHECK(test::Near(pose.feet.x, 5.0f, 1e-4f) && test::Near(pose.feet.z, 5.0f, 1e-4f));
}

// ----- Enemies -------------------------------------------------------------
void TestEnemyTables()
{
    for (const game::EnemyArchetype& type : game::kEnemyArchetypes)
    {
        CHECK(type.maxHp > 0 && type.moveSpeed > 0.0f && type.attackCooldownTicks > 0 && type.respawnTicks > 0);
        CHECK(type.attackRange < type.aggroRadius && type.aggroRadius < type.loseRadius); // FSM hysteresis
        // Arrows fly at kAttackHeight; every kind must be tall enough to be hit by one.
        CHECK(type.capsuleHeight > game::CharacterBounds::kAttackHeight);
    }
    for (const game::EnemySpawn& spawn : game::maps::kTestEnemySpawns)
    {
        CHECK(game::IsValidArchetype(static_cast<std::uint8_t>(spawn.archetype)));
        CHECK(std::fabs(spawn.position.x) <= game::MovementTuning::kArenaHalfExtent);
        CHECK(std::fabs(spawn.position.z) <= game::MovementTuning::kArenaHalfExtent);
    }
    CHECK(!game::IsValidArchetype(static_cast<std::uint8_t>(game::EnemyArchetypeId::Count)));

    // Capsule spans feet -> height.
    const auto capsule = game::MakeEnemyCapsule(game::EnemyArchetypeId::Ranged, {1.0f, 0.0f, 2.0f});
    const auto& ranged = game::GetArchetype(game::EnemyArchetypeId::Ranged);
    CHECK(test::Near(capsule.a.y - capsule.radius, 0.0f));
    CHECK(test::Near(capsule.b.y + capsule.radius, ranged.capsuleHeight));
}

void TestEnemyIdsNeverCollideWithPlayers()
{
    CHECK(game::IsEnemyId(game::MakeEnemyId(1)));
    CHECK(game::MakeEnemyId(1) != 1u);
    CHECK(!game::IsEnemyId(1u) && !game::IsEnemyId(0x7FFF'FFFFu)); // every player id
    CHECK(game::IsEnemyId(game::MakeEnemyId(0xFFFF'FFFFu)));        // serial overflow still stays an enemy id

    const auto spawn = net::MakePacket<net::S2C_EnemySpawn>();
    CHECK(spawn.header.id == static_cast<std::uint16_t>(net::PacketId::S2C_EnemySpawn));
    CHECK(net::IsValidPacketId(static_cast<std::uint16_t>(net::PacketId::S2C_EnemyDespawn)));
}

// Steps one enemy `ticks` times against `players`; returns the next tick number.
std::uint32_t StepFor(game::enemy::Enemy& e, std::span<const game::enemy::PlayerView> players, std::uint32_t tick,
                      int ticks)
{
    std::array<game::enemy::EnemyEvent, 4> storage{};
    for (int i = 0; i < ticks; ++i)
    {
        game::enemy::EnemyEventSink sink(storage);
        game::enemy::StepEnemy(e, {players, tick++, static_cast<float>(game::kTickSeconds)}, sink);
    }
    return tick;
}

float PlanarGap(const math::Vec3& a, const math::Vec3& b)
{
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
}

void TestRangedApproachesToShootingRange()
{
    auto ranged = game::enemy::MakeEnemy(game::MakeEnemyId(1), game::EnemyArchetypeId::Ranged, {0, 0, 0}, 0.0f);
    const auto& type = ranged.Type();
    const std::array players{game::enemy::PlayerView{1, {12.0f, 0.0f, 0.0f}}}; // inside aggro (14 m)

    StepFor(ranged, players, 1, 600);
    CHECK(ranged.state == game::EnemyStateId::Attack);
    const float gap = PlanarGap(ranged.position, players[0].position);
    CHECK(gap <= type.attackRange && gap >= 0.8f * type.attackRange); // closed in, but keeps its distance
}

void TestGruntClosesInAndHiddenPlayerStopsChase()
{
    auto grunt = game::enemy::MakeEnemy(game::MakeEnemyId(1), game::EnemyArchetypeId::Grunt, {0, 0, 0}, 0.0f);
    const std::array players{game::enemy::PlayerView{1, {0.0f, 0.0f, 9.0f}}};

    std::uint32_t tick = StepFor(grunt, players, 1, 30);
    CHECK(grunt.state == game::EnemyStateId::Chase && grunt.targetPlayerId == 1);
    tick = StepFor(grunt, players, tick, 300);
    CHECK(grunt.state == game::EnemyStateId::Attack);
    CHECK(PlanarGap(grunt.position, players[0].position) <= grunt.Type().attackRange); // right next to the player

    // Chase off = the AI no longer sees the player: target dropped, back to Idle, walks home.
    tick = StepFor(grunt, {}, tick, 1);
    CHECK(grunt.state == game::EnemyStateId::Idle && grunt.targetPlayerId == 0);
    StepFor(grunt, {}, tick, 600);
    CHECK(PlanarGap(grunt.position, grunt.home) <= 0.15f);
}

// ----- Hit validation (Common/Combat, shared by Server and offline Client) ---
using combat::TargetView;

TargetView MakeTarget(std::uint32_t id, const Vec3& feet)
{
    return {id, feet, game::MakeCharacterCapsule(feet)};
}

void TestArrowPicksEarliestTarget()
{
    const std::array targets{
        MakeTarget(1, {0, 0, 0}),  // shooter
        MakeTarget(2, {0, 0, 30}), // far
        MakeTarget(3, {0, 0, 12}), // near -> must win
        MakeTarget(4, {5, 0, 12}), // off the line
    };

    const auto hit = combat::ValidateArrow(1, {0, 0, 0}, {0, 0, 1}, targets);
    CHECK(hit.has_value());
    CHECK(hit && hit->targetId == 3);
    CHECK(hit && test::Near(hit->impactPosition.z, 12.0f - 0.5f));
}

void TestArrowRejectsBadAimAndRange()
{
    const std::array targets{MakeTarget(1, {0, 0, 0}), MakeTarget(2, {0, 0, 100})};
    CHECK(!combat::ValidateArrow(1, {0, 0, 0}, {0, 0, 0}, targets)); // zero aim vector
    CHECK(!combat::ValidateArrow(1, {0, 0, 0}, {0, 0, 1}, targets)); // beyond kMaxRange
}

void TestSlashHitsArcOnly()
{
    const std::array targets{
        MakeTarget(1, {0, 0, 0}),     // attacker
        MakeTarget(2, {0, 0, 1.5f}),  // straight ahead
        MakeTarget(3, {1.3f, 0, 1.0f}), // inside the swing arc (yaw +~52 deg)
        MakeTarget(4, {0, 0, -2.0f}), // behind
        MakeTarget(5, {0, 0, 6.0f}),  // too far
    };

    std::array<std::uint32_t, 8> hits{};
    const std::size_t count = combat::ValidateSlash(1, {0, 0, 0}, 0.0f, targets, hits);
    const std::span result(hits.data(), count);

    const auto has = [&](std::uint32_t id) { return std::ranges::find(result, id) != result.end(); };
    CHECK(count == 2);
    CHECK(has(2) && has(3));
    CHECK(!has(1) && !has(4) && !has(5));
}

void TestChainLightningJumpsNearestUpToFive()
{
    // Targets in a line 5 m apart (< kChainRadius 8 m), plus one isolated far away.
    std::array<TargetView, 9> targets{};
    targets[0] = MakeTarget(100, {0, 0, -3}); // attacker
    for (std::uint32_t i = 1; i <= 7; ++i)
    {
        targets[i] = MakeTarget(i, {0, 0, static_cast<float>((i - 1) * 5)});
    }
    targets[8] = MakeTarget(50, {100, 0, 0});

    std::array<std::uint32_t, game::LightningSwordsmanTuning::kMaxChainTargets> chain{};
    const std::size_t count = combat::ResolveChainLightning(100, 1, targets, chain);

    CHECK(count == 5);
    CHECK(chain[0] == 2 && chain[1] == 3 && chain[2] == 4 && chain[3] == 5 && chain[4] == 6);
}

void TestChainStopsWhenIsolated()
{
    const std::array targets{MakeTarget(100, {0, 0, -3}), MakeTarget(1, {0, 0, 0}), MakeTarget(2, {50, 0, 0})};
    std::array<std::uint32_t, 5> chain{};
    CHECK(combat::ResolveChainLightning(100, 1, targets, chain) == 0);
}

// ---------------------------------------------------------------------------
// Enemy pool: Type Object archetypes + FSM + fixed pool (shared by the room and the offline client)
// ---------------------------------------------------------------------------
namespace en = game::enemy;

constexpr float kDt = static_cast<float>(game::kTickSeconds);

// Runs one pool tick and appends its events.
std::size_t TickPool(en::EnemyPool& pool, std::span<const en::PlayerView> players, std::uint32_t tick,
                     std::vector<en::EnemyEvent>& log)
{
    std::array<en::EnemyEvent, en::kMaxEventsPerTick> events{};
    const std::size_t count = pool.Tick({players, tick, kDt}, events);
    log.insert(log.end(), events.begin(), events.begin() + static_cast<std::ptrdiff_t>(count));
    return count;
}

void TestEnemyChasesThenHoldsWithoutDamage()
{
    en::EnemyPool pool;
    en::Enemy* grunt = pool.Spawn(game::EnemyArchetypeId::Grunt, {0.0f, 0.0f, 0.0f}, 0.0f);
    CHECK(grunt != nullptr);
    if (grunt == nullptr)
    {
        return;
    }
    const game::EnemyArchetype& type = grunt->Type();
    CHECK(game::IsEnemyId(grunt->entityId));
    CHECK(grunt->hp == type.maxHp && grunt->state == game::EnemyStateId::Idle);

    std::vector<en::EnemyEvent> log;
    std::uint32_t tick = 1;

    // Nobody near: stays Idle at home.
    TickPool(pool, {}, tick++, log);
    CHECK(grunt->state == game::EnemyStateId::Idle);

    // A player inside aggroRadius: Idle -> Chase, then walks up to attackRange -> Attack.
    const std::array players{en::PlayerView{7, {5.0f, 0.0f, 0.0f}}};
    TickPool(pool, players, tick++, log);
    CHECK(grunt->state == game::EnemyStateId::Chase && grunt->targetPlayerId == 7);
    while (grunt->state == game::EnemyStateId::Chase && tick < 600)
    {
        TickPool(pool, players, tick++, log);
    }
    CHECK(grunt->state == game::EnemyStateId::Attack);
    CHECK(grunt->position.x <= 5.0f - 0.8f * type.attackRange && grunt->position.x > 0.0f);
    CHECK(test::Near(grunt->yaw, math::kPi / 2.0f, 1e-3f)); // facing +X, toward the player

    // The grunt has no attack (EnemyAttackPattern::None): it stays on the player but deals nothing.
    CHECK(type.attackPattern == game::EnemyAttackPattern::None);
    log.clear();
    for (std::uint32_t i = 0; i <= 2 * type.attackCooldownTicks; ++i)
    {
        TickPool(pool, players, tick++, log);
    }
    CHECK(log.empty());
    CHECK(grunt->state == game::EnemyStateId::Attack && grunt->attackPhase == game::EnemyAttackPhase::None);
}

// ----- Ranged bolt (EnemyBolt.h) ---------------------------------------------
// Logs which ticks fired a bolt and every bolt hit, for a Ranged at the origin and one player whose feet
// `move(tick, feet)` returns each tick.
struct BoltRun
{
    std::vector<std::uint32_t> fireTicks;
    std::vector<en::EnemyEvent> fires;
    std::vector<en::EnemyEvent> hits;
};

template <typename MoveFn>
BoltRun RunRanged(en::EnemyPool& pool, std::uint32_t ticks, MoveFn move)
{
    BoltRun run;
    Vec3 feet{0.0f, 0.0f, 7.0f}; // inside the 8 m attack range: it shoots without chasing
    for (std::uint32_t tick = 1; tick <= ticks; ++tick)
    {
        feet = move(tick, feet);
        const std::array players{en::PlayerView{7, feet}};
        std::vector<en::EnemyEvent> log;
        TickPool(pool, players, tick, log);
        for (const en::EnemyEvent& event : log)
        {
            if (event.kind == en::EnemyEvent::Kind::BoltFired)
            {
                run.fireTicks.push_back(tick);
                run.fires.push_back(event);
            }
            else if (event.kind == en::EnemyEvent::Kind::BoltHit)
            {
                run.hits.push_back(event);
            }
        }
    }
    return run;
}

// A player standing in range is shot every attackCooldownTicks (3 s); every ball flies to them and lands on the
// capsule. With attackDamage 0 the hit is reported but carries no damage.
void TestRangedBoltFiresEvery3sAndLands()
{
    const game::EnemyArchetype& type = game::GetArchetype(game::EnemyArchetypeId::Ranged);
    CHECK(type.attackPattern == game::EnemyAttackPattern::Bolt);
    CHECK(type.attackCooldownTicks == 3 * game::kTickRateHz);
    CHECK(type.attackDamage == 0); // for now a bolt costs no hp

    en::EnemyPool pool;
    const en::Enemy* ranged = pool.Spawn(game::EnemyArchetypeId::Ranged, {0.0f, 0.0f, 0.0f}, 0.0f);
    CHECK(ranged != nullptr);
    if (ranged == nullptr)
    {
        return;
    }
    // Idle -> Chase (tick 1) -> Attack (tick 2) -> first shot (tick 3), then one every 180 ticks.
    const BoltRun run = RunRanged(pool, 600, [](std::uint32_t, Vec3 feet) { return feet; });
    CHECK((run.fireTicks == std::vector<std::uint32_t>{3, 183, 363, 543}));
    CHECK(run.hits.size() == run.fires.size()); // all landed (~0.5 s of flight each)
    for (std::size_t i = 0; i < run.fires.size(); ++i)
    {
        const en::EnemyEvent& fire = run.fires[i];
        CHECK(fire.enemyId == ranged->entityId && fire.targetId == 7 && fire.sequence == i + 1);
        CHECK(test::Near(fire.position.y, game::EnemyBoltTuning::kMuzzleHeight) && fire.direction.z > 0.99f);
    }
    for (std::size_t i = 0; i < run.hits.size(); ++i)
    {
        const en::EnemyEvent& hit = run.hits[i];
        CHECK(hit.enemyId == ranged->entityId && hit.targetId == 7 && hit.sequence == i + 1 && hit.damage == 0);
        // Stopped where the ball touches the capsule front (z = 7 - body radius - ball radius), at chest height.
        const float front = 7.0f - game::CharacterBounds::kRadius - game::EnemyBoltTuning::kRadius;
        CHECK(test::Near(hit.position.z, front, 0.05f));
        CHECK(i < run.fires.size() && test::Near(hit.distance, front - run.fires[i].position.z, 0.05f));
    }
    CHECK(ranged->boltSequence == run.fires.size());
}

// Not homing: a player who steps 1.5 m aside right after the shot is missed, and the ball flies on to its range
// and is gone. Clear() drops bolts in flight with the enemies.
void TestRangedBoltIsDodgedBySidestep()
{
    en::EnemyPool pool;
    CHECK(pool.Spawn(game::EnemyArchetypeId::Ranged, {0.0f, 0.0f, 0.0f}, 0.0f) != nullptr);
    const auto inFlight = [&] {
        return std::ranges::count_if(pool.Bolts(), [](const game::Projectile& b) { return b.active; });
    };
    // Shot on tick 3 at (0, 0, 7); from tick 4 the player stands at x = 1.5. The next shot is due on tick 183.
    const auto sidestep = [](std::uint32_t tick, Vec3 feet) { return tick >= 4 ? Vec3{1.5f, 0.0f, 7.0f} : feet; };
    const BoltRun early = RunRanged(pool, 60, sidestep);
    CHECK(early.fires.size() == 1 && early.hits.empty() && inFlight() == 1); // past the player, still flying

    en::EnemyPool later;
    CHECK(later.Spawn(game::EnemyArchetypeId::Ranged, {0.0f, 0.0f, 0.0f}, 0.0f) != nullptr);
    const BoltRun run = RunRanged(later, 120, sidestep);
    CHECK(run.fires.size() == 1 && run.hits.empty());
    CHECK(std::ranges::none_of(later.Bolts(), &game::Projectile::active)); // 20 m at 12 m/s: gone after ~100 ticks

    pool.Clear(); // a map unload takes the ball still in flight with it
    CHECK(inFlight() == 0);
}

// ----- Boss laser (BossLaser.h) ----------------------------------------------
void TestLaserHitVolume()
{
    using Tuning = game::BossLaserTuning;
    const Vec3 emitter = game::LaserEmitter({0.0f, 0.0f, 0.0f}, 0.0f); // boss at the origin facing +Z
    CHECK(test::Near(emitter.z, Tuning::kEmitterForward) && test::Near(emitter.y, Tuning::kEmitterHeight));

    const Vec3 aim{0.0f, 0.0f, 10.0f};
    CHECK(game::LaserHitsPlayer(emitter, aim, aim));                                    // standing on the mark
    CHECK(game::LaserHitsPlayer(emitter, aim, {1.0f, 0.0f, 10.0f}));                    // inside the ground radius
    CHECK(!game::LaserHitsPlayer(emitter, aim, {1.3f, 0.0f, 10.0f}));                   // just outside it
    CHECK(!game::LaserHitsPlayer(emitter, aim, {0.0f, 0.0f, 12.0f}));                   // behind the mark
    CHECK(game::LaserHitsPlayer(emitter, aim, {0.0f, 0.0f, 9.0f}));                     // under the slanted beam
    CHECK(net::IsValidPacketId(static_cast<std::uint16_t>(net::PacketId::S2C_PlayerHit)));
}

// Runs the boss against one player whose feet `move(tick, phase)` returns each tick; returns the attack events.
template <typename MoveFn>
std::vector<en::EnemyEvent> RunLaserShot(MoveFn move, std::vector<game::EnemyAttackPhase>* phases = nullptr)
{
    en::EnemyPool pool;
    en::Enemy* boss = pool.Spawn(game::EnemyArchetypeId::Walpurgis, {0.0f, 0.0f, 0.0f}, 0.0f);
    std::vector<en::EnemyEvent> log;
    if (boss == nullptr)
    {
        return log;
    }
    Vec3 feet{0.0f, 0.0f, 10.0f}; // inside the 14 m laser range: no chase needed
    bool started = false;
    for (std::uint32_t tick = 1; tick < 1000; ++tick)
    {
        feet = move(feet, boss->attackPhase);
        const std::array players{en::PlayerView{7, feet}};
        TickPool(pool, players, tick, log);
        if (phases != nullptr && (phases->empty() || phases->back() != boss->attackPhase))
        {
            phases->push_back(boss->attackPhase);
        }
        started = started || boss->attackPhase != game::EnemyAttackPhase::None;
        if (started && boss->attackPhase == game::EnemyAttackPhase::None)
        {
            break; // one shot done
        }
    }
    return log;
}

void TestBossLaserChargesLocksAndFiresOnce()
{
    std::vector<game::EnemyAttackPhase> phases;
    const auto log = RunLaserShot([](Vec3 feet, game::EnemyAttackPhase) { return feet; }, &phases); // stands still
    using P = game::EnemyAttackPhase;
    CHECK((phases == std::vector{P::None, P::Charge, P::Lock, P::Fire, P::Exposed, P::None}));
    CHECK(log.size() == 1); // the beam lasts many ticks, but hits a player once per shot
    for (const en::EnemyEvent& event : log)
    {
        CHECK(event.kind == en::EnemyEvent::Kind::Attack && event.targetId == 7);
        CHECK(event.damage == 30 && event.damage == game::GetArchetype(game::EnemyArchetypeId::Walpurgis).attackDamage);
    }
}

// After every beam the spent orb is a weak point for kExposedTicks, and only then: an arrow aimed at it reports
// weakPoint (kWeakPointDamage, 350), one aimed at her body does not (kDamage, 70). After a body arrow, three weak point
// hits kill her (1000 hp).
void TestBossWeakPointExposedAfterBeam()
{
    using Tuning = game::BossLaserTuning;
    using P = game::EnemyAttackPhase;
    const std::uint16_t bossMaxHp = game::GetArchetype(game::EnemyArchetypeId::Walpurgis).maxHp;
    CHECK(bossMaxHp == 1000);
    CHECK(game::FrostArcherTuning::kDamage == 70 && game::FrostArcherTuning::kWeakPointDamage == 350);

    en::EnemyPool pool;
    en::Enemy* boss = pool.Spawn(game::EnemyArchetypeId::Walpurgis, {0.0f, 0.0f, 0.0f}, 0.0f);
    CHECK(boss != nullptr);
    if (boss == nullptr)
    {
        return;
    }
    const Vec3 feet{0.0f, 0.0f, 10.0f}; // in laser range, standing still (the beam hits; it does not matter here)
    const Vec3 muzzle = feet + Vec3{0.0f, game::CharacterBounds::kAttackHeight, 0.0f};
    const std::array players{en::PlayerView{7, feet}};
    std::array<TargetView, en::kMaxEnemies> targets{};
    const auto shootAt = [&](const Vec3& point) {
        const std::size_t count = pool.CollectTargets(targets);
        return combat::ValidateArrow(7, feet, point - muzzle, std::span(targets.data(), count));
    };
    const auto orb = [&] { return game::LaserEmitter(boss->position, boss->yaw); };
    const Vec3 bodyCentre{0.0f, 5.0f, 0.0f};

    // Idle orb: not a weak point.
    const auto idle = shootAt(orb());
    CHECK(!idle || !idle->weakPoint);

    std::vector<en::EnemyEvent> log;
    std::uint32_t tick = 1;
    while (tick < 1000 && boss->attackPhase != P::Exposed)
    {
        TickPool(pool, players, tick++, log);
    }
    CHECK(boss->attackPhase == P::Exposed);
    const float exposedYaw = boss->yaw;

    const auto weak = shootAt(orb());
    CHECK(weak && weak->weakPoint && weak->targetId == boss->entityId);
    const auto body = shootAt(bodyCentre);
    CHECK(body && !body->weakPoint && body->targetId == boss->entityId);

    // The window lasts exactly kExposedTicks, the boss holding still, then the orb is no target again.
    std::uint32_t exposed = 1; // the tick that entered Exposed already counted
    while (tick < 2000 && boss->attackPhase == P::Exposed)
    {
        TickPool(pool, players, tick++, log);
        exposed += boss->attackPhase == P::Exposed ? 1 : 0;
        CHECK(test::Near(boss->yaw, exposedYaw));
    }
    CHECK(exposed == Tuning::kExposedTicks);
    CHECK(boss->attackPhase == P::None);
    const auto closed = shootAt(orb());
    CHECK(!closed || !closed->weakPoint);

    // 1000 hp: a body arrow takes 70 (930 left), then 350 per weak point hit: 580, 230, dead.
    const std::uint32_t id = boss->entityId;
    CHECK(pool.ApplyDamage(id, game::FrostArcherTuning::kDamage, tick) == en::DamageResult::Damaged);
    CHECK(boss->hp == bossMaxHp - game::FrostArcherTuning::kDamage);
    CHECK(pool.ApplyDamage(id, game::FrostArcherTuning::kWeakPointDamage, tick) == en::DamageResult::Damaged);
    CHECK(boss->hp == 580);
    CHECK(pool.ApplyDamage(id, game::FrostArcherTuning::kWeakPointDamage, tick) == en::DamageResult::Damaged);
    CHECK(boss->hp == 230);
    CHECK(pool.ApplyDamage(id, game::FrostArcherTuning::kWeakPointDamage, tick) == en::DamageResult::Killed);
    CHECK(!boss->IsAlive() && boss->attackPhase == P::None);
}

void TestBossLaserDodgedByRunningNotWalking()
{
    // Sidestep along +X once the aim locks: running clears the marker in the lock window, walking does not.
    const auto sidestep = [](float speed) {
        return [speed](Vec3 feet, game::EnemyAttackPhase phase) {
            if (phase == game::EnemyAttackPhase::Lock || phase == game::EnemyAttackPhase::Fire)
            {
                feet.x += speed * kDt;
            }
            return feet;
        };
    };
    CHECK(RunLaserShot(sidestep(game::MovementTuning::kMoveSpeed)).empty());
    CHECK(RunLaserShot(sidestep(game::MovementTuning::kWalkSpeed)).size() == 1);

    // During the charge the aim chases the player, so running early is caught up with only at kTrackSpeed:
    // a player who keeps running the whole time is never under the locked mark.
    const auto run = [](Vec3 feet, game::EnemyAttackPhase phase) {
        if (phase != game::EnemyAttackPhase::None)
        {
            feet.x += game::MovementTuning::kMoveSpeed * kDt;
        }
        return feet;
    };
    CHECK(RunLaserShot(run).empty());
}

// The live beam (Fire, kFireTicks long) drags its aim after the target at kFireTrackSpeed: a player who dodges the
// locked mark and then stands still is caught again, and the aim never moves faster than that speed.
void TestBossLaserBeamTracksTarget()
{
    using Tuning = game::BossLaserTuning;
    using P = game::EnemyAttackPhase;
    static_assert(Tuning::kFireTrackSpeed > game::MovementTuning::kWalkSpeed, "walking must not escape the beam");
    static_assert(Tuning::kFireTrackSpeed < game::MovementTuning::kMoveSpeed, "running must escape the beam");
    static_assert(Tuning::kFireTicks == game::kTickRateHz * 3, "the beam burns for 3 s");

    en::EnemyPool pool;
    en::Enemy* boss = pool.Spawn(game::EnemyArchetypeId::Walpurgis, {0.0f, 0.0f, 0.0f}, 0.0f);
    CHECK(boss != nullptr);
    if (boss == nullptr)
    {
        return;
    }
    Vec3 feet{0.0f, 0.0f, 10.0f};
    std::vector<en::EnemyEvent> log;
    std::uint32_t fireTicks = 0;
    std::uint32_t hitTick = 0;
    bool started = false;
    for (std::uint32_t tick = 1; tick < 2000; ++tick)
    {
        if (boss->attackPhase == P::Lock)
        {
            feet.x += game::MovementTuning::kMoveSpeed * kDt; // run out of the locked mark, then stop
        }
        const Vec3 aimBefore = boss->aimPoint;
        const bool firing = boss->attackPhase == P::Fire;
        const std::array players{en::PlayerView{7, feet}};
        const std::size_t before = log.size();
        TickPool(pool, players, tick, log);
        if (firing && boss->attackPhase == P::Fire)
        {
            const float dx = boss->aimPoint.x - aimBefore.x;
            const float dz = boss->aimPoint.z - aimBefore.z;
            CHECK(std::sqrt(dx * dx + dz * dz) <= Tuning::kFireTrackSpeed * kDt + 1e-4f);
        }
        fireTicks += boss->attackPhase == P::Fire ? 1 : 0;
        if (log.size() > before && hitTick == 0)
        {
            hitTick = fireTicks;
        }
        started = started || boss->attackPhase != P::None;
        if (started && boss->attackPhase == P::None)
        {
            break;
        }
    }
    CHECK(fireTicks == Tuning::kFireTicks);
    CHECK(log.size() == 1);                       // caught once the beam crawled over (once per shot)
    CHECK(hitTick > 1 && hitTick < Tuning::kFireTicks); // not on the first beam tick: the dodge worked at first
}

void TestEnemyLosesTargetAndWalksHome()
{
    en::EnemyPool pool;
    en::Enemy* grunt = pool.Spawn(game::EnemyArchetypeId::Grunt, {0.0f, 0.0f, 0.0f}, 0.0f);
    CHECK(grunt != nullptr);
    if (grunt == nullptr)
    {
        return;
    }
    std::vector<en::EnemyEvent> log;
    std::uint32_t tick = 1;

    const std::array nearby{en::PlayerView{3, {0.0f, 0.0f, 8.0f}}};
    for (int i = 0; i < 60; ++i) // one second of chasing
    {
        TickPool(pool, nearby, tick++, log);
    }
    CHECK(grunt->state == game::EnemyStateId::Chase);
    CHECK(grunt->position.z > 1.0f);

    const std::array distant{en::PlayerView{3, {0.0f, 0.0f, 40.0f}}}; // beyond loseRadius
    TickPool(pool, distant, tick++, log);
    CHECK(grunt->state == game::EnemyStateId::Idle && grunt->targetPlayerId == 0);

    for (int i = 0; i < 300; ++i)
    {
        TickPool(pool, {}, tick++, log);
    }
    CHECK(test::Near(grunt->position.x, 0.0f, 0.15f) && test::Near(grunt->position.z, 0.0f, 0.15f));
}

void TestEnemyDiesAndRespawns()
{
    en::EnemyPool pool;
    en::Enemy* grunt = pool.Spawn(game::EnemyArchetypeId::Grunt, {2.0f, 0.0f, 3.0f}, 0.0f);
    CHECK(grunt != nullptr);
    if (grunt == nullptr)
    {
        return;
    }
    const game::EnemyArchetype& type = grunt->Type();
    const std::uint32_t id = grunt->entityId;
    std::array<combat::TargetView, en::kMaxEnemies> targets{};

    // Damage derived from the archetype's hp (balance edits in EnemyArchetype.h must not break this): half of it
    // wounds, then more than the rest kills.
    const auto half = static_cast<std::uint16_t>(type.maxHp / 2);
    CHECK(half > 0);
    CHECK(pool.ApplyDamage(id, half, 10) == en::DamageResult::Damaged);
    CHECK(grunt->hp == type.maxHp - half);
    CHECK(pool.ApplyDamage(id, type.maxHp, 10) == en::DamageResult::Killed); // overkill clamps to 0
    CHECK(grunt->state == game::EnemyStateId::Dead && grunt->hp == 0);
    CHECK(pool.ApplyDamage(id, 1, 11) == en::DamageResult::Ignored); // no double kill
    CHECK(pool.ApplyDamage(game::MakeEnemyId(999), 1, 11) == en::DamageResult::Ignored);
    CHECK(pool.CollectTargets(targets) == 0 && pool.AliveCount() == 0);

    std::vector<en::EnemyEvent> log;
    TickPool(pool, {}, 10 + type.respawnTicks - 1, log);
    CHECK(grunt->state == game::EnemyStateId::Dead && log.empty());
    TickPool(pool, {}, 10 + type.respawnTicks, log);
    CHECK(grunt->state == game::EnemyStateId::Idle && grunt->hp == type.maxHp);
    CHECK(log.size() == 1 && log[0].kind == en::EnemyEvent::Kind::Respawned && log[0].enemyId == id);
    CHECK(test::Near(grunt->position.x, 2.0f) && test::Near(grunt->position.z, 3.0f));
    CHECK(pool.CollectTargets(targets) == 1 && targets[0].entityId == id); // same id after respawn
}

void TestEnemyPoolIsFixedCapacity()
{
    en::EnemyPool pool;
    for (std::uint32_t i = 0; i < en::kMaxEnemies; ++i)
    {
        CHECK(pool.Spawn(game::EnemyArchetypeId::Grunt, {0.0f, 0.0f, 0.0f}, 0.0f) != nullptr);
    }
    CHECK(pool.Spawn(game::EnemyArchetypeId::Grunt, {0.0f, 0.0f, 0.0f}, 0.0f) == nullptr); // full, no growth
    CHECK(pool.Spawn(game::EnemyArchetypeId::Count, {0.0f, 0.0f, 0.0f}, 0.0f) == nullptr);
    CHECK(pool.AliveCount() == en::kMaxEnemies);
}

// ----- Projectiles (Frost Archer arrows) -----------------------------------
constexpr float kTick = static_cast<float>(game::kTickSeconds);

// Ticks until the arrow is gone; returns the number of ticks it was active.
int FlyOut(game::ProjectilePool& pool, int limit = 1000)
{
    int ticks = 0;
    while (pool.ActiveCount() > 0 && ticks < limit)
    {
        pool.Tick(kTick);
        ++ticks;
    }
    return ticks;
}

void TestArrowFliesStraightToItsRange()
{
    using T = game::FrostArcherTuning;
    game::ProjectilePool pool;
    const game::Projectile* arrow = pool.Fire(1, 7, {0.0f, 1.3f, 0.0f}, {0.0f, 0.0f, 2.0f}, T::kArrowSpeed, T::kMaxRange);
    CHECK(arrow != nullptr);
    if (arrow == nullptr)
    {
        return;
    }
    CHECK(arrow->end == game::ProjectileEnd::Range && test::Near(arrow->endDistance, T::kMaxRange));
    CHECK(test::Near(math::Length(arrow->direction), 1.0f)); // normalized on fire

    pool.Tick(kTick);
    CHECK(test::Near(arrow->position.z, T::kArrowSpeed * kTick) && arrow->position.y == 1.3f); // no gravity
    CHECK(test::Near(arrow->previousPosition.z, 0.0f));

    // 80 m at 60 m/s = 80 ticks of flight, plus the tick that removes it.
    const int ticks = 1 + FlyOut(pool);
    CHECK(ticks == static_cast<int>(T::kMaxRange / T::kArrowSpeed / kTick) + 1);
}

void TestArrowStopsAtTheGround()
{
    game::ProjectilePool pool;
    const game::Projectile* arrow = pool.Fire(1, 1, {0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 1.0f}, 60.0f, 80.0f);
    CHECK(arrow != nullptr && arrow->end == game::ProjectileEnd::Ground);
    CHECK(arrow != nullptr && test::Near(arrow->endDistance, std::sqrt(2.0f)));
    pool.Tick(kTick); // 1 m per tick: lands on the second tick (path sqrt(2) m)
    pool.Tick(kTick);
    CHECK(arrow->stopped && test::Near(arrow->position.y, 0.0f) && test::Near(arrow->position.z, 1.0f));
    pool.Tick(kTick);
    CHECK(pool.ActiveCount() == 0);
    CHECK(game::DistanceToGround({0, 1, 0}, {0, 1, 0}, 50.0f) == 50.0f); // never descends
}

void TestArrowImpactShortensAndLingers()
{
    game::ProjectilePool pool;
    const game::Projectile* arrow = pool.Fire(3, 9, {0.0f, 1.3f, 0.0f}, {0.0f, 0.0f, 1.0f}, 60.0f, 80.0f);
    CHECK(arrow != nullptr);
    if (arrow == nullptr)
    {
        return;
    }
    CHECK(!pool.SetImpact(3, 9, 90.0f));  // beyond the path: ignored
    CHECK(!pool.SetImpact(3, 10, 5.0f));  // another shot's hit
    CHECK(pool.SetImpact(3, 9, 5.0f));
    CHECK(arrow->end == game::ProjectileEnd::Hit && arrow->endDistance == 5.0f);

    for (int i = 0; i < 6; ++i)
    {
        pool.Tick(kTick);
    }
    CHECK(arrow->stopped && test::Near(arrow->position.z, 5.0f)); // stuck exactly at the impact
    const int linger = FlyOut(pool);
    CHECK(linger == static_cast<int>(std::ceil(game::ProjectilePool::kHitLingerSeconds / kTick)));
}

void TestArrowPoolIsFixed()
{
    game::ProjectilePool pool;
    for (std::uint32_t i = 0; i < game::ProjectilePool::kCapacity; ++i)
    {
        CHECK(pool.Fire(1, i + 1, {0, 1, 0}, {0, 0, 1}, 60.0f, 80.0f) != nullptr);
    }
    CHECK(pool.Fire(1, 999, {0, 1, 0}, {0, 0, 1}, 60.0f, 80.0f) == nullptr); // full: the shot is dropped
    CHECK(pool.ActiveCount() == game::ProjectilePool::kCapacity);
    game::ProjectilePool empty;
    CHECK(empty.Fire(1, 1, {0, 1, 0}, {0, 0, 0}, 60.0f, 80.0f) == nullptr); // no direction
}

// The hit spark plays when the arrow arrives: an impact is reported exactly once, on the tick the flight reaches
// it, never for range or ground ends, and never while lingering.
void TestArrowImpactIsReportedOnArrival()
{
    game::ProjectilePool pool;
    CHECK(pool.Fire(3, 9, {0.0f, 1.3f, 0.0f}, {0.0f, 0.0f, 1.0f}, 60.0f, 80.0f) != nullptr);  // hits at 2.5 m
    CHECK(pool.Fire(3, 10, {0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 1.0f}, 60.0f, 80.0f) != nullptr); // ground end
    CHECK(pool.SetImpact(3, 9, 2.5f));

    std::array<game::ProjectileImpact, 4> impacts{};
    int reports = 0;
    int reportTick = -1;
    for (int tick = 0; tick < 30; ++tick)
    {
        const std::size_t n = pool.Tick(kTick, impacts);
        for (std::size_t i = 0; i < n; ++i)
        {
            ++reports;
            reportTick = tick;
            CHECK(impacts[i].ownerId == 3 && impacts[i].sequence == 9);
            CHECK(test::Near(impacts[i].position.z, 2.5f) && test::Near(impacts[i].position.y, 1.3f));
            CHECK(test::Near(impacts[i].direction.z, 1.0f));
        }
    }
    CHECK(reports == 1);
    CHECK(reportTick == 2); // 1 m per tick: 1, 2, then 2.5 m on the third tick

    game::ProjectilePool full;
    CHECK(full.Fire(1, 1, {0, 1, 0}, {0, 0, 1}, 60.0f, 80.0f) != nullptr);
    CHECK(full.SetImpact(1, 1, 0.5f));
    CHECK(full.Tick(kTick, {}) == 0); // no room to report: dropped, the flight still ends
    CHECK(full.Slots()[0].stopped);
}

// ----- Kill ledger -----------------------------------------------------------
void TestKillLedgerOnlyConfirmsCreditedKills()
{
    game::KillLedger ledger;
    const std::uint32_t a = game::MakeEnemyId(1);
    const std::uint32_t b = game::MakeEnemyId(2);

    CHECK(!ledger.Confirm(a)); // a report before the room credited anything is rejected
    ledger.Credit(a);
    ledger.Credit(b);
    CHECK(ledger.Kills() == 2 && ledger.Confirmed() == 0);

    CHECK(ledger.Confirm(b));
    CHECK(!ledger.Confirm(b)); // the same kill reported twice counts once
    CHECK(!ledger.Confirm(0) && !ledger.Confirm(game::MakeEnemyId(99)));
    CHECK(ledger.Confirm(a));
    CHECK(ledger.Kills() == 2 && ledger.Confirmed() == 2); // reports never change the authoritative count

    // Fixed size: past kPendingReports unreported kills, the oldest can no longer be confirmed (still counted).
    game::KillLedger busy;
    for (std::uint32_t i = 1; i <= game::KillLedger::kPendingReports + 1; ++i)
    {
        busy.Credit(game::MakeEnemyId(i));
    }
    CHECK(busy.Kills() == game::KillLedger::kPendingReports + 1);
    CHECK(!busy.Confirm(game::MakeEnemyId(1)) && busy.Confirm(game::MakeEnemyId(2)));
}

// ----- Movement ------------------------------------------------------------
void TestJumpArc()
{
    using game::MovementTuning;
    const auto dt = static_cast<float>(game::kTickSeconds);

    // Grounded without a request: stays put.
    float y = 0.0f;
    float vy = 0.0f;
    CHECK(!game::StepVertical(y, vy, false, dt));
    CHECK(y == 0.0f && vy == 0.0f);

    // A jump launches straight up, peaks at v^2/2g and lands after 2v/g, at the 60 Hz tick rate.
    CHECK(game::StepVertical(y, vy, true, dt));
    CHECK(y > 0.0f && vy > 0.0f);
    const float expectedApex = MovementTuning::kJumpSpeed * MovementTuning::kJumpSpeed / (2.0f * MovementTuning::kGravity);
    const float expectedAirTicks = 2.0f * MovementTuning::kJumpSpeed / MovementTuning::kGravity / dt;

    float apex = y;
    int ticks = 1;
    bool doubleJumped = false;
    while (!game::IsGrounded(y, vy) && ticks < 1000)
    {
        doubleJumped |= game::StepVertical(y, vy, true, dt); // held/re-pressed in the air: ignored
        apex = std::max(apex, y);
        ++ticks;
    }
    CHECK(!doubleJumped);
    CHECK(test::Near(apex, expectedApex, 0.01f));
    CHECK(ticks >= static_cast<int>(expectedAirTicks) && ticks <= static_cast<int>(expectedAirTicks) + 1);
    CHECK(y == 0.0f && vy == 0.0f); // landed exactly on the ground plane

    // Grounded again, so the next press jumps.
    CHECK(game::StepVertical(y, vy, true, dt));

    // On a raised floor: a box she stands above is ground (snapping within kGroundSnap), one above her is not.
    const std::array<game::WallBox, 1> block{{{{0.0f, 0.0f, 0.0f}, {2.0f, 3.0f, 2.0f}}}};
    CHECK(test::Near(game::GroundHeight({1.0f, 3.0f, 1.0f}, block), 3.0f));
    CHECK(test::Near(game::GroundHeight({1.0f, 3.04f, 1.0f}, block), 3.0f));
    CHECK(game::GroundHeight({1.0f, 2.9f, 1.0f}, block) == 0.0f);
    CHECK(game::GroundHeight({2.5f, 3.0f, 1.0f}, block) == 0.0f);
    y = 3.0f;
    vy = 0.0f;
    CHECK(game::IsGrounded(y, vy, 3.0f) && !game::IsGrounded(y, 1.0f, 3.0f) && !game::IsGrounded(3.5f, 0.0f, 3.0f));
    CHECK(game::StepVertical(y, vy, true, dt, 3.0f)); // jumps off it ...
    for (int i = 0; i < 200 && !game::IsGrounded(y, vy, 3.0f); ++i)
    {
        game::StepVertical(y, vy, false, dt, 3.0f);
    }
    CHECK(y == 3.0f && vy == 0.0f); // ... and lands back on it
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
        {"JumpArc", TestJumpArc},
        {"MapTables", TestMapTables},
        {"WallsPushPlayersOut", TestWallsPushPlayersOut},
        {"DungeonRoomsAreWalledWithDoors", TestDungeonRoomsAreWalledWithDoors},
        {"ArrowsStopAtDungeonWalls", TestArrowsStopAtDungeonWalls},
        {"StairClimbFollowsTheFlight", TestStairClimbFollowsTheFlight},
        {"StairwellArrivalClimbsOutOfThePit", TestStairwellArrivalClimbsOutOfThePit},
        {"DungeonTest3UpperFloorByRibbon", TestDungeonTest3UpperFloorByRibbon},
        {"PortalArrivalWalksOutOfTheGate", TestPortalArrivalWalksOutOfTheGate},
        {"RibbonTargetsTheStickInView", TestRibbonTargetsTheStickInView},
        {"RibbonPullEndsBesideTheStick", TestRibbonPullEndsBesideTheStick},
        {"TorchPuzzleLightsEachOnceAndSolves", TestTorchPuzzleLightsEachOnceAndSolves},
        {"ArrowLightsTheFirstTorchOnItsPath", TestArrowLightsTheFirstTorchOnItsPath},
        {"DungeonTorchesGatedAndSolid", TestDungeonTorchesGatedAndSolid},
        {"DungeonTest2HallUpperFloorAndGate", TestDungeonTest2HallUpperFloorAndGate},
        {"DartGalleryStartsMovesAndClears", TestDartGalleryStartsMovesAndClears},
        {"EnemyTables", TestEnemyTables},
        {"EnemyIdsNeverCollideWithPlayers", TestEnemyIdsNeverCollideWithPlayers},
        {"RangedApproachesToShootingRange", TestRangedApproachesToShootingRange},
        {"GruntClosesInAndHiddenPlayerStopsChase", TestGruntClosesInAndHiddenPlayerStopsChase},
        {"ArrowPicksEarliestTarget", TestArrowPicksEarliestTarget},
        {"ArrowRejectsBadAimAndRange", TestArrowRejectsBadAimAndRange},
        {"SlashHitsArcOnly", TestSlashHitsArcOnly},
        {"ChainLightningJumpsNearestUpToFive", TestChainLightningJumpsNearestUpToFive},
        {"ChainStopsWhenIsolated", TestChainStopsWhenIsolated},
        {"EnemyChasesThenHoldsWithoutDamage", TestEnemyChasesThenHoldsWithoutDamage},
        {"RangedBoltFiresEvery3sAndLands", TestRangedBoltFiresEvery3sAndLands},
        {"RangedBoltIsDodgedBySidestep", TestRangedBoltIsDodgedBySidestep},
        {"LaserHitVolume", TestLaserHitVolume},
        {"BossLaserChargesLocksAndFiresOnce", TestBossLaserChargesLocksAndFiresOnce},
        {"BossLaserDodgedByRunningNotWalking", TestBossLaserDodgedByRunningNotWalking},
        {"BossLaserBeamTracksTarget", TestBossLaserBeamTracksTarget},
        {"BossWeakPointExposedAfterBeam", TestBossWeakPointExposedAfterBeam},
        {"EnemyLosesTargetAndWalksHome", TestEnemyLosesTargetAndWalksHome},
        {"EnemyDiesAndRespawns", TestEnemyDiesAndRespawns},
        {"EnemyPoolIsFixedCapacity", TestEnemyPoolIsFixedCapacity},
        {"ArrowFliesStraightToItsRange", TestArrowFliesStraightToItsRange},
        {"ArrowStopsAtTheGround", TestArrowStopsAtTheGround},
        {"ArrowImpactShortensAndLingers", TestArrowImpactShortensAndLingers},
        {"ArrowPoolIsFixed", TestArrowPoolIsFixed},
        {"ArrowImpactIsReportedOnArrival", TestArrowImpactIsReportedOnArrival},
        {"KillLedgerOnlyConfirmsCreditedKills", TestKillLedgerOnlyConfirmsCreditedKills},
    };
    return test::RunAll(tests);
}
