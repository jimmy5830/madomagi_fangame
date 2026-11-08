// Client entry point (stub). The Win32 message loop and DX12 bootstrap come next.

#include "Gameplay/PlayerClass.h"

#include <Windows.h>

int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int)
{
    const auto playerClass = client::gameplay::CreatePlayerClass(game::ClassType::FrostArcher);
    OutputDebugStringW(playerClass ? L"[Client] stub started (Frost Archer)\n" : L"[Client] invalid class\n");
    return 0;
}
