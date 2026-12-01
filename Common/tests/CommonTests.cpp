#include "TestHarness.h"

#include "Common/Collision/Intersect.h"
#include "Common/Combat/HitValidator.h"
#include "Common/Core/LockFreeIndexStack.h"
#include "Common/Core/SpscRingBuffer.h"
#include "Common/Game/CombatClass.h"
#include "Common/Game/EnemyArchetype.h"
#include "Common/Game/EnemyFsm.h"
#include "Common/Game/EnemyPool.h"
#include "Common/Game/Movement.h"
#include "Common/Game/Projectile.h"
#include "Common/Game/SimConfig.h"
#include "Common/Net/Packets.h"
#include "Common/Net/Protocol.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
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
    for (const game::EnemySpawn& spawn : game::kEnemySpawns)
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
    std::array<en::EnemyEvent, en::kMaxEnemies> events{};
    const std::size_t count = pool.Tick({players, tick, kDt}, events);
    log.insert(log.end(), events.begin(), events.begin() + static_cast<std::ptrdiff_t>(count));
    return count;
}

void TestEnemyChasesThenAttacksOnCooldown()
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

    // Swings once immediately, then once per cooldown.
    log.clear();
    for (std::uint32_t i = 0; i <= 2 * type.attackCooldownTicks; ++i)
    {
        TickPool(pool, players, tick++, log);
    }
    CHECK(log.size() == 3);
    for (const en::EnemyEvent& event : log)
    {
        CHECK(event.kind == en::EnemyEvent::Kind::Attack && event.enemyId == grunt->entityId);
        CHECK(event.targetId == 7 && event.damage == type.attackDamage);
    }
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

    CHECK(pool.ApplyDamage(id, 60, 10) == en::DamageResult::Damaged);
    CHECK(grunt->hp == type.maxHp - 60);
    CHECK(pool.ApplyDamage(id, 60, 10) == en::DamageResult::Killed);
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
        {"EnemyTables", TestEnemyTables},
        {"EnemyIdsNeverCollideWithPlayers", TestEnemyIdsNeverCollideWithPlayers},
        {"RangedApproachesToShootingRange", TestRangedApproachesToShootingRange},
        {"GruntClosesInAndHiddenPlayerStopsChase", TestGruntClosesInAndHiddenPlayerStopsChase},
        {"ArrowPicksEarliestTarget", TestArrowPicksEarliestTarget},
        {"ArrowRejectsBadAimAndRange", TestArrowRejectsBadAimAndRange},
        {"SlashHitsArcOnly", TestSlashHitsArcOnly},
        {"ChainLightningJumpsNearestUpToFive", TestChainLightningJumpsNearestUpToFive},
        {"ChainStopsWhenIsolated", TestChainStopsWhenIsolated},
        {"EnemyChasesThenAttacksOnCooldown", TestEnemyChasesThenAttacksOnCooldown},
        {"EnemyLosesTargetAndWalksHome", TestEnemyLosesTargetAndWalksHome},
        {"EnemyDiesAndRespawns", TestEnemyDiesAndRespawns},
        {"EnemyPoolIsFixedCapacity", TestEnemyPoolIsFixedCapacity},
        {"ArrowFliesStraightToItsRange", TestArrowFliesStraightToItsRange},
        {"ArrowStopsAtTheGround", TestArrowStopsAtTheGround},
        {"ArrowImpactShortensAndLingers", TestArrowImpactShortensAndLingers},
        {"ArrowPoolIsFixed", TestArrowPoolIsFixed},
    };
    return test::RunAll(tests);
}
