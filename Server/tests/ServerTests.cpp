#include "TestHarness.h"

#include "Common/Combat/HitValidator.h"
#include "Common/Core/BoundedMpmcQueue.h"
#include "Common/Game/CombatClass.h"
#include "Common/Game/EnemyPool.h"
#include "Common/Game/SimConfig.h"
#include "Common/Net/Packets.h"
#include "Common/Net/Protocol.h"
#include "Game/Room/GameRoom.h"
#include "Game/Room/GameRoomHandler.h"
#include "Net/NetworkServer.h"

#include <WS2tcpip.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <limits>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace
{

using math::Vec3;

// ---------------------------------------------------------------------------
// GameRoom: pure movement and queue
// ---------------------------------------------------------------------------
namespace rm = server::room;

void TestIntegrateMovesForwardAndClamps()
{
    constexpr float kStep = game::MovementTuning::kMoveSpeed * 0.1f; // distance covered in 0.1 s running

    rm::Kinematics walking{};
    rm::Integrate(walking, 0.0f, 1.0f, 0.0f, false, false, 0.1f); // no sprint: walk speed
    CHECK(test::Near(walking.velocity.z, game::MovementTuning::kWalkSpeed));
    CHECK(test::Near(walking.position.z, game::MovementTuning::kWalkSpeed * 0.1f));

    rm::Kinematics forward{};
    rm::Integrate(forward, 0.0f, 1.0f, 0.0f, true, false, 0.1f); // yaw 0 faces +Z, running
    CHECK(test::Near(forward.position.z, kStep));
    CHECK(test::Near(forward.position.x, 0.0f));

    rm::Kinematics turned{};
    rm::Integrate(turned, 0.0f, 1.0f, math::kPi / 2.0f, true, false, 0.1f); // yaw 90 deg faces +X
    CHECK(test::Near(turned.position.x, kStep));
    CHECK(test::Near(turned.position.z, 0.0f, 1e-2f));

    rm::Kinematics diagonal{};
    rm::Integrate(diagonal, 1.0f, 1.0f, 0.0f, true, false, 0.1f); // diagonal is not faster than straight
    CHECK(test::Near(math::Length(diagonal.velocity), game::MovementTuning::kMoveSpeed));

    rm::Kinematics hostile{};
    const float nan = std::numeric_limits<float>::quiet_NaN();
    rm::Integrate(hostile, nan, 5.0f, nan, true, false, 0.1f); // NaN -> 0, 5 -> clamped to 1
    CHECK(std::isfinite(hostile.position.x) && std::isfinite(hostile.position.z));
    CHECK(test::Near(hostile.position.z, kStep));

    rm::Kinematics edge{};
    edge.position = {49.9f, 0.0f, 0.0f};
    rm::Integrate(edge, 1.0f, 0.0f, 0.0f, true, false, 1.0f);    // would reach 54.9 m
    CHECK(test::Near(edge.position.x, game::MovementTuning::kArenaHalfExtent));
}

void TestIntegrateJumpsAgainstGravity()
{
    const auto dt = static_cast<float>(game::kTickSeconds);

    rm::Kinematics k{};
    rm::Integrate(k, 0.0f, 1.0f, 0.0f, true, true, dt);
    CHECK(k.position.y > 0.0f);                                   // left the ground, upward (+Y)
    CHECK(k.velocity.y > 0.0f && k.velocity.y < game::MovementTuning::kJumpSpeed); // gravity already pulling back
    CHECK(test::Near(k.velocity.z, game::MovementTuning::kMoveSpeed));               // planar speed unaffected

    const float vyBefore = k.velocity.y;
    rm::Integrate(k, 0.0f, 1.0f, 0.0f, true, true, dt); // airborne: a second request does not re-launch
    CHECK(k.velocity.y < vyBefore);

    for (int i = 0; i < 120 && k.position.y > 0.0f; ++i)
    {
        rm::Integrate(k, 0.0f, 0.0f, 0.0f, false, false, dt);
    }
    CHECK(k.position.y == 0.0f && k.velocity.y == 0.0f); // back on the ground
}

namespace en = game::enemy;

void TestRoomEnemiesAreArrowTargets()
{
    rm::GameRoom room;
    std::array<combat::TargetView, rm::kMaxTargets> targets{};
    std::size_t count = room.CollectTargets(targets);
    CHECK(count == game::kEnemySpawns.size()); // no players yet: only the spawn table

    // Shoot from the origin straight at the first spawn: the server's arrow sweep hits that enemy.
    const math::Vec3 goal = game::kEnemySpawns[0].position;
    const auto hit = combat::ValidateArrow(1, {0.0f, 0.0f, 0.0f}, math::Normalize(goal),
                                                   std::span(targets.data(), count));
    CHECK(hit.has_value());
    if (!hit)
    {
        return;
    }
    CHECK(game::IsEnemyId(hit->targetId));
    const en::Enemy* enemy = room.Enemies().Find(hit->targetId);
    CHECK(enemy != nullptr && test::Near(enemy->position.x, goal.x) && test::Near(enemy->position.z, goal.z));

    CHECK(room.ApplyDamage(hit->targetId, 1000) == en::DamageResult::Killed);
    CHECK(room.CollectTargets(targets) == game::kEnemySpawns.size() - 1);
    CHECK(room.ApplyDamage(1, 10) == en::DamageResult::Ignored); // player ids have no hp yet
}

template <net::Packet T>
std::span<const std::byte> Bytes(const T& packet)
{
    return std::as_bytes(std::span(&packet, 1));
}

// The first living enemy's id and feet.
const en::Enemy* FirstAliveEnemy(const rm::GameRoom& room, std::uint32_t skipId = 0)
{
    for (const en::Enemy& e : room.Enemies().Slots())
    {
        if (e.IsAlive() && e.entityId != skipId)
        {
            return &e;
        }
    }
    return nullptr;
}

// C2S_FireArrow is validated from the room's own transform: the first enemy on the path dies (despawn), replays
// and shots inside the cooldown are dropped, and a swordsman cannot fire arrows at all.
void TestRoomFireArrowKillsAndKeepsCooldown()
{
    rm::GameRoom room;
    const rm::Connection archer{nullptr, 1, 0}; // no session: the room's sends are skipped, its state is checked
    const rm::Connection swordsman{nullptr, 2, 0};
    for (const auto& [conn, cls] : {std::pair{archer, game::ClassType::FrostArcher},
                                    std::pair{swordsman, game::ClassType::LightningSwordsman}})
    {
        auto login = net::MakePacket<net::C2S_Login>();
        std::memcpy(login.nickname, "bot", 3);
        login.classType = cls;
        room.OnPacket(conn, Bytes(login));
    }
    CHECK(room.PlayerCount() == 2);

    const math::Vec3 feet = rm::SpawnPoint(0); // the archer logged in first: slot 0
    const auto aimAt = [&](const en::Enemy& e) {
        return math::Normalize(math::Vec3{e.position.x - feet.x, 0.0f, e.position.z - feet.z});
    };
    const std::uint32_t alive = room.Enemies().AliveCount();

    // A swordsman's arrow is ignored.
    auto fire = net::MakePacket<net::C2S_FireArrow>();
    const en::Enemy* first = FirstAliveEnemy(room);
    CHECK(first != nullptr);
    if (first == nullptr)
    {
        return;
    }
    fire.inputSeq = 1;
    fire.aimDirection = aimAt(*first);
    room.OnPacket(swordsman, Bytes(fire));
    CHECK(room.Enemies().AliveCount() == alive);

    // The archer's shot kills the enemy it was aimed at.
    const std::uint32_t firstId = first->entityId;
    room.OnPacket(archer, Bytes(fire));
    CHECK(room.Enemies().AliveCount() == alive - 1);
    CHECK(!room.Enemies().Find(firstId)->IsAlive());

    // Replaying sequence 1, or a new shot before the cooldown, does nothing.
    const en::Enemy* second = FirstAliveEnemy(room);
    CHECK(second != nullptr);
    if (second == nullptr)
    {
        return;
    }
    fire.aimDirection = aimAt(*second);
    room.OnPacket(archer, Bytes(fire));
    fire.inputSeq = 2;
    room.OnPacket(archer, Bytes(fire));
    CHECK(room.Enemies().AliveCount() == alive - 1);

    // After the cooldown the next shot is accepted. Enemies move while the room ticks, so aim again.
    for (std::uint32_t i = 0; i < rm::kArrowCooldownTicks; ++i)
    {
        room.Tick();
    }
    second = FirstAliveEnemy(room);
    fire.aimDirection = aimAt(*second);
    const std::uint32_t secondId = second->entityId;
    room.OnPacket(archer, Bytes(fire));
    CHECK(!room.Enemies().Find(secondId)->IsAlive());
    CHECK(room.Enemies().AliveCount() == alive - 2);
}

void TestMpmcQueueDeliversEverythingOnce()
{
    core::BoundedMpmcQueue<std::uint32_t, 64> queue;
    constexpr std::uint32_t kProducers = 4;
    constexpr std::uint32_t kPerProducer = 5000;
    constexpr std::uint32_t kTotal = kProducers * kPerProducer;

    std::vector<std::thread> producers;
    for (std::uint32_t p = 0; p < kProducers; ++p)
    {
        producers.emplace_back([&queue, p] {
            for (std::uint32_t i = 0; i < kPerProducer; ++i)
            {
                const std::uint32_t value = p * kPerProducer + i + 1; // unique, 1..kTotal
                while (!queue.TryPush(value))
                {
                    std::this_thread::yield();
                }
            }
        });
    }

    std::uint64_t sum = 0;
    std::uint32_t received = 0;
    while (received < kTotal)
    {
        std::uint32_t value = 0;
        if (queue.TryPop(value))
        {
            sum += value;
            ++received;
        }
        else
        {
            std::this_thread::yield();
        }
    }
    for (std::thread& t : producers)
    {
        t.join();
    }

    std::uint32_t leftover = 0;
    CHECK(sum == static_cast<std::uint64_t>(kTotal) * (kTotal + 1) / 2); // every value exactly once
    CHECK(!queue.TryPop(leftover));
}

// ---------------------------------------------------------------------------
// GameRoom: end-to-end with real sockets (bot clients)
// ---------------------------------------------------------------------------
using namespace std::chrono_literals;
namespace sn = server::network;

sn::ServerConfig RoomTestConfig()
{
    sn::ServerConfig config{};
    config.port = 0; // OS-assigned
    config.maxSessions = 32;
    config.workerThreads = 4;
    config.sendBufferCount = 1024;
    config.pendingAccepts = 4;
    return config;
}

// Blocking-with-short-timeout WinSock client that parses the server's framed stream.
class Bot
{
public:
    Bot() = default;
    ~Bot() { Close(); }
    Bot(const Bot&) = delete;
    Bot& operator=(const Bot&) = delete;

    bool Connect(std::uint16_t port)
    {
        m_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (m_socket == INVALID_SOCKET)
        {
            return false;
        }

        DWORD timeoutMs = 2;
        setsockopt(m_socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
        BOOL noDelay = TRUE;
        setsockopt(m_socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));

        SOCKADDR_IN addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        if (connect(m_socket, reinterpret_cast<const SOCKADDR*>(&addr), sizeof(addr)) == SOCKET_ERROR)
        {
            Close();
            return false;
        }
        return true;
    }

    void Close()
    {
        if (m_socket != INVALID_SOCKET)
        {
            closesocket(m_socket);
            m_socket = INVALID_SOCKET;
        }
    }

    template <net::Packet T>
    bool Send(const T& packet)
    {
        const char* p = reinterpret_cast<const char*>(&packet);
        int remaining = static_cast<int>(sizeof(T));
        while (remaining > 0)
        {
            const int sent = send(m_socket, p, remaining, 0);
            if (sent <= 0)
            {
                return false;
            }
            p += sent;
            remaining -= sent;
        }
        return true;
    }

    // Reads whatever arrived (non-blocking in practice) and splits it into whole packets.
    void Pump()
    {
        if (m_socket == INVALID_SOCKET)
        {
            return;
        }

        std::byte chunk[4096];
        for (;;)
        {
            const int got = recv(m_socket, reinterpret_cast<char*>(chunk), sizeof(chunk), 0);
            if (got <= 0)
            {
                break; // timeout (SOCKET_ERROR) or closed
            }
            m_stream.insert(m_stream.end(), chunk, chunk + got);
        }

        while (m_stream.size() >= net::kHeaderSize)
        {
            net::PacketHeader header{};
            std::memcpy(&header, m_stream.data(), sizeof(header));
            if (header.size < net::kHeaderSize || header.size > net::kMaxPacketSize)
            {
                m_stream.clear();
                return;
            }
            if (m_stream.size() < header.size)
            {
                break;
            }
            m_inbox.emplace_back(m_stream.begin(), m_stream.begin() + header.size);
            m_stream.erase(m_stream.begin(), m_stream.begin() + header.size);
        }
    }

    // Removes and returns the first queued packet of type T that satisfies `pred`.
    template <net::Packet T, typename Pred>
    std::optional<T> Take(Pred pred)
    {
        for (auto it = m_inbox.begin(); it != m_inbox.end(); ++it)
        {
            if (it->size() != sizeof(T))
            {
                continue;
            }
            T packet{};
            std::memcpy(&packet, it->data(), sizeof(T));
            if (packet.header.id != static_cast<std::uint16_t>(T::kId) || !pred(packet))
            {
                continue;
            }
            m_inbox.erase(it);
            return packet;
        }
        return std::nullopt;
    }

private:
    SOCKET m_socket = INVALID_SOCKET;
    std::vector<std::byte> m_stream;
    std::deque<std::vector<std::byte>> m_inbox;
};

// Pumps every bot (so no send queue overflows) until bot `index` has a matching packet.
template <net::Packet T, std::size_t N, typename Pred>
std::optional<T> WaitFor(std::array<Bot, N>& bots, std::size_t index, Pred pred, std::chrono::milliseconds timeout = 3000ms)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    do
    {
        for (Bot& bot : bots)
        {
            bot.Pump();
        }
        if (auto packet = bots[index].template Take<T>(pred))
        {
            return packet;
        }
        std::this_thread::sleep_for(1ms);
    } while (std::chrono::steady_clock::now() < deadline);
    return std::nullopt;
}

template <typename Pred>
bool WaitUntil(Pred pred, std::chrono::milliseconds timeout = 3000ms)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (pred())
        {
            return true;
        }
        std::this_thread::sleep_for(1ms);
    }
    return pred();
}

void TestThreeBotsLoginMoveLogout()
{
    rm::GameRoomHandler room;
    room.Start();
    sn::NetworkServer server;
    const auto config = RoomTestConfig();
    CHECK(server.Start(config, room));

    std::array<Bot, 3> bots;
    for (Bot& bot : bots)
    {
        CHECK(bot.Connect(server.Port()));
    }
    CHECK(WaitUntil([&] { return server.ConnectedCount() == 3; }));

    // --- login -----------------------------------------------------------
    const char* names[3] = {"alpha", "bravo", "charlie"};
    const game::ClassType classes[3] = {game::ClassType::FrostArcher, game::ClassType::LightningSwordsman,
                                        game::ClassType::FrostArcher};
    std::uint32_t ids[3]{};
    math::Vec3 spawns[3]{};

    for (std::size_t i = 0; i < 3; ++i)
    {
        auto login = net::MakePacket<net::C2S_Login>();
        std::memcpy(login.nickname, names[i], std::strlen(names[i]));
        login.classType = classes[i];
        CHECK(bots[i].Send(login));
    }
    for (std::size_t i = 0; i < 3; ++i)
    {
        const auto result = WaitFor<net::S2C_LoginResult>(bots, i, [](const net::S2C_LoginResult&) { return true; });
        CHECK(result.has_value());
        if (result)
        {
            CHECK(result->success == 1);
            CHECK(result->playerId != 0);
            CHECK(result->classType == classes[i]);
            ids[i] = result->playerId;
            spawns[i] = result->spawnPosition;
        }
    }
    CHECK(ids[0] != ids[1] && ids[1] != ids[2] && ids[0] != ids[2]);
    CHECK(WaitUntil([&] { return room.PlayerCount() == 3; }));

    // --- enemies ---------------------------------------------------------
    // A joining player is sent every living enemy, then receives their state at 30 Hz.
    for (std::size_t i = 0; i < game::kEnemySpawns.size(); ++i)
    {
        const auto spawn = WaitFor<net::S2C_EnemySpawn>(bots, 2, [](const net::S2C_EnemySpawn& s) {
            return game::IsEnemyId(s.enemyId) && game::IsValidArchetype(static_cast<std::uint8_t>(s.archetype));
        });
        CHECK(spawn.has_value());
    }
    CHECK(WaitFor<net::S2C_EnemyState>(bots, 2, [](const net::S2C_EnemyState& s) {
              return game::IsEnemyId(s.enemyId) && s.hp > 0;
          }).has_value());

    // Every bot sees a state for every player (60 Hz sim, 30 Hz broadcast).
    for (std::size_t viewer = 0; viewer < 3; ++viewer)
    {
        for (std::size_t target = 0; target < 3; ++target)
        {
            const std::uint32_t wanted = ids[target];
            CHECK(WaitFor<net::S2C_PlayerState>(bots, viewer, [wanted](const net::S2C_PlayerState& s) {
                      return s.playerId == wanted;
                  }).has_value());
        }
    }

    // --- movement --------------------------------------------------------
    // Bot 0 walks straight forward (+Z) for about one second: 60 inputs, one every ~16 ms.
    for (std::uint32_t seq = 1; seq <= 60; ++seq)
    {
        auto input = net::MakePacket<net::C2S_MoveInput>();
        input.inputSeq = seq;
        input.moveX = 0.0f;
        input.moveZ = 1.0f;
        input.yaw = 0.0f;
        input.buttons = net::kMoveButtonSprint; // run (Left Shift) so the distance check has margin
        CHECK(bots[0].Send(input));
        for (Bot& bot : bots)
        {
            bot.Pump();
        }
        std::this_thread::sleep_for(16ms);
    }

    // The authoritative position moved, the server acknowledged the last input, and the
    // other clients see the same position (the owner gets the same packet).
    const auto seenByOther = WaitFor<net::S2C_PlayerState>(bots, 1, [&](const net::S2C_PlayerState& s) {
        return s.playerId == ids[0] && s.lastProcessedInputSeq == 60;
    });
    CHECK(seenByOther.has_value());
    if (seenByOther)
    {
        CHECK(seenByOther->position.z > spawns[0].z + 1.0f); // ~6 m/s (run) for ~1 s
        CHECK(test::Near(seenByOther->position.x, spawns[0].x, 0.05f)); // no sideways drift
    }
    CHECK(WaitFor<net::S2C_PlayerState>(bots, 0, [&](const net::S2C_PlayerState& s) {
              return s.playerId == ids[0] && s.lastProcessedInputSeq == 60;
          }).has_value());

    // --- logout ----------------------------------------------------------
    bots[0].Close();
    CHECK(WaitFor<net::S2C_PlayerDespawn>(bots, 1, [&](const net::S2C_PlayerDespawn& d) {
              return d.playerId == ids[0];
          }).has_value());
    CHECK(WaitFor<net::S2C_PlayerDespawn>(bots, 2, [&](const net::S2C_PlayerDespawn& d) {
              return d.playerId == ids[0];
          }).has_value());
    CHECK(WaitUntil([&] { return room.PlayerCount() == 2; }));
    CHECK(WaitUntil([&] { return server.ConnectedCount() == 2; }));

    bots[1].Close();
    bots[2].Close();
    room.Stop();
    server.Stop();
}

// Single-computer check: two clients on this PC both register (log in). Prints the
// "DOUBLE REGISTER CHECK PASSED" line and confirms both come from one host.
void TestDoubleRegistrationOnOneComputer()
{
    rm::GameRoomHandler room;
    room.Start();
    sn::NetworkServer server;
    CHECK(server.Start(RoomTestConfig(), room));

    std::array<Bot, 2> bots;
    for (Bot& bot : bots)
    {
        CHECK(bot.Connect(server.Port()));
    }
    CHECK(WaitUntil([&] { return server.ConnectedCount() == 2; }));
    CHECK(WaitUntil([&] { return room.HostCount() == 1; })); // both connections are from 127.0.0.1

    for (std::size_t i = 0; i < bots.size(); ++i)
    {
        auto login = net::MakePacket<net::C2S_Login>();
        const std::string name = "twin" + std::to_string(i);
        std::memcpy(login.nickname, name.data(), name.size());
        login.classType = game::ClassType::FrostArcher;
        CHECK(bots[i].Send(login));
    }
    for (std::size_t i = 0; i < bots.size(); ++i)
    {
        const auto result = WaitFor<net::S2C_LoginResult>(bots, i, [](const net::S2C_LoginResult&) { return true; });
        CHECK(result.has_value() && result->success == 1);
    }

    CHECK(WaitUntil([&] { return room.PlayerCount() == 2; }));
    CHECK(room.HostCount() == 1); // still one computer, two registrations

    for (Bot& bot : bots)
    {
        bot.Close();
    }
    CHECK(WaitUntil([&] { return room.PlayerCount() == 0; }));
    room.Stop();
    server.Stop();
}

} // namespace

int main()
{
    const test::TestCase tests[] = {
        {"IntegrateMovesForwardAndClamps", TestIntegrateMovesForwardAndClamps},
        {"IntegrateJumpsAgainstGravity", TestIntegrateJumpsAgainstGravity},
        {"RoomEnemiesAreArrowTargets", TestRoomEnemiesAreArrowTargets},
        {"RoomFireArrowKillsAndKeepsCooldown", TestRoomFireArrowKillsAndKeepsCooldown},
        {"MpmcQueueDeliversEverythingOnce", TestMpmcQueueDeliversEverythingOnce},
        {"ThreeBotsLoginMoveLogout", TestThreeBotsLoginMoveLogout},
        {"DoubleRegistrationOnOneComputer", TestDoubleRegistrationOnOneComputer},
    };
    return test::RunAll(tests);
}
