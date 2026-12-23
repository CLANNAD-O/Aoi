#pragma once

#include <Windows.h>

namespace Aoi::InputHooks
{
    bool Install();
    bool IsMenuVisible();
    void SetGameWindow(HWND hwnd);
    void SetRenderThreadId(DWORD threadId);
    void RequestToggleMenu();
}
