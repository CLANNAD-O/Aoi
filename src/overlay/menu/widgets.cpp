#include <pch.h>

#include <overlay/menu/widgets.h>
#include <overlay/overlay.h>

namespace Aoi::Menu
{
    namespace Theme
    {
        constexpr Aoi::Gui::Color WindowBg = 0x141415FF;
        constexpr Aoi::Gui::Color SidePanelBg = 0x1D1E20FF;
        constexpr float WindowR = 10.f;
        constexpr float MainFontSize = 13.f;
        constexpr float DescFontSize = 12.f;
        constexpr float TitleFontSize = 12.f;
        constexpr Aoi::Gui::LinearColor BtnBg = 0x292A2CFF;
        constexpr Aoi::Gui::Color BtnBgActive = 0x353639FF;
        constexpr Aoi::Gui::Color DescColor = 0x9299A8FF;
        constexpr Aoi::Gui::Color DisabledMaskCol = 0x18181AB0;
        constexpr Aoi::Gui::Color SeparatorCol = 0x202022FF;
        constexpr Aoi::Gui::Color MainCol = 0xC2C2C2FF;
        constexpr Aoi::Gui::Color PopupBg = 0x1D1E20FF;
        constexpr Aoi::Gui::Color FrameColor = 0x282828FF;
        constexpr Aoi::Gui::Color ActiveColor = 0x2B69FFFF;
        constexpr Aoi::Gui::Color HeaderColor = Aoi::Gui::Color::White;

        inline Aoi::Gui::FontHandle DescFont()   { return Overlay::GetFonts().SemiBold; }
        inline Aoi::Gui::FontHandle MainFont()   { return Overlay::GetFonts().Bold; }
        inline Aoi::Gui::FontHandle HeaderFont() { return Overlay::GetFonts().ExtraBold; }
        inline Aoi::Gui::FontHandle IconsFont()  { return Overlay::GetFonts().Icons; }

        constexpr Aoi::Vector2 ToggleSize = {35.f, 20.f};
        constexpr float SettingBtnSize = 16.f;
        constexpr float CheckboxSize = 16.f;
        constexpr Aoi::Vector2 WindowSize = {1200.f, 600.f};
    }

    void Label(Aoi::Gui::FontHandle hFont, Aoi::WStringView text, float fontH, Aoi::Gui::Color col)
    {
        const Aoi::Vector2 textSize = Aoi::Gui::CalcTextSize(hFont, text, fontH);

        Aoi::Rect bounds;
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max = bounds.Min + textSize;

        Aoi::Gui::PlaceItem(textSize);
        if (Aoi::Gui::IsItemVisible(bounds))
            Aoi::Gui::DrawString(hFont, text, bounds.Min, fontH, {.Color = col});
    }

    void MainLabel(Aoi::WStringView text)
    {
        Label(Theme::MainFont(), text, Theme::MainFontSize * Aoi::Gui::G.ScaleFactor, Theme::MainCol);
    }

    void MainLabel(Aoi::WStringView text, const Aoi::Gui::Color& col)
    {
        Label(Theme::MainFont(), text, Theme::MainFontSize * Aoi::Gui::G.ScaleFactor, col);
    }

    Aoi::Vector2 CalcMainLabelSize(Aoi::WStringView text)
    {
        return Aoi::Gui::CalcTextSize(Theme::MainFont(), text, Aoi::Gui::Scale(Theme::MainFontSize));
    }

    void DescLabel(Aoi::WStringView text)
    {
        Label(Theme::DescFont(), text, Theme::DescFontSize * Aoi::Gui::G.ScaleFactor, Theme::DescColor);
    }

    void LabelAlignedByH(Aoi::Gui::FontHandle hFont, Aoi::WStringView label, float fontH, const Aoi::Gui::Color& col, float h)
    {
        const Aoi::Gui::FontMetrics metrics = Aoi::Gui::GetFontMetrics(hFont, fontH);

        Aoi::Gui::BeginVertical();
        {
            //Aoi::Gui::Space((h - metrics.CapHeight) / 2.f - (metrics.Ascent - metrics.CapHeight));
            Aoi::Gui::Space((h - metrics.LineHeight) / 2.f);
            Label(hFont, label, fontH, col);
        }
        Aoi::Gui::EndVertical();
    }

    void MainLabelAlignedByH(Aoi::WStringView label, float h)
    {
        LabelAlignedByH(Theme::MainFont(), label, Aoi::Gui::Scale(Theme::MainFontSize), Theme::MainCol, h);
    }

    void BeginWindow()
    {
        constexpr size_t WINDOW_ID = Aoi::Hash("MainWindow");
        const Aoi::Vector2 windowSize = Aoi::Gui::Scale(Theme::WindowSize);

        const Aoi::Vector2 viewportSize = Aoi::Gui::GetViewportSize();
        const Aoi::Vector2 viewportCenter = Aoi::Gui::GetViewportCenter();
        Aoi::Vector2& posOffset = Aoi::Gui::GetState<Aoi::Vector2>(WINDOW_ID);

        Aoi::Rect windowBounds;
        windowBounds.Min = viewportCenter - windowSize / 2.f + posOffset;
        windowBounds.Max = windowBounds.Min + windowSize;

        Aoi::Gui::Interact(WINDOW_ID, windowBounds);
        if (Aoi::Gui::IsItemActive(WINDOW_ID))
            posOffset += Aoi::Gui::GetMouseDeltaPos();

        // Keep at least a grab margin inside the viewport after dragging or resolution shrinks.
        if (viewportSize.X > 0.f && viewportSize.Y > 0.f)
        {
            const float margin = 60_px;
            const Aoi::Vector2 minCenter = { -windowSize.X * 0.5f + margin, -windowSize.Y * 0.5f + margin };
            const Aoi::Vector2 maxCenter = { viewportSize.X + windowSize.X * 0.5f - margin, viewportSize.Y + windowSize.Y * 0.5f - margin };
            const Aoi::Vector2 clampedCenter =
            {
                Aoi::Clamp(viewportCenter.X + posOffset.X, minCenter.X, Aoi::Max(minCenter.X, maxCenter.X)),
                Aoi::Clamp(viewportCenter.Y + posOffset.Y, minCenter.Y, Aoi::Max(minCenter.Y, maxCenter.Y))
            };
            posOffset = clampedCenter - viewportCenter;
            windowBounds.Min = viewportCenter - windowSize / 2.f + posOffset;
            windowBounds.Max = windowBounds.Min + windowSize;
        }

        Aoi::Gui::SetCursorPos(windowBounds.Min);
        Aoi::Gui::BeginContainer(WINDOW_ID, {.W = windowSize.X, .H = windowSize.Y, .Clip = true});
        Aoi::Gui::BeginHorizontal();

        Aoi::Gui::DrawRect(windowBounds.Min, windowBounds.Max, {.FillColor = Theme::WindowBg, .Rounding = Aoi::Gui::Scale(Theme::WindowR)});
    }

    void EndWindow()
    {
        Aoi::Gui::EndHorizontal();
        Aoi::Gui::EndContainer();
    }

    bool BeginSidePanel()
    {
        const Aoi::Vector2 size = {215_px, Aoi::Gui::GetContentRegionAvail().Y};

        constexpr size_t id = Aoi::Hash("SidePanel");
        Aoi::Gui::BeginContainer(id, {.W = size.X, .H = size.Y});

        Aoi::Rect bounds;
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max = bounds.Min + size;

        if (!Aoi::Gui::IsItemVisible(bounds))
        {
            Aoi::Gui::EndContainer();
            return false;
        }

        const float r = Aoi::Gui::Scale(Theme::WindowR);
        Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = Theme::SidePanelBg, .Rounding = Aoi::Vector4(r, 0.f, 0.f, r)});

        Aoi::Gui::BeginVertical();
        return true;
    }

    void EndSidePanel()
    {
        Aoi::Gui::EndVertical();
        Aoi::Gui::EndContainer();
    }

    void PanelHeader(Aoi::WStringView text, Aoi::WStringView desc)
    {
        Aoi::Gui::BeginVertical();
        {
            Label(Theme::HeaderFont(), text, Aoi::Gui::Scale(Theme::TitleFontSize), Theme::HeaderColor);
            if (!desc.Empty())
                DescLabel(desc);
        }
        Aoi::Gui::EndVertical();
    }

    bool SettingsBtn(size_t id, bool disabled)
    {
        const float h = Theme::SettingBtnSize * Aoi::Gui::G.ScaleFactor;
        const Aoi::Vector2 size = Aoi::Gui::CalcTextSize(Theme::IconsFont(), L"\uF013", h);
        const Aoi::Rect bounds = Aoi::Rect::FromPosSize(Aoi::Gui::GetCursorPos(), size);

        Aoi::Gui::PlaceItem(size);
        if (!Aoi::Gui::IsItemVisible(bounds))
            return false;

        if (!disabled)
            Aoi::Gui::Interact(id, bounds);
        Aoi::Gui::LinearAnim& state = Aoi::Gui::GetState<Aoi::Gui::LinearAnim>(id);

        const float deltaTime = Aoi::Gui::GetDeltaTime();
        const bool hovered = !disabled && Aoi::Gui::IsItemHovered(id);
        const bool active = !disabled && Aoi::Gui::IsItemActive(id);
        if (hovered)
        {
            Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Hand);
            state.Elapse(deltaTime, 0.1f);
        }
        else
            state.Elapse(-deltaTime, 0.1f);

        Aoi::uint8 c = active ? 0xB5 : Aoi::Lerp(0xC2, 0xFF, state.Progress);
        Aoi::Gui::DrawString(Theme::IconsFont(), L"\uF013", bounds.Min, h, {.Color = Aoi::Gui::Color(c, c, c, 0xFF)});

        return !disabled && Aoi::Gui::IsItemClicked(id);
    }

    struct ToggleState
    {
        Aoi::Gui::LinearAnim HoverAnim;
        Aoi::Gui::LinearAnim ToggleAnim;
    };

    bool Toggle(size_t id, bool& value, bool enabled)
    {
        const Aoi::Vector2 toggleSize = Aoi::Gui::Scale(Theme::ToggleSize);

        Aoi::Rect bounds;
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max = bounds.Min + toggleSize;

        Aoi::Gui::PlaceItem(toggleSize);
        if (!Aoi::Gui::IsItemVisible(bounds))
            return false;

        ToggleState& state = Aoi::Gui::GetState<ToggleState>(id);
        const float deltaTime = Aoi::Gui::GetDeltaTime();
        state.ToggleAnim.Elapse(value ? deltaTime : -deltaTime, 0.1f);

        if (enabled)
            Aoi::Gui::Interact(id, bounds);

        const bool hovered = enabled && Aoi::Gui::IsItemHovered(id);
        const bool clicked = enabled && Aoi::Gui::IsItemClicked(id);

        if (hovered)
        {
            state.HoverAnim.Elapse(deltaTime, 0.1f);
            Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Hand);
        }
        else
            state.HoverAnim.Elapse(-deltaTime, 0.1f);

        if (clicked)
            value = !value;

        const float outlineOff = Aoi::Round(Aoi::Lerp(0.f, 2_px, state.HoverAnim.Progress));
        if (outlineOff > 0.f)
        {
            const Aoi::Vector2 outlineOff2 = { outlineOff, outlineOff };
            Aoi::Gui::DrawRect(bounds.Min - outlineOff2, bounds.Max + outlineOff2, { .FillColor = 0x424242FF, .Rounding = 12_px});
        }
        constexpr Aoi::Gui::LinearColor from = 0x282829FF;
        constexpr Aoi::Gui::LinearColor to = 0x2B69FFFF;
        Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = Aoi::Lerp(from, to, state.ToggleAnim.Progress).ToColor(), .Rounding = 10_px});

        // Circle
        {
            const float r = 7_px;
            const float px2 = 3_px;
            const float circlePosX = Aoi::Lerp(bounds.Min.X + px2 + r, bounds.Max.X - px2 - r, state.ToggleAnim.Progress);
            const Aoi::Vector2 circlePos = {circlePosX, bounds.GetCenter().Y};
            Aoi::uint8 colorRGB = Aoi::Lerp(0xB5, 0xFF, state.ToggleAnim.Progress);
            const Aoi::Gui::Color cicleCol = {colorRGB, colorRGB, colorRGB};
            Aoi::Gui::DrawCircle(circlePos, 7_px, {.FillColor = cicleCol});
        }

        return clicked;
    }

    bool ToggleEx(size_t id, bool& value, Aoi::WStringView text, Aoi::WStringView desc, ToggleExParams params)
    {
        bool changed = false;
        const float px8 = 8_px;
        const Aoi::Vector2 toggleSize = Aoi::Gui::Scale(Theme::ToggleSize);

        Aoi::Gui::BeginVertical();
        {
            Aoi::Gui::BeginHorizontal(px8);
            {
                LabelAlignedByH(Theme::MainFont(), text, Aoi::Gui::Scale(Theme::MainFontSize), Theme::MainCol, toggleSize.Y);
                float space = Aoi::Gui::GetContentRegionAvail().X - toggleSize.X;

                if (params.SettingsId != 0)
                {
                    const float settingSize = Aoi::Gui::Scale(Theme::SettingBtnSize);
                    Aoi::Gui::Space(space - px8 - settingSize);
                    Aoi::Gui::BeginVertical(3_px);
                    {
                        Aoi::Gui::Space((toggleSize.Y - settingSize) / 2.f);
                        if (SettingsBtn(Aoi::Hash(&id, sizeof(id), 0x94D049BB133111EBULL), params.Disabled))
                            OpenPopup(params.SettingsId, Aoi::Gui::GetCursorPos());
                    }
                    Aoi::Gui::EndVertical();
                    space = 0.f;
                }

                Aoi::Gui::Space(space);
                changed = Toggle(id, value, !params.Disabled);

                if (params.Disabled)
                {
                    Aoi::Rect bounds = Aoi::Gui::GetLayoutBounds();
                    Aoi::Gui::DrawRect(bounds.Min, bounds.Max, { .FillColor = Theme::DisabledMaskCol });
                }
            }
            Aoi::Gui::EndHorizontal();

            if (!desc.Empty())
                DescLabel(desc);
        }
        Aoi::Gui::EndVertical();

        return changed;
    }

    Aoi::Vector2 CalcButtonSize(Aoi::WStringView label)
    {
        const float fontH = Theme::DescFontSize * Aoi::Gui::G.ScaleFactor;
        const Aoi::Vector2 padding = {12_px, 5_px};

        const Aoi::Vector2 textSize = Aoi::Gui::CalcTextSize(Theme::MainFont(), label, fontH);
        return textSize + padding * 2.f;
    }

    float CalcButtonHeight()
    {
        const float fontH = Theme::DescFontSize * Aoi::Gui::G.ScaleFactor;
        return Aoi::Gui::GetFontLineHeight(Theme::MainFont(), fontH) + 5_px * 2.f;
    }

    bool Button(size_t id, Aoi::WStringView label, Aoi::WStringView desc, const ButtonParams& params)
    {
        const float fontH = Theme::DescFontSize * Aoi::Gui::G.ScaleFactor;
        const Aoi::Vector2 padding = {12_px, 5_px};

        const Aoi::Vector2 textSize = Aoi::Gui::CalcTextSize(Theme::MainFont(), label, fontH);
        Aoi::Vector2 descSize{};
        if (!desc.Empty())
            descSize = Aoi::Gui::CalcTextSize(Theme::DescFont(), desc, fontH);

        const float contentW = Aoi::Max(textSize.X, descSize.X) + padding.X * 2.f;
        const Aoi::Vector2 btnSize = {Aoi::Max(contentW, params.MinW), textSize.Y + padding.Y * 2.f};

        Aoi::Rect bounds;
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max = bounds.Min + btnSize;
        if (!desc.Empty())
            bounds.Max.Y += descSize.Y;

        Aoi::Gui::PlaceItem(bounds.GetSize());
        if (!Aoi::Gui::IsItemVisible(bounds))
            return false;

        if (params.Enabled)
            Aoi::Gui::Interact(id, bounds);

        Aoi::Gui::LinearAnim& state = Aoi::Gui::GetState<Aoi::Gui::LinearAnim>(id);

        Aoi::Gui::Color bg = 0x2B2B2BFF;
        Aoi::Gui::Color fg = 0xC8C8C8FF;
        const bool active = params.Enabled && Aoi::Gui::IsItemActive(id);
        const bool hovered = params.Enabled && Aoi::Gui::IsItemHovered(id);
        if (!active)
        {
            constexpr Aoi::Gui::LinearColor fromBg = 0x282828FF;
            constexpr Aoi::Gui::LinearColor toBg = 0x343434FF;
            bg = Aoi::Lerp(fromBg, toBg, state.Progress).ToColor();

            constexpr Aoi::Gui::LinearColor fromFg = 0xC8C8C8FF;
            constexpr Aoi::Gui::LinearColor toFg = 0xFFFFFFFF;
            fg = Aoi::Lerp(fromFg, toFg, state.Progress).ToColor();
        }

        const float deltaTime = Aoi::Gui::GetDeltaTime();
        if (hovered)
        {
            state.Elapse(deltaTime, 0.1f);
            Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Hand);
        }
        else
            state.Elapse(-deltaTime, 0.1f);

        Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = bg, .Rounding = 5_px});
        Aoi::Gui::DrawString(Theme::MainFont(), label, bounds.Min + (btnSize - textSize) / 2.f, fontH, {.Color = fg});
        if (!desc.Empty())
        {
            Aoi::Vector2 descPos;
            descPos.X = bounds.Min.X + (btnSize.X - descSize.X) / 2.f;
            descPos.Y = bounds.Min.Y + btnSize.Y - padding.Y;
            Aoi::Gui::DrawString(Theme::DescFont(), desc, descPos, fontH, {.Color = Theme::DescColor});
        }

        if (!params.Enabled)
            Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = Theme::DisabledMaskCol});

        return params.Enabled && Aoi::Gui::IsItemClicked(id);
    }

    void Image(Aoi::Gui::TextureHandle tex, Aoi::Vector2 customSize)
    {
        const Aoi::Vector2 size = (bool)customSize ? customSize : Aoi::Gui::GetImageSize(tex);

        Aoi::Rect bounds;
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max = bounds.Min + size;

        Aoi::Gui::PlaceItem(size);
        if (!Aoi::Gui::IsItemVisible(bounds))
            return;

        Aoi::Gui::DrawImage(tex, bounds.Min, bounds.Max);
    }

    bool TabButton(size_t id, Aoi::WStringView text, Aoi::char16 icon16, bool active)
    {
        const float fontSize = Aoi::Gui::Scale(Theme::MainFontSize);
        const float iconHeight = Aoi::Gui::GetFontLineHeight(Theme::MainFont(), fontSize);
        const Aoi::Vector2 padding = {12_px, 7_px};

        Aoi::Vector2 btnSize;
        btnSize.X = Aoi::Gui::GetContentRegionAvail().X;
        btnSize.Y = iconHeight + padding.Y * 2.f;

        Aoi::Rect btnBounds;
        btnBounds.Min = Aoi::Gui::GetCursorPos();
        btnBounds.Max = btnBounds.Min + btnSize;

        Aoi::Gui::PlaceItem(btnSize);
        if (!Aoi::Gui::IsItemVisible(btnBounds))
            return false;

        Aoi::Gui::LinearAnim& state = Aoi::Gui::GetState<Aoi::Gui::LinearAnim>(id);

        // Interaction
        {
            auto res = Aoi::Gui::Interact(id, btnBounds);
            const float deltaTime = Aoi::Gui::GetDeltaTime();
            state.Elapse(res.Hovered ? deltaTime : -deltaTime, 0.1f);
            if (res.Hovered)
                Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Hand);
        }

        // Background
        {
            const Aoi::Gui::Color btnColor = active ? Theme::BtnBgActive : Aoi::Gui::LinearColor(Theme::BtnBg.R, Theme::BtnBg.G, Theme::BtnBg.B, state.Progress).ToColor();
            Aoi::Gui::DrawRect(btnBounds.Min, btnBounds.Max, {.FillColor = btnColor, .Rounding = 10_px});
        }

        const Aoi::WStringView icon = {&icon16, 1};
        const Aoi::Gui::Color labelColor = active ? 0xF0F2F5FF
            : Aoi::Lerp(Aoi::Gui::LinearColor(0x9299A8FF), Aoi::Gui::LinearColor(0xF0F2F5FF), state.Progress).ToColor();

        Aoi::Vector2 posCursor = btnBounds.Min;
        posCursor.Y += (btnSize.Y - iconHeight) / 2.f;
        posCursor.X += padding.X;
        Aoi::Gui::DrawString(Theme::IconsFont(), icon, posCursor, iconHeight, {.Color = labelColor});

        const float capHeight = Aoi::Gui::GetFontCapHeight(Theme::MainFont(), fontSize);
        posCursor.X += 18_px + padding.X;
        posCursor.Y += (iconHeight - capHeight) / 2.f - (Aoi::Gui::GetFontAscent(Theme::MainFont(), fontSize) - capHeight);
        Aoi::Gui::DrawString(Theme::MainFont(), text, posCursor, fontSize, {.Color = active ? 0xF0F2F5FF : 0xE4E7E9FF});

        return Aoi::Gui::IsItemClicked(id);
    }

    namespace
    {
        constexpr size_t kChildIdSaltPanel    = 0x517CC1B727220A95ULL;
        constexpr size_t kChildIdSaltSettings = 0x94D049BB133111EBULL;
        constexpr size_t kChildIdSaltModal    = 0xBF58476D1CE4E5B9ULL;

        size_t DeriveChildId(size_t id, size_t salt)
        {
            return Aoi::Hash(&id, sizeof(id), salt);
        }

        Aoi::Vector<bool> g_PanelSkipStack;
        Aoi::Vector<bool> g_ModalSkipStack;
    }

    void ResetWidgetFrameState()
    {
        g_PanelSkipStack.Clear();
        g_ModalSkipStack.Clear();
    }

    void BeginPanel(size_t id)
    {
        Aoi::Gui::BeginContainer(id, {.FitY = true});
        const Aoi::Vector2 containerSize = Aoi::Gui::GetContentRegionAvail();
        const bool pushedSkip = !(containerSize.Y > 0.f);
        if (!pushedSkip)
        {
            const Aoi::Vector2 a = Aoi::Gui::GetCursorPos();
            const Aoi::Vector2 b = a + containerSize;
            Aoi::Gui::DrawRect(a, b, {.FillColor = 0x18181AFF, .Rounding = 5_px});
        }
        else
            Aoi::Gui::PushSkipDrawing();
        g_PanelSkipStack.PushBack(pushedSkip);

        Aoi::Gui::BeginHorizontal();
        const float padding = 12_px;
        Aoi::Gui::Space(padding);
        Aoi::Gui::BeginContainer(DeriveChildId(id, kChildIdSaltPanel), {.W = containerSize.X - padding * 2.f, .H = 15.f, .FitY = true});
        Aoi::Gui::BeginVertical(padding);
        Aoi::Gui::Dummy({0.f, 0.f});
    }

    void EndPanel()
    {
        Aoi::Gui::Dummy({0.f, 0.f});
        Aoi::Gui::EndVertical();
        Aoi::Gui::EndContainer();
        Aoi::Gui::EndHorizontal();

        if (!g_PanelSkipStack.Empty())
        {
            const bool pushedSkip = g_PanelSkipStack.Last();
            g_PanelSkipStack.PopBack();
            if (pushedSkip)
                Aoi::Gui::PopSkipDrawing();
        }

        Aoi::Gui::EndContainer();
    }

    int SliderConvertInt(int min, int max, float m)
    {
        if (min >= max)
            return min;
        const double cm = static_cast<double>(Aoi::Clamp(m, 0.f, 1.f));
        const double span = static_cast<double>(max) - static_cast<double>(min);
        const int val = static_cast<int>(static_cast<double>(min) + ::round(span * cm));
        return Aoi::Clamp(val, min, max);
    }

    float SliderConvertFloat(float min, float max, float m)
    {
        return Aoi::Lerp(min, max, Aoi::Clamp(m, 0.f, 1.f));
    }

    //template <float Step>
    //float SliderConvertFloatStep(float min, float max, float m)
    //{
    //    float rawVal = min + m * (max - min);
    //
    //    float stepsCount = Round((rawVal - min) / Step);
    //
    //    float finalVal = min + (stepsCount * Step);
    //    return Clamp(finalVal, min, max);
    //}

    void ButtonBeh(size_t id, Aoi::Gui::Color& bg, Aoi::Gui::Color& fg, bool enabled = true)
    {
        Aoi::Gui::LinearAnim& state = Aoi::Gui::GetState<Aoi::Gui::LinearAnim>(id);

        bg = 0x2B2B2BFF;
        fg = 0xC8C8C8FF;
        const bool active = enabled && Aoi::Gui::IsItemActive(id);
        const bool hovered = enabled && Aoi::Gui::IsItemHovered(id);
        if (!active)
        {
            constexpr Aoi::Gui::LinearColor fromBg = 0x282828FF;
            constexpr Aoi::Gui::LinearColor toBg = 0x343434FF;
            bg = Aoi::Lerp(fromBg, toBg, state.Progress).ToColor();

            constexpr Aoi::Gui::LinearColor fromFg = 0xC8C8C8FF;
            constexpr Aoi::Gui::LinearColor toFg = 0xFFFFFFFF;
            fg = Aoi::Lerp(fromFg, toFg, state.Progress).ToColor();
        }

        const float deltaTime = Aoi::Gui::GetDeltaTime();
        if (hovered)
        {
            state.Elapse(deltaTime, 0.1f);
            Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Hand);
        }
        else
            state.Elapse(-deltaTime, 0.1f);
    }

    bool AutoLayoutButton(size_t id, Aoi::WStringView text, const AutoLayoutButtonParams& params)
    {
        const float fontH = Theme::DescFontSize * Aoi::Gui::G.ScaleFactor;
        const Aoi::Vector2 padding = {12_px, 5_px};
        const float iconGap = padding.X * 0.5f;

        const Aoi::Vector2 textSize = Aoi::Gui::CalcTextSize(Theme::MainFont(), text, fontH);
        Aoi::Vector2 btnSize = textSize + padding * 2.f;

        Aoi::Rect bounds; 
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max = bounds.Min + btnSize;

        Aoi::Vector2 iconSize{};
        bool hasValidIcon = false;
        if (params.Icon != Aoi::kSizeMax)
        {
            iconSize = Aoi::Gui::GetImageSize(params.Icon);
            if (iconSize.X > 0.f && iconSize.Y > 0.f)
            {
                hasValidIcon = true;
                bounds.Max.X += iconGap + (textSize.Y * (iconSize.X / iconSize.Y));
                btnSize = bounds.GetSize();
            }
        }

        if (btnSize.X > Aoi::Gui::GetContentRegionAvail().X)
        {
            Aoi::Gui::EndHorizontal();
            Aoi::Gui::BeginHorizontal(5_px);

            bounds.Min = Aoi::Gui::GetCursorPos();
            bounds.Max = bounds.Min + btnSize;
        }

        Aoi::Gui::PlaceItem(btnSize);
        if (!Aoi::Gui::IsItemVisible(bounds))
            return false;

        if (!params.Disabled)
            Aoi::Gui::Interact(id, bounds);

        Aoi::Gui::Color bg, fg;
        ButtonBeh(id, bg, fg, !params.Disabled);

        Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = bg, .Rounding = 5_px});

        Aoi::Vector2 drawPos = bounds.Min + padding;
        if (hasValidIcon)
        {
            Aoi::Vector2 iconBR;
            iconBR.X = drawPos.X + textSize.Y * (iconSize.X / iconSize.Y);
            iconBR.Y = drawPos.Y + textSize.Y;
            Aoi::Gui::DrawImage(params.Icon, drawPos, iconBR);

            drawPos.X = iconBR.X + iconGap;
        }
        Aoi::Gui::DrawString(Theme::MainFont(), text, drawPos, fontH, {.Color = fg});

        if (params.Disabled)
            Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = Theme::DisabledMaskCol});

        return !params.Disabled && Aoi::Gui::IsItemClicked(id);
    }

    bool DropdownBtn(size_t id, Aoi::WStringView preview, float w)
    {
        const float fontH = Theme::DescFontSize * Aoi::Gui::G.ScaleFactor;
        const Aoi::Vector2 padding = {12_px, 5_px};
        const float textH = Aoi::Gui::GetFontLineHeight(Theme::MainFont(), fontH);

        const Aoi::Vector2 size = {w, textH + padding.Y * 2.f};
        Aoi::Rect bounds; bounds.Min = Aoi::Gui::GetCursorPos(); bounds.Max = bounds.Min + size;

        Aoi::Gui::PlaceItem(size);
        if (!Aoi::Gui::IsItemVisible(bounds))
            return false;

        Aoi::Gui::Interact(id, bounds);

        Aoi::Gui::Color bg, fg;
        ButtonBeh(id, bg, fg);

        Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = bg, .Rounding = 5_px});
        Aoi::Gui::DrawString(Theme::MainFont(), preview, bounds.Min + padding, fontH, {.Color = fg});

        const Aoi::Vector2 arrowSize = padding;
        Aoi::Vector2 arrowPos;
        arrowPos.X = bounds.Max.X - arrowSize.X - padding.X;
        arrowPos.Y = bounds.Min.Y + (bounds.GetHeight() - arrowSize.Y) / 2.f;

        Aoi::Gui::DrawTriangle(arrowPos, arrowPos + Aoi::Vector2(arrowSize.X, 0.f), arrowPos + Aoi::Vector2(arrowSize.X / 2.f, arrowSize.Y), {.FillColor = 0xC8C8C8FF});

        return Aoi::Gui::IsItemClicked(id);
    }

    struct PopupState { bool Opened = false; bool IsFirstFrame = false; size_t DismissedActiveId = 0; Aoi::Vector2 Pos{}; };

    void OpenPopup(size_t id, const Aoi::Vector2& pos)
    {
        PopupState& state = Aoi::Gui::GetState<PopupState>(id);
        if (state.DismissedActiveId != 0 && Aoi::Gui::G.ClickedItemId == state.DismissedActiveId)
        {
            state.DismissedActiveId = 0;
            return;
        }
        state.DismissedActiveId = 0;
        state.Opened = state.IsFirstFrame = true;
        state.Pos = pos;
    }

    void ClosePopup(size_t id)
    {
        PopupState& state = Aoi::Gui::GetState<PopupState>(id);
        state.Opened = false;
        state.DismissedActiveId = 0;
    }

    bool BeginDropList(size_t id, const Aoi::Vector2& size)
    {
        PopupState& state = Aoi::Gui::GetState<PopupState>(id);

        if (!state.Opened)
            return false;

        Aoi::Gui::SwitchLayer(L"Popups");
        Aoi::Gui::SetCursorPos(state.Pos);

        Aoi::Rect bounds;
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max = bounds.Min + size;

        Aoi::Gui::Interact(id, bounds);
        if (!state.IsFirstFrame && Aoi::Gui::IsLmbJustPressed() && !bounds.Contains(Aoi::Gui::GetMousePos()))
        {
            state.Opened = false;
            state.DismissedActiveId = Aoi::Gui::G.ActiveItemId;
            Aoi::Gui::RestoreLayer();
            return false;
        }

        state.IsFirstFrame = false;

        const float r = 5_px;
        Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = Theme::FrameColor, .Rounding = r});

        bounds.Min.Y += r;
        bounds.Max.Y -= r;

        Aoi::Gui::SetCursorPos(bounds.Min);
        Aoi::Gui::ScrollStyle ScrollSt = 
        {
            .TrackWidth = 6_px,
            .ThumbPadding = 0.f,
            .TrackCol = 0x0,
            .ThumbCol = 0x4F4F4FFF,
            .ThumbHovCol = 0x4F4F4FFF,
            .ThumbActiveCol = 0x4F4F4FFF
        };
        Aoi::Gui::BeginContainer(id, {.W = size.X, .H = Aoi::Max(1.f, size.Y - r * 2.f), .Clip = true, .ScrollY = true, .Style = ScrollSt});
        Aoi::Gui::BeginVertical();

        return true;
    }

    void EndDropList()
    {
        Aoi::Gui::EndVertical();
        Aoi::Gui::EndContainer();
        Aoi::Gui::RestoreLayer();
    }

    bool BeginModal(size_t id)
    {
        PopupState& state = Aoi::Gui::GetState<PopupState>(id);

        if (!state.Opened)
            return false;

        Aoi::Gui::SwitchLayer(L"Popups");
        Aoi::Gui::SetCursorPos(state.Pos);

        Aoi::Gui::BeginContainer(id, {.FitX = true, .FitY = true});
        Aoi::Rect bounds = Aoi::Gui::GetContainerBounds();

        const size_t backdropId = DeriveChildId(id, kChildIdSaltModal);
        Aoi::Gui::Interact(backdropId, Aoi::Gui::GetViewportBounds());
        Aoi::Gui::Interact(id, bounds);

        if (Aoi::Gui::IsItemPressed(backdropId))
            state.Opened = false;

        if (Aoi::Gui::IsItemActive(id))
            state.Pos += Aoi::Gui::GetMouseDeltaPos();

        const bool pushedSkip = !(bounds.GetSize().X > 0.f);
        if (!pushedSkip)
        {
            const float r = 5_px;
            Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = Theme::PopupBg, .Rounding = r});
        }
        else
            Aoi::Gui::PushSkipDrawing();
        g_ModalSkipStack.PushBack(pushedSkip);

        return true;
    }

    void EndModal()
    {
        if (!g_ModalSkipStack.Empty())
        {
            const bool pushedSkip = g_ModalSkipStack.Last();
            g_ModalSkipStack.PopBack();
            if (pushedSkip)
                Aoi::Gui::PopSkipDrawing();
        }

        Aoi::Gui::EndContainer();
        Aoi::Gui::RestoreLayer();
    }

    bool Selectable(size_t id, Aoi::WStringView label, bool selected, SelectableParams params)
    {
        const float fontH = Theme::DescFontSize * Aoi::Gui::G.ScaleFactor;
        const float markH = fontH * 1.2f;
        const Aoi::Vector2 padding = {12_px, 5_px};

        Aoi::Vector2 markSize{};
        float markSpacing = 0.f;
        if (selected)
        {
            markSize = Aoi::Gui::CalcTextSize(Theme::IconsFont(), L"\uF00C", markH);
            markSpacing = padding.X;
        }

        const Aoi::Vector2 textSize = Aoi::Gui::CalcTextSize(Theme::MainFont(), label, fontH);
        const Aoi::Vector2 btnSize = {Aoi::Max(textSize.X + padding.X * 2.f + markSpacing + markSize.X, params.MinW), textSize.Y + padding.Y * 2.f};

        Aoi::Rect bounds;
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max = bounds.Min + btnSize;

        if (params.AutoLayout && btnSize.X > Aoi::Gui::GetContentRegionAvail().X)
        {
            Aoi::Gui::EndHorizontal();
            Aoi::Gui::BeginHorizontal(5_px);

            bounds.Min = Aoi::Gui::GetCursorPos();
            bounds.Max = bounds.Min + btnSize;
        }

        Aoi::Gui::PlaceItem(bounds.GetSize());
        if (!Aoi::Gui::IsItemVisible(bounds))
            return false;

        if (!params.Disabled)
            Aoi::Gui::Interact(id, bounds);

        bool hovered = !params.Disabled && Aoi::Gui::IsItemHovered(id);
        Aoi::Gui::Color bg = selected ? 0x333333FF : (hovered ? 0x2B2B2BFF : 0x282828FF);
        Aoi::Gui::Color fg = selected ? Aoi::Gui::Color::White : 0xC8C8C8FF;

        if (hovered)
            Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Hand);

        Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = bg, .Rounding = params.R});
        Aoi::Gui::DrawString(Theme::MainFont(), label, bounds.Min + padding, fontH, {.Color = fg});
        if (selected)
        {
            Aoi::Vector2 pos = {bounds.Max.X - padding.X - markSize.X, bounds.Min.Y + (btnSize.Y - markSize.Y) / 2.f};
            Aoi::Gui::DrawString(Theme::IconsFont(), L"\uF00C", pos, markH, {.Color = 0xFFFFFFFF});
        }

        if (params.Disabled)
            Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = Theme::DisabledMaskCol});

        return !params.Disabled && Aoi::Gui::IsItemClicked(id);
    }

    float CalcWidgetEqWidth(size_t nWidgets)
    {
        if (nWidgets == 0)
            return 0.f;
        const float spacing = Aoi::Gui::GetLayoutSpacing();
        return (Aoi::Gui::GetContentRegionAvail().X - spacing * float(nWidgets - 1)) / (float)nWidgets;
    }

    Aoi::Vector2 CalcRepeatBtnSize(Aoi::WStringView label)
    {
        const float fontH = Theme::DescFontSize * Aoi::Gui::G.ScaleFactor;
        const Aoi::Vector2 padding = {8_px, 3_px};

        const Aoi::Vector2 textSize = Aoi::Gui::CalcTextSize(Theme::MainFont(), label, fontH);
        const Aoi::Vector2 btnSize = textSize + padding * 2.f;
        return btnSize;
    }

    bool RepeatBtn(size_t id, Aoi::WStringView label, bool enabled)
    {
        const float fontH = Theme::DescFontSize * Aoi::Gui::G.ScaleFactor;
        const Aoi::Vector2 padding = {8_px, 3_px};

        const Aoi::Vector2 textSize = Aoi::Gui::CalcTextSize(Theme::MainFont(), label, fontH);
        const Aoi::Vector2 btnSize = textSize + padding * 2.f;

        Aoi::Rect bounds;
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max = bounds.Min + btnSize;

        Aoi::Gui::PlaceItem(bounds.GetSize());
        if (!Aoi::Gui::IsItemVisible(bounds))
            return false;

        if (enabled)
            Aoi::Gui::Interact(id, bounds);

        Aoi::Gui::LinearAnim& state = Aoi::Gui::GetState<Aoi::Gui::LinearAnim>(id);

        Aoi::Gui::Color bg = 0x2B2B2BFF;
        Aoi::Gui::Color fg = 0xC8C8C8FF;
        const bool active = enabled && Aoi::Gui::IsItemActive(id);
        const bool hovered = enabled && Aoi::Gui::IsItemHovered(id);
        if (!active)
        {
            constexpr Aoi::Gui::LinearColor fromBg = 0x282828FF;
            constexpr Aoi::Gui::LinearColor toBg = 0x343434FF;
            bg = Aoi::Lerp(fromBg, toBg, state.Progress).ToColor();

            constexpr Aoi::Gui::LinearColor fromFg = 0xC8C8C8FF;
            constexpr Aoi::Gui::LinearColor toFg = 0xFFFFFFFF;
            fg = Aoi::Lerp(fromFg, toFg, state.Progress).ToColor();
        }

        const float deltaTime = Aoi::Gui::GetDeltaTime();
        if (hovered)
        {
            state.Elapse(deltaTime, 0.1f);
            Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Hand);
        }
        else
            state.Elapse(-deltaTime, 0.1f);

        Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = bg, .Rounding = 5_px});
        Aoi::Gui::DrawString(Theme::MainFont(), label, bounds.Min + (btnSize - textSize) / 2.f, fontH, {.Color = fg});

        if (!enabled)
            Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = Theme::DisabledMaskCol});

        return enabled && Aoi::Gui::IsItemPressedRepeat(id);
    }

    static bool HotkeyImpl(size_t id, int& key, bool allowUnbind, Aoi::WStringView keyName, const Aoi::Vector2& textSize)
    {
        const float fontH = Theme::DescFontSize * Aoi::Gui::G.ScaleFactor;
        const Aoi::Vector2 padding = {8_px, 4_px};
        const Aoi::Vector2 btnSize = textSize + padding * 2.f;

        Aoi::Rect bounds;
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max = bounds.Min + btnSize;

        Aoi::Gui::PlaceItem(btnSize);
        if (!Aoi::Gui::IsItemVisible(bounds))
        {
            if (Overlay::KeyListenerId() == id)
                Overlay::KeyListenerId() = 0;
            return false;
        }

        double& state = Aoi::Gui::GetState<double>(id);

        Aoi::Gui::Interact(id, bounds);
        if (Aoi::Gui::IsItemClicked(id))
        {
            Overlay::KeyListenerId() = (Overlay::KeyListenerId() == id) ? 0 : id;
            state = Aoi::Gui::GetTime();
        }
        if (Aoi::Gui::IsItemHovered(id))
            Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Hand);

        bool changed = false;

        if (Overlay::KeyListenerId() == id)
        {
            if (Aoi::Gui::IsLmbJustPressed() && !bounds.Contains(Aoi::Gui::GetMousePos()))
            {
                Overlay::KeyListenerId() = 0;
            }
            else
            {
                auto& keys = Aoi::Gui::GetJustPressedKeys();
                if (keys.Size() > 0)
                {
                    Aoi::uint8 pressedKey = keys.Last();
                    if (pressedKey == VK_ESCAPE)
                    {
                        if (allowUnbind)
                        {
                            changed = key != 0;
                            key = 0;
                        }
                    }
                    else if (allowUnbind || pressedKey >= 0x08)
                    {
                        changed = key != pressedKey;
                        key = pressedKey;
                    }

                    Overlay::KeyListenerId() = 0;
                }
            }
        }

        Aoi::Gui::LinearColor color = 0x2B69FF00;
        color.A = (Aoi::Sin(Aoi::kPi * (float)(Aoi::Gui::GetTime() - state) / 0.5f) + 1.f) * 0.5f;

        float px3 = 3_px; float px1 = 1_px; float px5 = 5_px;
        if (Overlay::KeyListenerId() == id)
        {
            Aoi::Gui::DrawRect(bounds.Min - Aoi::Vector2(px3, px3), bounds.Max + Aoi::Vector2(px3, px3), { .FillColor = color.ToColor(), .Rounding = px5 });
            Aoi::Gui::DrawRect(bounds.Min - Aoi::Vector2(px1, px1), bounds.Max + Aoi::Vector2(px1, px1), { .FillColor = 0x181818FF, .Rounding = px5 });
        }
        Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = 0x282828FF, .Rounding = px5});
        Aoi::Gui::DrawString(Theme::MainFont(), keyName, bounds.Min + padding, fontH, {.Color = Theme::MainCol});

        Aoi::Gui::DrawString(Theme::IconsFont(), L"\uf11c", bounds.Max - Aoi::Vector2(8_px, 8_px), fontH, {.Color = Theme::DescColor});

        return changed;
    }

    bool Hotkey(size_t id, int& key, bool allowUnbind)
    {
        const float fontH = Theme::DescFontSize * Aoi::Gui::G.ScaleFactor;
        const Aoi::WStringView keyName = Aoi::Gui::GetKeyName(static_cast<Aoi::uint8>(key));
        const Aoi::Vector2 textSize = Aoi::Gui::CalcTextSize(Theme::MainFont(), keyName, fontH);
        return HotkeyImpl(id, key, allowUnbind, keyName, textSize);
    }

    bool HotkeyEx(size_t id, int& key, Aoi::WStringView label, Aoi::WStringView desc, bool allowUnbind)
    {
        const float fontH = Theme::DescFontSize * Aoi::Gui::G.ScaleFactor;
        const Aoi::Vector2 padding = {8_px, 4_px};
        const Aoi::WStringView keyName = Aoi::Gui::GetKeyName(static_cast<Aoi::uint8>(key));
        const Aoi::Vector2 textSize = Aoi::Gui::CalcTextSize(Theme::MainFont(), keyName, fontH);
        const Aoi::Vector2 btnSize = textSize + padding * 2.f;

        Aoi::Gui::BeginVertical();
        Aoi::Gui::BeginHorizontal();
        LabelAlignedByH(Theme::MainFont(), label, Aoi::Gui::Scale(Theme::MainFontSize), Theme::MainCol, btnSize.Y);
        Aoi::Gui::Space(Aoi::Gui::GetContentRegionAvail().X - btnSize.X);
        bool changed = HotkeyImpl(id, key, allowUnbind, keyName, textSize);
        Aoi::Gui::EndHorizontal();
        if (!desc.Empty())
            Label(Theme::DescFont(), desc, Aoi::Gui::Scale(Theme::DescFontSize), Theme::DescColor);
        Aoi::Gui::EndVertical();
        return changed;
    }

    bool Checkbox(size_t id, bool& val)
    {
        float size = Theme::CheckboxSize * Aoi::Gui::G.ScaleFactor;

        Aoi::Rect bounds;
        bounds.Min = Aoi::Gui::GetCursorPos();
        bounds.Max = bounds.Min + Aoi::Vector2(size, size);

        Aoi::Gui::PlaceItem(bounds.GetSize());
        if (!Aoi::Gui::IsItemVisible(bounds))
            return false;

        Aoi::Gui::Interact(id, bounds);

        if (Aoi::Gui::IsItemClicked(id))
            val = !val;

        if (Aoi::Gui::IsItemHovered(id))
            Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Hand);

        Aoi::Gui::DrawRect(bounds.Min, bounds.Max, {.FillColor = val ? Theme::ActiveColor : Theme::FrameColor, .Rounding = 5_px});
        return Aoi::Gui::IsItemClicked(id);
    }

    bool CheckboxEx(size_t id, bool& val, Aoi::WStringView text)
    {
        bool changed = false;
        Aoi::Gui::BeginHorizontal(5_px);
        {
            const float size = Theme::CheckboxSize * Aoi::Gui::G.ScaleFactor;
            const Aoi::Rect boxBounds = Aoi::Rect::FromPosSize(Aoi::Gui::GetCursorPos(), {size, size});
            Aoi::Gui::PlaceItem(boxBounds.GetSize());
            const bool boxVisible = Aoi::Gui::IsItemVisible(boxBounds);

            LabelAlignedByH(Theme::MainFont(), text, Theme::DescFontSize * Aoi::Gui::G.ScaleFactor, Aoi::Gui::Color(val ? 0xB0B0B0FF : 0x8D8D8DFF), size);

            const Aoi::Rect rowBounds = Aoi::Gui::GetLayoutBounds();
            if (Aoi::Gui::IsItemVisible(rowBounds))
            {
                Aoi::Gui::Interact(id, rowBounds);
                if (Aoi::Gui::IsItemClicked(id))
                {
                    val = !val;
                    changed = true;
                }
                if (Aoi::Gui::IsItemHovered(id))
                    Aoi::Gui::SetMouseIcon(Aoi::Gui::MouseIcon_Hand);
            }

            if (boxVisible)
                Aoi::Gui::DrawRect(boxBounds.Min, boxBounds.Max, {.FillColor = val ? Theme::ActiveColor : Theme::FrameColor, .Rounding = 5_px});
        }
        Aoi::Gui::EndHorizontal();

        return changed;
    }

    void HorizontalLine(float th, float w)
    {
        Aoi::Gui::HorizontalLine(th, Theme::SeparatorCol, w);
    }
}