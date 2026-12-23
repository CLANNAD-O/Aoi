#include <pch.h>

#include <cheat.h>

namespace Cheat
{
    extern bool Hook(void* ptr, void* detour, SafetyHookInline& out, const char* name);
    extern bool HookModuleProc(HMODULE module, const char* procName, void* procHook, SafetyHookInline& out);

    static void* Hooked_RuntimeInvoke(void* a1, void* a2, void* a3, void* a4)
    {
        void* ret = G->RuntimeInvokeHook.unsafe_call<void*>(a1, a2, a3, a4);

        if (G->UnityLoadedEventPending.load(std::memory_order_acquire) && a1 != nullptr)
        {
            using Func = const char* (*)(void*);
            static Func method_get_name = (Func)::GetProcAddress(
                (HMODULE)Hax::Unity::GetUvmHandle(),
                Hax::Unity::IsMono() ? "mono_method_get_name" : "il2cpp_method_get_name");

            if (method_get_name != nullptr)
            {
                const char* rawName = method_get_name(a1);
                if (rawName != nullptr && Hax::StringView(rawName) == "Update")
                {
                    ::AcquireSRWLockExclusive(&G->UnityLoadedLock);
                    if (G->UnityLoadedEvent != nullptr)
                    {
                        ::SetEvent(G->UnityLoadedEvent);
                        G->UnityLoadedEvent = nullptr;
                    }
                    G->UnityLoadedEventPending.store(false, std::memory_order_release);
                    ::ReleaseSRWLockExclusive(&G->UnityLoadedLock);
                }
            }
        }

        return ret;
    }

    bool HookRuntimeInvoke()
    {
        const char* invokeProc = Hax::Unity::IsMono() ? "mono_runtime_invoke" : "il2cpp_runtime_invoke";
        if (!HookModuleProc((HMODULE)Hax::Unity::GetUvmHandle(), invokeProc, Hooked_RuntimeInvoke, G->RuntimeInvokeHook))
            return false;

        ::FlushInstructionCache(::GetCurrentProcess(), nullptr, 0);
        ::Sleep(20);
        return true;
    }

    // Extension point: install game-specific Unity hooks here.
    bool HookGameFuncs()
    {
        Hax::LogDebug(G->Logger, L"No game-specific hooks configured.");
        return true;
    }
}
