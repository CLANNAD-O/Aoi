#include <pch.h>

#include "menu.h"

#include <cheat.h>
#include <resource.h>

#include "localization.h"
#include "widgets.h"
#include "tabs/tabs.h"

namespace Cheat
{
    struct Tab
    {
        void(*DrawFunc)(void);
        LocKey Loc;
        Hax::char16 Icon;
    };

    static const Tab g_Tabs[] =
    {
        { DrawSettingsTab, LocKey_Settings, L'\uf013' }
    };
    static size_t g_ActiveTab = 0;

    void ToggleMenuVisibility()
    {
        const UINT msg = G->ToggleMenuMsg.load(std::memory_order_acquire);
        const HWND hwnd = G->GameWndHandle.load(std::memory_order_acquire);
        if (msg != 0 && hwnd != nullptr)
            ::PostMessageW(hwnd, msg, 0, 0);
    }

    void PrepareMenu()
    {
        Hax::Gui::CreateLayer(L"Background", -1);
        Hax::Gui::CreateLayer(L"Popups", 1);

        Hax::Handle hCheat = (Hax::Handle)G->Handle;

        // Fonts
        {
            G->NunitoSans_SemiBold  = Hax::Gui::LoadFont(Hax::Gui::GetResourceData(hCheat, IDR_WOFF21, L"WOFF2"));
            G->NunitoSans_Bold      = Hax::Gui::LoadFont(Hax::Gui::GetResourceData(hCheat, IDR_WOFF22, L"WOFF2"));
            G->NunitoSans_ExtraBold = Hax::Gui::LoadFont(Hax::Gui::GetResourceData(hCheat, IDR_WOFF23, L"WOFF2"));
            G->Icons_Solid          = Hax::Gui::LoadFont(Hax::Gui::GetResourceData(hCheat, IDR_WOFF24, L"WOFF2"));
        }

        // Mouse textures
        {
            Hax::Gui::SetMouseTextureFromRes(Hax::Gui::MouseIcon_Arrow, hCheat, IDC_CURSOR7);
            Hax::Gui::SetMouseTextureFromRes(Hax::Gui::MouseIcon_TextInput, hCheat, IDC_CURSOR1);
            Hax::Gui::SetMouseTextureFromRes(Hax::Gui::MouseIcon_ResizeAll, hCheat, IDC_CURSOR6);
            Hax::Gui::SetMouseTextureFromRes(Hax::Gui::MouseIcon_ResizeNS, hCheat, IDC_CURSOR9);
            Hax::Gui::SetMouseTextureFromRes(Hax::Gui::MouseIcon_ResizeEW, hCheat, IDC_CURSOR4);
            Hax::Gui::SetMouseTextureFromRes(Hax::Gui::MouseIcon_ResizeNESW, hCheat, IDC_CURSOR3);
            Hax::Gui::SetMouseTextureFromRes(Hax::Gui::MouseIcon_ResizeNWSE, hCheat, IDC_CURSOR2);
            Hax::Gui::SetMouseTextureFromRes(Hax::Gui::MouseIcon_Hand, hCheat, IDC_CURSOR5);
            Hax::Gui::SetMouseTextureFromRes(Hax::Gui::MouseIcon_NotAllowed, hCheat, IDC_CURSOR8);
        }
    }

    void RenderMenu()
    {
        BeginWindow();
        {
            if (BeginSidePanel())
            {
                const float sidePanelWidth = Hax::Gui::GetContentRegionAvail().X;

                Hax::Gui::Space(30_px);

                // Project title
                {
                    constexpr Hax::WStringView title = L"Nagisa";
                    const float titleH = Hax::Gui::Scale(30.f);
                    const Hax::Vector2 titleSize = Hax::Gui::CalcTextSize(G->NunitoSans_ExtraBold, title, titleH);

                    Hax::Gui::BeginHorizontal();
                    {
                        Hax::Gui::Space((sidePanelWidth - titleSize.X) / 2.f);
                        Label(G->NunitoSans_ExtraBold, title, titleH, Hax::Gui::Color::White);
                    }
                    Hax::Gui::EndHorizontal();
                }

                Hax::Gui::Space(30_px);

                const float padding = 12_px;
                Hax::Gui::BeginHorizontal();
                {
                    Hax::Gui::Space(padding);
                    Hax::Gui::BeginContainer(0, { .W = sidePanelWidth - padding * 2.f });
                    {
                        Hax::Gui::BeginVertical(5_px);
                        {
                            for (size_t i = 0; i < _countof(g_Tabs); ++i)
                            {
                                if (TabButton(HAX_LINE + i, G->Loc[g_Tabs[i].Loc], g_Tabs[i].Icon, g_ActiveTab == i))
                                    g_ActiveTab = i;
                            }
                        }
                        Hax::Gui::EndVertical();
                    }
                    Hax::Gui::EndContainer();
                }
                Hax::Gui::EndHorizontal();

                EndSidePanel();
            }

            // Main area
            Hax::Gui::BeginContainer(Hax::Hash("Main area"), { .Clip = true, .ScrollY = true });
            {
                Hax::Gui::BeginHorizontal();
                g_Tabs[g_ActiveTab].DrawFunc();
                Hax::Gui::EndHorizontal();
            }
            Hax::Gui::EndContainer();
        }
        EndWindow();
    }
}
