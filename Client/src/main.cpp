// Client entry point (stub). The Win32 message loop and DX12 bootstrap come next.

#include "Common/Packets.h"

#include <Windows.h>

int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int)
{
    OutputDebugStringW(L"[Client] stub started\n");
    return 0;
}
