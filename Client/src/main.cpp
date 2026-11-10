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
// Scene: black void, Soulgem-cooked player model (cube if the asset is missing), white world spheres,
// third-person orbit camera.
// Controls: LMB = capture mouse / primary attack, Esc = release mouse, WASD = move (camera-relative),
//           mouse = orbit, wheel = zoom, Tab = switch class, Alt+F4 = quit.

#include "Common/Game/SimConfig.h"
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
#include <filesystem>
#include <memory>
#include <numbers>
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
constexpr float kMoveSpeed = 6.0f;           // meters per second
constexpr float kTurnSpeed = 12.0f;          // cube facing slerp rate (1/s)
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
    float facingYaw = 0.0f; // cube rotation, follows movement direction
    float previousFacingYaw = 0.0f;
    std::unique_ptr<client::gameplay::PlayerClass> playerClass;
    game::ClassType classType = game::ClassType::FrostArcher;
    std::uint32_t attacksIssued = 0;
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

    if (input.WasPressed(VK_TAB))
    {
        player.classType = player.classType == game::ClassType::FrostArcher ? game::ClassType::LightningSwordsman
                                                                             : game::ClassType::FrostArcher;
        player.playerClass = client::gameplay::CreatePlayerClass(player.classType);
    }
}

// Fixed-rate simulation: everything the server will later re-simulate for reconciliation lives here.
void SimTick(const Input& input, const OrbitCamera& camera, LocalPlayer& player, std::uint32_t tick,
             std::uint64_t nowMs)
{
    const auto dt = static_cast<float>(game::kTickSeconds);
    player.previousPosition = player.position;
    player.previousFacingYaw = player.facingYaw;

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
    if (math::LengthSq(move) > 0.0f)
    {
        move = math::Normalize(move);
        player.position += move * (kMoveSpeed * dt);
        const float targetYaw = std::atan2(move.x, move.z);
        player.facingYaw = WrapAngle(LerpAngle(player.facingYaw, targetYaw, std::min(1.0f, kTurnSpeed * dt)));
    }

    if (input.IsMouseCaptured() && input.IsDown(MouseButton::Left) && player.playerClass)
    {
        const client::gameplay::AttackContext ctx{
            .inputSeq = player.attacksIssued + 1,
            .clientTick = tick,
            .nowMs = nowMs,
            .feetPosition = player.position,
            .aimDirection = Forward(camera.yaw, camera.pitch),
            .yaw = camera.yaw,
        };
        std::array<std::byte, 64> packet{}; // replaced by a send-ring slot once the net worker exists
        if (player.playerClass->TryPrimaryAttack(ctx, packet) > 0)
        {
            ++player.attacksIssued;
        }
    }
}

void BuildDrawList(const LocalPlayer& player, const client::renderer::GpuMesh& playerMesh,
                   const std::vector<WorldSphere>& spheres, float alpha, std::vector<DrawItem>& out)
{
    out.clear();

    // Player: interpolated between the last two sim ticks so motion is smooth at any refresh rate.
    // The mesh's lowest point is lifted onto the feet position (cooked "feet" pivot -> 0, cube fallback -> 0.5).
    const math::Vec3 pos = Lerp(player.previousPosition, player.position, alpha);
    const float yaw = LerpAngle(player.previousFacingYaw, player.facingYaw, alpha);
    DrawItem model{MeshId::Player, {}, kWhite};
    XMStoreFloat4x4(&model.world,
                    XMMatrixRotationY(yaw) * XMMatrixTranslation(pos.x, pos.y - playerMesh.boundsMin[1], pos.z));
    out.push_back(model);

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

void UpdateTitle(Window& window, const LocalPlayer& player, double fps, std::uint32_t tick, bool captured)
{
    wchar_t title[256];
    std::swprintf(title, std::size(title), L"3dProject | %.0f FPS | tick %u | %ls | attacks %u | pos (%.1f, %.1f) | %ls",
                  fps, tick, ClassName(player.classType), player.attacksIssued, player.position.x,
                  player.position.z, captured ? L"Esc: release mouse" : L"Click: capture mouse");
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
    if (!gpu.Initialize(window.Handle(), window.ClientWidth(), window.ClientHeight()) ||
        !scene.Initialize(gpu, ExecutableDirectory() / L"shaders", ExecutableDirectory() / L"assets"))
    {
        MessageBoxW(window.Handle(), L"Failed to initialize DirectX 12. See the debugger output for details.",
                    L"3dProject", MB_ICONERROR);
        return 1;
    }

    LocalPlayer player;
    player.playerClass = client::gameplay::CreatePlayerClass(player.classType);
    OrbitCamera orbit;
    const client::renderer::GpuMesh& playerMesh = scene.Mesh(MeshId::Player);
    const std::vector<WorldSphere> worldSpheres = BuildWorldSpheres();
    std::vector<DrawItem> drawList;
    drawList.reserve(worldSpheres.size() + 1);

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

        accumulator += frameSeconds;
        int ticksThisFrame = 0;
        while (accumulator >= game::kTickSeconds && ticksThisFrame < kMaxTicksPerFrame)
        {
            SimTick(input, orbit, player, tick, clock.Milliseconds());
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
            BuildDrawList(player, playerMesh, worldSpheres, alpha, drawList);

            ID3D12GraphicsCommandList* list = gpu.BeginFrame(kClearColor);
            scene.Render(list, gpu.FrameIndex(), gpu.AspectRatio(), MakeCamera(orbit, player, playerMesh, alpha), drawList);
            gpu.EndFrame(/*vsync=*/true);
        }

        ++framesSinceTitle;
        titleTimer += frameSeconds;
        if (titleTimer >= kTitleRefreshSeconds)
        {
            UpdateTitle(window, player, framesSinceTitle / titleTimer, tick, input.IsMouseCaptured());
            titleTimer = 0.0;
            framesSinceTitle = 0;
        }
    }

    gpu.WaitIdle();
    return 0;
}
