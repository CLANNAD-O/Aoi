#pragma once

#include <Windows.h>

#include "overlay/menu/localization.h"

#include <third_party/haxsdk/unity/hax_unity.h>
#include <third_party/haxsdk/gui/hax_gui.h>
#include <third_party/safetyhook/safetyhook.hpp>

namespace Cheat
{
    void Initialize(HMODULE hCheatDll);

    struct Context
    {
        HMODULE                             Handle = nullptr;
        HWND                                GameWndHandle = nullptr;

        Hax::char16                         ConfigPath[MAX_PATH] = L"haxsdk.ini";
        Hax::char16                         LogPath[MAX_PATH] = L"haxsdk_logs.txt";
        Hax::IniFile                        Config{ L"haxsdk.ini" };
        Hax::LogFile                        Logger{};

        bool                                MenuVisible = false;

        // Settings
        bool                                UseConsole = false;
        bool                                DarkenBackground = false;
        int                                 VkOpenClose = VK_OEM_3;
        Lang                                Language = Lang_Eng;

        // Events
        HANDLE                              UnityLoadedEvent = nullptr;

        // WinHooks
        bool                                ForceCursorVisible = false;
        bool                                OrigCursorVisible = false;
        bool                                ForceCursorUnclip = false;
        bool                                OrigCursorUnclip = false;
        bool                                GameInputPrevented = false;
        bool                                ForceCustomCursorTex = false;
        Hax::Optional<POINT>                LockedCursorPos{};
        Hax::Optional<RECT>                 OrigClipArea{};
        HCURSOR                             OrigMouseTexture = nullptr;

        // Graphics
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
        UINT                                ToggleMenuMsg = 0;
        DWORD                               RenderThreadId = 0;

        // Runtime
        Hax::Handle                         UvmThread = 0;
        const Hax::WStringView*             Loc = g_LocDict[0];

        // Hooks
        SafetyHookInline                    MonoRuntimeInvokeHook;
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
