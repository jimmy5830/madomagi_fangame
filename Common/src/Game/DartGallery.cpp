#include "Common/Game/DartGallery.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace game
{

math::Vec3 DartFacing(const DartGallerySpot& gallery) noexcept
{
    return {std::sin(gallery.yaw), 0.0f, std::cos(gallery.yaw)};
}

math::Vec3 DartPositionAt(const DartGallerySpot& gallery, std::size_t index, float seconds) noexcept
{
    using T = DartTuning;
    index = std::min(index, T::kCount - 1);
    const math::Vec3 facing = DartFacing(gallery);
    const math::Vec3 across{facing.z, 0.0f, -facing.x};
    const float angle = T::kSpeed[index] * seconds + T::kPhase[index];
    const float x = T::kAmplitude[index] * std::sin(angle);
    const float y = T::kHeight[index] + T::kBob[index] * std::sin(1.7f * angle);
    // Depth runs away from the door: against the facing.
    return gallery.centre + across * x - facing * T::kDepth[index] + math::Vec3{0.0f, y, 0.0f};
}

void DartGallery::Load(std::span<const DartGallerySpot> galleries) noexcept
{
    m_spot = galleries.empty() ? DartGallerySpot{} : galleries.front();
    m_state = galleries.empty() ? State::Absent : State::Waiting;
    m_seconds = 0.0f;
    m_hit = 0;
}

bool DartGallery::TryStart(const math::Vec3& feet) noexcept
{
    if (m_state != State::Waiting || !InGallery(m_spot, feet))
    {
        return false;
    }
    m_state = State::Running;
    m_seconds = 0.0f;
    m_hit = 0;
    return true;
}

void DartGallery::Tick(float dt) noexcept
{
    if (m_state == State::Running)
    {
        m_seconds += dt;
    }
}

bool DartGallery::Hit(std::size_t index) noexcept
{
    if (m_state != State::Running || index >= kCount || IsHit(index))
    {
        return false;
    }
    m_hit = static_cast<std::uint8_t>(m_hit | (1u << index));
    if (m_hit == kAllMask)
    {
        m_state = State::Cleared;
    }
    return true;
}

void DartGallery::Adopt(State state, std::uint8_t hitMask, float seconds) noexcept
{
    if (m_state == State::Absent)
    {
        return; // this map has no gallery: a stray packet changes nothing
    }
    m_state = state == State::Absent ? State::Waiting : state;
    m_hit = static_cast<std::uint8_t>(hitMask & kAllMask);
    m_seconds = std::isfinite(seconds) ? std::max(seconds, 0.0f) : 0.0f;
}

std::size_t DartGallery::CollectHitVolumes(std::span<collision::Capsule> out,
                                           std::span<std::uint8_t> indices) const noexcept
{
    std::size_t count = 0;
    if (m_state != State::Running)
    {
        return 0;
    }
    for (std::size_t i = 0; i < kCount && count < out.size(); ++i)
    {
        if (IsHit(i))
        {
            continue;
        }
        if (count < indices.size())
        {
            indices[count] = static_cast<std::uint8_t>(i);
        }
        out[count++] = DartHitVolume(Position(i));
    }
    return count;
}

std::size_t DartGallery::HitCount() const noexcept
{
    return static_cast<std::size_t>(std::popcount(m_hit));
}

} // namespace game
