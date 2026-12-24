#pragma once

#include <cwchar>

#include "core.h"
#include "unity/unity.h"

namespace Aoi
{
    // Single managed-exception boundary used by project code instead of ad-hoc try/catch blocks.
    template <typename Fn>
    bool Guarded(LogFile& logFile, int line, Fn&& fn)
    {
        try
        {
            fn();
            return true;
        }
        catch (System::Exception& ex)
        {
            wchar_t msgBuf[512];
            wcscpy_s(msgBuf, L"Exception without message");
            try
            {
                if (ex != null)
                {
                    System::String message = ex.Message();
                    if (message != null)
                    {
                        const wchar_t* raw = message.GetRawStringData();
                        const int len = message.GetLength();
                        if (raw != nullptr && len > 0)
                        {
                            const size_t copyLen = Aoi::Min(static_cast<size_t>(len), _countof(msgBuf) - 1);
                            wmemcpy(msgBuf, raw, copyLen);
                            msgBuf[copyLen] = L'\0';
                        }
                    }
                }
            }
            catch (...)
            {
                wcscpy_s(msgBuf, L"Exception while formatting managed exception message");
            }
            LogError(logFile, L"%d: %ls", line, msgBuf);
            return false;
        }
    }
}
