#include <pch.h>

#include <app.h>
#include <hooks/hook_manager.h>
#include <hooks/input_hooks.h>

#include <atomic>
#include <cstdint>
#include <Xinput.h>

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
        SafetyHookInline      g_GetRawInputDataHook;
        SafetyHookInline      g_GetRawInputBufferHook;
        SafetyHookInline      g_PeekMessageAHook;
        SafetyHookInline      g_PeekMessageWHook;
        SafetyHookInline      g_GetMessageAHook;
        SafetyHookInline      g_GetMessageWHook;
        SafetyHookInline      g_TerminateProcessHook;
        SafetyHookInline      g_ExitProcessHook;

        struct XInputHookSlot
        {
            const wchar_t*    DllName = nullptr;
            SafetyHookInline  StateHook;
            SafetyHookInline  StateExHook;
            std::atomic<bool> Hooked{ false };
        };

        SRWLOCK               g_XInputLock = SRWLOCK_INIT;
        XInputHookSlot        g_XInputSlots[3] =
        {
            { L"xinput1_4.dll" },
            { L"xinput1_3.dll" },
            { L"xinput9_1_0.dll" },
        };

        std::atomic<bool>     g_MenuVisible{ false };
        std::atomic<bool>     g_ForceCursorVisible{ false };
        std::atomic<int>      g_OrigCursorCount{ 0 };
        std::atomic<bool>     g_ForceCursorUnclip{ false };
        std::atomic<bool>     g_GameInputPrevented{ false };
        std::atomic<bool>     g_ForceCustomCursorTex{ false };
        std::atomic<bool>     g_CursorPosLocked{ false };
        std::atomic<uint64_t> g_LockedCursorPosPacked{ 0 };
        SRWLOCK               g_ClipAreaLock = SRWLOCK_INIT;
        Aoi::Optional<RECT>   g_OrigClipArea{};
        std::atomic<HCURSOR>  g_OrigMouseTexture{ nullptr };

        std::atomic<UINT>     g_ToggleMenuMsg{ 0 };
        std::atomic<HWND>     g_GameWndHandle{ nullptr };

        std::atomic<HWND>     g_SubclassedHwnd{ nullptr };
        std::atomic<WNDPROC>  g_OrigWndProc{ nullptr };

        bool                  g_BlockedKeyDown[256]{};
        bool                  g_BlockedMouseDown[5]{};

        void ClearBlockedInputState()
        {
            memset(g_BlockedKeyDown, 0, sizeof(g_BlockedKeyDown));
            memset(g_BlockedMouseDown, 0, sizeof(g_BlockedMouseDown));
        }

        void RestoreGameWndProc(HWND onlyIfHwnd = nullptr);

        bool IsRectRestrictedClip(const RECT& r)
        {
            const int vx = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
            const int vy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
            const int vw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
            const int vh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
            if (vw <= 0 || vh <= 0)
                return false;

            return r.left > vx || r.top > vy || r.right < vx + vw || r.bottom < vy + vh;
        }

        bool IsGameWindowMessage(HWND msgHwnd)
        {
            const HWND gameWnd = g_GameWndHandle.load(std::memory_order_acquire);
            if (gameWnd == nullptr || msgHwnd == nullptr)
                return false;
            if (msgHwnd == gameWnd)
                return true;

            const HWND gameRoot = ::GetAncestor(gameWnd, GA_ROOT);
            const HWND msgRoot = ::GetAncestor(msgHwnd, GA_ROOT);
            return gameRoot != nullptr && msgRoot == gameRoot;
        }

        LRESULT CALLBACK Hooked_GameWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
        {
            switch (msg)
            {
            case WM_KILLFOCUS:
            case WM_CAPTURECHANGED:
            case WM_ACTIVATEAPP:
                if (msg != WM_ACTIVATEAPP || wParam == FALSE)
                    ClearBlockedInputState();
                Aoi::Gui::HandleWndMsg(hwnd, msg, wParam, lParam);
                break;
            case WM_DISPLAYCHANGE:
#ifdef WM_DPICHANGED
            case WM_DPICHANGED:
#endif
                Aoi::Gui::HandleWndMsg(hwnd, msg, wParam, lParam);
                break;
            }

            WNDPROC origProc = g_OrigWndProc.load(std::memory_order_acquire);
            if (msg == WM_NCDESTROY)
                RestoreGameWndProc(hwnd);

            if (origProc != nullptr)
                return ::CallWindowProcW(origProc, hwnd, msg, wParam, lParam);
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        void RestoreGameWndProc(HWND onlyIfHwnd)
        {
            HWND hwnd = g_SubclassedHwnd.load(std::memory_order_acquire);
            if (hwnd == nullptr || (onlyIfHwnd != nullptr && hwnd != onlyIfHwnd))
                return;

            WNDPROC origProc = g_OrigWndProc.exchange(nullptr, std::memory_order_acq_rel);
            g_SubclassedHwnd.store(nullptr, std::memory_order_release);
            if (origProc != nullptr && ::IsWindow(hwnd))
            {
                if (::GetWindowLongPtrW(hwnd, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(Hooked_GameWndProc))
                    ::SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(origProc));
            }
        }

        int BlockedMouseButtonIndex(UINT msg, WPARAM wParam, bool& isDown)
        {
            switch (msg)
            {
            case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: isDown = true;  return 0;
            case WM_LBUTTONUP:                          isDown = false; return 0;
            case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: isDown = true;  return 1;
            case WM_RBUTTONUP:                          isDown = false; return 1;
            case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: isDown = true;  return 2;
            case WM_MBUTTONUP:                          isDown = false; return 2;
            case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK:
            case WM_XBUTTONUP:
                isDown = (msg != WM_XBUTTONUP);
                if (HIWORD(wParam) == XBUTTON1) return 3;
                if (HIWORD(wParam) == XBUTTON2) return 4;
                return -1;
            default:
                return -1;
            }
        }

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
            return g_GameInputPrevented.load(std::memory_order_acquire);
        }

        template <size_t Index, bool IsEx>
        DWORD WINAPI Hooked_XInputGetState(DWORD dwUserIndex, XINPUT_STATE* pState)
        {
            auto& hook = IsEx ? g_XInputSlots[Index].StateExHook : g_XInputSlots[Index].StateHook;
            DWORD ret = hook.unsafe_stdcall<DWORD, DWORD, XINPUT_STATE*>(dwUserIndex, pState);
            if (ret == ERROR_SUCCESS && ShouldBlockGameInput() && pState != nullptr)
                memset(&pState->Gamepad, 0, sizeof(pState->Gamepad));
            return ret;
        }

        template <size_t Index>
        void TryHookXInputSlot()
        {
            auto& slot = g_XInputSlots[Index];
            if (slot.Hooked.load(std::memory_order_acquire))
                return;

            HMODULE mod = nullptr;
            if (!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, slot.DllName, &mod) || mod == nullptr)
                return;

            ::AcquireSRWLockExclusive(&g_XInputLock);
            if (!slot.Hooked.load(std::memory_order_relaxed))
            {
                bool anyHooked = false;
                if (void* proc = ::GetProcAddress(mod, "XInputGetState"))
                    anyHooked |= Hooks::Install(proc, Hooked_XInputGetState<Index, false>, slot.StateHook, "XInputGetState");

                // Ordinal 100 is undocumented XInputGetStateEx (present in xinput1_4 / xinput1_3).
                if (void* procEx = ::GetProcAddress(mod, MAKEINTRESOURCEA(100)))
                    anyHooked |= Hooks::Install(procEx, Hooked_XInputGetState<Index, true>, slot.StateExHook, "XInputGetStateEx");

                if (anyHooked)
                {
                    slot.Hooked.store(true, std::memory_order_release);
                    Aoi::LogDebug(App::Logger(), L"Hooked XInput module: %ls", slot.DllName);
                }
            }
            ::ReleaseSRWLockExclusive(&g_XInputLock);
        }

        void TryHookLoadedXInput()
        {
            TryHookXInputSlot<0>();
            TryHookXInputSlot<1>();
            TryHookXInputSlot<2>();
        }

        void OpenMenu()
        {
            TryHookLoadedXInput();
            ClearBlockedInputState();

            POINT pos{};
            ::GetCursorPos(&pos);
            g_LockedCursorPosPacked.store(PackPoint(pos), std::memory_order_release);
            g_CursorPosLocked.store(true, std::memory_order_release);

            if (!g_ForceCursorVisible.load(std::memory_order_acquire))
            {
                int count = g_ShowCursorHook.unsafe_stdcall<int, BOOL>(TRUE);
                g_OrigCursorCount.store(count - 1, std::memory_order_release);

                for (int guard = 0; guard < 64 && count != 0; ++guard)
                    count = g_ShowCursorHook.unsafe_stdcall<int, BOOL>(count > 0 ? FALSE : TRUE);

                g_ForceCursorVisible.store(true, std::memory_order_release);
            }

            if (!g_ForceCustomCursorTex.load(std::memory_order_acquire))
            {
                g_OrigMouseTexture.store(::GetCursor(), std::memory_order_release);
                g_SetCursorHook.unsafe_stdcall<HCURSOR, HCURSOR>((HCURSOR)Aoi::Gui::GetMouseTexture());
                g_ForceCustomCursorTex.store(true, std::memory_order_release);
            }

            ::AcquireSRWLockExclusive(&g_ClipAreaLock);
            if (!g_ForceCursorUnclip.load(std::memory_order_relaxed))
            {
                RECT clipArea{};
                const bool hasClip = ::GetClipCursor(&clipArea) != FALSE && IsRectRestrictedClip(clipArea);

                g_OrigClipArea.Reset();
                if (hasClip)
                    g_OrigClipArea = clipArea;

                g_ForceCursorUnclip.store(true, std::memory_order_release);
                g_ClipCursorHook.unsafe_stdcall<BOOL, const RECT*>(nullptr);
            }
            ::ReleaseSRWLockExclusive(&g_ClipAreaLock);

            g_GameInputPrevented.store(true, std::memory_order_release);
            g_MenuVisible.store(true, std::memory_order_release);
        }

        void CloseMenu()
        {
            if (g_ForceCursorVisible.load(std::memory_order_acquire))
            {
                g_ForceCursorVisible.store(false, std::memory_order_release);

                const int target = g_OrigCursorCount.load(std::memory_order_acquire);
                int count = g_ShowCursorHook.unsafe_stdcall<int, BOOL>(TRUE);
                for (int guard = 0; guard < 64 && count != target; ++guard)
                    count = g_ShowCursorHook.unsafe_stdcall<int, BOOL>(count < target ? TRUE : FALSE);
            }

            if (g_ForceCustomCursorTex.load(std::memory_order_acquire))
            {
                g_ForceCustomCursorTex.store(false, std::memory_order_release);
                g_SetCursorHook.unsafe_stdcall<HCURSOR, HCURSOR>(g_OrigMouseTexture.load(std::memory_order_acquire));
            }

            ::AcquireSRWLockExclusive(&g_ClipAreaLock);
            g_ForceCursorUnclip.store(false, std::memory_order_release);
            const HWND gameWnd = g_GameWndHandle.load(std::memory_order_acquire);
            const HWND gameRoot = (gameWnd != nullptr) ? ::GetAncestor(gameWnd, GA_ROOT) : nullptr;
            const bool isForeground = (gameRoot != nullptr) && (::GetForegroundWindow() == gameRoot);
            g_ClipCursorHook.unsafe_stdcall<BOOL, const RECT*>(
                (g_OrigClipArea.HasValue() && isForeground) ? &g_OrigClipArea.Value() : nullptr);
            ::ReleaseSRWLockExclusive(&g_ClipAreaLock);

            g_GameInputPrevented.store(false, std::memory_order_release);
            g_CursorPosLocked.store(false, std::memory_order_release);
            g_MenuVisible.store(false, std::memory_order_release);
            ClearBlockedInputState();

            App::SaveConfig();
        }

        void HandleMessage(MSG* msg, bool isAnsi)
        {
            const UINT toggleMsg = g_ToggleMenuMsg.load(std::memory_order_acquire);
            if (toggleMsg != 0 && msg->message == toggleMsg)
            {
                g_MenuVisible.load(std::memory_order_acquire) ? CloseMenu() : OpenMenu();
                msg->message = WM_NULL;
                return;
            }

            WPARAM guiWParam = msg->wParam;
            if (isAnsi && msg->message == WM_CHAR && msg->wParam <= 0xFF)
            {
                const char ansiByte = static_cast<char>(msg->wParam);
                wchar_t wideChar = 0;
                if (::MultiByteToWideChar(CP_ACP, 0, &ansiByte, 1, &wideChar, 1) == 1)
                    guiWParam = static_cast<WPARAM>(wideChar);
            }

            if (Aoi::Gui::HandleWndMsg(msg->hwnd, msg->message, guiWParam, msg->lParam))
                msg->message = WM_NULL;

            if (ShouldBlockGameInput() && IsGameWindowMessage(msg->hwnd))
            {
                bool isMouseDown = false;
                const int mouseBtn = BlockedMouseButtonIndex(msg->message, msg->wParam, isMouseDown);
                if (mouseBtn >= 0)
                {
                    if (isMouseDown)
                    {
                        g_BlockedMouseDown[mouseBtn] = true;
                        msg->message = WM_NULL;
                    }
                    else if (g_BlockedMouseDown[mouseBtn])
                    {
                        g_BlockedMouseDown[mouseBtn] = false;
                        msg->message = WM_NULL;
                    }
                    return;
                }

                switch (msg->message)
                {
                case WM_KEYDOWN:
                case WM_SYSKEYDOWN:
                    if (msg->wParam < 256)
                        g_BlockedKeyDown[msg->wParam] = true;
                    ::TranslateMessage(msg);
                    msg->message = WM_NULL;
                    break;
                case WM_KEYUP:
                case WM_SYSKEYUP:
                    if (msg->wParam < 256 && g_BlockedKeyDown[msg->wParam])
                    {
                        g_BlockedKeyDown[msg->wParam] = false;
                        msg->message = WM_NULL;
                    }
                    break;
                case WM_CHAR:
                case WM_MOUSEMOVE:
                case WM_MOUSEWHEEL:
                case WM_MOUSEHWHEEL:
                    msg->message = WM_NULL;
                    break;
                case WM_INPUT:
                    ::DefWindowProcW(msg->hwnd, msg->message, msg->wParam, msg->lParam);
                    msg->message = WM_NULL;
                    break;
                }
            }
        }

        HCURSOR WINAPI Hooked_SetCursor(HCURSOR icon)
        {
            if (g_ForceCustomCursorTex.load(std::memory_order_acquire))
            {
                const HCURSOR prev = g_OrigMouseTexture.exchange(icon, std::memory_order_acq_rel);
                g_SetCursorHook.unsafe_stdcall<HCURSOR, HCURSOR>((HCURSOR)Aoi::Gui::GetMouseTexture());
                return prev;
            }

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
                const int delta = bShow ? 1 : -1;
                return g_OrigCursorCount.fetch_add(delta, std::memory_order_acq_rel) + delta;
            }

            return g_ShowCursorHook.unsafe_stdcall<int, BOOL>(bShow);
        }

        BOOL WINAPI Hooked_ClipCursor(const RECT* lpRect)
        {
            ::AcquireSRWLockExclusive(&g_ClipAreaLock);
            if (g_ForceCursorUnclip.load(std::memory_order_acquire))
            {
                if (lpRect != nullptr && IsRectRestrictedClip(*lpRect))
                    g_OrigClipArea = *lpRect;
                else
                    g_OrigClipArea.Reset();
                ::ReleaseSRWLockExclusive(&g_ClipAreaLock);
                return TRUE;
            }
            ::ReleaseSRWLockExclusive(&g_ClipAreaLock);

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

            if (result != FALSE && ShouldBlockGameInput() && lpKeyState != nullptr)
                memset(lpKeyState, 0, 256);

            return result;
        }

        UINT WINAPI Hooked_GetRawInputData(HRAWINPUT hRawInput, UINT uiCommand, LPVOID pData, PUINT pcbSize, UINT cbSizeHeader)
        {
            UINT ret = g_GetRawInputDataHook.unsafe_stdcall<UINT, HRAWINPUT, UINT, LPVOID, PUINT, UINT>(
                hRawInput, uiCommand, pData, pcbSize, cbSizeHeader);

            if (ShouldBlockGameInput() && uiCommand == RID_INPUT && pData != nullptr && ret != static_cast<UINT>(-1))
            {
                if (ret > 0)
                    memset(pData, 0, ret);
                if (pcbSize != nullptr)
                    *pcbSize = 0;
                ::SetLastError(ERROR_INVALID_HANDLE);
                return static_cast<UINT>(-1);
            }

            return ret;
        }

        UINT WINAPI Hooked_GetRawInputBuffer(PRAWINPUT pData, PUINT pcbSize, UINT cbSizeHeader)
        {
            UINT ret = g_GetRawInputBufferHook.unsafe_stdcall<UINT, PRAWINPUT, PUINT, UINT>(
                pData, pcbSize, cbSizeHeader);

            if (ShouldBlockGameInput() && pData != nullptr && ret != static_cast<UINT>(-1))
                return 0;

            return ret;
        }

        BOOL WINAPI Hooked_PeekMessageA(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg)
        {
            if (!g_PeekMessageAHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, wRemoveMsg))
                return FALSE;

            if (lpMsg != nullptr && (wRemoveMsg & PM_REMOVE) != 0)
                HandleMessage(lpMsg, true);

            return TRUE;
        }

        BOOL WINAPI Hooked_PeekMessageW(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg)
        {
            BOOL ret = g_PeekMessageWHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, wRemoveMsg);
            if (!ret)
                return FALSE;

            if (lpMsg != nullptr && (wRemoveMsg & PM_REMOVE) != 0)
                HandleMessage(lpMsg, false);

            return ret;
        }

        BOOL WINAPI Hooked_GetMessageW(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax)
        {
            BOOL ret = g_GetMessageWHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax);
            if (ret <= 0)
                return ret;

            if (lpMsg != nullptr)
                HandleMessage(lpMsg, false);

            return ret;
        }

        BOOL WINAPI Hooked_GetMessageA(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax)
        {
            BOOL ret = g_GetMessageAHook.unsafe_stdcall<BOOL, LPMSG, HWND, UINT, UINT>(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax);
            if (ret <= 0)
                return ret;

            if (lpMsg != nullptr)
                HandleMessage(lpMsg, true);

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
            { "GetAsyncKeyState",  Hooked_GetAsyncKeyState,  &g_GetAsyncKeyStateHook },
            { "GetKeyState",       Hooked_GetKeyState,       &g_GetKeyStateHook },
            { "GetKeyboardState",  Hooked_GetKeyboardState,  &g_GetKeyboardStateHook },
            { "GetRawInputData",   Hooked_GetRawInputData,   &g_GetRawInputDataHook },
            { "GetRawInputBuffer", Hooked_GetRawInputBuffer, &g_GetRawInputBufferHook },
            { "PeekMessageA",      Hooked_PeekMessageA,      &g_PeekMessageAHook },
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

        TryHookLoadedXInput();

        return true;
    }

    void Shutdown()
    {
        g_MenuVisible.store(false, std::memory_order_release);
        g_GameInputPrevented.store(false, std::memory_order_release);
        g_CursorPosLocked.store(false, std::memory_order_release);
        g_ForceCustomCursorTex.store(false, std::memory_order_release);
        g_ForceCursorVisible.store(false, std::memory_order_release);
        g_ForceCursorUnclip.store(false, std::memory_order_release);
        g_GameWndHandle.store(nullptr, std::memory_order_release);

        RestoreGameWndProc();
    }

    bool IsMenuVisible()
    {
        return g_MenuVisible.load(std::memory_order_acquire);
    }

    void SetGameWindow(HWND hwnd)
    {
        g_GameWndHandle.store(hwnd, std::memory_order_release);

        if (g_SubclassedHwnd.load(std::memory_order_acquire) == hwnd)
            return;

        RestoreGameWndProc();
        if (hwnd != nullptr && ::IsWindow(hwnd))
        {
            const LONG_PTR current = ::GetWindowLongPtrW(hwnd, GWLP_WNDPROC);
            if (current != 0 && current != reinterpret_cast<LONG_PTR>(Hooked_GameWndProc))
            {
                g_OrigWndProc.store(reinterpret_cast<WNDPROC>(current), std::memory_order_release);
                const LONG_PTR prev = ::SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(Hooked_GameWndProc));
                if (prev != 0 && prev != reinterpret_cast<LONG_PTR>(Hooked_GameWndProc))
                {
                    g_OrigWndProc.store(reinterpret_cast<WNDPROC>(prev), std::memory_order_release);
                    g_SubclassedHwnd.store(hwnd, std::memory_order_release);
                }
                else
                {
                    g_OrigWndProc.store(nullptr, std::memory_order_release);
                }
            }
        }
    }

    void RequestToggleMenu()
    {
        const UINT msg = g_ToggleMenuMsg.load(std::memory_order_acquire);
        const HWND hwnd = g_GameWndHandle.load(std::memory_order_acquire);
        if (msg != 0 && hwnd != nullptr)
            ::PostMessageW(hwnd, msg, 0, 0);
    }
}
