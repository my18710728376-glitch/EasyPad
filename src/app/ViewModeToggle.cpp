#include "ViewModeToggle.h"

#include <algorithm>
#include <cmath>

#include "AppFonts.h"
#include "UiTheme.h"

#undef min
#undef max

namespace easypad
{
    namespace
    {
        void FillRoundedRect(ID2D1RenderTarget* renderTarget, const D2D1_RECT_F& rect, float radius,
            const ZufyUI::Color& color, Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>& brush)
        {
            if (color.a <= 0.001f)
            {
                return;
            }
            if (!brush)
            {
                renderTarget->CreateSolidColorBrush(color.ToD2D(), brush.GetAddressOf());
            }
            else
            {
                brush->SetColor(color.ToD2D());
            }
            if (brush)
            {
                renderTarget->FillRoundedRectangle(
                    D2D1::RoundedRect(rect, radius, radius), brush.Get());
            }
        }

        bool Approach(float& value, float target, float speed, float deltaTime)
        {
            if (std::fabs(target - value) < 0.0005f)
            {
                value = target;
                return false;
            }
            value += (target - value) * (1.0f - std::exp(-speed * deltaTime));
            if (std::fabs(target - value) < 0.002f)
            {
                value = target;
            }
            return true;
        }
    }

    ViewModeToggle::ViewModeToggle()
        : CaptionButton(CaptionButton::Kind::Pin)
    {
        SetButtonWidth(PreferredWidth);
        SetAccessibleName(L"编辑分屏预览切换");
        RefreshToolTip();
    }

    void ViewModeToggle::SetMode(int mode)
    {
        mode = std::clamp(mode, 0, 2);
        if (mode_ == mode)
        {
            return;
        }
        mode_ = mode;
        if (!UiMotionEnabled()) thumbProgress_ = mode_ * 0.5f;
        RefreshToolTip();
        RequestRepaint();
    }

    void ViewModeToggle::SetAvailable(bool available)
    {
        if (available_ == available)
        {
            return;
        }
        available_ = available;
        if (!available_)
        {
            hovered_ = false;
            pressed_ = false;
        }
        SetEnabled(available_);
        RefreshToolTip();
        RequestRepaint();
    }

    void ViewModeToggle::RefreshToolTip()
    {
        if (!available_)
        {
            SetToolTip(L"当前文档不支持预览");
        }
        else if (mode_ == 2)
        {
            SetToolTip(L"预览 · 切换到编辑或分屏");
        }
        else if (mode_ == 1)
        {
            SetToolTip(L"分屏 · 左侧编辑，右侧预览");
        }
        else
        {
            SetToolTip(L"编辑 · 切换到分屏或预览");
        }
        SetAccessibleDescription(GetToolTip());
    }

    int ViewModeToggle::SegmentFromX(float x) const
    {
        const ZufyUI::Rect rect = GetArrangedRect();
        if (rect.width <= 4.0f)
        {
            return mode_;
        }
        const float pillWidth = std::min(PreferredWidth, rect.width - 4.0f);
        const float pillLeft = rect.x + (rect.width - pillWidth) * 0.5f;
        const float innerPadding = 2.0f;
        const float segmentWidth = (pillWidth - innerPadding * 2.0f) / 3.0f;
        for (int i = 0; i < 3; ++i)
        {
            if (x < pillLeft + innerPadding + segmentWidth * static_cast<float>(i + 1))
            {
                return i;
            }
        }
        return 2;
    }

    void ViewModeToggle::UpdateAnimation(float deltaTime)
    {
        bool changed = false;
        changed |= Approach(hoverProgress_, (hovered_ && available_) ? 1.0f : 0.0f, 20.0f, deltaTime);
        changed |= Approach(pressProgress_, (pressed_ && available_) ? 1.0f : 0.0f, 28.0f, deltaTime);
        changed |= Approach(thumbProgress_, static_cast<float>(mode_) * 0.5f, 26.0f, deltaTime);
        if (changed)
        {
            RequestRepaint();
        }
    }

    bool ViewModeToggle::HasActiveAnimation() const
    {
        const float hoverTarget = (hovered_ && available_) ? 1.0f : 0.0f;
        const float pressTarget = (pressed_ && available_) ? 1.0f : 0.0f;
        const float thumbTarget = static_cast<float>(mode_) * 0.5f;
        return std::fabs(hoverProgress_ - hoverTarget) > 0.001f
            || std::fabs(pressProgress_ - pressTarget) > 0.001f
            || std::fabs(thumbProgress_ - thumbTarget) > 0.001f;
    }

    void ViewModeToggle::Draw(ID2D1RenderTarget* renderTarget)
    {
        if (!IsVisible() || renderTarget == nullptr)
        {
            return;
        }

        const ZufyUI::Rect rect = GetArrangedRect();
        if (rect.width <= 0.0f || rect.height <= 0.0f)
        {
            return;
        }

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::SurfaceAlt);
        const ZufyUI::Color hoverSurface = theme.Get(ZufyUI::ThemeRole::ControlHover);
        const ZufyUI::Color textOnAccent = theme.Get(ZufyUI::ThemeRole::TextOnAccent);

        const float pillWidth = std::min(PreferredWidth, rect.width - 4.0f);
        const float pillHeight = 28.0f;
        const float pillLeft = rect.x + (rect.width - pillWidth) * 0.5f;
        const float pillTop = rect.y + (rect.height - pillHeight) * 0.5f;
        // 中文字形的视觉重心略高于西文行盒中心，向下补偿 1 DIP 使基线与胶囊垂直居中
        constexpr float kTextOffsetY = 1.0f;
        const D2D1_RECT_F pill = D2D1::RectF(pillLeft, pillTop,
            pillLeft + pillWidth, pillTop + pillHeight);

        const float hoverWeight = available_ ? hoverProgress_ : 0.0f;
        ZufyUI::Color background = ZufyUI::Color::Lerp(surface, hoverSurface, hoverWeight * 0.6f);
        if (!available_)
        {
            background.a = 0.55f;
        }
        FillRoundedRect(renderTarget, pill, 8.0f, background, backgroundBrush_);

        const float innerPadding = 2.0f;
        const float segmentWidth = (pillWidth - innerPadding * 2.0f) / 3.0f;
        const float thumbOffset = segmentWidth * thumbProgress_ * 2.0f;
        const D2D1_RECT_F thumb = D2D1::RectF(
            pillLeft + innerPadding + thumbOffset,
            pillTop + innerPadding,
            pillLeft + innerPadding + thumbOffset + segmentWidth,
            pillTop + pillHeight - innerPadding);

        ZufyUI::Color thumbColor = accent;
        if (!available_)
        {
            thumbColor.a = 0.25f;
        }
        else
        {
            thumbColor = ZufyUI::Color::Lerp(accent, theme.Get(ZufyUI::ThemeRole::AccentPressed),
                pressProgress_ * 0.35f);
        }
        FillRoundedRect(renderTarget, thumb, 6.0f,
            thumbColor, thumbBrush_);

        ZufyUI::FontSpec fontSpec = fonts::make(12.0f);
        fontSpec.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        IDWriteTextFormat* format = ZufyUI::FontManager::Instance().GetFormat(fontSpec);
        if (format == nullptr)
        {
            return;
        }

        auto segmentColor = [this, secondary, textOnAccent](int index)
        {
            const float distance = std::fabs(thumbProgress_ * 2.0f - static_cast<float>(index));
            const float weight = std::clamp(1.0f - distance, 0.0f, 1.0f);
            return ZufyUI::Color::Lerp(secondary, textOnAccent, weight);
        };
        const wchar_t* labels[3] = { L"编辑", L"分屏", L"预览" };
        ZufyUI::Color colors[3] = { segmentColor(0), segmentColor(1), segmentColor(2) };
        if (!available_)
        {
            for (ZufyUI::Color& color : colors)
            {
                color.a = 0.42f;
            }
        }

        if (!textBrush_)
        {
            renderTarget->CreateSolidColorBrush(colors[0].ToD2D(), textBrush_.GetAddressOf());
        }
        for (int i = 0; i < 3; ++i)
        {
            auto layout = ZufyUI::FontManager::Instance().GetStyledLayout(
                labels[i], format, segmentWidth, pillHeight, true, 1, 1, 0.0f, 0);
            if (!textBrush_ || !layout)
            {
                continue;
            }
            textBrush_->SetColor(colors[i].ToD2D());
            const float left = pillLeft + innerPadding + segmentWidth * static_cast<float>(i);
            const bool showIcon = segmentWidth >= 62;
            if (showIcon)
            {
                const float x = left + segmentWidth * 0.5f - 15.0f;
                const float y = pillTop + pillHeight * 0.5f;
                const auto line = [&](float x1, float y1, float x2, float y2)
                {
                    renderTarget->DrawLine(D2D1::Point2F(x+x1, y+y1), D2D1::Point2F(x+x2, y+y2),
                        textBrush_.Get(), 1.2f);
                };
                if (i == 0)
                {
                    line(-5,-4,5,-4);
                    line(-5,0,5,0);
                    line(-5,4,1,4);
                }
                else if (i == 1)
                {
                    renderTarget->DrawRoundedRectangle(D2D1::RoundedRect(
                        D2D1::RectF(x-6, y-5, x+6, y+5), 1.5f, 1.5f), textBrush_.Get(), 1.2f);
                    line(0,-5,0,5);
                }
                else
                {
                    renderTarget->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x,y), 6.3f, 4.5f),
                        textBrush_.Get(), 1.2f);
                    renderTarget->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x,y), 2, 2), textBrush_.Get());
                }
            }
            renderTarget->DrawTextLayout(
                D2D1::Point2F(left + (showIcon ? 8.5f : 0.0f),
                    pillTop + kTextOffsetY),
                layout.Get(), textBrush_.Get());
        }
    }

    void ViewModeToggle::ReleaseDeviceResources()
    {
        backgroundBrush_.Reset();
        borderBrush_.Reset();
        thumbBrush_.Reset();
        textBrush_.Reset();
        CaptionButton::ReleaseDeviceResources();
    }

    void ViewModeToggle::OnMouseEnter()
    {
        if (!available_)
        {
            return;
        }
        hovered_ = true;
        pressed_ = false;
        RequestRepaint();
    }

    void ViewModeToggle::OnMouseLeave()
    {
        hovered_ = false;
        pressed_ = false;
        RequestRepaint();
    }

    void ViewModeToggle::OnMouseDown(float x, float)
    {
        if (!available_)
        {
            return;
        }
        pressed_ = true;
        pressMode_ = SegmentFromX(x);
        RequestRepaint();
    }

    void ViewModeToggle::OnMouseUp(float, float)
    {
        if (!pressed_)
        {
            return;
        }
        pressed_ = false;
        RequestRepaint();
        if (available_)
        {
            ModeSelected.Fire(pressMode_);
            Clicked.Fire();
        }
    }
}
