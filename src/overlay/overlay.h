#pragma once

#include <overlay/menu/menu.h>
#include <sdk/gui/gui.h>

namespace Aoi::Overlay
{
    struct Fonts
    {
        Aoi::Gui::FontHandle SemiBold{};
        Aoi::Gui::FontHandle Bold{};
        Aoi::Gui::FontHandle ExtraBold{};
        Aoi::Gui::FontHandle Icons{};
    };

    Fonts&  GetFonts();
    size_t& KeyListenerId();
    void    Render();
}
