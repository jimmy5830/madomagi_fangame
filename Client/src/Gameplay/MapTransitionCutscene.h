#pragma once

// Changing maps as a cutscene, both ways through the dimension gate (차원문, game::PortalSpot):
//
// Leaving by the exit stair: the moment the player steps on the open stair's pad (DungeonProps::ExitReached),
// control is taken away, letterbox bars slide in, Madoka walks to the flight and climbs it toward the gate on its
// landing (game::EvaluateStairClimb, M_StairClimb), and the screen fades to black on the way up. In the dark the next
// map is loaded.
//
// Leaving by an exit gate (MapDefinition::exitGates, DungeonProps::GateReached): the same, but she walks on through
// the gate's veil (game::EvaluateGateEntry), the camera behind her, the fade starting as she reaches it.
//
// Arriving: if the new map has a stairwell up from the level below (MapDefinition::stairwells; DungeonTest2's South
// room, reached by DungeonTest3's stair), she climbs up out of its pit while the picture fades in
// (game::EvaluateStairwellArrival, M_StairClimb), the camera in front of her looking down the steps. Otherwise, if it
// has a gate (MapDefinition::portals; the Test map does, behind its spawn), she walks out of it
// (game::EvaluatePortalArrival), the camera in front of her looking back at the gate; the veil flares as she steps
// through it. Either way the bars then slide out while the camera swings round behind her, and the game is hers
// again. A map with neither just fades in, with control back at once. The game's first map plays the same arrival
// (StartArrival), so the game begins with her stepping out of the gate.
//
//   Start ──▶ Playing (climb, camera on the flight, fade out from kFadeOutAtClimb)
//         ──▶ Black   (fully dark for kBlackHoldSeconds: MapSwitchDue() asks main to load the exit map)
//         ──▶ OnMapSwitched(map) ──▶ Arrival (up the stairwell / out of the gate, fading in) ──▶ Outro (bars out,
//                                │                                                         camera behind)
//                                └─▶ FadeIn  (neither: input back at once, the black and the bars lift)
//         ──▶ Idle
//   Arrival / Outro ──SkipArrival() (G)──▶ Idle
//
// Advanced once per fixed tick, like the sim; the overlay reads Blackness() / Letterbox() every frame.

#include "Common/Game/Map.h"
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
    // Camera through an exit gate: behind her, a little above, looking into the veil.
    static constexpr float kGatePitch = -0.25f;
    static constexpr float kGateDistance = 4.5f;
    static constexpr float kGateFadeAt = 0.35f; // fraction of the walk done when the fade out starts
    // Camera on the arrival: in front of her, a little off her left, low, looking back at her and the gate.
    static constexpr float kArrivalYawOffset = 0.45f; // radians off facing her head-on
    static constexpr float kArrivalPitch = -0.12f;
    static constexpr float kArrivalDistance = 4.6f;
    static constexpr float kStairwellPitch = -0.3f; // up the stairwell: a little steeper, down the steps at her
    // Where the outro hands the camera over: behind her at main's default orbit distance (OrbitCamera), a little
    // steeper than its default pitch so it looks down over the gate behind her rather than through its lintel.
    static constexpr float kGameplayPitch = -0.42f;
    static constexpr float kGameplayDistance = 8.0f;

    // Leaving: she is on the open `stair`'s pad at `feet`.
    void Start(const game::StairSpot& stair, const math::Vec3& feet) noexcept;
    // Leaving: she stepped into the open exit `gate`'s opening at `feet`.
    void Start(const game::ExitGateSpot& gate, const math::Vec3& feet) noexcept;
    // Arriving through `portal` from black (the game's first map, or a map loaded with the number keys).
    void StartArrival(const game::PortalSpot& portal) noexcept;
    // Arriving up `stairwell` from black (the level below's stair, or the number keys).
    void StartArrival(const game::StairwellSpot& stairwell) noexcept;
    // The map's own arrival from black: its first stairwell, else its first gate. False (nothing started) without.
    bool StartMapArrival(const game::MapDefinition& map) noexcept;
    void Tick(float dt) noexcept;
    // Skips the rest of an arrival (the walk out of the gate and the outro; G in main): the cutscene ends at once.
    // Returns false, changing nothing, outside an arrival. The caller then puts her at ArrivalEndPose() and the camera
    // at ArrivalEndCamera(), where the outro would have left them.
    bool SkipArrival() noexcept;
    [[nodiscard]] game::StairClimbPose ArrivalEndPose() const noexcept;
    [[nodiscard]] CutsceneCamera ArrivalEndCamera() const noexcept;

    // While true the cutscene owns the player (no input, no attacks, enemies hold still) and the camera.
    [[nodiscard]] bool ControlsPlayer() const noexcept
    {
        return m_phase == Phase::Playing || m_phase == Phase::Black || m_phase == Phase::Arrival ||
               m_phase == Phase::Outro;
    }
    [[nodiscard]] bool Active() const noexcept { return m_phase != Phase::Idle; }
    [[nodiscard]] game::StairClimbPose Pose() const noexcept;
    [[nodiscard]] CutsceneCamera Camera() const noexcept;

    // Fully dark and held: load ExitMap() now, then call OnMapSwitched() with the new map.
    [[nodiscard]] bool MapSwitchDue() const noexcept { return m_phase == Phase::Black && m_time >= kBlackHoldSeconds; }
    [[nodiscard]] std::uint8_t ExitMap() const noexcept { return m_exitMap; }
    void OnMapSwitched(const game::MapDefinition& map) noexcept;

    // The arrival's gate veil flare: 1 as she steps through, decaying to 0. 0 outside a gate arrival.
    [[nodiscard]] float VeilFlare() const noexcept;
    // True for the one tick in which she crossed a gate's veil (main throws the sparks).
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

    enum class Arrival : std::uint8_t
    {
        Gate,
        Stairwell,
    };

    enum class Leave : std::uint8_t
    {
        Stair,
        Gate,
    };

    [[nodiscard]] game::StairClimbPose LeavePose(float seconds) const noexcept;

    void BeginArrival() noexcept;
    [[nodiscard]] float FadeOutStart() const noexcept;
    [[nodiscard]] float VeilCrossSeconds() const noexcept;
    [[nodiscard]] float ArrivalSeconds() const noexcept;
    [[nodiscard]] game::StairClimbPose ArrivalPose(float seconds) const noexcept;
    [[nodiscard]] float ArrivalYaw() const noexcept; // the way she faces as she arrives
    [[nodiscard]] float ArrivalPitch() const noexcept;

    Phase m_phase = Phase::Idle;
    float m_time = 0.0f; // seconds in the current phase
    game::StairSpot m_stair{};
    game::ExitGateSpot m_exitGate{};
    Leave m_leave = Leave::Stair;
    std::uint8_t m_exitMap = 0;
    float m_entrySeconds = 0.0f; // the walk through an exit gate
    math::Vec3 m_start{};
    game::StairClimbTimes m_times{};
    game::PortalSpot m_portal{};
    game::StairwellSpot m_stairwell{};
    Arrival m_arrival = Arrival::Gate;
    bool m_arrived = false; // the last sequence was an arrival: Idle holds its end pose
    bool m_steppedThrough = false;
};

} // namespace client::gameplay
