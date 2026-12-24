#include <pch.h>

#include <app.h>
#include <proxy_exports.h>

static DWORD WINAPI Start(LPVOID param)
{
    HMODULE hDll = static_cast<HMODULE>(param);
    if (!Aoi::App::Initialize(hDll))
        ::FreeLibraryAndExitThread(hDll, 0);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE handle, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        ::DisableThreadLibraryCalls(handle);

        // Hold an extra module reference while Start() runs so early FreeLibrary cannot unmap running code.
        HMODULE selfRef = nullptr;
        if (!::GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                reinterpret_cast<LPCWSTR>(&DllMain),
                &selfRef) || selfRef == nullptr)
            return FALSE;

        HANDLE hThread = ::CreateThread(nullptr, 0, Start, selfRef, 0, nullptr);
        if (hThread == nullptr)
        {
            ::FreeLibrary(selfRef);
            return FALSE;
        }

        ::CloseHandle(hThread);
    }

    return TRUE;
}
