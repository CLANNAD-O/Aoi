#include <pch.h>

#include <cheat.h>

namespace Cheat
{
    static HCURSOR WINAPI   Hooked_SetCursor(HCURSOR cursor);
    static BOOL WINAPI      Hooked_GetCursorPos(LPPOINT lpPoint);
    static int WINAPI       Hooked_ShowCursor(BOOL bShow);
    static BOOL WINAPI      Hooked_ClipCursor(const RECT* lpRect);
    static BOOL WINAPI      Hooked_SetCursorPos(int x, int y);
    static SHORT WINAPI     Hooked_GetAsyncKeyState(int vKey);
    static SHORT WINAPI     Hooked_GetKeyState(int vKey);
    static BOOL WINAPI      Hooked_GetKeyboardState(PBYTE lpKeyState);
    static BOOL WINAPI      Hooked_PeekMessageA(LPMSG lpMsg, HWND  hWnd, UINT  wMsgFilterMin, UINT  wMsgFilterMax, UINT  wRemoveMsg);
    static BOOL WINAPI      Hooked_PeekMessageW(LPMSG lpMsg, HWND  hWnd, UINT  wMsgFilterMin, UINT  wMsgFilterMax, UINT  wRemoveMsg);
    static BOOL WINAPI      Hooked_GetMessageA(LPMSG lpMsg, HWND  hWnd, UINT  wMsgFilterMin, UINT  wMsgFilterMax);
    static BOOL WINAPI      Hooked_GetMessageW(LPMSG lpMsg, HWND  hWnd, UINT  wMsgFilterMin, UINT  wMsgFilterMax);
    static BOOL WINAPI      Hooked_TerminateProcess(HANDLE handle, UINT exitCode);
    static void WINAPI      Hooked_ExitProcess(UINT exitCode);

    static void             OpenMenu();
    static void             CloseMenu();

    static bool ShouldBlockGameInput()
    {
        return G->GameInputPrevented.load(std::memory_order_acquire) &&
               ::GetCurrentThreadId() != G->RenderThreadId.load(std::memory_order_acquire);
    }

    static void SaveAndCloseOnExit()
    {
        if (!G->ExitSaved.test_and_set(std::memory_order_acq_rel))
        {
            Hax::Log(G->Logger, L"Saving ini...");
            Hax::IniSave(G->Config);
            Hax::CloseLogFile(G->Logger);
        }
    }

    bool Hook(void* ptr, void* detour, SafetyHookInline& out, const char* name)
    {
        if (ptr == nullptr)
        {
            Hax::LogError(G->Logger, L"Failed to hook %hs: target is null", name);
            return false;
        }

        auto res = SafetyHookInline::create(ptr, detour);
        if (!res.has_value())
        {
            Hax::LogError(G->Logger, L"Failed to hook %hs. Error %d", name, (int)res.error().type);
            return false;
        }

        out = std::move(*res);
        G->ActiveHooks.PushBack(&out);
        return true;
    }

    bool HookModuleProc(HMODULE module, const char* procName, void* procHook, SafetyHookInline& out)
    {
        void* procPtr = module != nullptr ? ::GetProcAddress(module, procName) : nullptr;
        if (procPtr == nullptr)
        {
            Hax::LogError(G->Logger, L"Proc %hs not found", procName);
            return false;
        }

        return Hook(procPtr, procHook, out, procName);
    }

    bool HookWinProcs()
    {
        struct ProcHook
        {
            const char* Name;
            void* Detour;
            SafetyHookInline* Out;
        };

        G->ToggleMenuMsg.store(::RegisterWindowMessageW(L"Nagisa_ToggleMenu"), std::memory_order_release);

        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        const ProcHook user32Hooks[] =
        {
            { "SetCursor",        Hooked_SetCursor,        &G->SetCursorHook },
            { "ClipCursor",       Hooked_ClipCursor,       &G->ClipCursorHook },
            { "GetCursorPos",     Hooked_GetCursorPos,     &G->GetCursorPosHook },
            { "ShowCursor",       Hooked_ShowCursor,       &G->ShowCursorHook },
            { "SetCursorPos",     Hooked_SetCursorPos,     &G->SetCursorPosHook },
            { "GetAsyncKeyState", Hooked_GetAsyncKeyState, &G->GetAsyncKeyStateHook },
            { "GetKeyState",      Hooked_GetKeyState,      &G->GetKeyStateHook },
            { "GetKeyboardState", Hooked_GetKeyboardState, &G->GetKeyboardStateHook },
            { "PeekMessageA",     Hooked_PeekMessageA,     &G->PeekMessageAHook },
            { "PeekMessageW",     Hooked_PeekMessageW,     &G->PeekMessageWHook },
            { "GetMessageA",      Hooked_GetMessageA,      &G->GetMessageAHook },
            { "GetMessageW",      Hooked_GetMessageW,      &G->GetMessageWHook },
        };
        for (const ProcHook& entry : user32Hooks)
        {
            if (!HookModuleProc(user32, entry.Name, entry.Detour, *entry.Out))
                return false;
        }

        HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
        const ProcHook kernel32Hooks[] =
        {
            { "TerminateProcess", Hooked_TerminateProcess, &G->TerminateProcessHook },
            { "ExitProcess",      Hooked_ExitProcess,      &G->ExitProcessHook },
        };
        for (const ProcHook& entry : kernel32Hooks)
        {
            if (!HookModuleProc(kernel32, entry.Name, entry.Detour, *entry.Out))
                return false;
        }

        return true;
    }

    static HCURSOR WINAPI Hooked_SetCursor(HCURSOR icon)
    {
        if (G->ForceCustomCursorTex.load(std::memory_order_acquire))
        {
            icon = (HCURSOR)Hax::Gui::GetMouseTexture();
        }

        return G->SetCursorHook.unsafe_stdcall<HCURSOR, HCURSOR>(icon);
    }

    static BOOL WINAPI Hooked_GetCursorPos(LPPOINT lpPoint)
    {
        if (G->CursorPosLocked.load(std::memory_order_acquire) && lpPoint != nullptr)
        {
            *lpPoint = UnpackPoint(G->LockedCursorPosPacked.load(std::memory_order_acquire));
            return TRUE;
        }

        return G->GetCursorPosHook.unsafe_stdcall<BOOL, LPPOINT>(lpPoint);
    }

    static int WINAPI Hooked_ShowCursor(BOOL bShow)
    {
        if (G->ForceCursorVisible.load(std::memory_order_acquire))
        {
            G->OrigCursorVisible.store(bShow != FALSE, std::memory_order_relaxed);
            return bShow ? 1 : -1;
        }

        return G->ShowCursorHook.unsafe_stdcall<int, BOOL>(bShow);
    }

    static BOOL WINAPI Hooked_ClipCursor(const RECT* lpRect)
    {
        if (G->ForceCursorUnclip.load(std::memory_order_acquire))
        {
            ::AcquireSRWLockExclusive(&G->ClipAreaLock);
            if (lpRect != nullptr)
                G->OrigClipArea = *lpRect;
            else
                G->OrigClipArea.Reset();
            ::ReleaseSRWLockExclusive(&G->ClipAreaLock);
            lpRect = nullptr;
        }

        return G->ClipCursorHook.unsafe_stdcall<BOOL, const RECT*>(lpRect);
    }

    static BOOL WINAPI Hooked_SetCursorPos(int x, int y)
    {
        if (G->CursorPosLocked.load(std::memory_order_acquire))
            return TRUE;

        return G->SetCursorPosHook.unsafe_stdcall<BOOL, int, int>(x, y);
    }

    static SHORT WINAPI Hooked_GetAsyncKeyState(int vKey)
    {
        if (ShouldBlockGameInput())
            return 0;

        return G->GetAsyncKeyStateHook.unsafe_stdcall<SHORT, int>(vKey);
    }

    static SHORT WINAPI Hooked_GetKeyState(int vKey)
    {
        if (ShouldBlockGameInput())
            return 0;

        return G->GetKeyStateHook.unsafe_stdcall<SHORT, int>(vKey);
    }

    static BOOL WINAPI Hooked_GetKeyboardState(PBYTE lpKeyState)
    {
        BOOL result = G->GetKeyboardStateHook.unsafe_stdcall<BOOL, PBYTE>(lpKeyState);

        if (ShouldBlockGameInput() && lpKeyState != nullptr)
            memset(lpKeyState, 0, 256);

        return result;
    }

    static void HandleMessage(MSG* msg)
    {
        const UINT toggleMsg = G->ToggleMenuMsg.load(std::memory_order_acquire);
        if (toggleMsg != 0 && msg->message == toggleMsg)
        {
            G->MenuVisible.load(std::memory_order_acquire) ? CloseMenu() : OpenMenu();
            msg->message = WM_NULL;
            return;
        }

        if (Hax::Gui::HandleWndMsg(msg->hwnd, msg->message, msg->wParam, msg->lParam))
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

    static BOOL WINAPI Hooked_PeekMessageA(LPMSG lpMsg, HWND  hWnd, UINT  wMsgFilterMin, UINT  wMsgFilterMax, UINT  wRemoveMsg)
    {
        if (!G->PeekMessageAHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, wRemoveMsg))
            return FALSE;

        if (lpMsg != nullptr && (wRemoveMsg & PM_REMOVE) != 0)
            HandleMessage(lpMsg);

        return TRUE;
    }

    static BOOL WINAPI Hooked_PeekMessageW(LPMSG lpMsg, HWND  hWnd, UINT  wMsgFilterMin, UINT  wMsgFilterMax, UINT  wRemoveMsg)
    {
        BOOL ret = G->PeekMessageWHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, wRemoveMsg);

        if (!ret)
            return FALSE;

        if (lpMsg != nullptr && (wRemoveMsg & PM_REMOVE) != 0)
            HandleMessage(lpMsg);

        return ret;
    }

    static BOOL WINAPI Hooked_GetMessageW(LPMSG lpMsg, HWND  hWnd, UINT wMsgFilterMin, UINT  wMsgFilterMax)
    {
        BOOL ret = G->GetMessageWHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax);
        if (ret <= 0)
            return ret;

        if (lpMsg != nullptr)
            HandleMessage(lpMsg);

        return ret;
    }

    static BOOL WINAPI Hooked_GetMessageA(LPMSG lpMsg, HWND  hWnd, UINT wMsgFilterMin, UINT  wMsgFilterMax)
    {
        BOOL ret = G->GetMessageAHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax);
        if (ret <= 0)
            return ret;

        if (lpMsg != nullptr)
            HandleMessage(lpMsg);

        return ret;
    }

    static BOOL WINAPI Hooked_TerminateProcess(HANDLE handle, UINT exitCode)
    {
        const bool currentProcess = (handle == ::GetCurrentProcess()) ||
                                    (::GetProcessId(handle) == ::GetCurrentProcessId());
        if (currentProcess)
            SaveAndCloseOnExit();

        return G->TerminateProcessHook.unsafe_stdcall<BOOL, HANDLE, UINT>(handle, exitCode);
    }

    static void WINAPI Hooked_ExitProcess(UINT exitCode)
    {
        SaveAndCloseOnExit();
        G->ExitProcessHook.unsafe_stdcall<void, UINT>(exitCode);
    }

    static void OpenMenu()
    {
        POINT pos{};
        ::GetCursorPos(&pos);
        G->LockedCursorPosPacked.store(PackPoint(pos), std::memory_order_release);
        G->CursorPosLocked.store(true, std::memory_order_release);

        if (!G->ForceCursorVisible.load(std::memory_order_acquire))
        {
            int count = ::ShowCursor(TRUE);
            G->OrigCursorVisible.store(count > 0, std::memory_order_release);

            while (count != 0)
                count = ::ShowCursor(count > 0 ? FALSE : TRUE);

            G->ForceCursorVisible.store(true, std::memory_order_release);
        }

        if (!G->ForceCustomCursorTex.load(std::memory_order_acquire))
        {
            G->OrigMouseTexture = ::GetCursor();
            ::SetCursor((HCURSOR)Hax::Gui::GetMouseTexture());
            G->ForceCustomCursorTex.store(true, std::memory_order_release);
        }

        if (!G->ForceCursorUnclip.load(std::memory_order_acquire))
        {
            RECT clipArea{};
            const bool hasClip = ::GetClipCursor(&clipArea) != FALSE;

            ::AcquireSRWLockExclusive(&G->ClipAreaLock);
            G->OrigClipArea.Reset();
            if (hasClip)
                G->OrigClipArea = clipArea;
            ::ReleaseSRWLockExclusive(&G->ClipAreaLock);

            ::ClipCursor(nullptr);

            G->ForceCursorUnclip.store(true, std::memory_order_release);
        }

        G->GameInputPrevented.store(true, std::memory_order_release);
        G->MenuVisible.store(true, std::memory_order_release);
    }

    static void CloseMenu()
    {
        if (G->ForceCursorVisible.load(std::memory_order_acquire))
        {
            G->ForceCursorVisible.store(false, std::memory_order_release);

            int count = ::ShowCursor(TRUE);
            while (count != 0)
                count = ::ShowCursor(count > 0 ? FALSE : TRUE);

            if (!G->OrigCursorVisible.load(std::memory_order_acquire))
                ::ShowCursor(FALSE);
        }

        if (G->ForceCustomCursorTex.load(std::memory_order_acquire))
        {
            G->ForceCustomCursorTex.store(false, std::memory_order_release);
            ::SetCursor(G->OrigMouseTexture);
        }

        G->ForceCursorUnclip.store(false, std::memory_order_release);
        Hax::Optional<RECT> clipArea{};
        ::AcquireSRWLockShared(&G->ClipAreaLock);
        clipArea = G->OrigClipArea;
        ::ReleaseSRWLockShared(&G->ClipAreaLock);
        ::ClipCursor(clipArea.HasValue() ? &clipArea.Value() : nullptr);

        G->GameInputPrevented.store(false, std::memory_order_release);
        G->CursorPosLocked.store(false, std::memory_order_release);
        G->MenuVisible.store(false, std::memory_order_release);

        Hax::IniSave(G->Config);
    }
}