#include "Game/Room/GameRoom.h"

#include "Net/Session.h"

#include "Common/Game/SimConfig.h"

#include <WS2tcpip.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace server::room
{

namespace
{

constexpr float kSpawnRadius = 5.0f;

// Reads a fixed-size packet; rejects anything whose size does not match exactly.
template <::net::Packet T>
bool ReadPacket(std::span<const std::byte> packet, T& out) noexcept
{
    if (packet.size() != sizeof(T))
    {
        return false;
    }
    std::memcpy(&out, packet.data(), sizeof(T));
    return true;
}

template <::net::Packet T>
void SendTo(const Connection& conn, const T& packet) noexcept
{
    // The pooled Session may have been recycled for a newer connection; only send to the
    // exact connection this entry was created for.
    if (conn.session != nullptr && conn.session->Id() == conn.id)
    {
        (void)conn.session->Send(packet);
    }
}

float SanitizeInput(float value, float lo, float hi) noexcept
{
    return std::isfinite(value) ? math::Clamp(value, lo, hi) : 0.0f;
}

void FormatIPv4(std::uint32_t ipNetworkOrder, char (&out)[16]) noexcept
{
    if (inet_ntop(AF_INET, &ipNetworkOrder, out, sizeof(out)) == nullptr)
    {
        std::snprintf(out, sizeof(out), "unknown");
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Pure movement
// ---------------------------------------------------------------------------
void Integrate(Kinematics& k, float moveX, float moveZ, float yaw, float dt) noexcept
{
    constexpr float kEdge = game::MovementTuning::kArenaHalfExtent;

    float x = SanitizeInput(moveX, -1.0f, 1.0f);
    float z = SanitizeInput(moveZ, -1.0f, 1.0f);
    const float facing = std::isfinite(yaw) ? yaw : 0.0f;

    // Diagonal input must not be faster than straight input.
    const float magnitude = std::sqrt(x * x + z * z);
    if (magnitude > 1.0f)
    {
        x /= magnitude;
        z /= magnitude;
    }

    // Yaw 0 faces +Z; right is +X at yaw 0 (left-handed, Y up, matching the renderer).
    const math::Vec3 forward{std::sin(facing), 0.0f, std::cos(facing)};
    const math::Vec3 right{std::cos(facing), 0.0f, -std::sin(facing)};
    const math::Vec3 direction = right * x + forward * z;

    k.velocity = direction * game::MovementTuning::kMoveSpeed;
    k.position += k.velocity * dt;
    k.position.x = math::Clamp(k.position.x, -kEdge, kEdge);
    k.position.y = 0.0f;
    k.position.z = math::Clamp(k.position.z, -kEdge, kEdge);
    k.yaw = facing;
}

math::Vec3 SpawnPoint(std::uint32_t slot) noexcept
{
    const float angle = static_cast<float>(slot) * (2.0f * math::kPi / static_cast<float>(kMaxPlayers));
    return {std::cos(angle) * kSpawnRadius, 0.0f, std::sin(angle) * kSpawnRadius};
}

// ---------------------------------------------------------------------------
// Lookup helpers
// ---------------------------------------------------------------------------
RoomPlayer* GameRoom::FindPlayer(const Connection& conn) noexcept
{
    for (RoomPlayer& player : m_players)
    {
        if (player.active && player.conn.session == conn.session && player.conn.id == conn.id)
        {
            return &player;
        }
    }
    return nullptr;
}

int GameRoom::FindFreeSlot() const noexcept
{
    for (std::uint32_t i = 0; i < kMaxPlayers; ++i)
    {
        if (!m_players[i].active)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::uint32_t GameRoom::PlayerCount() const noexcept
{
    std::uint32_t count = 0;
    for (const RoomPlayer& player : m_players)
    {
        count += player.active ? 1u : 0u;
    }
    return count;
}

std::uint32_t GameRoom::HostCount() const noexcept
{
    std::uint32_t count = 0;
    for (const HostEntry& host : m_hosts)
    {
        count += host.sessions > 0 ? 1u : 0u;
    }
    return count;
}

// ---------------------------------------------------------------------------
// Host bookkeeping: distinct remote IPv4 addresses with at least one live session.
// ---------------------------------------------------------------------------
void GameRoom::AddHost(std::uint32_t ip)
{
    HostEntry* freeEntry = nullptr;
    for (HostEntry& host : m_hosts)
    {
        if (host.sessions > 0 && host.ip == ip)
        {
            ++host.sessions;
            return;
        }
        if (host.sessions == 0 && freeEntry == nullptr)
        {
            freeEntry = &host;
        }
    }

    if (freeEntry == nullptr)
    {
        std::printf("[Room] WARNING: host table full (%u entries), host not tracked\n", kMaxTrackedHosts);
        return;
    }
    freeEntry->ip = ip;
    freeEntry->sessions = 1;
}

void GameRoom::RemoveHost(std::uint32_t ip)
{
    for (HostEntry& host : m_hosts)
    {
        if (host.sessions > 0 && host.ip == ip)
        {
            --host.sessions;
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// Connection events
// ---------------------------------------------------------------------------
void GameRoom::OnConnected(const Connection& conn)
{
    const std::uint32_t hostsBefore = HostCount();
    AddHost(conn.remoteIPv4);
    const std::uint32_t hostsAfter = HostCount();

    char ip[16];
    FormatIPv4(conn.remoteIPv4, ip);
    std::printf("[Room] session %u connected from %s | hosts=%u\n", conn.id, ip, hostsAfter);

    if (hostsBefore != 2 && hostsAfter == 2)
    {
        // Print the two addresses so the check is visible in the console.
        char first[16] = "?";
        char second[16] = "?";
        bool haveFirst = false;
        for (const HostEntry& host : m_hosts)
        {
            if (host.sessions == 0)
            {
                continue;
            }
            if (!haveFirst)
            {
                FormatIPv4(host.ip, first);
                haveFirst = true;
            }
            else
            {
                FormatIPv4(host.ip, second);
            }
        }
        std::printf("==============================================================\n");
        std::printf("[Room] DISTINCT HOST CHECK PASSED: 2 different hosts connected (%s, %s)\n", first, second);
        std::printf("==============================================================\n");
    }
}

void GameRoom::OnDisconnected(const Connection& conn)
{
    if (RoomPlayer* player = FindPlayer(conn))
    {
        const std::uint32_t leavingId = player->playerId;
        std::printf("[Room] player %u '%s' left\n", leavingId, player->nickname);

        player->active = false;
        player->conn = Connection{};

        auto despawn = ::net::MakePacket<::net::S2C_PlayerDespawn>();
        despawn.playerId = leavingId;
        for (const RoomPlayer& other : m_players)
        {
            if (other.active)
            {
                SendTo(other.conn, despawn);
            }
        }
    }

    RemoveHost(conn.remoteIPv4);
    char ip[16];
    FormatIPv4(conn.remoteIPv4, ip);
    std::printf("[Room] session %u disconnected from %s | hosts=%u\n", conn.id, ip, HostCount());
}

// ---------------------------------------------------------------------------
// Client packets
// ---------------------------------------------------------------------------
void GameRoom::OnPacket(const Connection& conn, std::span<const std::byte> packet)
{
    if (packet.size() < ::net::kHeaderSize)
    {
        return;
    }

    ::net::PacketHeader header{};
    std::memcpy(&header, packet.data(), sizeof(header));

    switch (static_cast<::net::PacketId>(header.id))
    {
    case ::net::PacketId::C2S_Login:
        HandleLogin(conn, packet);
        break;
    case ::net::PacketId::C2S_MoveInput:
        HandleMoveInput(conn, packet);
        break;
    case ::net::PacketId::C2S_Ping:
        HandlePing(conn, packet);
        break;
    default:
        break; // combat packets arrive in later steps
    }
}

void GameRoom::HandleLogin(const Connection& conn, std::span<const std::byte> packet)
{
    ::net::C2S_Login login{};
    if (!ReadPacket(packet, login))
    {
        return;
    }
    login.nickname[sizeof(login.nickname) - 1] = '\0'; // never trust the client's terminator

    if (FindPlayer(conn) != nullptr)
    {
        return; // already in the room: duplicate login is ignored
    }

    const bool classValid = game::IsValidClass(static_cast<std::uint8_t>(login.classType));
    const int slot = FindFreeSlot();
    const bool nicknameValid = login.nickname[0] != '\0';

    auto result = ::net::MakePacket<::net::S2C_LoginResult>();
    result.success = 0;
    result.playerId = 0;
    result.classType = classValid ? login.classType : game::ClassType::FrostArcher;
    result.spawnPosition = {0.0f, 0.0f, 0.0f};

    if (!nicknameValid || !classValid || slot < 0)
    {
        const char* reason = !nicknameValid ? "empty nickname" : !classValid ? "invalid class" : "room full";
        std::printf("[Room] login rejected for session %u: %s\n", conn.id, reason);
        SendTo(conn, result);
        return;
    }

    RoomPlayer& player = m_players[static_cast<std::size_t>(slot)];
    player = RoomPlayer{};
    player.active = true;
    player.playerId = m_nextPlayerId++;
    player.conn = conn;
    std::memcpy(player.nickname, login.nickname, sizeof(player.nickname));
    player.classType = result.classType;
    player.kin.position = SpawnPoint(static_cast<std::uint32_t>(slot));

    result.success = 1;
    result.playerId = player.playerId;
    result.spawnPosition = player.kin.position;
    SendTo(conn, result);

    std::printf("[Room] player %u '%s' joined (slot %d, class %u) | players=%u\n", player.playerId, player.nickname,
                slot, static_cast<unsigned>(player.classType), PlayerCount());
}

void GameRoom::HandleMoveInput(const Connection& conn, std::span<const std::byte> packet)
{
    RoomPlayer* player = FindPlayer(conn);
    if (player == nullptr)
    {
        return; // input before login
    }

    ::net::C2S_MoveInput input{};
    if (!ReadPacket(packet, input))
    {
        return;
    }

    // Input is last-wins per tick: the newest sequence replaces the held input. Stale or
    // duplicate sequences are dropped so a replay cannot re-trigger old movement.
    if (player->hasInput && !(input.inputSeq > player->lastInputSeq))
    {
        return;
    }

    player->hasInput = true;
    player->lastInputSeq = input.inputSeq;
    player->inputX = input.moveX;
    player->inputZ = input.moveZ;
    player->inputYaw = input.yaw;
    player->ticksSinceInput = 0;
}

void GameRoom::HandlePing(const Connection& conn, std::span<const std::byte> packet)
{
    ::net::C2S_Ping ping{};
    if (!ReadPacket(packet, ping))
    {
        return;
    }

    auto pong = ::net::MakePacket<::net::S2C_Pong>();
    pong.clientTimeUs = ping.clientTimeUs;
    pong.serverTick = m_tickIndex;
    SendTo(conn, pong);
}

// ---------------------------------------------------------------------------
// Fixed tick
// ---------------------------------------------------------------------------
void GameRoom::Tick()
{
    ++m_tickIndex;
    const float dt = static_cast<float>(game::kTickSeconds);

    for (RoomPlayer& player : m_players)
    {
        if (!player.active)
        {
            continue;
        }

        const bool fresh = player.hasInput && player.ticksSinceInput < kInputTimeoutTicks;
        if (player.ticksSinceInput < kInputTimeoutTicks)
        {
            ++player.ticksSinceInput;
        }

        const float moveX = fresh ? player.inputX : 0.0f;
        const float moveZ = fresh ? player.inputZ : 0.0f;
        const float yaw = fresh ? player.inputYaw : player.kin.yaw;
        Integrate(player.kin, moveX, moveZ, yaw, dt);

        if (fresh)
        {
            player.lastProcessedSeq = player.lastInputSeq;
        }
    }

    if (m_tickIndex % kStateBroadcastEveryTicks != 0)
    {
        return;
    }

    for (const RoomPlayer& source : m_players)
    {
        if (!source.active)
        {
            continue;
        }

        auto state = ::net::MakePacket<::net::S2C_PlayerState>();
        state.playerId = source.playerId;
        state.lastProcessedInputSeq = source.lastProcessedSeq;
        state.serverTick = m_tickIndex;
        state.position = source.kin.position;
        state.velocity = source.kin.velocity;
        state.yaw = source.kin.yaw;

        for (const RoomPlayer& destination : m_players)
        {
            if (destination.active)
            {
                SendTo(destination.conn, state);
            }
        }
    }
}

} // namespace server::room
