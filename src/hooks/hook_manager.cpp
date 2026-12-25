#include <pch.h>

#include <app.h>
#include <hooks/hook_manager.h>

namespace Aoi::Hooks
{
    namespace
    {
        SRWLOCK                        g_HooksLock = SRWLOCK_INIT;
        Aoi::Vector<SafetyHookInline*> g_ActiveHooks;
    }

    bool Install(void* target, void* detour, SafetyHookInline& out, const char* name)
    {
        if (target == nullptr)
        {
            Aoi::LogError(App::Logger(), L"Failed to hook %hs: target is null", name);
            return false;
        }

        ::AcquireSRWLockExclusive(&g_HooksLock);
        if (out)
        {
            (void)out.disable();
            g_ActiveHooks.FindErase(&out);
            out = {};
        }

        auto res = SafetyHookInline::create(target, detour, SafetyHookInline::StartDisabled);
        if (!res.has_value())
        {
            ::ReleaseSRWLockExclusive(&g_HooksLock);
            Aoi::LogError(App::Logger(), L"Failed to hook %hs. Error %d", name, (int)res.error().type);
            return false;
        }

        out = std::move(*res);
        auto enableRes = out.enable();
        if (!enableRes.has_value())
        {
            out = {};
            ::ReleaseSRWLockExclusive(&g_HooksLock);
            Aoi::LogError(App::Logger(), L"Failed to enable hook %hs. Error %d", name, (int)enableRes.error().type);
            return false;
        }
        g_ActiveHooks.PushBack(&out);
        ::ReleaseSRWLockExclusive(&g_HooksLock);
        return true;
    }

    bool InstallModuleProc(HMODULE module, const char* procName, void* detour, SafetyHookInline& out)
    {
        void* procPtr = module != nullptr ? ::GetProcAddress(module, procName) : nullptr;
        if (procPtr == nullptr)
        {
            Aoi::LogError(App::Logger(), L"Proc %hs not found", procName);
            return false;
        }

        return Install(procPtr, detour, out, procName);
    }

    void Disable(SafetyHookInline& hook)
    {
        ::AcquireSRWLockExclusive(&g_HooksLock);
        (void)hook.disable();
        g_ActiveHooks.FindErase(&hook);
        ::ReleaseSRWLockExclusive(&g_HooksLock);
    }

    void DisableAll()
    {
        ::AcquireSRWLockExclusive(&g_HooksLock);
        for (SafetyHookInline* hook : g_ActiveHooks)
        {
            if (hook != nullptr)
                (void)hook->disable();
        }
        g_ActiveHooks.Clear();
        ::ReleaseSRWLockExclusive(&g_HooksLock);
    }
}
