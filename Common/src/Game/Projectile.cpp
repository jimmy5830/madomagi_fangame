#include "Common/Game/Projectile.h"

#include <algorithm>

namespace game
{

float DistanceToGround(const math::Vec3& origin, const math::Vec3& direction, float maxDistance) noexcept
{
    if (direction.y >= 0.0f || origin.y <= 0.0f)
    {
        return maxDistance;
    }
    return std::min(maxDistance, origin.y / -direction.y);
}

Projectile* ProjectilePool::Fire(std::uint32_t ownerId, std::uint32_t sequence, const math::Vec3& origin,
                                 const math::Vec3& direction, float speed, float maxRange) noexcept
{
    const math::Vec3 dir = math::Normalize(direction);
    if (math::LengthSq(dir) < 0.5f || speed <= 0.0f || maxRange <= 0.0f)
    {
        return nullptr;
    }

    for (Projectile& slot : m_slots)
    {
        if (slot.active)
        {
            continue;
        }
        const float groundDistance = DistanceToGround(origin, dir, maxRange);
        slot = Projectile{};
        slot.active = true;
        slot.ownerId = ownerId;
        slot.sequence = sequence;
        slot.origin = origin;
        slot.direction = dir;
        slot.speed = speed;
        slot.endDistance = groundDistance;
        slot.end = groundDistance < maxRange ? ProjectileEnd::Ground : ProjectileEnd::Range;
        slot.position = origin;
        slot.previousPosition = origin;
        return &slot;
    }
    return nullptr; // every arrow is still in flight: the shot is dropped
}

bool ProjectilePool::SetImpact(std::uint32_t ownerId, std::uint32_t sequence, float distance) noexcept
{
    Projectile* p = Find(ownerId, sequence);
    if (p == nullptr || p->stopped || distance > p->endDistance)
    {
        return false;
    }
    // The arrow may already be past a very close impact (it was predicted before the hit was known): it then stops
    // where it is instead of jumping back.
    p->endDistance = std::max(distance, std::min(p->travelled, p->endDistance));
    p->end = ProjectileEnd::Hit;
    return true;
}

std::size_t ProjectilePool::Tick(float dt, std::span<ProjectileImpact> impacts) noexcept
{
    std::size_t impactCount = 0;
    for (Projectile& p : m_slots)
    {
        if (!p.active)
        {
            continue;
        }
        p.previousPosition = p.position;

        if (p.stopped)
        {
            p.lingerSeconds -= dt;
            p.active = p.lingerSeconds > 0.0f;
            continue;
        }

        p.travelled = std::min(p.travelled + p.speed * dt, p.endDistance);
        p.position = p.origin + p.direction * p.travelled;
        if (p.travelled >= p.endDistance)
        {
            // Every end is drawn on this tick; range and ground ends are removed on the next one, hits linger.
            p.stopped = true;
            p.lingerSeconds = p.end == ProjectileEnd::Hit ? kHitLingerSeconds : 0.0f;
            if (p.end == ProjectileEnd::Hit && impactCount < impacts.size())
            {
                impacts[impactCount++] = {p.ownerId, p.sequence, p.position, p.direction};
            }
        }
    }
    return impactCount;
}

Projectile* ProjectilePool::Find(std::uint32_t ownerId, std::uint32_t sequence) noexcept
{
    for (Projectile& p : m_slots)
    {
        if (p.active && p.ownerId == ownerId && p.sequence == sequence)
        {
            return &p;
        }
    }
    return nullptr;
}

std::size_t ProjectilePool::ActiveCount() const noexcept
{
    return static_cast<std::size_t>(std::ranges::count(m_slots, true, &Projectile::active));
}

} // namespace game
