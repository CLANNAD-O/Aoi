#pragma once

#include <Windows.h>

#include <overlay/menu/localization.h>
#include <sdk/core.h>

namespace Aoi::App
{
    struct Settings
    {
        bool UseConsole = false;
        bool DarkenBackground = false;
        int  VkOpenClose = VK_OEM_3;
        Lang Language = Lang_Eng;
    };

    void                 Initialize(HMODULE module);
    HMODULE              Module();
    Aoi::LogFile&        Logger();
    Aoi::IniFile&        Config();
    Settings&            GetSettings();
    const WStringView*   Loc();
    void                 SetLanguage(Lang lang);
    void                 SetUseConsole(bool enabled);
    void                 ReloadConfig();
    void                 SaveConfig();
    void                 SaveAndCloseOnExit();
}
