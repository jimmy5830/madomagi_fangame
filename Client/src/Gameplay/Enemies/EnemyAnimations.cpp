#include "Gameplay/Enemies/EnemyAnimations.h"

#include <algorithm>
#include <cmath>

namespace client::gameplay
{

namespace
{

// Spreads the slots' clip phases so a pack of identical enemies does not move in lockstep.
[[nodiscard]] float PhaseOffset(std::uint32_t enemyId) noexcept
{
    return static_cast<float>((enemyId * 2654435761u) >> 24) / 256.0f * 1.6f; // [0, idle clip length)
}

} // namespace

EnemyAnimations::Pool* EnemyAnimations::FindPool(EnemyModel model) noexcept
{
    const auto it = std::ranges::find(m_pools, model, &Pool::model);
    return it != m_pools.end() ? &*it : nullptr;
}

const EnemyAnimations::Pool* EnemyAnimations::FindPool(EnemyModel model) const noexcept
{
    const auto it = std::ranges::find(m_pools, model, &Pool::model);
    return it != m_pools.end() ? &*it : nullptr;
}

bool EnemyAnimations::Load(EnemyModel model, const std::filesystem::path& file, std::string_view idleClip,
                           std::string_view walkClip)
{
    Pool* pool = FindPool(model);
    if (pool == nullptr)
    {
        return false;
    }
    pool->loaded = false;
    animation::Animator prototype;
    if (!prototype.Load(file) || !prototype.HasClip(idleClip) || !prototype.HasClip(walkClip))
    {
        return false;
    }
    pool->idleClip = idleClip;
    pool->walkClip = walkClip;
    for (Slot& slot : pool->slots)
    {
        slot = {};
        slot.animator = prototype; // the only allocation: skeleton, clips and palette per slot, up front
    }
    pool->loaded = true;
    return true;
}

bool EnemyAnimations::IsLoaded(EnemyModel model) const noexcept
{
    const Pool* pool = FindPool(model);
    return pool != nullptr && pool->loaded;
}

void EnemyAnimations::Update(std::span<const EnemyBase> enemies, float seconds, float tickSeconds)
{
    const float dt = std::clamp(seconds, 0.0f, 0.1f);
    for (Pool& pool : m_pools)
    {
        if (pool.loaded)
        {
            UpdatePool(pool, enemies, dt, tickSeconds);
        }
    }
}

void EnemyAnimations::UpdatePool(Pool& pool, std::span<const EnemyBase> enemies, float dt, float tickSeconds)
{
    std::array<bool, kSlots> seen{};
    for (const EnemyBase& enemy : enemies)
    {
        if (enemy.Appearance().model != pool.model)
        {
            continue;
        }
        auto slot =
            std::ranges::find_if(pool.slots, [&](const Slot& s) { return s.active && s.enemyId == enemy.Id(); });
        if (slot == pool.slots.end())
        {
            slot = std::ranges::find(pool.slots, false, &Slot::active);
            if (slot == pool.slots.end())
            {
                continue; // more enemies of this model than slots: the extra one is drawn in the bind pose
            }
            slot->active = true;
            slot->enemyId = enemy.Id();
            slot->walking = false;
            slot->animator.Play(pool.idleClip, 0.0f);
            slot->animator.Advance(PhaseOffset(enemy.Id()));
        }
        seen[static_cast<std::size_t>(slot - pool.slots.begin())] = true;
        slot->unseenSeconds = 0.0f;

        // Speed over the last replicated step, with a little hysteresis so a creeping enemy does not flicker.
        const math::Vec3 step = enemy.Position() - enemy.PreviousPosition();
        const float speed = std::sqrt(step.x * step.x + step.z * step.z) / std::max(tickSeconds, 1e-4f);
        const bool walking = slot->walking ? speed > 0.5f * kWalkSpeed : speed > kWalkSpeed;
        if (walking != slot->walking)
        {
            slot->walking = walking;
            slot->animator.Play(walking ? pool.walkClip : pool.idleClip, kFadeSeconds);
        }
        slot->animator.Advance(dt);
        slot->animator.Evaluate();
    }
    for (std::size_t i = 0; i < kSlots; ++i)
    {
        Slot& slot = pool.slots[i];
        if (slot.active && !seen[i] && (slot.unseenSeconds += dt) > kReleaseSeconds)
        {
            slot.active = false; // gone for good; its last palette stayed valid while the dying copy was drawn
        }
    }
}

void EnemyAnimations::Clear() noexcept
{
    for (Pool& pool : m_pools)
    {
        for (Slot& slot : pool.slots)
        {
            slot.active = false;
        }
    }
}

std::span<const DirectX::XMFLOAT4X4> EnemyAnimations::Palette(std::uint32_t enemyId) const noexcept
{
    for (const Pool& pool : m_pools)
    {
        const auto slot =
            std::ranges::find_if(pool.slots, [&](const Slot& s) { return s.active && s.enemyId == enemyId; });
        if (slot != pool.slots.end())
        {
            return slot->animator.Palette();
        }
    }
    return {};
}

} // namespace client::gameplay
