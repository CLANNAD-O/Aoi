#include <pch.h>

#include <app.h>
#include <hooks/game_hooks.h>
#include <hooks/graphics_hooks.h>
#include <hooks/hook_manager.h>
#include <hooks/input_hooks.h>

#include <atomic>

namespace Aoi::App
{
    namespace
    {
        HMODULE                     g_Module = nullptr;
        Aoi::char16                 g_ConfigPath[MAX_PATH] = L"aoi.ini";
        Aoi::char16                 g_LogPath[MAX_PATH] = L"aoi.log";
        Aoi::IniFile                g_Config{ L"aoi.ini" };
        SRWLOCK                     g_ConfigLock = SRWLOCK_INIT;
        Aoi::LogFile                g_Logger{};
        Settings                    g_Settings{};
        std::atomic<const WStringView*> g_Loc{ g_LocDict[Lang_Eng] };
        std::atomic_flag            g_ExitSaved = ATOMIC_FLAG_INIT;

        template <typename Pred>
        bool WaitUntil(ULONGLONG timeoutMs, const wchar_t* timeoutError, Pred&& pred)
        {
            const ULONGLONG start = ::GetTickCount64();
            while (!pred())
            {
                if (::GetTickCount64() - start >= timeoutMs)
                {
                    if (timeoutError != nullptr)
                        Aoi::LogError(g_Logger, L"%ls", timeoutError);
                    return false;
                }
                ::Sleep(200);
            }
            return true;
        }

        bool IsKnownHelperProcess()
        {
            wchar_t exePath[MAX_PATH]{};
            const DWORD length = ::GetModuleFileNameW(nullptr, exePath, (DWORD)_countof(exePath));
            if (length == 0 || length >= (DWORD)_countof(exePath))
                return false;

            const wchar_t* baseName = exePath;
            for (const wchar_t* p = exePath; *p != L'\0'; ++p)
            {
                if (*p == L'\\' || *p == L'/')
                    baseName = p + 1;
            }

            static constexpr const wchar_t* kIgnoredExes[] =
            {
                L"UnityCrashHandler64.exe",
                L"UnityCrashHandler32.exe",
                L"CrashReportClient.exe",
            };

            for (const wchar_t* ignored : kIgnoredExes)
            {
                if (::_wcsicmp(baseName, ignored) == 0)
                    return true;
            }
            return false;
        }

        bool WaitForUnityProcess(ULONGLONG timeoutMs)
        {
            const ULONGLONG start = ::GetTickCount64();
            while (!Aoi::Unity::IsUnityProcess())
            {
                if (::GetTickCount64() - start >= timeoutMs)
                    return false;
                ::Sleep(100);
            }
            return true;
        }

        void AbortInitialization()
        {
            Hooks::DisableAll();
            InputHooks::Shutdown();
            GraphicsHooks::Shutdown();
            Aoi::CloseLogFile(g_Logger);
        }

        void ResolveModuleFilePaths(HMODULE module)
        {
            wchar_t modulePath[MAX_PATH]{};
            const DWORD length = ::GetModuleFileNameW(module, modulePath, (DWORD)_countof(modulePath));
            if (length == 0 || length >= (DWORD)_countof(modulePath))
                return;

            wchar_t* lastSlash = ::wcsrchr(modulePath, L'\\');
            if (lastSlash == nullptr)
                lastSlash = ::wcsrchr(modulePath, L'/');
            const size_t dirLen = lastSlash != nullptr ? (size_t)(lastSlash - modulePath + 1) : 0;

            struct FileTarget { const Aoi::char16* Name; Aoi::char16* Buffer; };
            const FileTarget targets[] =
            {
                { L"aoi.ini", g_ConfigPath },
                { L"aoi.log", g_LogPath },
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

        template <int Default, int Min, int Max>
        void IniFileRead_IntClamped(void* data, const char* str)
        {
            int value = Default;
            if (sscanf_s(str, "%d", &value) != 1)
                value = Default;

            *(int*)data = Aoi::Clamp(value, Min, Max);
        }

        void IniFileRead_MenuHotkey(void* data, const char* str)
        {
            int value = VK_OEM_3;
            if (sscanf_s(str, "%d", &value) != 1 || value < 0x08 || value > 255)
                value = VK_OEM_3;

            *(int*)data = value;
        }

        void SetupConfig()
        {
            ::AcquireSRWLockExclusive(&g_ConfigLock);
            g_Config.FileName = g_ConfigPath;

            Aoi::IniAddEntry(g_Config, "Settings", "UseConsole",       &g_Settings.UseConsole,       Aoi::IniFileWrite_Bool, Aoi::IniFileRead_Bool);
            Aoi::IniAddEntry(g_Config, "Settings", "VkOpenClose",      &g_Settings.VkOpenClose,      Aoi::IniFileWrite_Int,  IniFileRead_MenuHotkey);
            Aoi::IniAddEntry(g_Config, "Settings", "Language",         &g_Settings.Language,         Aoi::IniFileWrite_Int,  IniFileRead_IntClamped<0, 0, Lang_Count - 1>);
            Aoi::IniAddEntry(g_Config, "Settings", "DarkenBackground", &g_Settings.DarkenBackground, Aoi::IniFileWrite_Bool, Aoi::IniFileRead_Bool);

            Aoi::IniLoad(g_Config);
            g_Loc.store(g_LocDict[g_Settings.Language], std::memory_order_release);
            ::ReleaseSRWLockExclusive(&g_ConfigLock);
        }
    }

    HMODULE Module()
    {
        return g_Module;
    }

    Aoi::LogFile& Logger()
    {
        return g_Logger;
    }

    Aoi::IniFile& Config()
    {
        return g_Config;
    }

    Settings& GetSettings()
    {
        return g_Settings;
    }

    const WStringView* Loc()
    {
        return g_Loc.load(std::memory_order_acquire);
    }

    void SetLanguage(Lang lang)
    {
        ::AcquireSRWLockExclusive(&g_ConfigLock);
        g_Settings.Language = lang;
        g_Loc.store(g_LocDict[lang], std::memory_order_release);
        ::ReleaseSRWLockExclusive(&g_ConfigLock);
    }

    void SetUseConsole(bool enabled)
    {
        ::AcquireSRWLockExclusive(&g_ConfigLock);
        g_Settings.UseConsole = enabled;
        Aoi::IniSave(g_Config);
        ::ReleaseSRWLockExclusive(&g_ConfigLock);

        Aoi::SetLogConsoleEnabled(g_Logger, enabled);
        Aoi::Log(g_Logger, L"Debug console %ls", enabled ? L"enabled" : L"disabled");
    }

    void ReloadConfig()
    {
        bool useConsole = false;
        ::AcquireSRWLockExclusive(&g_ConfigLock);
        Aoi::IniLoad(g_Config);
        g_Loc.store(g_LocDict[g_Settings.Language], std::memory_order_release);
        useConsole = g_Settings.UseConsole;
        ::ReleaseSRWLockExclusive(&g_ConfigLock);

        Aoi::SetLogConsoleEnabled(g_Logger, useConsole);
        Aoi::Log(g_Logger, L"Reloaded config from %ls", g_ConfigPath);
    }

    void SaveConfig()
    {
        ::AcquireSRWLockExclusive(&g_ConfigLock);
        Aoi::IniSave(g_Config);
        ::ReleaseSRWLockExclusive(&g_ConfigLock);
    }

    void SaveAndCloseOnExit()
    {
        if (!g_ExitSaved.test_and_set(std::memory_order_acq_rel))
        {
            Aoi::Log(g_Logger, L"Saving ini...");
            ::AcquireSRWLockExclusive(&g_ConfigLock);
            Aoi::IniSave(g_Config);
            ::ReleaseSRWLockExclusive(&g_ConfigLock);
            Aoi::CloseLogFile(g_Logger);
        }
    }

    bool Initialize(HMODULE module)
    {
        if (IsKnownHelperProcess())
            return false;

        if (!WaitForUnityProcess(10000))
            return false;

        HMODULE pinnedModule = nullptr;
        ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&Initialize), &pinnedModule);

        g_Module = module;

        ResolveModuleFilePaths(module);
        SetupConfig();
        Aoi::InitLogFile(g_Logger, g_LogPath, g_Settings.UseConsole);

        constexpr ULONGLONG kTimeoutMs = 60000;
        if (!GameHooks::WaitForUnityReady(kTimeoutMs))
        {
            Aoi::LogError(g_Logger, L"Unity initialization failed; disabling Aoi");
            AbortInitialization();
            return true;
        }

        Aoi::Unity::Initialize(&g_Logger);

        if (!GameHooks::InstallGameHooks())
        {
            Aoi::LogError(g_Logger, L"Game hook installation failed; disabling Aoi");
            AbortInitialization();
            return true;
        }

        if (!InputHooks::Install())
        {
            Aoi::LogError(g_Logger, L"Input hook installation failed; disabling Aoi");
            AbortInitialization();
            return true;
        }

        if (!WaitUntil(kTimeoutMs, L"Timed out waiting for DirectX (d3d11.dll / d3d12.dll); disabling Aoi",
            [] { return ::GetModuleHandleW(L"dxgi.dll") != nullptr &&
                        (::GetModuleHandleW(L"d3d11.dll") != nullptr || ::GetModuleHandleW(L"d3d12.dll") != nullptr); }))
        {
            if (::GetModuleHandleW(L"vulkan-1.dll") != nullptr)
                Aoi::LogError(g_Logger, L"Detected vulkan-1.dll; Aoi currently supports DirectX 11 / DirectX 12 only");
            AbortInitialization();
            return true;
        }

        if (!GraphicsHooks::Install())
        {
            Aoi::LogError(g_Logger, L"Graphics hook installation failed; disabling Aoi");
            AbortInitialization();
            return true;
        }

        return true;
    }
}
