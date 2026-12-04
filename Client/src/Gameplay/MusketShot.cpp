#include "Gameplay/MusketShot.h"

#include <algorithm>

namespace client::gameplay
{

using namespace DirectX;

XMFLOAT3 MusketMuzzle(const HeldWeapon& musket) noexcept
{
    XMFLOAT3 muzzle{};
    XMStoreFloat3(&muzzle, XMVector3TransformCoord(XMLoadFloat3(&MusketGeometry::kMuzzle), musket.World()));
    return muzzle;
}

void AppendMusketTracer(FXMVECTOR ball, FXMVECTOR direction, float travelled, float fade, std::span<renderer::Beam> out,
                        std::size_t& count) noexcept
{
    fade = std::clamp(fade, 0.0f, 1.0f);
    const float length = std::min(travelled, MusketShotLook::kTracerLength) * fade;
    if (length <= 0.01f)
    {
        return;
    }
    const XMVECTOR tail = XMVectorSubtract(ball, XMVectorScale(direction, length));
    const struct
    {
        float radius;
        XMFLOAT4 color;
    } layers[] = {{MusketShotLook::kSheathRadius, MusketShotLook::kSheathColor},
                  {MusketShotLook::kCoreRadius, MusketShotLook::kCoreColor}};
    for (const auto& layer : layers)
    {
        if (count >= out.size())
        {
            return;
        }
        renderer::Beam beam{};
        XMStoreFloat3(&beam.a, ball);
        XMStoreFloat3(&beam.b, tail);
        beam.radius = layer.radius * (0.5f + 0.5f * fade);
        beam.color = layer.color;
        beam.emissive = 1.0f;
        out[count++] = beam;
    }
}

} // namespace client::gameplay
