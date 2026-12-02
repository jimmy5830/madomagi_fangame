#include "Gameplay/AimReticle.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace client::gameplay
{

namespace
{

constexpr float kFullDrawDot = 1.4f; // the dot swells a little when the string is fully drawn: ready to release

// Screen directions of the three ticks (+Y down): straight up, then 120 degrees apart (lower right, lower left).
constexpr float kTickAngles[3] = {-std::numbers::pi_v<float> / 2.0f, std::numbers::pi_v<float> / 6.0f,
                                  5.0f * std::numbers::pi_v<float> / 6.0f};

} // namespace

void AimReticle::Update(bool drawing, float drawProgress, float seconds) noexcept
{
    const float dt = std::clamp(seconds, 0.0f, 0.1f);
    if (drawing)
    {
        // Follows the string: ease-out, so most of the closing happens early in the pull, like the bow's tension.
        const float t = std::clamp(drawProgress, 0.0f, 1.0f);
        m_closure = 1.0f - (1.0f - t) * (1.0f - t);
        m_fullyDrawn = t >= 1.0f;
    }
    else
    {
        m_closure *= std::exp(-kSpringRate * dt); // spring back open after the release / cancel
        m_fullyDrawn = false;
    }
}

std::size_t AimReticle::AppendShapes(const DirectX::XMFLOAT2& centre,
                                     std::span<renderer::OverlayShape> out) const noexcept
{
    if (out.size() < kShapeCount)
    {
        return 0;
    }
    const float radius = kOpenRadius + (kClosedRadius - kOpenRadius) * m_closure;
    const float alpha = kIdleAlpha + (1.0f - kIdleAlpha) * m_closure;
    const DirectX::XMFLOAT4 white{1.0f, 1.0f, 1.0f, alpha};

    std::size_t count = 0;
    for (const float angle : kTickAngles)
    {
        const float dx = std::cos(angle);
        const float dy = std::sin(angle);
        renderer::OverlayShape& tick = out[count++];
        tick.kind = renderer::OverlayShape::Kind::Line;
        tick.a = {centre.x + dx * radius, centre.y + dy * radius};
        tick.b = {centre.x + dx * (radius + kTickLength), centre.y + dy * (radius + kTickLength)};
        tick.size = kTickWidth;
        tick.color = white;
        tick.outline = 1.0f;
    }
    renderer::OverlayShape& dot = out[count++];
    dot.kind = renderer::OverlayShape::Kind::Dot;
    dot.a = centre;
    dot.size = kDotRadius * (m_fullyDrawn ? kFullDrawDot : 1.0f);
    dot.color = {1.0f, 1.0f, 1.0f, 1.0f};
    dot.outline = 1.0f;
    return count;
}

} // namespace client::gameplay
