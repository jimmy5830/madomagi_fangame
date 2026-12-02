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
}

bool TorchPuzzle::Light(std::size_t index) noexcept
{
    if (index >= m_count || IsLit(index))
    {
        return false;
    }
    m_lit = static_cast<std::uint8_t>(m_lit | (1u << index));
    return true;
}

void TorchPuzzle::SetLitMask(std::uint8_t mask) noexcept
{
    m_lit = static_cast<std::uint8_t>(mask & AllMask());
}

std::size_t TorchPuzzle::CollectHitVolumes(std::span<collision::Capsule> out) const noexcept
{
    const std::size_t count = std::min(out.size(), m_count);
    for (std::size_t i = 0; i < count; ++i)
    {
        out[i] = TorchHitVolume(m_spots[i]);
    }
    return count;
}

std::size_t TorchPuzzle::LitCount() const noexcept
{
    return static_cast<std::size_t>(std::popcount(m_lit));
}

} // namespace game
