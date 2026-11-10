#include "Platform/Window.h"

#include "Platform/Input.h"

#include <string>

namespace client::platform
{

namespace
{

constexpr wchar_t kWindowClassName[] = L"3dProject.MainWindow";
constexpr DWORD kWindowStyle = WS_OVERLAPPEDWINDOW;

} // namespace

Window::~Window()
{
    if (m_hwnd != nullptr)
    {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_instance != nullptr)
    {
        UnregisterClassW(kWindowClassName, m_instance);
    }
}

bool Window::Create(HINSTANCE instance, const WindowDesc& desc, Input* input)
{
    m_instance = instance;
    m_input = input;

    // Physical pixels everywhere: the swap chain must match the real client size on high-DPI monitors.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Window::StaticWndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hbrBackground = nullptr; // the renderer owns every pixel; no GDI erase flicker
    wc.lpszClassName = kWindowClassName;
    if (RegisterClassExW(&wc) == 0)
    {
        return false;
    }

    // Size the outer frame so the CLIENT area is exactly the requested resolution at the primary monitor's DPI.
    const UINT dpi = GetDpiForSystem();
    const int scaledWidth = MulDiv(static_cast<int>(desc.clientWidth), static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
    const int scaledHeight = MulDiv(static_cast<int>(desc.clientHeight), static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
    RECT rect{0, 0, scaledWidth, scaledHeight};
    AdjustWindowRectExForDpi(&rect, kWindowStyle, FALSE, 0, dpi);

    const std::wstring title(desc.title);
    m_hwnd = CreateWindowExW(0, kWindowClassName, title.c_str(), kWindowStyle, CW_USEDEFAULT, CW_USEDEFAULT,
                             rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, instance, this);
    if (m_hwnd == nullptr)
    {
        return false;
    }

    if (m_input != nullptr && !m_input->Register(m_hwnd))
    {
        return false;
    }

    ShowWindow(m_hwnd, SW_SHOWDEFAULT);
    UpdateWindow(m_hwnd);
    m_resizePending = false; // the initial size is consumed by renderer creation, not by a resize
    return true;
}

bool Window::PumpMessages() noexcept
{
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
    {
        if (msg.message == WM_QUIT)
        {
            return false;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return true;
}

void Window::SetTitle(std::wstring_view title) noexcept
{
    if (m_hwnd == nullptr)
    {
        return;
    }
    wchar_t buffer[256];
    const std::size_t length = title.size() < std::size(buffer) - 1 ? title.size() : std::size(buffer) - 1;
    title.copy(buffer, length);
    buffer[length] = L'\0';
    SetWindowTextW(m_hwnd, buffer);
}

bool Window::ConsumeResize() noexcept
{
    if (!m_resizePending || m_inSizeMove || m_minimized)
    {
        return false;
    }
    m_resizePending = false;
    return true;
}

void Window::OnFocusChanged(bool focused) noexcept
{
    m_focused = focused;
    if (m_input != nullptr)
    {
        m_input->OnFocusChanged(focused);
    }
}

LRESULT CALLBACK Window::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        auto* self = static_cast<Window*>(create->lpCreateParams);
        self->m_hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }

    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self == nullptr)
    {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return self->WndProc(hwnd, msg, wParam, lParam);
}

LRESULT Window::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INPUT:
        if (m_input != nullptr)
        {
            m_input->OnRawInput(reinterpret_cast<HRAWINPUT>(lParam));
        }
        // DefWindowProc must still run for RIM_INPUT so the system can clean up the buffer.
        break;

    case WM_SIZE:
    {
        const auto width = static_cast<std::uint32_t>(LOWORD(lParam));
        const auto height = static_cast<std::uint32_t>(HIWORD(lParam));
        m_minimized = (wParam == SIZE_MINIMIZED);
        if (!m_minimized && width > 0 && height > 0 && (width != m_clientWidth || height != m_clientHeight))
        {
            m_clientWidth = width;
            m_clientHeight = height;
            m_resizePending = true;
        }
        return 0;
    }

    case WM_ENTERSIZEMOVE:
        m_inSizeMove = true;
        return 0;

    case WM_EXITSIZEMOVE:
        m_inSizeMove = false;
        return 0;

    case WM_GETMINMAXINFO:
    {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize = {320, 240};
        return 0;
    }

    case WM_DPICHANGED:
    {
        // Windows suggests a frame rect that keeps the window the same physical size on the new monitor.
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(m_hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                     suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    case WM_ACTIVATEAPP:
        OnFocusChanged(wParam != FALSE);
        return 0;

    case WM_ERASEBKGND:
        return 1; // nothing to erase; prevents white flashes before the renderer presents

    case WM_SYSKEYDOWN:
        // Alt+Enter is reserved for fullscreen toggle (renderer step); swallow it so it does not beep.
        if (wParam == VK_RETURN && (HIWORD(lParam) & KF_ALTDOWN) != 0)
        {
            return 0;
        }
        break;

    case WM_MENUCHAR:
        return MAKELRESULT(0, MNC_CLOSE); // no menu: silence the Alt+key beep

    case WM_CLOSE:
        DestroyWindow(m_hwnd);
        return 0;

    case WM_DESTROY:
        if (m_input != nullptr)
        {
            m_input->Unregister();
        }
        m_hwnd = nullptr;
        PostQuitMessage(0);
        return 0;

    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0); // last message: detach so stray messages hit DefWindowProc
        break;

    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace client::platform
