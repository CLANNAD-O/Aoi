#include <src/pch.h>

#include <src/cheat.h>

namespace Cheat
{
    extern bool Hook(void* ptr, void* detour, SafetyHookInline& out, const char* name);
    extern bool HookModuleProc(HMODULE module, const char* procName, void* procHook, SafetyHookInline& out);

    static void* Hooked_MonoRuntimeInvoke(void* a1, void* a2, void* a3, void* a4)
    {
        void* ret = G->MonoRuntimeInvokeHook.unsafe_call<void*>(a1, a2, a3, a4);

        if (G->UnityLoadedEvent != nullptr)
        {
            using Func = const char* (*)(void*);
            static Func mono_method_get_name = (Func)::GetProcAddress((HMODULE)Hax::Unity::GetUvmHandle(), "mono_method_get_name");

            if (mono_method_get_name != nullptr)
            {
                Hax::StringView methodName = mono_method_get_name(a1);
                if (methodName == "Update")
                {
                    ::SetEvent(G->UnityLoadedEvent);
                    G->UnityLoadedEvent = nullptr;
                }
            }
        }

        return ret;
    }

    bool HookMonoRuntimeInvoke()
    {
        if (!HookModuleProc((HMODULE)Hax::Unity::GetUvmHandle(), "mono_runtime_invoke", Hooked_MonoRuntimeInvoke, G->MonoRuntimeInvokeHook))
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
