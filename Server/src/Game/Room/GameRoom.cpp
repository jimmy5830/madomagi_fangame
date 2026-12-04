#include "Game/Room/GameRoom.h"

#include "Net/Session.h"

#include "Common/Game/Movement.h"
#include "Common/Game/SimConfig.h"

#include <WS2tcpip.h>

#include <algorithm>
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

[[nodiscard]] ::net::S2C_EnemySpawn MakeEnemySpawn(const game::enemy::Enemy& e) noexcept
{
    auto spawn = ::net::MakePacket<::net::S2C_EnemySpawn>();
    spawn.enemyId = e.entityId;
    spawn.archetype = e.archetype;
    spawn.position = e.position;
    spawn.yaw = e.yaw;
    spawn.hp = e.hp;
    return spawn;
}

[[nodiscard]] ::net::S2C_EnemyBoltFire MakeBoltFire(const game::enemy::EnemyEvent& event, std::uint32_t tick) noexcept
{
    auto fire = ::net::MakePacket<::net::S2C_EnemyBoltFire>();
    fire.enemyId = event.enemyId;
    fire.sequence = event.sequence;
    fire.serverTick = tick;
    fire.origin = event.position;
    fire.direction = event.direction;
    return fire;
}

[[nodiscard]] ::net::S2C_EnemyBoltHit MakeBoltHit(const game::enemy::EnemyEvent& event) noexcept
{
    auto hit = ::net::MakePacket<::net::S2C_EnemyBoltHit>();
    hit.enemyId = event.enemyId;
    hit.sequence = event.sequence;
    hit.playerId = event.targetId;
    hit.damage = event.damage;
    hit.impactPosition = event.position;
    hit.distance = event.distance;
    return hit;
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
void Integrate(Kinematics& k, float moveX, float moveZ, float yaw, bool sprint, bool jump, float dt,
               std::span<const game::WallBox> walls) noexcept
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

    const float speed = sprint ? game::MovementTuning::kMoveSpeed : game::MovementTuning::kWalkSpeed;
    const math::Vec3 planar = direction * speed;
    k.position.x = math::Clamp(k.position.x + planar.x * dt, -kEdge, kEdge);
    k.position.z = math::Clamp(k.position.z + planar.z * dt, -kEdge, kEdge);
    k.position = game::ResolveWalls(k.position, game::CharacterBounds::kRadius, walls);
    // Same step the client predicts with, landing on a raised floor (a wall top) under her if there is one.
    game::StepVertical(k.position.y, k.velocity.y, jump, dt, game::GroundHeight(k.position, walls));
    k.velocity.x = planar.x;
    k.velocity.z = planar.z;
    k.yaw = facing;
}

math::Vec3 SpawnPoint(std::uint32_t slot) noexcept
{
    const float angle = static_cast<float>(slot) * (2.0f * math::kPi / static_cast<float>(kMaxPlayers));
    return {std::cos(angle) * kSpawnRadius, 0.0f, std::sin(angle) * kSpawnRadius};
}

// ---------------------------------------------------------------------------
// Construction / broadcast
// ---------------------------------------------------------------------------
GameRoom::GameRoom(game::MapId map) : m_map(game::IsValidMap(static_cast<std::uint8_t>(map)) ? map : game::kDefaultMap)
{
    for (const game::EnemySpawn& spawn : game::GetMap(m_map).enemySpawns)
    {
        if (m_enemies.Spawn(spawn.archetype, spawn.position, spawn.yaw) == nullptr)
        {
            std::printf("[Room] WARNING: enemy pool full, spawn table entry skipped\n");
        }
    }
    m_torches.Load(game::GetMap(m_map).torches);
    m_darts.Load(game::GetMap(m_map).dartGalleries);
}

::net::S2C_DartGallery GameRoom::MakeDartState() const noexcept
{
    auto state = ::net::MakePacket<::net::S2C_DartGallery>();
    state.dartIndex = ::net::kNoDart;
    state.state = static_cast<std::uint8_t>(m_darts.GetState());
    state.hitMask = m_darts.HitMask();
    state.seconds = m_darts.Seconds();
    return state;
}

template <::net::Packet T>
void GameRoom::Broadcast(const T& packet) const noexcept
{
    for (const RoomPlayer& player : m_players)
    {
        if (player.active)
        {
            SendTo(player.conn, packet);
        }
    }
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
    AddHost(conn.remoteIPv4);

    char ip[16];
    FormatIPv4(conn.remoteIPv4, ip);
    std::printf("[Room] session %u connected from %s | hosts=%u\n", conn.id, ip, HostCount());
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
    case ::net::PacketId::C2S_FireArrow:
        HandleFireArrow(conn, packet);
        break;
    case ::net::PacketId::C2S_KillReport:
        HandleKillReport(conn, packet);
        break;
    default:
        break; // sword slashes arrive in a later step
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

    // The joining player has never seen the enemies: send every living one (later changes arrive as
    // S2C_EnemyState / Despawn / Spawn like for everyone else).
    for (const game::enemy::Enemy& e : m_enemies.Slots())
    {
        if (e.IsAlive())
        {
            SendTo(conn, MakeEnemySpawn(e));
        }
    }
    // Nor the torches lit before it came: the puzzle state, as a hit-less S2C_TorchLit.
    if (m_torches.TorchCount() > 0)
    {
        auto state = ::net::MakePacket<::net::S2C_TorchLit>();
        state.torchIndex = ::net::kNoTorch;
        state.litMask = m_torches.LitMask();
        SendTo(conn, state);
    }
    // And the dart gallery's run (which also says whether the gated torches stand).
    if (m_darts.Present())
    {
        SendTo(conn, MakeDartState());
    }

    if (PlayerCount() == 2)
    {
        // Two registrations in the room. Both may come from one computer (single-PC check)
        // or from two computers; the host count shows which.
        char ip[16];
        FormatIPv4(conn.remoteIPv4, ip);
        std::printf("==============================================================\n");
        std::printf("[Room] DOUBLE REGISTER CHECK PASSED: 2 clients registered | hosts=%u (last from %s)\n",
                    HostCount(), ip);
        std::printf("==============================================================\n");
    }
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
    player->inputSprint = (input.buttons & ::net::kMoveButtonSprint) != 0;
    player->jumpRequested |= (input.buttons & ::net::kMoveButtonJump) != 0;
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

void GameRoom::HandleFireArrow(const Connection& conn, std::span<const std::byte> packet)
{
    RoomPlayer* player = FindPlayer(conn);
    ::net::C2S_FireArrow fire{};
    if (player == nullptr || !ReadPacket(packet, fire) || !game::IsRangedClass(player->classType))
    {
        return; // not in the room, malformed, or not a ranged class (archer / musket gunner)
    }
    if (fire.inputSeq <= player->lastAttackSeq || m_tickIndex + kArrowCooldownToleranceTicks < player->nextArrowTick)
    {
        return; // replayed, or still on cooldown
    }
    if (!std::isfinite(fire.aimDirection.x) || !std::isfinite(fire.aimDirection.y) ||
        !std::isfinite(fire.aimDirection.z))
    {
        return;
    }
    player->lastAttackSeq = fire.inputSeq;
    player->nextArrowTick = m_tickIndex + RangedCooldownTicks(player->classType);

    // The muzzle comes from the room's own position for this player, never from the packet.
    std::array<combat::TargetView, kMaxTargets> targets{};
    const std::size_t count = CollectTargets(targets);
    // The map's walls stop the arrow: nothing beyond the first one it meets is struck.
    const auto wall = combat::ValidateArrowWalls(player->kin.position, fire.aimDirection, game::GetMap(m_map).walls);
    auto hit = combat::ValidateArrow(player->playerId, player->kin.position, fire.aimDirection,
                                     std::span(targets.data(), count));
    if (hit && !combat::BeforeWall(hit->timeOfImpact, wall))
    {
        hit.reset();
    }

    // Puzzle torches are on the same path: one struck before any entity (and any wall) stops the arrow and is lit.
    // Only a frost arrow sees them (CanLightTorches): a musket ball flies through.
    std::array<collision::Capsule, game::TorchPuzzle::kMaxTorches> torchVolumes{};
    std::array<std::uint8_t, game::TorchPuzzle::kMaxTorches> torchIndices{};
    const std::size_t torchCount = game::CanLightTorches(player->classType)
                                       ? m_torches.CollectHitVolumes(torchVolumes, torchIndices)
                                       : 0;
    auto torch = combat::ValidateArrowStatic(player->kin.position, fire.aimDirection,
                                             std::span(torchVolumes.data(), torchCount));
    if (torch && !combat::BeforeWall(torch->timeOfImpact, wall))
    {
        torch.reset();
    }

    // Dartboards: only a musket ball breaks one, and only if it meets the board before anything else.
    if (game::CanHitDarts(player->classType))
    {
        std::array<collision::Capsule, game::DartGallery::kCount> dartVolumes{};
        std::array<std::uint8_t, game::DartGallery::kCount> dartIndices{};
        const std::size_t dartCount = m_darts.CollectHitVolumes(dartVolumes, dartIndices);
        const auto dart = combat::ValidateArrowStatic(player->kin.position, fire.aimDirection,
                                                      std::span(dartVolumes.data(), dartCount));
        if (dart && combat::BeforeWall(dart->timeOfImpact, wall) &&
            (!hit || dart->timeOfImpact < hit->timeOfImpact) && (!torch || dart->timeOfImpact < torch->timeOfImpact))
        {
            const std::uint8_t board = dartIndices[dart->index];
            (void)m_darts.Hit(board);
            auto result = MakeDartState();
            result.shooterId = player->playerId;
            result.inputSeq = fire.inputSeq;
            result.dartIndex = board;
            result.impactPosition = dart->impactPosition;
            result.timeOfImpact = dart->timeOfImpact;
            Broadcast(result);
            std::printf("[Room] player %u broke dartboard %u (%zu/%zu)\n", player->playerId,
                        static_cast<unsigned>(board), m_darts.HitCount(), game::DartGallery::kCount);
            if (m_darts.Cleared() && m_torches.Unlock())
            {
                std::printf("[Room] dart gallery cleared: the gated torches stand\n");
            }
            return;
        }
    }

    if (torch && (!hit || torch->timeOfImpact < hit->timeOfImpact))
    {
        const std::uint8_t index = torchIndices[torch->index];
        auto lit = ::net::MakePacket<::net::S2C_TorchLit>();
        lit.shooterId = player->playerId;
        lit.inputSeq = fire.inputSeq;
        lit.torchIndex = index;
        lit.newlyLit = m_torches.Light(index) ? 1 : 0;
        lit.litMask = m_torches.LitMask();
        lit.impactPosition = torch->impactPosition;
        lit.timeOfImpact = torch->timeOfImpact;
        Broadcast(lit);
        if (lit.newlyLit != 0)
        {
            std::printf("[Room] player %u lit torch %u (%zu/%zu)%s\n", player->playerId,
                        static_cast<unsigned>(index), m_torches.LitCount(), m_torches.TorchCount(),
                        m_torches.Solved() ? ": puzzle solved, the exit is open" : "");
        }
        return;
    }
    if (!hit)
    {
        return; // a miss needs no packet: every client already shows its own predicted arrow flying on
    }

    // The class's own damage on a body (bow / musket), kWeakPointDamage on an exposed weak point (the boss's red orb).
    const std::uint16_t damage = game::RangedDamage(player->classType, hit->weakPoint);
    auto result = ::net::MakePacket<::net::S2C_ArrowHit>();
    result.shooterId = player->playerId;
    result.inputSeq = fire.inputSeq;
    result.targetId = hit->targetId;
    result.damage = damage;
    result.impactPosition = hit->impactPosition;
    result.timeOfImpact = hit->timeOfImpact;
    result.weakPoint = hit->weakPoint ? 1 : 0;
    Broadcast(result);         // first the hit (the shooter stops its arrow at the impact) ...
    if (ApplyDamage(hit->targetId, damage) == game::enemy::DamageResult::Killed) // ... then S2C_EnemyDespawn
    {
        player->kills.Credit(hit->targetId);
    }
}

void GameRoom::HandleKillReport(const Connection& conn, std::span<const std::byte> packet)
{
    RoomPlayer* player = FindPlayer(conn);
    ::net::C2S_KillReport report{};
    if (player == nullptr || !ReadPacket(packet, report))
    {
        return;
    }

    if (!player->kills.Confirm(report.enemyId))
    {
        std::printf("[Room] player %u kill report for enemy %08X rejected "
                    "(not credited to this player, or already reported)\n",
                    player->playerId, report.enemyId);
    }
    else if (report.clientKillCount != player->kills.Kills())
    {
        std::printf("[Room] player %u kill count differs: client %u, room %u (room wins)\n", player->playerId,
                    report.clientKillCount, player->kills.Kills());
    }

    auto count = ::net::MakePacket<::net::S2C_KillCount>();
    count.playerId = player->playerId;
    count.killCount = player->kills.Kills();
    SendTo(conn, count);
}

std::uint32_t GameRoom::KillCount(std::uint32_t playerId) const noexcept
{
    for (const RoomPlayer& player : m_players)
    {
        if (player.active && player.playerId == playerId)
        {
            return player.kills.Kills();
        }
    }
    return 0;
}

std::uint32_t GameRoom::ConfirmedKillReports(std::uint32_t playerId) const noexcept
{
    for (const RoomPlayer& player : m_players)
    {
        if (player.active && player.playerId == playerId)
        {
            return player.kills.Confirmed();
        }
    }
    return 0;
}

std::uint16_t GameRoom::PlayerHp(std::uint32_t playerId) const noexcept
{
    const auto player =
        std::ranges::find_if(m_players, [playerId](const RoomPlayer& p) { return p.active && p.playerId == playerId; });
    return player != m_players.end() ? player->hp : std::uint16_t{0};
}

math::Vec3 GameRoom::PlayerPosition(std::uint32_t playerId) const noexcept
{
    const auto player =
        std::ranges::find_if(m_players, [playerId](const RoomPlayer& p) { return p.active && p.playerId == playerId; });
    return player != m_players.end() ? player->kin.position : math::Vec3{};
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
        const bool sprint = fresh && player.inputSprint;
        Integrate(player.kin, moveX, moveZ, yaw, sprint, player.jumpRequested, dt, game::GetMap(m_map).walls);
        player.jumpRequested = false; // consumed: a press off the ground is dropped, not buffered

        if (fresh)
        {
            player.lastProcessedSeq = player.lastInputSeq;
        }
    }

    TickEnemies(dt);
    TickDarts(dt);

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

    for (const game::enemy::Enemy& e : m_enemies.Slots())
    {
        if (!e.IsAlive())
        {
            continue; // dead enemies were despawned on the client; they come back with S2C_EnemySpawn
        }
        auto state = ::net::MakePacket<::net::S2C_EnemyState>();
        state.enemyId = e.entityId;
        state.serverTick = m_tickIndex;
        state.position = e.position;
        state.yaw = e.yaw;
        state.hp = e.hp;
        state.state = e.state;
        state.attackPhase = e.attackPhase;
        state.attackPhaseTicks = game::enemy::AttackPhaseTicks(e, m_tickIndex);
        state.aimPoint = e.aimPoint;
        Broadcast(state);
    }
}

// ---------------------------------------------------------------------------
// Enemies
// ---------------------------------------------------------------------------
void GameRoom::TickDarts(float dt)
{
    if (!m_darts.Present())
    {
        return;
    }
    for (const RoomPlayer& player : m_players)
    {
        if (player.active && m_darts.TryStart(player.kin.position))
        {
            Broadcast(MakeDartState());
            std::printf("[Room] player %u entered the dart gallery: the boards fly\n", player.playerId);
            break;
        }
    }
    m_darts.Tick(dt);
}

void GameRoom::TickEnemies(float dt)
{
    std::array<game::enemy::PlayerView, kMaxPlayers> players{};
    std::size_t playerCount = 0;
    for (const RoomPlayer& player : m_players)
    {
        if (player.active && player.hp > 0) // a downed player is no longer a target
        {
            players[playerCount++] = {player.playerId, player.kin.position};
        }
    }

    std::array<game::enemy::EnemyEvent, game::enemy::kMaxEventsPerTick> events{};
    const game::enemy::EnemyTickContext ctx{std::span(players.data(), playerCount), m_tickIndex, dt};
    const std::size_t eventCount = m_enemies.Tick(ctx, events);

    for (std::size_t i = 0; i < eventCount; ++i)
    {
        const game::enemy::EnemyEvent& event = events[i];
        switch (event.kind)
        {
        case game::enemy::EnemyEvent::Kind::Respawned:
            if (const game::enemy::Enemy* e = m_enemies.Find(event.enemyId))
            {
                Broadcast(MakeEnemySpawn(*e));
            }
            break;
        case game::enemy::EnemyEvent::Kind::Attack:
            (void)ApplyDamage(event.targetId, event.damage, event.enemyId); // broadcasts S2C_PlayerHit
            break;
        case game::enemy::EnemyEvent::Kind::BoltFired:
            Broadcast(MakeBoltFire(event, m_tickIndex));
            break;
        case game::enemy::EnemyEvent::Kind::BoltHit:
            Broadcast(MakeBoltHit(event)); // first where the ball stopped ...
            if (event.damage > 0)          // ... then the damage, if this kind's bolts deal any yet
            {
                (void)ApplyDamage(event.targetId, event.damage, event.enemyId);
            }
            break;
        }
    }
}

std::size_t GameRoom::CollectTargets(std::span<combat::TargetView> out) const noexcept
{
    std::size_t count = 0;
    for (const RoomPlayer& player : m_players)
    {
        if (player.active && count < out.size())
        {
            out[count++] = {player.playerId, player.kin.position, game::MakeCharacterCapsule(player.kin.position)};
        }
    }
    return count + m_enemies.CollectTargets(out.subspan(count));
}

game::enemy::DamageResult GameRoom::ApplyDamage(std::uint32_t entityId, std::uint16_t damage, std::uint32_t attackerId)
{
    if (!game::IsEnemyId(entityId))
    {
        const auto player = std::ranges::find_if(
            m_players, [entityId](const RoomPlayer& p) { return p.active && p.playerId == entityId; });
        if (player == m_players.end() || player->hp == 0)
        {
            return game::enemy::DamageResult::Ignored;
        }
        player->hp = static_cast<std::uint16_t>(damage < player->hp ? player->hp - damage : 0);
        auto hit = ::net::MakePacket<::net::S2C_PlayerHit>();
        hit.playerId = entityId;
        hit.attackerId = attackerId;
        hit.damage = damage;
        hit.hp = player->hp;
        Broadcast(hit);
        return player->hp == 0 ? game::enemy::DamageResult::Killed : game::enemy::DamageResult::Damaged;
    }
    const game::enemy::DamageResult result = m_enemies.ApplyDamage(entityId, damage, m_tickIndex);
    if (result == game::enemy::DamageResult::Killed)
    {
        auto despawn = ::net::MakePacket<::net::S2C_EnemyDespawn>();
        despawn.enemyId = entityId;
        Broadcast(despawn);
    }
    return result;
}

} // namespace server::room
