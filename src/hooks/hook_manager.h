#pragma once

#include <Windows.h>
#include <safetyhook.hpp>

namespace Aoi::Hooks
{
    bool Install(void* target, void* detour, SafetyHookInline& out, const char* name);
    bool InstallModuleProc(HMODULE module, const char* procName, void* detour, SafetyHookInline& out);
    void Disable(SafetyHookInline& hook);
    void DisableAll();
}
