#pragma once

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
            const wchar_t* msg = L"Exception without message";
            try
            {
                if (ex != null)
                {
                    System::String message = ex.Message();
                    if (message != null)
                    {
                        const wchar_t* raw = message.GetRawStringData();
                        if (raw != nullptr)
                            msg = raw;
                    }
                }
            }
            catch (...)
            {
                msg = L"Exception while formatting managed exception message";
            }
            LogError(logFile, L"%d: %ls", line, msg);
            return false;
        }
    }
}
