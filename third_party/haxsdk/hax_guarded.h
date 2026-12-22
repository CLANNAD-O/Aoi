#pragma once

#include "hax.h"
#include "unity/hax_unity.h"

namespace Hax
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
            System::String message = ex.Message();
            LogError(logFile, L"%d: %ls", line, message != null ? message.ToString().GetRawStringData() : L"Exception without message");
            return false;
        }
    }
}
