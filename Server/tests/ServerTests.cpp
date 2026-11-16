#include "TestHarness.h"

#include "Common/Core/BoundedMpmcQueue.h"
#include "Common/Game/CombatClass.h"
#include "Common/Game/SimConfig.h"
#include "Common/Net/Packets.h"
#include "Common/Net/Protocol.h"
#include "Game/Combat/HitValidator.h"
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
#include <thread>
#include <vector>

namespace
{

using math::Vec3;
using server::combat::TargetView;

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

    const auto hit = server::combat::ValidateArrow(1, {0, 0, 0}, {0, 0, 1}, targets);
    CHECK(hit.has_value());
    CHECK(hit && hit->targetId == 3);
    CHECK(hit && test::Near(hit->impactPosition.z, 12.0f - 0.5f));
}

void TestArrowRejectsBadAimAndRange()
{
    const std::array targets{MakeTarget(1, {0, 0, 0}), MakeTarget(2, {0, 0, 100})};
    CHECK(!server::combat::ValidateArrow(1, {0, 0, 0}, {0, 0, 0}, targets)); // zero aim vector
    CHECK(!server::combat::ValidateArrow(1, {0, 0, 0}, {0, 0, 1}, targets)); // beyond kMaxRange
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
    const std::size_t count = server::combat::ValidateSlash(1, {0, 0, 0}, 0.0f, targets, hits);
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
    const std::size_t count = server::combat::ResolveChainLightning(100, 1, targets, chain);

    CHECK(count == 5);
    CHECK(chain[0] == 2 && chain[1] == 3 && chain[2] == 4 && chain[3] == 5 && chain[4] == 6);
}

void TestChainStopsWhenIsolated()
{
    const std::array targets{MakeTarget(100, {0, 0, -3}), MakeTarget(1, {0, 0, 0}), MakeTarget(2, {50, 0, 0})};
    std::array<std::uint32_t, 5> chain{};
    CHECK(server::combat::ResolveChainLightning(100, 1, targets, chain) == 0);
}

// ---------------------------------------------------------------------------
// GameRoom: pure movement and queue
// ---------------------------------------------------------------------------
namespace rm = server::room;

void TestIntegrateMovesForwardAndClamps()
{
    rm::Kinematics forward{};
    rm::Integrate(forward, 0.0f, 1.0f, 0.0f, 0.1f); // yaw 0 faces +Z
    CHECK(test::Near(forward.position.z, 0.5f));    // 5 m/s * 0.1 s
    CHECK(test::Near(forward.position.x, 0.0f));

    rm::Kinematics turned{};
    rm::Integrate(turned, 0.0f, 1.0f, math::kPi / 2.0f, 0.1f); // yaw 90 deg faces +X
    CHECK(test::Near(turned.position.x, 0.5f));
    CHECK(test::Near(turned.position.z, 0.0f, 1e-2f));

    rm::Kinematics diagonal{};
    rm::Integrate(diagonal, 1.0f, 1.0f, 0.0f, 0.1f); // diagonal is not faster than straight
    CHECK(test::Near(math::Length(diagonal.velocity), game::MovementTuning::kMoveSpeed));

    rm::Kinematics hostile{};
    const float nan = std::numeric_limits<float>::quiet_NaN();
    rm::Integrate(hostile, nan, 5.0f, nan, 0.1f); // NaN -> 0, 5 -> clamped to 1
    CHECK(std::isfinite(hostile.position.x) && std::isfinite(hostile.position.z));
    CHECK(test::Near(hostile.position.z, 0.5f));

    rm::Kinematics edge{};
    edge.position = {49.9f, 0.0f, 0.0f};
    rm::Integrate(edge, 1.0f, 0.0f, 0.0f, 1.0f);    // would reach 54.9 m
    CHECK(test::Near(edge.position.x, game::MovementTuning::kArenaHalfExtent));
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

    // `localIp` binds the client socket to a specific local address first. On Windows the whole
    // 127.0.0.0/8 range is loopback, so 127.0.0.2 lets one machine act as a second "host".
    bool Connect(std::uint16_t port, const char* localIp = nullptr)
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

        if (localIp != nullptr)
        {
            SOCKADDR_IN local{};
            local.sin_family = AF_INET;
            inet_pton(AF_INET, localIp, &local.sin_addr);
            if (bind(m_socket, reinterpret_cast<const SOCKADDR*>(&local), sizeof(local)) == SOCKET_ERROR)
            {
                Close();
                return false;
            }
        }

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
template <net::Packet T, typename Pred>
std::optional<T> WaitFor(std::array<Bot, 3>& bots, std::size_t index, Pred pred, std::chrono::milliseconds timeout = 3000ms)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    do
    {
        for (Bot& bot : bots)
        {
            bot.Pump();
        }
        if (auto packet = bots[index].Take<T>(pred))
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
        CHECK(seenByOther->position.z > spawns[0].z + 1.0f); // ~5 m/s for ~1 s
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

void TestDistinctHostsAreCounted()
{
    rm::GameRoomHandler room;
    room.Start();
    sn::NetworkServer server;
    CHECK(server.Start(RoomTestConfig(), room));

    Bot first;
    Bot second;
    Bot sameHostAgain;
    CHECK(first.Connect(server.Port(), "127.0.0.1"));
    CHECK(WaitUntil([&] { return room.HostCount() == 1; }));

    if (!second.Connect(server.Port(), "127.0.0.2"))
    {
        std::printf("  note: cannot bind 127.0.0.2 on this machine, distinct-host check skipped\n");
        first.Close();
        room.Stop();
        server.Stop();
        return;
    }
    CHECK(WaitUntil([&] { return room.HostCount() == 2; })); // prints the DISTINCT HOST CHECK line

    // Same address as an existing host does not add a host.
    CHECK(sameHostAgain.Connect(server.Port(), "127.0.0.1"));
    CHECK(WaitUntil([&] { return server.ConnectedCount() == 3; }));
    CHECK(room.HostCount() == 2);

    second.Close();
    CHECK(WaitUntil([&] { return room.HostCount() == 1; }));

    first.Close();
    sameHostAgain.Close();
    room.Stop();
    server.Stop();
}

} // namespace

int main()
{
    const test::TestCase tests[] = {
        {"ArrowPicksEarliestTarget", TestArrowPicksEarliestTarget},
        {"ArrowRejectsBadAimAndRange", TestArrowRejectsBadAimAndRange},
        {"SlashHitsArcOnly", TestSlashHitsArcOnly},
        {"ChainLightningJumpsNearestUpToFive", TestChainLightningJumpsNearestUpToFive},
        {"ChainStopsWhenIsolated", TestChainStopsWhenIsolated},
        {"IntegrateMovesForwardAndClamps", TestIntegrateMovesForwardAndClamps},
        {"MpmcQueueDeliversEverythingOnce", TestMpmcQueueDeliversEverythingOnce},
        {"ThreeBotsLoginMoveLogout", TestThreeBotsLoginMoveLogout},
        {"DistinctHostsAreCounted", TestDistinctHostsAreCounted},
    };
    return test::RunAll(tests);
}
