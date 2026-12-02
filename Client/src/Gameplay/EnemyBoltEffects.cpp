#include "Gameplay/EnemyBoltEffects.h"

#include "Common/Game/EnemyBolt.h"

#include <DirectXMath.h>

#include <algorithm>
#include <cmath>

namespace client::gameplay
{

using namespace DirectX;
using Tuning = game::EnemyBoltTuning;

namespace
{

constexpr float kSpinPerMetre = 2.5f;  // rad: the ball rolls as it flies
constexpr float kPopGrowth = 1.2f;     // a hit ball swells to ~1.6x before it collapses
constexpr float kHotTint = 1.4f;       // > 1 pushes the emissive yellow toward white-hot
constexpr XMFLOAT4 kFallbackYellow{1.0f, 0.86f, 0.2f, 1.0f}; // the sphere stand-in without EnemyBolt.sgm

} // namespace

void EnemyBoltEffects::OnFire(const net::S2C_EnemyBoltFire& packet) noexcept
{
    (void)m_bolts.Fire(packet.enemyId, packet.sequence, packet.origin, packet.direction, Tuning::kSpeed,
                       Tuning::kMaxRange);
}

void EnemyBoltEffects::OnHit(const net::S2C_EnemyBoltHit& packet) noexcept
{
    (void)m_bolts.SetImpact(packet.enemyId, packet.sequence, packet.distance);
}

std::size_t EnemyBoltEffects::Tick(float dt, std::span<game::ProjectileImpact> impacts) noexcept
{
    return m_bolts.Tick(dt, impacts);
}

void EnemyBoltEffects::AppendDraws(const renderer::SceneRenderer& scene, float alpha,
                                   std::vector<renderer::DrawItem>& out) const
{
    const bool model = scene.HasModel(renderer::MeshId::EnemyBolt);
    for (const game::Projectile& bolt : m_bolts.Slots())
    {
        if (!bolt.active)
        {
            continue;
        }
        float size = Tuning::kRadius;
        if (bolt.stopped)
        {
            if (bolt.end != game::ProjectileEnd::Hit)
            {
                continue; // a miss is gone at its range or the ground
            }
            const float u = 1.0f - std::clamp(bolt.lingerSeconds / game::ProjectilePool::kHitLingerSeconds, 0.0f, 1.0f);
            size *= (1.0f + kPopGrowth * u) * (1.0f - u * u); // pop, then collapse
        }
        const math::Vec3 p = bolt.previousPosition + (bolt.position - bolt.previousPosition) * alpha;
        const float travelled = std::max(0.0f, math::Dot(p - bolt.origin, bolt.direction));
        const float scale = model ? size / kAuthoredCoreRadius : size;
        renderer::DrawItem item{model ? renderer::MeshId::EnemyBolt : renderer::MeshId::Sphere, {},
                                model ? XMFLOAT4{kHotTint, kHotTint, kHotTint, 1.0f} : kFallbackYellow};
        XMStoreFloat4x4(&item.world, XMMatrixScaling(scale, scale, scale) *
                                         XMMatrixRotationRollPitchYaw(travelled * kSpinPerMetre, travelled * 0.7f, 0.0f) *
                                         XMMatrixTranslation(p.x, p.y, p.z));
        out.push_back(item);
    }
}

} // namespace client::gameplay
