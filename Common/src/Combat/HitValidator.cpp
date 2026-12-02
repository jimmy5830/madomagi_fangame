#include "Common/Combat/HitValidator.h"

#include "Common/Collision/Intersect.h"
#include "Common/Game/CombatClass.h"

#include <algorithm>

namespace combat
{

using game::CharacterBounds;
using game::FrostArcherTuning;
using game::LightningSwordsmanTuning;
using math::Vec3;

namespace
{

[[nodiscard]] const TargetView* FindTarget(std::span<const TargetView> targets, std::uint32_t id) noexcept
{
    const auto it = std::ranges::find(targets, id, &TargetView::entityId);
    return it != targets.end() ? &*it : nullptr;
}

[[nodiscard]] bool Contains(std::span<const std::uint32_t> ids, std::uint32_t id) noexcept
{
    return std::ranges::find(ids, id) != ids.end();
}

} // namespace

std::optional<ArrowHit> ValidateArrow(std::uint32_t shooterId, const Vec3& shooterFeet, const Vec3& aimDirection,
                                      std::span<const TargetView> targets) noexcept
{
    const Vec3 dir = math::Normalize(aimDirection);
    if (math::LengthSq(dir) < 0.5f)
    {
        return std::nullopt; // malformed aim vector from client
    }

    const Vec3 muzzle = shooterFeet + Vec3{0.0f, CharacterBounds::kAttackHeight, 0.0f};
    const collision::Segment path{muzzle, muzzle + dir * FrostArcherTuning::kMaxRange};

    std::optional<ArrowHit> best;
    for (const TargetView& target : targets)
    {
        if (target.entityId == shooterId)
        {
            continue;
        }

        collision::SweepHit hit{};
        if (target.hasWeakPoint &&
            collision::SweptSphereVsCapsule(path, FrostArcherTuning::kArrowRadius, target.weakPoint, hit) &&
            (!best || hit.t < best->timeOfImpact))
        {
            best = ArrowHit{target.entityId, hit.t, hit.position, true};
        }
        if (collision::SweptSphereVsCapsule(path, FrostArcherTuning::kArrowRadius, target.bounds, hit) &&
            (!best || hit.t < best->timeOfImpact))
        {
            best = ArrowHit{target.entityId, hit.t, hit.position, false};
        }
    }
    return best;
}

std::optional<StaticArrowHit> ValidateArrowStatic(const Vec3& shooterFeet, const Vec3& aimDirection,
                                                  std::span<const collision::Capsule> volumes) noexcept
{
    const Vec3 dir = math::Normalize(aimDirection);
    if (math::LengthSq(dir) < 0.5f)
    {
        return std::nullopt;
    }
    const Vec3 muzzle = shooterFeet + Vec3{0.0f, CharacterBounds::kAttackHeight, 0.0f};
    const collision::Segment path{muzzle, muzzle + dir * FrostArcherTuning::kMaxRange};

    std::optional<StaticArrowHit> best;
    for (std::size_t i = 0; i < volumes.size(); ++i)
    {
        collision::SweepHit hit{};
        if (collision::SweptSphereVsCapsule(path, FrostArcherTuning::kArrowRadius, volumes[i], hit) &&
            (!best || hit.t < best->timeOfImpact))
        {
            best = StaticArrowHit{i, hit.t, hit.position};
        }
    }
    return best;
}

std::optional<StaticArrowHit> ValidateArrowWalls(const Vec3& shooterFeet, const Vec3& aimDirection,
                                                 std::span<const game::WallBox> walls) noexcept
{
    const Vec3 dir = math::Normalize(aimDirection);
    if (math::LengthSq(dir) < 0.5f)
    {
        return std::nullopt;
    }
    const Vec3 muzzle = shooterFeet + Vec3{0.0f, CharacterBounds::kAttackHeight, 0.0f};
    const collision::Segment path{muzzle, muzzle + dir * FrostArcherTuning::kMaxRange};

    std::optional<StaticArrowHit> best;
    for (std::size_t i = 0; i < walls.size(); ++i)
    {
        collision::SweepHit hit{};
        if (collision::SweptSphereVsAabb(path, FrostArcherTuning::kArrowRadius, walls[i].min, walls[i].max, hit) &&
            (!best || hit.t < best->timeOfImpact))
        {
            best = StaticArrowHit{i, hit.t, hit.position};
        }
    }
    return best;
}

std::size_t ValidateSlash(std::uint32_t attackerId, const Vec3& attackerFeet, float swingYaw,
                          std::span<const TargetView> targets, std::span<std::uint32_t> outHitIds) noexcept
{
    using T = LightningSwordsmanTuning;

    const Vec3 pivot = attackerFeet + Vec3{0.0f, CharacterBounds::kAttackHeight, 0.0f};
    std::size_t count = 0;

    for (std::uint32_t step = 0; step < T::kSlashSweepSteps; ++step)
    {
        const float alpha = static_cast<float>(step) / static_cast<float>(T::kSlashSweepSteps - 1);
        const float yaw = swingYaw - T::kSlashArcHalfAngle + 2.0f * T::kSlashArcHalfAngle * alpha;

        const math::Quat rotation = math::Quat::FromYaw(yaw);
        const Vec3 center = pivot + math::Rotate(rotation, {0.0f, 0.0f, T::kSlashForwardOffset});
        const collision::Obb slash = collision::Obb::FromRotation(center, T::kSlashHalfExtents, rotation);

        for (const TargetView& target : targets)
        {
            if (count == outHitIds.size())
            {
                return count;
            }
            if (target.entityId == attackerId || Contains(outHitIds.first(count), target.entityId))
            {
                continue;
            }
            if (collision::ObbVsCapsule(slash, target.bounds))
            {
                outHitIds[count++] = target.entityId;
            }
        }
    }
    return count;
}

std::size_t ResolveChainLightning(std::uint32_t attackerId, std::uint32_t originTargetId,
                                  std::span<const TargetView> targets, std::span<std::uint32_t> outChainIds) noexcept
{
    using T = LightningSwordsmanTuning;

    const std::size_t limit = std::min<std::size_t>(outChainIds.size(), T::kMaxChainTargets);
    const TargetView* current = FindTarget(targets, originTargetId);
    std::size_t count = 0;

    while (current != nullptr && count < limit)
    {
        const collision::Sphere query{current->position, T::kChainRadius};
        const TargetView* next = nullptr;
        float bestDistSq = T::kChainRadius * T::kChainRadius;

        for (const TargetView& candidate : targets)
        {
            if (candidate.entityId == attackerId || candidate.entityId == originTargetId ||
                Contains(outChainIds.first(count), candidate.entityId) ||
                !collision::SphereVsCapsule(query, candidate.bounds))
            {
                continue;
            }

            const float distSq = math::LengthSq(candidate.position - current->position);
            if (next == nullptr || distSq < bestDistSq)
            {
                next = &candidate;
                bestDistSq = distSq;
            }
        }

        if (next != nullptr)
        {
            outChainIds[count++] = next->entityId;
        }
        current = next;
    }
    return count;
}

} // namespace combat
