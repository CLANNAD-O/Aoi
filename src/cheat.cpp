#include <pch.h>

#include "cheat.h"

namespace Cheat
{
    extern bool HookRuntimeInvoke();     // game_hooks.cpp
    extern bool HookGameFuncs();         // game_hooks.cpp
    extern bool HookWinProcs();          // win_hooks.cpp
    extern bool HookGraphics();          // graphics_hooks.cpp

    Context* G;

    static void SetupConfig(Hax::IniFile& ini);
    static bool WaitForUnityToLoad();

    template <typename Pred>
    static bool WaitUntil(ULONGLONG timeoutMs, const wchar_t* timeoutError, Pred&& pred)
    {
        const ULONGLONG start = ::GetTickCount64();
        while (!pred())
        {
            if (::GetTickCount64() - start >= timeoutMs)
            {
                if (timeoutError != nullptr)
                    Hax::LogError(G->Logger, L"%ls", timeoutError);
                return false;
            }
            ::Sleep(200);
        }
        return true;
    }

    static bool WaitForUnityProcess(ULONGLONG timeoutMs)
    {
        const ULONGLONG start = ::GetTickCount64();
        while (!Hax::Unity::IsUnityProcess())
        {
            if (::GetTickCount64() - start >= timeoutMs)
                return false;
            ::Sleep(100);
        }
        return true;
    }

    static void DisableAllHooks()
    {
        for (SafetyHookInline* hook : G->ActiveHooks)
        {
            if (hook != nullptr)
                (void)hook->disable();
        }
        G->ActiveHooks.Clear();
    }

    static void AbortInitialization()
    {
        DisableAllHooks();
        Hax::CloseLogFile(G->Logger);
    }

    static void ResolveModuleFilePaths(HMODULE module)
    {
        wchar_t modulePath[MAX_PATH]{};
        const DWORD length = ::GetModuleFileNameW(module, modulePath, (DWORD)_countof(modulePath));
        if (length == 0 || length >= (DWORD)_countof(modulePath))
            return;

        wchar_t* lastSlash = ::wcsrchr(modulePath, L'\\');
        if (lastSlash == nullptr)
            lastSlash = ::wcsrchr(modulePath, L'/');
        const size_t dirLen = lastSlash != nullptr ? (size_t)(lastSlash - modulePath + 1) : 0;

        struct FileTarget { const Hax::char16* Name; Hax::char16* Buffer; };
        const FileTarget targets[] =
        {
            { L"haxsdk.ini",      G->ConfigPath },
            { L"haxsdk_logs.txt", G->LogPath },
        };

        for (const FileTarget& target : targets)
        {
            const size_t nameLen = wcslen(target.Name);
            if (dirLen + nameLen + 1 > MAX_PATH)
                continue;

            if (dirLen > 0)
                wmemcpy(target.Buffer, modulePath, dirLen);
            wcscpy_s(target.Buffer + dirLen, MAX_PATH - dirLen, target.Name);
        }
    }

    void Initialize(HMODULE hCheatDll)
    {
        if (!WaitForUnityProcess(3000))
            return;

        HMODULE pinnedModule = nullptr;
        ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&Initialize), &pinnedModule);

        G = new Context();
        G->Handle = hCheatDll;

        ResolveModuleFilePaths(hCheatDll);
        G->Config.FileName = G->ConfigPath;

        SetupConfig(G->Config);
        Hax::InitLogFile(G->Logger, G->LogPath, G->UseConsole);

        if (!WaitForUnityToLoad())
        {
            Hax::LogError(G->Logger, L"Unity initialization failed; disabling mod");
            AbortInitialization();
            return;
        }

        Hax::Unity::Initialize(&G->Logger);

        if (!HookWinProcs())
        {
            Hax::LogError(G->Logger, L"Win hook installation failed; disabling mod");
            AbortInitialization();
            return;
        }

        if (!WaitUntil(60000, L"Timed out waiting for d3d11.dll; disabling mod", [] { return ::GetModuleHandleW(L"d3d11.dll") != nullptr; }))
        {
            AbortInitialization();
            return;
        }

        if (!HookGraphics())
        {
            Hax::LogError(G->Logger, L"Graphics hook installation failed; disabling mod");
            AbortInitialization();
            return;
        }

        if (!HookGameFuncs())
        {
            Hax::LogError(G->Logger, L"Game hook installation failed; disabling mod");
            AbortInitialization();
            return;
        }
    }

    template <int Default, int Min, int Max>
    static void IniFileRead_IntClamped(void* data, const char* str)
    {
        int value = Default;
        if (sscanf_s(str, "%d", &value) != 1)
            value = Default;

        *(int*)data = Hax::Clamp(value, Min, Max);
    }

    static void IniFileRead_MenuHotkey(void* data, const char* str)
    {
        int value = VK_OEM_3;
        if (sscanf_s(str, "%d", &value) != 1 || value < 0x08 || value > 255)
            value = VK_OEM_3;

        *(int*)data = value;
    }

    static void SetupConfig(Hax::IniFile& ini)
    {
        Hax::IniAddEntry(ini, "Settings", "UseConsole",       &G->UseConsole,       Hax::IniFileWrite_Bool, Hax::IniFileRead_Bool);
        Hax::IniAddEntry(ini, "Settings", "VkOpenClose",      &G->VkOpenClose,      Hax::IniFileWrite_Int,  IniFileRead_MenuHotkey);
        Hax::IniAddEntry(ini, "Settings", "Language",         &G->Language,         Hax::IniFileWrite_Int,  IniFileRead_IntClamped<0, 0, Lang_Count - 1>);
        Hax::IniAddEntry(ini, "Settings", "DarkenBackground", &G->DarkenBackground, Hax::IniFileWrite_Bool, Hax::IniFileRead_Bool);

        Hax::IniLoad(G->Config);
        G->Loc = g_LocDict[G->Language];
    }

    static bool WaitForUnityToLoad()
    {
        constexpr ULONGLONG kTimeoutMs = 60000;

        Hax::Log(G->Logger, L"Waiting for unity virtual machine...");
        if (!WaitUntil(kTimeoutMs, L"Timed out waiting for the Unity virtual machine", [] { return Hax::Unity::GetUvmHandle() != 0; }))
            return false;

        Hax::Log(G->Logger, L"Detected Unity backend: %ls", Hax::Unity::IsMono() ? L"Mono" : L"IL2CPP");

        HANDLE hEvent = ::CreateEvent(0, TRUE, FALSE, nullptr);
        if (hEvent == nullptr)
        {
            Hax::LogError(G->Logger, L"Failed to create Unity load event");
            return false;
        }

        ::AcquireSRWLockExclusive(&G->UnityLoadedLock);
        G->UnityLoadedEvent = hEvent;
        G->UnityLoadedEventPending.store(true, std::memory_order_release);
        ::ReleaseSRWLockExclusive(&G->UnityLoadedLock);

        if (!HookRuntimeInvoke())
        {
            ::AcquireSRWLockExclusive(&G->UnityLoadedLock);
            G->UnityLoadedEvent = nullptr;
            G->UnityLoadedEventPending.store(false, std::memory_order_release);
            ::ReleaseSRWLockExclusive(&G->UnityLoadedLock);
            ::CloseHandle(hEvent);
            return false;
        }

        Hax::Log(G->Logger, L"Waiting for unity...");
        const DWORD waitResult = ::WaitForSingleObject(hEvent, kTimeoutMs);

        ::AcquireSRWLockExclusive(&G->UnityLoadedLock);
        G->UnityLoadedEvent = nullptr;
        G->UnityLoadedEventPending.store(false, std::memory_order_release);
        ::ReleaseSRWLockExclusive(&G->UnityLoadedLock);
        ::CloseHandle(hEvent);

        (void)G->RuntimeInvokeHook.disable();
        G->ActiveHooks.FindErase(&G->RuntimeInvokeHook);

        if (waitResult != WAIT_OBJECT_0)
        {
            Hax::LogError(G->Logger, L"Timed out waiting for Unity initialization");
            return false;
        }

        return true;
    }
}
