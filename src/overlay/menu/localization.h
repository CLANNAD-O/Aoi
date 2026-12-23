#pragma once

#include <sdk/core.h>

#define AOI_LOC_LIST(X) \
X(LocKey_Settings,         L"Settings",                          L"设置",                   L"Настройки") \
X(LocKey_SETTINGS,         L"SETTINGS",                          L"设置",                   L"НАСТРОЙКИ") \
X(LocKey_Language,         L"Language",                          L"语言",                   L"Язык") \
X(LocKey_Hotkey,           L"Hotkey",                            L"快捷键",                 L"Горячая клавиша") \
X(LocKey_OpenCloseMenu,    L"Open / close menu",                 L"打开 / 关闭菜单",        L"Открыть / закрыть меню") \
X(LocKey_DarkenBackground, L"Darken the screen behind the menu", L"打开菜单时压暗背景屏幕",  L"Затемнять экран позади меню") \
X(LocKey_DEBUG,            L"DEBUG",                             L"调试",                   L"ОТЛАДКА") \
X(LocKey_DebugConsole,     L"Show debug console window",         L"显示调试控制台窗口",      L"Показывать окно консоли отладки") \
X(LocKey_ReloadConfig,     L"Reload config",                     L"重载配置",               L"Перезагрузить") \
X(LocKey_SaveConfig,       L"Save config",                       L"保存配置",               L"Сохранить")

namespace Aoi
{
    enum LocKey
    {
        #define X(key, en, zh, ru) key,
        AOI_LOC_LIST(X)
        #undef X
        LocKey_Count
    };

    enum Lang
    {
        Lang_Eng,
        Lang_Zh,
        Lang_Ru,
        Lang_Count
    };

    inline constexpr Aoi::WStringView g_LocDict[Lang_Count][LocKey_Count] =
    {
        {
            #define X(key, en, zh, ru) en,
            AOI_LOC_LIST(X)
            #undef X
        },
        {
            #define X(key, en, zh, ru) zh,
            AOI_LOC_LIST(X)
            #undef X
        },
        {
            #define X(key, en, zh, ru) ru,
            AOI_LOC_LIST(X)
            #undef X
        }
    };
}
