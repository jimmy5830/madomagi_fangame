#pragma once

// Mami's musket shot, presentation only (the shot itself is the archer's validated C2S_FireArrow, MusketGunner.h):
//
//   muzzle  : MusketGeometry::kMuzzle on the held musket (HeldWeapon on Socket.Musket) is where the ball leaves; a
//             small yellow spark flash plays there (HitSparkEffects, SparkStyle::Musket, kMuzzleFlashScale).
//   ball    : flies in the shared projectile pool like an arrow (game::ProjectilePool, MusketTuning::kBallSpeed), drawn
//             as a yellow tracer streak: a gold sheath round a pale-hot core (AppendMusketTracer).
//   impact  : a yellow spark burst where the ball lands (SparkStyle::Musket), instead of the arrow's blue frost.

#include "Gameplay/HeldWeapon.h"
#include "Renderer/SceneRenderer.h"

#include <DirectXMath.h>

#include <cstddef>
#include <span>

namespace client::gameplay
{

// Musket.blend (Tools/Soulgem/Assets/musket/author_musket.py), in the musket's cooked axes: origin = the stock's wrist
// (her grip), barrel along +Z, top +Y. The script prints kMuzzle when it builds the model.
struct MusketGeometry
{
    static constexpr DirectX::XMFLOAT3 kMuzzle{0.0f, 0.032f, 0.765f}; // centre of the muzzle face
};

struct MusketShotLook
{
    static constexpr float kTracerLength = 2.4f; // m of streak behind the ball (never back past the muzzle)
    static constexpr float kSheathRadius = 0.035f;
    static constexpr float kCoreRadius = 0.013f;
    static constexpr DirectX::XMFLOAT4 kSheathColor{1.0f, 0xC8 / 255.0f, 0x3A / 255.0f, 1.0f}; // #FFC83A
    static constexpr DirectX::XMFLOAT4 kCoreColor{1.0f, 0xF6 / 255.0f, 0xD0 / 255.0f, 1.0f};   // #FFF6D0
    static constexpr float kMuzzleFlashScale = 0.35f; // SparkStyle::Musket burst at the muzzle, relative to a hit's
    static constexpr float kWallSparkScale = 0.5f;    // where a ball strikes a wall
};

// The musket's muzzle in world space, as of the musket's last Update.
[[nodiscard]] DirectX::XMFLOAT3 MusketMuzzle(const HeldWeapon& musket) noexcept;

// Appends the tracer of one flying ball: `ball` the drawn position (interpolated), `direction` unit, `travelled` the
// distance flown, `fade` 1..0 (a ball stopped at its hit fades out). Two beams: sheath and core.
void AppendMusketTracer(DirectX::FXMVECTOR ball, DirectX::FXMVECTOR direction, float travelled, float fade,
                        std::span<renderer::Beam> out, std::size_t& count) noexcept;

} // namespace client::gameplay
