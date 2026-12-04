// Client entry point: Win32 window + Raw Input + fixed-timestep frame loop + DX12 scene.
//
//   ┌──────────── frame (variable rate) ────────────┐
//   │ Input::BeginFrame                              │
//   │ Window::PumpMessages  ── WM_INPUT ─▶ Input     │
//   │ per-frame input: orbit camera, capture toggle  │
//   │ while (accumulator >= dt) SimTick()  @60Hz     │  ← same dt as the server GameRoom
//   │ Render(alpha): interpolate prev→current tick   │
//   │ Present(vsync) paces the loop                  │
//   └────────────────────────────────────────────────┘
//
// Scene: the current map (game::MapId, Common/Game/Map.h). Test = the cooked ruined-city backdrop (Test.sgm: flat
// arena floor, collapsing towers, floating debris, glowing sky rings) with enemies; DungeonTest2 = the same backdrop
// with a sealed 3 x 3 grid of seven walled rooms (walls stop movement and arrows) and no enemies. She arrives up the
// stairwell in the South room (the origin) from DungeonTest3. Puzzle torches: a frost arrow (not a musket ball) on the frost
// brazier in SouthW / SouthE lights a blue flame (TorchPuzzle, decided by the room; DungeonProps shows it when the shot
// lands), HUD "TORCH : n/4". The West / East torches only rise once the dart gallery north of the hall is cleared:
// stepping into it starts five moving dartboards (game::DartGallery) that only Mami's musket breaks (HUD "DART : n/5").
// The hall in the middle is two storeys: Mami's ribbon on the stick pulls her up onto its upper floor, where the exit
// gate in front of the stick opens once all four torches burn (HUD "GATE OPEN"); walking into its veil leads to Test
// (MapTransitionCutscene). DungeonTest3 = a sealed two-storey hall: she starts on its ground floor, Mami's ribbon on
// the stick pulls her up to the upper floor (out of a jump's reach; a wall top is ground under her feet,
// game::GroundHeight), and its open stair there climbs to DungeonTest2, where she comes up out of the stairwell
// (MapTransitionCutscene). All under grey distance fog; without it, a black void over a ground grid (1 m cells, 5 m major
// lines, arena border). The selected character's Soulgem-cooked model (cube if missing),
// enemies that chase the player (LocalEnemyWorld, offline): the melee ones as Monster1 (a skinned cut-paper familiar
// playing M1_Idle / M1_Walk, EnemyAnimations), the ranged ones as its green/yellow repaint Monster2, and the upside-down Walpurgis boss (WalpurgisBody.sgm
// with its spinning WalpurgisGear.sgm, hovering at the far end of the arena) drawn from its cooked model,
// third-person orbit camera. The Frost Archer holds Bow.sgm on her grip socket; its string is a dynamic beam pair.
// Three selectable characters (key 3 cycles, M picks Mami): Madoka, the Frost Archer; Mami, the Musket Gunner, who holds
// Musket.sgm in her left hand (HeldWeapon on Socket.Musket) and aims and fires it like the bow (MusketGunner: hold LMB
// to raise and aim, release to shoot, no reload); her ball flies as a yellow tracer from the muzzle and lands in a
// yellow spark burst (HitSparkEffects, SparkStyle::Musket; MusketShot.h); and Sayaka, the Lightning Swordsman, who holds
// Sabre.sgm in her right fist (HeldWeapon) and slashes in front of her (LightningSwordsman: rooted while the whole-body
// s_attack plays, the hit decided at the blade's impact by the shared OBB sweep, sparks where it lands); her jump
// plays s_jump.
// Released arrows fly enlarged with a glowing frost trail (BowRig.h ArrowFlightLook); where one lands on an enemy or
// the boss a blue spark burst plays (HitSparkEffects, HitSpark.blend), and a killed enemy stays until it lands.
// The ranged Monster2 keeps ~8 m away and spits a yellow ball at the player every 3 s (Common/Game/EnemyBolt.h, drawn by
// EnemyBoltEffects from EnemyBolt.blend); a ball that lands pops on the player but costs no hp yet.
// The player has 100 hp (HUD "HP : N" under the kill count). The boss is the one that hurts: inside 14 m Walpurgis
// charges an orb on her skirt rim, locks a ground marker on the player and fires a blue pillar down onto it
// (30 damage; Common/Game/BossLaser.h, drawn by WalpLaserEffects from WalpLaser.blend). Run out of the marker to dodge.
// Between shots her orb idles white; for 2 s after each beam it turns red, the weak point: a shot on it deals 350
// instead of the class's own damage (bow 70, musket 100). Walpurgis has 1000 hp (HUD "BOSS HP : N" on maps she is placed on).
// While the mouse is captured a ranged class (archer, musket gunner: PlayerClass::Aim) sees a reticle where a shot
// released now would land: a white dot with three ticks 120 degrees apart that close in on it as the string is drawn /
// the musket comes up (AimReticle). While aiming, the camera blends into an over-the-shoulder aim rig (she stands lower
// right, the reticle at the screen centre stays clear), and the shot is aimed from the muzzle at whatever the screen
// centre covers (ComputeAim). Arrow and musket ball are the same validated shot (C2S_FireArrow).
// Controls: LMB = capture mouse / primary attack (archer: hold to draw, release to shoot; musket: hold to raise and
//           aim, release to fire; swordsman: slash, hold to keep slashing; while held the player turns with the
//           mouse), Esc = release mouse
//           (cancels a draw), WASD = move (camera-relative), Left Shift (held) = run, Space = jump,
//           mouse = orbit, wheel = zoom, Alt+F4 = quit.
//           Numpad 1 = toggle enemy chase (also hides the player from the boss laser). F9 = light every puzzle torch
//           (test shortcut). 1 / 2 / 4 (top row) = enter map Test / DungeonTest2 / DungeonTest3. 3 (top row) = next character,
//           M = Mami. RMB (Mami) = hold to aim her ribbon at a stick, release to throw: it wraps the stick and
//           pulls her to it (RibbonGrapple, Common/Game/Ribbon.h); the Test map has four sticks, DungeonTest3 one.
//           Tab = switch class (disabled: kAllowClassSwitch).

#include "Animation/Animator.h"
#include "Common/Collision/Intersect.h"
#include "Common/Combat/HitValidator.h"
#include "Common/Game/BossLaser.h"
#include "Common/Game/CombatClass.h"
#include "Common/Game/Map.h"
#include "Common/Game/Movement.h"
#include "Common/Game/Projectile.h"
#include "Common/Game/Ribbon.h"
#include "Common/Game/SimConfig.h"
#include "Common/Net/Packets.h"
#include "Gameplay/AimReticle.h"
#include "Gameplay/BowRig.h"
#include "Gameplay/Characters/CharacterBase.h"
#include "Gameplay/Enemies/EnemyBase.h"
#include "Gameplay/Enemies/LocalEnemyWorld.h"
#include "Gameplay/FrostArcher.h"
#include "Gameplay/HeldWeapon.h"
#include "Gameplay/HitSparkEffects.h"
#include "Gameplay/KillCounter.h"
#include "Gameplay/LightningSwordsman.h"
#include "Gameplay/MusketGunner.h"
#include "Gameplay/MusketShot.h"
#include "Gameplay/PlayerClass.h"
#include "Gameplay/RibbonGrapple.h"
#include "Gameplay/DungeonProps.h"
#include "Gameplay/MapTransitionCutscene.h"
#include "Gameplay/EnemyBoltEffects.h"
#include "Gameplay/Enemies/EnemyAnimations.h"
#include "Gameplay/WalpLaserEffects.h"
#include "Platform/Clock.h"
#include "Platform/Input.h"
#include "Platform/Window.h"
#include "Renderer/GpuDevice.h"
#include "Renderer/SceneRenderer.h"
#include "Renderer/TextOverlay.h"

#include <DirectXMath.h>
#include <Windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace
{

using client::platform::Clock;
using client::platform::Input;
using client::platform::MouseButton;
using client::platform::Window;
using client::renderer::DrawItem;
using client::renderer::MeshId;
using namespace DirectX;

constexpr double kMaxFrameSeconds = 0.25;    // clamp after breakpoints / window drags (spiral-of-death guard)
constexpr int kMaxTicksPerFrame = 8;         // hard cap on catch-up work in one frame
constexpr double kTitleRefreshSeconds = 0.5;
constexpr float kMouseSensitivity = 0.0025f; // radians per raw mouse count
constexpr float kWalkSpeed = game::MovementTuning::kWalkSpeed; // default; same speeds the server integrates with
constexpr float kRunSpeed = game::MovementTuning::kMoveSpeed;   // while Left Shift is held
constexpr bool kAllowClassSwitch = false; // Tab class switching: kept, but off (the character sets the class)
constexpr float kTurnSpeed = 12.0f;          // cube facing slerp rate (1/s)
// While aiming the facing turns toward the camera yaw at a constant rate instead of a slerp: mouse look is
// tracked with no lag up to this speed, and a 180-degree turn at the start of an aim still takes ~0.25 s.
constexpr float kAimTurnRate = 4.0f * std::numbers::pi_v<float>; // rad/s (720 deg/s)
constexpr float kMinPitch = -1.35f;          // looking down
constexpr float kMaxPitch = 0.6f;            // looking up
constexpr float kMinCameraDistance = 3.0f;
constexpr float kMaxCameraDistance = 25.0f;
// Over-the-shoulder aim camera (archer, while drawing / holding / just released): the orbit pivot slides beside the
// player and the camera closes in, so the reticle at the screen centre is never behind her. The camera sits LEFT
// of her (she stands lower right, the bow arm reaches toward the centre). Blended in/out, never snapped.
constexpr float kAimCameraDistance = 2.3f;  // m from the shifted pivot to the eye
constexpr float kCameraWallRadius = 0.3f;   // m kept between the eye and any wall (no near-plane clipping into it)
constexpr float kCameraMinBoom = 0.4f;      // m: a wall never pulls the eye closer than this to the look-at point
constexpr float kAimShoulderOffset = -0.6f; // m along the camera's right axis (negative = camera on her left)
constexpr float kAimPivotLift = 0.3f;       // m above the orbit pivot, so she sits low in the frame
constexpr float kAimFovScale = 0.8f;        // slight zoom: 45 -> 36 degrees vertical
constexpr float kAimBlendRate = 10.0f;      // 1/s, exponential approach (~0.3 s to settle)
constexpr float kAimLookScale = 0.6f;       // mouse sensitivity multiplier at full aim, for finer adjustments
constexpr float kAimMinConvergence = 2.0f;  // m: an aim point closer than this to the muzzle is ignored
constexpr float kClearColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};
// Map backdrop: overcast sky, and fog of the same color so the far towers dissolve into it. The arena (+-50 m)
// stays almost clear; the ring of towers (60-190 m) and the sky rings (~200 m) fade progressively.
constexpr float kMapSkyColor[4] = {0.66f, 0.67f, 0.64f, 1.0f};
constexpr float kMapFogDensity = 0.006f; // per metre past kMapFogStart: ~50% at 140 m
constexpr float kMapFogStart = 25.0f;
// Rendered backdrop per game::MapId, cooked from Tools/Soulgem/Assets/Maps/<name>/source/<name>.blend
// (Client/CMakeLists.txt). Spawns, walls and rooms come from the shared game::GetMap(id).
struct MapAssets
{
    MeshId mesh;
    const wchar_t* file;
};
constexpr std::array<MapAssets, static_cast<std::size_t>(game::MapId::Count)> kMapAssets{{
    {MeshId::MapTest, L"Test.sgm"},
    {MeshId::MapDungeonTest2, L"DungeonTest2.sgm"},
    {MeshId::MapDungeonTest3, L"DungeonTest3.sgm"},
}};

[[nodiscard]] constexpr const MapAssets& GetMapAssets(game::MapId map) noexcept
{
    return kMapAssets[static_cast<std::size_t>(map)];
}
// Walpurgis boss (EnemyModel::Walpurgis): two parts cooked around the same origin, so one placement fits both.
constexpr const wchar_t* kWalpurgisBodyFile = L"WalpurgisBody.sgm";
constexpr const wchar_t* kWalpurgisGearFile = L"WalpurgisGear.sgm";
// Arrow impact effect parts (Tools/Soulgem/Assets/fx/author_hit_spark.py -> HitSpark.blend).
constexpr const wchar_t* kHitSparkBurstFile = L"HitSparkBurst.sgm";
constexpr const wchar_t* kHitSparkCoreFile = L"HitSparkCore.sgm";
constexpr const wchar_t* kHitSparkRingFile = L"HitSparkRing.sgm";
// Musket impact effect parts (Tools/Soulgem/Assets/fx/author_musket_spark.py -> MusketSpark.blend).
constexpr const wchar_t* kMusketSparkStarFile = L"MusketSparkStar.sgm";
constexpr const wchar_t* kMusketSparkRaysFile = L"MusketSparkRays.sgm";
// Walpurgis laser parts (Tools/Soulgem/Assets/fx/author_walp_laser.py -> WalpLaser.blend).
constexpr const wchar_t* kWalpLaserBeamFile = L"WalpLaserBeam.sgm";
constexpr const wchar_t* kWalpLaserChargeFile = L"WalpLaserCharge.sgm";
constexpr const wchar_t* kWalpLaserMarkerFile = L"WalpLaserMarker.sgm";
constexpr const wchar_t* kWalpLaserImpactFile = L"WalpLaserImpact.sgm";
constexpr const wchar_t* kWalpLaserWeakPointFile = L"WalpLaserWeakPoint.sgm";
// Regular melee enemy (EnemyModel::Monster1, Tools/Soulgem/Assets/monster1/author_monster1.py).
constexpr const wchar_t* kMonster1File = L"Monster1.sgm";
constexpr const wchar_t* kMonster2File = L"Monster2.sgm"; // ranged enemy (EnemyModel::Monster2), --variant 2
// Monster2's yellow ball (Tools/Soulgem/Assets/fx/author_enemy_bolt.py -> EnemyBolt.blend).
constexpr const wchar_t* kEnemyBoltFile = L"EnemyBolt.sgm";
// Mami's ribbon (Ribbon.blend: band + coil) and the ribbon stick (Stick.blend), drawn by RibbonGrapple.
constexpr const wchar_t* kRibbonBandFile = L"RibbonBand.sgm";
constexpr const wchar_t* kRibbonCoilFile = L"RibbonCoil.sgm";
constexpr const wchar_t* kStickFile = L"Stick.sgm";
// Dungeon puzzle props (Tools/Soulgem/Assets/dungeon/author_torch.py / author_upstair.py) and the dimension gate
// (author_portal.py), drawn by DungeonProps.
struct DungeonPropFiles
{
    const wchar_t* torchStand = L"TorchStand.sgm";
    const wchar_t* torchFlame = L"TorchFlame.sgm";
    const wchar_t* upstair = L"Upstair.sgm";
    const wchar_t* upstairGlow = L"UpstairGlow.sgm";
    const wchar_t* upstairSeal = L"UpstairSeal.sgm";
    const wchar_t* portalFrame = L"PortalFrame.sgm";
    const wchar_t* portalVeil = L"PortalVeil.sgm";
};
constexpr DungeonPropFiles kDungeonPropFiles{};
constexpr float kPlayerHitSparkScale = 1.5f; // spark burst on the player when an enemy attack lands
constexpr float kPortalSparkScale = 1.1f;    // sparks off the gate's veil as she steps out of it
constexpr float kWeakPointSparkScale = 3.5f; // spark burst on the boss's red orb (vs ~3 on her body)
constexpr float kWallSparkScale = 0.6f;      // a small chip of frost where an arrow strikes a wall
constexpr float kWalpurgisHover = 0.4f;     // m: the gear rim floats this far above the feet ...
constexpr float kWalpurgisBob = 0.15f;      // m: ... bobbing up and down by this much
constexpr float kWalpurgisBobRate = 1.2f;   // rad/s
constexpr float kWalpurgisGearSpin = 0.5f;  // rad/s about the vertical axis, independent of the body's facing
// Hang the witch upside down: gear on top, head toward the ground. A half turn about the forward (Z) axis keeps her
// facing the same way (the model is left/right symmetric) and, being a rotation, keeps the triangle winding.
constexpr bool kWalpurgisInverted = true;
constexpr float kHudMargin = 24.0f; // pixels from the top-left corner
constexpr float kHudDot = 4.0f;     // pixels per font dot: 20 x 28 px glyphs
constexpr XMFLOAT4 kWhite{1.0f, 1.0f, 1.0f, 1.0f};

struct LocalPlayer
{
    math::Vec3 position{0.0f, 0.0f, 0.0f}; // feet
    math::Vec3 previousPosition{0.0f, 0.0f, 0.0f};
    float verticalVelocity = 0.0f; // +Y up; integrated by game::StepVertical like the server does
    bool jumpQueued = false;       // Space press latched per frame, consumed by the next SimTick
    float facingYaw = 0.0f; // cube rotation, follows movement direction (or the camera while aiming)
    float previousFacingYaw = 0.0f;
    bool attackQueued = false; // LMB press latched per frame like the jump, consumed by the next SimTick
    client::gameplay::ActionPose lastPose = client::gameplay::ActionPose::None; // to restart a repeated action clip
    bool wholeBodyMask = false; // the action layer drives CharacterBase::WholeBodyRoots (ribbon throw), not UpperBodyRoots
    bool originAtFeet = false; // the cooked model's origin is the feet (CharacterBase::OriginAtFeet, model loaded)
    client::animation::Animator animator; // clip state advances in SimTick; palette is built per rendered frame
    std::unique_ptr<client::gameplay::CharacterBase> character; // who: model, clips, starting class
    std::unique_ptr<client::gameplay::PlayerClass> playerClass;  // what: combat kit (from the character)
    game::ClassType classType = game::ClassType::FrostArcher;
    std::uint32_t attacksIssued = 0;
    std::uint16_t hp = game::PlayerTuning::kMaxHp; // the room's value, from S2C_PlayerHit (offline: LocalEnemyWorld)
};

// A hit the room decided when the arrow was fired, held back until the predicted arrow visibly reaches it
// (game::ProjectileImpact): only then does the spark play and a killed enemy disappear.
struct PendingImpact
{
    bool active = false;
    std::uint32_t sequence = 0;
    float sparkScale = 1.0f;
    std::optional<client::gameplay::EnemyBase> dying; // the killed enemy, drawn frozen until the arrow lands
    std::uint32_t weakPointEnemy = 0;                  // the arrow struck this enemy's weak point: flare it on landing
    std::uint8_t torch = net::kNoTorch;                // the arrow struck this puzzle torch: light it on landing
    std::uint8_t dart = net::kNoDart;                  // the ball broke this dartboard: burst it on landing
};

// Ranged presentation (Frost Archer, Musket Gunner): the bow in hand, every shot in flight (client prediction: arrows
// and musket balls share the pool, `ball` marks the slots holding a musket ball) and the hit sparks.
struct ArcherVisuals
{
    client::gameplay::BowRig rig;
    game::ProjectilePool arrows;
    std::array<bool, game::ProjectilePool::kCapacity> ball{}; // per pool slot: drawn as a musket tracer, yellow sparks
    std::uint32_t hits = 0;
    float arrowLength = client::gameplay::BowGeometry::kArrowLength; // authored length of the drawn arrow mesh
    float flightScale = 1.0f; // ArrowFlightLook::kScale once ValidatedFlightScale accepts it for the cooked mesh
    client::gameplay::HitSparkEffects sparks;
    std::array<PendingImpact, game::ProjectilePool::kCapacity> pending{};
};

// One outgoing packet per tick at most; replaced by a send-ring slot once the net worker exists.
struct Outgoing
{
    std::array<std::byte, 64> bytes{};
    std::size_t size = 0;
};

struct OrbitCamera
{
    float yaw = 0.0f;     // radians, 0 = looking toward +Z
    float pitch = -0.35f; // radians, negative = looking down at the player
    float distance = 8.0f;
    float aimBlend = 0.0f; // 0 = orbit, 1 = over-the-shoulder aim (kAim* constants)
    // Arrow direction from the muzzle toward what the screen centre covers (ComputeAim), refreshed every frame.
    // The aim camera is offset from the muzzle, so the plain camera forward would miss the reticle by that offset.
    math::Vec3 aim{0.0f, 0.0f, 1.0f};
};

// What stops an arrow besides the enemies, in the current map: for a frost arrow its puzzle torches (TorchHitVolume),
// for a musket ball its dartboards (CollectStaticVolumes), and its walls.
struct ArrowBlockers
{
    std::span<const collision::Capsule> torches;
    std::span<const game::WallBox> walls;
};

// The current map's static shot targets for the aim and the reticle: the torches that stand if this class can light
// them (game::CanLightTorches), and the whole dartboards if it can break them (game::CanHitDarts).
using StaticVolumes = std::array<collision::Capsule, game::TorchPuzzle::kMaxTorches + game::DartGallery::kCount>;
[[nodiscard]] std::size_t CollectStaticVolumes(const client::gameplay::LocalEnemyWorld& world, game::ClassType shooter,
                                               StaticVolumes& out) noexcept
{
    std::size_t count = 0;
    if (game::CanLightTorches(shooter))
    {
        count += world.Torches().CollectHitVolumes(std::span(out.data(), game::TorchPuzzle::kMaxTorches));
    }
    if (game::CanHitDarts(shooter))
    {
        std::array<std::uint8_t, game::DartGallery::kCount> unused{};
        count += world.Darts().CollectHitVolumes(std::span(out.data() + count, game::DartGallery::kCount), unused);
    }
    return count;
}

[[nodiscard]] math::Vec3 Forward(float yaw, float pitch) noexcept
{
    const float cp = std::cos(pitch);
    return {std::sin(yaw) * cp, std::sin(pitch), std::cos(yaw) * cp};
}

[[nodiscard]] float WrapAngle(float radians) noexcept
{
    constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
    radians = std::fmod(radians + std::numbers::pi_v<float>, kTwoPi);
    return (radians < 0.0f ? radians + kTwoPi : radians) - std::numbers::pi_v<float>;
}

[[nodiscard]] float LerpAngle(float from, float to, float t) noexcept
{
    return from + WrapAngle(to - from) * t;
}

[[nodiscard]] math::Vec3 Lerp(const math::Vec3& a, const math::Vec3& b, float t) noexcept
{
    return a + (b - a) * t;
}

[[nodiscard]] const wchar_t* ClassName(game::ClassType type) noexcept
{
    switch (type)
    {
    case game::ClassType::FrostArcher:
        return L"Frost Archer";
    case game::ClassType::MusketGunner:
        return L"Musket Gunner";
    default:
        return L"Lightning Swordsman";
    }
}

// The action layer's mask: the character's upper body for class poses (legs keep walking under a bow draw or a musket
// aim), or its whole-body roots for the ribbon throw. Rebuilt only when it changes.
void UseActionMask(LocalPlayer& player, bool wholeBody)
{
    if (player.wholeBodyMask == wholeBody)
    {
        return;
    }
    player.wholeBodyMask = wholeBody;
    const client::gameplay::CharacterBase& character = *player.character;
    player.animator.SetUpperBodyMask(wholeBody ? character.WholeBodyRoots() : character.UpperBodyRoots());
}

// Which spark a shot in flight lands with: a musket ball's are yellow, an arrow's blue (a shot no longer in the pool:
// blue).
[[nodiscard]] client::gameplay::SparkStyle ShotStyle(const ArcherVisuals& archer, std::uint32_t ownerId,
                                                     std::uint32_t sequence) noexcept
{
    const std::span<const game::Projectile> slots = archer.arrows.Slots();
    for (std::size_t i = 0; i < slots.size(); ++i)
    {
        if (slots[i].active && slots[i].ownerId == ownerId && slots[i].sequence == sequence)
        {
            return archer.ball[i] ? client::gameplay::SparkStyle::Musket : client::gameplay::SparkStyle::Frost;
        }
    }
    return client::gameplay::SparkStyle::Frost;
}

// Each selectable character's model has its own mesh slot, all loaded up front (CharacterId order).
[[nodiscard]] MeshId PlayerMeshId(client::gameplay::CharacterId id) noexcept
{
    switch (id)
    {
    case client::gameplay::CharacterId::Sayaka:
        return MeshId::Player2;
    case client::gameplay::CharacterId::Mami:
        return MeshId::Player3;
    default:
        return MeshId::Player;
    }
}

[[nodiscard]] MeshId PlayerMeshId(const LocalPlayer& player) noexcept
{
    return PlayerMeshId(player.character->GetId());
}

// Per-frame (render-rate) input: look and mode toggles should not wait for the next 60Hz tick.
void UpdateFrameInput(Input& input, OrbitCamera& camera, LocalPlayer& player)
{
    if (!input.IsMouseCaptured() && input.WasPressed(MouseButton::Left))
    {
        input.SetMouseCaptured(true);
        input.ClearTransient(); // the capturing click must not also fire an attack
        return;
    }
    if (input.IsMouseCaptured() && input.WasPressed(VK_ESCAPE))
    {
        input.SetMouseCaptured(false);
    }

    if (input.IsMouseCaptured())
    {
        const float sensitivity = kMouseSensitivity * (1.0f + (kAimLookScale - 1.0f) * camera.aimBlend);
        camera.yaw = WrapAngle(camera.yaw + static_cast<float>(input.MouseDeltaX()) * sensitivity);
        camera.pitch -= static_cast<float>(input.MouseDeltaY()) * sensitivity;
        camera.pitch = std::clamp(camera.pitch, kMinPitch, kMaxPitch);
    }
    camera.distance = std::clamp(camera.distance - input.WheelDelta(), kMinCameraDistance, kMaxCameraDistance);

    // Latched here, not read in SimTick: at high refresh rates a frame can run zero sim ticks, and the
    // press edge is gone by the next BeginFrame.
    if (input.WasPressed(VK_SPACE))
    {
        player.jumpQueued = true;
    }
    if (input.IsMouseCaptured() && input.WasPressed(MouseButton::Left))
    {
        player.attackQueued = true;
    }

    if (kAllowClassSwitch && input.WasPressed(VK_TAB))
    {
        player.classType = player.classType == game::ClassType::FrostArcher ? game::ClassType::LightningSwordsman
                                                                             : game::ClassType::FrostArcher;
        player.playerClass = client::gameplay::CreatePlayerClass(player.classType);
    }
}

// Fixed-rate simulation: everything the server will later re-simulate for reconciliation lives here.
// The class runs first, so an action that starts this tick (drawing the bow) already limits this tick's movement.
// `walls` are the current map's (game::GetMap(map).walls): the planar move is pushed out of them with the same
// game::ResolveWalls the server's Integrate uses, and a wall top under her feet is the floor she stands on
// (game::GroundHeight: DungeonTest3's upper floor).
void SimTick(const Input& input, const OrbitCamera& camera, LocalPlayer& player, std::uint32_t tick,
             std::uint64_t nowMs, std::span<const game::WallBox> walls, Outgoing& outgoing)
{
    const auto dt = static_cast<float>(game::kTickSeconds);
    player.previousPosition = player.position;
    player.previousFacingYaw = player.facingYaw;

    client::gameplay::MovementLimits limits{};
    // Holding the attack button aims: the player turns with the mouse (camera yaw) in every class state, also
    // while the bow is still recovering or on cooldown, not only while it is drawn.
    const bool attackHeld = input.IsMouseCaptured() && (input.IsDown(MouseButton::Left) || player.attackQueued);
    if (player.playerClass)
    {
        const client::gameplay::AttackContext ctx{
            .inputSeq = player.attacksIssued + 1,
            .clientTick = tick,
            .nowMs = nowMs,
            .feetPosition = player.position,
            .aimDirection = camera.aim,
            .yaw = camera.yaw,
            .grounded = game::IsGrounded(player.position.y, player.verticalVelocity,
                                         game::GroundHeight(player.position, walls)),
        };
        const client::gameplay::AttackInput attack{
            .pressed = player.attackQueued,
            // A tap shorter than one frame still counts as held for the tick that sees its press.
            .down = input.IsDown(MouseButton::Left) || player.attackQueued,
            .cancel = !input.IsMouseCaptured(),
        };
        outgoing.size = player.playerClass->Tick(ctx, attack, dt, outgoing.bytes);
        if (outgoing.size > 0)
        {
            ++player.attacksIssued;
        }
        limits = player.playerClass->Limits();
    }
    player.attackQueued = false;

    // Camera-relative movement on the XZ plane.
    const math::Vec3 forward{std::sin(camera.yaw), 0.0f, std::cos(camera.yaw)};
    const math::Vec3 right{forward.z, 0.0f, -forward.x};
    math::Vec3 move{0.0f, 0.0f, 0.0f};
    if (input.IsDown('W'))
        move += forward;
    if (input.IsDown('S'))
        move += -forward;
    if (input.IsDown('D'))
        move += right;
    if (input.IsDown('A'))
        move += -right;
    const bool moving = limits.allowMove && math::LengthSq(move) > 0.0f; // slashing: rooted in place
    const bool running = input.IsDown(VK_LSHIFT) && limits.allowRun; // drawing the bow: walk only
    const float speed = running ? kRunSpeed : kWalkSpeed;
    if (moving)
    {
        move = math::Normalize(move);
        player.position += move * (speed * dt);
    }
    player.position = game::ResolveWalls(player.position, game::CharacterBounds::kRadius, walls);
    if (limits.faceAim || attackHeld)
    {
        const float maxStep = kAimTurnRate * dt;
        const float error = WrapAngle(camera.yaw - player.facingYaw);
        player.facingYaw = WrapAngle(player.facingYaw + std::clamp(error, -maxStep, maxStep));
    }
    else if (moving)
    {
        const float targetYaw = std::atan2(move.x, move.z);
        player.facingYaw = WrapAngle(LerpAngle(player.facingYaw, targetYaw, std::min(1.0f, kTurnSpeed * dt)));
    }

    // Jump straight up against gravity; a press while airborne (or while drawing) is dropped, not buffered.
    const float ground = game::GroundHeight(player.position, walls); // walking off a raised floor drops it to 0
    game::StepVertical(player.position.y, player.verticalVelocity, player.jumpQueued && limits.allowJump, dt, ground);
    player.jumpQueued = false;
    const bool airborne = !game::IsGrounded(player.position.y, player.verticalVelocity, ground);

    // Animation follows the simulated state, so it advances at the same fixed rate as the position.
    // Base layer: the clip authored for this ground speed, so the feet do not slide.
    // Upper layer: the class's action pose (bow draw / hold / release) over the chest, head and arms.
    // Airborne, a character with a jump clip plays it from take-off (one-shot over the airtime); landing hands the
    // base layer back to locomotion.
    const float planarSpeed = moving ? speed : 0.0f; // walk -> M_Walk, Left Shift -> M_Run
    const client::gameplay::CharacterBase& character = *player.character;
    const std::string_view jumpClip = character.JumpClip();
    if (airborne && !jumpClip.empty() && player.animator.HasClip(jumpClip))
    {
        player.animator.Play(jumpClip, 0.08f);
    }
    else
    {
        player.animator.Play(character.SelectLocomotionClip(planarSpeed), character.AnimationFadeSeconds());
    }
    const client::gameplay::ActionPose pose =
        player.playerClass ? player.playerClass->Pose() : client::gameplay::ActionPose::None;
    const std::string_view actionClip = character.ActionClip(pose);
    if (actionClip.empty())
    {
        player.animator.StopUpper(character.ActionFadeSeconds(pose)); // a ribbon throw fades out on its own mask
    }
    else
    {
        // Entering the pose again (a second slash right after the first) starts the clip over.
        UseActionMask(player, false);
        player.animator.PlayUpper(actionClip, character.ActionFadeSeconds(pose), pose != player.lastPose);
    }
    player.lastPose = pose;
    player.animator.Advance(dt);
}

// One fixed tick of the map transition cutscene, in place of SimTick: its path (game::EvaluateStairClimb up the exit
// stair, game::EvaluatePortalArrival out of the gate) places the player, she turns toward where it leads, and the
// base layer plays the clip that path was authored for (walk, M_StairClimb on the flight, idle in the gate / at the
// spawn). No input, no attacks: the bow is lowered.
void CutsceneTick(client::gameplay::MapTransitionCutscene& cutscene, LocalPlayer& player)
{
    const auto dt = static_cast<float>(game::kTickSeconds);
    player.previousPosition = player.position;
    player.previousFacingYaw = player.facingYaw;
    cutscene.Tick(dt);
    const game::StairClimbPose pose = cutscene.Pose();
    player.position = pose.feet;
    player.verticalVelocity = 0.0f;
    player.jumpQueued = false;
    player.attackQueued = false;
    player.facingYaw = WrapAngle(LerpAngle(player.facingYaw, pose.yaw, std::min(1.0f, kTurnSpeed * dt)));

    const client::gameplay::CharacterBase& character = *player.character;
    const client::gameplay::LocomotionClips& clips = character.Locomotion();
    std::string_view clip = pose.motion == game::StairClimbMotion::Idle ? clips.idle : clips.walk;
    if (pose.motion == game::StairClimbMotion::Climb && player.animator.HasClip(character.StairClimbClip()))
    {
        clip = character.StairClimbClip();
    }
    player.animator.Play(clip, character.AnimationFadeSeconds());
    player.animator.StopUpper(character.AnimationFadeSeconds());
    player.lastPose = client::gameplay::ActionPose::None;
    player.animator.Advance(dt);
}

// One fixed tick while Mami's ribbon owns her (RibbonGrapple::ControlsPlayer), in place of SimTick: rooted and turned
// toward the stick while she throws and the ribbon flies and wraps (still falling if she threw mid-jump), then placed
// on the pull path, hanging from the ribbon (RibbonKit::flyClip). No movement input, no attacks, no jump. Falling, she
// lands on the floor under her (`walls`, game::GroundHeight): the upper floor she was pulled onto.
void RibbonTick(client::gameplay::RibbonGrapple& ribbon, LocalPlayer& player, std::span<const game::WallBox> walls)
{
    using client::gameplay::RibbonPhase;
    const auto dt = static_cast<float>(game::kTickSeconds);
    player.previousPosition = player.position;
    player.previousFacingYaw = player.facingYaw;
    const RibbonPhase before = ribbon.Phase();
    ribbon.Tick(dt, player.position);
    const bool pulled = before == RibbonPhase::Pull || ribbon.Phase() == RibbonPhase::Pull;
    if (pulled)
    {
        player.position = ribbon.PullFeet(); // on the tick the pull ends too: she is let go at its end
        player.verticalVelocity = 0.0f;
    }
    else
    {
        game::StepVertical(player.position.y, player.verticalVelocity, false, dt,
                           game::GroundHeight(player.position, walls));
    }
    player.jumpQueued = false;
    player.attackQueued = false;
    const float maxStep = kAimTurnRate * dt;
    const float error = WrapAngle(ribbon.FacingYaw(player.position) - player.facingYaw);
    player.facingYaw = WrapAngle(player.facingYaw + std::clamp(error, -maxStep, maxStep));

    const client::gameplay::CharacterBase& character = *player.character;
    const client::gameplay::RibbonKit& kit = ribbon.Kit();
    if (pulled)
    {
        player.animator.Play(kit.flyClip, 0.12f);
        player.animator.StopUpper(0.12f);
    }
    else
    {
        // The throw is whole-body (on the upper layer, like the slash); it starts over with every new throw.
        const bool started = ribbon.Phase() == RibbonPhase::Throw && ribbon.PhaseSeconds() <= dt * 1.5f;
        UseActionMask(player, true);
        player.animator.Play(character.Locomotion().idle, character.AnimationFadeSeconds());
        player.animator.PlayUpper(kit.throwClip, 0.08f, started);
    }
    player.lastPose = client::gameplay::ActionPose::None;
    player.animator.Advance(dt);
}

// Entering a map (or the game): if the cutscene now walks her out of a gate or up a stairwell, put her and the camera
// on its first frame at once (it is still dark), so nothing glides across the map as the picture appears. Otherwise
// (the stair's plain fade in) a fresh start at the spawn facing the map's spawn yaw, the camera behind her at its usual
// framing.
void FrameMapEntry(const client::gameplay::MapTransitionCutscene& cutscene, const game::MapDefinition& map,
                   LocalPlayer& player, OrbitCamera& orbit)
{
    orbit.aimBlend = 0.0f;
    if (cutscene.ControlsPlayer())
    {
        const game::StairClimbPose pose = cutscene.Pose();
        player.position = pose.feet;
        player.previousPosition = pose.feet;
        player.facingYaw = pose.yaw;
        player.previousFacingYaw = pose.yaw;
        const client::gameplay::CutsceneCamera framing = cutscene.Camera();
        orbit.yaw = framing.yaw;
        orbit.pitch = framing.pitch;
        orbit.distance = framing.distance;
        return;
    }
    player.facingYaw = map.spawnYaw;
    player.previousFacingYaw = map.spawnYaw;
    orbit.yaw = map.spawnYaw;
    orbit.pitch = OrbitCamera{}.pitch;
    orbit.distance = OrbitCamera{}.distance;
}

// A sword slash, sent at the blade's impact (LightningSwordsman). Offline, LocalEnemyWorld answers as the room would
// (combat::ValidateSlash): every enemy in the swing takes the hit at once, a spark bursts where the blade meets each
// one, and a kill is counted and reported like an arrow kill.
void SendSlash(const net::C2S_SwordSlash& slash, const LocalPlayer& player, client::gameplay::LocalEnemyWorld& enemies,
               client::gameplay::HitSparkEffects& sparks, client::gameplay::KillCounter& kills, std::uint32_t tick)
{
    const client::gameplay::SlashOutcome outcome = enemies.SwordSlash(slash, player.position, tick);
    const math::Vec3 pivot = player.position + math::Vec3{0.0f, game::CharacterBounds::kAttackHeight, 0.0f};
    for (const client::gameplay::SlashStrike& strike : outcome.View())
    {
        kills.OnSlashHit(strike.hit);
        const math::Vec3 toTarget = strike.hit.hitPosition - pivot;
        const math::Vec3 direction = math::LengthSq(toTarget) > 1e-6f
                                         ? math::Normalize(toTarget)
                                         : math::Vec3{std::sin(slash.swingYaw), 0.0f, std::cos(slash.swingYaw)};
        sparks.Spawn(strike.hit.hitPosition, direction, client::gameplay::HitSparkScale(strike.targetArchetype));
        char message[96];
        std::snprintf(message, sizeof(message), "[Combat] slash hit %08X: -%u hp%s\n", strike.hit.targetId,
                      static_cast<unsigned>(strike.hit.damage), strike.despawn ? " (killed)" : "");
        OutputDebugStringA(message);
        if (strike.despawn)
        {
            if (const std::optional<net::C2S_KillReport> report = kills.OnEnemyDespawn(*strike.despawn))
            {
                kills.OnKillCount(enemies.ReportKill(*report));
            }
        }
    }
}

// Delivers this tick's attack packet. Offline, LocalEnemyWorld plays the room: it validates the shot with the
// shared HitValidator and answers with the packets the server would send (hit, despawn, kill count). Online, the
// packets go through the send ring and the answers arrive later; the predicted arrow is already flying either way.
// A musket shot (MusketGunner) is the same packet and the same answer; only what is drawn differs: the ball leaves
// the musket's muzzle with a small yellow flash, flies faster as a tracer and lands in yellow sparks.
void SendAttack(const Outgoing& outgoing, const LocalPlayer& player, const OrbitCamera& camera,
                client::gameplay::LocalEnemyWorld& enemies, ArcherVisuals& archer,
                const client::gameplay::HeldWeapon& musket, client::gameplay::WalpLaserEffects& lasers,
                client::gameplay::KillCounter& kills, client::gameplay::DungeonProps& props,
                std::span<const game::WallBox> walls, std::uint32_t tick)
{
    net::PacketHeader header{};
    if (outgoing.size < sizeof(header))
    {
        return;
    }
    std::memcpy(&header, outgoing.bytes.data(), sizeof(header));
    if (header.id == static_cast<std::uint16_t>(net::PacketId::C2S_SwordSlash) &&
        outgoing.size == sizeof(net::C2S_SwordSlash))
    {
        net::C2S_SwordSlash slash{};
        std::memcpy(&slash, outgoing.bytes.data(), sizeof(slash));
        SendSlash(slash, player, enemies, archer.sparks, kills, tick);
        return;
    }
    if (header.id != static_cast<std::uint16_t>(net::PacketId::C2S_FireArrow) ||
        outgoing.size != sizeof(net::C2S_FireArrow))
    {
        return;
    }
    net::C2S_FireArrow fire{};
    std::memcpy(&fire, outgoing.bytes.data(), sizeof(fire));

    // Prediction: the arrow leaves the bow (where it was nocked), the ball the musket's muzzle, and either flies at
    // the far end of the server's path, muzzle + aim * range. The two paths start apart and meet at the far end
    // (archer.md section 7).
    using Tuning = game::FrostArcherTuning;
    const bool ball = player.classType == game::ClassType::MusketGunner;
    const client::gameplay::SparkStyle style =
        ball ? client::gameplay::SparkStyle::Musket : client::gameplay::SparkStyle::Frost;
    const math::Vec3 muzzle = player.position + math::Vec3{0.0f, game::CharacterBounds::kAttackHeight, 0.0f};
    const math::Vec3 farEnd = muzzle + math::Normalize(camera.aim) * Tuning::kMaxRange;
    math::Vec3 origin = muzzle;
    if (ball && musket.IsBound())
    {
        const DirectX::XMFLOAT3 launch = client::gameplay::MusketMuzzle(musket);
        origin = {launch.x, launch.y, launch.z};
    }
    else if (!ball && archer.rig.IsBound())
    {
        const DirectX::XMFLOAT3 launch = archer.rig.ArrowLaunchPoint();
        origin = {launch.x, launch.y, launch.z};
    }
    const math::Vec3 path = farEnd - origin;
    const game::Projectile* arrow =
        archer.arrows.Fire(client::gameplay::LocalEnemyWorld::kLocalPlayerId, fire.inputSeq, origin, path,
                           ball ? game::MusketTuning::kBallSpeed : Tuning::kArrowSpeed, math::Length(path));
    if (arrow != nullptr)
    {
        archer.ball[static_cast<std::size_t>(arrow - archer.arrows.Slots().data())] = ball;
    }
    if (ball)
    {
        // Muzzle flash: a small yellow burst sprayed forward along the shot.
        archer.sparks.Spawn(origin, math::Normalize(path) * -1.0f,
                            client::gameplay::MusketShotLook::kMuzzleFlashScale, style);
    }

    // The room's answer. Enemies disappear only through its S2C_EnemyDespawn (applied inside LocalEnemyWorld).
    const client::gameplay::ArrowOutcome outcome = enemies.FireArrow(fire, player.position, player.classType, tick);
    if (const std::optional<net::S2C_DartGallery>& dart = outcome.dart)
    {
        char message[96];
        std::snprintf(message, sizeof(message), "[Darts] ball broke board %u (%02X, state %u)\n",
                      static_cast<unsigned>(dart->dartIndex), static_cast<unsigned>(dart->hitMask),
                      static_cast<unsigned>(dart->state));
        OutputDebugStringA(message);
        // The ball stops at the board; it bursts when the ball gets there.
        bool deferred = false;
        if (arrow != nullptr)
        {
            const float along = math::Dot(dart->impactPosition - arrow->origin, arrow->direction);
            if (archer.arrows.SetImpact(dart->shooterId, dart->inputSeq, along))
            {
                const auto slot = std::ranges::find(archer.pending, false, &PendingImpact::active);
                if (slot != archer.pending.end())
                {
                    *slot = {.active = true, .sequence = dart->inputSeq, .dart = dart->dartIndex};
                    deferred = true;
                }
            }
        }
        if (!deferred)
        {
            props.BreakDart(dart->dartIndex, archer.sparks);
        }
        return;
    }
    if (const std::optional<net::S2C_TorchLit>& torch = outcome.torch)
    {
        char message[96];
        std::snprintf(message, sizeof(message), "[Puzzle] arrow struck torch %u%s (lit mask %02X)\n",
                      static_cast<unsigned>(torch->torchIndex), torch->newlyLit != 0 ? ", lit" : "",
                      static_cast<unsigned>(torch->litMask));
        OutputDebugStringA(message);
        // Like a hit: the arrow stops where it meets the torch, and the fire catches when it gets there.
        bool deferred = false;
        if (arrow != nullptr)
        {
            const float along = math::Dot(torch->impactPosition - arrow->origin, arrow->direction);
            if (archer.arrows.SetImpact(torch->shooterId, torch->inputSeq, along))
            {
                const auto slot = std::ranges::find(archer.pending, false, &PendingImpact::active);
                if (slot != archer.pending.end())
                {
                    *slot = {.active = true, .sequence = torch->inputSeq, .torch = torch->torchIndex};
                    deferred = true;
                }
            }
        }
        if (!deferred)
        {
            props.Ignite(torch->torchIndex, archer.sparks);
        }
        return;
    }
    if (const std::optional<net::S2C_ArrowHit>& hit = outcome.hit)
    {
        ++archer.hits;
        kills.OnArrowHit(*hit);
        const bool weakPoint = hit->weakPoint != 0;
        const float sparkScale =
            weakPoint ? kWeakPointSparkScale : client::gameplay::HitSparkScale(outcome.targetArchetype);
        const char* shot = ball ? "musket ball" : "arrow";
        char message[96];
        std::snprintf(message, sizeof(message), "[Combat] %s hit %08X%s: -%u hp\n", shot, hit->targetId,
                      weakPoint ? " (weak point)" : "", static_cast<unsigned>(hit->damage));
        OutputDebugStringA(message);
        // Stop the visual arrow where its own path passes the impact point; the spark (and the death) wait for it.
        bool deferred = false;
        if (arrow != nullptr)
        {
            const float along = math::Dot(hit->impactPosition - arrow->origin, arrow->direction);
            if (archer.arrows.SetImpact(hit->shooterId, hit->inputSeq, along))
            {
                const auto slot = std::ranges::find(archer.pending, false, &PendingImpact::active);
                if (slot != archer.pending.end())
                {
                    *slot = {true, hit->inputSeq, sparkScale, outcome.killedView, weakPoint ? hit->targetId : 0};
                    deferred = true;
                }
            }
        }
        if (!deferred) // no predicted arrow reaches the impact (pool full, or it ends short): show it right away
        {
            archer.sparks.Spawn(hit->impactPosition, fire.aimDirection, sparkScale, style);
            if (weakPoint)
            {
                lasers.OnWeakPointHit(hit->targetId);
            }
        }
    }
    if (!outcome.hit && arrow != nullptr)
    {
        // Nothing struck: the room's arrow ends at the first wall on its path, so ours stops there too (a small
        // frost chip when it lands) instead of flying on through the stone.
        if (const auto wall = combat::ValidateArrowWalls(player.position, fire.aimDirection, walls))
        {
            const float along = math::Dot(wall->impactPosition - arrow->origin, arrow->direction);
            if (archer.arrows.SetImpact(arrow->ownerId, arrow->sequence, along))
            {
                const auto slot = std::ranges::find(archer.pending, false, &PendingImpact::active);
                if (slot != archer.pending.end())
                {
                    *slot = {.active = true,
                             .sequence = fire.inputSeq,
                             .sparkScale = ball ? client::gameplay::MusketShotLook::kWallSparkScale : kWallSparkScale};
                }
            }
        }
    }
    if (outcome.despawn)
    {
        // Our arrow killed it: count it and report the kill to the room, which answers with the official count.
        if (const std::optional<net::C2S_KillReport> report = kills.OnEnemyDespawn(*outcome.despawn))
        {
            kills.OnKillCount(enemies.ReportKill(*report));
        }
    }
}

// The predicted arrows that reached their impact this tick: play the spark and let the killed enemy go.
void OnArrowImpacts(std::span<const game::ProjectileImpact> impacts, ArcherVisuals& archer,
                    client::gameplay::WalpLaserEffects& lasers, client::gameplay::DungeonProps& props)
{
    for (const game::ProjectileImpact& impact : impacts)
    {
        float scale = 1.0f;
        const auto pending = std::ranges::find_if(
            archer.pending, [&](const PendingImpact& p) { return p.active && p.sequence == impact.sequence; });
        if (pending != archer.pending.end() && pending->dart != net::kNoDart)
        {
            props.BreakDart(pending->dart, archer.sparks); // the board's own burst replaces the hit spark
            *pending = {};
            continue;
        }
        if (pending != archer.pending.end() && pending->torch != net::kNoTorch)
        {
            props.Ignite(pending->torch, archer.sparks); // the torch's own flare and sparks replace the hit spark
            *pending = {};
            continue;
        }
        if (pending != archer.pending.end())
        {
            scale = pending->sparkScale;
            if (pending->weakPointEnemy != 0)
            {
                lasers.OnWeakPointHit(pending->weakPointEnemy);
            }
            *pending = {};
        }
        archer.sparks.Spawn(impact.position, impact.direction, scale,
                            ShotStyle(archer, impact.ownerId, impact.sequence)); // a hit shot lingers in its slot
    }
    // Safety net: a pending hit whose arrow is gone without reporting must not freeze a dead enemy on screen (nor
    // leave a torch the room lit cold).
    for (PendingImpact& p : archer.pending)
    {
        if (p.active && archer.arrows.Find(client::gameplay::LocalEnemyWorld::kLocalPlayerId, p.sequence) == nullptr)
        {
            if (p.torch != net::kNoTorch)
            {
                props.Ignite(p.torch, archer.sparks);
            }
            if (p.dart != net::kNoDart)
            {
                props.BreakDart(p.dart, archer.sparks);
            }
            p = {};
        }
    }
}

[[nodiscard]] XMMATRIX PlayerWorld(const LocalPlayer& player, const client::renderer::GpuMesh& playerMesh,
                                   float alpha) noexcept
{
    // The mesh's lowest point is lifted onto the feet position (cooked "feet" pivot -> 0, cube fallback -> 0.5),
    // unless the character's model origin already is the feet (CharacterBase::OriginAtFeet: Sayaka's T-pose bind
    // reaches a little below her standing feet).
    const math::Vec3 pos = Lerp(player.previousPosition, player.position, alpha);
    const float yaw = LerpAngle(player.previousFacingYaw, player.facingYaw, alpha);
    const float lift = player.originAtFeet ? 0.0f : -playerMesh.boundsMin[1];
    return XMMatrixRotationY(yaw) * XMMatrixTranslation(pos.x, pos.y + lift, pos.z);
}

// The Walpurgis boss: body and gear share one placement (both cooked with --pivot object around the Blender origin).
// Optionally flipped upside down (kWalpurgisInverted). The lowest point of either part is then lifted onto the feet,
// plus a slow hover; the gear also spins on its own vertical axis.
void AppendWalpurgis(const client::renderer::SceneRenderer& scene, const math::Vec3& feet, float yaw, float seconds,
                     std::vector<DrawItem>& out)
{
    const client::renderer::GpuMesh& body = scene.Mesh(MeshId::WalpurgisBody);
    const client::renderer::GpuMesh& gear = scene.Mesh(MeshId::WalpurgisGear);
    // Flipped, y becomes -y, so the old top (max y) is the new bottom.
    const float ground = kWalpurgisInverted ? std::max(body.boundsMax[1], gear.boundsMax[1])
                                            : -std::min(body.boundsMin[1], gear.boundsMin[1]);
    const float hover = kWalpurgisHover + kWalpurgisBob * std::sin(seconds * kWalpurgisBobRate);
    const XMMATRIX flip = kWalpurgisInverted ? XMMatrixRotationZ(XM_PI) : XMMatrixIdentity();
    const XMMATRIX place =
        flip * XMMatrixRotationY(yaw) * XMMatrixTranslation(feet.x, feet.y + ground + hover, feet.z);

    DrawItem bodyItem{MeshId::WalpurgisBody, {}, kWhite};
    XMStoreFloat4x4(&bodyItem.world, place);
    out.push_back(bodyItem);
    DrawItem gearItem{MeshId::WalpurgisGear, {}, kWhite};
    XMStoreFloat4x4(&gearItem.world, XMMatrixRotationY(seconds * kWalpurgisGearSpin) * place);
    out.push_back(gearItem);
}

// One enemy, interpolated between its last two ticks (alpha 1 = its latest state, e.g. a frozen dying enemy): its
// cooked model (Monster1 skinned with the enemy's own palette from EnemyAnimations), or the unit cube scaled to the
// appearance size, standing on the feet position.
void AppendEnemy(const client::renderer::SceneRenderer& scene, const client::gameplay::EnemyAnimations& animations,
                 const client::gameplay::EnemyBase& enemy, float alpha, float seconds, bool hasWalpurgis,
                 std::vector<DrawItem>& out)
{
    const client::gameplay::EnemyAppearance look = enemy.Appearance();
    const math::Vec3 feet = Lerp(enemy.PreviousPosition(), enemy.Position(), alpha);
    const float enemyYaw = LerpAngle(enemy.PreviousYaw(), enemy.Yaw(), alpha);
    if (look.model == client::gameplay::EnemyModel::Walpurgis && hasWalpurgis)
    {
        AppendWalpurgis(scene, feet, enemyYaw, seconds, out);
        return;
    }
    const MeshId skinned = look.model == client::gameplay::EnemyModel::Monster1   ? MeshId::Monster1
                           : look.model == client::gameplay::EnemyModel::Monster2 ? MeshId::Monster2
                                                                                  : MeshId::Count;
    if (skinned != MeshId::Count && scene.HasModel(skinned))
    {
        // Cooked with a feet pivot facing +Z, like the player: yaw 0 faces +Z.
        DrawItem monster{skinned, {}, kWhite, animations.Palette(enemy.Id())};
        XMStoreFloat4x4(&monster.world,
                        XMMatrixRotationY(enemyYaw) *
                            XMMatrixTranslation(feet.x, feet.y - scene.Mesh(skinned).boundsMin[1], feet.z));
        out.push_back(monster);
        return;
    }
    DrawItem item{MeshId::Cube, {}, {look.color[0], look.color[1], look.color[2], look.color[3]}};
    XMStoreFloat4x4(&item.world, XMMatrixScaling(look.size.x, look.size.y, look.size.z) *
                                     XMMatrixRotationY(enemyYaw) *
                                     XMMatrixTranslation(feet.x, feet.y + 0.5f * look.size.y, feet.z));
    out.push_back(item);
}

// `seconds` is sim time (ticks + alpha), for idle motion that is not part of the replicated state.
// Arrow trails, hit spark streaks and laser aim lines are appended to `beams` (from `beamCount` on).
void BuildDrawList(game::MapId map, const LocalPlayer& player, const client::renderer::SceneRenderer& scene,
                   std::span<const XMFLOAT4X4> playerBones, const ArcherVisuals& archer,
                   const client::gameplay::HeldWeapon& sword, const client::gameplay::HeldWeapon& musket,
                   const client::gameplay::WalpLaserEffects& lasers,
                   const client::gameplay::EnemyBoltEffects& enemyBolts,
                   const client::gameplay::EnemyAnimations& enemyAnimations,
                   const client::gameplay::DungeonProps& props, const client::gameplay::RibbonGrapple& ribbon,
                   std::span<const client::gameplay::EnemyBase> enemies, float alpha, float seconds,
                   std::vector<DrawItem>& out, std::span<client::renderer::Beam> beams, std::size_t& beamCount)
{
    const bool hasWalpurgis = scene.HasModel(MeshId::WalpurgisBody) && scene.HasModel(MeshId::WalpurgisGear);

    out.clear();

    // The current map's backdrop replaces the debug grid; its floor is flat over the whole arena, so feet at
    // y = 0 stay on it.
    const MeshId mapMesh = GetMapAssets(map).mesh;
    DrawItem ground{scene.HasModel(mapMesh) ? mapMesh : MeshId::Grid, {}, kWhite};
    XMStoreFloat4x4(&ground.world, XMMatrixIdentity());
    out.push_back(ground);

    // Dungeon puzzle props (torches, exit stair) on maps that have them.
    props.AppendDraws(scene, seconds, out);
    props.AppendBeams(seconds, beams, beamCount);
    // The map's ribbon sticks, and Mami's ribbon while it is out (band from her hand, coil on the stick).
    ribbon.AppendDraws(scene, game::GetMap(map).sticks, out);

    // Player: interpolated between the last two sim ticks so motion is smooth at any refresh rate.
    const MeshId playerMesh = PlayerMeshId(player);
    DrawItem model{playerMesh, {}, kWhite, playerBones};
    XMStoreFloat4x4(&model.world, PlayerWorld(player, scene.Mesh(playerMesh), alpha));
    out.push_back(model);

    // Sword in hand (Sayaka's sabre on her grip socket).
    if (sword.IsBound() && scene.HasModel(MeshId::Sabre))
    {
        DrawItem blade{MeshId::Sabre, {}, kWhite};
        XMStoreFloat4x4(&blade.world, sword.World());
        out.push_back(blade);
    }
    // Musket in hand (Mami's, on her left-hand socket).
    if (musket.IsBound() && scene.HasModel(MeshId::Musket))
    {
        DrawItem gun{MeshId::Musket, {}, kWhite};
        XMStoreFloat4x4(&gun.world, musket.World());
        out.push_back(gun);
    }

    // Bow in hand, plus the arrow on the string while drawing. Arrows without a cooked model are thin sticks.
    if (archer.rig.IsBound() && scene.HasModel(MeshId::Bow))
    {
        DrawItem bow{MeshId::Bow, {}, kWhite};
        XMStoreFloat4x4(&bow.world, archer.rig.BowWorld());
        out.push_back(bow);
    }
    const bool arrowModel = scene.HasModel(MeshId::Arrow);
    const XMMATRIX arrowShape = arrowModel ? XMMatrixIdentity()
                                           : XMMatrixScaling(0.02f, 0.02f, client::gameplay::BowGeometry::kArrowLength);
    if (archer.rig.IsBound() && archer.rig.IsArrowNocked())
    {
        DrawItem nocked{MeshId::Arrow, {}, kWhite};
        XMStoreFloat4x4(&nocked.world, arrowShape * archer.rig.NockedArrowWorld());
        out.push_back(nocked);
    }
    const std::span<const game::Projectile> shots = archer.arrows.Slots();
    for (std::size_t slot = 0; slot < shots.size(); ++slot)
    {
        const game::Projectile& arrow = shots[slot];
        if (!arrow.active)
        {
            continue;
        }
        const math::Vec3 p = Lerp(arrow.previousPosition, arrow.position, alpha);
        const float travelled = std::max(0.0f, math::Dot(p - arrow.origin, arrow.direction));
        if (archer.ball[slot])
        {
            // A musket ball: only its yellow tracer, which shrinks away once it has struck.
            const float fade = !arrow.stopped ? 1.0f
                               : arrow.end == game::ProjectileEnd::Hit
                                   ? arrow.lingerSeconds / game::ProjectilePool::kHitLingerSeconds
                                   : 0.0f;
            client::gameplay::AppendMusketTracer(
                XMVectorSet(p.x, p.y, p.z, 1.0f),
                XMVectorSet(arrow.direction.x, arrow.direction.y, arrow.direction.z, 0.0f), travelled, fade, beams,
                beamCount);
            continue;
        }
        // In flight the arrow grows to its validated flight scale and drags a frost trail (ArrowFlightLook).
        const float scale = client::gameplay::FlightArrowScale(travelled, archer.flightScale);
        const XMVECTOR centre = XMVectorSet(p.x, p.y, p.z, 1.0f);
        const XMVECTOR direction = XMVectorSet(arrow.direction.x, arrow.direction.y, arrow.direction.z, 0.0f);
        DrawItem item{MeshId::Arrow, {}, kWhite};
        XMStoreFloat4x4(&item.world, XMMatrixScaling(scale, scale, scale) * arrowShape *
                                         client::gameplay::ArrowWorld(centre, direction));
        out.push_back(item);
        const float fade = !arrow.stopped ? 1.0f
                           : arrow.end == game::ProjectileEnd::Hit
                               ? arrow.lingerSeconds / game::ProjectilePool::kHitLingerSeconds
                               : 0.0f;
        client::gameplay::AppendArrowTrail(centre, direction, travelled, archer.arrowLength * scale, fade, beams,
                                           beamCount);
    }

    // Enemies, interpolated between the last two enemy ticks like the player; then the ones an arrow already
    // killed, frozen where they were struck until that arrow arrives.
    for (const client::gameplay::EnemyBase& enemy : enemies)
    {
        AppendEnemy(scene, enemyAnimations, enemy, alpha, seconds, hasWalpurgis, out);
    }
    for (const PendingImpact& pending : archer.pending)
    {
        if (pending.active && pending.dying)
        {
            AppendEnemy(scene, enemyAnimations, *pending.dying, 1.0f, seconds, hasWalpurgis, out);
        }
    }

    // Boss lasers: charge orb, ground marker, pillar and splash, plus the aim line while locked.
    lasers.AppendDraws(scene, out);
    lasers.AppendBeams(beams, beamCount);

    // Ranged enemy bolts: yellow balls flying at the player, popping where they land.
    enemyBolts.AppendDraws(scene, alpha, out);

    // Hit sparks last: emissive needles, core and ring, plus their streaks.
    archer.sparks.AppendDraws(scene, out);
    archer.sparks.AppendBeams(beams, beamCount);
}

// Eye and look-at point for the player's feet at `feet`: the orbit around her shoulders, blended toward the
// over-the-shoulder aim rig by orbit.aimBlend. The look-at point is on the screen centre ray.
struct CameraView
{
    math::Vec3 eye;
    math::Vec3 target;
    float fovYRadians;
};

[[nodiscard]] CameraView ComputeCameraView(const OrbitCamera& orbit, const math::Vec3& feet,
                                           const client::renderer::GpuMesh& playerMesh) noexcept
{
    const float t = orbit.aimBlend;
    const float blend = t * t * (3.0f - 2.0f * t); // smoothstep: eases out of and into both rigs
    // Look at roughly shoulder height of whatever mesh represents the player.
    const float height = playerMesh.boundsMax[1] - playerMesh.boundsMin[1];
    const math::Vec3 right{std::cos(orbit.yaw), 0.0f, -std::sin(orbit.yaw)}; // camera right on the XZ plane
    const math::Vec3 target = feet + math::Vec3{0.0f, height * 0.8f + kAimPivotLift * blend, 0.0f} +
                              right * (kAimShoulderOffset * blend);
    const float distance = orbit.distance + (kAimCameraDistance - orbit.distance) * blend;
    return {target - Forward(orbit.yaw, orbit.pitch) * distance, target,
            XM_PIDIV4 * (1.0f + (kAimFovScale - 1.0f) * blend)};
}

// The rendered camera: the orbit / aim rig, pulled in toward its look-at point in front of the first map wall
// between them, so walled rooms never put stone between the camera and the player. (The aim ray starts at the look-at
// point, ComputeAim, so pulling the eye in leaves the aim unchanged.)
[[nodiscard]] client::renderer::Camera MakeCamera(const OrbitCamera& orbit, const LocalPlayer& player,
                                                 const client::renderer::GpuMesh& playerMesh,
                                                 std::span<const game::WallBox> walls, float alpha)
{
    CameraView view = ComputeCameraView(orbit, Lerp(player.previousPosition, player.position, alpha), playerMesh);
    const collision::Segment boom{view.target, view.eye};
    float reach = 1.0f;
    for (const game::WallBox& wall : walls)
    {
        const math::Vec3& p = view.target;
        if (p.x >= wall.min.x && p.x <= wall.max.x && p.y >= wall.min.y && p.y <= wall.max.y && p.z >= wall.min.z &&
            p.z <= wall.max.z)
        {
            continue; // the look-at point is inside this box (climbing the stair's solid block): it hides nothing
        }
        collision::SweepHit hit{};
        if (!collision::SweptSphereVsAabb(boom, kCameraWallRadius, wall.min, wall.max, hit))
        {
            continue;
        }
        // The look-at point already within the margin of this box (her shoulder against it): only the box itself
        // can block, or the boom would collapse onto the look-at point.
        if (hit.t <= 0.0f && !collision::SweptSphereVsAabb(boom, 0.0f, wall.min, wall.max, hit))
        {
            continue;
        }
        reach = std::min(reach, hit.t);
    }
    const float length = math::Length(view.eye - view.target);
    if (length > 1e-4f)
    {
        reach = std::max(reach, std::min(kCameraMinBoom / length, 1.0f)); // never onto the look-at point itself
    }
    view.eye = view.target + (view.eye - view.target) * reach;
    client::renderer::Camera camera{};
    camera.position = {view.eye.x, view.eye.y, view.eye.z};
    camera.target = {view.target.x, view.target.y, view.target.z};
    camera.fovYRadians = view.fovYRadians;
    return camera;
}

// The arrow direction that hits what the screen centre shows. The camera ray (eye along the camera forward) is cast
// against the enemies and the ground; the arrow is aimed from the muzzle at the first point it meets, or at its
// end of range. With the aim camera offset beside the player the two rays only cross there, which is what keeps
// the reticle (PredictArrowEnd, from the muzzle) on the screen centre at every distance.
[[nodiscard]] math::Vec3 ComputeAim(const OrbitCamera& orbit, const math::Vec3& feet,
                                    const client::renderer::GpuMesh& playerMesh,
                                    std::span<const client::gameplay::EnemyBase> enemies,
                                    const ArrowBlockers& blockers) noexcept
{
    using Tuning = game::FrostArcherTuning;
    const math::Vec3 forward = math::Normalize(Forward(orbit.yaw, orbit.pitch));
    const CameraView view = ComputeCameraView(orbit, feet, playerMesh);
    // Start the ray at the look-at point beside the player, not at the eye: nothing between the camera and her
    // can be the target, and the range then matches the arrow's.
    const math::Vec3 origin = view.target;
    float distance = game::DistanceToGround(origin, forward, Tuning::kMaxRange);
    const collision::Segment ray{origin, origin + forward * Tuning::kMaxRange};
    for (const client::gameplay::EnemyBase& enemy : enemies)
    {
        collision::SweepHit hit{};
        if (collision::SweptSphereVsCapsule(ray, 0.0f, game::MakeEnemyCapsule(enemy.ArchetypeId(), enemy.Position()),
                                            hit))
        {
            distance = std::min(distance, hit.t * Tuning::kMaxRange);
        }
        if (enemy.AttackPhase() == game::EnemyAttackPhase::Exposed &&
            collision::SweptSphereVsCapsule(ray, 0.0f, game::LaserWeakPoint(enemy.Position(), enemy.Yaw()), hit))
        {
            distance = std::min(distance, hit.t * Tuning::kMaxRange);
        }
    }
    for (const collision::Capsule& volume : blockers.torches)
    {
        collision::SweepHit hit{};
        if (collision::SweptSphereVsCapsule(ray, 0.0f, volume, hit))
        {
            distance = std::min(distance, hit.t * Tuning::kMaxRange);
        }
    }
    for (const game::WallBox& wall : blockers.walls)
    {
        collision::SweepHit hit{};
        if (collision::SweptSphereVsAabb(ray, 0.0f, wall.min, wall.max, hit))
        {
            distance = std::min(distance, hit.t * Tuning::kMaxRange);
        }
    }
    const math::Vec3 muzzle = feet + math::Vec3{0.0f, game::CharacterBounds::kAttackHeight, 0.0f};
    const math::Vec3 toPoint = origin + forward * distance - muzzle;
    if (math::Dot(toPoint, forward) < kAimMinConvergence)
    {
        return forward; // the point is at (or behind) the muzzle: aiming at it would fire sideways
    }
    return math::Normalize(toPoint);
}

// Where an arrow released now would end, on the same path the room validates (combat::ValidateArrow from the muzzle
// along the aim): the first enemy it would strike (body or exposed weak point), else where the path meets the
// ground or its range runs out.
[[nodiscard]] math::Vec3 PredictArrowEnd(const math::Vec3& feet, const math::Vec3& aim,
                                         std::span<const client::gameplay::EnemyBase> enemies,
                                         const ArrowBlockers& blockers)
{
    using Tuning = game::FrostArcherTuning;
    std::array<combat::TargetView, game::enemy::kMaxEnemies> targets{};
    std::size_t count = 0;
    for (const client::gameplay::EnemyBase& enemy : enemies)
    {
        if (count == targets.size())
        {
            break;
        }
        combat::TargetView& view = targets[count++];
        view = {enemy.Id(), enemy.Position(), game::MakeEnemyCapsule(enemy.ArchetypeId(), enemy.Position())};
        if (enemy.AttackPhase() == game::EnemyAttackPhase::Exposed)
        {
            view.hasWeakPoint = true;
            view.weakPoint = game::LaserWeakPoint(enemy.Position(), enemy.Yaw());
        }
    }
    const math::Vec3 muzzle = feet + math::Vec3{0.0f, game::CharacterBounds::kAttackHeight, 0.0f};
    const math::Vec3 dir = math::Normalize(aim);
    float distance = game::DistanceToGround(muzzle, dir, Tuning::kMaxRange);
    if (const auto hit = combat::ValidateArrow(client::gameplay::LocalEnemyWorld::kLocalPlayerId, feet, dir,
                                               std::span(targets.data(), count)))
    {
        distance = std::min(distance, hit->timeOfImpact * Tuning::kMaxRange);
    }
    if (const auto hit = combat::ValidateArrowStatic(feet, dir, blockers.torches))
    {
        distance = std::min(distance, hit->timeOfImpact * Tuning::kMaxRange);
    }
    if (const auto wall = combat::ValidateArrowWalls(feet, dir, blockers.walls))
    {
        distance = std::min(distance, wall->timeOfImpact * Tuning::kMaxRange);
    }
    return muzzle + dir * distance;
}

// A world point in back buffer pixels (from the top-left) as `camera` sees it, or nothing behind the camera.
[[nodiscard]] std::optional<XMFLOAT2> ProjectToScreen(const math::Vec3& point, const client::renderer::Camera& camera,
                                                      float aspectRatio, UINT width, UINT height)
{
    const XMMATRIX view = XMMatrixLookAtLH(XMLoadFloat3(&camera.position), XMLoadFloat3(&camera.target),
                                           XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
    const XMMATRIX proj = XMMatrixPerspectiveFovLH(camera.fovYRadians, aspectRatio, camera.nearZ, camera.farZ);
    const XMVECTOR clip = XMVector4Transform(XMVectorSet(point.x, point.y, point.z, 1.0f), view * proj);
    const float w = XMVectorGetW(clip);
    if (w <= 1e-4f)
    {
        return std::nullopt;
    }
    return XMFLOAT2{(XMVectorGetX(clip) / w * 0.5f + 0.5f) * static_cast<float>(width),
                    (0.5f - XMVectorGetY(clip) / w * 0.5f) * static_cast<float>(height)};
}

[[nodiscard]] std::filesystem::path ExecutableDirectory()
{
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::filesystem::path(std::wstring_view(path, length)).parent_path();
}

void UpdateTitle(Window& window, game::MapId map, const LocalPlayer& player, const ArcherVisuals& archer,
                 std::size_t enemies, double fps, std::uint32_t tick, bool captured, bool enemyChase)
{
    static constexpr const wchar_t* kBowStates[] = {L"Idle", L"Draw", L"Hold", L"Release", L"Recover"};
    static constexpr const wchar_t* kMusketStates[] = {L"Idle", L"Raise", L"Aim", L"Fire", L"Recover"};
    const auto* bow = dynamic_cast<const client::gameplay::FrostArcher*>(player.playerClass.get());
    const auto* gun = dynamic_cast<const client::gameplay::MusketGunner*>(player.playerClass.get());
    const wchar_t* bowState = bow != nullptr   ? kBowStates[static_cast<int>(bow->State())]
                              : gun != nullptr ? kMusketStates[static_cast<int>(gun->State())]
                                               : L"-";
    const game::MapDefinition& mapDef = game::GetMap(map);
    const game::RoomArea* room = game::FindRoom(player.position, mapDef.rooms);

    wchar_t title[320];
    std::swprintf(title, std::size(title),
                  L"3dProject | %.0f FPS | tick %u | map %hs%hs%hs (1/2) | %.*ls / %ls | weapon %ls | shots %u hits %u | "
                  L"enemies %zu | pos (%.1f, %.1f, %.1f) | chase %ls (Num1) | %ls",
                  fps, tick, mapDef.name, room != nullptr ? " / " : "", room != nullptr ? room->name : "",
                  static_cast<int>(player.character->DisplayName().size()), player.character->DisplayName().data(),
                  ClassName(player.classType), bowState, player.attacksIssued, archer.hits, enemies, player.position.x,
                  player.position.y, player.position.z, enemyChase ? L"ON" : L"OFF",
                  captured ? L"Esc: release mouse" : L"Click: capture mouse");
    window.SetTitle(title);
}

// Makes `id` the player: its model's clips and mask, the combat class it starts with, and the props it holds (bow or
// sword on their sockets). Position, facing, hp and the camera stay. Every model was loaded at start-up, so this
// touches no GPU resource; only the clips are re-read from the .sgm.
void AssignCharacter(LocalPlayer& player, client::gameplay::CharacterId id, const std::filesystem::path& assets,
                     const client::renderer::SceneRenderer& scene, ArcherVisuals& archer,
                     client::gameplay::HeldWeapon& sword, client::gameplay::HeldWeapon& musket,
                     client::gameplay::RibbonGrapple& ribbon)
{
    player.character = client::gameplay::CreateCharacter(id);
    const client::gameplay::CharacterBase& character = *player.character;
    player.playerClass = client::gameplay::CreatePlayerClass(character);
    player.classType = player.playerClass->GetType();
    player.attackQueued = false;
    player.lastPose = client::gameplay::ActionPose::None;
    player.originAtFeet = character.OriginAtFeet() && scene.HasModel(PlayerMeshId(id));
    // Without a cooked skeleton the player stays a rigid mesh (the cube fallback has no clips either).
    if (!player.animator.Load(assets / character.ModelFile()))
    {
        OutputDebugStringW(L"[Animation] player model has no usable skeleton; the player is not animated\n");
    }
    player.animator.SetUpperBodyMask(character.UpperBodyRoots());
    player.wholeBodyMask = false;
    const bool archerClass = player.classType == game::ClassType::FrostArcher;
    if (!archer.rig.Bind(player.animator, archerClass ? character.Sockets() : client::gameplay::BowSockets{}) &&
        archerClass)
    {
        OutputDebugStringW(L"[Bow] no grip/nock sockets in the player skeleton; the bow is not shown\n");
    }
    if (!sword.Bind(player.animator, character.SwordSocket()) && !character.SwordSocket().empty())
    {
        OutputDebugStringW(L"[Sword] no sword socket in the player skeleton; the sword is not shown\n");
    }
    if (!musket.Bind(player.animator, character.MusketSocket()) && !character.MusketSocket().empty())
    {
        OutputDebugStringW(L"[Musket] no musket socket in the player skeleton; the musket is not shown\n");
    }
    // A ribbon out with the old character is dropped.
    if (!ribbon.Bind(player.animator, character) && !character.Ribbon().throwClip.empty())
    {
        OutputDebugStringW(L"[Ribbon] no ribbon hand bone in the player skeleton; the ribbon is off\n");
    }
    const std::wstring message = L"[Character] " + std::wstring(character.DisplayName()) + L" (" +
                                 ClassName(player.classType) + L")\n";
    OutputDebugStringW(message.c_str());
}

// The map's backdrop look: its sky as the clear colour plus matching distance fog, or the black void over the
// debug grid when its backdrop did not cook. Returns the clear colour to use.
[[nodiscard]] const float* ApplyMapLook(client::renderer::SceneRenderer& scene, game::MapId map) noexcept
{
    if (!scene.HasModel(GetMapAssets(map).mesh))
    {
        scene.SetAtmosphere({});
        return kClearColor;
    }
    scene.SetAtmosphere({.fogColor = {kMapSkyColor[0], kMapSkyColor[1], kMapSkyColor[2]},
                         .fogDensity = kMapFogDensity,
                         .fogStart = kMapFogStart});
    return kMapSkyColor;
}

} // namespace

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int)
{
    // Declared before Window: the window unregisters Raw Input from WM_DESTROY during its destructor.
    Input input;
    Window window;
    if (!window.Create(instance, client::platform::WindowDesc{}, &input))
    {
        MessageBoxW(nullptr, L"Failed to create the main window.", L"3dProject", MB_ICONERROR);
        return 1;
    }

    // Declared after Window so it is destroyed first (it waits for the GPU before releasing resources).
    client::renderer::GpuDevice gpu;
    client::renderer::SceneRenderer scene;
    client::renderer::TextOverlay hud; // "Count : N" in the top-left corner

    // Every selectable character's model and held props are loaded up front (keys 3 / M switch at run time); the game
    // starts as Madoka. The character's model drives both the mesh and the clips.
    LocalPlayer player;
    const std::filesystem::path assets = ExecutableDirectory() / L"assets";
    const auto madoka = client::gameplay::CreateCharacter(client::gameplay::CharacterId::Madoka);
    const auto sayaka = client::gameplay::CreateCharacter(client::gameplay::CharacterId::Sayaka);
    const auto mami = client::gameplay::CreateCharacter(client::gameplay::CharacterId::Mami);
    client::renderer::SceneModels models{.player = assets / madoka->ModelFile(),
                                         .player2 = assets / sayaka->ModelFile(),
                                         .player3 = assets / mami->ModelFile(),
                                         .mapTest = assets / GetMapAssets(game::MapId::Test).file,
                                         .mapDungeonTest2 = assets / GetMapAssets(game::MapId::DungeonTest2).file,
                                         .mapDungeonTest3 = assets / GetMapAssets(game::MapId::DungeonTest3).file,
                                         .walpurgisBody = assets / kWalpurgisBodyFile,
                                         .walpurgisGear = assets / kWalpurgisGearFile,
                                         .hitSparkBurst = assets / kHitSparkBurstFile,
                                         .hitSparkCore = assets / kHitSparkCoreFile,
                                         .hitSparkRing = assets / kHitSparkRingFile,
                                         .musketSparkStar = assets / kMusketSparkStarFile,
                                         .musketSparkRays = assets / kMusketSparkRaysFile,
                                         .walpLaserBeam = assets / kWalpLaserBeamFile,
                                         .walpLaserCharge = assets / kWalpLaserChargeFile,
                                         .walpLaserMarker = assets / kWalpLaserMarkerFile,
                                         .walpLaserImpact = assets / kWalpLaserImpactFile,
                                         .walpLaserWeakPoint = assets / kWalpLaserWeakPointFile,
                                         .monster1 = assets / kMonster1File,
                                         .monster2 = assets / kMonster2File,
                                         .enemyBolt = assets / kEnemyBoltFile,
                                         .torchStand = assets / kDungeonPropFiles.torchStand,
                                         .torchFlame = assets / kDungeonPropFiles.torchFlame,
                                         .upstair = assets / kDungeonPropFiles.upstair,
                                         .upstairGlow = assets / kDungeonPropFiles.upstairGlow,
                                         .upstairSeal = assets / kDungeonPropFiles.upstairSeal,
                                         .portalFrame = assets / kDungeonPropFiles.portalFrame,
                                         .portalVeil = assets / kDungeonPropFiles.portalVeil,
                                         .ribbonBand = assets / kRibbonBandFile,
                                         .ribbonCoil = assets / kRibbonCoilFile,
                                         .stick = assets / kStickFile};
    models.grid.halfExtent = game::MovementTuning::kArenaHalfExtent; // the border is where the server clamps
    for (const client::gameplay::CharacterBase* character : {madoka.get(), sayaka.get(), mami.get()})
    {
        const client::gameplay::WeaponModels weapons = character->Weapons();
        if (!weapons.bow.empty())
        {
            models.bow = assets / weapons.bow;
            models.arrow = assets / weapons.arrow;
        }
        if (!weapons.sword.empty())
        {
            models.sabre = assets / weapons.sword;
        }
        if (!weapons.musket.empty())
        {
            models.musket = assets / weapons.musket;
        }
    }

    if (!gpu.Initialize(window.Handle(), window.ClientWidth(), window.ClientHeight()) ||
        !scene.Initialize(gpu, ExecutableDirectory() / L"shaders", models) ||
        !hud.Initialize(gpu.Device(), ExecutableDirectory() / L"shaders"))
    {
        MessageBoxW(window.Handle(), L"Failed to initialize DirectX 12. See the debugger output for details.",
                    L"3dProject", MB_ICONERROR);
        return 1;
    }
    game::MapId currentMap = game::kDefaultMap; // DungeonTest3; keys 1 / 2 / 4 switch (EnterMap below)
    const float* clearColor = ApplyMapLook(scene, currentMap);

    // Assigned as the player: the combat class comes from the character (PlayerClass.cpp).
    ArcherVisuals archer;
    client::gameplay::HeldWeapon sword;  // Sayaka's sabre on her grip socket
    client::gameplay::HeldWeapon musket; // Mami's musket in her left hand
    client::gameplay::RibbonGrapple ribbon; // Mami's ribbon (RMB: aim at a stick, release to throw and be pulled)
    AssignCharacter(player, client::gameplay::CharacterId::Madoka, assets, scene, archer, sword, musket, ribbon);
    // Flying arrow size guard (BowRig.h ArrowFlightLook): the enlargement is checked against the cooked arrow's
    // real length and cancelled when the result would be too big or too small.
    if (scene.HasModel(MeshId::Arrow))
    {
        const client::renderer::GpuMesh& arrowMesh = scene.Mesh(MeshId::Arrow);
        archer.arrowLength = arrowMesh.boundsMax[2] - arrowMesh.boundsMin[2];
    }
    archer.flightScale =
        client::gameplay::ValidatedFlightScale(archer.arrowLength, client::gameplay::ArrowFlightLook::kScale);
    {
        char message[160];
        std::snprintf(message, sizeof(message), "[Bow] flying arrow: %.2f m x %.2f = %.2f m%s\n", archer.arrowLength,
                      archer.flightScale, archer.arrowLength * archer.flightScale,
                      archer.flightScale == client::gameplay::ArrowFlightLook::kScale
                          ? ""
                          : " (enlargement cancelled: outside the ArrowFlightLook length bounds)");
        OutputDebugStringA(message);
    }
    OrbitCamera orbit;
    std::vector<DrawItem> drawList;
    client::gameplay::LocalEnemyWorld enemyWorld(currentMap); // offline enemy authority until networked
    client::gameplay::KillCounter killCounter(client::gameplay::LocalEnemyWorld::kLocalPlayerId); // HUD Count
    client::gameplay::WalpLaserEffects lasers;      // boss laser presentation (from the replicated phase)
    client::gameplay::EnemyBoltEffects enemyBolts;  // ranged enemy bolts (flown from S2C_EnemyBoltFire / Hit)
    client::gameplay::EnemyAnimations enemyAnimations; // Monster1/2 idle/walk per enemy (from the replicated motion)
    if (!enemyAnimations.Load(client::gameplay::EnemyModel::Monster1, assets / kMonster1File, "M1_Idle", "M1_Walk"))
    {
        OutputDebugStringA("[Client] Monster1.sgm has no M1_Idle/M1_Walk skeleton: melee enemies stay in bind pose\n");
    }
    if (!enemyAnimations.Load(client::gameplay::EnemyModel::Monster2, assets / kMonster2File, "M2_Idle", "M2_Walk"))
    {
        OutputDebugStringA("[Client] Monster2.sgm has no M2_Idle/M2_Walk skeleton: ranged enemies stay in bind pose\n");
    }
    client::gameplay::AimReticle reticle;           // bow reticle (HUD), from the draw state and the aim
    client::gameplay::DungeonProps props;           // puzzle torches + exit stair (shown state of the room's puzzle)
    client::gameplay::MapTransitionCutscene cutscene; // up the open stair and out of the next map's gate
    props.Load(game::GetMap(currentMap));
    if (cutscene.StartMapArrival(game::GetMap(currentMap)))
    {
        // The game begins with her stepping out of the first map's gate, the picture fading in.
        FrameMapEntry(cutscene, game::GetMap(currentMap), player, orbit);
    }
    // Shot-stopping static volumes for the aim and the reticle (CollectStaticVolumes), refreshed every frame: torches
    // rise and dartboards move.
    StaticVolumes staticVolumes{};
    std::size_t staticVolumeCount = 0;
    bool enemyChase = true;                         // Numpad 1 toggles
    // Up to two items per enemy (Walpurgis: body + gear), so the list never reallocates mid-frame.
    // Dying enemies held for their arrow add up to two more per arrow; each spark burst draws up to three parts,
    // each boss laser up to four (orb, marker or pillar + splash), each enemy bolt one.
    drawList.reserve(2 * game::enemy::kMaxEnemies + 3 * game::ProjectilePool::kCapacity +
                     3 * client::gameplay::HitSparkEffects::kMaxBursts +
                     4 * client::gameplay::WalpLaserEffects::kMaxLasers + game::enemy::kMaxBolts + 1 + // + musket
                     2 * game::TorchPuzzle::kMaxTorches + 5 * 2 + 2 * 2 + 4 + // stairs: 3 + gate 2; gates: 2
                     game::maps::kTestSticks.size() + 2 + // ribbon sticks, band + coil
                     4 * game::DartGallery::kCount + 2 * 2); // dartboards (four rings each), exit gates
    std::array<client::renderer::Beam, client::renderer::SceneRenderer::kMaxBeams> beams{};
    bool ribbonHeld = false;                        // RMB was down last frame (Mami aiming her ribbon)
    std::optional<game::RibbonTarget> ribbonAim;    // the stick a throw would catch now (while aiming)

    Clock clock;
    double previous = clock.Seconds();
    double accumulator = 0.0;
    std::uint32_t tick = 0;

    double titleTimer = 0.0;
    std::uint32_t framesSinceTitle = 0;

    for (;;)
    {
        input.BeginFrame();
        if (!window.PumpMessages())
        {
            break;
        }

        const double now = clock.Seconds();
        const double frameSeconds = std::min(now - previous, kMaxFrameSeconds);
        previous = now;

        UpdateFrameInput(input, orbit, player);
        // Character switch in place, not while a cutscene moves her: top-row 3 cycles Madoka -> Sayaka -> Mami, M
        // picks Mami. An action in progress is dropped with the old class (a drawn arrow is not fired, a slash not
        // landed).
        if (!cutscene.ControlsPlayer())
        {
            const client::gameplay::CharacterId current = player.character->GetId();
            client::gameplay::CharacterId next = current;
            if (input.WasPressed('3'))
            {
                next = client::gameplay::NextCharacter(current);
            }
            else if (input.WasPressed('M'))
            {
                next = client::gameplay::CharacterId::Mami;
            }
            if (next != current)
            {
                AssignCharacter(player, next, assets, scene, archer, sword, musket, ribbon);
            }
        }
        // Skip the arrival (G): the walk out of the gate ends at once, with her on the spawn and the camera behind
        // her, where the outro would have left them. The fade, the bars and the veil flare go with it.
        if (input.WasPressed('G') && cutscene.SkipArrival())
        {
            const game::StairClimbPose end = cutscene.ArrivalEndPose();
            player.position = end.feet;
            player.previousPosition = end.feet;
            player.facingYaw = end.yaw;
            player.previousFacingYaw = end.yaw;
            player.verticalVelocity = 0.0f;
            const client::gameplay::CutsceneCamera framing = cutscene.ArrivalEndCamera();
            orbit.yaw = framing.yaw;
            orbit.pitch = framing.pitch;
            orbit.distance = framing.distance;
            orbit.aimBlend = 0.0f;
            OutputDebugStringA("[Map] arrival cutscene skipped\n");
        }
        const client::renderer::GpuMesh& playerMesh = scene.Mesh(PlayerMeshId(player));
        // Mami's ribbon (RibbonGrapple): hold RMB to aim (aim camera, a marker on the stick it would catch), release
        // to throw. A tap throws at whatever the screen centre points at. Not while the ribbon or a cutscene owns her,
        // nor mid-slash. Releasing the mouse (Esc) reels a ribbon still in flight back in.
        const game::MapDefinition& ribbonMap = game::GetMap(currentMap);
        const bool ribbonInput = ribbon.Available() && input.IsMouseCaptured() && !cutscene.ControlsPlayer() &&
                                 !ribbon.ControlsPlayer();
        const bool ribbonAiming = ribbonInput && input.IsDown(MouseButton::Right);
        const bool ribbonReleased = ribbonInput && !input.IsDown(MouseButton::Right) &&
                                    (ribbonHeld || input.WasPressed(MouseButton::Right));
        ribbonHeld = ribbonAiming;
        ribbonAim.reset();
        if (ribbonAiming || ribbonReleased)
        {
            const CameraView view = ComputeCameraView(orbit, player.position, playerMesh);
            ribbonAim = game::FindRibbonTarget(view.target, math::Normalize(Forward(orbit.yaw, orbit.pitch)),
                                               ribbon.HandPosition(), ribbonMap.sticks, ribbonMap.walls);
        }
        // Not mid-slash, and not with the musket raised (its release would fire the moment the ribbon lets her go).
        const bool classFree = !player.playerClass ||
                               (player.playerClass->Limits().allowMove && !player.playerClass->Aim().readied);
        if (ribbonReleased && ribbonAim && classFree &&
            ribbon.Throw(*ribbonAim, ribbonMap.sticks[ribbonAim->stick], player.position))
        {
            char message[96];
            std::snprintf(message, sizeof(message), "[Ribbon] throw at stick %u, %.1f m, wrap height %.2f m\n",
                          static_cast<unsigned>(ribbonAim->stick), ribbonAim->distance, ribbonAim->wrapPoint.y);
            OutputDebugStringA(message);
        }
        if (!input.IsMouseCaptured())
        {
            ribbon.Cancel();
        }
        {
            // Aim camera: in while a ranged class holds the button or has its shot readied (arrow on the string,
            // musket up), and through the shot's follow-through, so a quick shot does not bounce the camera out and
            // back in; and while Mami aims her ribbon.
            const client::gameplay::AimState aim =
                player.playerClass ? player.playerClass->Aim() : client::gameplay::AimState{};
            const bool aiming = ribbonAiming || (aim.ranged && input.IsMouseCaptured() &&
                                                 (input.IsDown(MouseButton::Left) || aim.readied || aim.followThrough));
            const float step = 1.0f - std::exp(-kAimBlendRate * static_cast<float>(frameSeconds));
            orbit.aimBlend += ((aiming ? 1.0f : 0.0f) - orbit.aimBlend) * step;
            staticVolumeCount = CollectStaticVolumes(enemyWorld, player.classType, staticVolumes);
            orbit.aim = ComputeAim(orbit, player.position, playerMesh, enemyWorld.Enemies(),
                                   {std::span(staticVolumes.data(), staticVolumeCount), game::GetMap(currentMap).walls});
        }
        if (cutscene.ControlsPlayer())
        {
            // The cutscene frames itself (the climb from the side of the flight; the arrival from in front of her,
            // then round behind her), the mouse ignored.
            const client::gameplay::CutsceneCamera framing = cutscene.Camera();
            const float step = 1.0f - std::exp(-framing.rate * static_cast<float>(frameSeconds));
            orbit.yaw = WrapAngle(orbit.yaw + WrapAngle(framing.yaw - orbit.yaw) * step);
            orbit.pitch += (framing.pitch - orbit.pitch) * step;
            orbit.distance += (framing.distance - orbit.distance) * step;
            orbit.aimBlend += (0.0f - orbit.aimBlend) * step;
        }
        props.SetPortalFlare(cutscene.VeilFlare());
        if (input.WasPressed(VK_NUMPAD1))
        {
            enemyChase = !enemyChase;
        }
        if (input.WasPressed(VK_F9) && !cutscene.Active())
        {
            // Test shortcut: the dart gallery cleared (every shown board bursts, the gated torches rise) and every
            // puzzle torch catches at once (offline room first, then the shown flames), so the exit opens without
            // aiming a shot.
            if (enemyWorld.DebugClearDarts())
            {
                for (std::size_t i = 0; i < game::DartGallery::kCount; ++i)
                {
                    props.BreakDart(i, archer.sparks);
                }
            }
            props.SyncDarts(enemyWorld.Darts(), archer.sparks);
            for (std::size_t i = 0; i < enemyWorld.Torches().TorchCount(); ++i)
            {
                if (enemyWorld.DebugLightTorch(i))
                {
                    props.Ignite(i, archer.sparks);
                }
            }
        }

        // Map switch (top-row number keys): 1 = Test, 2 = DungeonTest2, 4 = DungeonTest3; or the open exit stair
        // (DungeonProps: every torch lit; open from the start on a map without torches). Stepping on its pad starts
        // the exit cutscene (MapTransitionCutscene): she climbs, the screen goes black, and only then is the exit map
        // loaded here; the picture fades back in on it, with her climbing out of its stairwell or walking out of its
        // gate if it has one (either way in). Offline this is a local load: the map's enemies replace the old ones,
        // its backdrop and fog take over, and the player restarts at the origin (clear of every map's walls, checked
        // by CommonTests MapTables) facing its spawn yaw, or at its stairwell / gate.
        if (!cutscene.Active())
        {
            if (const game::StairSpot* exit = props.ExitReached(player.position))
            {
                ribbon.Reset();
                cutscene.Start(*exit, player.position);
                OutputDebugStringA("[Map] exit stair: cutscene started\n");
            }
            else if (const game::ExitGateSpot* gate = props.GateReached(player.position);
                     gate != nullptr && !ribbon.ControlsPlayer())
            {
                ribbon.Reset();
                cutscene.Start(*gate, player.position);
                OutputDebugStringA("[Map] exit gate: cutscene started\n");
            }
        }
        const bool exitDue = cutscene.MapSwitchDue();
        const bool keysAllowed = !cutscene.ControlsPlayer();
        const game::MapId requestedMap =
            exitDue ? (game::IsValidMap(cutscene.ExitMap()) ? static_cast<game::MapId>(cutscene.ExitMap()) : currentMap)
            : keysAllowed && input.WasPressed('1') ? game::MapId::Test
            : keysAllowed && input.WasPressed('2') ? game::MapId::DungeonTest2
            : keysAllowed && input.WasPressed('4') ? game::MapId::DungeonTest3
                                                   : currentMap;
        const bool mapChanged = requestedMap != currentMap;
        if (mapChanged)
        {
            currentMap = requestedMap;
            enemyWorld.LoadMap(currentMap);
            props.Load(game::GetMap(currentMap));
            archer.pending = {}; // the old map's dying enemies, sparks and lasers go with it
            ribbon.Reset();      // its sticks too
            archer.sparks.Clear();
            lasers.Clear();
            enemyBolts.Clear();
            enemyAnimations.Clear();
            player.hp = enemyWorld.PlayerHp(); // entering a map restores full health
            clearColor = ApplyMapLook(scene, currentMap);
            player.position = {0.0f, 0.0f, 0.0f};
            player.previousPosition = player.position;
            player.verticalVelocity = 0.0f;
            const std::string message = std::string("[Map] entered ") + game::GetMap(currentMap).name + "\n";
            OutputDebugStringA(message.c_str());
        }
        if (exitDue || mapChanged)
        {
            // Into the new map: up its stairwell or out of its gate if it has one (by the stair or the number keys
            // alike), else the stair's plain fade in.
            const game::MapDefinition& entered = game::GetMap(currentMap);
            if (exitDue)
            {
                cutscene.OnMapSwitched(entered);
            }
            else
            {
                (void)cutscene.StartMapArrival(entered);
            }
            FrameMapEntry(cutscene, entered, player, orbit);
        }

        accumulator += frameSeconds;
        int ticksThisFrame = 0;
        while (accumulator >= game::kTickSeconds && ticksThisFrame < kMaxTicksPerFrame)
        {
            Outgoing outgoing;
            if (cutscene.ControlsPlayer())
            {
                CutsceneTick(cutscene, player); // the climb / the walk out of the gate moves her; nothing is fired
                if (cutscene.SteppedThroughVeil())
                {
                    // Out through the veil: sparks thrown forward off its face, across the opening.
                    const game::PortalSpot& gate = cutscene.Portal();
                    const math::Vec3 forward{std::sin(gate.yaw), 0.0f, std::cos(gate.yaw)};
                    const math::Vec3 across{forward.z, 0.0f, -forward.x};
                    for (int k = -1; k <= 1; ++k)
                    {
                        const auto kf = static_cast<float>(k);
                        const math::Vec3 at =
                            gate.position + across * (0.55f * kf) + forward * 0.1f + math::Vec3{0.0f, 0.7f + 0.35f * kf * kf, 0.0f};
                        archer.sparks.Spawn(at, forward * -1.0f, kPortalSparkScale);
                    }
                }
            }
            else if (ribbon.ControlsPlayer())
            {
                cutscene.Tick(static_cast<float>(game::kTickSeconds)); // the fade in, if one is running
                const client::gameplay::RibbonPhase before = ribbon.Phase();
                RibbonTick(ribbon, player, game::GetMap(currentMap).walls); // thrown, wrapped, pulled; nothing fired
                if (before != ribbon.Phase())
                {
                    static constexpr const char* kPhases[] = {"Idle", "Throw", "Cast", "Wrap", "Pull", "Release"};
                    char message[96];
                    std::snprintf(message, sizeof(message), "[Ribbon] %s -> %s at (%.2f, %.2f, %.2f)\n",
                                  kPhases[static_cast<int>(before)], kPhases[static_cast<int>(ribbon.Phase())],
                                  player.position.x, player.position.y, player.position.z);
                    OutputDebugStringA(message);
                }
            }
            else
            {
                cutscene.Tick(static_cast<float>(game::kTickSeconds)); // the fade in, if one is running
                SimTick(input, orbit, player, tick, clock.Milliseconds(), game::GetMap(currentMap).walls, outgoing);
                ribbon.Tick(static_cast<float>(game::kTickSeconds), player.position); // a released ribbon unwinding
                SendAttack(outgoing, player, orbit, enemyWorld, archer, musket, lasers, killCounter, props,
                           game::GetMap(currentMap).walls, tick);
            }
            std::array<game::ProjectileImpact, game::ProjectilePool::kCapacity> impacts{};
            const std::size_t impactCount = archer.arrows.Tick(static_cast<float>(game::kTickSeconds), impacts);
            OnArrowImpacts(std::span(impacts.data(), impactCount), archer, lasers, props);
            // Enemy bolts already in flight move first, as the room moves them before its enemies act. Then the
            // enemies tick after the player, on the same fixed dt, and chase where the player is now. What the room
            // would send comes back as packets: bolts fired and landed, and attacks that cost hp as S2C_PlayerHit
            // (the hp it holds, plus a spark burst on the player).
            (void)enemyBolts.Tick(static_cast<float>(game::kTickSeconds), {});
            client::gameplay::EnemyTickPackets enemyPackets;
            enemyWorld.Tick(player.position, enemyChase && !cutscene.ControlsPlayer(), tick, static_cast<float>(game::kTickSeconds), enemyPackets);
            props.SyncDarts(enemyWorld.Darts(), archer.sparks); // the gallery's run and clock, as the room holds them
            for (const net::S2C_EnemyBoltFire& fire : enemyPackets.boltFires.View())
            {
                enemyBolts.OnFire(fire);
            }
            for (const net::S2C_EnemyBoltHit& hit : enemyPackets.boltHits.View())
            {
                enemyBolts.OnHit(hit);
                char message[96];
                std::snprintf(message, sizeof(message), "[Combat] player struck by bolt %u of %08X: -%u hp\n",
                              hit.sequence, hit.enemyId, static_cast<unsigned>(hit.damage));
                OutputDebugStringA(message);
            }
            for (const net::S2C_PlayerHit& hit : enemyPackets.playerHits.View())
            {
                player.hp = hit.hp;
                archer.sparks.Spawn(player.position + math::Vec3{0.0f, game::CharacterBounds::kAttackHeight, 0.0f},
                                    {0.0f, -1.0f, 0.0f}, kPlayerHitSparkScale);
                char message[96];
                std::snprintf(message, sizeof(message), "[Combat] player hit by %08X: -%u hp -> %u\n", hit.attackerId,
                              static_cast<unsigned>(hit.damage), static_cast<unsigned>(hit.hp));
                OutputDebugStringA(message);
            }
            ++tick;
            ++ticksThisFrame;
            accumulator -= game::kTickSeconds;
            input.ClearTransient(); // edges belong to the first tick only
        }
        if (ticksThisFrame == kMaxTicksPerFrame)
        {
            accumulator = 0.0; // dropped time: better to slow down than to never catch up
        }

        if (window.ConsumeResize() && !gpu.Resize(window.ClientWidth(), window.ClientHeight()))
        {
            MessageBoxW(window.Handle(), L"Swap chain resize failed.", L"3dProject", MB_ICONERROR);
            break;
        }

        if (window.IsMinimized())
        {
            Sleep(10); // nothing to present; the sim (and later the net worker) still advances
        }
        else
        {
            const auto alpha = static_cast<float>(accumulator / game::kTickSeconds);
            player.animator.Evaluate();
            const auto* bow = dynamic_cast<const client::gameplay::FrostArcher*>(player.playerClass.get());
            archer.rig.Update(player.animator, PlayerWorld(player, playerMesh, alpha),
                              bow != nullptr && bow->IsArrowNocked(), static_cast<float>(frameSeconds));
            sword.Update(player.animator, PlayerWorld(player, playerMesh, alpha));
            musket.Update(player.animator, PlayerWorld(player, playerMesh, alpha));
            ribbon.Update(player.animator, PlayerWorld(player, playerMesh, alpha));
            lasers.Update(enemyWorld.Enemies(), static_cast<float>(frameSeconds), archer.sparks);
            enemyAnimations.Update(enemyWorld.Enemies(), static_cast<float>(frameSeconds),
                                   static_cast<float>(game::kTickSeconds));
            props.Update(static_cast<float>(frameSeconds), archer.sparks);
            archer.sparks.Update(static_cast<float>(frameSeconds));
            const auto simSeconds = static_cast<float>((tick + static_cast<double>(alpha)) * game::kTickSeconds);
            std::size_t beamCount = 0;
            if (bow != nullptr)
            {
                archer.rig.AppendStringBeams(beams, beamCount);
            }
            BuildDrawList(currentMap, player, scene, player.animator.Palette(), archer, sword, musket, lasers, enemyBolts,
                          enemyAnimations, props, ribbon,
                          enemyWorld.Enemies(), alpha, simSeconds, drawList, beams, beamCount);

            const client::renderer::Camera camera = MakeCamera(orbit, player, playerMesh, game::GetMap(currentMap).walls, alpha);
            ID3D12GraphicsCommandList* list = gpu.BeginFrame(clearColor);
            scene.Render(list, gpu.FrameIndex(), gpu.AspectRatio(), camera, drawList, std::span(beams.data(), beamCount));

            // Shot reticle (bow and musket): on the point a shot released now would reach, ticks closing in with the
            // draw / the raise. Shown only while the mouse is captured (the player is aiming with it).
            const client::gameplay::AimState aim =
                player.playerClass ? player.playerClass->Aim() : client::gameplay::AimState{};
            reticle.Update(aim.readied, aim.progress, static_cast<float>(frameSeconds));
            // + the cutscene's two letterbox bars and its full-screen fade.
            // + the ribbon's centre dot and target marker (dot + four ticks).
            std::array<client::renderer::OverlayShape, client::gameplay::AimReticle::kShapeCount + 3 + 6> reticleShapes{};
            std::size_t reticleCount = 0;
            if (aim.ranged && input.IsMouseCaptured() && !cutscene.ControlsPlayer())
            {
                const math::Vec3 feet = Lerp(player.previousPosition, player.position, alpha);
                const ArrowBlockers blockers{std::span(staticVolumes.data(), staticVolumeCount),
                                             game::GetMap(currentMap).walls};
                const math::Vec3 arrowEnd = PredictArrowEnd(
                    feet, ComputeAim(orbit, feet, playerMesh, enemyWorld.Enemies(), blockers), enemyWorld.Enemies(),
                    blockers);
                if (const auto screen = ProjectToScreen(arrowEnd, camera, gpu.AspectRatio(), gpu.Width(), gpu.Height()))
                {
                    reticleCount = reticle.AppendShapes(*screen, reticleShapes);
                }
            }

            // Ribbon aim: a small dot on the screen centre; on the stick a throw would catch, a gold dot boxed by four
            // ticks at the wrap point.
            if (ribbonAiming)
            {
                const XMFLOAT2 centre{static_cast<float>(gpu.Width()) * 0.5f, static_cast<float>(gpu.Height()) * 0.5f};
                reticleShapes[reticleCount++] = {.kind = client::renderer::OverlayShape::Kind::Dot,
                                                 .a = centre,
                                                 .size = 2.5f,
                                                 .color = {1.0f, 1.0f, 1.0f, 0.9f}};
                if (ribbonAim)
                {
                    if (const auto at = ProjectToScreen(ribbonAim->wrapPoint, camera, gpu.AspectRatio(), gpu.Width(),
                                                        gpu.Height()))
                    {
                        constexpr XMFLOAT4 kGold{1.0f, 0.78f, 0.18f, 1.0f};
                        constexpr float kInner = 9.0f;
                        constexpr float kOuter = 17.0f;
                        reticleShapes[reticleCount++] = {.kind = client::renderer::OverlayShape::Kind::Dot,
                                                         .a = *at,
                                                         .size = 4.5f,
                                                         .color = kGold};
                        const XMFLOAT2 dirs[] = {{1.0f, 1.0f}, {-1.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, -1.0f}};
                        for (const XMFLOAT2& d : dirs)
                        {
                            reticleShapes[reticleCount++] = {
                                .kind = client::renderer::OverlayShape::Kind::Line,
                                .a = {at->x + d.x * kInner, at->y + d.y * kInner},
                                .b = {at->x + d.x * kOuter, at->y + d.y * kOuter},
                                .size = 2.0f,
                                .color = kGold};
                        }
                    }
                }
            }

            // HUD at 11 o'clock: the monster kill count (the room's authoritative value once it answered), the
            // player's health and, on a map with the boss, hers (0 while she is dead and waiting to respawn).
            char killText[32];
            const int killLength = std::snprintf(killText, sizeof(killText), "Count : %u", killCounter.Count());
            char hpText[32];
            const int hpLength = std::snprintf(hpText, sizeof(hpText), "HP : %u", static_cast<unsigned>(player.hp));
            const bool bossMap = std::ranges::any_of(game::GetMap(currentMap).enemySpawns, [](const game::EnemySpawn& s) {
                return s.archetype == game::EnemyArchetypeId::Walpurgis;
            });
            unsigned bossHp = 0;
            for (const client::gameplay::EnemyBase& enemy : enemyWorld.Enemies())
            {
                if (enemy.ArchetypeId() == game::EnemyArchetypeId::Walpurgis)
                {
                    bossHp = enemy.Hp();
                }
            }
            char bossText[32];
            const int bossLength = std::snprintf(bossText, sizeof(bossText), "BOSS HP : %u", bossHp);
            // On a puzzle map: how many torches burn, then "STAIR OPEN" / "GATE OPEN" once all do. On a gallery map:
            // how many boards are down while it runs, "DART CLEAR" after.
            char puzzleText[32];
            const int puzzleLength =
                props.Solved() ? std::snprintf(puzzleText, sizeof(puzzleText), "%s",
                                               game::GetMap(currentMap).exitGates.empty() ? "STAIR OPEN" : "GATE OPEN")
                               : std::snprintf(puzzleText, sizeof(puzzleText), "TORCH : %zu/%zu", props.LitCount(),
                                               props.TorchCount());
            char dartText[32];
            const int dartLength =
                props.Darts().Cleared()
                    ? std::snprintf(dartText, sizeof(dartText), "DART CLEAR")
                    : std::snprintf(dartText, sizeof(dartText), "DART : %zu/%zu", props.DartsBroken(),
                                    game::DartGallery::kCount);
            constexpr float kHudLine = 10.0f * kHudDot; // 7-dot glyphs + 3 dots of spacing
            std::array<client::renderer::OverlayText, 5> hudText{};
            std::size_t hudCount = 0;
            const auto addLine = [&](const char* text, int length) {
                hudText[hudCount] = {.text = std::string_view(text, static_cast<std::size_t>(std::max(length, 0))),
                                     .x = kHudMargin,
                                     .y = kHudMargin + static_cast<float>(hudCount) * kHudLine,
                                     .dot = kHudDot};
                ++hudCount;
            };
            addLine(killText, killLength);
            addLine(hpText, hpLength);
            if (bossMap)
            {
                addLine(bossText, bossLength);
            }
            if (props.TorchCount() > 0)
            {
                addLine(puzzleText, puzzleLength);
            }
            if (props.Darts().Running() || props.Darts().Cleared())
            {
                addLine(dartText, dartLength);
            }
            // Cutscene: black bars over the top and bottom of the picture, then the fade over everything (the HUD
            // too). Both drawn after the text.
            const float screenW = static_cast<float>(gpu.Width());
            const float screenH = static_cast<float>(gpu.Height());
            if (const float bars = cutscene.Letterbox(); bars > 0.0f)
            {
                const float barH = screenH * client::gameplay::MapTransitionCutscene::kLetterboxHeight * bars;
                const auto bar = [&](float y0, float y1) {
                    return client::renderer::OverlayShape{.kind = client::renderer::OverlayShape::Kind::Rect,
                                                          .a = {0.0f, y0},
                                                          .b = {screenW, y1},
                                                          .color = {0.0f, 0.0f, 0.0f, 1.0f},
                                                          .outline = 0.0f,
                                                          .overText = true};
                };
                reticleShapes[reticleCount++] = bar(0.0f, barH);
                reticleShapes[reticleCount++] = bar(screenH - barH, screenH);
            }
            if (const float black = cutscene.Blackness(); black > 0.0f)
            {
                reticleShapes[reticleCount++] = {.kind = client::renderer::OverlayShape::Kind::Rect,
                                                 .a = {0.0f, 0.0f},
                                                 .b = {screenW, screenH},
                                                 .color = {0.0f, 0.0f, 0.0f, black},
                                                 .outline = 0.0f,
                                                 .overText = true};
            }
            hud.Draw(list, gpu.FrameIndex(), gpu.Width(), gpu.Height(), std::span(hudText.data(), hudCount),
                     std::span(reticleShapes.data(), reticleCount));
            gpu.EndFrame(/*vsync=*/true);
        }

        ++framesSinceTitle;
        titleTimer += frameSeconds;
        if (titleTimer >= kTitleRefreshSeconds)
        {
            UpdateTitle(window, currentMap, player, archer, enemyWorld.Enemies().size(), framesSinceTitle / titleTimer,
                        tick, input.IsMouseCaptured(), enemyChase);
            titleTimer = 0.0;
            framesSinceTitle = 0;
        }
    }

    gpu.WaitIdle();
    return 0;
}
