#include <pch.h>

#include <app.h>
#include <overlay/menu/localization.h>
#include <overlay/menu/menu.h>
#include <overlay/menu/tabs/tabs.h>
#include <overlay/menu/widgets.h>
#include <overlay/overlay.h>
#include <resource.h>

namespace Aoi::Menu
{
    struct Tab
    {
        void(*DrawFunc)(void);
        LocKey      Loc;
        Aoi::char16 Icon;
    };

    static const Tab g_Tabs[] =
    {
        { DrawSettingsTab, LocKey_Settings, L'\uf013' }
    };
    static size_t g_ActiveTab = 0;

    void Prepare()
    {
        Aoi::Gui::CreateLayer(L"Background", -1);
        Aoi::Gui::CreateLayer(L"Popups", 1);

        const Aoi::Handle hMod = (Aoi::Handle)App::Module();

        // Fonts
        {
            auto& fonts = Overlay::GetFonts();
            fonts.SemiBold  = Aoi::Gui::LoadFont(Aoi::Gui::GetResourceData(hMod, IDR_WOFF21, L"WOFF2"), Aoi::Gui::FontWeight::SemiBold);
            fonts.Bold      = Aoi::Gui::LoadFont(Aoi::Gui::GetResourceData(hMod, IDR_WOFF22, L"WOFF2"), Aoi::Gui::FontWeight::Bold);
            fonts.ExtraBold = Aoi::Gui::LoadFont(Aoi::Gui::GetResourceData(hMod, IDR_WOFF23, L"WOFF2"), Aoi::Gui::FontWeight::ExtraBold);
            fonts.Icons     = Aoi::Gui::LoadFont(Aoi::Gui::GetResourceData(hMod, IDR_WOFF24, L"WOFF2"), Aoi::Gui::FontWeight::Regular);
        }

        // Mouse textures
        {
            Aoi::Gui::SetMouseTextureFromRes(Aoi::Gui::MouseIcon_Arrow,      hMod, IDC_CURSOR7);
            Aoi::Gui::SetMouseTextureFromRes(Aoi::Gui::MouseIcon_TextInput,  hMod, IDC_CURSOR1);
            Aoi::Gui::SetMouseTextureFromRes(Aoi::Gui::MouseIcon_ResizeAll,  hMod, IDC_CURSOR6);
            Aoi::Gui::SetMouseTextureFromRes(Aoi::Gui::MouseIcon_ResizeNS,   hMod, IDC_CURSOR9);
            Aoi::Gui::SetMouseTextureFromRes(Aoi::Gui::MouseIcon_ResizeEW,   hMod, IDC_CURSOR4);
            Aoi::Gui::SetMouseTextureFromRes(Aoi::Gui::MouseIcon_ResizeNESW, hMod, IDC_CURSOR3);
            Aoi::Gui::SetMouseTextureFromRes(Aoi::Gui::MouseIcon_ResizeNWSE, hMod, IDC_CURSOR2);
            Aoi::Gui::SetMouseTextureFromRes(Aoi::Gui::MouseIcon_Hand,       hMod, IDC_CURSOR5);
            Aoi::Gui::SetMouseTextureFromRes(Aoi::Gui::MouseIcon_NotAllowed, hMod, IDC_CURSOR8);
        }
    }

    void Render()
    {
        ResetWidgetFrameState();
        BeginWindow();
        {
            if (BeginSidePanel())
            {
                const float sidePanelWidth = Aoi::Gui::GetContentRegionAvail().X;

                Aoi::Gui::Space(30_px);

                // Project title
                {
                    constexpr Aoi::WStringView title = L"Aoi";
                    const float titleH = Aoi::Gui::Scale(30.f);
                    const auto titleFont = Overlay::GetFonts().ExtraBold;
                    const Aoi::Vector2 titleSize = Aoi::Gui::CalcTextSize(titleFont, title, titleH);

                    Aoi::Gui::BeginHorizontal();
                    {
                        Aoi::Gui::Space((sidePanelWidth - titleSize.X) / 2.f);
                        Label(titleFont, title, titleH, Aoi::Gui::Color::White);
                    }
                    Aoi::Gui::EndHorizontal();
                }

                Aoi::Gui::Space(30_px);

                const float padding = 12_px;
                Aoi::Gui::BeginHorizontal();
                {
                    Aoi::Gui::Space(padding);
                    Aoi::Gui::BeginContainer(0, { .W = sidePanelWidth - padding * 2.f });
                    {
                        Aoi::Gui::BeginVertical(5_px);
                        {
                            for (size_t i = 0; i < _countof(g_Tabs); ++i)
                            {
                                if (TabButton(AOI_LINE + i, App::Loc()[g_Tabs[i].Loc], g_Tabs[i].Icon, g_ActiveTab == i))
                                {
                                    g_ActiveTab = i;
                                    Overlay::KeyListenerId() = 0;
                                }
                            }
                        }
                        Aoi::Gui::EndVertical();
                    }
                    Aoi::Gui::EndContainer();
                }
                Aoi::Gui::EndHorizontal();

                EndSidePanel();
            }

            // Main area
            Aoi::Gui::BeginContainer(Aoi::Hash("Main area"), { .Clip = true, .ScrollY = true });
            {
                Aoi::Gui::BeginHorizontal();
                g_Tabs[g_ActiveTab].DrawFunc();
                Aoi::Gui::EndHorizontal();
            }
            Aoi::Gui::EndContainer();
        }
        EndWindow();
    }
}
