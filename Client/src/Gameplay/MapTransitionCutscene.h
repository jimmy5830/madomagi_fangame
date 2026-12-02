#pragma once

// Changing maps as a cutscene, both ways through the dimension gate (차원문, game::PortalSpot):
//
// Leaving by the exit stair: the moment the player steps on the open stair's pad (DungeonProps::ExitReached),
// control is taken away, letterbox bars slide in, Madoka walks to the flight and climbs it toward the gate on its
// landing (game::EvaluateStairClimb, M_StairClimb), and the screen fades to black on the way up. In the dark the next
// map is loaded.
//
// Arriving: if the new map has a gate (MapDefinition::portals; the Test map does, behind its spawn), she walks out of
// it while the picture fades in (game::EvaluatePortalArrival), the camera in front of her looking back at the gate;
// the veil flares as she steps through it. Then the bars slide out while the camera swings round behind her, and
// the game is hers again. A map without a gate just fades in, with control back at once. The game's first map plays
// the same arrival (StartArrival), so the game begins with her stepping out of the gate.
//
//   Start ──▶ Playing (climb, camera on the flight, fade out from kFadeOutAtClimb)
//         ──▶ Black   (fully dark for kBlackHoldSeconds: MapSwitchDue() asks main to load the exit map)
//         ──▶ OnMapSwitched(portals) ──▶ Arrival (out of the gate, fading in) ──▶ Outro (bars out, camera behind)
//                                    └─▶ FadeIn  (no gate: input back at once, the black and the bars lift)
//         ──▶ Idle
//
// Advanced once per fixed tick, like the sim; the overlay reads Blackness() / Letterbox() every frame.

#include "Common/Game/MapTypes.h"
#include "Common/Game/StairClimb.h"
#include "Common/Math/MathTypes.h"

#include <cstdint>
#include <span>

namespace client::gameplay
{

// Where the cutscene wants the orbit camera, and how fast main should ease it there (1/s).
struct CutsceneCamera
{
    float yaw;
    float pitch;
    float distance;
    float rate;
};

class MapTransitionCutscene
{
public:
    static constexpr float kLetterboxInSeconds = 0.5f;
    static constexpr float kFadeOutSeconds = 1.1f;
    static constexpr float kFadeOutAtClimb = 0.55f; // fraction of the climb done when the fade out starts
    static constexpr float kBlackHoldSeconds = 0.4f;
    static constexpr float kFadeInSeconds = 1.2f;
    static constexpr float kArrivalFadeInSeconds = 1.0f; // through the gate: she is half out when the picture clears
    static constexpr float kOutroSeconds = 1.1f;          // bars out, camera round behind her
    static constexpr float kVeilFlareSeconds = 0.9f;      // the veil's flare as she steps through, decaying
    static constexpr float kLetterboxHeight = 0.11f;      // of the screen height, per bar
    // Camera on the climb: behind her and off to the side of the flight, a little above, closing in.
    static constexpr float kCameraYawOffset = 0.6f; // radians from the climb direction
    static constexpr float kCameraPitch = -0.22f;
    static constexpr float kCameraDistance = 5.0f;
    static constexpr float kCameraRate = 2.5f;
    // Camera on the arrival: in front of her, a little off her left, low, looking back at her and the gate.
    static constexpr float kArrivalYawOffset = 0.45f; // radians off facing her head-on
    static constexpr float kArrivalPitch = -0.12f;
    static constexpr float kArrivalDistance = 4.6f;
    // Where the outro hands the camera over: behind her at main's default orbit distance (OrbitCamera), a little
    // steeper than its default pitch so it looks down over the gate behind her rather than through its lintel.
    static constexpr float kGameplayPitch = -0.42f;
    static constexpr float kGameplayDistance = 8.0f;

    // Leaving: she is on the open `stair`'s pad at `feet`.
    void Start(const game::StairSpot& stair, const math::Vec3& feet) noexcept;
    // Arriving through `portal` from black (the game's first map, or a map loaded with the number keys).
    void StartArrival(const game::PortalSpot& portal) noexcept;
    void Tick(float dt) noexcept;

    // While true the cutscene owns the player (no input, no attacks, enemies hold still) and the camera.
    [[nodiscard]] bool ControlsPlayer() const noexcept
    {
        return m_phase == Phase::Playing || m_phase == Phase::Black || m_phase == Phase::Arrival ||
               m_phase == Phase::Outro;
    }
    [[nodiscard]] bool Active() const noexcept { return m_phase != Phase::Idle; }
    [[nodiscard]] game::StairClimbPose Pose() const noexcept;
    [[nodiscard]] CutsceneCamera Camera() const noexcept;

    // Fully dark and held: load ExitMap() now, then call OnMapSwitched() with the new map's gates.
    [[nodiscard]] bool MapSwitchDue() const noexcept { return m_phase == Phase::Black && m_time >= kBlackHoldSeconds; }
    [[nodiscard]] std::uint8_t ExitMap() const noexcept { return m_stair.exitMap; }
    void OnMapSwitched(std::span<const game::PortalSpot> portals) noexcept;

    // The arrival's gate veil flare: 1 as she steps through, decaying to 0. 0 outside the arrival.
    [[nodiscard]] float VeilFlare() const noexcept;
    // True for the one tick in which she crossed the veil (main throws the sparks).
    [[nodiscard]] bool SteppedThroughVeil() const noexcept { return m_steppedThrough; }
    [[nodiscard]] const game::PortalSpot& Portal() const noexcept { return m_portal; }

    // 0 = clear, 1 = black (full-screen veil over everything, HUD included).
    [[nodiscard]] float Blackness() const noexcept;
    // 0 = no bars, 1 = bars fully in.
    [[nodiscard]] float Letterbox() const noexcept;

private:
    enum class Phase : std::uint8_t
    {
        Idle,
        Playing,
        Black,
        FadeIn,
        Arrival,
        Outro,
    };

    [[nodiscard]] float FadeOutStart() const noexcept;
    [[nodiscard]] float VeilCrossSeconds() const noexcept;

    Phase m_phase = Phase::Idle;
    float m_time = 0.0f; // seconds in the current phase
    game::StairSpot m_stair{};
    math::Vec3 m_start{};
    game::StairClimbTimes m_times{};
    game::PortalSpot m_portal{};
    bool m_steppedThrough = false;
};

} // namespace client::gameplay
