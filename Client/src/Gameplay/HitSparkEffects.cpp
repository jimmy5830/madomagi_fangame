#include "Gameplay/HitSparkEffects.h"

#include "Gameplay/BowRig.h"

#include <DirectXMath.h>

#include <algorithm>
#include <cmath>

namespace client::gameplay
{

using namespace DirectX;

namespace
{

// Timeline (seconds from the impact).
constexpr float kCoreSeconds = 0.15f;
constexpr float kCorePeak = 0.2f; // fraction of the core's life spent popping up
constexpr float kBurstMeshSeconds = 0.30f; // the needle mesh (the slot lives HitSparkEffects::kBurstSeconds)
constexpr float kRingDelay = 0.02f;
constexpr float kRingSeconds = 0.26f;
constexpr float kSpinRate = 4.0f;   // rad/s, burst spin about the flight axis
constexpr float kHotSeconds = 0.08f; // parts start white-hot (tint > 1 saturates toward white) and cool to blue
constexpr float kHotTint = 1.7f;

// Streaks.
constexpr float kGravity = 9.8f;  // m/s^2 (scaled with the effect, so a boss-sized burst arcs as wide)
constexpr float kDrag = 3.5f;     // 1/s
constexpr float kStretch = 0.035f; // s: a streak is as long as the distance it covers in this time
constexpr float kStreakRadius = 0.010f;
constexpr XMFLOAT4 kWhiteBlue{0xE6 / 255.0f, 0xF7 / 255.0f, 1.0f, 1.0f}; // #E6F7FF, as in author_hit_spark.py
constexpr XMFLOAT4 kElectricBlue{0x3F / 255.0f, 0xA9 / 255.0f, 1.0f, 1.0f}; // #3FA9FF

// Musket style (author_musket_spark.py colours). Its sparks fall like struck metal: heavier, less drag, longer.
constexpr float kMusketStarSeconds = 0.14f;
constexpr float kMusketStarPeak = 0.18f; // fraction of the star's life spent popping up
constexpr float kMusketRaysSeconds = 0.20f;
constexpr float kMusketGravity = 14.0f;
constexpr float kMusketDrag = 2.2f;
constexpr float kMusketStretch = 0.045f;
constexpr float kMusketStreakRadius = 0.008f;
constexpr XMFLOAT4 kPaleGold{1.0f, 0xF4 / 255.0f, 0xC2 / 255.0f, 1.0f}; // #FFF4C2
constexpr XMFLOAT4 kGold{1.0f, 0xC8 / 255.0f, 0x3A / 255.0f, 1.0f};     // #FFC83A
constexpr XMFLOAT4 kAmber{1.0f, 0x9F / 255.0f, 0x1C / 255.0f, 1.0f};    // #FF9F1C

[[nodiscard]] float EaseOutCubic(float t) noexcept
{
    t = std::clamp(t, 0.0f, 1.0f);
    const float u = 1.0f - t;
    return 1.0f - u * u * u;
}

[[nodiscard]] XMFLOAT4 Tint(float age) noexcept
{
    const float t = std::clamp(age / kHotSeconds, 0.0f, 1.0f);
    const float k = kHotTint + (1.0f - kHotTint) * t;
    return {k, k, k, 1.0f};
}

} // namespace

float HitSparkScale(game::EnemyArchetypeId archetype) noexcept
{
    constexpr float kRegularRadius = 0.45f; // Grunt's capsule
    return std::clamp(game::GetArchetype(archetype).capsuleRadius / kRegularRadius, 1.0f, 3.0f);
}

float HitSparkEffects::Random01() noexcept
{
    // xorshift32: deterministic, allocation-free, plenty for spark scatter.
    m_rng ^= m_rng << 13;
    m_rng ^= m_rng >> 17;
    m_rng ^= m_rng << 5;
    return static_cast<float>(m_rng >> 8) * (1.0f / 16777216.0f);
}

void HitSparkEffects::Spawn(const math::Vec3& impact, const math::Vec3& flightDirection, float scale,
                            SparkStyle style) noexcept
{
    if (math::LengthSq(flightDirection) < 1e-8f || scale <= 0.0f)
    {
        return;
    }
    // A free slot, or the oldest burst.
    Burst* slot = &m_bursts[0];
    for (Burst& b : m_bursts)
    {
        if (!b.active)
        {
            slot = &b;
            break;
        }
        if (b.age > slot->age)
        {
            slot = &b;
        }
    }

    Burst& burst = *slot;
    burst.active = true;
    burst.age = 0.0f;
    burst.scale = scale;
    burst.roll = Random01() * 2.0f * math::kPi;
    burst.style = style;
    burst.position = impact;
    burst.direction = math::Normalize(flightDirection);
    const bool musket = style == SparkStyle::Musket;
    burst.streakCount = static_cast<std::uint32_t>(
        std::min<float>(static_cast<float>(kStreaksPerBurst), musket ? 18.0f + 8.0f * scale : 14.0f + 6.0f * scale));

    const math::Vec3 back = -burst.direction;
    for (std::uint32_t i = 0; i < burst.streakCount; ++i)
    {
        // Random direction in the unit ball, pushed out of the struck surface (back toward the archer) and up.
        math::Vec3 r{};
        do
        {
            r = {Random01() * 2.0f - 1.0f, Random01() * 2.0f - 1.0f, Random01() * 2.0f - 1.0f};
        } while (math::LengthSq(r) > 1.0f || math::LengthSq(r) < 0.01f);
        r = math::Normalize(r);
        Streak& s = burst.streaks[i];
        s.position = impact;
        if (musket)
        {
            // A wider, faster spray that is thrown up more and then falls: ricochet sparks off struck metal.
            const math::Vec3 velocity = back * (3.0f + 6.0f * Random01()) + r * (3.0f + 5.0f * Random01()) +
                                        math::Vec3{0.0f, 1.5f + 3.5f * Random01(), 0.0f};
            s.velocity = velocity * scale;
            s.life = 0.30f + 0.32f * Random01();
            s.hot = (i % 4) == 0;
            s.deep = (i % 2) == 1;
            continue;
        }
        const math::Vec3 velocity = back * (2.0f + 5.0f * Random01()) + r * (2.0f + 4.5f * Random01()) +
                                    math::Vec3{0.0f, 2.5f * Random01(), 0.0f};
        s.velocity = velocity * scale;
        s.life = 0.22f + 0.23f * Random01();
        s.hot = (i % 3) == 0;
        s.deep = false;
    }
}

void HitSparkEffects::Update(float seconds) noexcept
{
    const float dt = std::clamp(seconds, 0.0f, 0.1f);
    const float frostDrag = std::exp(-kDrag * dt);
    const float musketDrag = std::exp(-kMusketDrag * dt);
    for (Burst& burst : m_bursts)
    {
        if (!burst.active)
        {
            continue;
        }
        burst.age += dt;
        if (burst.age >= kBurstSeconds)
        {
            burst.active = false;
            continue;
        }
        const bool musket = burst.style == SparkStyle::Musket;
        const float drag = musket ? musketDrag : frostDrag;
        const float gravity = musket ? kMusketGravity : kGravity;
        for (std::uint32_t i = 0; i < burst.streakCount; ++i)
        {
            Streak& s = burst.streaks[i];
            s.velocity = s.velocity * drag;
            s.velocity.y -= gravity * burst.scale * dt;
            s.position += s.velocity * dt;
        }
    }
}

void HitSparkEffects::Clear() noexcept
{
    for (Burst& burst : m_bursts)
    {
        burst.active = false;
    }
}

std::size_t HitSparkEffects::ActiveBursts() const noexcept
{
    return static_cast<std::size_t>(std::ranges::count(m_bursts, true, &Burst::active));
}

void HitSparkEffects::AppendDraws(const renderer::SceneRenderer& scene, std::vector<renderer::DrawItem>& out) const
{
    using renderer::MeshId;
    for (const Burst& burst : m_bursts)
    {
        if (!burst.active)
        {
            continue;
        }
        // Local +Z = the flight direction, as authored (the needles spray toward local -Z).
        const XMMATRIX basis =
            ArrowWorld(XMVectorSet(burst.position.x, burst.position.y, burst.position.z, 1.0f),
                       XMVectorSet(burst.direction.x, burst.direction.y, burst.direction.z, 0.0f));
        const XMFLOAT4 tint = Tint(burst.age);
        const float s = burst.scale;

        if (burst.style == SparkStyle::Musket)
        {
            if (scene.HasModel(MeshId::MusketSparkStar) && burst.age < kMusketStarSeconds)
            {
                const float u = burst.age / kMusketStarSeconds;
                const float size = 1.4f * s *
                                   (u < kMusketStarPeak ? u / kMusketStarPeak
                                                        : 1.0f - (u - kMusketStarPeak) / (1.0f - kMusketStarPeak));
                renderer::DrawItem item{MeshId::MusketSparkStar, {}, tint};
                XMStoreFloat4x4(&item.world, XMMatrixScaling(size, size, size) *
                                                 XMMatrixRotationZ(burst.roll + 0.25f * math::kPi * u) * basis);
                out.push_back(item);
            }
            if (scene.HasModel(MeshId::MusketSparkRays) && burst.age < kMusketRaysSeconds)
            {
                const float u = burst.age / kMusketRaysSeconds;
                const float radius = (0.4f + 1.3f * EaseOutCubic(u)) * s; // the fan lies in local XY, round +Z
                renderer::DrawItem item{MeshId::MusketSparkRays, {}, tint};
                XMStoreFloat4x4(&item.world,
                                XMMatrixScaling(radius, radius, s) * XMMatrixRotationZ(-burst.roll) * basis);
                out.push_back(item);
            }
            continue;
        }

        if (scene.HasModel(MeshId::HitSparkCore) && burst.age < kCoreSeconds)
        {
            const float u = burst.age / kCoreSeconds;
            const float size = 1.6f * (u < kCorePeak ? u / kCorePeak : 1.0f - (u - kCorePeak) / (1.0f - kCorePeak));
            renderer::DrawItem item{MeshId::HitSparkCore, {}, tint};
            XMStoreFloat4x4(&item.world, XMMatrixScaling(size * s, size * s, size * s) *
                                             XMMatrixRotationZ(burst.roll + 9.0f * burst.age) * basis);
            out.push_back(item);
        }
        if (scene.HasModel(MeshId::HitSparkBurst) && burst.age < kBurstMeshSeconds)
        {
            const float u = burst.age / kBurstMeshSeconds;
            const float grow = 0.3f + 0.9f * EaseOutCubic(u / 0.45f);
            const float collapse = u < 0.55f ? 1.0f : 1.0f - ((u - 0.55f) / 0.45f) * ((u - 0.55f) / 0.45f);
            const float size = grow * collapse * s;
            renderer::DrawItem item{MeshId::HitSparkBurst, {}, tint};
            XMStoreFloat4x4(&item.world, XMMatrixScaling(size, size, size) *
                                             XMMatrixRotationZ(burst.roll + kSpinRate * burst.age) * basis);
            out.push_back(item);
        }
        const float ringAge = burst.age - kRingDelay;
        if (scene.HasModel(MeshId::HitSparkRing) && ringAge > 0.0f && ringAge < kRingSeconds)
        {
            const float u = ringAge / kRingSeconds;
            const float radius = (0.5f + 2.3f * EaseOutCubic(u)) * s;
            const float thickness = (1.0f - u) * s;
            renderer::DrawItem item{MeshId::HitSparkRing, {}, Tint(ringAge)};
            XMStoreFloat4x4(&item.world,
                            XMMatrixScaling(radius, radius, thickness) * XMMatrixRotationZ(burst.roll) * basis);
            out.push_back(item);
        }
    }
}

void HitSparkEffects::AppendBeams(std::span<renderer::Beam> out, std::size_t& count) const noexcept
{
    for (const Burst& burst : m_bursts)
    {
        if (!burst.active)
        {
            continue;
        }
        for (std::uint32_t i = 0; i < burst.streakCount && count < out.size(); ++i)
        {
            const Streak& s = burst.streaks[i];
            if (burst.age >= s.life)
            {
                continue;
            }
            const float left = 1.0f - burst.age / s.life;
            const bool musket = burst.style == SparkStyle::Musket;
            const math::Vec3 tail = s.position - s.velocity * (musket ? kMusketStretch : kStretch);
            renderer::Beam beam{};
            beam.a = {s.position.x, s.position.y, s.position.z};
            beam.b = {tail.x, tail.y, tail.z};
            const bool hot = s.hot || burst.age < kHotSeconds;
            if (musket)
            {
                beam.radius = (0.0025f + kMusketStreakRadius * left) * burst.scale;
                beam.color = hot ? kPaleGold : s.deep ? kAmber : kGold;
            }
            else
            {
                beam.radius = (0.003f + kStreakRadius * left) * burst.scale;
                beam.color = hot ? kWhiteBlue : kElectricBlue;
            }
            beam.emissive = 1.0f;
            out[count++] = beam;
        }
    }
}

} // namespace client::gameplay
