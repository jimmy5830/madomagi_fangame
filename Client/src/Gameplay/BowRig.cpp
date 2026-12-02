#include "Gameplay/BowRig.h"

#include <algorithm>
#include <cmath>

namespace client::gameplay
{

using namespace DirectX;

namespace
{

// String spring after the release: ~11 Hz, damping ratio 0.18, so it visibly rings for a few cycles.
constexpr float kStringFrequencyHz = 11.0f;
constexpr float kStringDampingRatio = 0.18f;
constexpr float kMaxSpringStep = 1.0f / 480.0f; // sub-step so a long frame cannot blow the spring up

} // namespace

XMMATRIX ArrowWorld(FXMVECTOR centre, FXMVECTOR direction) noexcept
{
    const XMVECTOR z = XMVector3Normalize(direction);
    const XMVECTOR up = std::fabs(XMVectorGetY(z)) < 0.99f ? XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f)
                                                            : XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f);
    const XMVECTOR x = XMVector3Normalize(XMVector3Cross(up, z));
    const XMVECTOR y = XMVector3Cross(z, x);
    XMMATRIX m;
    m.r[0] = XMVectorSetW(x, 0.0f);
    m.r[1] = XMVectorSetW(y, 0.0f);
    m.r[2] = XMVectorSetW(z, 0.0f);
    m.r[3] = XMVectorSetW(centre, 1.0f);
    return m;
}

float FlightArrowScale(float travelled, float flightScale) noexcept
{
    const float t = std::clamp(travelled / ArrowFlightLook::kGrowDistance, 0.0f, 1.0f);
    const float ease = 1.0f - (1.0f - t) * (1.0f - t);
    return 1.0f + (flightScale - 1.0f) * ease;
}

void AppendArrowTrail(FXMVECTOR centre, FXMVECTOR direction, float travelled, float drawnLength, float fade,
                      std::span<renderer::Beam> out, std::size_t& count) noexcept
{
    // The trail starts at the tail and never reaches back past where the arrow was released.
    const float behindTail = travelled - 0.5f * drawnLength;
    const float length = std::min(behindTail, ArrowFlightLook::kTrailLength) * std::clamp(fade, 0.0f, 1.0f);
    if (length <= 0.01f)
    {
        return;
    }
    const XMVECTOR back = XMVectorNegate(direction);
    const XMVECTOR tail = XMVectorAdd(centre, XMVectorScale(back, 0.5f * drawnLength));
    for (int s = 0; s < 3 && count < out.size(); ++s)
    {
        renderer::Beam beam{};
        XMStoreFloat3(&beam.a, XMVectorAdd(tail, XMVectorScale(back, length * ArrowFlightLook::kTrailSplit[s])));
        XMStoreFloat3(&beam.b, XMVectorAdd(tail, XMVectorScale(back, length * ArrowFlightLook::kTrailSplit[s + 1])));
        beam.radius = ArrowFlightLook::kTrailRadius[s] * (0.4f + 0.6f * fade);
        beam.color = ArrowFlightLook::kTrailColor[s];
        beam.emissive = 1.0f;
        out[count++] = beam;
    }
}

bool BowRig::Bind(const animation::Animator& animator, const BowSockets& sockets)
{
    m_gripBone = sockets.grip.empty() ? -1 : animator.FindBone(sockets.grip);
    m_nockBone = sockets.nock.empty() ? -1 : animator.FindBone(sockets.nock);
    if (!IsBound())
    {
        return false;
    }
    const XMFLOAT3 head = animator.BindHead(m_gripBone);
    XMStoreFloat4x4(&m_gripBind, animator.BindRotation(m_gripBone) * XMMatrixTranslation(head.x, head.y, head.z));
    m_nockBind = animator.BindHead(m_nockBone);
    return true;
}

XMVECTOR BowRig::BowPoint(const XMFLOAT3& local) const noexcept
{
    return XMVector3TransformCoord(XMLoadFloat3(&local), BowWorld());
}

XMVECTOR BowRig::StringCentreWorld() const noexcept
{
    return BowPoint(m_string);
}

void BowRig::Update(const animation::Animator& animator, FXMMATRIX playerWorld, bool drawing, float frameSeconds)
{
    if (!IsBound())
    {
        return;
    }
    const std::span<const XMFLOAT4X4> palette = animator.Palette();
    const XMMATRIX grip = XMLoadFloat4x4(&palette[static_cast<std::size_t>(m_gripBone)]);
    const XMMATRIX nock = XMLoadFloat4x4(&palette[static_cast<std::size_t>(m_nockBone)]);

    const XMMATRIX bowWorld = XMLoadFloat4x4(&m_gripBind) * grip * playerWorld;
    XMStoreFloat4x4(&m_bowWorld, bowWorld);
    const XMVECTOR nockWorld = XMVector3TransformCoord(XMLoadFloat3(&m_nockBind), nock * playerWorld);
    XMStoreFloat3(&m_nockWorld, nockWorld);
    m_drawing = drawing;

    if (drawing)
    {
        // The string centre is wherever the fingers hold it (in bow-local space, so the spring starts from there).
        const XMVECTOR local = XMVector3TransformCoord(nockWorld, XMMatrixInverse(nullptr, bowWorld));
        XMStoreFloat3(&m_string, local);
        m_stringVelocity = {0.0f, 0.0f, 0.0f};
        return;
    }

    // Released (or never drawn): underdamped spring back to the straight rest line.
    constexpr float omega = 2.0f * XM_PI * kStringFrequencyHz;
    const XMVECTOR rest = XMLoadFloat3(&BowGeometry::kStringRest);
    XMVECTOR x = XMLoadFloat3(&m_string);
    XMVECTOR v = XMLoadFloat3(&m_stringVelocity);
    float remaining = std::min(frameSeconds, 0.1f);
    while (remaining > 0.0f)
    {
        const float h = std::min(remaining, kMaxSpringStep);
        const XMVECTOR accel = XMVectorSubtract(XMVectorScale(XMVectorSubtract(x, rest), -omega * omega),
                                                XMVectorScale(v, 2.0f * kStringDampingRatio * omega));
        v = XMVectorAdd(v, XMVectorScale(accel, h)); // semi-implicit Euler
        x = XMVectorAdd(x, XMVectorScale(v, h));
        remaining -= h;
    }
    XMStoreFloat3(&m_string, x);
    XMStoreFloat3(&m_stringVelocity, v);
}

XMMATRIX BowRig::NockedArrowWorld() const noexcept
{
    const XMVECTOR tail = StringCentreWorld();
    const XMVECTOR direction = XMVector3Normalize(XMVectorSubtract(BowPoint(BowGeometry::kArrowRest), tail));
    return ArrowWorld(XMVectorAdd(tail, XMVectorScale(direction, 0.5f * BowGeometry::kArrowLength)), direction);
}

XMFLOAT3 BowRig::ArrowLaunchPoint() const noexcept
{
    XMFLOAT3 point;
    XMStoreFloat3(&point, NockedArrowWorld().r[3]);
    return point;
}

void BowRig::AppendStringBeams(std::span<renderer::Beam> out, std::size_t& count) const noexcept
{
    if (!IsBound())
    {
        return;
    }
    XMFLOAT3 top;
    XMFLOAT3 bottom;
    XMFLOAT3 centre;
    XMStoreFloat3(&top, BowPoint(BowGeometry::kTopTip));
    XMStoreFloat3(&bottom, BowPoint(BowGeometry::kBottomTip));
    XMStoreFloat3(&centre, StringCentreWorld());
    for (const auto& [a, b] : {std::pair{top, centre}, std::pair{centre, bottom}})
    {
        if (count < out.size())
        {
            out[count++] = {a, b, BowGeometry::kStringRadius, BowGeometry::kStringColor};
        }
    }
}

} // namespace client::gameplay
