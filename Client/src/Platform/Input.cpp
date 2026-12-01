#include "Platform/Input.h"

namespace client::platform
{

namespace
{

constexpr USHORT kUsagePageGeneric = 0x01;
constexpr USHORT kUsageMouse = 0x02;
constexpr USHORT kUsageKeyboard = 0x06;
constexpr USHORT kFakeKey = 0xFF; // emitted as part of escaped sequences (e.g. Pause, PrintScreen)

struct ButtonFlags
{
    USHORT down;
    USHORT up;
};

constexpr ButtonFlags kButtonFlags[] = {
    {RI_MOUSE_LEFT_BUTTON_DOWN, RI_MOUSE_LEFT_BUTTON_UP},     {RI_MOUSE_RIGHT_BUTTON_DOWN, RI_MOUSE_RIGHT_BUTTON_UP},
    {RI_MOUSE_MIDDLE_BUTTON_DOWN, RI_MOUSE_MIDDLE_BUTTON_UP}, {RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_4_UP},
    {RI_MOUSE_BUTTON_5_DOWN, RI_MOUSE_BUTTON_5_UP},
};
static_assert(std::size(kButtonFlags) == static_cast<std::size_t>(MouseButton::Count));

} // namespace

bool Input::Register(HWND hwnd) noexcept
{
    m_hwnd = hwnd;

    // No RIDEV_NOLEGACY: WM_KEYDOWN / WM_SYSKEYDOWN must keep flowing for Alt+F4 and IME.
    // No RIDEV_INPUTSINK: input is delivered only while this window is in the foreground.
    const RAWINPUTDEVICE devices[] = {
        {kUsagePageGeneric, kUsageMouse, 0, hwnd},
        {kUsagePageGeneric, kUsageKeyboard, 0, hwnd},
    };
    m_registered = RegisterRawInputDevices(devices, static_cast<UINT>(std::size(devices)), sizeof(RAWINPUTDEVICE));
    return m_registered;
}

void Input::Unregister() noexcept
{
    SetMouseCaptured(false);
    if (!m_registered)
    {
        return;
    }
    const RAWINPUTDEVICE devices[] = {
        {kUsagePageGeneric, kUsageMouse, RIDEV_REMOVE, nullptr},
        {kUsagePageGeneric, kUsageKeyboard, RIDEV_REMOVE, nullptr},
    };
    RegisterRawInputDevices(devices, static_cast<UINT>(std::size(devices)), sizeof(RAWINPUTDEVICE));
    m_registered = false;
    m_hwnd = nullptr;
}

void Input::OnRawInput(HRAWINPUT handle) noexcept
{
    // Only mouse/keyboard are registered, and both fit in a RAWINPUT; HID payloads would not.
    RAWINPUT raw{};
    UINT size = sizeof(raw);
    if (GetRawInputData(handle, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1))
    {
        return;
    }

    if (raw.header.dwType == RIM_TYPEKEYBOARD)
    {
        HandleKeyboard(raw.data.keyboard);
    }
    else if (raw.header.dwType == RIM_TYPEMOUSE)
    {
        HandleMouse(raw.data.mouse);
    }
}

void Input::HandleKeyboard(const RAWKEYBOARD& kb) noexcept
{
    USHORT vk = kb.VKey;
    if (vk == kFakeKey)
    {
        return;
    }

    const bool released = (kb.Flags & RI_KEY_BREAK) != 0;
    const bool extended = (kb.Flags & RI_KEY_E0) != 0;

    // Raw Input reports generic modifiers; split them so gameplay can bind left/right separately.
    switch (vk)
    {
    case VK_SHIFT:
        vk = static_cast<USHORT>(MapVirtualKeyW(kb.MakeCode, MAPVK_VSC_TO_VK_EX));
        break;
    case VK_CONTROL:
        vk = extended ? VK_RCONTROL : VK_LCONTROL;
        break;
    case VK_MENU:
        vk = extended ? VK_RMENU : VK_LMENU;
        break;
    default:
        // With NumLock off Raw Input reports numpad digits as navigation keys (numpad 1 -> VK_END). The
        // non-extended scan code is unique to the numpad, so map it back: numpad digits work either way.
        if (!extended)
        {
            switch (kb.MakeCode)
            {
            case 0x52: vk = VK_NUMPAD0; break;
            case 0x4F: vk = VK_NUMPAD1; break;
            case 0x50: vk = VK_NUMPAD2; break;
            case 0x51: vk = VK_NUMPAD3; break;
            case 0x4B: vk = VK_NUMPAD4; break;
            case 0x4C: vk = VK_NUMPAD5; break;
            case 0x4D: vk = VK_NUMPAD6; break;
            case 0x47: vk = VK_NUMPAD7; break;
            case 0x48: vk = VK_NUMPAD8; break;
            case 0x49: vk = VK_NUMPAD9; break;
            default: break;
            }
        }
        break;
    }
    if (vk == 0 || vk > 0xFF)
    {
        return;
    }

    if (!released && !m_keys[vk])
    {
        m_keyPresses[vk] = true; // held keys repeat their make code; only the first one is a press
    }
    m_keys[vk] = !released;

    // Keep the generic modifier as "either side held" so IsDown(VK_SHIFT) also works.
    m_keys[VK_SHIFT] = m_keys[VK_LSHIFT] || m_keys[VK_RSHIFT];
    m_keys[VK_CONTROL] = m_keys[VK_LCONTROL] || m_keys[VK_RCONTROL];
    m_keys[VK_MENU] = m_keys[VK_LMENU] || m_keys[VK_RMENU];
}

void Input::HandleMouse(const RAWMOUSE& mouse) noexcept
{
    // Relative motion is the normal case. Absolute motion (RDP, pen tablets, some VMs) is not
    // converted here: camera look over remote desktop is out of scope for the demo.
    if ((mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0)
    {
        m_accumDeltaX += mouse.lLastX;
        m_accumDeltaY += mouse.lLastY;
    }

    const USHORT flags = mouse.usButtonFlags;
    for (std::size_t i = 0; i < std::size(kButtonFlags); ++i)
    {
        if ((flags & kButtonFlags[i].down) != 0)
        {
            m_buttonPresses[i] = m_buttonPresses[i] || !m_buttons[i];
            m_buttons[i] = true;
        }
        if ((flags & kButtonFlags[i].up) != 0)
        {
            m_buttons[i] = false;
        }
    }

    if ((flags & RI_MOUSE_WHEEL) != 0)
    {
        m_accumWheel += static_cast<float>(static_cast<SHORT>(mouse.usButtonData)) / WHEEL_DELTA;
    }
}

void Input::OnFocusChanged(bool focused) noexcept
{
    if (!focused)
    {
        // Key-up events are not delivered while unfocused; drop everything so keys do not stick.
        ReleaseAll();
        SetMouseCaptured(false);
    }
}

void Input::BeginFrame() noexcept
{
    m_prevKeys = m_keys;
    m_prevButtons = m_buttons;
    m_keyPresses.reset();
    m_buttonPresses.reset();

    m_frameDeltaX = m_accumDeltaX;
    m_frameDeltaY = m_accumDeltaY;
    m_frameWheel = m_accumWheel;
    m_accumDeltaX = 0;
    m_accumDeltaY = 0;
    m_accumWheel = 0.0f;

    if (m_captured)
    {
        ApplyCursorClip(); // the window may have moved or resized since the last frame
    }
}

void Input::ClearTransient() noexcept
{
    m_prevKeys = m_keys;
    m_prevButtons = m_buttons;
    m_keyPresses.reset();
    m_buttonPresses.reset();
    m_frameDeltaX = 0;
    m_frameDeltaY = 0;
    m_frameWheel = 0.0f;
}

void Input::SetMouseCaptured(bool captured) noexcept
{
    if (captured == m_captured || m_hwnd == nullptr)
    {
        return;
    }
    m_captured = captured;

    if (captured)
    {
        ShowCursor(FALSE);
        ApplyCursorClip();
    }
    else
    {
        ClipCursor(nullptr);
        ShowCursor(TRUE);
    }
}

void Input::ApplyCursorClip() const noexcept
{
    RECT rect{};
    GetClientRect(m_hwnd, &rect);
    POINT topLeft{rect.left, rect.top};
    POINT bottomRight{rect.right, rect.bottom};
    ClientToScreen(m_hwnd, &topLeft);
    ClientToScreen(m_hwnd, &bottomRight);
    const RECT screenRect{topLeft.x, topLeft.y, bottomRight.x, bottomRight.y};
    ClipCursor(&screenRect);
}

void Input::ReleaseAll() noexcept
{
    m_keys.reset();
    m_buttons.reset();
    m_keyPresses.reset();
    m_buttonPresses.reset();
    m_accumDeltaX = 0;
    m_accumDeltaY = 0;
    m_accumWheel = 0.0f;
}

} // namespace client::platform
