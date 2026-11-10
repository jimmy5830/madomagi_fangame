#pragma once

// Native Win32 window. Owns the HWND and the WndProc, and translates OS messages into
// plain state the frame loop polls (quit, resize, focus). Raw Input messages are forwarded
// to the attached Input; nothing here knows about DirectX.
//
//   PumpMessages() ─▶ PeekMessage loop ─▶ WndProc ─▶ { Input::OnRawInput, resize/focus flags }
//
// The swap chain (next step) only needs Handle(), ClientWidth/Height() and ConsumeResize().

#include <Windows.h>

#include <cstdint>
#include <string_view>

namespace client::platform
{

class Input;

struct WindowDesc
{
    std::wstring_view title = L"3dProject";
    std::uint32_t clientWidth = 1600;
    std::uint32_t clientHeight = 900;
};

class Window
{
public:
    Window() = default;
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    [[nodiscard]] bool Create(HINSTANCE instance, const WindowDesc& desc, Input* input);

    // Drains the message queue without blocking. Returns false once WM_QUIT is received.
    [[nodiscard]] bool PumpMessages() noexcept;

    void SetTitle(std::wstring_view title) noexcept;

    [[nodiscard]] HWND Handle() const noexcept { return m_hwnd; }
    [[nodiscard]] std::uint32_t ClientWidth() const noexcept { return m_clientWidth; }
    [[nodiscard]] std::uint32_t ClientHeight() const noexcept { return m_clientHeight; }
    [[nodiscard]] bool IsMinimized() const noexcept { return m_minimized; }
    [[nodiscard]] bool HasFocus() const noexcept { return m_focused; }
    // True while the user drags the frame (Windows runs a modal loop, so frames pause meanwhile).
    [[nodiscard]] bool IsInSizeMove() const noexcept { return m_inSizeMove; }

    // Returns true once per resize burst (after drag end / maximize / restore) so the
    // swap chain resizes its buffers once instead of on every WM_SIZE during a drag.
    [[nodiscard]] bool ConsumeResize() noexcept;

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void OnFocusChanged(bool focused) noexcept;

    HWND m_hwnd = nullptr;
    HINSTANCE m_instance = nullptr;
    Input* m_input = nullptr;

    std::uint32_t m_clientWidth = 0;
    std::uint32_t m_clientHeight = 0;
    bool m_minimized = false;
    bool m_focused = true;
    bool m_inSizeMove = false;
    bool m_resizePending = false;
};

} // namespace client::platform
