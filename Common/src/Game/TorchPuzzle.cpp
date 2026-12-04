#include "Common/Game/TorchPuzzle.h"

#include <algorithm>
#include <bit>

namespace game
{

void TorchPuzzle::Load(std::span<const TorchSpot> torches) noexcept
{
    m_count = std::min(torches.size(), kMaxTorches);
    std::copy_n(torches.begin(), m_count, m_spots.begin());
    m_lit = 0;
    m_gated = 0;
    for (std::size_t i = 0; i < m_count; ++i)
    {
        if (m_spots[i].gated != 0)
        {
            m_gated = static_cast<std::uint8_t>(m_gated | (1u << i));
        }
    }
    m_unlocked = false;
}

bool TorchPuzzle::Unlock() noexcept
{
    const bool first = !m_unlocked;
    m_unlocked = true;
    return first;
}

bool TorchPuzzle::Light(std::size_t index) noexcept
{
    if (!IsPresent(index) || IsLit(index))
    {
        return false;
    }
    m_lit = static_cast<std::uint8_t>(m_lit | (1u << index));
    return true;
}

void TorchPuzzle::SetLitMask(std::uint8_t mask) noexcept
{
    const std::uint8_t absent = m_unlocked ? 0u : m_gated;
    m_lit = static_cast<std::uint8_t>(mask & AllMask() & ~absent);
}

std::size_t TorchPuzzle::CollectHitVolumes(std::span<collision::Capsule> out,
                                           std::span<std::uint8_t> indices) const noexcept
{
    std::size_t count = 0;
    for (std::size_t i = 0; i < m_count && count < out.size(); ++i)
    {
        if (!IsPresent(i))
        {
            continue;
        }
        if (count < indices.size())
        {
            indices[count] = static_cast<std::uint8_t>(i);
        }
        out[count++] = TorchHitVolume(m_spots[i]);
    }
    return count;
}

std::size_t TorchPuzzle::LitCount() const noexcept
{
    return static_cast<std::size_t>(std::popcount(m_lit));
}

} // namespace game
