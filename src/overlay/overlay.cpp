#include <pch.h>

#include <app.h>
#include <hooks/input_hooks.h>
#include <overlay/overlay.h>

namespace Aoi::Overlay
{
    namespace
    {
        Fonts  g_Fonts{};
        size_t g_KeyListenerId = 0;

        bool IsKeyJustDown(size_t id, Aoi::uint8 vk)
        {
            return (g_KeyListenerId == 0 || g_KeyListenerId == id) && Aoi::Gui::IsKeyJustDown(vk);
        }
    }

    Fonts& GetFonts()
    {
        return g_Fonts;
    }

    size_t& KeyListenerId()
    {
        return g_KeyListenerId;
    }

    void Render()
    {
        const auto& settings = App::GetSettings();
        if (settings.VkOpenClose != 0 && IsKeyJustDown(AOI_LINE, static_cast<Aoi::uint8>(settings.VkOpenClose)))
            InputHooks::RequestToggleMenu();

        const bool menuVisible = InputHooks::IsMenuVisible();
        if (!menuVisible && g_KeyListenerId != 0)
            g_KeyListenerId = 0;

        if (menuVisible && settings.DarkenBackground)
        {
            Aoi::Gui::SwitchLayer(L"Background");
            Aoi::Gui::DrawRect(Aoi::Vector2(), Aoi::Gui::GetViewportSize(), { .FillColor = 0x000000E6 });
            Aoi::Gui::RestoreLayer();
        }

        if (menuVisible)
        {
            Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Arrow);
            Menu::Render();
        }
    }
}
