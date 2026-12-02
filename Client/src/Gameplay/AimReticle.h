#pragma once

// Bow reticle (Frost Archer): a white dot where an arrow released now would end, ringed by three short white ticks
// 120 degrees apart (one above, two below). Before a draw the ticks stand open around the dot; drawing the string
// pulls them in, closed on the dot at full draw (FrostArcher::kDrawSeconds), and after the release or a cancel they
// spring back open. Presentation only: the point comes from the same arrow path the room validates
// (combat::ValidateArrow from the muzzle along the camera forward, main.cpp PredictArrowEnd), projected to the
// screen, so the dot sits where the arrow will actually go, not just the screen centre.
//
//   idle       : ticks kOpenRadius out, dimmed (kIdleAlpha)
//   Draw       : ticks close in with the pull (ease-out), brightening
//   Hold       : ticks at kClosedRadius, the dot swells slightly: fully drawn, release now
//   Release    : ticks spring back open (kSpringRate)
//
// Stepped per rendered frame; no allocation.

#include "Renderer/TextOverlay.h"

#include <DirectXMath.h>

#include <cstddef>
#include <span>

namespace client::gameplay
{

class AimReticle
{
public:
    static constexpr std::size_t kShapeCount = 4; // three ticks and the dot

    static constexpr float kOpenRadius = 40.0f;   // px from the dot to the inner end of a tick, before the draw
    static constexpr float kClosedRadius = 7.0f;  // px at full draw
    static constexpr float kTickLength = 11.0f;   // px
    static constexpr float kTickWidth = 2.5f;     // px
    static constexpr float kDotRadius = 2.5f;     // px
    static constexpr float kSpringRate = 14.0f;   // 1/s: how fast the ticks reopen after the release
    static constexpr float kIdleAlpha = 0.7f;     // the reticle is dimmer until the string is drawn

    // `drawing`: an arrow is on the string (FrostArcher Draw / Hold); `drawProgress` in [0, 1] (1 = fully drawn).
    void Update(bool drawing, float drawProgress, float seconds) noexcept;
    void Reset() noexcept { m_closure = 0.0f; }

    // Writes the reticle centred on `centre` (pixels from the top-left) into `out`; returns how many shapes.
    std::size_t AppendShapes(const DirectX::XMFLOAT2& centre, std::span<renderer::OverlayShape> out) const noexcept;

    [[nodiscard]] float Closure() const noexcept { return m_closure; } // 0 open .. 1 closed

private:
    float m_closure = 0.0f;
    bool m_fullyDrawn = false;
};

} // namespace client::gameplay
