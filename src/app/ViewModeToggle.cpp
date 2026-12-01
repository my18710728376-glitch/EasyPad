#include "ViewModeToggle.h"

#include <algorithm>
#include <cmath>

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

        void DrawRoundedBorder(ID2D1RenderTarget* renderTarget, const D2D1_RECT_F& rect, float radius,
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
                renderTarget->DrawRoundedRectangle(
                    D2D1::RoundedRect(rect, radius, radius), brush.Get(), 1.0f);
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
        SetButtonWidth(96.0f);
        SetAccessibleName(L"编辑预览切换");
        RefreshToolTip();
    }

    void ViewModeToggle::SetPreviewMode(bool preview)
    {
        if (preview_ == preview)
        {
            return;
        }
        preview_ = preview;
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
        else if (preview_)
        {
            SetToolTip(L"预览状态，点击切换到编辑状态");
        }
        else
        {
            SetToolTip(L"编辑状态，点击切换到预览状态");
        }
        SetAccessibleDescription(GetToolTip());
    }

    void ViewModeToggle::UpdateAnimation(float deltaTime)
    {
        bool changed = false;
        changed |= Approach(hoverProgress_, (hovered_ && available_) ? 1.0f : 0.0f, 20.0f, deltaTime);
        changed |= Approach(pressProgress_, (pressed_ && available_) ? 1.0f : 0.0f, 28.0f, deltaTime);
        changed |= Approach(thumbProgress_, preview_ ? 1.0f : 0.0f, 15.0f, deltaTime);
        if (changed)
        {
            RequestRepaint();
        }
    }

    bool ViewModeToggle::HasActiveAnimation() const
    {
        const float hoverTarget = (hovered_ && available_) ? 1.0f : 0.0f;
        const float pressTarget = (pressed_ && available_) ? 1.0f : 0.0f;
        const float thumbTarget = preview_ ? 1.0f : 0.0f;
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
        const ZufyUI::Color border = theme.Get(ZufyUI::ThemeRole::Border);
        const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::SurfaceAlt);
        const ZufyUI::Color hoverSurface = theme.Get(ZufyUI::ThemeRole::ControlHover);

        const float pillWidth = std::min(92.0f, rect.width - 4.0f);
        const float pillHeight = 24.0f;
        const float pillLeft = rect.x + (rect.width - pillWidth) * 0.5f;
        const float pillTop = rect.y + (rect.height - pillHeight) * 0.5f;
        // 中文字形的视觉重心略高于西文行盒中心，向下补偿 1 DIP 使基线与胶囊垂直居中
        constexpr float kTextOffsetY = 1.0f;
        const D2D1_RECT_F pill = D2D1::RectF(pillLeft, pillTop,
            pillLeft + pillWidth, pillTop + pillHeight);

        const float hoverWeight = available_ ? hoverProgress_ : 0.0f;
        ZufyUI::Color background = ZufyUI::Color::Lerp(surface, hoverSurface, hoverWeight);
        if (!available_)
        {
            background.a = 0.55f;
        }
        FillRoundedRect(renderTarget, pill, pillHeight * 0.5f, background, backgroundBrush_);

        ZufyUI::Color borderColor = border;
        if (!available_)
        {
            borderColor.a = 0.45f;
        }
        DrawRoundedBorder(renderTarget, pill, pillHeight * 0.5f, borderColor, borderBrush_);

        const float innerPadding = 2.0f;
        const float segmentWidth = (pillWidth - innerPadding * 2.0f) * 0.5f;
        const D2D1_RECT_F thumb = D2D1::RectF(
            pillLeft + innerPadding + segmentWidth * thumbProgress_,
            pillTop + innerPadding,
            pillLeft + innerPadding + segmentWidth * (thumbProgress_ + 1.0f),
            pillTop + pillHeight - innerPadding);

        ZufyUI::Color thumbColor = accent;
        thumbColor.a = available_ ? (0.22f + pressProgress_ * 0.06f) : 0.06f;
        FillRoundedRect(renderTarget, thumb, (pillHeight - innerPadding * 2.0f) * 0.5f,
            thumbColor, thumbBrush_);

        ZufyUI::FontSpec fontSpec;
        fontSpec.familyName = L"Microsoft YaHei UI";
        fontSpec.size = 11.0f;
        fontSpec.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        IDWriteTextFormat* format = ZufyUI::FontManager::Instance().GetFormat(fontSpec);
        if (format == nullptr)
        {
            return;
        }

        ZufyUI::Color editColor = ZufyUI::Color::Lerp(secondary, accent, 1.0f - thumbProgress_);
        ZufyUI::Color previewColor = ZufyUI::Color::Lerp(secondary, accent, thumbProgress_);
        if (!available_)
        {
            editColor.a = 0.42f;
            previewColor.a = 0.42f;
        }

        auto editLayout = ZufyUI::FontManager::Instance().GetStyledLayout(
            L"编辑", format, segmentWidth, pillHeight, true, 1, 1, 0.0f, 0);
        auto previewLayout = ZufyUI::FontManager::Instance().GetStyledLayout(
            L"预览", format, segmentWidth, pillHeight, true, 1, 1, 0.0f, 0);

        if (!textBrush_)
        {
            renderTarget->CreateSolidColorBrush(editColor.ToD2D(), textBrush_.GetAddressOf());
        }
        else
        {
            textBrush_->SetColor(editColor.ToD2D());
        }
        if (textBrush_ && editLayout)
        {
            renderTarget->DrawTextLayout(
                D2D1::Point2F(pillLeft + innerPadding, pillTop + kTextOffsetY),
                editLayout.Get(), textBrush_.Get());
        }

        if (textBrush_)
        {
            textBrush_->SetColor(previewColor.ToD2D());
        }
        if (textBrush_ && previewLayout)
        {
            renderTarget->DrawTextLayout(
                D2D1::Point2F(pillLeft + innerPadding + segmentWidth, pillTop + kTextOffsetY),
                previewLayout.Get(), textBrush_.Get());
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

    void ViewModeToggle::OnMouseDown(float, float)
    {
        if (!available_)
        {
            return;
        }
        pressed_ = true;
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
            Clicked.Fire();
        }
    }
}
