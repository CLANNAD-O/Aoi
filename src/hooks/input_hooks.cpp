#include <pch.h>

#include <app.h>
#include <hooks/hook_manager.h>
#include <hooks/input_hooks.h>

#include <atomic>
#include <cstdint>

namespace Aoi::InputHooks
{
    namespace
    {
        SafetyHookInline      g_SetCursorHook;
        SafetyHookInline      g_GetCursorPosHook;
        SafetyHookInline      g_ShowCursorHook;
        SafetyHookInline      g_ClipCursorHook;
        SafetyHookInline      g_SetCursorPosHook;
        SafetyHookInline      g_GetAsyncKeyStateHook;
        SafetyHookInline      g_GetKeyStateHook;
        SafetyHookInline      g_GetKeyboardStateHook;
        SafetyHookInline      g_PeekMessageAHook;
        SafetyHookInline      g_PeekMessageWHook;
        SafetyHookInline      g_GetMessageAHook;
        SafetyHookInline      g_GetMessageWHook;
        SafetyHookInline      g_TerminateProcessHook;
        SafetyHookInline      g_ExitProcessHook;

        std::atomic<bool>     g_MenuVisible{ false };
        std::atomic<bool>     g_ForceCursorVisible{ false };
        std::atomic<bool>     g_OrigCursorVisible{ false };
        std::atomic<bool>     g_ForceCursorUnclip{ false };
        std::atomic<bool>     g_GameInputPrevented{ false };
        std::atomic<bool>     g_ForceCustomCursorTex{ false };
        std::atomic<bool>     g_CursorPosLocked{ false };
        std::atomic<uint64_t> g_LockedCursorPosPacked{ 0 };
        SRWLOCK               g_ClipAreaLock = SRWLOCK_INIT;
        Aoi::Optional<RECT>   g_OrigClipArea{};
        HCURSOR               g_OrigMouseTexture = nullptr;

        std::atomic<UINT>     g_ToggleMenuMsg{ 0 };
        std::atomic<HWND>     g_GameWndHandle{ nullptr };
        std::atomic<DWORD>    g_RenderThreadId{ 0 };

        uint64_t PackPoint(POINT pt)
        {
            return static_cast<uint64_t>(static_cast<uint32_t>(pt.x)) |
                   (static_cast<uint64_t>(static_cast<uint32_t>(pt.y)) << 32);
        }

        POINT UnpackPoint(uint64_t packed)
        {
            return POINT{
                static_cast<LONG>(static_cast<uint32_t>(packed & 0xFFFFFFFFULL)),
                static_cast<LONG>(static_cast<uint32_t>(packed >> 32))
            };
        }

        bool ShouldBlockGameInput()
        {
            return g_GameInputPrevented.load(std::memory_order_acquire) &&
                   ::GetCurrentThreadId() != g_RenderThreadId.load(std::memory_order_acquire);
        }

        void OpenMenu()
        {
            POINT pos{};
            ::GetCursorPos(&pos);
            g_LockedCursorPosPacked.store(PackPoint(pos), std::memory_order_release);
            g_CursorPosLocked.store(true, std::memory_order_release);

            if (!g_ForceCursorVisible.load(std::memory_order_acquire))
            {
                int count = ::ShowCursor(TRUE);
                g_OrigCursorVisible.store(count > 0, std::memory_order_release);

                while (count != 0)
                    count = ::ShowCursor(count > 0 ? FALSE : TRUE);

                g_ForceCursorVisible.store(true, std::memory_order_release);
            }

            if (!g_ForceCustomCursorTex.load(std::memory_order_acquire))
            {
                g_OrigMouseTexture = ::GetCursor();
                ::SetCursor((HCURSOR)Aoi::Gui::GetMouseTexture());
                g_ForceCustomCursorTex.store(true, std::memory_order_release);
            }

            if (!g_ForceCursorUnclip.load(std::memory_order_acquire))
            {
                RECT clipArea{};
                const bool hasClip = ::GetClipCursor(&clipArea) != FALSE;

                ::AcquireSRWLockExclusive(&g_ClipAreaLock);
                g_OrigClipArea.Reset();
                if (hasClip)
                    g_OrigClipArea = clipArea;
                ::ReleaseSRWLockExclusive(&g_ClipAreaLock);

                ::ClipCursor(nullptr);

                g_ForceCursorUnclip.store(true, std::memory_order_release);
            }

            g_GameInputPrevented.store(true, std::memory_order_release);
            g_MenuVisible.store(true, std::memory_order_release);
        }

        void CloseMenu()
        {
            if (g_ForceCursorVisible.load(std::memory_order_acquire))
            {
                g_ForceCursorVisible.store(false, std::memory_order_release);

                int count = ::ShowCursor(TRUE);
                while (count != 0)
                    count = ::ShowCursor(count > 0 ? FALSE : TRUE);

                if (!g_OrigCursorVisible.load(std::memory_order_acquire))
                    ::ShowCursor(FALSE);
            }

            if (g_ForceCustomCursorTex.load(std::memory_order_acquire))
            {
                g_ForceCustomCursorTex.store(false, std::memory_order_release);
                ::SetCursor(g_OrigMouseTexture);
            }

            g_ForceCursorUnclip.store(false, std::memory_order_release);
            Aoi::Optional<RECT> clipArea{};
            ::AcquireSRWLockShared(&g_ClipAreaLock);
            clipArea = g_OrigClipArea;
            ::ReleaseSRWLockShared(&g_ClipAreaLock);
            ::ClipCursor(clipArea.HasValue() ? &clipArea.Value() : nullptr);

            g_GameInputPrevented.store(false, std::memory_order_release);
            g_CursorPosLocked.store(false, std::memory_order_release);
            g_MenuVisible.store(false, std::memory_order_release);

            App::SaveConfig();
        }

        void HandleMessage(MSG* msg)
        {
            const UINT toggleMsg = g_ToggleMenuMsg.load(std::memory_order_acquire);
            if (toggleMsg != 0 && msg->message == toggleMsg)
            {
                g_MenuVisible.load(std::memory_order_acquire) ? CloseMenu() : OpenMenu();
                msg->message = WM_NULL;
                return;
            }

            if (Aoi::Gui::HandleWndMsg(msg->hwnd, msg->message, msg->wParam, msg->lParam))
                msg->message = WM_NULL;

            if (ShouldBlockGameInput())
            {
                switch (msg->message)
                {
                case WM_KEYDOWN:
                case WM_KEYUP:
                case WM_SYSKEYDOWN:
                case WM_SYSKEYUP:
                case WM_CHAR:
                case WM_MOUSEWHEEL:
                case WM_MOUSEHWHEEL:
                case WM_XBUTTONDOWN:
                case WM_XBUTTONUP:
                case WM_XBUTTONDBLCLK:
                case WM_LBUTTONDOWN:
                case WM_RBUTTONDOWN:
                case WM_MBUTTONDOWN:
                case WM_LBUTTONUP:
                case WM_RBUTTONUP:
                case WM_MBUTTONUP:
                case WM_LBUTTONDBLCLK:
                case WM_RBUTTONDBLCLK:
                case WM_MBUTTONDBLCLK:
                case WM_INPUT:
                    msg->message = WM_NULL;
                    break;
                }
            }
        }

        HCURSOR WINAPI Hooked_SetCursor(HCURSOR icon)
        {
            if (g_ForceCustomCursorTex.load(std::memory_order_acquire))
                icon = (HCURSOR)Aoi::Gui::GetMouseTexture();

            return g_SetCursorHook.unsafe_stdcall<HCURSOR, HCURSOR>(icon);
        }

        BOOL WINAPI Hooked_GetCursorPos(LPPOINT lpPoint)
        {
            if (g_CursorPosLocked.load(std::memory_order_acquire) && lpPoint != nullptr)
            {
                *lpPoint = UnpackPoint(g_LockedCursorPosPacked.load(std::memory_order_acquire));
                return TRUE;
            }

            return g_GetCursorPosHook.unsafe_stdcall<BOOL, LPPOINT>(lpPoint);
        }

        int WINAPI Hooked_ShowCursor(BOOL bShow)
        {
            if (g_ForceCursorVisible.load(std::memory_order_acquire))
            {
                g_OrigCursorVisible.store(bShow != FALSE, std::memory_order_relaxed);
                return bShow ? 1 : -1;
            }

            return g_ShowCursorHook.unsafe_stdcall<int, BOOL>(bShow);
        }

        BOOL WINAPI Hooked_ClipCursor(const RECT* lpRect)
        {
            if (g_ForceCursorUnclip.load(std::memory_order_acquire))
            {
                ::AcquireSRWLockExclusive(&g_ClipAreaLock);
                if (lpRect != nullptr)
                    g_OrigClipArea = *lpRect;
                else
                    g_OrigClipArea.Reset();
                ::ReleaseSRWLockExclusive(&g_ClipAreaLock);
                lpRect = nullptr;
            }

            return g_ClipCursorHook.unsafe_stdcall<BOOL, const RECT*>(lpRect);
        }

        BOOL WINAPI Hooked_SetCursorPos(int x, int y)
        {
            if (g_CursorPosLocked.load(std::memory_order_acquire))
                return TRUE;

            return g_SetCursorPosHook.unsafe_stdcall<BOOL, int, int>(x, y);
        }

        SHORT WINAPI Hooked_GetAsyncKeyState(int vKey)
        {
            if (ShouldBlockGameInput())
                return 0;

            return g_GetAsyncKeyStateHook.unsafe_stdcall<SHORT, int>(vKey);
        }

        SHORT WINAPI Hooked_GetKeyState(int vKey)
        {
            if (ShouldBlockGameInput())
                return 0;

            return g_GetKeyStateHook.unsafe_stdcall<SHORT, int>(vKey);
        }

        BOOL WINAPI Hooked_GetKeyboardState(PBYTE lpKeyState)
        {
            BOOL result = g_GetKeyboardStateHook.unsafe_stdcall<BOOL, PBYTE>(lpKeyState);

            if (ShouldBlockGameInput() && lpKeyState != nullptr)
                memset(lpKeyState, 0, 256);

            return result;
        }

        BOOL WINAPI Hooked_PeekMessageA(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg)
        {
            if (!g_PeekMessageAHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, wRemoveMsg))
                return FALSE;

            if (lpMsg != nullptr && (wRemoveMsg & PM_REMOVE) != 0)
                HandleMessage(lpMsg);

            return TRUE;
        }

        BOOL WINAPI Hooked_PeekMessageW(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg)
        {
            BOOL ret = g_PeekMessageWHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, wRemoveMsg);
            if (!ret)
                return FALSE;

            if (lpMsg != nullptr && (wRemoveMsg & PM_REMOVE) != 0)
                HandleMessage(lpMsg);

            return ret;
        }

        BOOL WINAPI Hooked_GetMessageW(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax)
        {
            BOOL ret = g_GetMessageWHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax);
            if (ret <= 0)
                return ret;

            if (lpMsg != nullptr)
                HandleMessage(lpMsg);

            return ret;
        }

        BOOL WINAPI Hooked_GetMessageA(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax)
        {
            BOOL ret = g_GetMessageAHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax);
            if (ret <= 0)
                return ret;

            if (lpMsg != nullptr)
                HandleMessage(lpMsg);

            return ret;
        }

        BOOL WINAPI Hooked_TerminateProcess(HANDLE handle, UINT exitCode)
        {
            const bool currentProcess = (handle == ::GetCurrentProcess()) ||
                                        (::GetProcessId(handle) == ::GetCurrentProcessId());
            if (currentProcess)
                App::SaveAndCloseOnExit();

            return g_TerminateProcessHook.unsafe_stdcall<BOOL, HANDLE, UINT>(handle, exitCode);
        }

        void WINAPI Hooked_ExitProcess(UINT exitCode)
        {
            App::SaveAndCloseOnExit();
            g_ExitProcessHook.unsafe_stdcall<void, UINT>(exitCode);
        }
    }

    bool Install()
    {
        struct ProcHook
        {
            const char*       Name;
            void*             Detour;
            SafetyHookInline* Out;
        };

        g_ToggleMenuMsg.store(::RegisterWindowMessageW(L"Aoi_ToggleMenu"), std::memory_order_release);

        HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
        const ProcHook user32Hooks[] =
        {
            { "SetCursor",        Hooked_SetCursor,        &g_SetCursorHook },
            { "ClipCursor",       Hooked_ClipCursor,       &g_ClipCursorHook },
            { "GetCursorPos",     Hooked_GetCursorPos,     &g_GetCursorPosHook },
            { "ShowCursor",       Hooked_ShowCursor,       &g_ShowCursorHook },
            { "SetCursorPos",     Hooked_SetCursorPos,     &g_SetCursorPosHook },
            { "GetAsyncKeyState", Hooked_GetAsyncKeyState, &g_GetAsyncKeyStateHook },
            { "GetKeyState",      Hooked_GetKeyState,      &g_GetKeyStateHook },
            { "GetKeyboardState", Hooked_GetKeyboardState, &g_GetKeyboardStateHook },
            { "PeekMessageA",     Hooked_PeekMessageA,     &g_PeekMessageAHook },
            { "PeekMessageW",     Hooked_PeekMessageW,     &g_PeekMessageWHook },
            { "GetMessageA",      Hooked_GetMessageA,      &g_GetMessageAHook },
            { "GetMessageW",      Hooked_GetMessageW,      &g_GetMessageWHook },
        };
        for (const ProcHook& entry : user32Hooks)
        {
            if (!Hooks::InstallModuleProc(user32, entry.Name, entry.Detour, *entry.Out))
                return false;
        }

        HMODULE kernel32 = ::GetModuleHandleW(L"kernel32.dll");
        const ProcHook kernel32Hooks[] =
        {
            { "TerminateProcess", Hooked_TerminateProcess, &g_TerminateProcessHook },
            { "ExitProcess",      Hooked_ExitProcess,      &g_ExitProcessHook },
        };
        for (const ProcHook& entry : kernel32Hooks)
        {
            if (!Hooks::InstallModuleProc(kernel32, entry.Name, entry.Detour, *entry.Out))
                return false;
        }

        return true;
    }

    bool IsMenuVisible()
    {
        return g_MenuVisible.load(std::memory_order_acquire);
    }

    void SetGameWindow(HWND hwnd)
    {
        g_GameWndHandle.store(hwnd, std::memory_order_release);
    }

    void SetRenderThreadId(DWORD threadId)
    {
        g_RenderThreadId.store(threadId, std::memory_order_release);
    }

    void RequestToggleMenu()
    {
        const UINT msg = g_ToggleMenuMsg.load(std::memory_order_acquire);
        const HWND hwnd = g_GameWndHandle.load(std::memory_order_acquire);
        if (msg != 0 && hwnd != nullptr)
            ::PostMessageW(hwnd, msg, 0, 0);
    }
}
