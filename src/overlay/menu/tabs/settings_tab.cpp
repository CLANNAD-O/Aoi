#include <pch.h>

#include <app.h>
#include <overlay/menu/localization.h>
#include <overlay/menu/tabs/tabs.h>
#include <overlay/menu/widgets.h>

namespace Aoi::Menu
{
    void DrawSettingsTab()
    {
        auto& settings = App::GetSettings();
        const auto* loc = App::Loc();

        const Aoi::Vector2 mainAreaSize = Aoi::Gui::GetContentRegionAvail();
        const float spacing = 20_px;
        const Aoi::Vector2 columnSize = { (mainAreaSize.X - 3 * spacing) / 2, mainAreaSize.Y };

        // Column 1
        Aoi::Gui::Space(spacing);
        Aoi::Gui::BeginContainer(AOI_LINE, { .W = columnSize.X, .FitY = true });
        Aoi::Gui::BeginVertical(spacing);
        Aoi::Gui::Dummy({ 0.f, 0.f });
        {
            BeginPanel(AOI_LINE);
            PanelHeader(loc[LocKey_SETTINGS]);
            {
                {
                    MainLabel(loc[LocKey_Language]);

                    constexpr size_t dropListId = Aoi::Hash(L"LanguageSelect");
                    static constexpr Aoi::WStringView s_Languages[Lang_Count] = { L"English", L"简体中文", L"Русский" };
                    const float w = Aoi::Gui::GetContentRegionAvail().X;
                    Aoi::Gui::BeginVertical(3_px);
                    if (DropdownBtn(AOI_LINE, s_Languages[settings.Language], w))
                        OpenPopup(dropListId, Aoi::Gui::GetCursorPos());
                    Aoi::Gui::EndVertical();

                    const float selectableH = CalcButtonHeight();
                    const float dropListH = selectableH * Aoi::Max(1ULL, Aoi::Min(_countof(s_Languages), 5ULL)) + 5_px * 2.f + 1.f;
                    if (BeginDropList(dropListId, { w, dropListH }))
                    {
                        for (int i = 0; i < Lang_Count; ++i)
                        {
                            const Lang lang = static_cast<Lang>(i);
                            if (Selectable(AOI_LINE + i, s_Languages[i], settings.Language == lang, { .MinW = w }))
                            {
                                App::SetLanguage(lang);
                                App::SaveConfig();
                                ClosePopup(dropListId);
                            }
                        }
                        EndDropList();
                    }
                }

                HorizontalLine(1_px);

                {
                    HotkeyEx(AOI_LINE, settings.VkOpenClose, loc[LocKey_Hotkey], loc[LocKey_OpenCloseMenu], false);
                }

                HorizontalLine(1_px);

                {
                    ToggleEx(AOI_LINE, settings.DarkenBackground, loc[LocKey_DarkenBackground]);
                }
            }
            EndPanel();
        }
        Aoi::Gui::Dummy({ 0.f, 0.f });
        Aoi::Gui::EndVertical();
        Aoi::Gui::EndContainer();

        // Column 2
        Aoi::Gui::Space(spacing);
        Aoi::Gui::BeginContainer(AOI_LINE, { .W = columnSize.X, .FitY = true });
        Aoi::Gui::BeginVertical(spacing);
        Aoi::Gui::Dummy({ 0.f, 0.f });
        {
            BeginPanel(AOI_LINE);
            PanelHeader(loc[LocKey_DEBUG]);
            {
                {
                    if (ToggleEx(AOI_LINE, settings.UseConsole, loc[LocKey_DebugConsole]))
                        App::SetUseConsole(settings.UseConsole);
                }

                HorizontalLine(1_px);

                {
                    const float btnSpacing = 10_px;
                    const float btnW = (Aoi::Gui::GetContentRegionAvail().X - btnSpacing) / 2.f;
                    Aoi::Gui::BeginHorizontal(btnSpacing);
                    {
                        if (Button(AOI_LINE, loc[LocKey_ReloadConfig], {}, { .MinW = btnW }))
                            App::ReloadConfig();

                        if (Button(AOI_LINE, loc[LocKey_SaveConfig], {}, { .MinW = btnW }))
                            App::SaveConfig();
                    }
                    Aoi::Gui::EndHorizontal();
                }
            }
            EndPanel();
        }
        Aoi::Gui::Dummy({ 0.f, 0.f });
        Aoi::Gui::EndVertical();
        Aoi::Gui::EndContainer();
    }
}
