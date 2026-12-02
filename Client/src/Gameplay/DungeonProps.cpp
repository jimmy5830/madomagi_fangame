#include "Gameplay/DungeonProps.h"

#include "Common/Game/Portal.h"

#include <DirectXMath.h>

#include <algorithm>
#include <cmath>

namespace client::gameplay
{

using namespace DirectX;
using game::TorchTuning;
using renderer::DrawItem;
using renderer::MeshId;

namespace
{

constexpr XMFLOAT4 kWhite{1.0f, 1.0f, 1.0f, 1.0f};
constexpr XMFLOAT4 kFallbackStone{0.43f, 0.42f, 0.45f, 1.0f}; // cube stand-ins without the cooked models
constexpr XMFLOAT4 kFallbackFlame{0.36f, 0.85f, 1.0f, 1.0f};
constexpr XMFLOAT4 kEmberColor{0.45f, 0.88f, 1.0f, 1.0f};
constexpr float kFlareOvershoot = 2.2f;   // easeOutBack: the flame bursts to ~1.3x before settling
constexpr float kFlareHeat = 1.2f;       // extra emissive tint at the start of the flare (white-hot)
constexpr float kIgniteSparkScale = 1.3f; // the ring of a 2.0 burst spans the whole room
constexpr float kGlowSealed = 0.18f;     // pad and veil while the stair is sealed: barely lit
constexpr float kGlowRampSeconds = 0.6f; // ... then up to full and pulsing
constexpr float kSealFlash = 2.5f;
constexpr float kPortalVeilFlare = 1.6f; // extra veil tint at the height of the arrival flare

[[nodiscard]] float Phase(std::size_t index) noexcept
{
    return static_cast<float>(index) * 1.7f;
}

[[nodiscard]] float EaseOutBack(float u) noexcept
{
    const float c3 = kFlareOvershoot + 1.0f;
    const float v = u - 1.0f;
    return 1.0f + c3 * v * v * v + kFlareOvershoot * v * v;
}

[[nodiscard]] XMMATRIX StairWorld(const game::StairSpot& stair) noexcept
{
    return XMMatrixRotationY(stair.yaw) * XMMatrixTranslation(stair.position.x, stair.position.y, stair.position.z);
}

// A point in stair space (x across, y up, z up the climb) in the world.
[[nodiscard]] math::Vec3 StairPoint(const game::StairSpot& stair, float x, float y, float z) noexcept
{
    const float c = std::cos(stair.yaw);
    const float s = std::sin(stair.yaw);
    return {stair.position.x + x * c + z * s, stair.position.y + y, stair.position.z - x * s + z * c};
}

[[nodiscard]] XMFLOAT4 Tint(float t) noexcept
{
    return {t, t, t, 1.0f};
}

} // namespace

void DungeonProps::Load(const game::MapDefinition& map) noexcept
{
    m_puzzle.Load(map.torches);
    m_igniteAge.fill(kIgniteSeconds);
    m_stairCount = std::min(map.stairs.size(), kMaxStairs);
    std::copy_n(map.stairs.begin(), m_stairCount, m_stairs.begin());
    m_openAge.reset();
    m_portalCount = std::min(map.portals.size(), kMaxPortals);
    std::copy_n(map.portals.begin(), m_portalCount, m_portals.begin());
    m_portalFlare = 0.0f;
}

void DungeonProps::AppendGate(const XMMATRIX& world, float veilTint, std::vector<DrawItem>& out, bool frame,
                              bool veil) const
{
    if (frame)
    {
        DrawItem item{MeshId::PortalFrame, {}, kWhite};
        XMStoreFloat4x4(&item.world, world);
        out.push_back(item);
    }
    if (veil)
    {
        DrawItem item{MeshId::PortalVeil, {}, Tint(veilTint)};
        XMStoreFloat4x4(&item.world, world);
        out.push_back(item);
    }
}

void DungeonProps::Ignite(std::size_t index, HitSparkEffects& sparks) noexcept
{
    if (index >= m_puzzle.TorchCount())
    {
        return;
    }
    const math::Vec3 flame = game::TorchFlamePosition(m_puzzle.Spot(index));
    if (m_puzzle.Light(index))
    {
        m_igniteAge[index] = 0.0f;
        sparks.Spawn(flame, {0.0f, -1.0f, 0.0f}, kIgniteSparkScale); // sprayed up out of the bowl
    }
    else
    {
        sparks.Spawn(flame + math::Vec3{0.0f, 0.3f, 0.0f}, {0.0f, -1.0f, 0.0f}, 1.0f);
    }
}

void DungeonProps::SetLitMask(std::uint8_t mask) noexcept
{
    m_puzzle.SetLitMask(mask);
    m_igniteAge.fill(kIgniteSeconds);
    if (m_puzzle.Solved() && !m_openAge)
    {
        m_openAge = kExitDelay; // already open when we arrived: no shatter to watch
    }
}

void DungeonProps::Update(float seconds, HitSparkEffects& sparks) noexcept
{
    for (float& age : m_igniteAge)
    {
        age = std::min(age + seconds, kIgniteSeconds);
    }
    if (m_openAge)
    {
        *m_openAge += seconds;
        return;
    }
    if (!m_puzzle.Solved())
    {
        return;
    }
    // The last torch just caught: the seal on every stair breaks, sparks thrown out along it.
    m_openAge = 0.0f;
    for (std::size_t s = 0; s < m_stairCount; ++s)
    {
        const game::StairSpot& stair = m_stairs[s];
        const math::Vec3 out{-std::sin(stair.yaw), 0.0f, -std::cos(stair.yaw)}; // away from the steps
        for (int k = 0; k < 5; ++k)
        {
            const float x = -1.2f + 0.6f * static_cast<float>(k);
            const float y = 0.6f + 0.25f * static_cast<float>(k % 3);
            sparks.Spawn(StairPoint(stair, x, y, -0.12f), out * -1.0f, 1.4f);
        }
    }
}

void DungeonProps::AppendDraws(const renderer::SceneRenderer& scene, float seconds, std::vector<DrawItem>& out) const
{
    // Torches: the stand, and while lit the flame on its coals.
    const bool standModel = scene.HasModel(MeshId::TorchStand);
    const bool flameModel = scene.HasModel(MeshId::TorchFlame);
    for (std::size_t i = 0; i < m_puzzle.TorchCount(); ++i)
    {
        const math::Vec3 feet = m_puzzle.Spot(i).position;
        DrawItem stand{standModel ? MeshId::TorchStand : MeshId::Cube, {}, standModel ? kWhite : kFallbackStone};
        const XMMATRIX standShape =
            standModel ? XMMatrixIdentity()
                       : XMMatrixScaling(2.0f * TorchTuning::kFootprintHalf, TorchTuning::kStandHeight,
                                         2.0f * TorchTuning::kFootprintHalf) *
                             XMMatrixTranslation(0.0f, 0.5f * TorchTuning::kStandHeight, 0.0f);
        XMStoreFloat4x4(&stand.world, standShape * XMMatrixTranslation(feet.x, feet.y, feet.z));
        out.push_back(stand);

        if (!m_puzzle.IsLit(i))
        {
            continue;
        }
        const float phase = Phase(i);
        const float u = std::clamp(m_igniteAge[i] / kIgniteSeconds, 0.0f, 1.0f);
        const float growth = u < 1.0f ? std::max(EaseOutBack(u), 0.0f) : 1.0f;
        // Flicker: incommensurate sines, wider than tall at one moment, taller the next.
        const float wide = 1.0f + 0.06f * std::sin(13.0f * seconds + phase) + 0.04f * std::sin(23.0f * seconds + 2.0f * phase);
        const float tall = 1.0f + 0.10f * std::sin(9.0f * seconds + phase) + 0.05f * std::sin(31.0f * seconds);
        const float heat = 1.0f + kFlareHeat * (1.0f - u) + 0.08f * std::sin(17.0f * seconds + phase);
        const math::Vec3 base = game::TorchFlamePosition(m_puzzle.Spot(i));
        DrawItem flame{flameModel ? MeshId::TorchFlame : MeshId::Sphere, {}, flameModel ? Tint(heat) : kFallbackFlame};
        const XMMATRIX flameShape =
            flameModel ? XMMatrixIdentity() : XMMatrixScaling(0.4f, 0.9f, 0.4f) * XMMatrixTranslation(0.0f, 0.45f, 0.0f);
        XMStoreFloat4x4(&flame.world, flameShape * XMMatrixScaling(growth * wide, growth * tall, growth * wide) *
                                          XMMatrixRotationY(0.7f * seconds + phase) *
                                          XMMatrixTranslation(base.x, base.y, base.z));
        out.push_back(flame);
    }

    const bool frameModel = scene.HasModel(MeshId::PortalFrame);
    const bool veilModel = scene.HasModel(MeshId::PortalVeil);

    // The map's gates: veil always open, pulsing, blazing while the arrival flare runs.
    for (std::size_t p = 0; p < m_portalCount; ++p)
    {
        const game::PortalSpot& portal = m_portals[p];
        const float flare = p == 0 ? m_portalFlare : 0.0f;
        const float veil = 1.0f + 0.2f * std::sin(4.0f * seconds + 1.3f * static_cast<float>(p)) + kPortalVeilFlare * flare;
        AppendGate(XMMatrixRotationY(portal.yaw) *
                       XMMatrixTranslation(portal.position.x, portal.position.y, portal.position.z),
                   veil, out, frameModel, veilModel);
    }

    // Stairs: the flight, the pad + the gate's veil on the landing (dim while sealed, pulsing once open) and the seal
    // while it stands.
    for (std::size_t s = 0; s < m_stairCount; ++s)
    {
        const game::StairSpot& stair = m_stairs[s];
        const XMMATRIX world = StairWorld(stair);
        if (scene.HasModel(MeshId::Upstair))
        {
            DrawItem flight{MeshId::Upstair, {}, kWhite};
            XMStoreFloat4x4(&flight.world, world);
            out.push_back(flight);
        }
        else
        {
            DrawItem block{MeshId::Cube, {}, kFallbackStone};
            XMStoreFloat4x4(&block.world, XMMatrixScaling(3.7f, 2.4f, 4.1f) * XMMatrixTranslation(0.0f, 1.2f, 2.05f) *
                                              world);
            out.push_back(block);
        }
        float glow = kGlowSealed;
        if (m_openAge)
        {
            const float ramp = std::clamp(*m_openAge / kGlowRampSeconds, 0.0f, 1.0f);
            glow = kGlowSealed + (1.0f + 0.2f * std::sin(4.0f * seconds) - kGlowSealed) * ramp;
        }
        if (scene.HasModel(MeshId::UpstairGlow))
        {
            DrawItem pad{MeshId::UpstairGlow, {}, Tint(glow)};
            XMStoreFloat4x4(&pad.world, world);
            out.push_back(pad);
        }
        // The gate stands on the landing, facing down the flight's climb direction (she walks into it).
        const math::Vec3& gate = game::kStairPortalOffset;
        AppendGate(XMMatrixTranslation(gate.x, gate.y, gate.z) * world, glow, out, frameModel, veilModel);
        const bool shattering = m_openAge && *m_openAge < kShatterSeconds;
        if (scene.HasModel(MeshId::UpstairSeal) && (!m_openAge || shattering))
        {
            float tint = 0.85f + 0.15f * std::sin(2.5f * seconds);
            XMMATRIX shape = XMMatrixIdentity();
            if (shattering)
            {
                const float v = *m_openAge / kShatterSeconds;
                tint = 1.0f + kSealFlash * (1.0f - v);
                shape = XMMatrixScaling(1.0f + 0.15f * v, (1.0f - v) * (1.0f - v), 1.0f);
            }
            DrawItem seal{MeshId::UpstairSeal, {}, Tint(tint)};
            XMStoreFloat4x4(&seal.world, shape * world);
            out.push_back(seal);
        }
    }
}

void DungeonProps::AppendBeams(float seconds, std::span<renderer::Beam> out, std::size_t& count) const noexcept
{
    // Embers: cyan sparks rising from every burning torch, swirling, thinning out as they climb.
    for (std::size_t i = 0; i < m_puzzle.TorchCount(); ++i)
    {
        if (!m_puzzle.IsLit(i))
        {
            continue;
        }
        const float phase = Phase(i);
        const float growth = std::clamp(m_igniteAge[i] / kIgniteSeconds, 0.0f, 1.0f);
        const math::Vec3 base = game::TorchFlamePosition(m_puzzle.Spot(i));
        for (std::size_t k = 0; k < kEmbersPerTorch && count < out.size(); ++k)
        {
            const float kf = static_cast<float>(k);
            float p = seconds * 0.55f + kf / static_cast<float>(kEmbersPerTorch) + phase * 0.13f;
            p -= std::floor(p);
            const float angle = phase + kf * 1.047f + seconds * 1.3f;
            const float r = 0.12f + 0.18f * p;
            const math::Vec3 a = base + math::Vec3{r * std::cos(angle), 0.25f + 1.25f * p, r * std::sin(angle)};
            const math::Vec3 b = a + math::Vec3{0.0f, 0.07f + 0.05f * (1.0f - p), 0.0f};
            out[count++] = {{a.x, a.y, a.z}, {b.x, b.y, b.z}, growth * (0.004f + 0.018f * (1.0f - p)), kEmberColor, 1.0f};
        }
    }
}

const game::StairSpot* DungeonProps::ExitReached(const math::Vec3& feet) const noexcept
{
    if (!m_openAge || *m_openAge < kExitDelay)
    {
        return nullptr;
    }
    for (std::size_t s = 0; s < m_stairCount; ++s)
    {
        if (game::OnExitPad(m_stairs[s], feet))
        {
            return &m_stairs[s];
        }
    }
    return nullptr;
}

} // namespace client::gameplay
