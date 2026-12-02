#pragma once

// Per-player monster kill bookkeeping, shared by the server room and the client's offline stand-in.
//
//   room validates an arrow ──▶ the enemy dies ──▶ Credit(enemyId)              (authoritative count)
//   shooter's client sees its kill ──▶ C2S_KillReport(enemyId) ──▶ Confirm(enemyId)
//   room answers with S2C_KillCount(Kills())
//
// The server stays the authority: the count only grows through Credit, i.e. kills the room itself decided.
// A report is accepted only for an enemy credited to this player and not reported yet, so a client can neither
// invent kills nor report one twice; a rejected report just leaves a log line. Fixed size, no allocation.

#include <array>
#include <cstddef>
#include <cstdint>

namespace game
{

class KillLedger
{
public:
    static constexpr std::size_t kPendingReports = 16; // credited kills awaiting their report (oldest overwritten)

    void Credit(std::uint32_t enemyId) noexcept
    {
        ++m_kills;
        m_pending[m_nextPending] = enemyId;
        m_nextPending = (m_nextPending + 1) % kPendingReports;
    }

    // True if `enemyId` was credited to this player and not reported before.
    [[nodiscard]] bool Confirm(std::uint32_t enemyId) noexcept
    {
        if (enemyId == 0)
        {
            return false;
        }
        for (std::uint32_t& pending : m_pending)
        {
            if (pending == enemyId)
            {
                pending = 0;
                ++m_confirmed;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] std::uint32_t Kills() const noexcept { return m_kills; }         // authoritative
    [[nodiscard]] std::uint32_t Confirmed() const noexcept { return m_confirmed; } // reported by the client

private:
    std::array<std::uint32_t, kPendingReports> m_pending{}; // 0 = empty (enemy ids always carry kEnemyIdFlag)
    std::size_t m_nextPending = 0;
    std::uint32_t m_kills = 0;
    std::uint32_t m_confirmed = 0;
};

} // namespace game
