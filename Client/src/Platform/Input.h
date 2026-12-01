#pragma once

// Raw Input (WM_INPUT) keyboard + mouse state.
//
// Why Raw Input instead of WM_KEYDOWN / WM_MOUSEMOVE:
//   - Mouse deltas come straight from the device (no OS acceleration, no clamping at screen edges),
//     which is what an FPS-style camera needs.
//   - Keyboard events arrive without auto-repeat translation, so "pressed this frame" is exact.
//
// Threading: written only from the WndProc (game thread, inside PumpMessages) and read by the
// same thread afterwards, so no synchronization is needed.
//
// Frame protocol:
//   BeginFrame()        snapshot previous key state, publish the mouse delta accumulated since last frame
//   ... PumpMessages()  WM_INPUT updates current state + accumulates delta
//   IsDown / WasPressed / MouseDelta  queried by gameplay
//                       WasPressed is latched from the events themselves, so a tap whose press and release both
//                       land in one frame's message pump still reports its press (IsDown is already false again)
//   ClearTransient()    after the first fixed tick of a frame, so edges are not re-fired by catch-up ticks

#include <Windows.h>

#include <bitset>
#include <cstdint>

namespace client::platform
{

enum class MouseButton : std::uint8_t
{
    Left = 0,
    Right,
    Middle,
    X1,
    X2,
    Count
};

class Input
{
public:
    // Registers keyboard and mouse Raw Input devices for `hwnd`.
    [[nodiscard]] bool Register(HWND hwnd) noexcept;
    void Unregister() noexcept;

    void OnRawInput(HRAWINPUT handle) noexcept;
    void OnFocusChanged(bool focused) noexcept;

    void BeginFrame() noexcept;
    void ClearTransient() noexcept;

    // Virtual-key queries (VK_*, 'A'..'Z', '0'..'9'). Left/right modifiers are split: VK_LSHIFT, VK_RCONTROL, ...
    [[nodiscard]] bool IsDown(std::uint8_t vk) const noexcept { return m_keys[vk]; }
    [[nodiscard]] bool WasPressed(std::uint8_t vk) const noexcept { return m_keyPresses[vk]; }
    [[nodiscard]] bool WasReleased(std::uint8_t vk) const noexcept { return !m_keys[vk] && m_prevKeys[vk]; }

    [[nodiscard]] bool IsDown(MouseButton b) const noexcept { return m_buttons[Index(b)]; }
    [[nodiscard]] bool WasPressed(MouseButton b) const noexcept { return m_buttonPresses[Index(b)]; }

    // Raw device counts since the previous BeginFrame (not pixels; scale by sensitivity).
    [[nodiscard]] std::int32_t MouseDeltaX() const noexcept { return m_frameDeltaX; }
    [[nodiscard]] std::int32_t MouseDeltaY() const noexcept { return m_frameDeltaY; }
    // Wheel notches since the previous BeginFrame (+ = away from user).
    [[nodiscard]] float WheelDelta() const noexcept { return m_frameWheel; }

    // Mouse-look mode: hides the cursor and clips it to the client area so it cannot leave the window.
    void SetMouseCaptured(bool captured) noexcept;
    [[nodiscard]] bool IsMouseCaptured() const noexcept { return m_captured; }

private:
    static constexpr std::size_t Index(MouseButton b) noexcept { return static_cast<std::size_t>(b); }

    void HandleKeyboard(const RAWKEYBOARD& kb) noexcept;
    void HandleMouse(const RAWMOUSE& mouse) noexcept;
    void ApplyCursorClip() const noexcept;
    void ReleaseAll() noexcept;

    HWND m_hwnd = nullptr;
    bool m_registered = false;
    bool m_captured = false;

    std::bitset<256> m_keys;
    std::bitset<256> m_prevKeys;
    std::bitset<static_cast<std::size_t>(MouseButton::Count)> m_buttons;
    std::bitset<static_cast<std::size_t>(MouseButton::Count)> m_prevButtons;
    // Up -> down transitions seen since BeginFrame (cleared by BeginFrame and ClearTransient).
    std::bitset<256> m_keyPresses;
    std::bitset<static_cast<std::size_t>(MouseButton::Count)> m_buttonPresses;

    // Accumulated by WM_INPUT, published to m_frame* in BeginFrame.
    std::int32_t m_accumDeltaX = 0;
    std::int32_t m_accumDeltaY = 0;
    float m_accumWheel = 0.0f;

    std::int32_t m_frameDeltaX = 0;
    std::int32_t m_frameDeltaY = 0;
    float m_frameWheel = 0.0f;
};

} // namespace client::platform
