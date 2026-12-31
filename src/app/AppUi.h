#pragma once

#include "App.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <commdlg.h>
#include <shellapi.h>
#include <winhttp.h>

#include "Scintilla.h"

#include "core/DocumentIO.h"
#include "core/ExtensionRegistry.h"
#include "core/HtmlExport.h"
#include "core/ObservationMetrics.h"
#include "core/InstanceIpc.h"
#include "core/JsonService.h"
#include "core/MarkdownAssets.h"
#include "core/MarkdownInsertService.h"
#include "core/MarkdownPreview.h"
#include "core/MathFormula.h"
#include "core/MermaidFlowchart.h"
#include "core/MermaidSequence.h"
#include "core/MermaidValidation.h"
#include "core/ScrollSync.h"
#include "core/SessionStore.h"
#include "core/SyntaxHighlight.h"
#include "core/TabReorder.h"
#include "core/TextUtils.h"
#include "core/YamlService.h"

#include "AppFonts.h"
#include "MathTypesetter.h"
#include "MermaidDiagramRenderer.h"
#include "PrintService.h"
#include "SingleInstance.h"
#include "DiffWindow.h"
#include "OutlineToggleStyle.h"
#include "WorkspaceStyle.h"
#include "PreviewTableStyle.h"
#include "UiDialogs.h"
#include "UiMessageBox.h"

#undef min
#undef max

namespace easypad
{
    /** @brief 左侧历史文件侧边栏展开宽度（收起时完全隐藏）与历史记录上限。 */
    constexpr float kRecentSidebarExpandedWidth = 200.0f;
    constexpr std::size_t kRecentFilesMax = 30;

    /** @brief Markdown 预览 Ctrl+滚轮字号缩放参数：默认 17px，范围 12–32px，每格 1px。 */
    constexpr float kPreviewFontSizeDefault = 17.0f;
    constexpr float kPreviewFontSizeMin = 12.0f;
    constexpr float kPreviewFontSizeMax = 32.0f;
    constexpr float kPreviewFontSizeStep = 1.0f;

    /**
     * @brief 大纲展开/折叠按钮：自绘圆角底、箭头/文字，悬浮采用 VS Code 风格中性浅底。
     * @details 悬浮意图延迟 40ms（低于 100ms 上限）后以 120ms 缓出进入悬浮态；
     *          不描边、不缩放、不改变箭头线宽，按下仅略微加深底色；激活态保留淡强调色底。
     */
    class OutlineToggleButton final : public ZufyUI::UIElement
    {
    public:
        ZufyUI::ZSignal<> Clicked;

        OutlineToggleButton(float width, float height, bool expanded, const std::wstring& text,
            float fontSize)
            : expanded_(expanded), text_(text), fontSize_(fontSize)
        {
            SetWidth(width);
            SetHeight(height);
            Animations().Add(&hover_);
            Animations().Add(&press_);
            Animations().Add(&arrow_);
            Animations().Add(&currentAnim_);
            hover_.Snap(0.0f);
            press_.Snap(0.0f);
            arrow_.Snap(expanded ? 1.0f : 0.0f);
            currentAnim_.Snap(0.0f);
        }

        void SetText(const std::wstring& text)
        {
            if (text_ == text)
            {
                return;
            }
            text_ = text;
            RequestRepaint();
        }
        std::wstring GetText() const { return text_; }

        void SetExpanded(bool expanded)
        {
            if (expanded_ == expanded)
            {
                return;
            }
            expanded_ = expanded;
            arrow_.To(expanded ? 1.0f : 0.0f, OutlineToggleTiming::kArrowDuration,
                ZufyUI::Easing::EaseOut);
            RequestRepaint();
        }

        /** @brief 标记是否为当前章节 / 当前激活面板（底色与前景平滑过渡到强调色）。 */
        void SetCurrent(bool current)
        {
            if (current_ == current)
            {
                return;
            }
            current_ = current;
            currentAnim_.To(current ? 1.0f : 0.0f, OutlineToggleTiming::kHoverDuration,
                ZufyUI::Easing::EaseOut);
            RequestRepaint();
        }

        ZufyUI::AccessibleRole DefaultAccessibleRole() const override
        {
            return ZufyUI::AccessibleRole::Button;
        }
        std::wstring DefaultAccessibleName() const override
        {
            return text_.empty() ? (expanded_ ? L"折叠" : L"展开") : text_;
        }
        std::wstring_view GetStyleControlType() const override { return L"Button"; }
        void AccessibilityInvoke() override { Clicked(); }

        ZufyUI::Size MeasureOverride(const ZufyUI::Size& availableSize) override
        {
            float width = GetWidth();
            if (GetFillWidth() && availableSize.width != FLT_MAX && availableSize.width > 0.0f)
            {
                width = availableSize.width;
            }
            if (width <= 0.0f)
            {
                width = (availableSize.width > 0.0f && availableSize.width != FLT_MAX)
                    ? availableSize.width : 60.0f;
            }
            return ZufyUI::Size(width, GetHeight() > 0.0f ? GetHeight() : 24.0f);
        }

        /** @brief 自绘动画元素不走离屏缓存：缓存上下文带平移变换，会干扰缩放/旋转中心。 */
        bool UseCache() const override { return false; }

        void ReleaseDeviceResources() override
        {
            brush_.Reset();
            ZufyUI::UIElement::ReleaseDeviceResources();
        }

        void OnMouseEnter() override
        {
            if (!IsEffectivelyEnabled())
            {
                return;
            }
            hovered_ = true;
            hoverPending_ = true;
            hoverDelayElapsed_ = 0.0f;
            RequestRepaint();
        }

        void OnMouseLeave() override
        {
            hovered_ = false;
            hoverPending_ = false;
            pressed_ = false;
            hover_.To(0.0f, OutlineToggleTiming::kReleaseDuration, ZufyUI::Easing::EaseOut);
            press_.To(0.0f, OutlineToggleTiming::kReleaseDuration, ZufyUI::Easing::EaseOut);
            RequestRepaint();
        }

        void OnMouseDown(float, float) override
        {
            if (!IsEffectivelyEnabled())
            {
                return;
            }
            pressed_ = true;
            hoverPending_ = false;
            hover_.To(1.0f, OutlineToggleTiming::kHoverDuration, ZufyUI::Easing::EaseOut);
            press_.To(1.0f, OutlineToggleTiming::kPressDuration, ZufyUI::Easing::EaseOut);
            RequestRepaint();
        }

        void OnMouseUp(float x, float y) override
        {
            const bool wasPressed = pressed_;
            pressed_ = false;
            press_.To(0.0f, OutlineToggleTiming::kReleaseDuration, ZufyUI::Easing::EaseOut);
            const bool inside = GetArrangedRect().Contains(x, y);
            if (inside)
            {
                hovered_ = true;
            }
            if (wasPressed && inside)
            {
                auto life = lifetime_;
                Clicked();
                if (!life->alive.load(std::memory_order_acquire))
                {
                    return;   // 点击回调重建大纲行后本元素已销毁
                }
            }
            RequestRepaint();
        }

        void OnPointerCancel() override
        {
            pressed_ = false;
            hoverPending_ = false;
            hover_.To(0.0f, OutlineToggleTiming::kReleaseDuration, ZufyUI::Easing::EaseOut);
            press_.To(0.0f, OutlineToggleTiming::kReleaseDuration, ZufyUI::Easing::EaseOut);
            RequestRepaint();
        }

        void UpdateAnimation(float deltaTime) override
        {
            if (hoverPending_)
            {
                if (!visible_ || !IsEffectivelyEnabled())
                {
                    hoverPending_ = false;
                }
                else
                {
                    hoverDelayElapsed_ += deltaTime;
                    if (hoverDelayElapsed_ >= OutlineToggleTiming::kHoverDelay)
                    {
                        hoverPending_ = false;
                        hover_.To(1.0f, OutlineToggleTiming::kHoverDuration,
                            ZufyUI::Easing::EaseOut);
                    }
                }
            }
            ZufyUI::UIElement::UpdateAnimation(deltaTime);
        }

        bool HasActiveAnimation() const override
        {
            return hoverPending_ || ZufyUI::UIElement::HasActiveAnimation();
        }

        void Draw(ID2D1RenderTarget* rt) override
        {
            if (!visible_ || rt == nullptr)
            {
                return;
            }
            const ZufyUI::Rect rect = GetArrangedRect();
            if (rect.width <= 0.0f || rect.height <= 0.0f)
            {
                return;
            }

            const float hover = std::clamp(hover_.Value(), 0.0f, 1.0f);
            const float press = std::clamp(press_.Value(), 0.0f, 1.0f);
            const float current = std::clamp(currentAnim_.Value(), 0.0f, 1.0f);
            const OutlineToggleVisual visual = ComputeOutlineToggleVisual(hover, press, current);
            const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
            const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
            const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
            const ZufyUI::Color text = theme.Get(ZufyUI::ThemeRole::Text);

            const float cx = rect.x + rect.width * 0.5f;
            const float cy = rect.y + rect.height * 0.5f;

            // VS Code 风格：悬浮 / 按下为中性灰圆角浅底，激活态混入强调色；无描边、无缩放。
            // 箭头按钮使用与箭头等宽高的居中方形底（twistie），文字按钮铺满圆角按钮。
            const float minSide = std::min(rect.width, rect.height);
            const float radius = minSide * 0.28f;
            const D2D1_ROUNDED_RECT box = text_.empty()
                ? D2D1::RoundedRect(D2D1::RectF(cx - minSide * 0.5f, cy - minSide * 0.5f,
                    cx + minSide * 0.5f, cy + minSide * 0.5f), radius, radius)
                : D2D1::RoundedRect(rect.ToD2D(), radius, radius);
            if (visual.fillAlpha > 0.002f)
            {
                const float mixT = visual.accentMix;
                SetBrushColor(rt, ZufyUI::Color(
                    text.r + (accent.r - text.r) * mixT,
                    text.g + (accent.g - text.g) * mixT,
                    text.b + (accent.b - text.b) * mixT,
                    visual.fillAlpha));
                if (brush_)
                {
                    rt->FillRoundedRectangle(box, brush_.Get());
                }
            }

            // 前景色：常态次要文字色，悬浮略微提亮；激活态过渡到强调色。
            const ZufyUI::Color baseColor(
                secondary.r + (text.r - secondary.r) * hover,
                secondary.g + (text.g - secondary.g) * hover,
                secondary.b + (text.b - secondary.b) * hover,
                1.0f);
            const float textT = visual.textBlend;
            const ZufyUI::Color textColor(
                baseColor.r + (accent.r - baseColor.r) * textT,
                baseColor.g + (accent.g - baseColor.g) * textT,
                baseColor.b + (accent.b - baseColor.b) * textT,
                1.0f);

            if (text_.empty())
            {
                // 箭头：收起时指向右、展开时指向下，旋转 90°；线宽保持恒定。
                const float angle = 90.0f * std::clamp(arrow_.Value(), 0.0f, 1.0f);
                D2D1::Matrix3x2F oldTransform;
                rt->GetTransform(&oldTransform);
                rt->SetTransform(oldTransform
                    * D2D1::Matrix3x2F::Rotation(angle, D2D1::Point2F(cx, cy)));
                SetBrushColor(rt, textColor);
                if (brush_)
                {
                    const float half = std::min(rect.width, rect.height) * 0.22f;
                    const float stroke = visual.strokeWidth;
                    const D2D1_POINT_2F top = D2D1::Point2F(cx - half * 0.55f, cy - half);
                    const D2D1_POINT_2F tip = D2D1::Point2F(cx + half * 0.55f, cy);
                    const D2D1_POINT_2F bottom = D2D1::Point2F(cx - half * 0.55f, cy + half);
                    rt->DrawLine(top, tip, brush_.Get(), stroke);
                    rt->DrawLine(tip, bottom, brush_.Get(), stroke);
                }
                rt->SetTransform(oldTransform);
            }
            else
            {
                DrawCenteredText(rt, rect, textColor);
            }
        }

    private:
        void SetBrushColor(ID2D1RenderTarget* rt, const ZufyUI::Color& color)
        {
            if (!brush_)
            {
                rt->CreateSolidColorBrush(color.ToD2D(), brush_.GetAddressOf());
            }
            else
            {
                brush_->SetColor(color.ToD2D());
            }
        }

        void DrawCenteredText(ID2D1RenderTarget* rt, const ZufyUI::Rect& rect,
            const ZufyUI::Color& color)
        {
            ZufyUI::FontSpec spec;
            spec.familyName = fonts::family(fonts::Role::UI);
            spec.size = fontSize_;
            ZufyUI::FontManager& manager = ZufyUI::FontManager::Instance();
            IDWriteTextFormat* format = manager.GetFormat(spec);
            IDWriteFactory* factory = manager.GetFactory();
            if (format == nullptr || factory == nullptr)
            {
                return;
            }
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(text_.c_str(),
                static_cast<UINT32>(text_.size()), format, rect.width, rect.height,
                layout.GetAddressOf())) || !layout)
            {
                return;
            }
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            const float x = rect.x + (rect.width - metrics.width) * 0.5f;
            const float y = rect.y + (rect.height - metrics.height) * 0.5f;
            SetBrushColor(rt, color);
            if (brush_)
            {
                rt->DrawTextLayout(D2D1::Point2F(ZufyUI::Snap(x), ZufyUI::Snap(y)),
                    layout.Get(), brush_.Get());
            }
        }

        bool expanded_ = false;
        bool current_ = false;
        std::wstring text_;
        float fontSize_ = 11.0f;
        bool hovered_ = false;
        bool hoverPending_ = false;
        float hoverDelayElapsed_ = 0.0f;
        bool pressed_ = false;
        ZufyUI::FloatAnimation hover_;
        ZufyUI::FloatAnimation press_;
        ZufyUI::FloatAnimation arrow_;
        ZufyUI::FloatAnimation currentAnim_;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    };

    /**
     * @brief 侧边栏面板宿主：在同一展示区域内切换大纲 / 函数列表，切换时带轻微滑入过渡。
     * @details 只切换子面板可见性并用绘制变换做 10px 滑入，不改变布局尺寸、不重建面板。
     */
    class SidebarPanelHost final : public ZufyUI::ColumnBox
    {
    public:
        SidebarPanelHost()
        {
            SetSpacing(0.0f);
            SetFillWidth(true);
            SetVerticalStretchWeight(1.0f);
            Animations().Add(&slide_);
            slide_.Snap(1.0f);
        }

        void AddPanel(const std::shared_ptr<ZufyUI::UIElement>& panel)
        {
            panels_.push_back(panel);
            AddChild(panel);
            if (panel)
            {
                panel->SetVisible(false);
            }
        }

        void SwitchTo(int panelIndex, bool animate)
        {
            activeIndex_ = panelIndex;
            for (std::size_t i = 0; i < panels_.size(); ++i)
            {
                if (panels_[i])
                {
                    panels_[i]->SetVisible(static_cast<int>(i) == panelIndex);
                }
            }
            if (animate)
            {
                slide_.Snap(0.0f);
                slide_.To(1.0f, 0.14f, ZufyUI::Easing::EaseOut);
            }
            else
            {
                slide_.Snap(1.0f);
            }
            InvalidateLayout();
            RequestRepaint();
        }

        int ActiveIndex() const { return activeIndex_; }

        ZufyUI::UIElement* HitTest(float x, float y) override
        {
            // ColumnBox 会先遍历子控件，隐藏面板中的旧行仍可能命中。
            if (!IsVisible()) return nullptr;
            if (activeIndex_ >= 0 && activeIndex_ < static_cast<int>(panels_.size()))
            {
                const auto& panel = panels_[static_cast<std::size_t>(activeIndex_)];
                if (panel && panel->IsVisible())
                {
                    if (auto* hit = panel->HitTest(x, y)) return hit;
                }
            }
            return ZufyUI::UIElement::HitTest(x, y);
        }

        D2D1::Matrix3x2F GetChildRenderTransform(ZufyUI::UIElement* child) const override
        {
            if (activeIndex_ < 0 || activeIndex_ >= static_cast<int>(panels_.size())
                || panels_[static_cast<std::size_t>(activeIndex_)].get() != child)
            {
                return D2D1::Matrix3x2F::Identity();
            }
            const float t = slide_.Value();
            if (t >= 0.999f)
            {
                return D2D1::Matrix3x2F::Identity();
            }
            // 新面板从右侧 10px 滑入；只影响绘制，不改变布局尺寸。
            return D2D1::Matrix3x2F::Translation((1.0f - t) * 10.0f, 0.0f);
        }

        void UpdateAnimation(float deltaTime) override
        {
            // Layout 基类只推进子元素动画，这里同时推进宿主自身的滑入动画。
            ZufyUI::UIElement::UpdateAnimation(deltaTime);
            ZufyUI::ColumnBox::UpdateAnimation(deltaTime);
        }

        bool HasActiveAnimation() const override
        {
            return ZufyUI::UIElement::HasActiveAnimation()
                || ZufyUI::ColumnBox::HasActiveAnimation();
        }

    private:
        std::vector<std::shared_ptr<ZufyUI::UIElement>> panels_;
        int activeIndex_ = -1;
        ZufyUI::FloatAnimation slide_;
    };

    /** @brief 工具栏侧边栏显隐入口图标：右侧停靠面板轮廓；侧边栏可见时以强调色高亮。 */
    class SidebarToggleIcon final : public ZufyUI::UIElement
    {
    public:
        explicit SidebarToggleIcon(bool left = false) : left_(left)
        {
            SetWidth(16.0f);
            SetHeight(16.0f);
        }

        void SetActive(bool active)
        {
            if (active_ == active)
            {
                return;
            }
            active_ = active;
            RequestRepaint();
        }

        ZufyUI::Size MeasureOverride(const ZufyUI::Size&) override
        {
            return ZufyUI::Size(GetWidth() > 0.0f ? GetWidth() : 16.0f,
                GetHeight() > 0.0f ? GetHeight() : 16.0f);
        }

        void ArrangeOverride(const ZufyUI::Rect& finalRect) override
        {
            const float width = std::min(GetWidth() > 0.0f ? GetWidth() : 16.0f,
                finalRect.width);
            const float height = std::min(GetHeight() > 0.0f ? GetHeight() : 16.0f,
                finalRect.height);
            ZufyUI::UIElement::ArrangeOverride(ZufyUI::Rect(
                finalRect.x + (finalRect.width - width) * 0.5f,
                finalRect.y + (finalRect.height - height) * 0.5f,
                width, height));
        }

        void Draw(ID2D1RenderTarget* rt) override
        {
            if (!visible_ || rt == nullptr)
            {
                return;
            }
            const ZufyUI::Rect rect = GetArrangedRect();
            if (rect.width <= 0.0f || rect.height <= 0.0f)
            {
                return;
            }
            ZufyUI::Color color = active_
                ? ZufyUI::ThemeManager::AppTheme().Get(ZufyUI::ThemeRole::Accent)
                : ZufyUI::ThemeManager::AppTheme().Get(ZufyUI::ThemeRole::TextSecondary);
            if (!IsEffectivelyEnabled())
            {
                color.a *= 0.4f;
            }
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (FAILED(rt->CreateSolidColorBrush(color.ToD2D(), brush.GetAddressOf())) || !brush)
            {
                return;
            }
            const float left = rect.x + 2.0f;
            const float top = rect.y + 2.5f;
            const float right = rect.x + rect.width - 2.0f;
            const float bottom = rect.y + rect.height - 2.5f;
            // 外框：圆角矩形。
            rt->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(left, top, right, bottom), 2.2f, 2.2f),
                brush.Get(), 1.2f);
            // 面板分隔线与列表短横线：右侧栏在右边，左侧栏镜像到左边。
            const float splitX = left_ ? left + 4.6f : right - 4.6f;
            rt->DrawLine(D2D1::Point2F(splitX, top + 0.9f),
                D2D1::Point2F(splitX, bottom - 0.9f), brush.Get(), 1.2f);
            const float lineLeft = left_ ? left + 1.4f : splitX + 1.4f;
            const float lineRight = left_ ? splitX - 1.4f : right - 1.4f;
            rt->DrawLine(D2D1::Point2F(lineLeft, top + 4.4f),
                D2D1::Point2F(lineRight, top + 4.4f), brush.Get(), 1.0f);
            rt->DrawLine(D2D1::Point2F(lineLeft, top + 7.2f),
                D2D1::Point2F(lineRight, top + 7.2f), brush.Get(), 1.0f);
        }

    private:
        bool active_ = false;
        bool left_ = false;
    };

    /**
     * @brief VS Code 大纲风格符号行：缩进 + 折叠箭头 + 类型图标 + 单行名称，整行悬浮底色。
     * @details 缩进 10px/层；函数 / 方法 / 类使用不同图标与颜色；悬浮为轻量中性底，
     *          悬停在折叠箭头上时再叠加 VS Code 风格圆角浅底并提亮箭头，当前符号使用强调色底纹。
     */
    class SymbolRowElement final : public ZufyUI::UIElement
    {
    public:
        ZufyUI::ZSignal<> Activated;
        ZufyUI::ZSignal<> Toggled;

        SymbolRowElement(int entryIndex, FunctionKind kind, int depth, bool hasChildren,
            bool expanded, const std::wstring& name)
            : entryIndex_(entryIndex), kind_(kind), depth_(depth), hasChildren_(hasChildren),
              expanded_(expanded), name_(name)
        {
            SetHeight(kRowHeight);
            SetFillWidth(true);
            Animations().Add(&hover_);
            Animations().Add(&press_);
            Animations().Add(&currentAnim_);
            Animations().Add(&chevron_);
            hover_.Snap(0.0f);
            press_.Snap(0.0f);
            currentAnim_.Snap(0.0f);
            chevron_.Snap(expanded ? 1.0f : 0.0f);
        }

        int EntryIndex() const { return entryIndex_; }

        void SetCurrent(bool current)
        {
            if (current_ == current)
            {
                return;
            }
            current_ = current;
            currentAnim_.To(current ? 1.0f : 0.0f, 0.12f, ZufyUI::Easing::EaseOut);
            RequestRepaint();
        }

        ZufyUI::AccessibleRole DefaultAccessibleRole() const override
        {
            return ZufyUI::AccessibleRole::TreeItem;
        }
        std::wstring DefaultAccessibleName() const override { return name_; }
        std::wstring_view GetStyleControlType() const override { return L"TreeItem"; }
        void AccessibilityInvoke() override { Activated(); }

        ZufyUI::Size MeasureOverride(const ZufyUI::Size& availableSize) override
        {
            float width = GetWidth();
            if (GetFillWidth() && availableSize.width != FLT_MAX && availableSize.width > 0.0f)
            {
                width = availableSize.width;
            }
            if (width <= 0.0f)
            {
                width = (availableSize.width > 0.0f && availableSize.width != FLT_MAX)
                    ? availableSize.width : 120.0f;
            }
            return ZufyUI::Size(width, kRowHeight);
        }

        /** @brief 自绘动画行不走离屏缓存，保证悬浮底色与图标即时刷新。 */
        bool UseCache() const override { return false; }

        void ReleaseDeviceResources() override
        {
            brush_.Reset();
            ZufyUI::UIElement::ReleaseDeviceResources();
        }

        void OnMouseEnter() override
        {
            if (!IsEffectivelyEnabled())
            {
                return;
            }
            hovered_ = true;
            hoverPending_ = true;
            hoverDelayElapsed_ = 0.0f;
            RequestRepaint();
        }

        void OnMouseLeave() override
        {
            hovered_ = false;
            hoverPending_ = false;
            pressed_ = false;
            chevronPressed_ = false;
            chevronHovered_ = false;
            hover_.To(0.0f, kReleaseDuration, ZufyUI::Easing::EaseOut);
            press_.To(0.0f, kReleaseDuration, ZufyUI::Easing::EaseOut);
            RequestRepaint();
        }

        void OnMouseMove(float x, float) override
        {
            const bool overChevron = hasChildren_ && IsChevronHit(x);
            if (overChevron != chevronHovered_)
            {
                chevronHovered_ = overChevron;
                RequestRepaint();
            }
        }

        void OnMouseDown(float x, float) override
        {
            if (!IsEffectivelyEnabled())
            {
                return;
            }
            pressed_ = true;
            chevronPressed_ = hasChildren_ && IsChevronHit(x);
            hoverPending_ = false;
            hover_.To(1.0f, kHoverDuration, ZufyUI::Easing::EaseOut);
            press_.To(1.0f, kPressDuration, ZufyUI::Easing::EaseOut);
            RequestRepaint();
        }

        void OnMouseUp(float x, float y) override
        {
            const bool wasPressed = pressed_;
            const bool onChevron = chevronPressed_;
            pressed_ = false;
            chevronPressed_ = false;
            press_.To(0.0f, kReleaseDuration, ZufyUI::Easing::EaseOut);
            const bool inside = GetArrangedRect().Contains(x, y);
            if (inside)
            {
                hovered_ = true;
            }
            if (wasPressed && inside)
            {
                auto life = lifetime_;
                if (onChevron)
                {
                    Toggled();
                }
                else
                {
                    Activated();
                }
                if (!life->alive.load(std::memory_order_acquire))
                {
                    return;   // 回调重建列表后本元素已销毁
                }
            }
            RequestRepaint();
        }

        void OnPointerCancel() override
        {
            pressed_ = false;
            chevronPressed_ = false;
            chevronHovered_ = false;
            hoverPending_ = false;
            hover_.To(0.0f, kReleaseDuration, ZufyUI::Easing::EaseOut);
            press_.To(0.0f, kReleaseDuration, ZufyUI::Easing::EaseOut);
            RequestRepaint();
        }

        void UpdateAnimation(float deltaTime) override
        {
            if (hoverPending_)
            {
                if (!visible_ || !IsEffectivelyEnabled())
                {
                    hoverPending_ = false;
                }
                else
                {
                    hoverDelayElapsed_ += deltaTime;
                    if (hoverDelayElapsed_ >= kHoverDelay)
                    {
                        hoverPending_ = false;
                        hover_.To(1.0f, kHoverDuration, ZufyUI::Easing::EaseOut);
                    }
                }
            }
            ZufyUI::UIElement::UpdateAnimation(deltaTime);
        }

        bool HasActiveAnimation() const override
        {
            return hoverPending_ || ZufyUI::UIElement::HasActiveAnimation();
        }

        void Draw(ID2D1RenderTarget* rt) override
        {
            if (!visible_ || rt == nullptr)
            {
                return;
            }
            const ZufyUI::Rect rect = GetArrangedRect();
            if (rect.width <= 0.0f || rect.height <= 0.0f)
            {
                return;
            }

            const float hover = std::clamp(hover_.Value(), 0.0f, 1.0f);
            const float press = std::clamp(press_.Value(), 0.0f, 1.0f);
            const float current = std::clamp(currentAnim_.Value(), 0.0f, 1.0f);
            const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
            const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
            const ZufyUI::Color text = theme.Get(ZufyUI::ThemeRole::Text);
            const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
            const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);

            auto mix = [](const ZufyUI::Color& a, const ZufyUI::Color& b, float t)
            {
                return ZufyUI::Color::Lerp(a, b, t);
            };
            const ZufyUI::Color transparent(0.0f, 0.0f, 0.0f, 0.0f);
            // 当前符号：强调色底纹；悬浮：VS Code 列表风格轻量中性底；按下：略深。
            const ZufyUI::Color baseFill = mix(transparent, mix(surface, accent, 0.16f), current);
            const ZufyUI::Color hoverFill = mix(mix(surface, text, 0.10f),
                mix(surface, accent, 0.24f), current);
            const ZufyUI::Color pressFill = mix(mix(surface, text, 0.16f),
                mix(surface, accent, 0.32f), current);
            ZufyUI::Color fill = mix(baseFill, hoverFill, hover);
            fill = mix(fill, pressFill, press);
            if (fill.a > 0.002f)
            {
                SetBrushColor(rt, fill);
                if (brush_)
                {
                    const D2D1_ROUNDED_RECT box = D2D1::RoundedRect(
                        D2D1::RectF(rect.x + 1.0f, rect.y + 1.0f, rect.x + rect.width - 1.0f,
                            rect.y + rect.height - 1.0f),
                        4.0f, 4.0f);
                    rt->FillRoundedRectangle(box, brush_.Get());
                }
            }

            const float cy = rect.y + rect.height * 0.5f;
            float contentX = rect.x + kLeftPad + static_cast<float>(depth_) * kIndentPerDepth;

            // 折叠箭头（所有行保留相同宽度，保证图标列对齐）。
            if (hasChildren_)
            {
                const float chevronCenterX = contentX + kChevronSlot * 0.5f;
                if (chevronHovered_)
                {
                    // VS Code 风格：鼠标单独悬停在箭头上时叠加中性圆角浅底。
                    SetBrushColor(rt, ZufyUI::Color(text.r, text.g, text.b, 0.16f));
                    if (brush_)
                    {
                        const float half = kChevronSlot * 0.5f + 1.0f;
                        rt->FillRoundedRectangle(D2D1::RoundedRect(
                            D2D1::RectF(chevronCenterX - half, cy - half,
                                chevronCenterX + half, cy + half), 4.0f, 4.0f),
                            brush_.Get());
                    }
                }
                const float angle = 90.0f * std::clamp(chevron_.Value(), 0.0f, 1.0f);
                D2D1::Matrix3x2F oldTransform;
                rt->GetTransform(&oldTransform);
                rt->SetTransform(oldTransform * D2D1::Matrix3x2F::Rotation(angle,
                    D2D1::Point2F(chevronCenterX, cy)));
                SetBrushColor(rt, mix(secondary, text, chevronHovered_ ? 1.0f : hover));
                if (brush_)
                {
                    const float half = 3.0f;
                    const D2D1_POINT_2F top = D2D1::Point2F(chevronCenterX - 1.4f, cy - half);
                    const D2D1_POINT_2F tip = D2D1::Point2F(chevronCenterX + 1.6f, cy);
                    const D2D1_POINT_2F bottom = D2D1::Point2F(chevronCenterX - 1.4f, cy + half);
                    rt->DrawLine(top, tip, brush_.Get(), 1.3f);
                    rt->DrawLine(tip, bottom, brush_.Get(), 1.3f);
                }
                rt->SetTransform(oldTransform);
            }
            contentX += kChevronSlot;

            const auto iconColor = theme.Get(kind_ == FunctionKind::CLASS
                ? ZufyUI::ThemeRole::Warning : ZufyUI::ThemeRole::Accent);
            DrawIcon(rt, contentX + kIconSize * 0.5f, cy, iconColor);
            contentX += kIconSize + 6.0f;

            // 名称（单行省略，不改变层级与排版）。
            const ZufyUI::Rect textRect(contentX, rect.y,
                std::max(0.0f, rect.x + rect.width - 4.0f - contentX), rect.height);
            DrawNameText(rt, textRect, text);
        }

    private:
        bool IsChevronHit(float x) const
        {
            const ZufyUI::Rect rect = GetArrangedRect();
            const float left = rect.x + kLeftPad + static_cast<float>(depth_) * kIndentPerDepth;
            return x >= left && x <= left + kChevronSlot;
        }

        void SetBrushColor(ID2D1RenderTarget* rt, const ZufyUI::Color& color)
        {
            if (!brush_)
            {
                rt->CreateSolidColorBrush(color.ToD2D(), brush_.GetAddressOf());
            }
            else
            {
                brush_->SetColor(color.ToD2D());
            }
        }

        void DrawGlyph(ID2D1RenderTarget* rt, const std::wstring& text, float centerX,
            float centerY, float fontSize, const ZufyUI::Color& color)
        {
            ZufyUI::FontSpec spec;
            spec.familyName = fonts::family(fonts::Role::UI);
            spec.size = fontSize;
            ZufyUI::FontManager& manager = ZufyUI::FontManager::Instance();
            IDWriteTextFormat* format = manager.GetFormat(spec);
            IDWriteFactory* factory = manager.GetFactory();
            if (format == nullptr || factory == nullptr)
            {
                return;
            }
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                format, 40.0f, 40.0f, layout.GetAddressOf())) || !layout)
            {
                return;
            }
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            const float x = centerX - metrics.width * 0.5f;
            const float y = centerY - metrics.top - metrics.height * 0.5f;
            SetBrushColor(rt, color);
            if (brush_)
            {
                rt->DrawTextLayout(D2D1::Point2F(ZufyUI::Snap(x), ZufyUI::Snap(y)),
                    layout.Get(), brush_.Get());
            }
        }

        void DrawIcon(ID2D1RenderTarget* rt, float cx, float cy, const ZufyUI::Color& color)
        {
            if (kind_ == FunctionKind::CLASS)
            {
                // 类：圆角方框 + 顶部标题分隔线（类似类 / 结构体容器）。
                SetBrushColor(rt, color);
                if (!brush_)
                {
                    return;
                }
                const float left = cx - 6.0f;
                const float right = cx + 6.0f;
                const float top = cy - 6.0f;
                const float bottom = cy + 6.0f;
                rt->DrawRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(left, top, right, bottom), 2.4f, 2.4f),
                    brush_.Get(), 1.2f);
                rt->DrawLine(D2D1::Point2F(left + 0.8f, top + 4.2f),
                    D2D1::Point2F(right - 0.8f, top + 4.2f), brush_.Get(), 1.1f);
                return;
            }
            if (kind_ == FunctionKind::METHOD)
            {
                // 方法：圆角方框 + 内部函数符号。
                SetBrushColor(rt, color);
                if (brush_)
                {
                    rt->DrawRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(cx - 5.5f, cy - 5.5f, cx + 5.5f, cy + 5.5f),
                            2.2f, 2.2f),
                        brush_.Get(), 1.1f);
                }
                DrawGlyph(rt, L"\u0192", cx, cy, 8.0f, color);
                return;
            }
            // 函数：ƒ 符号（与 VS Code symbol-function 一致的视觉语义）。
            DrawGlyph(rt, L"\u0192", cx, cy, 12.5f, color);
        }

        void DrawNameText(ID2D1RenderTarget* rt, const ZufyUI::Rect& rect,
            const ZufyUI::Color& color)
        {
            if (rect.width <= 2.0f)
            {
                return;
            }
            ZufyUI::FontSpec spec;
            spec.familyName = fonts::family(fonts::Role::UI);
            spec.size = 12.0f;
            ZufyUI::FontManager& manager = ZufyUI::FontManager::Instance();
            IDWriteTextFormat* format = manager.GetFormat(spec);
            IDWriteFactory* factory = manager.GetFactory();
            if (format == nullptr || factory == nullptr)
            {
                return;
            }
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(name_.c_str(),
                static_cast<UINT32>(name_.size()), format, rect.width, rect.height,
                layout.GetAddressOf())) || !layout)
            {
                return;
            }
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            DWRITE_TRIMMING trimming{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
            Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsis;
            if (SUCCEEDED(factory->CreateEllipsisTrimmingSign(layout.Get(),
                ellipsis.GetAddressOf())) && ellipsis)
            {
                layout->SetTrimming(&trimming, ellipsis.Get());
            }
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            const float y = rect.y + (rect.height - metrics.height) * 0.5f - metrics.top;
            SetBrushColor(rt, color);
            if (brush_)
            {
                rt->DrawTextLayout(D2D1::Point2F(ZufyUI::Snap(rect.x), ZufyUI::Snap(y)),
                    layout.Get(), brush_.Get());
            }
        }

        static constexpr float kRowHeight = 22.0f;
        static constexpr float kIndentPerDepth = 10.0f;
        static constexpr float kLeftPad = 6.0f;
        static constexpr float kChevronSlot = 14.0f;
        static constexpr float kIconSize = 14.0f;
        static constexpr float kHoverDelay = 0.04f;
        static constexpr float kHoverDuration = 0.12f;
        static constexpr float kPressDuration = 0.06f;
        static constexpr float kReleaseDuration = 0.10f;

        int entryIndex_ = -1;
        FunctionKind kind_ = FunctionKind::FUNCTION;
        int depth_ = 0;
        bool hasChildren_ = false;
        bool expanded_ = false;
        std::wstring name_;
        bool current_ = false;
        bool hovered_ = false;
        bool chevronHovered_ = false;
        bool hoverPending_ = false;
        float hoverDelayElapsed_ = 0.0f;
        bool pressed_ = false;
        bool chevronPressed_ = false;
        ZufyUI::FloatAnimation hover_;
        ZufyUI::FloatAnimation press_;
        ZufyUI::FloatAnimation currentAnim_;
        ZufyUI::FloatAnimation chevron_;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    };


    namespace AppUiDetail
    {
        inline const wchar_t* kAppTitle = L"EasyPad";
        constexpr int kAppIconResourceId = 101;
        /** @brief 工具栏快捷图标与大纲按钮共用的悬停参数：延迟触发 + 缓动过渡。 */
        constexpr float kHoverDelaySeconds = 0.035f;
        constexpr float kHoverTransitionSeconds = 0.12f;

        /** @brief 统一悬浮交互：鼠标停留 35ms 后高亮，并用 120ms 缓动渐变。 */
        inline void ApplyHoverTiming(const std::shared_ptr<ZufyUI::Button>& button)
        {
            if (!button)
            {
                return;
            }
            button->SetHoverDelay(kHoverDelaySeconds);
            button->SetHoverAnimationSpeed(1.0f / kHoverTransitionSeconds);
        }
        /** @brief 模态对话框关闭后把焦点交还编辑器。 */
        constexpr UINT kFocusEditorMessage = WM_APP + 101;
        /** @brief 标签切换请求：在当前输入事件派发结束后统一处理。 */
        constexpr UINT kActivateTabMessage = WM_APP + 102;
        /** @brief 跨进程转发的文件打开请求：避免同步打开文件阻塞发送端。 */
        constexpr UINT kOpenFilesMessage = WM_APP + 103;
        /** @brief 远程图片后台下载完成：重建预览显示图片。 */
        constexpr UINT kRemoteImageMessage = WM_APP + 104;
        /** @brief 点击预览对象后延迟聚焦内联源码编辑框，避免被 ZufyUI 鼠标按下的默认聚焦覆盖。 */
        constexpr UINT kFocusInlineEditorMessage = WM_APP + 105;
        /** @brief 主窗口重新激活后延迟检查当前文档是否被外部程序修改。 */
        constexpr UINT kExternalChangeCheckMessage = WM_APP + 106;
        /** @brief 双击表格单元格后延迟聚焦单元格编辑框。 */
        constexpr UINT kFocusTableCellEditorMessage = WM_APP + 107;
        constexpr UINT kMarkdownInsertMenuMessage = WM_APP + 108;

        /** @brief 下载远程图片的文件大小上限（字节），防止异常响应占满内存。 */
        constexpr std::size_t kRemoteImageMaxBytes = 32u * 1024u * 1024u;

        /** @brief 工具栏“插入表格”按钮使用的轻量表格图形（无文字）。 */
        class TableInsertIcon : public ZufyUI::UIElement
        {
        public:
            TableInsertIcon()
            {
                SetWidth(16.0f);
                SetHeight(16.0f);
            }

            ZufyUI::Size MeasureOverride(const ZufyUI::Size&) override
            {
                return ZufyUI::Size(GetWidth() > 0.0f ? GetWidth() : 16.0f,
                    GetHeight() > 0.0f ? GetHeight() : 16.0f);
            }

            void ArrangeOverride(const ZufyUI::Rect& finalRect) override
            {
                const float width = std::min(GetWidth() > 0.0f ? GetWidth() : 16.0f,
                    finalRect.width);
                const float height = std::min(GetHeight() > 0.0f ? GetHeight() : 16.0f,
                    finalRect.height);
                UIElement::ArrangeOverride(ZufyUI::Rect(
                    finalRect.x + (finalRect.width - width) * 0.5f,
                    finalRect.y + (finalRect.height - height) * 0.5f,
                    width, height));
            }

            void Draw(ID2D1RenderTarget* renderTarget) override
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

                ZufyUI::Color color = ZufyUI::ThemeManager::AppTheme()
                    .Get(ZufyUI::ThemeRole::TextSecondary);
                if (!IsEffectivelyEnabled())
                {
                    color.a *= 0.4f;
                }

                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
                if (FAILED(renderTarget->CreateSolidColorBrush(color.ToD2D(), brush.GetAddressOf()))
                    || !brush)
                {
                    return;
                }

                const float left = rect.x + 2.0f;
                const float top = rect.y + 3.0f;
                const float right = rect.x + rect.width - 2.0f;
                const float bottom = rect.y + rect.height - 3.0f;
                const float headerY = top + (bottom - top) * 0.36f;
                const float columnX = left + (right - left) * 0.52f;

                renderTarget->DrawRectangle(D2D1::RectF(left, top, right, bottom),
                    brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(left, headerY),
                    D2D1::Point2F(right, headerY), brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(columnX, top),
                    D2D1::Point2F(columnX, bottom), brush.Get(), 1.0f);
            }
        };

        /** @brief Mermaid 插入按钮图标：顶部节点向下分叉到两个子节点的迷你流程图。 */
        class MermaidInsertIcon : public ZufyUI::UIElement
        {
        public:
            MermaidInsertIcon()
            {
                SetWidth(16.0f);
                SetHeight(16.0f);
            }

            ZufyUI::Size MeasureOverride(const ZufyUI::Size&) override
            {
                return ZufyUI::Size(GetWidth() > 0.0f ? GetWidth() : 16.0f,
                    GetHeight() > 0.0f ? GetHeight() : 16.0f);
            }

            void ArrangeOverride(const ZufyUI::Rect& finalRect) override
            {
                const float width = std::min(GetWidth() > 0.0f ? GetWidth() : 16.0f,
                    finalRect.width);
                const float height = std::min(GetHeight() > 0.0f ? GetHeight() : 16.0f,
                    finalRect.height);
                UIElement::ArrangeOverride(ZufyUI::Rect(
                    finalRect.x + (finalRect.width - width) * 0.5f,
                    finalRect.y + (finalRect.height - height) * 0.5f,
                    width, height));
            }

            void Draw(ID2D1RenderTarget* renderTarget) override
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
                ZufyUI::Color color = ZufyUI::ThemeManager::AppTheme()
                    .Get(ZufyUI::ThemeRole::TextSecondary);
                if (!IsEffectivelyEnabled())
                {
                    color.a *= 0.4f;
                }
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
                if (FAILED(renderTarget->CreateSolidColorBrush(color.ToD2D(),
                    brush.GetAddressOf())) || !brush)
                {
                    return;
                }
                const float left = rect.x + 1.0f;
                const float top = rect.y + 1.0f;
                const float right = rect.x + rect.width - 1.0f;
                const float bottom = rect.y + rect.height - 1.0f;
                const float middleX = (left + right) * 0.5f;
                const float branchY = top + (bottom - top) * 0.48f;
                const float leftX = left + (right - left) * 0.26f;
                const float rightX = right - (right - left) * 0.26f;
                const D2D1_ROUNDED_RECT topBox = D2D1::RoundedRect(
                    D2D1::RectF(middleX - 3.0f, top, middleX + 3.0f, top + 3.6f), 1.2f, 1.2f);
                const D2D1_ROUNDED_RECT leftBox = D2D1::RoundedRect(
                    D2D1::RectF(leftX - 3.0f, bottom - 3.6f, leftX + 3.0f, bottom), 1.2f, 1.2f);
                const D2D1_ROUNDED_RECT rightBox = D2D1::RoundedRect(
                    D2D1::RectF(rightX - 3.0f, bottom - 3.6f, rightX + 3.0f, bottom), 1.2f, 1.2f);
                renderTarget->DrawRoundedRectangle(topBox, brush.Get(), 1.1f);
                renderTarget->DrawRoundedRectangle(leftBox, brush.Get(), 1.1f);
                renderTarget->DrawRoundedRectangle(rightBox, brush.Get(), 1.1f);
                renderTarget->DrawLine(D2D1::Point2F(middleX, top + 3.6f),
                    D2D1::Point2F(middleX, branchY), brush.Get(), 1.1f);
                renderTarget->DrawLine(D2D1::Point2F(leftX, branchY),
                    D2D1::Point2F(rightX, branchY), brush.Get(), 1.1f);
                renderTarget->DrawLine(D2D1::Point2F(leftX, branchY),
                    D2D1::Point2F(leftX, bottom - 3.6f), brush.Get(), 1.1f);
                renderTarget->DrawLine(D2D1::Point2F(rightX, branchY),
                    D2D1::Point2F(rightX, bottom - 3.6f), brush.Get(), 1.1f);
            }
        };

        /** @brief 新建 Markdown 按钮图标：带折角的文档轮廓 + 字母 M，与空白页图标区分。 */
        class MarkdownFileIcon : public ZufyUI::UIElement
        {
        public:
            MarkdownFileIcon()
            {
                SetWidth(16.0f);
                SetHeight(16.0f);
            }

            ZufyUI::Size MeasureOverride(const ZufyUI::Size&) override
            {
                return ZufyUI::Size(GetWidth() > 0.0f ? GetWidth() : 16.0f,
                    GetHeight() > 0.0f ? GetHeight() : 16.0f);
            }

            void ArrangeOverride(const ZufyUI::Rect& finalRect) override
            {
                const float width = std::min(GetWidth() > 0.0f ? GetWidth() : 16.0f,
                    finalRect.width);
                const float height = std::min(GetHeight() > 0.0f ? GetHeight() : 16.0f,
                    finalRect.height);
                UIElement::ArrangeOverride(ZufyUI::Rect(
                    finalRect.x + (finalRect.width - width) * 0.5f,
                    finalRect.y + (finalRect.height - height) * 0.5f,
                    width, height));
            }

            void Draw(ID2D1RenderTarget* renderTarget) override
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

                ZufyUI::Color color = ZufyUI::ThemeManager::AppTheme()
                    .Get(ZufyUI::ThemeRole::TextSecondary);
                if (!IsEffectivelyEnabled())
                {
                    color.a *= 0.4f;
                }

                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
                if (FAILED(renderTarget->CreateSolidColorBrush(color.ToD2D(), brush.GetAddressOf()))
                    || !brush)
                {
                    return;
                }

                // 文档轮廓：右上角折角，与「新建文本」的空白页图标明显区分。
                const float left = rect.x + 3.0f;
                const float top = rect.y + 2.0f;
                const float right = rect.x + rect.width - 3.0f;
                const float bottom = rect.y + rect.height - 2.0f;
                const float fold = 3.5f;
                renderTarget->DrawLine(D2D1::Point2F(left, top),
                    D2D1::Point2F(right - fold, top), brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(right - fold, top),
                    D2D1::Point2F(right, top + fold), brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(right, top + fold),
                    D2D1::Point2F(right, bottom), brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(right, bottom),
                    D2D1::Point2F(left, bottom), brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(left, bottom),
                    D2D1::Point2F(left, top), brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(right - fold, top),
                    D2D1::Point2F(right - fold, top + fold), brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(right - fold, top + fold),
                    D2D1::Point2F(right, top + fold), brush.Get(), 1.0f);

                // 文档内部绘制字母 M，作为 Markdown 的识别标记。
                const float mLeft = left + 2.0f;
                const float mRight = right - 2.0f;
                const float mTop = top + 5.0f;
                const float mBottom = bottom - 3.0f;
                const float mMiddle = (mLeft + mRight) * 0.5f;
                renderTarget->DrawLine(D2D1::Point2F(mLeft, mBottom),
                    D2D1::Point2F(mLeft, mTop), brush.Get(), 1.2f);
                renderTarget->DrawLine(D2D1::Point2F(mLeft, mTop),
                    D2D1::Point2F(mMiddle, mBottom - 2.0f), brush.Get(), 1.2f);
                renderTarget->DrawLine(D2D1::Point2F(mMiddle, mBottom - 2.0f),
                    D2D1::Point2F(mRight, mTop), brush.Get(), 1.2f);
                renderTarget->DrawLine(D2D1::Point2F(mRight, mTop),
                    D2D1::Point2F(mRight, mBottom), brush.Get(), 1.2f);
            }
        };

        /** @brief 工具栏“文档对比”图标：并排双文档面板 + 长度不同的内容行，传达分屏比对语义。 */
        class DiffCompareIcon : public ZufyUI::UIElement
        {
        public:
            DiffCompareIcon()
            {
                SetWidth(16.0f);
                SetHeight(16.0f);
            }

            ZufyUI::Size MeasureOverride(const ZufyUI::Size&) override
            {
                return ZufyUI::Size(GetWidth() > 0.0f ? GetWidth() : 16.0f,
                    GetHeight() > 0.0f ? GetHeight() : 16.0f);
            }

            void ArrangeOverride(const ZufyUI::Rect& finalRect) override
            {
                const float width = std::min(GetWidth() > 0.0f ? GetWidth() : 16.0f,
                    finalRect.width);
                const float height = std::min(GetHeight() > 0.0f ? GetHeight() : 16.0f,
                    finalRect.height);
                UIElement::ArrangeOverride(ZufyUI::Rect(
                    finalRect.x + (finalRect.width - width) * 0.5f,
                    finalRect.y + (finalRect.height - height) * 0.5f,
                    width, height));
            }

            void Draw(ID2D1RenderTarget* renderTarget) override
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

                ZufyUI::Color color = ZufyUI::ThemeManager::AppTheme()
                    .Get(ZufyUI::ThemeRole::TextSecondary);
                if (!IsEffectivelyEnabled())
                {
                    color.a *= 0.4f;
                }

                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
                if (FAILED(renderTarget->CreateSolidColorBrush(color.ToD2D(), brush.GetAddressOf()))
                    || !brush)
                {
                    return;
                }

                // 左右并排两张文档面板，中间留出分隔间隙，表达“分屏对比”。
                const float top = rect.y + 2.5f;
                const float bottom = rect.y + rect.height - 2.5f;
                const float leftPanelRight = rect.x + rect.width * 0.46f;
                const float rightPanelLeft = rect.x + rect.width * 0.54f;

                renderTarget->DrawRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(rect.x + 1.5f, top, leftPanelRight, bottom), 1.2f, 1.2f),
                    brush.Get(), 1.0f);
                renderTarget->DrawRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(rightPanelLeft, top, rect.x + rect.width - 1.5f, bottom),
                        1.2f, 1.2f),
                    brush.Get(), 1.0f);

                // 两侧内容行长度不同，直观表达“存在差异”。
                const float leftText = rect.x + 3.0f;
                const float leftTextEnd = leftPanelRight - 1.2f;
                const float rightText = rightPanelLeft + 1.5f;
                const float rightTextEnd = rect.x + rect.width - 3.0f;
                const float row1 = top + 2.6f;
                const float row2 = top + 5.2f;
                const float row3 = top + 7.8f;

                renderTarget->DrawLine(D2D1::Point2F(leftText, row1),
                    D2D1::Point2F(leftTextEnd, row1), brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(leftText, row2),
                    D2D1::Point2F(leftTextEnd - 1.0f, row2), brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(leftText, row3),
                    D2D1::Point2F(leftTextEnd, row3), brush.Get(), 1.0f);

                renderTarget->DrawLine(D2D1::Point2F(rightText, row1),
                    D2D1::Point2F(rightTextEnd, row1), brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(rightText, row2),
                    D2D1::Point2F(rightText + (rightTextEnd - rightText) * 0.45f, row2),
                    brush.Get(), 1.0f);
                renderTarget->DrawLine(D2D1::Point2F(rightText, row3),
                    D2D1::Point2F(rightTextEnd - 0.8f, row3), brush.Get(), 1.0f);
            }
        };

        inline ZufyUI::FontSpec MakeFont(float size, bool bold = false, bool italic = false,
            fonts::Role role = fonts::Role::UI, const std::wstring& familyOverride = L"")
        {
            return fonts::make(size, bold, italic, role, familyOverride);
        }

        inline ZufyUI::Color Transparent()
        {
            return ZufyUI::Color::FromArgb(0, 0, 0, 0);
        }

        inline ZufyUI::Color WithAlpha(ZufyUI::Color color, float alpha)
        {
            color.a = alpha;
            return color;
        }

        /** @brief 标签填充与文字色：带颜色时以该色填充并推导可读文字色，否则回传调用方的默认色。 */
        inline void TabFillColors(uint32_t tabColor, bool dark,
            ZufyUI::Color& normal, ZufyUI::Color& hover, ZufyUI::Color& pressed,
            ZufyUI::Color& text)
        {
            if ((tabColor >> 24) != 0xFF)
            {
                return;  // 无自定义颜色，保留调用方已设置的默认色
            }
            const uint32_t rgb = tabColor & 0xFFFFFFu;
            const uint32_t toward = dark ? 0xFFFFFFu : 0x000000u;
            normal = UiColor(rgb);
            hover = UiColor(MixThemeColor(rgb, toward, 0.10f));
            pressed = UiColor(MixThemeColor(rgb, toward, 0.18f));
            text = UiColor(DeriveSoftAccentFillText(rgb, dark ? 0xFFFFFFu : 0x000000u));
        }

        inline int MixChannel(int from, int to, float amount)
        {
            const int a = from & 0xFF;
            const int b = to & 0xFF;
            return static_cast<int>(a + (b - a) * amount + 0.5f);
        }

        inline int MixRgb(int from, int to, float amount)
        {
            const int red = MixChannel(from, to, amount);
            const int green = MixChannel(from >> 8, to >> 8, amount);
            const int blue = MixChannel(from >> 16, to >> 16, amount);
            return red | (green << 8) | (blue << 16);
        }

        inline ZufyUI::Color FromRgb(int rgb, float alpha = 1.0f)
        {
            return ZufyUI::Color::FromArgb(
                static_cast<uint8_t>(std::lround(alpha * 255.0f)),
                static_cast<uint8_t>(rgb & 0xFF),
                static_cast<uint8_t>((rgb >> 8) & 0xFF),
                static_cast<uint8_t>((rgb >> 16) & 0xFF));
        }

        /** @brief 以 0xRRGGBB 形式声明设计规范色值，避免与 Scintilla 的 BGR 编码混淆。 */
        inline ZufyUI::Color FromHex(int rrggbb, float alpha = 1.0f)
        {
            return ZufyUI::Color::FromArgb(
                static_cast<uint8_t>(std::lround(alpha * 255.0f)),
                static_cast<uint8_t>((rrggbb >> 16) & 0xFF),
                static_cast<uint8_t>((rrggbb >> 8) & 0xFF),
                static_cast<uint8_t>(rrggbb & 0xFF));
        }

        /** @brief 将主窗口居中到主显示器工作区，并在窗口超出工作区时收缩到边界内。 */
        inline void CenterMainWindow(HWND hwnd)
        {
            if (hwnd == nullptr || !IsWindow(hwnd))
            {
                return;
            }

            RECT windowRect = {};
            if (!GetWindowRect(hwnd, &windowRect))
            {
                return;
            }
            int width = windowRect.right - windowRect.left;
            int height = windowRect.bottom - windowRect.top;
            if (width <= 0 || height <= 0)
            {
                return;
            }

            // 多显示器环境固定使用主显示器；工作区已排除任务栏等系统占用区域。
            RECT workArea = {};
            MONITORINFO monitorInfo = {};
            monitorInfo.cbSize = sizeof(monitorInfo);
            const HMONITOR primary = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
            if (primary != nullptr && GetMonitorInfoW(primary, &monitorInfo))
            {
                workArea = monitorInfo.rcWork;
            }
            else if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0))
            {
                return;
            }

            const int workWidth = workArea.right - workArea.left;
            const int workHeight = workArea.bottom - workArea.top;
            if (workWidth <= 0 || workHeight <= 0)
            {
                return;
            }

            // 窗口大于工作区时按工作区收缩，保证不会超出屏幕可见边界。
            width = std::min(width, workWidth);
            height = std::min(height, workHeight);

            const int x = workArea.left + (workWidth - width) / 2;
            const int y = workArea.top + (workHeight - height) / 2;
            SetWindowPos(hwnd, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        }

        /** @brief 换行匹配：把查询中的字面量 \n 转为实际换行符。 */
        inline std::string ExpandSearchQuery(const std::string& query, bool newlineMode)
        {
            if (!newlineMode)
            {
                return query;
            }
            std::string expanded;
            expanded.reserve(query.size());
            for (std::size_t i = 0; i < query.size(); ++i)
            {
                if (query[i] == '\\' && i + 1 < query.size() && query[i + 1] == 'n')
                {
                    expanded.push_back('\n');
                    ++i;
                }
                else
                {
                    expanded.push_back(query[i]);
                }
            }
            return expanded;
        }

        /** @brief 取一行文本中最长的空白分隔片段，用于在源码中定位对应行。 */
        inline std::wstring LongestToken(const std::wstring& text)
        {
            std::wstring token;
            std::size_t index = 0;
            while (index < text.size())
            {
                while (index < text.size()
                    && (text[index] == L' ' || text[index] == L'\t' || text[index] == L'\u00A0'))
                {
                    ++index;
                }
                std::size_t end = index;
                while (end < text.size()
                    && text[end] != L' ' && text[end] != L'\t' && text[end] != L'\u00A0')
                {
                    ++end;
                }
                if (end - index > token.size())
                {
                    token = text.substr(index, end - index);
                }
                index = end;
            }
            if (token.size() > 24)
            {
                token.resize(24);
            }
            return token;
        }

        /** @brief 纯文本与 Markdown 共用列表、加粗与预览能力。 */
        inline bool SupportsMarkdownEditing(TextLanguage language)
        {
            return language == TextLanguage::MARKDOWN || language == TextLanguage::PLAIN_TEXT;
        }

        inline EditorHost::TextSearchOptions ToEditorSearchOptions(const SearchOptions& options)
        {
            EditorHost::TextSearchOptions editorOptions;
            editorOptions.matchCase = options.matchCase;
            editorOptions.wholeWord = options.wholeWord;
            editorOptions.newlineMode = options.newlineMode;
            editorOptions.useRegex = options.useRegex;
            return editorOptions;
        }

        /** @brief 打开查找时优先使用编辑器中的单行选区作为初始查询词。 */
        inline std::wstring PreferredSearchQuery(EditorHost* editor, const std::wstring& fallback)
        {
            if (editor == nullptr)
            {
                return fallback;
            }
            const std::size_t start = editor->GetSelectionStart();
            const std::size_t end = editor->GetSelectionEnd();
            if (end <= start || end - start > 512)
            {
                return fallback;
            }
            const std::string selected = editor->GetTextRange(start, end);
            if (selected.find('\n') != std::string::npos
                || selected.find('\r') != std::string::npos)
            {
                return fallback;
            }
            return text::utf8ToWide(selected);
        }

        inline COLORREF ToColorRef(const ZufyUI::Color& color)
        {
            return RGB(
                static_cast<int>(std::lround(color.r * 255.0f)),
                static_cast<int>(std::lround(color.g * 255.0f)),
                static_cast<int>(std::lround(color.b * 255.0f)));
        }

        /** @brief 主题 JSON 的导入/导出文件选择框。 */
        inline std::wstring BrowseThemeFile(HWND owner, bool save)
        {
            wchar_t file[1024] = {};
            OPENFILENAMEW dialog = {};
            dialog.lStructSize = sizeof(dialog);
            dialog.hwndOwner = owner;
            dialog.lpstrFilter = L"EasyPad 主题 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0\0";
            dialog.lpstrFile = file;
            dialog.nMaxFile = 1024;
            dialog.lpstrDefExt = L"json";
            dialog.Flags = OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
            const BOOL ok = save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog);
            return ok ? std::wstring(file) : std::wstring();
        }

        /** @brief 由 JSON 主题配置构建 ZufyUI 外壳主题。 */
        inline ZufyUI::Theme BuildChromeTheme(const ThemeConfig& config)
        {
            ZufyUI::Theme theme = config.dark ? ZufyUI::Theme::Dark() : ZufyUI::Theme::Light();
            theme.isDark = config.dark;
            theme.name = text::utf8ToWide(config.name);
            theme.cornerRadius = 8.0f;
            // EasyPad 使用 Backdrop::None 与不透明表面色；关闭 ZufyUI 2.0 默认的大表面半透明。
            theme.surfaceOpacity = 1.0f;

            const uint32_t hover = MixThemeColor(config.surface, config.accent, config.dark ? 0.16f : 0.09f);
            const uint32_t pressed = MixThemeColor(config.surface, config.accent, config.dark ? 0.24f : 0.16f);
            const uint32_t disabled = MixThemeColor(config.surfaceAlt, config.background, 0.45f);
            const uint32_t accentHover = MixThemeColor(config.accent, config.dark ? 0xFFFFFF : 0x000000,
                config.dark ? 0.18f : 0.12f);
            const uint32_t accentPressed = MixThemeColor(config.accent, 0x000000, 0.16f);

            theme.Set(ZufyUI::ThemeRole::Text, UiColor(config.text));
            theme.Set(ZufyUI::ThemeRole::TextSecondary, UiColor(EnsureReadableContrast(config.textSecondary, config.surface, 4.5)));
            theme.Set(ZufyUI::ThemeRole::TextDisabled,
                UiColor(MixThemeColor(config.text, config.background, 0.55f)));
            theme.Set(ZufyUI::ThemeRole::TextOnAccent, UiColor(workspace::OnAccent(config.accent)));
            theme.Set(ZufyUI::ThemeRole::Surface, UiColor(config.surface));
            theme.Set(ZufyUI::ThemeRole::SurfaceAlt, UiColor(config.surfaceAlt));
            theme.Set(ZufyUI::ThemeRole::SurfaceRaised, UiColor(config.surface));
            theme.Set(ZufyUI::ThemeRole::Backdrop, UiColor(config.background));
            theme.Set(ZufyUI::ThemeRole::Overlay, UiColor(config.text, 0.12f));
            theme.Set(ZufyUI::ThemeRole::Control, UiColor(config.surfaceAlt));
            theme.Set(ZufyUI::ThemeRole::ControlHover, UiColor(hover));
            theme.Set(ZufyUI::ThemeRole::ControlPressed, UiColor(pressed));
            theme.Set(ZufyUI::ThemeRole::ControlDisabled, UiColor(disabled));
            theme.Set(ZufyUI::ThemeRole::Accent, UiColor(config.accent));
            theme.Set(ZufyUI::ThemeRole::AccentHover, UiColor(accentHover));
            theme.Set(ZufyUI::ThemeRole::AccentPressed, UiColor(accentPressed));
            theme.Set(ZufyUI::ThemeRole::Border, UiColor(config.border));
            theme.Set(ZufyUI::ThemeRole::Divider, UiColor(config.divider));
            theme.Set(ZufyUI::ThemeRole::FocusRing, UiColor(config.accent));
            theme.Set(ZufyUI::ThemeRole::Selection, UiColor(config.selection));
            theme.Set(ZufyUI::ThemeRole::ScrollTrack,
                UiColor(MixThemeColor(config.background, config.text, 0.18f), 0.30f));
            theme.Set(ZufyUI::ThemeRole::ScrollThumb,
                UiColor(MixThemeColor(config.background, config.text, 0.42f), 0.70f));
            theme.Set(ZufyUI::ThemeRole::ScrollThumbHover,
                UiColor(MixThemeColor(config.background, config.text, 0.62f), 0.90f));
            theme.Set(ZufyUI::ThemeRole::Danger, UiColor(config.danger));
            theme.Set(ZufyUI::ThemeRole::Warning, UiColor(config.warning));
            theme.Set(ZufyUI::ThemeRole::Success, UiColor(config.success));
            theme.Set(ZufyUI::ThemeRole::Info, UiColor(config.info));
            theme.Set(ZufyUI::ThemeRole::Shadow, UiColor(config.shadow, config.dark ? 0.45f : 0.16f));
            return theme;
        }

        /** @brief 由主题配置生成 Scintilla 调色板（COLORREF 为 BGR 字节序）。 */
        inline EditorPalette BuildEditorPalette(const ThemeConfig& config)
        {
            auto bgr = [](uint32_t rgb)
            {
                return static_cast<int>(((rgb & 0xFF) << 16) | (rgb & 0xFF00)
                    | ((rgb >> 16) & 0xFF));
            };
            EditorPalette palette;
            palette.isDark = config.dark;
            palette.background = bgr(config.editorBackground);
            palette.foreground = bgr(config.editorText);
            palette.gutterBackground = bgr(config.gutterBackground);
            palette.gutterForeground = bgr(config.gutterForeground);
            palette.caret = bgr(config.caret);
            palette.currentLine = bgr(config.currentLine);
            palette.selection = bgr(config.selection);
            palette.comment = bgr(config.syntax.comment);
            palette.keyword = bgr(config.syntax.keyword);
            palette.type = bgr(config.syntax.type);
            palette.control = bgr(config.syntax.control);
            palette.property = bgr(config.syntax.property);
            palette.string = bgr(config.syntax.string);
            palette.number = bgr(config.syntax.number);
            palette.op = bgr(config.syntax.op);
            palette.error = bgr(config.syntax.error);
            palette.link = bgr(config.syntax.link);
            palette.heading = bgr(config.syntax.heading);
            palette.code = bgr(config.syntax.code);
            palette.marker = bgr(config.syntax.marker);
            palette.whitespace = bgr(config.syntax.whitespace);
            palette.gutterActive = bgr(config.gutterActive);
            palette.indentGuide = bgr(config.indentGuide);
            palette.ruler = bgr(config.ruler);
            palette.codeBorder = bgr(config.codeBorder);
            palette.scrollbar = bgr(config.scrollbar);
            palette.function = bgr(config.syntax.function);
            palette.variable = bgr(config.syntax.variable);
            palette.macro = bgr(config.syntax.macro);
            palette.builtin = bgr(config.syntax.builtin);
            palette.constant = bgr(config.syntax.constant);
            palette.punctuation = bgr(config.syntax.punctuation);
            palette.warning = bgr(config.warning);
            palette.success = bgr(config.success);
            palette.info = bgr(config.info);
            return palette;
        }

        inline UiPalette BuildUiPalette(const ThemeConfig& config)
        {
            UiPalette palette;
            palette.dark = config.dark;
            palette.accent = UiColor(config.accent);
            palette.onAccent = UiColor(workspace::OnAccent(config.accent));
            const auto selected = MixThemeColor(config.surface, config.accent, config.dark ? 0.14f : 0.10f);
            palette.selected = UiColor(selected);
            palette.accentText = UiColor(EnsureReadableContrast(config.accent, selected, 4.5));
            palette.accentHover = UiColor(MixThemeColor(config.accent, config.dark ? 0xFFFFFF : 0x000000,
                config.dark ? 0.18f : 0.12f));
            palette.accentPressed = UiColor(MixThemeColor(config.accent, 0x000000, 0.16f));
            palette.text = UiColor(config.text);
            palette.textSecondary = UiColor(EnsureReadableContrast(config.textSecondary, config.surface, 4.5));
            palette.textDisabled = UiColor(MixThemeColor(config.text, config.background, 0.55f));
            palette.surface = UiColor(config.surface);
            palette.surfaceAlt = UiColor(config.surfaceAlt);
            palette.background = UiColor(config.background);
            palette.border = UiColor(config.border);
            palette.divider = UiColor(config.divider);
            palette.danger = UiColor(config.danger);
            palette.warning = UiColor(config.warning);
            palette.success = UiColor(config.success);
            palette.shadow = UiColor(config.shadow, config.dark ? 0.45f : 0.16f);
            palette.accentValue = config.accent;
            palette.surfaceValue = config.surface;
            palette.backgroundValue = config.background;
            palette.warningValue = config.warning;
            const auto soft = [&palette, &config](SoftAccentSlot slot, uint32_t fill,
                uint32_t textOnLight, uint32_t textOnDark, bool enabled)
            {
                UiSoftAccent& item = palette.soft[static_cast<int>(slot)];
                item.fillValue = fill;
                item.fill = UiColor(fill);
                item.textValue = DeriveSoftAccentFillText(fill, textOnLight);
                item.text = UiColor(item.textValue);
                item.pageTextValue = config.dark ? textOnDark : textOnLight;
                item.pageText = UiColor(item.pageTextValue);
                item.enabled = enabled;
            };
            soft(SoftAccentSlot::SAGE, config.softSage, config.softSageTextOnLight,
                config.softSageTextOnDark, config.softSageEnabled);
            soft(SoftAccentSlot::BLUE, config.softBlue, config.softBlueTextOnLight,
                config.softBlueTextOnDark, config.softBlueEnabled);
            soft(SoftAccentSlot::SAND, config.softSand, config.softSandTextOnLight,
                config.softSandTextOnDark, config.softSandEnabled);
            soft(SoftAccentSlot::ROSE, config.softRose, config.softRoseTextOnLight,
                config.softRoseTextOnDark, config.softRoseEnabled);
            return palette;
        }

        inline std::wstring Utf8ToWide(const std::string& text)
        {
            return text::utf8ToWide(text);
        }

        inline std::wstring FileNameOf(const std::wstring& path)
        {
            try
            {
                return std::filesystem::path(path).filename().wstring();
            }
            catch (const std::filesystem::filesystem_error&)
            {
                return L"未命名";
            }
        }

        inline std::wstring ParentPathOf(const std::wstring& path)
        {
            try
            {
                return std::filesystem::path(path).parent_path().wstring();
            }
            catch (const std::filesystem::filesystem_error&)
            {
                return {};
            }
        }

        inline TextLanguage LanguageOfPath(const std::wstring& path)
        {
            return text::detectLanguageFromName(text::wideToUtf8(FileNameOf(path)));
        }

        inline bool IsImageFile(const std::wstring& path)
        {
            static constexpr const wchar_t* kImageExtensions[] = {
                L".png", L".jpg", L".jpeg", L".gif", L".bmp", L".webp",
            };
            std::wstring ext;
            try
            {
                ext = std::filesystem::path(path).extension().wstring();
            }
            catch (const std::filesystem::filesystem_error&)
            {
                return false;
            }
            for (wchar_t& ch : ext)
            {
                if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
            }
            for (const wchar_t* candidate : kImageExtensions)
            {
                if (ext == candidate)
                {
                    return true;
                }
            }
            return false;
        }

        inline std::wstring LanguageExtensionWide(TextLanguage language)
        {
            return Utf8ToWide(text::languageExtension(language));
        }

        inline std::vector<ZufyUI::FileFilter> BuildFilters(TextLanguage language, bool forSave)
        {
            std::vector<ZufyUI::FileFilter> filters;

            ZufyUI::FileFilter textFilter;
            textFilter.label = L"文本文件";
            textFilter.patterns = { L"*.txt", L"*.log", L"*.csv", L"*.ini", L"*.cfg", L"*.conf",
                L"*.properties", L"*.props", L"*.xml", L"*.xsl", L"*.xslt", L"*.svg",
                L"*.plist", L"*.csproj", L"*.vcxproj", L"*.html", L"*.htm", L"*.shtml",
                L"*.xhtml", L"*.css", L"*.scss", L"*.sass", L"*.js", L"*.mjs", L"*.cjs",
                L"*.jsx", L"*.ts", L"*.tsx", L"*.mts", L"*.cts", L"*.py", L"*.pyw",
                L"*.java", L"*.cpp", L"*.cc", L"*.cxx", L"*.c", L"*.h", L"*.hh", L"*.hpp",
                L"*.hxx", L"*.cs", L"*.rb", L"*.rake", L"*.gemspec", L"*.pl", L"*.pm",
                L"*.t", L"*.php", L"*.phtml", L"*.php3", L"*.php4", L"*.php5", L"*.phps",
                L"*.go", L"*.rs", L"*.swift", L"*.kt", L"*.kts", L"*.m", L"*.mm",
                L"*.pas", L"*.pp", L"*.dpr", L"*.lpr", L"*.d", L"*.di", L"*.vb", L"*.bas",
                L"*.frm", L"*.cls", L"*.vbs", L"*.vbe", L"*.wsf", L"*.asp", L"*.asa",
                L"*.jsp", L"*.jspx", L"*.json", L"*.json5", L"*.yaml", L"*.yml", L"*.bat",
                L"*.cmd", L"*.ps1", L"*.psm1", L"*.psd1", L"*.sh", L"*.bash", L"*.zsh",
                L"*.ksh", L"*.au3", L"*.nsi", L"*.nsh", L"*.mk", L"*.make", L"*.cmake",
                L"*.sql", L"*.mssql", L"*.ms-sql" };
            filters.push_back(textFilter);

            ZufyUI::FileFilter markdownFilter;
            markdownFilter.label = L"Markdown 文档";
            markdownFilter.patterns = { L"*.md", L"*.markdown", L"*.mdown" };
            filters.push_back(markdownFilter);

            ZufyUI::FileFilter jsonFilter;
            jsonFilter.label = L"JSON 数据";
            jsonFilter.patterns = { L"*.json" };
            filters.push_back(jsonFilter);

            ZufyUI::FileFilter yamlFilter;
            yamlFilter.label = L"YAML 数据";
            yamlFilter.patterns = { L"*.yaml", L"*.yml" };
            filters.push_back(yamlFilter);

            (void)language;
            (void)forSave;
            return filters;
        }

        inline std::filesystem::path EnsureExtension(const std::filesystem::path& path, TextLanguage language)
        {
            if (path.has_extension())
            {
                return path;
            }
            std::filesystem::path result = path;
            result += LanguageExtensionWide(language);
            return result;
        }

        inline bool StartsWithListMarker(const std::wstring& text)
        {
            std::size_t index = 0;
            while (index < text.size() && (text[index] == L' ' || text[index] == L'\t'
                || text[index] == L'\u3000'))
            {
                ++index;
            }
            if (index >= text.size())
            {
                return false;
            }
            const wchar_t first = text[index];
            if (first == L'\u258E' || first == L'\u2022' || first == L'\u25E6'
                || first == L'\u25AA' || first == L'\u2610' || first == L'\u2611'
                || first == L'\u25B8')
            {
                return true;
            }
            if (first >= L'0' && first <= L'9')
            {
                std::size_t at = index;
                while (at < text.size() && text[at] >= L'0' && text[at] <= L'9')
                {
                    ++at;
                }
                return at < text.size() && (text[at] == L'.' || text[at] == L')');
            }
            return false;
        }

        /** @brief 按真实字体度量文本宽度（DIP），用于折行宽度换算；失败返回 0。 */
        inline float MeasurePreviewTextWidth(const std::wstring& text, const ZufyUI::FontSpec& font)
        {
            if (text.empty())
            {
                return 0.0f;
            }
            ZufyUI::FontManager& manager = ZufyUI::FontManager::Instance();
            IDWriteFactory* factory = manager.GetFactory();
            IDWriteTextFormat* format = manager.GetFormat(font);
            if (factory == nullptr || format == nullptr)
            {
                return 0.0f;
            }
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                format, 1.0e6f, 1.0e4f, layout.GetAddressOf())) || !layout)
            {
                return 0.0f;
            }
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            return metrics.widthIncludingTrailingWhitespace > 0.0f
                ? metrics.widthIncludingTrailingWhitespace : metrics.width;
        }

        /** @brief 缓存空格的排版宽度，避免每行折行都重新创建 DWrite 文本布局。 */
        inline float MeasurePreviewSpaceWidth(const ZufyUI::FontSpec& font)
        {
            struct Entry
            {
                ZufyUI::FontSpec font;
                float width = 0.0f;
            };
            static thread_local std::vector<Entry> cache;
            for (const Entry& entry : cache)
            {
                if (entry.font == font)
                {
                    return entry.width;
                }
            }
            const float width = MeasurePreviewTextWidth(L" ", font);
            cache.push_back({ font, width });
            return width;
        }

        /** @brief 用与预览 TextEdit 一致的字体组合求折行断点，返回每行 UTF-16 字符数。 */
        inline std::vector<UINT32> MeasurePreviewLineBreaks(const std::wstring& text,
            const std::vector<ZufyUI::TextRun>& runs, const ZufyUI::FontSpec& baseFont,
            float maxWidth)
        {
            if (text.empty())
            {
                return {};
            }
            ZufyUI::FontManager& manager = ZufyUI::FontManager::Instance();
            IDWriteFactory* factory = manager.GetFactory();
            IDWriteTextFormat* format = manager.GetFormat(baseFont);
            if (factory == nullptr || format == nullptr)
            {
                return {};
            }
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                format, std::max(8.0f, maxWidth), 1.0e4f, layout.GetAddressOf())) || !layout)
            {
                return {};
            }
            layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            const float spaceWidth = MeasurePreviewSpaceWidth(baseFont);
            if (spaceWidth > 0.0f)
            {
                layout->SetIncrementalTabStop(std::max(4.0f, 4.0f * spaceWidth));
            }
            // 紧急折行：超长单词 / 无空格内容也强制断行，避免右侧内容溢出被遮挡。
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);
            UINT32 offset = 0;
            for (const ZufyUI::TextRun& run : runs)
            {
                if (run.text.empty())
                {
                    continue;
                }
                ZufyUI::FontSpec fs = run.font;
                if (fs.familyName.empty())
                {
                    fs = baseFont;
                }
                const DWRITE_TEXT_RANGE range{ offset, static_cast<UINT32>(run.text.size()) };
                layout->SetFontSize(fs.size, range);
                layout->SetFontWeight(fs.weight, range);
                layout->SetFontStyle(fs.style, range);
                layout->SetUnderline(run.underline, range);
                if (!fs.familyName.empty() && fs.familyName != baseFont.familyName)
                {
                    layout->SetFontFamilyName(fs.familyName.c_str(), range);
                }
                offset += static_cast<UINT32>(run.text.size());
            }

            UINT32 lineCount = 0;
            layout->GetLineMetrics(nullptr, 0, &lineCount);
            if (lineCount == 0)
            {
                return {};
            }
            std::vector<DWRITE_LINE_METRICS> metrics(lineCount);
            if (FAILED(layout->GetLineMetrics(metrics.data(), lineCount, &lineCount)))
            {
                return {};
            }
            std::vector<UINT32> lengths;
            lengths.reserve(lineCount);
            for (const DWRITE_LINE_METRICS& metric : metrics)
            {
                lengths.push_back(metric.length);
            }
            return lengths;
        }

        /** @brief 保守上界估算富文本行宽：仅用于判断能否跳过昂贵的 DWrite 折行测量。 */
        inline float EstimatePreviewRunsUpperWidth(const std::vector<ZufyUI::TextRun>& runs)
        {
            float width = 0.0f;
            for (const ZufyUI::TextRun& run : runs)
            {
                const float size = run.font.size > 0.0f ? run.font.size : 16.0f;
                for (const wchar_t ch : run.text)
                {
                    if (ch == L'\t')
                    {
                        return 1.0e9f;   // 制表位宽度不确定，走精确测量
                    }
                    if (ch < 0x80)
                    {
                        width += 1.02f * size;
                    }
                    else if ((ch >= 0x2E80 && ch <= 0x9FFF) || (ch >= 0xF900 && ch <= 0xFAFF)
                        || (ch >= 0xFF00 && ch <= 0xFF60))
                    {
                        width += 1.08f * size;
                    }
                    else
                    {
                        width += 1.55f * size;
                    }
                }
            }
            return width;
        }

        inline std::vector<std::vector<ZufyUI::TextRun>> WrapPreviewRuns(
            const std::vector<ZufyUI::TextRun>& runs, float availableWidth,
            const ZufyUI::FontSpec& baseFont, bool allowListIndent, bool quoteIndent,
            const std::string* markdown)
        {
            std::vector<std::vector<ZufyUI::TextRun>> lines;
            if (runs.empty())
            {
                return lines;
            }

            std::wstring text;
            for (const ZufyUI::TextRun& run : runs)
            {
                text += run.text;
            }
            if (text.empty())
            {
                return lines;
            }

            // 列表标记可能被拆成独立 Run（嵌套无序列表的缩进空格 / 任务列表复选框占位），
            // 必须基于整行文本识别，否则窄宽度折行时续行会丢失悬挂缩进、掉回正文左缘。
            bool hasTaskCheckbox = false;
            for (const ZufyUI::TextRun& run : runs)
            {
                if (run.taskCheckbox)
                {
                    hasTaskCheckbox = true;
                    break;
                }
            }
            const bool listMarker = allowListIndent
                && (hasTaskCheckbox || StartsWithListMarker(text));
            // 引用块折行时续行沿用首行前缀，保证块内文字左右对齐、不贴到引用线。
            const bool indentContinuation = listMarker || quoteIndent;
            std::wstring continuationIndent;
            std::size_t leadingSpaces = 0;
            if (indentContinuation)
            {
                while (leadingSpaces < text.size()
                    && (text[leadingSpaces] == L' '
                        || text[leadingSpaces] == L'\t'
                        || text[leadingSpaces] == L'\u3000'))
                {
                    ++leadingSpaces;
                }
                continuationIndent = text.substr(0, leadingSpaces);
                // 任务列表的复选框占位已是完整前缀宽度，再补全角空格会多缩进一格。
                if (listMarker && !hasTaskCheckbox)
                {
                    continuationIndent += L"\u3000";
                }
            }
            const float indentWidth = indentContinuation
                ? MeasurePreviewTextWidth(continuationIndent, runs.front().font) : 0.0f;
            const float wrapWidth = std::max(8.0f, availableWidth - indentWidth);
            // 快速路径：保守上界已能确定整行不超宽时跳过 DWrite 折行布局创建，长文档构建更快。
            bool hasSpecialRun = false;
            for (const ZufyUI::TextRun& run : runs)
            {
                if (run.mathId >= 0 || run.bulletOverlay)
                {
                    hasSpecialRun = true;
                    break;
                }
            }
            if (!hasSpecialRun && EstimatePreviewRunsUpperWidth(runs) <= wrapWidth)
            {
                lines.push_back(runs);
                return lines;
            }
            std::vector<UINT32> breakLengths;
            if (quoteIndent && !listMarker && leadingSpaces > 0)
            {
                // 引用块折行按去掉首行前缀后的正文测量：否则首行宽度会多扣一次前缀，
                // 导致首行右留白明显大于续行，块内右侧留白不对称。
                std::vector<ZufyUI::TextRun> bodyRuns = runs;
                bodyRuns.front().text.erase(0, leadingSpaces);
                breakLengths = MeasurePreviewLineBreaks(text.substr(leadingSpaces), bodyRuns,
                    baseFont, wrapWidth);
                // 仅首行断点包含被剥离的前缀长度；续行断点仍为正文长度，续行缩进由 buildLine 补上。
                breakLengths.front() += static_cast<UINT32>(leadingSpaces);
            }
            else
            {
                breakLengths = MeasurePreviewLineBreaks(text, runs, baseFont, wrapWidth);
            }
            if (breakLengths.empty())
            {
                lines.push_back(runs);
                return lines;
            }

            // 被折断的 Run 只映射一次。转义和软换行后的源码位置不能靠渲染字节数推算。
            std::vector<std::size_t> sourceMap;
            const ZufyUI::TextRun* mapped = nullptr;
            auto buildLine = [&](std::size_t start, std::size_t count, bool withIndent)
            {
                std::vector<ZufyUI::TextRun> line;
                if (withIndent)
                {
                    ZufyUI::TextRun prefix;
                    prefix.text = continuationIndent;
                    prefix.font = runs.front().font;
                    prefix.color = runs.front().color;
                    line.push_back(std::move(prefix));
                }
                const std::size_t end = start + count;
                std::size_t runStart = 0;
                for (const ZufyUI::TextRun& run : runs)
                {
                    const std::size_t runEnd = runStart + run.text.size();
                    if (runEnd > start && runStart < end)
                    {
                        const std::size_t from = std::max(start, runStart) - runStart;
                        const std::size_t to = std::min(end, runEnd) - runStart;
                        if (to > from)
                        {
                            ZufyUI::TextRun piece = run;
                            piece.text = run.text.substr(from, to - from);
                            if (markdown && run.sourceStart < run.sourceEnd && !run.footnoteRef
                                && (from != 0 || to != run.text.size()))
                            {
                                if (mapped != &run)
                                {
                                    mapped = &run;
                                    sourceMap = mapRenderedTextToSource(*markdown, run.sourceStart,
                                        run.sourceEnd, run.text);
                                }
                                piece.sourceStart = sourceMap[from];
                                piece.sourceEnd = sourceMap[to];
                            }
                            line.push_back(std::move(piece));
                        }
                    }
                    runStart = runEnd;
                    if (runStart >= end)
                    {
                        break;
                    }
                }
                return line;
            };

            const std::size_t totalLength = text.size();
            std::size_t lineStart = 0;
            std::size_t lineIndex = 0;
            for (const UINT32 breakLength : breakLengths)
            {
                if (lineStart >= totalLength)
                {
                    break;
                }
                std::size_t length = std::max<std::size_t>(1, breakLength);
                if (lineStart + length > totalLength)
                {
                    length = totalLength - lineStart;
                }
                lines.push_back(buildLine(lineStart, length,
                    lineIndex > 0 && indentContinuation));
                lineStart += length;
                ++lineIndex;
            }
            if (lineStart < totalLength)
            {
                lines.push_back(buildLine(lineStart, totalLength - lineStart,
                    lineIndex > 0 && indentContinuation));
            }
            return lines;
        }
    }
    using namespace AppUiDetail;

    /** @brief 分屏中间的可拖动分隔条：细线与三个夹点提供明确的可拖提示。 */
    class SplitDivider final : public ZufyUI::UIElement
    {
    public:
        using RatioHandler = std::function<void(float)>;

        SplitDivider()
        {
            SetWidth(10.0f);
            SetMinWidth(10.0f);
            SetToolTip(L"拖动调整左右区域宽度，双击恢复等宽");
        }

        void SetRatioHandler(RatioHandler handler)
        {
            ratioHandler_ = std::move(handler);
        }

        ZufyUI::Size MeasureOverride(const ZufyUI::Size&) override
        {
            return ZufyUI::Size(GetWidth() > 0.0f ? GetWidth() : 10.0f, 0.0f);
        }

        void OnMouseEnter() override
        {
            hovered_ = true;
            RequestRepaint();
        }

        void OnMouseLeave() override
        {
            hovered_ = false;
            if (!dragging_)
            {
                RequestRepaint();
            }
        }

        void OnMouseDown(float x, float y) override
        {
            const auto now = GetTickCount64();
            if (lastDown_ && now - lastDown_ <= GetDoubleClickTime() && std::abs(y - lastY_) < 5)
            {
                lastDown_ = 0;
                Emit(-1);
                return;
            }
            lastY_ = y;
            lastDown_ = now;
            dragging_ = true;
            if (ZufyUI::Window* window = GetWindow())
            {
                window->SetMouseCapture(this);
            }
            SetCursor(LoadCursor(nullptr, IDC_SIZEWE));
            Emit(x);
            RequestRepaint();
        }

        void OnMouseMove(float x, float) override
        {
            SetCursor(LoadCursor(nullptr, IDC_SIZEWE));
            if (dragging_)
            {
                Emit(x);
            }
        }

        void OnMouseUp(float x, float) override
        {
            if (dragging_)
            {
                Emit(x);
                dragging_ = false;
                if (ZufyUI::Window* window = GetWindow())
                {
                    window->ReleaseMouseCapture(this);
                }
                RequestRepaint();
            }
        }

        void OnPointerCancel() override
        {
            dragging_ = false;
            hovered_ = false;
            if (ZufyUI::Window* window = GetWindow())
            {
                window->ReleaseMouseCapture(this);
            }
            RequestRepaint();
        }

        void Draw(ID2D1RenderTarget* renderTarget) override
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
            const ZufyUI::Color border = theme.Get(ZufyUI::ThemeRole::Border);
            const ZufyUI::Color color = (hovered_ || dragging_)
                ? ZufyUI::Color::Lerp(border, accent, 0.75f)
                : border;

            ID2D1SolidColorBrush* brush = nullptr;
            const D2D1_COLOR_F dc = D2D1::ColorF(color.r, color.g, color.b, color.a);
            if (FAILED(renderTarget->CreateSolidColorBrush(dc, &brush)) || brush == nullptr)
            {
                return;
            }

            const float cx = rect.x + rect.width * 0.5f;
            const float cy = rect.y + rect.height * 0.5f;
            const float half = dragging_ ? 42.0f : (hovered_ ? 32.0f : 20.0f);
            const float radius = hovered_ || dragging_ ? 2.5f : 1.75f;
            brush->SetColor((hovered_ || dragging_ ? color :
                ZufyUI::Color::Lerp(border, theme.Get(ZufyUI::ThemeRole::TextSecondary), 0.50f)).ToD2D());
            renderTarget->FillRoundedRectangle(D2D1::RoundedRect(
                D2D1::RectF(cx - radius, cy - half, cx + radius, cy + half), radius, radius), brush);
            brush->Release();
        }

    private:
        void Emit(float x)
        {
            if (ratioHandler_)
            {
                ratioHandler_(x);
            }
        }

        ULONGLONG lastDown_ = 0;
        float lastY_ = 0;
        RatioHandler ratioHandler_;
        bool hovered_ = false;
        bool dragging_ = false;
    };

    // 在已折行的 DirectWrite 布局中为输入框留出精确宽度，保留字符索引和行高。
    class InlineTextSlot final : public Microsoft::WRL::RuntimeClass<
        Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IDWriteInlineObject>
    {
    public:
        explicit InlineTextSlot(float width) : width_(width) {}
        HRESULT STDMETHODCALLTYPE Draw(void*, IDWriteTextRenderer*, FLOAT, FLOAT,
            BOOL, BOOL, IUnknown*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE GetMetrics(DWRITE_INLINE_OBJECT_METRICS* metrics) override
        {
            *metrics = { width_, 0, 0, FALSE };
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE GetOverhangMetrics(DWRITE_OVERHANG_METRICS* metrics) override
        {
            *metrics = {};
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE GetBreakConditions(DWRITE_BREAK_CONDITION* before,
            DWRITE_BREAK_CONDITION* after) override
        {
            *before = *after = DWRITE_BREAK_CONDITION_NEUTRAL;
            return S_OK;
        }
    private:
        float width_;
    };

    // 中文输入法开启中文标点时，主键盘的 / 键会提交顿号。仅在行首判断触发符。
    static constexpr bool IsMarkdownSlash(wchar_t ch)
    {
        return ch == L'/' || ch == L'／' || ch == L'、';
    }

    static_assert(IsMarkdownSlash(L'/') && IsMarkdownSlash(L'／') && IsMarkdownSlash(L'、'));

    /** @brief 预览内联源码编辑框：Esc 退出编辑，内容无滚动时把滚轮交给预览滚动。 */
    class InlineSourceTextEdit final : public ZufyUI::TextEdit
    {
    public:
        std::function<void()> onEscape;
        std::function<void()> onCommit;
        /** @brief 光标位于编辑框最开头时按下退格：返回 true 表示宿主已合并到上一行并接管光标。 */
        std::function<bool()> onBackspaceAtStart;
        std::function<void(wchar_t)> onInput;
        /** @brief 方向键即将越出当前编辑框：由宿主决定是否跨片段切换；返回 false 交回默认移动。 */
        std::function<bool(int, int)> onNavigate;

        // 方向键进入的源码卡片先作为一个整体停靠。点击或移动插入点后恢复逐行编辑。
        bool navigatingBlock = false;
        void OnMouseDown(float x, float y) override
        {
            navigatingBlock = false;
            ZufyUI::TextEdit::OnMouseDown(x, y);
        }

        void OnChar(wchar_t ch) override
        {
            ZufyUI::TextEdit::OnChar(ch);
            if (onInput && std::wcschr(L" =*_`~)>$", ch)) onInput(ch);
        }

        void OnKeyDown(WPARAM key, LPARAM lParam) override
        {
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (key == VK_RETURN && ctrl && onCommit)
            {
                onCommit();
                return;
            }
            if (key == VK_BACK && !ctrl && !HasSelection() && GetCursorPosition() == 0
                && onBackspaceAtStart && onBackspaceAtStart())
            {
                return;
            }
            if (key == VK_ESCAPE && onEscape)
            {
                onEscape();
                return;
            }
            if (key != VK_UP && key != VK_DOWN) navigatingBlock = false;
            if (onNavigate && !ctrl && !(GetKeyState(VK_SHIFT) & 0x8000)
                && !(GetKeyState(VK_MENU) & 0x8000) && !HasSelection())
            {
                int dx = 0, dy = 0;
                if (key == VK_LEFT && GetCursorPosition() == 0) dx = -1;
                else if (key == VK_RIGHT
                    && GetCursorPosition() == static_cast<int>(GetText().size())) dx = 1;
                else if (key == VK_UP && (navigatingBlock || GetCursorLine() == 0)) dy = -1;
                else if (key == VK_DOWN && (navigatingBlock || GetCursorLine() == LineCount() - 1)) dy = 1;
                if ((dx != 0 || dy != 0) && onNavigate(dx, dy)) return;
            }
            ZufyUI::TextEdit::OnKeyDown(key, lParam);
            if (key == VK_RETURN && onInput) onInput(L'\n');
        }

        bool OnMouseWheel(float deltaX, float deltaY) override
        {
            if (GetMaxScrollOffsetY() <= 0.0f && !(GetKeyState(VK_SHIFT) & 0x8000))
            {
                return false;   // 让父级预览继续滚动
            }
            return ZufyUI::TextEdit::OnMouseWheel(deltaX, deltaY);
        }
    };

    /** @brief 表格单元格原地编辑框：Enter / Tab 提交、Esc 取消，内容无溢出时把滚轮交给预览滚动。 */
    class TableCellTextEdit final : public ZufyUI::TextEdit
    {
    public:
        std::function<void()> onCommit;
        std::function<void()> onCancel;
        std::function<void(bool)> onTab;
        std::function<void(int, int)> onNavigate;

        void OnKeyDown(WPARAM key, LPARAM lParam) override
        {
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (key == VK_RETURN)
            {
                if (onCommit)
                {
                    onCommit();
                }
                return;
            }
            if (key == VK_ESCAPE)
            {
                if (onCancel)
                {
                    onCancel();
                }
                return;
            }
            if (key == VK_TAB && !ctrl)
            {
                if (onTab)
                {
                    onTab(shift);
                }
                return;
            }
            if (!ctrl && !shift && onNavigate)
            {
                const bool left = key == VK_LEFT && !HasSelection() && GetCursorPosition() == 0;
                const bool right = key == VK_RIGHT && !HasSelection()
                    && GetCursorPosition() == static_cast<int>(GetText().size());
                if (left || right || key == VK_UP || key == VK_DOWN)
                {
                    onNavigate(right - left, (key == VK_DOWN) - (key == VK_UP));
                    return;
                }
            }
            ZufyUI::TextEdit::OnKeyDown(key, lParam);
        }

        bool OnMouseWheel(float deltaX, float deltaY) override
        {
            if (GetMaxScrollOffsetY() <= 0.0f && !(GetKeyState(VK_SHIFT) & 0x8000))
            {
                return false;   // 单行单元格无内部滚动时让父级预览继续滚动
            }
            return ZufyUI::TextEdit::OnMouseWheel(deltaX, deltaY);
        }
    };
}
