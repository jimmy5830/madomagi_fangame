#include "Gameplay/KillCounter.h"

namespace client::gameplay
{

void KillCounter::OnArrowHit(const net::S2C_ArrowHit& hit) noexcept
{
    Remember(hit.shooterId, hit.targetId);
}

void KillCounter::OnSlashHit(const net::S2C_SlashHit& hit) noexcept
{
    Remember(hit.attackerId, hit.targetId);
}

void KillCounter::Remember(std::uint32_t attackerId, std::uint32_t targetId) noexcept
{
    if (attackerId != m_localPlayerId || !game::IsEnemyId(targetId))
    {
        return; // someone else's attack, or a hit on a player (no kill to count)
    }
    m_recentTargets[m_nextTarget] = targetId;
    m_nextTarget = (m_nextTarget + 1) % kRecentHits;
}

std::optional<net::C2S_KillReport> KillCounter::OnEnemyDespawn(const net::S2C_EnemyDespawn& despawn) noexcept
{
    for (std::uint32_t& target : m_recentTargets)
    {
        if (target != 0 && target == despawn.enemyId)
        {
            target = 0; // one report per kill
            ++m_count;
            auto report = net::MakePacket<net::C2S_KillReport>();
            report.enemyId = despawn.enemyId;
            report.clientKillCount = m_count;
            return report;
        }
    }
    return std::nullopt;
}

void KillCounter::OnKillCount(const net::S2C_KillCount& count) noexcept
{
    if (count.playerId == m_localPlayerId)
    {
        m_count = count.killCount;
    }
}

} // namespace client::gameplay
