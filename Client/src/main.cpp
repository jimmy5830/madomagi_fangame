// Client entry point: Win32 window + Raw Input + fixed-timestep frame loop.
//
//   ┌──────────── frame (variable rate) ────────────┐
//   │ Input::BeginFrame                              │
//   │ Window::PumpMessages  ── WM_INPUT ─▶ Input     │
//   │ per-frame input: mouse look, capture toggle    │
//   │ while (accumulator >= dt) SimTick()  @60Hz     │  ← same dt as the server GameRoom
//   │ Render(alpha)          (DX12: next step)       │
//   └────────────────────────────────────────────────┘
//
// Controls: LMB = capture mouse / primary attack, Esc = release mouse, WASD = move,
//           Space/Ctrl = up/down, Tab = switch class, Alt+F4 = quit.

#include "Common/Game/SimConfig.h"
#include "Gameplay/PlayerClass.h"
#include "Platform/Clock.h"
#include "Platform/Input.h"
#include "Platform/Window.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <memory>

namespace
{

using client::platform::Clock;
using client::platform::Input;
using client::platform::MouseButton;
using client::platform::Window;

constexpr double kMaxFrameSeconds = 0.25;   // clamp after breakpoints / window drags (spiral-of-death guard)
constexpr int kMaxTicksPerFrame = 8;        // hard cap on catch-up work in one frame
constexpr double kTitleRefreshSeconds = 0.5;
constexpr float kMouseSensitivity = 0.0025f; // radians per raw mouse count
constexpr float kMoveSpeed = 6.0f;           // meters per second
constexpr float kMaxPitch = 1.55f;           // just under 90 degrees

// Free-fly camera state until the DX12 renderer and real player entity exist.
struct LocalPlayer
{
    math::Vec3 position{0.0f, 1.7f, -5.0f};
    float yaw = 0.0f;   // radians, 0 = +Z
    float pitch = 0.0f; // radians, + = look up
    std::unique_ptr<client::gameplay::PlayerClass> playerClass;
    game::ClassType classType = game::ClassType::FrostArcher;
    std::uint32_t attacksIssued = 0;
};

[[nodiscard]] math::Vec3 Forward(float yaw, float pitch) noexcept
{
    const float cp = std::cos(pitch);
    return {std::sin(yaw) * cp, std::sin(pitch), std::cos(yaw) * cp};
}

[[nodiscard]] const wchar_t* ClassName(game::ClassType type) noexcept
{
    return type == game::ClassType::FrostArcher ? L"Frost Archer" : L"Lightning Swordsman";
}

// Per-frame (render-rate) input: look and mode toggles should not wait for the next 60Hz tick.
void UpdateFrameInput(Input& input, LocalPlayer& player)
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
        player.yaw += static_cast<float>(input.MouseDeltaX()) * kMouseSensitivity;
        player.pitch -= static_cast<float>(input.MouseDeltaY()) * kMouseSensitivity;
        player.pitch = std::clamp(player.pitch, -kMaxPitch, kMaxPitch);
    }

    if (input.WasPressed(VK_TAB))
    {
        player.classType = player.classType == game::ClassType::FrostArcher ? game::ClassType::LightningSwordsman
                                                                             : game::ClassType::FrostArcher;
        player.playerClass = client::gameplay::CreatePlayerClass(player.classType);
    }
}

// Fixed-rate simulation: everything the server will later re-simulate for reconciliation lives here.
void SimTick(const Input& input, LocalPlayer& player, std::uint32_t tick, std::uint64_t nowMs)
{
    const auto dt = static_cast<float>(game::kTickSeconds);

    const math::Vec3 forward{std::sin(player.yaw), 0.0f, std::cos(player.yaw)};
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
    if (input.IsDown(VK_SPACE))
        move += math::Vec3{0.0f, 1.0f, 0.0f};
    if (input.IsDown(VK_LCONTROL))
        move += math::Vec3{0.0f, -1.0f, 0.0f};
    if (math::LengthSq(move) > 0.0f)
    {
        player.position += math::Normalize(move) * (kMoveSpeed * dt);
    }

    if (input.IsMouseCaptured() && input.IsDown(MouseButton::Left) && player.playerClass)
    {
        const client::gameplay::AttackContext ctx{
            .inputSeq = player.attacksIssued + 1,
            .clientTick = tick,
            .nowMs = nowMs,
            .feetPosition = player.position,
            .aimDirection = Forward(player.yaw, player.pitch),
            .yaw = player.yaw,
        };
        std::array<std::byte, 64> packet{}; // replaced by a send-ring slot once the net worker exists
        if (player.playerClass->TryPrimaryAttack(ctx, packet) > 0)
        {
            ++player.attacksIssued;
        }
    }
}

void UpdateTitle(Window& window, const LocalPlayer& player, double fps, std::uint32_t tick, bool captured)
{
    wchar_t title[256];
    std::swprintf(title, std::size(title),
                  L"3dProject | %.0f FPS | tick %u | %ls | attacks %u | pos (%.1f, %.1f, %.1f) yaw %.0f° | %ls",
                  fps, tick, ClassName(player.classType), player.attacksIssued, player.position.x,
                  player.position.y, player.position.z, player.yaw * 57.2957795f,
                  captured ? L"Esc: release mouse" : L"Click: capture mouse");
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

    LocalPlayer player;
    player.playerClass = client::gameplay::CreatePlayerClass(player.classType);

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

        if (window.IsMinimized())
        {
            // Nothing to present; keep the process cheap. The sim (and later the net worker) still advances.
            Sleep(10);
        }

        UpdateFrameInput(input, player);

        accumulator += frameSeconds;
        int ticksThisFrame = 0;
        while (accumulator >= game::kTickSeconds && ticksThisFrame < kMaxTicksPerFrame)
        {
            SimTick(input, player, tick, clock.Milliseconds());
            ++tick;
            ++ticksThisFrame;
            accumulator -= game::kTickSeconds;
            input.ClearTransient(); // edges belong to the first tick only
        }
        if (ticksThisFrame == kMaxTicksPerFrame)
        {
            accumulator = 0.0; // dropped time: better to slow down than to never catch up
        }

        if (window.ConsumeResize())
        {
            // Swap chain ResizeBuffers goes here (DX12 step).
        }

        // const double alpha = accumulator / game::kTickSeconds;  // render interpolation factor
        // Renderer::Frame(alpha) goes here; Present(vsync) will pace the loop.
        Sleep(1); // placeholder pacing until Present exists, so the empty loop does not peg a core

        ++framesSinceTitle;
        titleTimer += frameSeconds;
        if (titleTimer >= kTitleRefreshSeconds)
        {
            UpdateTitle(window, player, framesSinceTitle / titleTimer, tick, input.IsMouseCaptured());
            titleTimer = 0.0;
            framesSinceTitle = 0;
        }
    }
    return 0;
}
