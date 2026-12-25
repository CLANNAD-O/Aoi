#pragma once

#include <Windows.h>

namespace Aoi::InputHooks
{
    bool Install();
    void Shutdown();
    bool IsMenuVisible();
    void SetGameWindow(HWND hwnd);
    void RequestToggleMenu();
}
