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
// Scene: black void, the selected character's Soulgem-cooked model (cube if missing), white world spheres,
// enemies as white cubes (EnemyBase default appearance) that chase the player (LocalEnemyWorld, offline),
// third-person orbit camera. The Frost Archer holds Bow.sgm on her grip socket; its string is a dynamic beam pair.
// Controls: LMB = capture mouse / primary attack (archer: hold to draw, release to shoot; while held the player
//           turns with the mouse), Esc = release mouse
//           (cancels a draw), WASD = move (camera-relative), Left Shift (held) = run, Space = jump,
//           mouse = orbit, wheel = zoom, Alt+F4 = quit.
//           Numpad 1 = toggle enemy chase.
//           Tab = switch class (disabled: kAllowClassSwitch).

#include "Animation/Animator.h"
#include "Common/Game/CombatClass.h"
#include "Common/Game/Movement.h"
#include "Common/Game/Projectile.h"
#include "Common/Game/SimConfig.h"
#include "Common/Net/Packets.h"
#include "Gameplay/BowRig.h"
#include "Gameplay/Characters/CharacterBase.h"
#include "Gameplay/Enemies/EnemyBase.h"
#include "Gameplay/Enemies/LocalEnemyWorld.h"
#include "Gameplay/FrostArcher.h"
#include "Gameplay/PlayerClass.h"
#include "Platform/Clock.h"
#include "Platform/Input.h"
#include "Platform/Window.h"
#include "Renderer/GpuDevice.h"
#include "Renderer/SceneRenderer.h"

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
#include <span>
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
constexpr float kClearColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};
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
    client::animation::Animator animator; // clip state advances in SimTick; palette is built per rendered frame
    std::unique_ptr<client::gameplay::CharacterBase> character; // who: model, clips, starting class
    std::unique_ptr<client::gameplay::PlayerClass> playerClass;  // what: combat kit (from the character)
    game::ClassType classType = game::ClassType::FrostArcher;
    std::uint32_t attacksIssued = 0;
};

// Frost Archer presentation: the bow in hand and every arrow in flight (client prediction).
struct ArcherVisuals
{
    client::gameplay::BowRig rig;
    game::ProjectilePool arrows;
    std::uint32_t hits = 0;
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
};

struct WorldSphere
{
    math::Vec3 center;
    float radius;
};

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
    return type == game::ClassType::FrostArcher ? L"Frost Archer" : L"Lightning Swordsman";
}

// Static props: an inner ring, an outer ring and a few large landmarks so motion is readable in the void.
[[nodiscard]] std::vector<WorldSphere> BuildWorldSpheres()
{
    std::vector<WorldSphere> spheres;
    constexpr int kInnerCount = 8;
    for (int i = 0; i < kInnerCount; ++i)
    {
        const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / kInnerCount;
        const float radius = 0.6f + 0.15f * static_cast<float>(i % 3);
        spheres.push_back({{8.0f * std::sin(angle), radius, 8.0f * std::cos(angle)}, radius});
    }
    constexpr int kOuterCount = 12;
    for (int i = 0; i < kOuterCount; ++i)
    {
        const float angle = 2.0f * std::numbers::pi_v<float> * (static_cast<float>(i) + 0.5f) / kOuterCount;
        const float radius = 1.0f + 0.4f * static_cast<float>(i % 2);
        spheres.push_back({{18.0f * std::sin(angle), radius, 18.0f * std::cos(angle)}, radius});
    }
    spheres.push_back({{30.0f, 4.0f, 25.0f}, 4.0f});
    spheres.push_back({{-35.0f, 6.0f, -10.0f}, 6.0f});
    spheres.push_back({{5.0f, 3.0f, -40.0f}, 3.0f});
    return spheres;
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
        camera.yaw = WrapAngle(camera.yaw + static_cast<float>(input.MouseDeltaX()) * kMouseSensitivity);
        camera.pitch -= static_cast<float>(input.MouseDeltaY()) * kMouseSensitivity;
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
void SimTick(const Input& input, const OrbitCamera& camera, LocalPlayer& player, std::uint32_t tick,
             std::uint64_t nowMs, Outgoing& outgoing)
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
            .aimDirection = Forward(camera.yaw, camera.pitch),
            .yaw = camera.yaw,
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
    const bool moving = math::LengthSq(move) > 0.0f;
    const bool running = input.IsDown(VK_LSHIFT) && limits.allowRun; // drawing the bow: walk only
    const float speed = running ? kRunSpeed : kWalkSpeed;
    if (moving)
    {
        move = math::Normalize(move);
        player.position += move * (speed * dt);
    }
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
    game::StepVertical(player.position.y, player.verticalVelocity, player.jumpQueued && limits.allowJump, dt);
    player.jumpQueued = false;

    // Animation follows the simulated state, so it advances at the same fixed rate as the position.
    // Base layer: the clip authored for this ground speed, so the feet do not slide.
    // Upper layer: the class's action pose (bow draw / hold / release) over the chest, head and arms.
    const float planarSpeed = moving ? speed : 0.0f; // walk -> M_Walk, Left Shift -> M_Run
    const client::gameplay::CharacterBase& character = *player.character;
    player.animator.Play(character.SelectLocomotionClip(planarSpeed), character.AnimationFadeSeconds());
    const client::gameplay::ActionPose pose =
        player.playerClass ? player.playerClass->Pose() : client::gameplay::ActionPose::None;
    const std::string_view actionClip = character.ActionClip(pose);
    if (actionClip.empty())
    {
        player.animator.StopUpper(character.ActionFadeSeconds(pose));
    }
    else
    {
        player.animator.PlayUpper(actionClip, character.ActionFadeSeconds(pose));
    }
    player.animator.Advance(dt);
}

// Delivers this tick's attack packet. Offline, LocalEnemyWorld plays the room: it validates the shot with the
// shared HitValidator and answers with the S2C_ArrowHit the server would send. Online, the packet goes to the send
// ring and the hit arrives later; the predicted arrow is already flying either way.
void SendAttack(const Outgoing& outgoing, const LocalPlayer& player, const OrbitCamera& camera,
                client::gameplay::LocalEnemyWorld& enemies, ArcherVisuals& archer, std::uint32_t tick)
{
    net::PacketHeader header{};
    if (outgoing.size < sizeof(header))
    {
        return;
    }
    std::memcpy(&header, outgoing.bytes.data(), sizeof(header));
    if (header.id != static_cast<std::uint16_t>(net::PacketId::C2S_FireArrow) ||
        outgoing.size != sizeof(net::C2S_FireArrow))
    {
        return; // sword slashes have no offline handler yet
    }
    net::C2S_FireArrow fire{};
    std::memcpy(&fire, outgoing.bytes.data(), sizeof(fire));

    // Prediction: the arrow leaves the bow (where it was nocked) and flies at the far end of the server's path,
    // muzzle + aim * range. The two paths start ~0.3 m apart and meet at the far end (archer.md section 7).
    using Tuning = game::FrostArcherTuning;
    const math::Vec3 muzzle = player.position + math::Vec3{0.0f, game::CharacterBounds::kAttackHeight, 0.0f};
    const math::Vec3 farEnd = muzzle + math::Normalize(Forward(camera.yaw, camera.pitch)) * Tuning::kMaxRange;
    math::Vec3 origin = muzzle;
    if (archer.rig.IsBound())
    {
        const DirectX::XMFLOAT3 launch = archer.rig.ArrowLaunchPoint();
        origin = {launch.x, launch.y, launch.z};
    }
    const math::Vec3 path = farEnd - origin;
    const game::Projectile* arrow = archer.arrows.Fire(client::gameplay::LocalEnemyWorld::kLocalPlayerId,
                                                       fire.inputSeq, origin, path, Tuning::kArrowSpeed,
                                                       math::Length(path));

    // The room's answer. Enemies disappear only through its S2C_EnemyDespawn (applied inside LocalEnemyWorld).
    if (const std::optional<net::S2C_ArrowHit> hit = enemies.FireArrow(fire, player.position, tick))
    {
        ++archer.hits;
        if (arrow != nullptr)
        {
            // Stop the visual arrow where its own path passes the impact point.
            const float along = math::Dot(hit->impactPosition - arrow->origin, arrow->direction);
            archer.arrows.SetImpact(hit->shooterId, hit->inputSeq, along);
        }
    }
}

[[nodiscard]] XMMATRIX PlayerWorld(const LocalPlayer& player, const client::renderer::GpuMesh& playerMesh,
                                   float alpha) noexcept
{
    // The mesh's lowest point is lifted onto the feet position (cooked "feet" pivot -> 0, cube fallback -> 0.5).
    const math::Vec3 pos = Lerp(player.previousPosition, player.position, alpha);
    const float yaw = LerpAngle(player.previousFacingYaw, player.facingYaw, alpha);
    return XMMatrixRotationY(yaw) * XMMatrixTranslation(pos.x, pos.y - playerMesh.boundsMin[1], pos.z);
}

void BuildDrawList(const LocalPlayer& player, const client::renderer::SceneRenderer& scene,
                   std::span<const XMFLOAT4X4> playerBones, const ArcherVisuals& archer,
                   const std::vector<WorldSphere>& spheres, std::span<const client::gameplay::EnemyBase> enemies,
                   float alpha, std::vector<DrawItem>& out)
{
    out.clear();

    // Player: interpolated between the last two sim ticks so motion is smooth at any refresh rate.
    DrawItem model{MeshId::Player, {}, kWhite, playerBones};
    XMStoreFloat4x4(&model.world, PlayerWorld(player, scene.Mesh(MeshId::Player), alpha));
    out.push_back(model);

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
    for (const game::Projectile& arrow : archer.arrows.Slots())
    {
        if (!arrow.active)
        {
            continue;
        }
        const math::Vec3 p = Lerp(arrow.previousPosition, arrow.position, alpha);
        DrawItem item{MeshId::Arrow, {}, kWhite};
        XMStoreFloat4x4(&item.world,
                        arrowShape * client::gameplay::ArrowWorld(XMVectorSet(p.x, p.y, p.z, 1.0f),
                                                                  XMVectorSet(arrow.direction.x, arrow.direction.y,
                                                                              arrow.direction.z, 0.0f)));
        out.push_back(item);
    }

    // Enemies: the unit cube scaled to the appearance size, standing on the feet position, interpolated
    // between the last two enemy ticks like the player.
    for (const client::gameplay::EnemyBase& enemy : enemies)
    {
        const client::gameplay::EnemyAppearance look = enemy.Appearance();
        const math::Vec3 feet = Lerp(enemy.PreviousPosition(), enemy.Position(), alpha);
        const float enemyYaw = LerpAngle(enemy.PreviousYaw(), enemy.Yaw(), alpha);
        DrawItem item{MeshId::Cube, {}, {look.color[0], look.color[1], look.color[2], look.color[3]}};
        XMStoreFloat4x4(&item.world, XMMatrixScaling(look.size.x, look.size.y, look.size.z) *
                                         XMMatrixRotationY(enemyYaw) *
                                         XMMatrixTranslation(feet.x, feet.y + 0.5f * look.size.y, feet.z));
        out.push_back(item);
    }

    for (const WorldSphere& sphere : spheres)
    {
        DrawItem item{MeshId::Sphere, {}, kWhite};
        XMStoreFloat4x4(&item.world, XMMatrixScaling(sphere.radius, sphere.radius, sphere.radius) *
                                         XMMatrixTranslation(sphere.center.x, sphere.center.y, sphere.center.z));
        out.push_back(item);
    }
}

[[nodiscard]] client::renderer::Camera MakeCamera(const OrbitCamera& orbit, const LocalPlayer& player,
                                                 const client::renderer::GpuMesh& playerMesh, float alpha)
{
    // Look at roughly shoulder height of whatever mesh represents the player.
    const float height = playerMesh.boundsMax[1] - playerMesh.boundsMin[1];
    const math::Vec3 pos = Lerp(player.previousPosition, player.position, alpha);
    const math::Vec3 target = pos + math::Vec3{0.0f, height * 0.8f, 0.0f};
    const math::Vec3 eye = target - Forward(orbit.yaw, orbit.pitch) * orbit.distance;

    client::renderer::Camera camera{};
    camera.position = {eye.x, eye.y, eye.z};
    camera.target = {target.x, target.y, target.z};
    return camera;
}

[[nodiscard]] std::filesystem::path ExecutableDirectory()
{
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::filesystem::path(std::wstring_view(path, length)).parent_path();
}

void UpdateTitle(Window& window, const LocalPlayer& player, const ArcherVisuals& archer, std::size_t enemies,
                 double fps, std::uint32_t tick, bool captured, bool enemyChase)
{
    static constexpr const wchar_t* kBowStates[] = {L"Idle", L"Draw", L"Hold", L"Release", L"Recover"};
    const auto* bow = dynamic_cast<const client::gameplay::FrostArcher*>(player.playerClass.get());
    const wchar_t* bowState = bow != nullptr ? kBowStates[static_cast<int>(bow->State())] : L"-";

    wchar_t title[256];
    std::swprintf(title, std::size(title),
                  L"3dProject | %.0f FPS | tick %u | %.*ls / %ls | bow %ls | shots %u hits %u | enemies %zu | "
                  L"pos (%.1f, %.1f, %.1f) | chase %ls (Num1) | %ls",
                  fps, tick, static_cast<int>(player.character->DisplayName().size()),
                  player.character->DisplayName().data(), ClassName(player.classType), bowState,
                  player.attacksIssued, archer.hits, enemies, player.position.x, player.position.y, player.position.z,
                  enemyChase ? L"ON" : L"OFF", captured ? L"Esc: release mouse" : L"Click: capture mouse");
    window.SetTitle(title);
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

    // Character selection (no selection UI yet: Madoka). Its model drives both the mesh and the clips.
    LocalPlayer player;
    player.character = client::gameplay::CreateCharacter(client::gameplay::CharacterId::Madoka);
    const std::filesystem::path assets = ExecutableDirectory() / L"assets";
    const std::filesystem::path playerModel = assets / player.character->ModelFile();
    const client::gameplay::WeaponModels weapons = player.character->Weapons();
    client::renderer::SceneModels models{.player = playerModel};
    if (!weapons.bow.empty())
    {
        models.bow = assets / weapons.bow;
        models.arrow = assets / weapons.arrow;
    }

    if (!gpu.Initialize(window.Handle(), window.ClientWidth(), window.ClientHeight()) ||
        !scene.Initialize(gpu, ExecutableDirectory() / L"shaders", models))
    {
        MessageBoxW(window.Handle(), L"Failed to initialize DirectX 12. See the debugger output for details.",
                    L"3dProject", MB_ICONERROR);
        return 1;
    }

    // Assigned as the player: the combat class comes from the character (PlayerClass.cpp).
    player.playerClass = client::gameplay::CreatePlayerClass(*player.character);
    player.classType = player.playerClass->GetType();
    // Without a cooked skeleton the player stays a rigid mesh (the cube fallback has no clips either).
    if (!player.animator.Load(playerModel))
    {
        OutputDebugStringW(L"[Animation] player model has no usable skeleton; the player is not animated\n");
    }
    player.animator.SetUpperBodyMask(player.character->UpperBodyRoots());
    ArcherVisuals archer;
    if (player.classType == game::ClassType::FrostArcher && !archer.rig.Bind(player.animator, player.character->Sockets()))
    {
        OutputDebugStringW(L"[Bow] no grip/nock sockets in the player skeleton; the bow is not shown\n");
    }
    OrbitCamera orbit;
    const client::renderer::GpuMesh& playerMesh = scene.Mesh(MeshId::Player);
    const std::vector<WorldSphere> worldSpheres = BuildWorldSpheres();
    std::vector<DrawItem> drawList;
    client::gameplay::LocalEnemyWorld enemyWorld; // offline enemy authority until the client is networked
    bool enemyChase = true;                         // Numpad 1 toggles
    drawList.reserve(worldSpheres.size() + game::enemy::kMaxEnemies + game::ProjectilePool::kCapacity + 3);
    std::array<client::renderer::Beam, client::renderer::SceneRenderer::kMaxBeams> beams{};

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
        if (input.WasPressed(VK_NUMPAD1))
        {
            enemyChase = !enemyChase;
        }

        accumulator += frameSeconds;
        int ticksThisFrame = 0;
        while (accumulator >= game::kTickSeconds && ticksThisFrame < kMaxTicksPerFrame)
        {
            Outgoing outgoing;
            SimTick(input, orbit, player, tick, clock.Milliseconds(), outgoing);
            SendAttack(outgoing, player, orbit, enemyWorld, archer, tick);
            archer.arrows.Tick(static_cast<float>(game::kTickSeconds));
            // Enemies tick after the player, on the same fixed dt, and chase where the player is now.
            enemyWorld.Tick(player.position, enemyChase, tick, static_cast<float>(game::kTickSeconds));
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
            BuildDrawList(player, scene, player.animator.Palette(), archer, worldSpheres, enemyWorld.Enemies(), alpha,
                          drawList);
            std::size_t beamCount = 0;
            if (bow != nullptr)
            {
                archer.rig.AppendStringBeams(beams, beamCount);
            }

            ID3D12GraphicsCommandList* list = gpu.BeginFrame(kClearColor);
            scene.Render(list, gpu.FrameIndex(), gpu.AspectRatio(), MakeCamera(orbit, player, playerMesh, alpha), drawList,
                         std::span(beams.data(), beamCount));
            gpu.EndFrame(/*vsync=*/true);
        }

        ++framesSinceTitle;
        titleTimer += frameSeconds;
        if (titleTimer >= kTitleRefreshSeconds)
        {
            UpdateTitle(window, player, archer, enemyWorld.Enemies().size(), framesSinceTitle / titleTimer, tick,
                        input.IsMouseCaptured(), enemyChase);
            titleTimer = 0.0;
            framesSinceTitle = 0;
        }
    }

    gpu.WaitIdle();
    return 0;
}
