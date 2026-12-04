#pragma once

// Mami's ribbon: thrown at a ribbon stick (game::StickSpot), it wraps the stick and pulls her to it.
//
//   aim (RMB held)       release RMB        ribbon reaches the stick       wrapped          beside the stick
//   FindRibbonTarget ──▶ throw clip ──▶ cast (tip flies at kCastSpeed) ──▶ wrap ──▶ pull (EvaluateRibbonPull) ──▶ drop
//
// Only the rules live here (shared, testable): which stick a throw would catch and where on it, and the path her feet
// take while pulled. The phases and the look (Client RibbonGrapple) are client-side; nothing is networked yet.

#include "Common/Game/MapTypes.h"
#include "Common/Math/MathTypes.h"

#include <cstdint>
#include <optional>
#include <span>

namespace game
{

struct RibbonTuning
{
    static constexpr float kStickRadius = 0.05f; // = author_stick.py RADIUS
    static constexpr float kStickHeight = 4.0f;  // = author_stick.py HEIGHT

    // Targeting: a stick is caught if the camera's centre ray passes within kAimTolerance (+ kAimToleranceSlope per
    // metre along the ray) of its wrappable part, and the hand has a clear line to the wrap point within kMaxRange.
    static constexpr float kMaxRange = 25.0f;
    static constexpr float kAimTolerance = 0.8f;
    static constexpr float kAimToleranceSlope = 0.04f;
    static constexpr float kWrapMinHeight = 1.2f; // the ribbon wraps no lower than this ...
    static constexpr float kWrapTopMargin = 0.25f; // ... and no closer to the top than this

    static constexpr float kCastSpeed = 45.0f; // m/s, the ribbon's tip from the hand to the stick
    static constexpr float kWrapSeconds = 0.22f; // the coil winding round the stick before she is pulled

    // The pull: straight to beside the stick with a slight upward arc, eased in and out.
    static constexpr float kPullSpeed = 14.0f;      // m/s average
    static constexpr float kMinPullSeconds = 0.3f;
    static constexpr float kPullArc = 0.12f;        // peak lift above the straight line, per metre pulled
    static constexpr float kStopDistance = 0.55f;   // feet end this far from the stick's axis (she does not hit it)
    static constexpr float kHangBelowWrap = 1.75f;  // feet end this far below the wrap point (her raised hand on it),
                                                    // never below the stick's foot (it may stand on an upper floor)
    // To a stick standing more than kLedgeRise above her feet (on DungeonTest3's upper floor): the climb leads, the swing across waits for
    // this fraction of the pull, so she clears the ledge's edge instead of passing through it.
    static constexpr float kLedgeRise = 1.0f;
    static constexpr float kLedgeLead = 0.4f;
};

// What a throw would catch: the stick (index into the map's sticks) and the point on its axis the ribbon wraps.
struct RibbonTarget
{
    std::uint8_t stick = 0;
    math::Vec3 wrapPoint{};
    float distance = 0.0f; // hand to wrap point, m
};

// The stick the camera's centre ray (`rayOrigin` along unit `rayDir`) points at, for a throw from `hand`: the one the
// ray passes closest to (relative to the tolerance), whose wrap point is in range and not behind a wall. Nothing if
// none qualifies.
[[nodiscard]] std::optional<RibbonTarget> FindRibbonTarget(const math::Vec3& rayOrigin, const math::Vec3& rayDir,
                                                           const math::Vec3& hand, std::span<const StickSpot> sticks,
                                                           std::span<const WallBox> walls) noexcept;

// The path of her feet while the ribbon pulls her to the stick.
struct RibbonPull
{
    math::Vec3 start{};
    math::Vec3 end{};     // kStopDistance from the axis on her side, kHangBelowWrap under the wrap point (>= stick foot)
    float seconds = 0.0f; // duration
    float lift = 0.0f;    // peak height of the arc above the straight line
    float lead = 0.0f;    // 0, or RibbonTuning::kLedgeLead when pulled up onto a ledge
};

[[nodiscard]] RibbonPull MakeRibbonPull(const math::Vec3& feet, const StickSpot& stick,
                                        const math::Vec3& wrapPoint) noexcept;
// Feet `elapsed` seconds into the pull (clamped to its end).
[[nodiscard]] math::Vec3 EvaluateRibbonPull(const RibbonPull& pull, float elapsed) noexcept;

} // namespace game
