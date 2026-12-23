#pragma once

#include <Windows.h>
#include <atomic>
#include <cstdint>

#include "overlay/menu/localization.h"

#include <sdk/unity/hax_unity.h>
#include <sdk/gui/hax_gui.h>
#include <safetyhook.hpp>

namespace Cheat
{
    void Initialize(HMODULE hCheatDll);

    inline uint64_t PackPoint(POINT pt)
    {
        return static_cast<uint64_t>(static_cast<uint32_t>(pt.x)) |
               (static_cast<uint64_t>(static_cast<uint32_t>(pt.y)) << 32);
    }

    inline POINT UnpackPoint(uint64_t packed)
    {
        return POINT{
            static_cast<LONG>(static_cast<uint32_t>(packed & 0xFFFFFFFFULL)),
            static_cast<LONG>(static_cast<uint32_t>(packed >> 32))
        };
    }

    struct Context
    {
        HMODULE                             Handle = nullptr;
        std::atomic<HWND>                   GameWndHandle{ nullptr };

        Hax::char16                         ConfigPath[MAX_PATH] = L"haxsdk.ini";
        Hax::char16                         LogPath[MAX_PATH] = L"haxsdk_logs.txt";
        Hax::IniFile                        Config{ L"haxsdk.ini" };
        Hax::LogFile                        Logger{};

        std::atomic<bool>                   MenuVisible{ false };

        // Settings
        bool                                UseConsole = false;
        bool                                DarkenBackground = false;
        int                                 VkOpenClose = VK_OEM_3;
        Lang                                Language = Lang_Eng;

        // Events
        std::atomic<bool>                   UnityLoadedEventPending{ false };
        SRWLOCK                             UnityLoadedLock = SRWLOCK_INIT;
        HANDLE                              UnityLoadedEvent = nullptr;

        // WinHooks
        std::atomic<bool>                   ForceCursorVisible{ false };
        std::atomic<bool>                   OrigCursorVisible{ false };
        std::atomic<bool>                   ForceCursorUnclip{ false };
        std::atomic<bool>                   GameInputPrevented{ false };
        std::atomic<bool>                   ForceCustomCursorTex{ false };
        std::atomic<bool>                   CursorPosLocked{ false };
        std::atomic<uint64_t>               LockedCursorPosPacked{ 0 };
        SRWLOCK                             ClipAreaLock = SRWLOCK_INIT;
        Hax::Optional<RECT>                 OrigClipArea{};
        HCURSOR                             OrigMouseTexture = nullptr;

        // Graphics
        IDXGISwapChain*                     SwapChain = nullptr;
        ID3D11RenderTargetView*             RenderTarget = nullptr;
        ID3D11Device*                       Device = nullptr;
        ID3D11DeviceContext*                DeviceContext = nullptr;

        // Overlay
        Hax::Gui::FontHandle                NunitoSans_SemiBold{};
        Hax::Gui::FontHandle                NunitoSans_Bold{};
        Hax::Gui::FontHandle                NunitoSans_ExtraBold{};
        Hax::Gui::FontHandle                Icons_Solid{};
        size_t                              KeyListenerId = 0;

        // Sync
        std::atomic<UINT>                   ToggleMenuMsg{ 0 };
        std::atomic<DWORD>                  RenderThreadId{ 0 };
        std::atomic_flag                    ExitSaved = ATOMIC_FLAG_INIT;

        // Runtime
        Hax::Handle                         UvmThread = 0;
        const Hax::WStringView*             Loc = g_LocDict[0];

        // Hooks
        SafetyHookInline                    RuntimeInvokeHook;
        SafetyHookInline                    PresentHook;
        SafetyHookInline                    ResizeBuffersHook;

        SafetyHookInline                    SetCursorHook;
        SafetyHookInline                    GetCursorPosHook;
        SafetyHookInline                    ShowCursorHook;
        SafetyHookInline                    ClipCursorHook;
        SafetyHookInline                    SetCursorPosHook;
        SafetyHookInline                    GetAsyncKeyStateHook;
        SafetyHookInline                    GetKeyStateHook;
        SafetyHookInline                    GetKeyboardStateHook;
        SafetyHookInline                    PeekMessageAHook;
        SafetyHookInline                    PeekMessageWHook;
        SafetyHookInline                    GetMessageAHook;
        SafetyHookInline                    GetMessageWHook;
        SafetyHookInline                    TerminateProcessHook;
        SafetyHookInline                    ExitProcessHook;

        Hax::Vector<SafetyHookInline*>      ActiveHooks;
    };

    extern Context* G;
}
