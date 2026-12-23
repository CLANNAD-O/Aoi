#pragma once

#include <Windows.h>

namespace Aoi::GameHooks
{
    bool WaitForUnityReady(ULONGLONG timeoutMs);
    bool InstallGameHooks();
}
