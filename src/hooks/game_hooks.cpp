#include <pch.h>

#include <app.h>
#include <hooks/game_hooks.h>
#include <hooks/hook_manager.h>

#include <atomic>

namespace Aoi::GameHooks
{
    namespace
    {
        SafetyHookInline  g_RuntimeInvokeHook;
        std::atomic<bool> g_UnityLoadedPending{ false };
        SRWLOCK           g_UnityLoadedLock = SRWLOCK_INIT;
        HANDLE            g_UnityLoadedEvent = nullptr;

        bool IsUnityLifecycleMethod(const char* rawName)
        {
            if (rawName == nullptr)
                return false;

            const Aoi::StringView name(rawName);
            return name == "Update" ||
                   name == "FixedUpdate" ||
                   name == "LateUpdate" ||
                   name == "Awake" ||
                   name == "Start" ||
                   name == "OnEnable";
        }

        void* Hooked_RuntimeInvoke(void* a1, void* a2, void* a3, void* a4)
        {
            void* ret = g_RuntimeInvokeHook.unsafe_call<void*>(a1, a2, a3, a4);

            if (g_UnityLoadedPending.load(std::memory_order_acquire) && a1 != nullptr)
            {
                using Func = const char* (*)(void*);
                static Func method_get_name = (Func)::GetProcAddress(
                    (HMODULE)Aoi::Unity::GetUvmHandle(),
                    Aoi::Unity::IsMono() ? "mono_method_get_name" : "il2cpp_method_get_name");

                if (method_get_name != nullptr)
                {
                    if (IsUnityLifecycleMethod(method_get_name(a1)))
                    {
                        ::AcquireSRWLockExclusive(&g_UnityLoadedLock);
                        if (g_UnityLoadedEvent != nullptr)
                        {
                            ::SetEvent(g_UnityLoadedEvent);
                            g_UnityLoadedEvent = nullptr;
                        }
                        g_UnityLoadedPending.store(false, std::memory_order_release);
                        ::ReleaseSRWLockExclusive(&g_UnityLoadedLock);
                    }
                }
            }

            return ret;
        }
    }

    bool WaitForUnityReady(ULONGLONG timeoutMs)
    {
        Aoi::Log(App::Logger(), L"Waiting for Unity virtual machine...");
        const ULONGLONG start = ::GetTickCount64();
        while (Aoi::Unity::GetUvmHandle() == 0)
        {
            if (::GetTickCount64() - start >= timeoutMs)
            {
                Aoi::LogError(App::Logger(), L"Timed out waiting for the Unity virtual machine");
                return false;
            }
            ::Sleep(200);
        }

        Aoi::Log(App::Logger(), L"Detected Unity backend: %ls", Aoi::Unity::IsMono() ? L"Mono" : L"IL2CPP");

        HANDLE hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (hEvent == nullptr)
        {
            Aoi::LogError(App::Logger(), L"Failed to create Unity load event");
            return false;
        }

        ::AcquireSRWLockExclusive(&g_UnityLoadedLock);
        g_UnityLoadedEvent = hEvent;
        g_UnityLoadedPending.store(true, std::memory_order_release);
        ::ReleaseSRWLockExclusive(&g_UnityLoadedLock);

        const char* invokeProc = Aoi::Unity::IsMono() ? "mono_runtime_invoke" : "il2cpp_runtime_invoke";
        if (!Hooks::InstallModuleProc((HMODULE)Aoi::Unity::GetUvmHandle(), invokeProc, Hooked_RuntimeInvoke, g_RuntimeInvokeHook))
        {
            ::AcquireSRWLockExclusive(&g_UnityLoadedLock);
            g_UnityLoadedEvent = nullptr;
            g_UnityLoadedPending.store(false, std::memory_order_release);
            ::ReleaseSRWLockExclusive(&g_UnityLoadedLock);
            ::CloseHandle(hEvent);
            return false;
        }

        ::FlushInstructionCache(::GetCurrentProcess(), nullptr, 0);
        ::Sleep(20);

        Aoi::Log(App::Logger(), L"Waiting for Unity...");
        const ULONGLONG elapsed = ::GetTickCount64() - start;
        const ULONGLONG remaining = (elapsed < timeoutMs) ? (timeoutMs - elapsed) : 0;
        const DWORD waitTimeout = static_cast<DWORD>(Aoi::Min(remaining, static_cast<ULONGLONG>(INFINITE - 1)));
        const DWORD waitResult = ::WaitForSingleObject(hEvent, waitTimeout);

        ::AcquireSRWLockExclusive(&g_UnityLoadedLock);
        g_UnityLoadedEvent = nullptr;
        g_UnityLoadedPending.store(false, std::memory_order_release);
        ::ReleaseSRWLockExclusive(&g_UnityLoadedLock);
        ::CloseHandle(hEvent);

        Hooks::Disable(g_RuntimeInvokeHook);

        if (waitResult != WAIT_OBJECT_0)
        {
            Aoi::LogError(App::Logger(), L"Timed out waiting for Unity initialization");
            return false;
        }

        return true;
    }

    // Extension point: install game-specific Unity hooks here.
    bool InstallGameHooks()
    {
        Aoi::LogDebug(App::Logger(), L"No game-specific hooks configured.");
        return true;
    }
}
