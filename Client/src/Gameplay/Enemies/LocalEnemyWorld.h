#pragma once

// Offline stand-in for the server room's enemies, used until the client has a network worker.
// It owns the SAME fixed pool, FSM and hit validation as the server (game::enemy::EnemyPool, combat::ValidateArrow)
// and feeds the result through the real replication path: S2C_EnemySpawn / S2C_EnemyState / S2C_EnemyDespawn
// into the EnemyBase views the renderer reads. When the client is networked, this class is dropped and the same
// three On* handlers are fed by packets from the room instead.

#include "Common/Game/CombatClass.h"
#include "Common/Game/EnemyPool.h"
#include "Common/Game/KillLedger.h"
#include "Common/Game/Map.h"
#include "Common/Game/DartGallery.h"
#include "Common/Game/TorchPuzzle.h"
#include "Common/Net/Packets.h"
#include "Gameplay/Enemies/EnemyBase.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace client::gameplay
{

// Fixed-capacity list of one packet type the room would send on a tick (no allocation).
template <typename T, std::size_t N>
class PacketBatch
{
public:
    void Push(const T& packet) noexcept
    {
        if (m_count < N)
        {
            m_items[m_count++] = packet;
        }
    }
    [[nodiscard]] std::span<const T> View() const noexcept { return std::span(m_items.data(), m_count); }

private:
    std::array<T, N> m_items{};
    std::size_t m_count = 0;
};

// What the room would send on one enemy tick, besides the spawn / state / despawn packets the views already took.
struct EnemyTickPackets
{
    PacketBatch<net::S2C_PlayerHit, game::enemy::kMaxEventsPerTick> playerHits;
    PacketBatch<net::S2C_EnemyBoltFire, game::enemy::kMaxEnemies> boltFires;
    PacketBatch<net::S2C_EnemyBoltHit, game::enemy::kMaxBolts> boltHits;
};

// The room's answer to one C2S_FireArrow, as the packets it would send.
struct ArrowOutcome
{
    std::optional<net::S2C_ArrowHit> hit;
    std::optional<net::S2C_TorchLit> torch; // the arrow struck a puzzle torch first (then `hit` is empty)
    std::optional<net::S2C_DartGallery> dart; // a musket ball broke a dartboard first (then the others are empty)
    std::optional<net::S2C_EnemyDespawn> despawn; // the hit killed the enemy
    // Presentation only (what the client already knew about the target, not part of the packets): the struck
    // enemy's kind (sizes the hit spark), and on a kill its last view, so it can stay drawn until the predicted
    // arrow visibly reaches it.
    game::EnemyArchetypeId targetArchetype = game::EnemyArchetypeId::Grunt;
    std::optional<EnemyBase> killedView;
};

// The room's answer to one C2S_SwordSlash: one S2C_SlashHit per enemy the swing touched, and the despawn of each
// one it killed. Presentation extras as in ArrowOutcome: the struck enemy's kind (sizes the hit spark).
struct SlashStrike
{
    net::S2C_SlashHit hit{};
    game::EnemyArchetypeId targetArchetype = game::EnemyArchetypeId::Grunt;
    std::optional<net::S2C_EnemyDespawn> despawn;
};
using SlashOutcome = PacketBatch<SlashStrike, game::enemy::kMaxEnemies>;

class LocalEnemyWorld
{
public:
    static constexpr std::uint32_t kLocalPlayerId = 1; // what the room would assign the first player

    // Spawns `map`'s enemy table exactly like GameRoom does (same ids, same S2C_EnemySpawn path).
    explicit LocalEnemyWorld(game::MapId map = game::kDefaultMap);

    // Unloads every enemy and spawns `map`'s table, as a room loading that map would. Ids keep counting up
    // (EnemyPool::Clear), so kills credited on the previous map can never match a new enemy. The player enters
    // with full health.
    void LoadMap(game::MapId map);

    // One fixed tick. With `chaseEnabled` false (or the player down at 0 hp) the player is hidden from the AI, so
    // enemies drop their target and walk back to their spawn point (and bolts fly through the hidden player).
    // Enemy attacks that land are applied to the player's hp (the room's authority) and written to `out` as the
    // S2C_PlayerHit packets the room would send, with the ranged enemies' S2C_EnemyBoltFire / S2C_EnemyBoltHit.
    void Tick(const math::Vec3& playerFeet, bool chaseEnabled, std::uint32_t tick, float dt,
              EnemyTickPackets& out) noexcept;

    // The local player's hp as the room holds it (game::PlayerTuning::kMaxHp on entering a map).
    [[nodiscard]] std::uint16_t PlayerHp() const noexcept { return m_playerHp; }

    // What the room does with a C2S_FireArrow (GameRoom::HandleFireArrow): validates the shot from the shooter's
    // feet with the shared combat::ValidateArrow, kills the first enemy on the path and credits the kill to the
    // shooter's KillLedger; a puzzle torch struck before any enemy stops a frost arrow and is lit instead, and a musket
    // ball (`shooterClass` MusketGunner) breaks a dartboard it meets first. Returns the packets the room would
    // broadcast; the despawn is already applied to the views.
    [[nodiscard]] ArrowOutcome FireArrow(const net::C2S_FireArrow& packet, const math::Vec3& shooterFeet,
                                         game::ClassType shooterClass, std::uint32_t tick) noexcept;

    // What the room would do with a C2S_SwordSlash: rebuilds the swing from the attacker's feet and the packet's yaw
    // with the shared combat::ValidateSlash (OBB sweep), deals LightningSwordsmanTuning::kSlashDamage to every enemy
    // it touches and credits kills like FireArrow. No chain lightning yet. Despawns are already applied to the views.
    [[nodiscard]] SlashOutcome SwordSlash(const net::C2S_SwordSlash& packet, const math::Vec3& attackerFeet,
                                          std::uint32_t tick) noexcept;

    // What the room does with a C2S_KillReport (GameRoom::HandleKillReport): checks it against the ledger and
    // answers with the authoritative count.
    [[nodiscard]] net::S2C_KillCount ReportKill(const net::C2S_KillReport& packet) noexcept;

    [[nodiscard]] std::span<const EnemyBase> Enemies() const noexcept { return m_views; }
    // The map's torch puzzle as the room holds it (GameRoom::Torches).
    [[nodiscard]] const game::TorchPuzzle& Torches() const noexcept { return m_torches; }
    // Offline test shortcut (F9): lights torch `index` as an arrow would. True if it was not burning yet.
    bool DebugLightTorch(std::size_t index) noexcept { return m_torches.Light(index); }
    // The map's dart gallery as the room holds it (GameRoom::Darts): Tick starts it when the player steps in.
    [[nodiscard]] const game::DartGallery& Darts() const noexcept { return m_darts; }
    // Offline test shortcut (F9): every board broken at once, the gated torches up. True if it changed anything.
    bool DebugClearDarts() noexcept;

private:
    // GameRoom::ApplyDamage for the local player: hp down, and the S2C_PlayerHit it would broadcast.
    void DamagePlayer(const game::enemy::EnemyEvent& event, EnemyTickPackets& out) noexcept;

    // Client replication handlers (the network worker will call these with received packets).
    void OnEnemySpawn(const net::S2C_EnemySpawn& packet);
    void OnEnemyState(const net::S2C_EnemyState& packet) noexcept;
    void OnEnemyDespawn(const net::S2C_EnemyDespawn& packet) noexcept;

    game::enemy::EnemyPool m_pool; // authority (offline)
    game::KillLedger m_kills;      // the local player's credited kills (the room keeps one per player)
    game::TorchPuzzle m_torches;   // the map's puzzle torches (authority, offline)
    game::DartGallery m_darts;     // the map's dart gallery gimmick (authority, offline)
    game::MapId m_map = game::MapId::Test; // its walls stop arrows (combat::ValidateArrowWalls)
    std::uint16_t m_playerHp = game::PlayerTuning::kMaxHp; // RoomPlayer::hp of the local player
    std::vector<EnemyBase> m_views; // what the renderer reads; capacity reserved once, never grows past it
};

} // namespace client::gameplay
