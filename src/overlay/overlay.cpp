#include <pch.h>

#include <cheat.h>

#include "menu/menu.h"

namespace Cheat
{
    static bool IsKeyJustDown(size_t id, Hax::uint8 vk)
    {
        return (G->KeyListenerId == 0 || G->KeyListenerId == id) && Hax::Gui::IsKeyJustDown(vk);
    }

    void RenderOverlay()
    {
        if (G->VkOpenClose != 0 && IsKeyJustDown(HAX_LINE, static_cast<Hax::uint8>(G->VkOpenClose)))
            ToggleMenuVisibility();

        const bool menuVisible = G->MenuVisible.load(std::memory_order_acquire);

        if (menuVisible && G->DarkenBackground)
        {
            Hax::Gui::SwitchLayer(L"Background");
            Hax::Gui::DrawRect(Hax::Vector2(), Hax::Gui::GetViewportSize(), { .FillColor = 0x000000E6 });
            Hax::Gui::RestoreLayer();
        }

        if (menuVisible)
        {
            Hax::Gui::SetMouseIcon(Hax::Gui::MouseIcon_Arrow);
            RenderMenu();
        }
    }
}
