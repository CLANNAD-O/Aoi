#pragma once

#include <sdk/gui/gui.h>

namespace Aoi::Menu
{
    struct ButtonParams 
    {
        bool Enabled = true;
        float MinW = 0.f;
    };

    struct ToggleExParams
    {
        bool Disabled = false;
        size_t SettingsId = 0;
    };

    struct SelectableParams 
    { 
        bool AutoLayout = false;
        bool Disabled = false;
        float MinW = 0.f;
        float R = 0.f;
    };

    struct AutoLayoutButtonParams
    {
        bool Disabled = false;
        Aoi::Gui::TextureHandle Icon = Aoi::kSizeMax;
    };

    void ResetWidgetFrameState();
    void Label(Aoi::Gui::FontHandle hFont, Aoi::WStringView text, float fontH, Aoi::Gui::Color col);
    void MainLabel(Aoi::WStringView text);
    void MainLabel(Aoi::WStringView text, const Aoi::Gui::Color& col);
    Aoi::Vector2 CalcMainLabelSize(Aoi::WStringView text);
    void DescLabel(Aoi::WStringView text);
    void LabelAlignedByH(Aoi::Gui::FontHandle hFont, Aoi::WStringView label, float fontH, const Aoi::Gui::Color& col, float h);
    void MainLabelAlignedByH(Aoi::WStringView label, float h);
    void BeginWindow();
    void EndWindow();
    bool BeginSidePanel();
    void EndSidePanel();
    void PanelHeader(Aoi::WStringView text, Aoi::WStringView desc = {});
    bool SettingsBtn(size_t id, bool disabled = false);
    bool Toggle(size_t id, bool& value, bool enabled = true);
    void OpenPopup(size_t id, const Aoi::Vector2& pos);
    bool ToggleEx(size_t id, bool& value, Aoi::WStringView text, Aoi::WStringView desc = {}, ToggleExParams params = {});
    Aoi::Vector2 CalcButtonSize(Aoi::WStringView label);
    float CalcButtonHeight();
    bool Button(size_t id, Aoi::WStringView label, Aoi::WStringView desc = {}, const ButtonParams& params = {});
    void Image(Aoi::Gui::TextureHandle tex, Aoi::Vector2 customSize = {});
    bool TabButton(size_t id, Aoi::WStringView text, Aoi::char16 icon16, bool active);
    void BeginPanel(size_t id);
    void EndPanel();
    int SliderConvertInt(int min, int max, float m);
    float SliderConvertFloat(float min, float max, float m);
    bool AutoLayoutButton(size_t id, Aoi::WStringView text, const AutoLayoutButtonParams & = {});
    bool DropdownBtn(size_t id, Aoi::WStringView preview, float w);
    void ClosePopup(size_t id);
    bool BeginDropList(size_t id, const Aoi::Vector2& size);
    void EndDropList();
    bool BeginModal(size_t id);
    void EndModal();
    bool Selectable(size_t id, Aoi::WStringView label, bool selected, SelectableParams params = {});
    float CalcWidgetEqWidth(size_t nWidgets);
    Aoi::Vector2 CalcRepeatBtnSize(Aoi::WStringView label);
    bool RepeatBtn(size_t id, Aoi::WStringView label, bool enabled = true);
    bool Hotkey(size_t id, int& key, bool allowUnbind = true);
    bool HotkeyEx(size_t id, int& key, Aoi::WStringView label, Aoi::WStringView desc = {}, bool allowUnbind = true);
    bool Checkbox(size_t id, bool& val);
    bool CheckboxEx(size_t id, bool& val, Aoi::WStringView text);
    void HorizontalLine(float th, float w = 0.f);

    template <typename T>
    bool Slider(size_t id, T* val, T min, T max, T(*func)(T min, T max, float mousePosNorm), float w)
    {
        T dummy{};
        if (!val) val = &dummy;
        const T oldVal = *val;

        float r = 6_px;
        const float trackH = 8_px;

        Aoi::Rect bounds;
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max.X = bounds.Min.X + w;
        bounds.Max.Y = bounds.Min.Y + r * 2.f;

        Aoi::Gui::PlaceItem(bounds.GetSize());
        if (!Aoi::Gui::IsItemVisible(bounds))
            return false;

        float minMousePos = bounds.Min.X + r;
        float maxMousePos = bounds.Max.X - r;

        Aoi::Gui::Interact(id, bounds);

        if (Aoi::Gui::IsItemHovered(id))
            Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Hand);

        Aoi::Gui::LinearAnim& state = Aoi::Gui::GetState<Aoi::Gui::LinearAnim>(id);
        const float deltaTime = Aoi::Gui::GetDeltaTime();

        if (Aoi::Gui::IsItemActive(id))
        {
            state.Elapse(deltaTime, 0.2f);
            if (maxMousePos > minMousePos)
            {
                float mousePos = Aoi::Gui::GetMousePos().X;
                float mousePosNorm = Aoi::Clamp((mousePos - minMousePos) / (maxMousePos - minMousePos), 0.f, 1.f);
                *val = func(min, max, mousePosNorm);
            }
        }
        else
            state.Elapse(-deltaTime, 0.2f);

        float t = (max != min) ? Aoi::Clamp((float)(*val - min) / (float)(max - min), 0.f, 1.f) : 0.f;
        float thumbPosX = (maxMousePos > minMousePos) ? Aoi::Lerp(minMousePos, maxMousePos, t) : bounds.GetCenter().X;

        Aoi::Vector2 trackMin = bounds.Min; trackMin.Y += r - trackH / 2.f;
        Aoi::Vector2 trackMax = bounds.Max; trackMax.Y -= r - trackH / 2.f;
        Aoi::Gui::DrawRect(trackMin, trackMax, {.FillColor = 0x282829FF, .Rounding = 8_px});

        r *= Aoi::Lerp(1.f, 1.3f, state.Progress);

        trackMax.X = Aoi::Max(thumbPosX, Aoi::Lerp(bounds.Min.X, bounds.Max.X, t));
        Aoi::Gui::DrawRect(trackMin, trackMax, {.FillColor = 0x2B69FFFF, .Rounding = 8_px});
        Aoi::Gui::DrawCircle(Aoi::Vector2(thumbPosX, bounds.GetCenter().Y), r, {.FillColor = Aoi::Gui::Color::White});

        return *val != oldVal;
    }

    template <typename T>
    bool SliderEx(size_t id, Aoi::WStringView text, Aoi::WStringView valTxt, T* val, T min, T max, T(*func)(T min, T max, float mousePosNorm))
    {
        Aoi::Gui::BeginVertical(4_px);
        Aoi::Gui::BeginHorizontal();
        MainLabel(text, 0xC2C2C2FF);
        const Aoi::Vector2 valTextSize = CalcMainLabelSize(valTxt);
        Aoi::Gui::Space(Aoi::Gui::GetContentRegionAvail().X - valTextSize.X);
        MainLabel(valTxt, Aoi::Gui::Color::White);
        Aoi::Gui::EndHorizontal();
        bool changed = Slider(id, val, min, max, func, Aoi::Gui::GetContentRegionAvail().X);
        Aoi::Gui::EndVertical();
        return changed;
    }
}