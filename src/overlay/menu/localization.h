#pragma once

#include <third_party/haxsdk/hax.h>

#define LOC_LIST(X) \
X(LocKey_Settings, L"Settings", L"Настройки") \
X(LocKey_SETTINGS, L"SETTINGS", L"НАСТРОЙКИ") \
X(LocKey_Language, L"Language", L"Язык") \
X(LocKey_Hotkey, L"Hotkey", L"Горячая клавиша") \
X(LocKey_OpenCloseMenu, L"Open / close menu", L"Открыть / закрыть меню") \
X(LocKey_DarkenBackground, L"Darken the screen behind the menu", L"Затемнять экран позади меню")

namespace Cheat
{
    enum LocKey
    {
        #define X(key, en, ru) key,
        LOC_LIST(X)
        #undef X
        LocKey_Count
    };

    enum Lang
    {
        Lang_Eng,
        Lang_Ru,
        Lang_Count
    };

    inline constexpr Hax::WStringView g_LocDict[Lang_Count][LocKey_Count] =
    {
        {
            #define X(key, en, ru) en,
            LOC_LIST(X)
            #undef X
        },
        {
            #define X(key, en, ru) ru,
            LOC_LIST(X)
            #undef X
        }
    };
}
