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

    namespace
    {
        const wchar_t* kAppTitle = L"EasyPad";
        constexpr int kAppIconResourceId = 101;
        /** @brief 工具栏快捷图标与大纲按钮共用的悬停参数：延迟触发 + 缓动过渡。 */
        constexpr float kHoverDelaySeconds = 0.035f;
        constexpr float kHoverTransitionSeconds = 0.12f;

        /** @brief 统一悬浮交互：鼠标停留 35ms 后高亮，并用 120ms 缓动渐变。 */
        void ApplyHoverTiming(const std::shared_ptr<ZufyUI::Button>& button)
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

        ZufyUI::FontSpec MakeFont(float size, bool bold = false, bool italic = false,
            fonts::Role role = fonts::Role::UI, const std::wstring& familyOverride = L"")
        {
            return fonts::make(size, bold, italic, role, familyOverride);
        }

        ZufyUI::Color Transparent()
        {
            return ZufyUI::Color::FromArgb(0, 0, 0, 0);
        }

        ZufyUI::Color WithAlpha(ZufyUI::Color color, float alpha)
        {
            color.a = alpha;
            return color;
        }

        /** @brief 标签填充与文字色：带颜色时以该色填充并推导可读文字色，否则回传调用方的默认色。 */
        void TabFillColors(uint32_t tabColor, bool dark,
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

        int MixChannel(int from, int to, float amount)
        {
            const int a = from & 0xFF;
            const int b = to & 0xFF;
            return static_cast<int>(a + (b - a) * amount + 0.5f);
        }

        int MixRgb(int from, int to, float amount)
        {
            const int red = MixChannel(from, to, amount);
            const int green = MixChannel(from >> 8, to >> 8, amount);
            const int blue = MixChannel(from >> 16, to >> 16, amount);
            return red | (green << 8) | (blue << 16);
        }

        ZufyUI::Color FromRgb(int rgb, float alpha = 1.0f)
        {
            return ZufyUI::Color::FromArgb(
                static_cast<uint8_t>(std::lround(alpha * 255.0f)),
                static_cast<uint8_t>(rgb & 0xFF),
                static_cast<uint8_t>((rgb >> 8) & 0xFF),
                static_cast<uint8_t>((rgb >> 16) & 0xFF));
        }

        /** @brief 以 0xRRGGBB 形式声明设计规范色值，避免与 Scintilla 的 BGR 编码混淆。 */
        ZufyUI::Color FromHex(int rrggbb, float alpha = 1.0f)
        {
            return ZufyUI::Color::FromArgb(
                static_cast<uint8_t>(std::lround(alpha * 255.0f)),
                static_cast<uint8_t>((rrggbb >> 16) & 0xFF),
                static_cast<uint8_t>((rrggbb >> 8) & 0xFF),
                static_cast<uint8_t>(rrggbb & 0xFF));
        }

        /** @brief 将主窗口居中到主显示器工作区，并在窗口超出工作区时收缩到边界内。 */
        void CenterMainWindow(HWND hwnd)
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
        std::string ExpandSearchQuery(const std::string& query, bool newlineMode)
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
        std::wstring LongestToken(const std::wstring& text)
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
        bool SupportsMarkdownEditing(TextLanguage language)
        {
            return language == TextLanguage::MARKDOWN || language == TextLanguage::PLAIN_TEXT;
        }

        EditorHost::TextSearchOptions ToEditorSearchOptions(const SearchOptions& options)
        {
            EditorHost::TextSearchOptions editorOptions;
            editorOptions.matchCase = options.matchCase;
            editorOptions.wholeWord = options.wholeWord;
            editorOptions.newlineMode = options.newlineMode;
            editorOptions.useRegex = options.useRegex;
            return editorOptions;
        }

        /** @brief 打开查找时优先使用编辑器中的单行选区作为初始查询词。 */
        std::wstring PreferredSearchQuery(EditorHost* editor, const std::wstring& fallback)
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

        COLORREF ToColorRef(const ZufyUI::Color& color)
        {
            return RGB(
                static_cast<int>(std::lround(color.r * 255.0f)),
                static_cast<int>(std::lround(color.g * 255.0f)),
                static_cast<int>(std::lround(color.b * 255.0f)));
        }

        /** @brief 主题 JSON 的导入/导出文件选择框。 */
        std::wstring BrowseThemeFile(HWND owner, bool save)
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
        ZufyUI::Theme BuildChromeTheme(const ThemeConfig& config)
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
        EditorPalette BuildEditorPalette(const ThemeConfig& config)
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

        UiPalette BuildUiPalette(const ThemeConfig& config)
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

        std::wstring Utf8ToWide(const std::string& text)
        {
            return text::utf8ToWide(text);
        }

        std::wstring FileNameOf(const std::wstring& path)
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

        std::wstring ParentPathOf(const std::wstring& path)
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

        TextLanguage LanguageOfPath(const std::wstring& path)
        {
            return text::detectLanguageFromName(text::wideToUtf8(FileNameOf(path)));
        }

        bool IsImageFile(const std::wstring& path)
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

        std::wstring LanguageExtensionWide(TextLanguage language)
        {
            return Utf8ToWide(text::languageExtension(language));
        }

        std::vector<ZufyUI::FileFilter> BuildFilters(TextLanguage language, bool forSave)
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

        std::filesystem::path EnsureExtension(const std::filesystem::path& path, TextLanguage language)
        {
            if (path.has_extension())
            {
                return path;
            }
            std::filesystem::path result = path;
            result += LanguageExtensionWide(language);
            return result;
        }

        bool StartsWithListMarker(const std::wstring& text)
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
        float MeasurePreviewTextWidth(const std::wstring& text, const ZufyUI::FontSpec& font)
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
        float MeasurePreviewSpaceWidth(const ZufyUI::FontSpec& font)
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
        std::vector<UINT32> MeasurePreviewLineBreaks(const std::wstring& text,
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
        float EstimatePreviewRunsUpperWidth(const std::vector<ZufyUI::TextRun>& runs)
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

        std::vector<std::vector<ZufyUI::TextRun>> WrapPreviewRuns(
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

    /** @brief 分屏中间的可拖动分隔条：细线与三个夹点提供明确的可拖提示。 */
    class SplitDivider final : public ZufyUI::UIElement
    {
    public:
        using RatioHandler = std::function<void(float)>;

        SplitDivider()
        {
            SetWidth(10.0f);
            SetMinWidth(10.0f);
            SetToolTip(L"拖动调整左右区域宽度");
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
            (void)y;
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

    namespace
    {
        /** @brief 预览内联编辑卡片：源码编辑框在上方，实时渲染结果在下方。 */
        struct PreviewInlineCard
        {
            int line = -1;              /**< 卡片占用的预览输出行。 */
            bool math = false;          /**< true = 数学公式，false = Mermaid 图表。 */
            bool blockEdit = false;     /**< true = 所见即所得 Markdown 块源码编辑卡片。 */
            bool valid = false;         /**< 源码是否通过语法校验。 */
            bool hasRenderable = false; /**< 是否具备可绘制的排版 / 图表数据。 */
            bool isFlowchart = false;
            std::wstring label;
            std::wstring statusText;
            float editorHeight = 0.0f;
            float previewHeight = 0.0f;
            float height = 0.0f;
            MathTypeset formula;
            MermaidFlowchart chart;
            MermaidLayout flowLayout;
            MermaidSequence sequence;
            MermaidSequenceLayout sequenceLayout;
        };

        constexpr float kInlineCardPadX = 14.0f;
        constexpr float kInlineCardPadTop = 12.0f;
        constexpr float kInlineCardPadBottom = 14.0f;
        constexpr float kInlineHeaderHeight = 24.0f;
        constexpr float kInlineDividerGap = 8.0f;
        constexpr float kInlinePreviewGap = 10.0f;
        constexpr float kInlineCardLinePad = 4.0f;
        constexpr float kInlineEditorLineHeight = 24.0f;
        constexpr float kInlineCopyButtonWidth = 46.0f;
        constexpr float kInlineCopyButtonHeight = 20.0f;

        struct InlineCardGeometry
        {
            float editorY = 0.0f;
            float dividerY = 0.0f;
            float previewY = 0.0f;
            float height = 0.0f;
        };

        InlineCardGeometry ComputeInlineCardGeometry(float editorHeight, float previewHeight)
        {
            InlineCardGeometry geometry;
            geometry.editorY = kInlineCardPadTop + kInlineHeaderHeight;
            geometry.dividerY = geometry.editorY + editorHeight + kInlineDividerGap;
            geometry.previewY = geometry.dividerY + 1.0f + kInlinePreviewGap;
            geometry.height = geometry.previewY + previewHeight + kInlineCardPadBottom;
            return geometry;
        }

        /** @brief 由内联源码草稿计算校验结果、实时预览内容与卡片尺寸。 */
        PreviewInlineCard BuildInlineCardForSource(const std::wstring& source, MarkdownObjectKind kind,
            float innerWidth, int line)
        {
            PreviewInlineCard card;
            card.line = line;
            card.math = kind != MarkdownObjectKind::MERMAID;
            card.label = card.math ? L"数学公式" : L"mermaid";
            const std::string sourceUtf8 = text::wideToUtf8(source);
            const std::string trimmed = trimMarkdownObjectSource(sourceUtf8);

            int lineCount = 1;
            for (const wchar_t ch : source)
            {
                if (ch == L'\n')
                {
                    ++lineCount;
                }
            }
            card.editorHeight = std::clamp(12.0f + static_cast<float>(lineCount)
                * kInlineEditorLineHeight, 48.0f, 220.0f);

            if (card.math)
            {
                const LatexMathValidation validation = validateLatexMath(sourceUtf8);
                card.valid = validation.valid;
                card.statusText = validation.message;
                if (card.valid && !trimmed.empty())
                {
                    const float fontSize = kind == MarkdownObjectKind::MATH_DISPLAY ? 19.0f : 18.0f;
                    MathTypeset formula = typesetLatexMath(text::utf8ToWide(trimmed), fontSize);
                    if (formula.valid() && formula.width > 0.0f)
                    {
                        card.formula = std::move(formula);
                        card.hasRenderable = true;
                        card.previewHeight = std::max(28.0f, card.formula.ascent
                            + card.formula.descent + 6.0f);
                    }
                    else
                    {
                        card.valid = false;
                        card.statusText = L"公式暂时无法排版，请检查 LaTeX 写法。";
                        card.previewHeight = 40.0f;
                    }
                }
                else
                {
                    card.previewHeight = card.valid ? 40.0f : 44.0f;
                }
            }
            else
            {
                const MermaidValidationResult validation = validateMermaidSource(sourceUtf8);
                card.valid = validation.valid;
                card.statusText = validation.message;
                if (validation.valid)
                {
                    const float maxWidth = std::max(80.0f, innerWidth);
                    bool rendered = false;
                    if (validation.flowchart)
                    {
                        MermaidFlowchart chart;
                        if (parseMermaidFlowchart(sourceUtf8, chart))
                        {
                            MermaidLayout layout = layoutMermaidFlowchart(chart, maxWidth);
                            if (layout.width > 0.0f && !layout.nodes.empty())
                            {
                                card.chart = std::move(chart);
                                card.flowLayout = std::move(layout);
                                card.isFlowchart = true;
                                card.hasRenderable = true;
                                card.previewHeight = std::max(40.0f, card.flowLayout.height + 4.0f);
                                rendered = true;
                            }
                        }
                    }
                    else
                    {
                        MermaidSequence sequence;
                        if (parseMermaidSequence(sourceUtf8, sequence))
                        {
                            MermaidSequenceLayout layout = layoutMermaidSequence(sequence, maxWidth);
                            if (layout.width > 0.0f && !layout.centerX.empty())
                            {
                                card.sequence = std::move(sequence);
                                card.sequenceLayout = std::move(layout);
                                card.isFlowchart = false;
                                card.hasRenderable = true;
                                card.previewHeight = std::max(40.0f,
                                    card.sequenceLayout.height + 4.0f);
                                rendered = true;
                            }
                        }
                    }
                    if (!rendered)
                    {
                        card.valid = false;
                        card.statusText = L"图表解析失败，请检查节点与连线语法。";
                        card.previewHeight = 44.0f;
                    }
                }
                else
                {
                    card.previewHeight = 44.0f;
                }
            }
            card.height = ComputeInlineCardGeometry(card.editorHeight, card.previewHeight).height;
            return card;
        }

        /** @brief 所见即所得块编辑卡片：上方为 Markdown 源码编辑框，下方提示完成方式。 */
        PreviewInlineCard BuildBlockEditCard(const std::wstring& source, const std::wstring& label,
            int line)
        {
            PreviewInlineCard card;
            card.line = line;
            card.math = false;
            card.blockEdit = true;
            card.label = label;
            card.valid = true;
            card.hasRenderable = false;
            int lineCount = 1;
            for (const wchar_t ch : source)
            {
                if (ch == L'\n')
                {
                    ++lineCount;
                }
            }
            card.editorHeight = std::clamp(12.0f + static_cast<float>(lineCount)
                * kInlineEditorLineHeight, 48.0f, 320.0f);
            card.previewHeight = 26.0f;
            card.height = ComputeInlineCardGeometry(card.editorHeight, card.previewHeight).height;
            return card;
        }

        /** @brief 可编辑源块类型对应的卡片标题。 */
        std::wstring EditableBlockCardLabel(MarkdownEditBlockKind kind)
        {
            switch (kind)
            {
            case MarkdownEditBlockKind::HEADING:
                return L"Markdown \u00B7 \u6807\u9898";
            case MarkdownEditBlockKind::LIST:
                return L"Markdown \u00B7 \u5217\u8868\u9879";
            case MarkdownEditBlockKind::QUOTE:
                return L"Markdown \u00B7 \u5F15\u7528\u5757";
            case MarkdownEditBlockKind::CODE:
                return L"Markdown \u00B7 \u4EE3\u7801\u5757";
            case MarkdownEditBlockKind::TABLE:
                return L"Markdown \u00B7 \u8868\u683C";
            case MarkdownEditBlockKind::HORIZONTAL_RULE:
                return L"Markdown \u00B7 \u5206\u5272\u7EBF";
            case MarkdownEditBlockKind::FOOTNOTE:
                return L"Markdown \u00B7 \u811A\u6CE8";
            case MarkdownEditBlockKind::PARAGRAPH:
            default:
                return L"Markdown \u00B7 \u6BB5\u843D";
            }
        }

        /** @brief 表格编辑权限检查结果对应的中文提示。 */
        std::wstring TableEditPermissionMessage(TableEditPermission permission)
        {
            switch (permission)
            {
            case TableEditPermission::UNSUPPORTED_DOCUMENT:
                return L"无法修改表格：仅 Markdown 文档支持表格编辑。";
            case TableEditPermission::DOCUMENT_IS_LOCKED:
                return L"无法修改表格：当前文档已锁定为只读。";
            case TableEditPermission::FILE_IS_READ_ONLY:
                return L"无法修改表格：当前文件为只读，未获得写入权限。";
            case TableEditPermission::FILE_IS_NOT_WRITABLE:
                return L"无法修改表格：当前用户没有该文件的写入权限。";
            case TableEditPermission::PERMITTED:
            default:
                return {};
            }
        }

        /** @brief 预览中的嵌入图片（按占位行定位绘制）。 */
        struct PreviewEmbeddedImage
        {
            int line = 0;
            std::shared_ptr<ZufyUI::Image> image;
            float width = 0.0f;
            float height = 0.0f;
            std::wstring alt;
        };

        /** @brief 预览中的代码块（用于右上角复制 / 折叠按钮与底部展开提示）。 */
        struct PreviewEmbeddedCode
        {
            int firstLine = 0;
            int lastLine = 0;
            std::wstring text;
            int blockId = -1;
            bool folded = false;
            bool foldable = false;
            int totalLineCount = 0;
            int hiddenLineCount = 0;
            int footerLine = -1;   // 折叠状态下底部「展开全部」提示占据的预览行，-1 表示无
            std::wstring headerLabel;   // 代码语言标识（点击代码块时在左上角圆点右侧徽标中显示）
            ZufyUI::Color cardFill = ZufyUI::Color::FromArgb(255, 0xEF, 0xF5, 0xEA);
            ZufyUI::Color cardBorder = ZufyUI::Color::FromArgb(255, 0xDD, 0xE7, 0xD8);
        };

        // 代码块卡片与头部栏尺寸（BuildPreview 背景带与 PreviewTextEdit 叠绘共用同一组常量，保证几何严格一致）。
        constexpr float kCodeCardInsetLeft = 4.0f;
        constexpr float kCodeCardInsetRight = 6.0f;
        constexpr float kCodeCardPadTop = 2.0f;
        constexpr float kCodeCardPadBottom = 10.0f;
        constexpr float kCodeCardRadius = 10.0f;
        // 引用块：底色相对正文列左右各留对称外留白，块内文字再留内边距，不贴满容器边界。
        constexpr float kQuoteOuterInset = 10.0f;
        constexpr float kQuoteInnerPadX = 14.0f;
        constexpr float kQuoteTextLeft = 4.0f;      // 文本列左缘（与 TextEdit originX 一致）
        constexpr float kQuoteTextRight = 12.0f;    // 文本列右缘（与通用折行宽度 arrangedWidth - 16 一致）
        constexpr float kCodeHeaderLineMinHeight = 38.0f;
        constexpr float kCodeDotRadius = 4.5f;
        constexpr float kCodeDotSpacing = 15.0f;
        constexpr float kCodeDotFirstOffsetX = 18.0f;
        constexpr float kCodeBadgeOffsetX = 62.0f;
        constexpr float kCodeBadgeHeight = 28.0f;

        /** @brief 远程图片后台下载结果；析构函数省略：detached 线程可能在退出时仍写入。 */
        struct RemoteImageEntry
        {
            bool done = false;
            std::vector<unsigned char> bytes;
            int failedAttempts = 0;
            std::chrono::steady_clock::time_point retryAfter{};
        };

        std::mutex& RemoteImageMutex()
        {
            static std::mutex* mutex = new std::mutex();
            return *mutex;
        }

        std::unordered_map<std::wstring, RemoteImageEntry>& RemoteImageEntries()
        {
            static std::unordered_map<std::wstring, RemoteImageEntry>* entries =
                new std::unordered_map<std::wstring, RemoteImageEntry>();
            return *entries;
        }

        /** @brief 写入剪贴板（UTF-16 文本），返回是否成功。 */
        bool CopyTextToClipboard(const std::wstring& text)
        {
            if (!OpenClipboard(nullptr))
            {
                return false;
            }
            EmptyClipboard();
            const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
            HGLOBAL handle = GlobalAlloc(GMEM_MOVEABLE, bytes);
            bool copied = false;
            if (handle != nullptr)
            {
                if (void* data = GlobalLock(handle))
                {
                    std::memcpy(data, text.c_str(), bytes);
                    GlobalUnlock(handle);
                    copied = SetClipboardData(CF_UNICODETEXT, handle) != nullptr;
                }
                if (!copied)
                {
                    GlobalFree(handle);
                }
            }
            CloseClipboard();
            return copied;
        }

        /** @brief 读取剪贴板中的 Unicode 文本；无文本或打开失败时返回 false。 */
        bool ReadTextFromClipboard(std::wstring& text)
        {
            text.clear();
            if (!OpenClipboard(nullptr))
            {
                return false;
            }
            HANDLE handle = GetClipboardData(CF_UNICODETEXT);
            if (handle != nullptr)
            {
                if (const wchar_t* data = static_cast<const wchar_t*>(GlobalLock(handle)))
                {
                    text = data;
                    GlobalUnlock(handle);
                }
            }
            CloseClipboard();
            return handle != nullptr;
        }

        /** @brief 解码路径中的百分号转义（%20 等），非法转义原样保留。 */
        std::string PercentDecodePath(const std::string& input)
        {
            const auto hexValue = [](char ch) -> int
            {
                if (ch >= '0' && ch <= '9') return ch - '0';
                if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
                if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
                return -1;
            };
            std::string output;
            output.reserve(input.size());
            for (std::size_t i = 0; i < input.size(); ++i)
            {
                if (input[i] == '%' && i + 2 < input.size())
                {
                    const int high = hexValue(input[i + 1]);
                    const int low = hexValue(input[i + 2]);
                    if (high >= 0 && low >= 0)
                    {
                        output.push_back(static_cast<char>((high << 4) | low));
                        i += 2;
                        continue;
                    }
                }
                output.push_back(input[i]);
            }
            return output;
        }

        /** @brief 用 WinHTTP 同步下载 http/https 图片到内存；失败、非 200 或超限返回空。 */
        std::vector<unsigned char> DownloadRemoteImage(const std::wstring& url)
        {
            std::vector<unsigned char> result;
            URL_COMPONENTS parts{};
            parts.dwStructSize = sizeof(parts);
            wchar_t host[256] = {};
            wchar_t path[4096] = {};
            parts.lpszHostName = host;
            parts.dwHostNameLength = static_cast<DWORD>(std::size(host) - 1);
            parts.lpszUrlPath = path;
            parts.dwUrlPathLength = static_cast<DWORD>(std::size(path) - 1);
            if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &parts))
            {
                return result;
            }
            HINTERNET session = WinHttpOpen(L"EasyPad/2.8.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (session == nullptr)
            {
                session = WinHttpOpen(L"EasyPad/2.8.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            }
            if (session == nullptr)
            {
                return result;
            }
            WinHttpSetTimeouts(session, 4000, 4000, 8000, 12000);
            HINTERNET connection = WinHttpConnect(session, host, parts.nPort, 0);
            if (connection != nullptr)
            {
                const DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
                HINTERNET request = WinHttpOpenRequest(connection, L"GET", path, nullptr,
                    WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
                if (request != nullptr)
                {
                    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
                    WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirect,
                        sizeof(redirect));
                    if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
                        && WinHttpReceiveResponse(request, nullptr))
                    {
                        DWORD status = 0;
                        DWORD statusSize = sizeof(status);
                        WinHttpQueryHeaders(request,
                            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
                        if (status == HTTP_STATUS_OK)
                        {
                            bool valid = true;
                            for (;;)
                            {
                                DWORD available = 0;
                                if (!WinHttpQueryDataAvailable(request, &available) || available == 0)
                                {
                                    break;
                                }
                                if (result.size() + available > kRemoteImageMaxBytes)
                                {
                                    valid = false;
                                    break;
                                }
                                const std::size_t offset = result.size();
                                result.resize(offset + available);
                                DWORD read = 0;
                                if (!WinHttpReadData(request, result.data() + offset, available, &read))
                                {
                                    valid = false;
                                    break;
                                }
                                result.resize(offset + read);
                                if (read == 0)
                                {
                                    break;
                                }
                            }
                            if (!valid)
                            {
                                result.clear();
                            }
                        }
                    }
                    WinHttpCloseHandle(request);
                }
                WinHttpCloseHandle(connection);
            }
            WinHttpCloseHandle(session);
            return result;
        }

        /** @brief 在后台线程下载远程图片；完成后向主窗口投递 kRemoteImageMessage。 */
        void RequestRemoteImage(const std::wstring& url, HWND notifyWindow)
        {
            {
                std::lock_guard<std::mutex> lock(RemoteImageMutex());
                auto& entries = RemoteImageEntries();
                const auto existing = entries.find(url);
                if (existing != entries.end())
                {
                    const bool canRetry = existing->second.done && existing->second.bytes.empty()
                        && std::chrono::steady_clock::now() >= existing->second.retryAfter;
                    if (!canRetry)
                    {
                        return;
                    }
                    entries.erase(existing);
                }
                RemoteImageEntries().emplace(url, RemoteImageEntry{});
            }
            std::thread([url, notifyWindow]()
            {
                std::vector<unsigned char> bytes = DownloadRemoteImage(url);
                {
                    std::lock_guard<std::mutex> lock(RemoteImageMutex());
                    RemoteImageEntry& entry = RemoteImageEntries()[url];
                    entry.bytes = std::move(bytes);
                    entry.done = true;
                    if (entry.bytes.empty())
                    {
                        entry.failedAttempts = std::min(entry.failedAttempts + 1, 4);
                        entry.retryAfter = std::chrono::steady_clock::now()
                            + std::chrono::seconds(3 * entry.failedAttempts);
                    }
                }
                if (notifyWindow != nullptr)
                {
                    PostMessageW(notifyWindow, kRemoteImageMessage, 0, 0);
                }
            }).detach();
        }

        /** @brief 预览中的 Mermaid 流程图（按占位行定位绘制）。 */
        struct PreviewEmbeddedDiagram
        {
            int line = 0;
            MermaidFlowchart chart;
            MermaidLayout layout;
        };

        /** @brief 预览中的 Mermaid 时序图（按占位行定位绘制）。 */
        struct PreviewEmbeddedSequence
        {
            int line = 0;
            MermaidSequence sequence;
            MermaidSequenceLayout layout;
        };

        /** @brief 预览中的数学公式（行内或块级）。 */
        struct PreviewEmbeddedMath
        {
            int line = 0;
            float x = 0.0f;      /**< 行内公式相对内容左边界的偏移；块级公式忽略。 */
            bool display = false;
            MathTypeset formula;
        };

        /** @brief 无序列表项目符号：按整行文字的垂直中心叠绘，避免基线对齐造成偏上。 */
        struct PreviewEmbeddedBullet
        {
            int line = 0;
            float x = 0.0f;      /**< 相对内容左边界的偏移，由占位 Run 的宽度累加得到。 */
            float width = 0.0f;  /**< 构建预览时缓存的符号宽度，避免滚动时每帧重新测量。 */
            std::wstring glyph;
            ZufyUI::FontSpec font;
            ZufyUI::Color color;
        };

        /** @brief 任务列表复选框：按固定尺寸矢量叠绘，勾选前后不改变字体与行高。 */
        struct PreviewEmbeddedCheckbox
        {
            int line = 0;
            float x = 0.0f;
            float size = 0.0f;
            bool checked = false;
        };

        /** @brief 代码块 / 表格的渐显区域：按行范围绘制与背景同色的淡出遮罩。 */
        struct PreviewRevealBlock
        {
            int key = 0;
            int firstLine = 0;
            int lastLine = 0;
            float padTop = 0.0f;
            float padBottom = 0.0f;
            float radius = 4.0f;
        };

        /** @brief 在指定矩形内居中绘制单段文本（用于节点标签与连线标签）。 */
        void DrawPreviewTextInRect(ID2D1RenderTarget* rt, const std::wstring& text,
            const ZufyUI::FontSpec& font, const ZufyUI::Color& color,
            const ZufyUI::Rect& rect)
        {
            if (text.empty() || rt == nullptr || rect.width <= 1.0f || rect.height <= 1.0f)
            {
                return;
            }
            ZufyUI::FontManager& manager = ZufyUI::FontManager::Instance();
            IDWriteFactory* factory = manager.GetFactory();
            IDWriteTextFormat* format = manager.GetFormat(font);
            if (factory == nullptr || format == nullptr)
            {
                return;
            }
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                format, rect.width, rect.height, layout.GetAddressOf())) || !layout)
            {
                return;
            }
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (FAILED(rt->CreateSolidColorBrush(color.ToD2D(), brush.GetAddressOf())) || !brush)
            {
                return;
            }
            rt->DrawTextLayout(D2D1::Point2F(rect.x, rect.y), layout.Get(), brush.Get());
        }
    }

    /** @brief 只读预览文本控件：正文在卡片内居中，纵向滚动条固定在卡片最右侧。 */
    class PreviewTextEdit final : public ZufyUI::TextEdit
    {
    public:
        PreviewTextEdit()
        {
            // 正文区通过左右 margin 居中收窄，滚动条需越过正文边界贴到卡片最右侧显示，
            // 因此作为浮层（DrawAfterLayout）绘制，避免被子元素边界裁掉。
            SetVerticalScrollBarOverlay(true);
        }

        struct SearchMark
        {
            int line, column, length;
            bool current;
        };

        void SetSearchMarks(std::vector<SearchMark> marks)
        {
            auto lock = GuardRender();
            searchMarks_ = std::move(marks);
            RequestRepaint();
        }

        // 叠画在预览字形上，不重写富文本，不触发行内编辑或改变换行。
        void DrawSearchMarks(ID2D1RenderTarget* target)
        {
            if (searchMarks_.empty()) return;
            int first = 0, last = 0;
            GetVisibleLineRange(first, last);
            auto it = std::lower_bound(searchMarks_.begin(), searchMarks_.end(), first,
                [](const SearchMark& mark, int line) { return mark.line < line; });
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (FAILED(target->CreateSolidColorBrush(D2D1::ColorF(0xffc107, 0.32f),
                brush.GetAddressOf()))) return;
            for (; it != searchMarks_.end() && it->line <= last; ++it)
            {
                ZufyUI::Rect rect{};
                float spare = 0;
                if (!GetRichTextRangeRect(it->line, it->column, it->length, rect, spare)) continue;
                brush->SetColor(it->current ? D2D1::ColorF(0xff8400, 0.55f)
                                            : D2D1::ColorF(0xffd12b, 0.32f));
                target->FillRectangle(rect.ToD2D(), brush.Get());
            }
        }

        std::vector<SearchMark> searchMarks_;

        // 等待侧栏或窗口尺寸稳定后再重排 Markdown，浮层位置则每帧更新。
        std::function<void()> onWidthChanged;

        /** @brief 由窗口覆盖层绘制预览区右上角「复制」按钮，避免被正文区域裁剪。 */
        void DrawPreviewCopyOverlay(ID2D1RenderTarget* renderTarget)
        {
            DrawPreviewCopyButton(renderTarget);
        }

        /** @brief 内联卡片被按下（保持编辑态并把焦点还给源码编辑框）。 */
        std::function<void()> onInlineCardPressed;

        /** @brief 普通文本行内编辑期间点击编辑框外：请求宿主提交并退出。 */
        std::function<void()> onInlineLineEditDismiss;
        std::function<void(int, wchar_t)> onLineStartSlash;

        void OnChar(wchar_t ch) override
        {
            if (IsMarkdownSlash(ch) && !HasSelection() && GetCursorColumn() == 0 && onLineStartSlash)
            {
                onLineStartSlash(GetCursorLine(), ch);
                return;
            }
            ZufyUI::TextEdit::OnChar(ch);
        }

        /** @brief 点击代码块右上角「折叠 / 展开」按钮，参数为代码块 blockId。 */
        std::function<void(int)> onToggleCodeFold;

        /** @brief 单击表格单元格：tableId + row + column，由宿主进入单元格原地编辑。 */
        std::function<void(int, int, int)> onTableCellClicked;

        /** @brief 单元格编辑期间点击编辑框外：请求宿主提交并退出单元格编辑。 */
        std::function<void()> onTableCellEditCommitRequested;

        /** @brief 挂载表格单元格编辑框子控件。 */
        void SetCellEditor(std::shared_ptr<ZufyUI::TextEdit> editor)
        {
            auto _rg = GuardRender();
            cellEditor_ = std::move(editor);
            if (cellEditor_)
            {
                cellEditor_->SetParent(this);
                cellEditor_->SetVisible(false);
                if (GetWindow() != nullptr)
                {
                    cellEditor_->AttachWindowRecursive(GetWindow());
                }
            }
            MarkChildrenDirty();
            RefreshChildren();
        }

        /** @brief 进入单元格编辑：记录目标单元格并显示覆盖在单元格上方的编辑框。 */
        void BeginCellEdit(int tableId, int row, int column)
        {
            auto _rg = GuardRender();
            cellEditTableId_ = tableId;
            cellEditRow_ = row;
            cellEditColumn_ = column;
            lastCellEditorRect_ = {};
            ClearTableSelection();
            if (cellEditor_)
            {
                cellEditor_->SetVisible(true);
            }
            ZufyUI::Rect cell;
            bool header = false;
            if (TableCellRectForEdit(tableId, row, column, cell, header))
                EnsureEditRectVisible(cell);
            ArrangeCellEditor();
            RequestRepaint();
        }

        /** @brief 退出单元格编辑并隐藏覆盖编辑框（预览内容由宿主决定是否重建）。 */
        void ClearCellEdit()
        {
            auto _rg = GuardRender();
            cellEditTableId_ = -1;
            cellEditRow_ = 0;
            cellEditColumn_ = 0;
            lastCellEditorRect_ = {};
            if (cellEditor_)
            {
                cellEditor_->SetVisible(false);
            }
            RequestRepaint();
        }

        bool IsCellEditActive() const { return cellEditTableId_ >= 0; }
        bool IsInlineLineEditActive() const { return inlineLineEditActive_; }

        int ClickedGlyph() const { return clickedGlyph_; }

        bool BeginInlineSpanEdit(int line, int column, int length, const ZufyUI::TextRun& run,
            bool unchangedPlain)
        {
            auto _rg = GuardRender();
            ZufyUI::Rect original;
            float spare = 0.0f;
            if (!inlineEditor_ || !GetRichTextRangeRect(line, column, length, original, spare))
                return false;
            inlineLineEditActive_ = inlineLineEditSpanMode_ = true;
            inlineLineEditFirst_ = line;
            inlineRange_ = { static_cast<UINT32>(column), static_cast<UINT32>(length) };
            inlineOriginalWidth_ = original.width;
            inlineMaxWidth_ = original.width + std::max(0.0f, spare - 12.0f);
            inlineEditor_->SetBaseFont(run.font);
            inlineEditor_->SetTextColor(run.color);
            inlineEditor_->SetCursorColor(run.color);
            inlineEditor_->SetInlineRowHeight(original.height);
            inlineEditor_->SetVisible(true);
            SetInlineSpanWidth(unchangedPlain ? original.width
                : MeasurePreviewTextWidth(inlineEditor_->GetText(), run.font));
            return true;
        }

        void UpdateInlineEditLayout()
        {
            auto _rg = GuardRender();
            if (!inlineLineEditActive_ || !inlineEditor_) return;
            if (inlineEditor_->LineCount() > 1)
                SetInlineEditHeight(inlineLineEditFirst_, inlineEditor_->GetContentHeight());
            else
                SetInlineEditHeight(-1, 0.0f);
            if (!inlineLineEditSpanMode_)
            {
                ArrangeInlineEditor();
                EnsureInlineLineEditVisible();
                return;
            }
            // 按最长视觉行计算宽度，避免多行文本把换行符计入宽度。
            const std::wstring text = inlineEditor_->GetText();
            const ZufyUI::FontSpec font = inlineEditor_->GetBaseFont();
            float desired = 0.0f;
            for (std::size_t start = 0; start <= text.size();)
            {
                const std::size_t newline = text.find(L'\n', start);
                const std::size_t length = (newline == std::wstring::npos
                    ? text.size() : newline) - start;
                desired = std::max(desired,
                    MeasurePreviewTextWidth(text.substr(start, length), font));
                if (newline == std::wstring::npos)
                {
                    break;
                }
                start = newline + 1;
            }
            if (desired >= inlineMaxWidth_ && inlineWidth_ == inlineMaxWidth_)
            {
                // 宽度已达上限时仍要响应 Enter 新增行带来的高度变化。
                lastInlineEditorRect_ = {};
                ArrangeInlineEditor();
                EnsureInlineLineEditVisible();
                RequestRepaint();
                return;
            }
            SetInlineSpanWidth(desired);
            EnsureInlineLineEditVisible();
        }

        void SetInlineSpanWidth(float desired)
        {
            inlineWidth_ = std::max(1.0f, std::min(desired, inlineMaxWidth_));
            const auto slot = Microsoft::WRL::Make<InlineTextSlot>(inlineWidth_);
            SetRichInlineObject(inlineLineEditFirst_, inlineRange_, slot.Get());
            lastInlineEditorRect_ = {};
            ArrangeInlineEditor();
            inlineEditor_->EnsureCursorVisible();
            RequestRepaint();
        }

        /** @brief 计算指定预览行行首标记前缀（列表符号 / 引用缩进 / 任务复选框）的像素宽度。 */
        float InlineLinePrefixWidth(int line) const
        {
            float width = 0.0f;
            for (const ZufyUI::TextRun& run : GetRichLineRuns(line))
            {
                if (run.markerPrefix || run.taskCheckbox)
                {
                    width += MeasurePreviewTextWidth(run.text, run.font);
                    continue;
                }
                bool allSpace = !run.text.empty();
                for (wchar_t ch : run.text)
                {
                    if (ch != L' ' && ch != L'\t' && ch != L'\u3000')
                    {
                        allSpace = false;
                        break;
                    }
                }
                if (!allSpace)
                {
                    break;
                }
                width += MeasurePreviewTextWidth(run.text, run.font);
            }
            return width;
        }

        /** @brief 在指定预览行范围上显示无卡片包装的普通文本行内编辑框。 */
        void BeginInlineLineEdit(int firstLine, int lastLine, float leftInset, float rightInset = 0.0f)
        {
            auto _rg = GuardRender();
            inlineLineEditActive_ = true;
            inlineLineEditFirst_ = firstLine;
            inlineLineEditLast_ = lastLine;
            inlineLineEditInset_ = std::max(0.0f, leftInset);
            inlineLineEditRightInset_ = std::max(0.0f, rightInset);
            lastInlineEditorRect_ = {};
            if (inlineEditor_)
            {
                inlineEditor_->SetVisible(true);
            }
            ArrangeInlineEditor();
            EnsureInlineLineEditVisible();
            RequestRepaint();
        }

        /** @brief 退出普通文本行内编辑并隐藏覆盖编辑框。 */
        void ClearInlineLineEdit()
        {
            auto _rg = GuardRender();
            if (!inlineLineEditActive_)
            {
                return;
            }
            inlineLineEditActive_ = false;
            SetInlineEditHeight(-1, 0.0f);
            inlineLineEditFirst_ = 0;
            inlineLineEditLast_ = 0;
            inlineLineEditInset_ = 0.0f;
            inlineLineEditRightInset_ = 0.0f;
            inlineLineEditSpanMode_ = false;
            SetRichInlineObject(-1, {}, nullptr);
            if (inlineEditor_) inlineEditor_->SetInlineRowHeight(0.0f);
            lastInlineEditorRect_ = {};
            if (inlineEditor_ && !inlineCardPresent_)
            {
                inlineEditor_->SetVisible(false);
            }
            RequestRepaint();
        }

        /** @brief 让单元格编辑框跟随表格单元格位置与滚动偏移。 */
        void ArrangeCellEditor()
        {
            if (!cellEditor_ || cellEditTableId_ < 0)
            {
                return;
            }
            ZufyUI::Rect cellRect;
            bool header = false;
            if (!TableCellRectForEdit(cellEditTableId_, cellEditRow_, cellEditColumn_,
                    cellRect, header))
            {
                return;
            }
            const ZufyUI::Rect target(cellRect.x + 5.0f, cellRect.y + 4.0f,
                std::max(20.0f, cellRect.width - 10.0f), std::max(20.0f, cellRect.height - 8.0f));
            if (std::fabs(target.x - lastCellEditorRect_.x) < 0.25f
                && std::fabs(target.y - lastCellEditorRect_.y) < 0.25f
                && std::fabs(target.width - lastCellEditorRect_.width) < 0.25f
                && std::fabs(target.height - lastCellEditorRect_.height) < 0.25f)
            {
                return;
            }
            lastCellEditorRect_ = target;
            cellEditor_->Arrange(target);
        }

        /** @brief 挂载内联源码编辑框子控件。 */
        void SetInlineEditor(std::shared_ptr<ZufyUI::TextEdit> editor)
        {
            auto _rg = GuardRender();
            inlineEditor_ = std::move(editor);
            if (inlineEditor_)
            {
                inlineEditor_->SetParent(this);
                inlineEditor_->SetVisible(false);
                if (GetWindow() != nullptr)
                {
                    inlineEditor_->AttachWindowRecursive(GetWindow());
                }
            }
            MarkChildrenDirty();
            RefreshChildren();
        }

        /** @brief 设置当前活动的内联编辑卡片；不重置已经就位的源码编辑框内容。 */
        void SetInlineCard(PreviewInlineCard card, std::wstring source)
        {
            auto _rg = GuardRender();
            inlineLineEditActive_ = false;
            inlineLineEditSpanMode_ = false;
            SetRichInlineObject(-1, {}, nullptr);
            if (inlineEditor_) inlineEditor_->SetInlineRowHeight(0.0f);
            inlineCard_ = std::move(card);
            inlineCardPresent_ = inlineCard_.line >= 0;
            inlineSourceText_ = std::move(source);
            hoveredInlineCopy_ = false;
            inlineCopyFeedbackTimer_ = 0.0f;
            if (inlineEditor_)
            {
                inlineEditor_->SetVisible(inlineCard_.line >= 0);
            }
            ArrangeInlineEditor();
            RequestRepaint();
        }

        /** @brief 清除内联卡片并隐藏源码编辑框。 */
        void ClearInlineCard()
        {
            auto _rg = GuardRender();
            inlineCard_ = PreviewInlineCard{};
            inlineCardPresent_ = false;
            inlineSourceText_.clear();
            hoveredInlineCopy_ = false;
            inlineCopyFeedbackTimer_ = 0.0f;
            if (!inlineLineEditActive_)
            {
                lastInlineEditorRect_ = {};
                if (inlineEditor_)
                {
                    inlineEditor_->SetVisible(false);
                }
            }
            RequestRepaint();
        }

        /** @brief 源码草稿变化：更新实时预览内容与卡片高度，保持编辑框内容与焦点。 */
        void UpdateInlineCard(const PreviewInlineCard& card, const std::wstring& source)
        {
            auto _rg = GuardRender();
            inlineCard_ = card;
            inlineCardPresent_ = card.line >= 0;
            inlineSourceText_ = source;
            if (card.line >= 0 && card.line < static_cast<int>(richMinHeights_.size()))
            {
                const float target = card.height + kInlineCardLinePad * 2.0f;
                if (std::fabs(richMinHeights_[static_cast<std::size_t>(card.line)] - target) > 0.05f)
                {
                    richMinHeights_[static_cast<std::size_t>(card.line)] = target;
                    ZufyUI::TextEdit::SetRichLineMinHeights(richMinHeights_);
                }
            }
            ArrangeInlineEditor();
            RequestRepaint();
        }

        /** @brief 保存并下发预览富文本最小行高，同时保留副本供卡片高度动态更新。 */
        void SetLineMinHeights(std::vector<float> heights)
        {
            richMinHeights_ = heights;
            ZufyUI::TextEdit::SetRichLineMinHeights(std::move(heights));
        }

        /** @brief 滚动预览使当前内联卡片完整可见，避免展开的实时预览落在窗口下方。 */
        void EnsureInlineCardVisible()
        {
            if (!inlineCardPresent_ || inlineCard_.line < 0 || inlineCard_.height <= 0.0f)
            {
                return;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            if (area.height <= 1.0f)
            {
                return;
            }
            const ZufyUI::Rect card = InlineCardClientRect();
            constexpr float margin = 12.0f;
            float delta = 0.0f;
            if (card.height >= area.height - margin * 2.0f)
            {
                // 卡片本身高于视口：优先让源码编辑区停在视口顶部。
                delta = card.y - (area.y + margin);
            }
            else if (card.y < area.y + margin)
            {
                delta = card.y - (area.y + margin);
            }
            else if (card.y + card.height > area.y + area.height - margin)
            {
                delta = card.y + card.height - (area.y + area.height - margin);
            }
            if (std::fabs(delta) > 0.5f)
            {
                SnapScrollOffsetY(std::max(0.0f, GetScrollOffsetY() + delta));
            }
        }

        /** @brief 点击是否落在当前内联卡片（含源码编辑区与渲染预览区）范围内。 */
        bool IsPointInInlineCard(float x, float y)
        {
            if (!inlineCardPresent_ || inlineCard_.line < 0)
            {
                return false;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            if (x < area.x || x > area.x + area.width || y < area.y || y > area.y + area.height)
            {
                return false;
            }
            const ZufyUI::Rect card = InlineCardClientRect();
            return x >= card.x && x <= card.x + card.width
                && y >= card.y && y <= card.y + card.height;
        }

        /** @brief 设置当前激活（语言徽标可见）的代码块 blockId，-1 表示全部隐藏。 */
        void SetActiveCodeBlockId(int blockId)
        {
            if (activeCodeBlockId_ == blockId)
            {
                return;
            }
            activeCodeBlockId_ = blockId;
            RequestRepaint();
        }

        /** @brief 当前激活的代码块 blockId（-1 表示无）。 */
        int GetActiveCodeBlockId() const { return activeCodeBlockId_; }

        /** @brief 设置需要叠加绘制的嵌入图片、流程图、时序图、公式、列表符号与代码块复制按钮。 */
        void SetEmbeddedBlocks(std::vector<PreviewEmbeddedImage> images,
            std::vector<PreviewEmbeddedDiagram> diagrams,
            std::vector<PreviewEmbeddedSequence> sequences,
            std::vector<PreviewEmbeddedMath> math,
            std::vector<PreviewEmbeddedBullet> bullets,
            std::vector<PreviewEmbeddedCode> codeBlocks,
            std::vector<PreviewEmbeddedCheckbox> checkboxes,
            std::vector<int> ruleLines)
        {
            auto _rg = GuardRender();
            embeddedImages_ = std::move(images);
            embeddedDiagrams_ = std::move(diagrams);
            embeddedSequences_ = std::move(sequences);
            embeddedMath_ = std::move(math);
            embeddedBullets_ = std::move(bullets);
            embeddedCode_ = std::move(codeBlocks);
            if (activeCodeBlockId_ >= 0
                && std::none_of(embeddedCode_.begin(), embeddedCode_.end(),
                    [this](const PreviewEmbeddedCode& block)
                    {
                        return block.blockId == activeCodeBlockId_;
                    }))
            {
                activeCodeBlockId_ = -1;
            }
            embeddedCheckboxes_ = std::move(checkboxes);
            ruleLines_ = std::move(ruleLines);
            hoveredCodeBlock_ = -1;
            hoveredCodeFoldBlock_ = -1;
            hoveredCodeFooterBlock_ = -1;
            copiedCodeBlock_ = -1;
            copyFeedbackTimer_ = 0.0f;
            RequestRepaint();
        }

        /** @brief 更新代码块/表格渐显区域；新建区块从透明渐入，已有区块保持完成态。
         *  @param resetAll true 表示文档切换/首次加载，全部区块重新渐显；false 仅新增区块渐显，
         *                  主题 / 排版 / 窗口尺寸变化不重播渐显，避免整页闪烁。 */
        void SetRevealBlocks(std::vector<PreviewRevealBlock> blocks, bool resetAll = false)
        {
            auto _rg = GuardRender();
            revealBlocks_ = std::move(blocks);
            if (resetAll)
            {
                revealElapsed_.clear();
            }
            std::unordered_map<int, float> next;
            next.reserve(revealBlocks_.size());
            for (const PreviewRevealBlock& block : revealBlocks_)
            {
                const auto found = revealElapsed_.find(block.key);
                next[block.key] = (found != revealElapsed_.end() && !resetAll)
                    ? found->second : 0.0f;
            }
            revealElapsed_ = std::move(next);
            RequestRepaint();
        }

        /** @brief 追加嵌入块（分块懒加载用）：lineOffset 为本次追加首行在控件中的行号。 */
        void AppendEmbeddedBlocks(int lineOffset,
            std::vector<PreviewEmbeddedImage> images,
            std::vector<PreviewEmbeddedDiagram> diagrams,
            std::vector<PreviewEmbeddedSequence> sequences,
            std::vector<PreviewEmbeddedMath> math,
            std::vector<PreviewEmbeddedBullet> bullets,
            std::vector<PreviewEmbeddedCode> codeBlocks,
            std::vector<PreviewEmbeddedCheckbox> checkboxes,
            std::vector<int> ruleLines)
        {
            auto _rg = GuardRender();
            for (PreviewEmbeddedImage& item : images) item.line += lineOffset;
            for (PreviewEmbeddedDiagram& item : diagrams) item.line += lineOffset;
            for (PreviewEmbeddedSequence& item : sequences) item.line += lineOffset;
            for (PreviewEmbeddedMath& item : math) item.line += lineOffset;
            for (PreviewEmbeddedBullet& item : bullets) item.line += lineOffset;
            for (PreviewEmbeddedCheckbox& item : checkboxes) item.line += lineOffset;
            for (PreviewEmbeddedCode& block : codeBlocks)
            {
                block.firstLine += lineOffset;
                block.lastLine += lineOffset;
                if (block.footerLine >= 0) block.footerLine += lineOffset;
            }
            for (int& rule : ruleLines) rule += lineOffset;
            auto append = [](auto& dst, auto& src)
            {
                dst.insert(dst.end(), std::make_move_iterator(src.begin()),
                    std::make_move_iterator(src.end()));
            };
            append(embeddedImages_, images);
            append(embeddedDiagrams_, diagrams);
            append(embeddedSequences_, sequences);
            append(embeddedMath_, math);
            append(embeddedBullets_, bullets);
            append(embeddedCode_, codeBlocks);
            append(embeddedCheckboxes_, checkboxes);
            append(ruleLines_, ruleLines);
            RequestRepaint();
        }

        /** @brief 追加代码块 / 表格渐显区域（分块懒加载用），新增区域从透明渐入。 */
        void AppendRevealBlocks(std::vector<PreviewRevealBlock> blocks, int lineOffset)
        {
            auto _rg = GuardRender();
            for (PreviewRevealBlock& block : blocks)
            {
                block.firstLine += lineOffset;
                block.lastLine += lineOffset;
                revealElapsed_[block.key] = 0.0f;
                revealBlocks_.push_back(std::move(block));
            }
            RequestRepaint();
        }

        /** @brief 串行化整次预览模型更新，避免渲染线程在 SetRichText/表格/嵌入块之间画出中间帧。 */
        std::unique_lock<std::recursive_mutex> LockForPreviewUpdate()
        {
            return GuardRender();
        }

        std::optional<D2D1_RECT_F> GetClipRect() const override
        {
            const ZufyUI::Rect area = GetArrangedRect();
            return D2D1::RectF(area.x, area.y, area.x + area.width, area.y + area.height);
        }

        void RefreshChildren() override
        {
            ZufyUI::TextEdit::RefreshChildren();
            if (inlineEditor_)
            {
                auto& children = childrenView_;
                if (std::find(children.begin(), children.end(), inlineEditor_.get()) == children.end())
                {
                    children.push_back(inlineEditor_.get());
                }
            }
            if (cellEditor_)
            {
                auto& children = childrenView_;
                if (std::find(children.begin(), children.end(), cellEditor_.get()) == children.end())
                {
                    children.push_back(cellEditor_.get());
                }
            }
        }

        void AttachWindowRecursive(ZufyUI::Window* window) override
        {
            ZufyUI::TextEdit::AttachWindowRecursive(window);
            if (inlineEditor_)
            {
                inlineEditor_->AttachWindowRecursive(window);
            }
            if (cellEditor_)
            {
                cellEditor_->AttachWindowRecursive(window);
            }
        }

        void ArrangeOverride(const ZufyUI::Rect& finalRect) override
        {
            const float oldWidth = GetArrangedRect().width;
            ZufyUI::TextEdit::ArrangeOverride(finalRect);
            scrollBarRight_ = finalRect.x + finalRect.width + GetMargin().right;
            if (std::abs(finalRect.width - oldWidth) > 0.5f && onWidthChanged)
            {
                onWidthChanged();
            }
            PlaceScrollBar();
            ArrangeInlineEditor();
            ArrangeCellEditor();
        }

        void Draw(ID2D1RenderTarget* renderTarget) override
        {
            ZufyUI::TextEdit::Draw(renderTarget);
            // 基类 Draw 会 SyncBars 把滚动条摆回正文右侧，这里再移到卡片最右侧
            PlaceScrollBar();
            ArrangeInlineEditor();
            ArrangeCellEditor();
            DrawEmbedded(renderTarget);
            DrawSearchMarks(renderTarget);
            DrawRevealVeil(renderTarget);
            // 浮层滚动条在内容首次溢出时才可见：可见性变化后请求一次重排，让窗口层收集到浮层元素。
            const auto& children = GetChildren();
            const bool barVisible = !children.empty() && children[0] && children[0]->IsVisible();
            if (barVisible != overlayScrollBarVisible_)
            {
                overlayScrollBarVisible_ = barVisible;
                InvalidateLayout();
            }
        }

        ZufyUI::UIElement* HitTest(float x, float y) override
        {
            // 复制按钮可位于正文右侧留白（超出正文矩形），需在基类裁剪命中前优先判断。
            if (IsOverPreviewCopyButton(x, y))
            {
                return this;
            }
            // 基类先检查正文矩形，滚动条移出正文后会被漏掉：先让子滚动条命中
            RefreshChildren();
            const ZufyUI::Rect area = GetArrangedRect();
            const bool insidePane = x >= area.x && x <= area.x + area.width
                && y >= area.y && y <= area.y + area.height;
            for (ZufyUI::UIElement* child : GetChildren())
            {
                if (!child || !child->IsVisible())
                {
                    continue;
                }
                if (child == inlineEditor_.get() && inlineLineEditSpanMode_
                    && (x < lastInlineEditorRect_.x + 4.0f
                        || x >= lastInlineEditorRect_.x + 4.0f + inlineWidth_
                        || y < lastInlineEditorRect_.y + 2.0f
                        || y >= lastInlineEditorRect_.y + lastInlineEditorRect_.height - 2.0f))
                {
                    continue;
                }
                if (child == inlineEditor_.get() && !insidePane)
                {
                    continue;   // 编辑框随滚动可能越出预览区域，命中范围限制在预览内
                }
                if (child == cellEditor_.get() && !insidePane)
                {
                    continue;
                }
                if (ZufyUI::UIElement* hit = child->HitTest(x, y))
                {
                    return hit;
                }
            }
            return ZufyUI::TextEdit::HitTest(x, y);
        }

        void OnMouseDown(float x, float y) override
        {
            if (inlineLineEditActive_)
            {
                // 行内编辑框内部点击由子控件处理；父控件收到即表示点击了其他位置：
                // 先提交当前草稿并退出，再继续按普通点击处理，实现一次点击直接切换编辑位置。
                // 收起源码后将点击坐标还原到原先命中的右侧文字。
                if (inlineLineEditSpanMode_ && y >= lastInlineEditorRect_.y + 2.0f
                    && y < lastInlineEditorRect_.y + lastInlineEditorRect_.height - 2.0f
                    && x >= lastInlineEditorRect_.x + 4.0f + inlineWidth_)
                {
                    x -= inlineWidth_ - inlineOriginalWidth_;
                }
                if (onInlineLineEditDismiss)
                {
                    onInlineLineEditDismiss();
                }
                if (inlineLineEditActive_)
                {
                    return;
                }
            }
            if (cellEditTableId_ >= 0)
            {
                // 点击单元格编辑框之外的预览位置：提交当前单元格草稿并退出。
                const bool overPreviewCopy = IsOverPreviewCopyButton(x, y);
                if (onTableCellEditCommitRequested)
                {
                    onTableCellEditCommitRequested();
                }
                if (!overPreviewCopy || cellEditTableId_ >= 0)
                {
                    return;
                }
            }
            if (IsOverPreviewCopyButton(x, y))
            {
                CopyPreviewContent();
                return;
            }
            if (inlineCardPresent_ && inlineCard_.line >= 0 && inlineCard_.height > 0.0f)
            {
                const ZufyUI::Rect card = InlineCardClientRect();
                const ZufyUI::Rect copyRect = InlineCopyButtonRect();
                const bool insideCard = x >= card.x && x <= card.x + card.width
                    && y >= card.y && y <= card.y + card.height;
                if (insideCard)
                {
                    SetActiveCodeBlockId(-1);
                    if (x >= copyRect.x && x <= copyRect.x + copyRect.width
                        && y >= copyRect.y && y <= copyRect.y + copyRect.height)
                    {
                        if (CopyTextToClipboard(inlineSourceText_))
                        {
                            inlineCopyFeedbackTimer_ = 1.6f;
                            RequestRepaint();
                        }
                    }
                    if (onInlineCardPressed)
                    {
                        onInlineCardPressed();   // 保持编辑态并把焦点还给源码编辑框
                    }
                    return;
                }
            }
            // 点击代码块卡片内部（含头部与按钮）激活该代码块的语言徽标；点击其他区域则隐藏全部语言徽标。
            const int cardIndex = CodeBlockCardAt(x, y);
            SetActiveCodeBlockId(cardIndex >= 0
                ? embeddedCode_[static_cast<std::size_t>(cardIndex)].blockId : -1);

            const int footerIndex = CodeBlockFooterAt(x, y);
            if (footerIndex >= 0)
            {
                const PreviewEmbeddedCode& block = embeddedCode_[static_cast<std::size_t>(footerIndex)];
                if (onToggleCodeFold && block.blockId >= 0)
                {
                    onToggleCodeFold(block.blockId);
                }
                return;
            }
            const int foldIndex = CodeBlockFoldButtonAt(x, y);
            if (foldIndex >= 0)
            {
                const PreviewEmbeddedCode& block = embeddedCode_[static_cast<std::size_t>(foldIndex)];
                if (onToggleCodeFold && block.foldable && block.blockId >= 0)
                {
                    onToggleCodeFold(block.blockId);
                }
                return;
            }
            const int index = CodeBlockButtonAt(x, y);
            if (index >= 0)
            {
                const PreviewEmbeddedCode& block = embeddedCode_[static_cast<std::size_t>(index)];
                if (CopyTextToClipboard(block.text))
                {
                    copiedCodeBlock_ = index;
                    copyFeedbackTimer_ = 1.6f;
                    RequestRepaint();
                }
                return;
            }
            // 表格单元格单击进入原地编辑（右键仍由基类处理行列选择与右键菜单）。
            if (onTableCellClicked)
            {
                int tableId = -1;
                int row = 0;
                int column = 0;
                ZufyUI::Rect cellRect;
                bool header = false;
                if (HitTestTableCellForEdit(x, y, tableId, row, column, cellRect, header))
                {
                    onTableCellClicked(tableId, row, column);
                    return;
                }
            }
            clickedGlyph_ = HitTestGlyph(x, y);
            ZufyUI::TextEdit::OnMouseDown(x, y);
            if (inlineLineEditActive_)
            {
                // Clicked 已把输入交给子控件。结束父控件刚开始的拖选，避免移动鼠标时跨行选中。
                ZufyUI::TextEdit::OnMouseUp(x, y);
                Deselect();
            }
        }

        void OnMouseMove(float x, float y) override
        {
            ZufyUI::TextEdit::OnMouseMove(x, y);
            const bool overPreviewCopy = IsOverPreviewCopyButton(x, y);
            if (overPreviewCopy != hoveredPreviewCopy_)
            {
                hoveredPreviewCopy_ = overPreviewCopy;
                RequestRepaint();
            }
            bool overInlineCopy = false;
            if (inlineCardPresent_ && inlineCard_.line >= 0 && inlineCard_.height > 0.0f)
            {
                const ZufyUI::Rect copyRect = InlineCopyButtonRect();
                overInlineCopy = x >= copyRect.x && x <= copyRect.x + copyRect.width
                    && y >= copyRect.y && y <= copyRect.y + copyRect.height;
            }
            if (overInlineCopy != hoveredInlineCopy_)
            {
                hoveredInlineCopy_ = overInlineCopy;
                RequestRepaint();
            }
            const int hovered = CodeBlockButtonAt(x, y);
            if (hovered != hoveredCodeBlock_)
            {
                hoveredCodeBlock_ = hovered;
                RequestRepaint();
            }
            const int hoveredFold = CodeBlockFoldButtonAt(x, y);
            if (hoveredFold != hoveredCodeFoldBlock_)
            {
                hoveredCodeFoldBlock_ = hoveredFold;
                RequestRepaint();
            }
            const int hoveredFooter = CodeBlockFooterAt(x, y);
            if (hoveredFooter != hoveredCodeFooterBlock_)
            {
                hoveredCodeFooterBlock_ = hoveredFooter;
                RequestRepaint();
            }
            if ((overPreviewCopy || overInlineCopy || hovered >= 0 || hoveredFold >= 0
                    || hoveredFooter >= 0) && GetWindow() != nullptr)
            {
                SetCursor(LoadCursor(nullptr, IDC_HAND));
            }
        }

        void OnMouseLeave() override
        {
            ZufyUI::TextEdit::OnMouseLeave();
            if (hoveredPreviewCopy_ || hoveredCodeBlock_ != -1 || hoveredCodeFoldBlock_ != -1
                || hoveredCodeFooterBlock_ != -1 || hoveredInlineCopy_)
            {
                hoveredPreviewCopy_ = false;
                hoveredCodeBlock_ = -1;
                hoveredCodeFoldBlock_ = -1;
                hoveredCodeFooterBlock_ = -1;
                hoveredInlineCopy_ = false;
                RequestRepaint();
            }
        }

        void UpdateAnimation(float deltaTime) override
        {
            ZufyUI::TextEdit::UpdateAnimation(deltaTime);
            if (inlineEditor_)
            {
                inlineEditor_->UpdateAnimation(deltaTime);
            }
            auto _rg = GuardRender();
            if (copyFeedbackTimer_ > 0.0f)
            {
                copyFeedbackTimer_ = std::max(0.0f, copyFeedbackTimer_ - deltaTime);
                if (copyFeedbackTimer_ <= 0.0f)
                {
                    copiedCodeBlock_ = -1;
                    RequestRepaint();
                }
            }
            if (inlineCopyFeedbackTimer_ > 0.0f)
            {
                inlineCopyFeedbackTimer_ = std::max(0.0f, inlineCopyFeedbackTimer_ - deltaTime);
                if (inlineCopyFeedbackTimer_ <= 0.0f)
                {
                    RequestRepaint();
                }
            }
            if (previewCopyFeedbackTimer_ > 0.0f)
            {
                previewCopyFeedbackTimer_ = std::max(0.0f,
                    previewCopyFeedbackTimer_ - deltaTime);
                if (previewCopyFeedbackTimer_ <= 0.0f)
                {
                    RequestRepaint();
                }
            }
            bool revealChanged = false;
            for (auto& entry : revealElapsed_)
            {
                if (entry.second < kRevealDuration)
                {
                    entry.second = std::min(kRevealDuration,
                        entry.second + std::max(0.0f, deltaTime));
                    revealChanged = true;
                }
            }
            if (revealChanged)
            {
                RequestRepaint();
            }
        }

        bool HasActiveAnimation() const override
        {
            if (ZufyUI::TextEdit::HasActiveAnimation() || copyFeedbackTimer_ > 0.0f
                || inlineCopyFeedbackTimer_ > 0.0f || previewCopyFeedbackTimer_ > 0.0f
                || (inlineEditor_ && inlineEditor_->HasActiveAnimation()))
            {
                return true;
            }
            auto _rg = GuardRender();
            for (const auto& entry : revealElapsed_)
            {
                if (entry.second < kRevealDuration)
                {
                    return true;
                }
            }
            return false;
        }

    private:
        static constexpr float kCodeCopyButtonWidth = 46.0f;
        static constexpr float kCodeFoldButtonWidth = 46.0f;
        static constexpr float kCodeCopyButtonHeight = 20.0f;
        static constexpr float kCodeButtonGap = 6.0f;
        static constexpr float kRevealDuration = 0.16f;
        static constexpr float kPreviewCopyButtonWidth = 46.0f;
        static constexpr float kPreviewCopyButtonHeight = 22.0f;

        /** @brief 代码块卡片矩形（与 ZufyUI RichLineBand 的背景带矩形完全对齐）。 */
        ZufyUI::Rect CodeBlockCardRect(const PreviewEmbeddedCode& block)
        {
            const ZufyUI::Rect area = GetArrangedRect();
            const float contentTop = PaintOriginY();
            const float cardLeft = area.x + kCodeCardInsetLeft;
            const float cardRight = area.x + ViewW() - kCodeCardInsetRight;
            const float cardTop = contentTop + GetLineTopOffsetY(block.firstLine)
                - kCodeCardPadTop;
            const float cardBottom = contentTop + GetLineTopOffsetY(block.lastLine + 1)
                + kCodeCardPadBottom;
            return ZufyUI::Rect(cardLeft, cardTop, std::max(0.0f, cardRight - cardLeft),
                std::max(0.0f, cardBottom - cardTop));
        }

        /** @brief 头部栏（卡片上缘到分割线）的垂直中心坐标。 */
        float CodeBlockHeaderCenterY(const PreviewEmbeddedCode& block)
        {
            const ZufyUI::Rect area = GetArrangedRect();
            const float contentTop = PaintOriginY();
            const float headerRowTop = contentTop + GetLineTopOffsetY(block.firstLine);
            const float dividerY = contentTop + GetLineTopOffsetY(block.firstLine + 1);
            return (headerRowTop - kCodeCardPadTop + dividerY) * 0.5f;
        }

        /** @brief 返回落在代码块卡片内部（含头部与内边距）的代码块下标；未命中返回 -1。 */
        int CodeBlockCardAt(float x, float y)
        {
            int lo = 0;
            int hi = static_cast<int>(embeddedCode_.size()) - 1;
            while (lo <= hi)
            {
                const int mid = (lo + hi) / 2;
                const ZufyUI::Rect card = CodeBlockCardRect(
                    embeddedCode_[static_cast<std::size_t>(mid)]);
                if (y < card.y)
                {
                    hi = mid - 1;
                    continue;
                }
                if (y > card.y + card.height)
                {
                    lo = mid + 1;
                    continue;
                }
                return (x >= card.x && x <= card.x + card.width) ? mid : -1;
            }
            return -1;
        }

        /** @brief 代码块折叠按钮矩形：位于头部栏最右侧并垂直居中（与 DrawCodeCopyButtons 一致）。 */
        ZufyUI::Rect CodeBlockFoldButtonRect(const PreviewEmbeddedCode& block)
        {
            const ZufyUI::Rect card = CodeBlockCardRect(block);
            const float right = card.x + card.width - 14.0f;
            const float top = CodeBlockHeaderCenterY(block) - kCodeCopyButtonHeight * 0.5f;
            return ZufyUI::Rect(right - kCodeFoldButtonWidth, top, kCodeFoldButtonWidth,
                kCodeCopyButtonHeight);
        }

        /** @brief 代码块复制按钮矩形：可折叠代码块的复制按钮紧邻折叠按钮左侧，否则位于最右侧。 */
        ZufyUI::Rect CodeBlockButtonRect(const PreviewEmbeddedCode& block)
        {
            if (block.foldable)
            {
                const ZufyUI::Rect fold = CodeBlockFoldButtonRect(block);
                return ZufyUI::Rect(fold.x - kCodeButtonGap - kCodeCopyButtonWidth, fold.y,
                    kCodeCopyButtonWidth, kCodeCopyButtonHeight);
            }
            const ZufyUI::Rect card = CodeBlockCardRect(block);
            const float right = card.x + card.width - 14.0f;
            const float top = CodeBlockHeaderCenterY(block) - kCodeCopyButtonHeight * 0.5f;
            return ZufyUI::Rect(right - kCodeCopyButtonWidth, top, kCodeCopyButtonWidth,
                kCodeCopyButtonHeight);
        }

        /** @brief 折叠代码块底部「展开全部」提示文案，明确标注已折叠行数与总行数。 */
        std::wstring CodeFoldFooterText(const PreviewEmbeddedCode& block) const
        {
            return L"\u25BE \u5DF2\u6298\u53E0 " + std::to_wstring(block.hiddenLineCount)
                + L" \u884C \u00B7 \u5C55\u5F00\u5168\u90E8 "
                + std::to_wstring(block.totalLineCount) + L" \u884C";
        }

        /** @brief 折叠代码块底部提示胶囊矩形（水平居中于正文区域）。 */
        ZufyUI::Rect CodeBlockFooterRect(const PreviewEmbeddedCode& block)
        {
            if (block.footerLine < 0)
            {
                return ZufyUI::Rect(0.0f, 0.0f, 0.0f, 0.0f);
            }
            const ZufyUI::Rect area = GetArrangedRect();
            const float contentTop = PaintOriginY();
            const float lineTop = contentTop + GetLineTopOffsetY(block.footerLine);
            const float nextTop = contentTop + GetLineTopOffsetY(block.footerLine + 1);
            const float lineHeight = std::max(28.0f, nextTop - lineTop);
            const ZufyUI::FontSpec footerFont = MakeFont(11.5f, false, false, fonts::Role::UI);
            const std::wstring text = CodeFoldFooterText(block);
            const float textWidth = MeasurePreviewTextWidth(text, footerFont);
            const float width = std::min(std::max(120.0f, textWidth + 30.0f),
                std::max(48.0f, area.width - 24.0f));
            constexpr float height = 24.0f;
            const float contentLeft = area.x + 4.0f;
            const float contentWidth = std::max(0.0f, area.width - 16.0f);
            const float x = contentLeft + (contentWidth - width) * 0.5f;
            const float y = lineTop + (lineHeight - height) * 0.5f;
            return ZufyUI::Rect(x, y, width, height);
        }

        /** @brief 返回落在底部「展开全部」提示上的折叠代码块下标；未命中返回 -1。 */
        int CodeBlockFooterAt(float x, float y)
        {
            const int index = CodeBlockIndexAtY(y);
            if (index < 0)
            {
                return -1;
            }
            const PreviewEmbeddedCode& block = embeddedCode_[static_cast<std::size_t>(index)];
            if (!block.folded || block.footerLine < 0)
            {
                return -1;
            }
            const ZufyUI::Rect rect = CodeBlockFooterRect(block);
            if (x >= rect.x && x <= rect.x + rect.width
                && y >= rect.y && y <= rect.y + rect.height)
            {
                return index;
            }
            return -1;
        }

        /** @brief 二分定位指定纵坐标所在行的代码块下标；未命中返回 -1。 */
        int CodeBlockIndexAtY(float y)
        {
            if (embeddedCode_.empty())
            {
                return -1;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            const int line = LineIndexAtOffsetY(y - area.y - 2.0f + GetScrollOffsetY());
            // embeddedCode_ 按 firstLine 升序：二分定位包含该行的代码块，避免长文档逐块命中测试。
            const auto it = std::upper_bound(embeddedCode_.begin(), embeddedCode_.end(), line,
                [](int value, const PreviewEmbeddedCode& block)
                {
                    return value < block.firstLine;
                });
            if (it == embeddedCode_.begin())
            {
                return -1;
            }
            const auto candidate = std::prev(it);
            if (candidate->firstLine < 0 || line > candidate->lastLine)
            {
                return -1;
            }
            return static_cast<int>(candidate - embeddedCode_.begin());
        }

        /** @brief 返回落在复制按钮上的代码块下标；未命中返回 -1。 */
        int CodeBlockButtonAt(float x, float y)
        {
            const int index = CodeBlockIndexAtY(y);
            if (index < 0)
            {
                return -1;
            }
            const ZufyUI::Rect rect = CodeBlockButtonRect(embeddedCode_[static_cast<std::size_t>(index)]);
            if (x >= rect.x && x <= rect.x + rect.width
                && y >= rect.y && y <= rect.y + rect.height)
            {
                return index;
            }
            return -1;
        }

        /** @brief 返回落在折叠按钮上的代码块下标；未命中返回 -1。 */
        int CodeBlockFoldButtonAt(float x, float y)
        {
            const int index = CodeBlockIndexAtY(y);
            if (index < 0)
            {
                return -1;
            }
            const PreviewEmbeddedCode& block = embeddedCode_[static_cast<std::size_t>(index)];
            if (!block.foldable)
            {
                return -1;
            }
            const ZufyUI::Rect rect = CodeBlockFoldButtonRect(block);
            if (x >= rect.x && x <= rect.x + rect.width
                && y >= rect.y && y <= rect.y + rect.height)
            {
                return index;
            }
            return -1;
        }

        /** @brief 绘制分割线：细灰横线 + 居中珊瑚红菱形，线条在菱形两侧留白。 */
        void DrawHorizontalRules(ID2D1RenderTarget* renderTarget, const ZufyUI::Rect& area)
        {
            if (ruleLines_.empty() || renderTarget == nullptr)
            {
                return;
            }
            const ZufyUI::Color lineColor = GetUiPalette().border;
            const ZufyUI::Color diamondColor = GetUiPalette().accent;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> lineBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> diamondBrush;
            if (FAILED(renderTarget->CreateSolidColorBrush(lineColor.ToD2D(), lineBrush.GetAddressOf()))
                || FAILED(renderTarget->CreateSolidColorBrush(diamondColor.ToD2D(), diamondBrush.GetAddressOf()))
                || !lineBrush || !diamondBrush)
            {
                return;
            }
            const float contentLeft = area.x + 4.0f;
            const float contentRight = area.x + area.width - 12.0f;
            if (contentRight <= contentLeft + 48.0f)
            {
                return;
            }
            Microsoft::WRL::ComPtr<ID2D1Factory> factory;
            renderTarget->GetFactory(factory.GetAddressOf());
            const float centerX = (contentLeft + contentRight) * 0.5f;
            const float contentTop = PaintOriginY();
            constexpr float kLineGap = 16.0f;
            constexpr float kDiamondRadius = 4.0f;
            constexpr float kLineThickness = 1.0f;
            for (int ruleLine : ruleLines_)
            {
                if (ruleLine < 0)
                {
                    continue;
                }
                const float top = contentTop + GetLineTopOffsetY(ruleLine);
                const float bottom = contentTop + GetLineTopOffsetY(ruleLine + 1);
                if (bottom < area.y || top > area.y + area.height)
                {
                    continue;
                }
                const float centerY = top + (bottom - top) * 0.5f;
                renderTarget->DrawLine(D2D1::Point2F(contentLeft, centerY),
                    D2D1::Point2F(centerX - kLineGap, centerY), lineBrush.Get(), kLineThickness);
                renderTarget->DrawLine(D2D1::Point2F(centerX + kLineGap, centerY),
                    D2D1::Point2F(contentRight, centerY), lineBrush.Get(), kLineThickness);
                Microsoft::WRL::ComPtr<ID2D1PathGeometry> diamond;
                Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                if (factory && SUCCEEDED(factory->CreatePathGeometry(diamond.GetAddressOf()))
                    && diamond && SUCCEEDED(diamond->Open(sink.GetAddressOf())) && sink)
                {
                    sink->BeginFigure(D2D1::Point2F(centerX, centerY - kDiamondRadius),
                        D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(D2D1::Point2F(centerX + kDiamondRadius, centerY));
                    sink->AddLine(D2D1::Point2F(centerX, centerY + kDiamondRadius));
                    sink->AddLine(D2D1::Point2F(centerX - kDiamondRadius, centerY));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    if (SUCCEEDED(sink->Close()))
                    {
                        renderTarget->FillGeometry(diamond.Get(), diamondBrush.Get());
                    }
                }
            }
        }

        /** @brief 绘制代码块头部栏装饰（红黄绿圆点、分割线、点击后显示的语言徽标）、右上角复制 / 折叠按钮与折叠提示胶囊。 */
        void DrawCodeCopyButtons(ID2D1RenderTarget* renderTarget, const ZufyUI::Rect& area)
        {
            if (embeddedCode_.empty() || renderTarget == nullptr)
            {
                return;
            }
            const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
            const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
            const ZufyUI::Color textColor = theme.Get(ZufyUI::ThemeRole::Text);
            const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
            const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
            const ZufyUI::Color border = theme.Get(ZufyUI::ThemeRole::Border);
            const ZufyUI::FontSpec buttonFont = MakeFont(11.0f, false, false, fonts::Role::UI);
            const ZufyUI::FontSpec codeLabelFont = MakeFont(11.5f, false, false, fonts::Role::CODE);
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> chromeBrush;
            if (FAILED(renderTarget->CreateSolidColorBrush(surface.ToD2D(),
                    chromeBrush.GetAddressOf())) || !chromeBrush)
            {
                return;
            }
            int firstVisibleLine = 0, lastVisibleLine = -1;
            GetVisibleLineRange(firstVisibleLine, lastVisibleLine);
            if (lastVisibleLine < firstVisibleLine)
            {
                return;
            }
            const auto beginIt = std::lower_bound(embeddedCode_.begin(), embeddedCode_.end(),
                firstVisibleLine - 1, [](const PreviewEmbeddedCode& block, int value)
                {
                    return block.firstLine < value;
                });
            const auto drawCodeButton = [&](const ZufyUI::Rect& rect, const std::wstring& label,
                const ZufyUI::Color& fill, const ZufyUI::Color& outline,
                const ZufyUI::Color& labelColor) -> bool
            {
                if (!fillBrush)
                {
                    if (FAILED(renderTarget->CreateSolidColorBrush(fill.ToD2D(),
                            fillBrush.GetAddressOf())) || !fillBrush)
                    {
                        return false;
                    }
                }
                else
                {
                    fillBrush->SetColor(fill.ToD2D());
                }
                if (!borderBrush)
                {
                    if (FAILED(renderTarget->CreateSolidColorBrush(outline.ToD2D(),
                            borderBrush.GetAddressOf())) || !borderBrush)
                    {
                        return false;
                    }
                }
                else
                {
                    borderBrush->SetColor(outline.ToD2D());
                }
                const D2D1_ROUNDED_RECT button = D2D1::RoundedRect(
                    D2D1::RectF(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height),
                    5.0f, 5.0f);
                renderTarget->FillRoundedRectangle(button, fillBrush.Get());
                renderTarget->DrawRoundedRectangle(button, borderBrush.Get(), 1.0f);
                DrawPreviewTextInRect(renderTarget, label, buttonFont, labelColor, rect);
                return true;
            };
            for (auto it = beginIt; it != embeddedCode_.end(); ++it)
            {
                const PreviewEmbeddedCode& block = *it;
                if (block.firstLine > lastVisibleLine + 1)
                {
                    break;
                }
                if (block.firstLine < 0)
                {
                    continue;
                }
                const ZufyUI::Rect cardRect = CodeBlockCardRect(block);
                if (cardRect.y + cardRect.height < area.y || cardRect.y > area.y + area.height)
                {
                    continue;
                }
                const ZufyUI::Rect rect = CodeBlockButtonRect(block);
                const float contentTop = PaintOriginY();
                const float dividerY = std::floor(
                    contentTop + GetLineTopOffsetY(block.firstLine + 1)) + 0.5f;
                chromeBrush->SetColor(block.cardBorder.ToD2D());
                renderTarget->DrawLine(D2D1::Point2F(cardRect.x + 1.0f, dividerY),
                    D2D1::Point2F(cardRect.x + cardRect.width - 1.0f, dividerY),
                    chromeBrush.Get(), 1.0f);

                const float headerCenterY = CodeBlockHeaderCenterY(block);
                // 左上角经典红黄绿三圆点，固定绘制，不受点击态影响。
                const ZufyUI::Color dotColors[3] = {
                    ZufyUI::Color::FromArgb(255, 0xFF, 0x5F, 0x57),
                    ZufyUI::Color::FromArgb(255, 0xFF, 0xBD, 0x2E),
                    ZufyUI::Color::FromArgb(255, 0x28, 0xC8, 0x40),
                };
                for (int dot = 0; dot < 3; ++dot)
                {
                    chromeBrush->SetColor(dotColors[dot].ToD2D());
                    const float cx = cardRect.x + kCodeDotFirstOffsetX + dot * kCodeDotSpacing;
                    renderTarget->FillEllipse(D2D1::Ellipse(
                        D2D1::Point2F(cx, headerCenterY), kCodeDotRadius, kCodeDotRadius),
                        chromeBrush.Get());
                }

                const int index = static_cast<int>(it - embeddedCode_.begin());
                if (block.blockId == activeCodeBlockId_ && !block.headerLabel.empty())
                {
                    // 仅当前点击激活的代码块在圆点右侧显示语言徽标；其余代码块隐藏语言信息。
                    const float textWidth = MeasurePreviewTextWidth(block.headerLabel, codeLabelFont);
                    const float badgeLeft = cardRect.x + kCodeBadgeOffsetX;
                    const float maxBadgeWidth = rect.x - 12.0f - badgeLeft;
                    const float badgeWidth = std::min(std::max(156.0f, textWidth + 24.0f),
                        maxBadgeWidth);
                    if (badgeWidth >= 56.0f)
                    {
                        const float badgeTop = headerCenterY - kCodeBadgeHeight * 0.5f;
                        const D2D1_ROUNDED_RECT badge = D2D1::RoundedRect(
                            D2D1::RectF(badgeLeft, badgeTop,
                                badgeLeft + badgeWidth, badgeTop + kCodeBadgeHeight),
                            6.0f, 6.0f);
                        const ZufyUI::Color badgeFill = theme.isDark
                            ? ZufyUI::Color::Lerp(block.cardFill, textColor, 0.08f)
                            : ZufyUI::Color::FromArgb(255, 0xF5, 0xF8, 0xF3);
                        chromeBrush->SetColor(badgeFill.ToD2D());
                        renderTarget->FillRoundedRectangle(badge, chromeBrush.Get());
                        chromeBrush->SetColor(block.cardBorder.ToD2D());
                        renderTarget->DrawRoundedRectangle(badge, chromeBrush.Get(), 1.0f);
                        const float textRectWidth = std::max(8.0f,
                            std::min(textWidth + 2.0f, badgeWidth - 14.0f));
                        DrawPreviewTextInRect(renderTarget, block.headerLabel, codeLabelFont,
                            theme.isDark ? textColor
                                : ZufyUI::Color::FromArgb(255, 0x30, 0x38, 0x31),
                            ZufyUI::Rect(badgeLeft + 10.0f, badgeTop,
                                textRectWidth, kCodeBadgeHeight));
                    }
                }

                const bool copied = copiedCodeBlock_ == index && copyFeedbackTimer_ > 0.0f;
                const bool hovered = hoveredCodeBlock_ == index;
                const ZufyUI::Color copyFill = copied
                    ? ZufyUI::Color::Lerp(surface, accent, 0.22f)
                    : (hovered ? ZufyUI::Color::Lerp(surface, accent, 0.16f)
                        : ZufyUI::Color::Lerp(surface, textColor, 0.07f));
                const ZufyUI::Color copyOutline = ZufyUI::Color::Lerp(border, accent,
                    (hovered || copied) ? 0.55f : 0.25f);
                const ZufyUI::Color copyLabel = (hovered || copied) ? accent : secondary;
                if (!drawCodeButton(rect,
                        copied ? L"\u5DF2\u590D\u5236" : L"\u590D\u5236",
                        copyFill, copyOutline, copyLabel))
                {
                    continue;
                }
                const bool folded = block.folded;
                if (block.foldable)
                {
                    const ZufyUI::Rect foldRect = CodeBlockFoldButtonRect(block);
                    const bool foldHovered = hoveredCodeFoldBlock_ == index;
                    const ZufyUI::Color foldFill = foldHovered
                        ? ZufyUI::Color::Lerp(surface, accent, 0.16f)
                        : (folded ? ZufyUI::Color::Lerp(surface, accent, 0.10f)
                            : ZufyUI::Color::Lerp(surface, textColor, 0.07f));
                    const ZufyUI::Color foldOutline = ZufyUI::Color::Lerp(border, accent,
                        (foldHovered || folded) ? 0.55f : 0.25f);
                    const ZufyUI::Color foldLabel = (foldHovered || folded) ? accent : secondary;
                    drawCodeButton(foldRect,
                        folded ? L"\u5C55\u5F00" : L"\u6298\u53E0",
                        foldFill, foldOutline, foldLabel);
                }
                if (folded && block.footerLine >= 0)
                {
                    const ZufyUI::Rect footerRect = CodeBlockFooterRect(block);
                    if (footerRect.y + footerRect.height >= area.y
                        && footerRect.y <= area.y + area.height)
                    {
                        const bool footerHovered = hoveredCodeFooterBlock_ == index;
                        const ZufyUI::Color footerFill = ZufyUI::Color::Lerp(surface, accent,
                            footerHovered ? 0.18f : 0.08f);
                        const ZufyUI::Color footerOutline = ZufyUI::Color::Lerp(border, accent,
                            footerHovered ? 0.60f : 0.35f);
                        const ZufyUI::Color footerLabel = ZufyUI::Color::Lerp(secondary, accent,
                            footerHovered ? 1.0f : 0.55f);
                        if (!fillBrush)
                        {
                            renderTarget->CreateSolidColorBrush(footerFill.ToD2D(),
                                fillBrush.GetAddressOf());
                        }
                        else
                        {
                            fillBrush->SetColor(footerFill.ToD2D());
                        }
                        if (!borderBrush)
                        {
                            renderTarget->CreateSolidColorBrush(footerOutline.ToD2D(),
                                borderBrush.GetAddressOf());
                        }
                        else
                        {
                            borderBrush->SetColor(footerOutline.ToD2D());
                        }
                        if (fillBrush && borderBrush)
                        {
                            const D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
                                D2D1::RectF(footerRect.x, footerRect.y,
                                    footerRect.x + footerRect.width,
                                    footerRect.y + footerRect.height),
                                footerRect.height * 0.5f, footerRect.height * 0.5f);
                            renderTarget->FillRoundedRectangle(pill, fillBrush.Get());
                            renderTarget->DrawRoundedRectangle(pill, borderBrush.Get(), 1.0f);
                            DrawPreviewTextInRect(renderTarget, CodeFoldFooterText(block),
                                buttonFont, footerLabel, footerRect);
                        }
                    }
                }
            }
        }

        /** @brief 预览区右上角「复制」按钮矩形：优先放在右侧留白、滚动条左侧，窄宽度时回退为浮层。 */
        ZufyUI::Rect PreviewCopyButtonRect()
        {
            const ZufyUI::Rect area = GetArrangedRect();
            const float scrollRight = scrollBarRight_ > 0.0f
                ? scrollBarRight_ : area.x + area.width;
            const float right = scrollRight - 13.0f;
            float left = right - kPreviewCopyButtonWidth;
            if (left < area.x + area.width + 4.0f)
            {
                left = area.x + area.width - kPreviewCopyButtonWidth - 8.0f;
            }
            return ZufyUI::Rect(left, area.y + 2.0f,
                kPreviewCopyButtonWidth, kPreviewCopyButtonHeight);
        }

        bool IsOverPreviewCopyButton(float x, float y)
        {
            if (!HasText())
            {
                return false;
            }
            const ZufyUI::Rect rect = PreviewCopyButtonRect();
            return x >= rect.x && x <= rect.x + rect.width
                && y >= rect.y && y <= rect.y + rect.height;
        }

        /** @brief 复制当前预览显示的文本（去掉行尾空白与首尾空行）。 */
        void CopyPreviewContent()
        {
            std::wstring copied;
            std::wstring line;
            const auto flushLine = [&]()
            {
                while (!line.empty() && (line.back() == L' ' || line.back() == L'\t'
                    || line.back() == L'\r'))
                {
                    line.pop_back();
                }
                if (!copied.empty())
                {
                    copied.push_back(L'\n');
                }
                copied += line;
                line.clear();
            };
            for (const wchar_t ch : ToPlainText())
            {
                if (ch == L'\n')
                {
                    flushLine();
                }
                else
                {
                    line.push_back(ch);
                }
            }
            flushLine();
            while (!copied.empty() && copied.back() == L'\n')
            {
                copied.pop_back();
            }
            if (CopyTextToClipboard(copied))
            {
                previewCopyFeedbackTimer_ = 1.6f;
                RequestRepaint();
            }
        }

        /** @brief 绘制预览区右上角「复制预览」按钮，复制后短暂显示「已复制」。 */
        void DrawPreviewCopyButton(ID2D1RenderTarget* renderTarget)
        {
            if (renderTarget == nullptr || !HasText())
            {
                return;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            const ZufyUI::Rect rect = PreviewCopyButtonRect();
            if (area.width <= 1.0f || rect.x + rect.width <= area.x
                || rect.y + rect.height > area.y + area.height)
            {
                return;
            }
            const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
            const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
            const ZufyUI::Color textColor = theme.Get(ZufyUI::ThemeRole::Text);
            const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
            const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
            const ZufyUI::Color border = theme.Get(ZufyUI::ThemeRole::Border);
            const bool copied = previewCopyFeedbackTimer_ > 0.0f;
            const bool hovered = hoveredPreviewCopy_;
            const ZufyUI::Color fill = copied
                ? ZufyUI::Color::Lerp(surface, accent, 0.22f)
                : (hovered ? ZufyUI::Color::Lerp(surface, accent, 0.16f)
                    : ZufyUI::Color::Lerp(surface, textColor, 0.07f));
            const ZufyUI::Color outline = ZufyUI::Color::Lerp(border, accent,
                (hovered || copied) ? 0.55f : 0.25f);
            const ZufyUI::Color labelColor = (hovered || copied) ? accent : secondary;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush;
            if (FAILED(renderTarget->CreateSolidColorBrush(fill.ToD2D(), fillBrush.GetAddressOf()))
                || !fillBrush
                || FAILED(renderTarget->CreateSolidColorBrush(outline.ToD2D(),
                    borderBrush.GetAddressOf())) || !borderBrush)
            {
                return;
            }
            const D2D1_ROUNDED_RECT button = D2D1::RoundedRect(
                D2D1::RectF(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height),
                6.0f, 6.0f);
            renderTarget->FillRoundedRectangle(button, fillBrush.Get());
            renderTarget->DrawRoundedRectangle(button, borderBrush.Get(), 1.0f);
            DrawPreviewTextInRect(renderTarget, copied ? L"\u5DF2\u590D\u5236" : L"\u590D\u5236",
                MakeFont(11.0f, false, false, fonts::Role::UI), labelColor, rect);
        }

        /** @brief 当前内联编辑卡片在窗口客户区中的矩形。 */
        ZufyUI::Rect InlineCardClientRect()
        {
            const ZufyUI::Rect area = GetArrangedRect();
            const float contentLeft = area.x + 4.0f;
            const float contentWidth = std::max(0.0f, area.width - 16.0f);
            const float contentTop = PaintOriginY();
            const float top = contentTop + GetLineTopOffsetY(inlineCard_.line) + kInlineCardLinePad;
            return ZufyUI::Rect(contentLeft, top, contentWidth, inlineCard_.height);
        }

        /** @brief 内联卡片右上角「复制」按钮矩形。 */
        ZufyUI::Rect InlineCopyButtonRect()
        {
            const ZufyUI::Rect card = InlineCardClientRect();
            return ZufyUI::Rect(
                card.x + card.width - kInlineCardPadX - kInlineCopyButtonWidth,
                card.y + kInlineCardPadTop + (kInlineHeaderHeight - kInlineCopyButtonHeight) * 0.5f,
                kInlineCopyButtonWidth, kInlineCopyButtonHeight);
        }

        /** @brief 普通文本行内编辑框矩形：覆盖对应源行在预览中的全部折行，外观与正文一致。 */
        ZufyUI::Rect InlineLineEditRect()
        {
            const ZufyUI::Rect area = GetArrangedRect();
            const int lineCount = LineCount();
            if (area.width <= 1.0f || lineCount <= 0)
            {
                return {};
            }
            const int first = std::clamp(inlineLineEditFirst_, 0, lineCount - 1);
            const int last = std::clamp(inlineLineEditLast_, first, lineCount - 1);
            const float contentTop = PaintOriginY();
            const float top = contentTop + GetLineTopOffsetY(first);
            const float bottom = contentTop + GetLineTopOffsetY(last + 1);
            const float left = area.x + std::min(inlineLineEditInset_,
                std::max(0.0f, area.width - 48.0f));
            const float right = area.x + area.width - 12.0f
                - std::min(inlineLineEditRightInset_, std::max(0.0f, area.width - 60.0f));
            return ZufyUI::Rect(left, top - 2.0f, std::max(40.0f, right - left),
                std::max(20.0f, bottom - top + 4.0f));
        }

        /** @brief 行内片段编辑：按占位 Run 的实际排版矩形求并集，编辑框只覆盖被点击片段。 */
        bool InlineEditorTargetRect(ZufyUI::Rect& out)
        {
            if (!inlineLineEditSpanMode_)
            {
                out = InlineLineEditRect();
                return out.width > 0.0f && out.height > 0.0f;
            }
            float spare = 0.0f;
            if (!GetRichTextRangeRect(inlineLineEditFirst_, inlineRange_.startPosition,
                    inlineRange_.length, out, spare)) return false;
            // Enter 插入换行后按编辑框内容行数向下扩展高度，覆盖后续预览内容。
            const float contentHeight = inlineEditor_ ? inlineEditor_->GetContentHeight() : 0.0f;
            // 抵消 TextEdit 默认内边距，正文起点及基线与原字形重合。
            out = ZufyUI::Rect(out.x - 4.0f, out.y - 2.0f, inlineWidth_ + 8.0f,
                std::max(out.height, contentHeight) + 4.0f);
            return true;
        }

        /** @brief 行内编辑框超出预览视口时滚动使其完整可见。 */
        void EnsureInlineLineEditVisible()
        {
            if (!inlineLineEditActive_)
            {
                return;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            if (area.height <= 1.0f)
            {
                return;
            }
            ZufyUI::Rect target;
            if (!InlineEditorTargetRect(target))
            {
                return;
            }
            EnsureEditRectVisible(target);
        }

        void EnsureEditRectVisible(const ZufyUI::Rect& target)
        {
            const auto area = GetArrangedRect();
            constexpr float margin = 12.0f;
            float delta = 0.0f;
            if (target.y < area.y + margin)
            {
                delta = target.y - (area.y + margin);
            }
            else if (target.y + target.height > area.y + area.height - margin)
            {
                delta = target.y + target.height - (area.y + area.height - margin);
            }
            if (std::fabs(delta) > 0.5f)
            {
                SnapScrollOffsetY(std::max(0.0f, GetScrollOffsetY() + delta));
            }
        }

        /** @brief 让内联源码编辑框跟随卡片位置与滚动偏移。 */
        void ArrangeInlineEditor()
        {
            if (!inlineEditor_)
            {
                return;
            }
            if (inlineLineEditActive_)
            {
                ZufyUI::Rect target;
                if (!InlineEditorTargetRect(target))
                {
                    return;
                }
                if (std::fabs(target.x - lastInlineEditorRect_.x) < 0.25f
                    && std::fabs(target.y - lastInlineEditorRect_.y) < 0.25f
                    && std::fabs(target.width - lastInlineEditorRect_.width) < 0.25f
                    && std::fabs(target.height - lastInlineEditorRect_.height) < 0.25f)
                {
                    return;
                }
                lastInlineEditorRect_ = target;
                inlineEditor_->Arrange(target);
                return;
            }
            if (!inlineCardPresent_ || inlineCard_.line < 0
                || inlineCard_.height <= 0.0f)
            {
                return;
            }
            const ZufyUI::Rect card = InlineCardClientRect();
            const InlineCardGeometry geometry = ComputeInlineCardGeometry(
                inlineCard_.editorHeight, inlineCard_.previewHeight);
            const ZufyUI::Rect target(
                card.x + kInlineCardPadX,
                card.y + geometry.editorY,
                std::max(20.0f, card.width - kInlineCardPadX * 2.0f),
                inlineCard_.editorHeight);
            if (std::fabs(target.x - lastInlineEditorRect_.x) < 0.25f
                && std::fabs(target.y - lastInlineEditorRect_.y) < 0.25f
                && std::fabs(target.width - lastInlineEditorRect_.width) < 0.25f
                && std::fabs(target.height - lastInlineEditorRect_.height) < 0.25f)
            {
                return;
            }
            lastInlineEditorRect_ = target;
            inlineEditor_->Arrange(target);
        }

        /** @brief 绘制内联编辑卡片：标题栏、复制按钮、分隔线与下方实时渲染预览。 */
        void DrawInlineCard(ID2D1RenderTarget* renderTarget, const ZufyUI::Rect& area)
        {
            if (renderTarget == nullptr || !inlineCardPresent_ || inlineCard_.line < 0
                || inlineCard_.height <= 0.0f)
            {
                return;
            }
            const ZufyUI::Rect card = InlineCardClientRect();
            if (card.y + card.height < area.y || card.y > area.y + area.height)
            {
                return;   // 卡片在可见区外
            }
            const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
            const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
            const ZufyUI::Color textColor = theme.Get(ZufyUI::ThemeRole::Text);
            const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
            const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
            const ZufyUI::Color border = theme.Get(ZufyUI::ThemeRole::Border);
            const ZufyUI::Color danger = theme.Get(ZufyUI::ThemeRole::Danger);
            const ZufyUI::Color cardFill = ZufyUI::Color::Lerp(surface, textColor,
                theme.isDark ? 0.10f : 0.055f);
            const ZufyUI::Color cardBorder = ZufyUI::Color::Lerp(border, accent, 0.35f);
            const ZufyUI::Color dividerColor = ZufyUI::Color::Lerp(border, textColor, 0.10f);
            const InlineCardGeometry geometry = ComputeInlineCardGeometry(
                inlineCard_.editorHeight, inlineCard_.previewHeight);

            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> accentBrush;
            if (FAILED(renderTarget->CreateSolidColorBrush(cardFill.ToD2D(),
                    fillBrush.GetAddressOf())) || !fillBrush
                || FAILED(renderTarget->CreateSolidColorBrush(cardBorder.ToD2D(),
                    borderBrush.GetAddressOf())) || !borderBrush
                || FAILED(renderTarget->CreateSolidColorBrush(textColor.ToD2D(),
                    textBrush.GetAddressOf())) || !textBrush
                || FAILED(renderTarget->CreateSolidColorBrush(accent.ToD2D(),
                    accentBrush.GetAddressOf())) || !accentBrush)
            {
                return;
            }
            const D2D1_ROUNDED_RECT cardRect = D2D1::RoundedRect(
                D2D1::RectF(card.x, card.y, card.x + card.width, card.y + card.height),
                10.0f, 10.0f);
            renderTarget->FillRoundedRectangle(cardRect, fillBrush.Get());
            renderTarget->DrawRoundedRectangle(cardRect, borderBrush.Get(), 1.0f);

            const ZufyUI::FontSpec labelFont = MakeFont(11.5f, true, false, fonts::Role::UI);
            const float labelWidth = MeasurePreviewTextWidth(inlineCard_.label, labelFont);
            DrawPreviewTextInRect(renderTarget, inlineCard_.label, labelFont, accent,
                ZufyUI::Rect(card.x + kInlineCardPadX, card.y + kInlineCardPadTop,
                    std::max(12.0f, labelWidth + 6.0f), kInlineHeaderHeight));

            const ZufyUI::Rect copyRect = InlineCopyButtonRect();
            const bool copied = inlineCopyFeedbackTimer_ > 0.0f;
            const bool hovered = hoveredInlineCopy_;
            const ZufyUI::Color copyFill = copied
                ? ZufyUI::Color::Lerp(cardFill, accent, 0.22f)
                : (hovered ? ZufyUI::Color::Lerp(cardFill, accent, 0.16f)
                    : ZufyUI::Color::Lerp(cardFill, textColor, 0.07f));
            const ZufyUI::Color copyOutline = ZufyUI::Color::Lerp(border, accent,
                (hovered || copied) ? 0.55f : 0.25f);
            const ZufyUI::Color copyLabel = (hovered || copied) ? accent : secondary;
            fillBrush->SetColor(copyFill.ToD2D());
            borderBrush->SetColor(copyOutline.ToD2D());
            const D2D1_ROUNDED_RECT copyButton = D2D1::RoundedRect(
                D2D1::RectF(copyRect.x, copyRect.y, copyRect.x + copyRect.width,
                    copyRect.y + copyRect.height),
                5.0f, 5.0f);
            renderTarget->FillRoundedRectangle(copyButton, fillBrush.Get());
            renderTarget->DrawRoundedRectangle(copyButton, borderBrush.Get(), 1.0f);
            DrawPreviewTextInRect(renderTarget, copied ? L"\u5DF2\u590D\u5236" : L"\u590D\u5236",
                MakeFont(11.0f, false, false, fonts::Role::UI), copyLabel, copyRect);

            borderBrush->SetColor(dividerColor.ToD2D());
            const float dividerY = card.y + geometry.dividerY + 0.5f;
            renderTarget->DrawLine(
                D2D1::Point2F(card.x + kInlineCardPadX, dividerY),
                D2D1::Point2F(card.x + card.width - kInlineCardPadX, dividerY),
                borderBrush.Get(), 1.0f);

            const ZufyUI::Rect inner(
                card.x + kInlineCardPadX,
                card.y + geometry.previewY,
                std::max(1.0f, card.width - kInlineCardPadX * 2.0f),
                std::max(1.0f, inlineCard_.previewHeight));
            if (inlineCard_.blockEdit)
            {
                DrawPreviewTextInRect(renderTarget,
                    L"\u70B9\u51FB\u5176\u4ED6\u533A\u57DF\u5B8C\u6210\u5E76\u91CD\u65B0\u6E32\u67D3 \u00B7 Esc \u5B8C\u6210 \u00B7 Ctrl+S \u4FDD\u5B58",
                    MakeFont(11.5f, false, false, fonts::Role::UI), secondary, inner);
                return;
            }
            if (!inlineCard_.valid || !inlineCard_.hasRenderable)
            {
                const std::wstring message = inlineCard_.statusText.empty()
                    ? L"\u8BED\u6CD5\u9519\u8BEF\uFF0C\u8BF7\u68C0\u67E5\u6E90\u7801\u3002"
                    : inlineCard_.statusText;
                DrawPreviewTextInRect(renderTarget, message,
                    MakeFont(11.5f, false, false, fonts::Role::UI), danger, inner);
                return;
            }
            if (inlineCard_.math)
            {
                const MathTypeset& formula = inlineCard_.formula;
                if (!formula.valid() || formula.width <= 0.0f)
                {
                    return;
                }
                const float formulaHeight = std::max(1.0f, formula.ascent + formula.descent);
                const float scale = std::min(1.0f, std::min(inner.width / formula.width,
                    inner.height / formulaHeight));
                const float originX = inner.x + (inner.width - formula.width * scale) * 0.5f;
                const float originY = inner.y + (inner.height - formulaHeight * scale) * 0.5f;
                if (scale >= 0.999f)
                {
                    DrawMathTypeset(renderTarget, formula, originX, originY + formula.ascent,
                        textColor);
                }
                else
                {
                    D2D1_MATRIX_3X2_F oldTransform{};
                    renderTarget->GetTransform(&oldTransform);
                    const D2D1_MATRIX_3X2_F transform = D2D1::Matrix3x2F::Scale(scale, scale)
                        * D2D1::Matrix3x2F::Translation(originX, originY);
                    renderTarget->SetTransform(transform);
                    DrawMathTypeset(renderTarget, formula, 0.0f, formula.ascent, textColor);
                    renderTarget->SetTransform(oldTransform);
                }
                return;
            }
            const float layoutWidth = inlineCard_.isFlowchart
                ? inlineCard_.flowLayout.width : inlineCard_.sequenceLayout.width;
            const float layoutHeight = inlineCard_.isFlowchart
                ? inlineCard_.flowLayout.height : inlineCard_.sequenceLayout.height;
            if (layoutWidth <= 0.0f || layoutHeight <= 0.0f)
            {
                return;
            }
            const float scale = std::min(1.0f, std::min(inner.width / layoutWidth,
                inner.height / layoutHeight));
            const float originX = inner.x + (inner.width - layoutWidth * scale) * 0.5f;
            const float originY = inner.y + (inner.height - layoutHeight * scale) * 0.5f;
            const MermaidDiagramPalette palette = AppThemeMermaidPalette();
            if (scale >= 0.999f)
            {
                if (inlineCard_.isFlowchart)
                {
                    DrawMermaidFlowchartDiagram(renderTarget, inlineCard_.chart,
                        inlineCard_.flowLayout, originX, originY, palette);
                }
                else
                {
                    DrawMermaidSequenceDiagram(renderTarget, inlineCard_.sequence,
                        inlineCard_.sequenceLayout, originX, originY, palette);
                }
            }
            else
            {
                D2D1_MATRIX_3X2_F oldTransform{};
                renderTarget->GetTransform(&oldTransform);
                const D2D1_MATRIX_3X2_F transform = D2D1::Matrix3x2F::Scale(scale, scale)
                    * D2D1::Matrix3x2F::Translation(originX, originY);
                renderTarget->SetTransform(transform);
                if (inlineCard_.isFlowchart)
                {
                    DrawMermaidFlowchartDiagram(renderTarget, inlineCard_.chart,
                        inlineCard_.flowLayout, 0.0f, 0.0f, palette);
                }
                else
                {
                    DrawMermaidSequenceDiagram(renderTarget, inlineCard_.sequence,
                        inlineCard_.sequenceLayout, 0.0f, 0.0f, palette);
                }
                renderTarget->SetTransform(oldTransform);
            }
        }

        void DrawEmbedded(ID2D1RenderTarget* renderTarget)
        {
            if (renderTarget == nullptr
                || (embeddedImages_.empty() && embeddedDiagrams_.empty()
                    && embeddedSequences_.empty() && embeddedMath_.empty()
                    && embeddedBullets_.empty() && embeddedCode_.empty()
                    && embeddedCheckboxes_.empty() && !inlineCardPresent_))
            {
                return;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            if (area.width <= 0.0f || area.height <= 0.0f)
            {
                return;
            }
            const float contentLeft = area.x + 4.0f;
            const float contentWidth = std::max(0.0f, area.width - 16.0f);
            const float contentTop = PaintOriginY();
            // 嵌入项均按行号升序构建：先求可见行区间再二分裁剪，长文档滚动时不再逐项遍历。
            int firstVisibleLine = 0, lastVisibleLine = -1;
            GetVisibleLineRange(firstVisibleLine, lastVisibleLine);
            if (lastVisibleLine < firstVisibleLine)
            {
                return;
            }
            const int minLine = firstVisibleLine - 2;
            const int maxLine = lastVisibleLine + 2;
            const auto firstAtOrAfter = [](const auto& items, int line)
            {
                return std::lower_bound(items.begin(), items.end(), line,
                    [](const auto& item, int value)
                    {
                        return item.line < value;
                    });
            };
            renderTarget->PushAxisAlignedClip(
                D2D1::RectF(area.x, area.y, area.x + area.width - 8.0f, area.y + area.height),
                D2D1_ANTIALIAS_MODE_ALIASED);
            for (auto it = firstAtOrAfter(embeddedImages_, minLine);
                it != embeddedImages_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedImage& item = *it;
                if (!item.image || item.image->IsNull() || item.width <= 0.0f
                    || item.height <= 0.0f)
                {
                    continue;
                }
                const float top = contentTop + GetLineTopOffsetY(item.line) + 6.0f;
                if (top + item.height < area.y || top > area.y + area.height)
                {
                    continue;
                }
                const float left = contentLeft + (contentWidth - item.width) * 0.5f;
                item.image->Draw(renderTarget, ZufyUI::Rect(left, top, item.width, item.height));
            }
            const MermaidDiagramPalette mermaidPalette = AppThemeMermaidPalette();
            for (auto it = firstAtOrAfter(embeddedDiagrams_, minLine);
                it != embeddedDiagrams_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedDiagram& item = *it;
                const float top = contentTop + GetLineTopOffsetY(item.line) + 8.0f;
                if (top + item.layout.height < area.y || top > area.y + area.height)
                {
                    continue;
                }
                const float left = contentLeft
                    + std::max(0.0f, (contentWidth - item.layout.width) * 0.5f);
                DrawMermaidFlowchartDiagram(renderTarget, item.chart, item.layout, left, top,
                    mermaidPalette);
            }
            for (auto it = firstAtOrAfter(embeddedSequences_, minLine);
                it != embeddedSequences_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedSequence& item = *it;
                const float top = contentTop + GetLineTopOffsetY(item.line) + 8.0f;
                if (top + item.layout.height < area.y || top > area.y + area.height)
                {
                    continue;
                }
                const float left = contentLeft
                    + std::max(0.0f, (contentWidth - item.layout.width) * 0.5f);
                DrawMermaidSequenceDiagram(renderTarget, item.sequence, item.layout, left, top,
                    mermaidPalette);
            }
            const ZufyUI::Color mathColor = ZufyUI::ThemeManager::AppTheme()
                .Get(ZufyUI::ThemeRole::Text);
            for (auto it = firstAtOrAfter(embeddedMath_, minLine);
                it != embeddedMath_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedMath& item = *it;
                if (item.formula.ops.empty() || item.formula.width <= 0.0f)
                {
                    continue;
                }
                const float lineOffset = GetLineTopOffsetY(item.line);
                const float nextOffset = GetLineTopOffsetY(item.line + 1);
                const float lineHeight = nextOffset > lineOffset
                    ? nextOffset - lineOffset
                    : item.formula.ascent + item.formula.descent + 4.0f;
                const float top = contentTop + lineOffset;
                if (top + lineHeight < area.y || top > area.y + area.height)
                {
                    continue;
                }
                const float baseline = top
                    + (lineHeight - (item.formula.ascent + item.formula.descent)) * 0.5f
                    + item.formula.ascent;
                float left = item.display
                    ? contentLeft + std::max(0.0f, (contentWidth - item.formula.width) * 0.5f)
                    : contentLeft + item.x;
                if (!item.display && inlineLineEditSpanMode_ && item.line == inlineLineEditFirst_
                    && left >= lastInlineEditorRect_.x + 4.0f + inlineOriginalWidth_ - 0.5f)
                {
                    left += inlineWidth_ - inlineOriginalWidth_;
                }
                DrawMathTypeset(renderTarget, item.formula, left, baseline, mathColor);
            }
            for (auto it = firstAtOrAfter(embeddedBullets_, minLine);
                it != embeddedBullets_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedBullet& item = *it;
                const float lineOffset = GetLineTopOffsetY(item.line);
                const float nextOffset = GetLineTopOffsetY(item.line + 1);
                const float lineHeight = nextOffset > lineOffset
                    ? nextOffset - lineOffset
                    : item.font.size * 1.4f;
                if (contentTop + lineOffset + lineHeight < area.y
                    || contentTop + lineOffset > area.y + area.height)
                {
                    continue;
                }
                // 行距放大后正文基线相对行盒下移，按正文命中框中心叠绘才能保持符号与文字齐平。
                const float textCenter = GetLineTextCenterOffsetY(item.line);
                const float bulletTop = contentTop + lineOffset + textCenter - lineHeight * 0.5f;
                if (bulletTop + lineHeight < area.y || bulletTop > area.y + area.height)
                {
                    continue;
                }
                const float glyphWidth = item.width > 0.0f ? item.width
                    : std::max(4.0f, MeasurePreviewTextWidth(item.glyph, item.font));
                DrawPreviewTextInRect(renderTarget, item.glyph, item.font, item.color,
                    ZufyUI::Rect(contentLeft + item.x, bulletTop, glyphWidth, lineHeight));
            }
            for (auto it = firstAtOrAfter(embeddedCheckboxes_, minLine);
                it != embeddedCheckboxes_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedCheckbox& item = *it;
                const float lineOffset = GetLineTopOffsetY(item.line);
                const float nextOffset = GetLineTopOffsetY(item.line + 1);
                const float lineHeight = nextOffset > lineOffset
                    ? nextOffset - lineOffset : item.size * 1.5f;
                const float textCenter = GetLineTextCenterOffsetY(item.line);
                const float boxTop = contentTop + lineOffset + textCenter - item.size * 0.5f;
                if (boxTop + lineHeight < area.y || boxTop > area.y + area.height)
                {
                    continue;
                }
                const float boxLeft = contentLeft + item.x;
                const D2D1_ROUNDED_RECT box = D2D1::RoundedRect(
                    D2D1::RectF(boxLeft, boxTop, boxLeft + item.size, boxTop + item.size),
                    4.0f, 4.0f);
                const ZufyUI::Theme& th = ZufyUI::ThemeManager::AppTheme();
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
                if (item.checked)
                {
                    if (FAILED(renderTarget->CreateSolidColorBrush(
                            th.Get(ZufyUI::ThemeRole::Accent).ToD2D(), brush.GetAddressOf()))
                        || !brush)
                    {
                        continue;
                    }
                    renderTarget->FillRoundedRectangle(box, brush.Get());
                    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> checkBrush;
                    if (SUCCEEDED(renderTarget->CreateSolidColorBrush(
                            th.Get(ZufyUI::ThemeRole::TextOnAccent).ToD2D(),
                            checkBrush.GetAddressOf())) && checkBrush)
                    {
                        const float x1 = boxLeft + item.size * 0.24f;
                        const float y1 = boxTop + item.size * 0.52f;
                        const float x2 = boxLeft + item.size * 0.42f;
                        const float y2 = boxTop + item.size * 0.70f;
                        const float x3 = boxLeft + item.size * 0.78f;
                        const float y3 = boxTop + item.size * 0.30f;
                        renderTarget->DrawLine(D2D1::Point2F(x1, y1),
                            D2D1::Point2F(x2, y2), checkBrush.Get(), 2.0f);
                        renderTarget->DrawLine(D2D1::Point2F(x2, y2),
                            D2D1::Point2F(x3, y3), checkBrush.Get(), 2.0f);
                    }
                }
                else
                {
                    if (FAILED(renderTarget->CreateSolidColorBrush(
                            th.Get(ZufyUI::ThemeRole::Border).ToD2D(), brush.GetAddressOf()))
                        || !brush)
                    {
                        continue;
                    }
                    renderTarget->DrawRoundedRectangle(box, brush.Get(), 1.5f);
                }
            }
            DrawHorizontalRules(renderTarget, area);
            DrawCodeCopyButtons(renderTarget, area);
            DrawInlineCard(renderTarget, area);
            renderTarget->PopAxisAlignedClip();
        }

        /** @brief 代码块与表格的渐显过渡：仅对新建/重置的区块绘制柔和淡出遮罩，不做整页遮罩闪烁。 */
        void DrawRevealVeil(ID2D1RenderTarget* renderTarget)
        {
            if (renderTarget == nullptr || revealBlocks_.empty() || revealElapsed_.empty())
            {
                return;
            }
            bool anyBlockActive = false;
            for (const auto& entry : revealElapsed_)
            {
                if (entry.second < kRevealDuration)
                {
                    anyBlockActive = true;
                    break;
                }
            }
            if (!anyBlockActive)
            {
                return;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            if (area.width <= 1.0f || area.height <= 1.0f)
            {
                return;
            }
            int firstVisibleLine = 0, lastVisibleLine = -1;
            GetVisibleLineRange(firstVisibleLine, lastVisibleLine);
            if (lastVisibleLine < firstVisibleLine)
            {
                return;
            }
            const ZufyUI::Color surface = ZufyUI::ThemeManager::AppTheme()
                .Get(ZufyUI::ThemeRole::Surface);
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (FAILED(renderTarget->CreateSolidColorBrush(surface.ToD2D(), brush.GetAddressOf()))
                || !brush)
            {
                return;
            }
            const float contentLeft = area.x + 4.0f;
            const float contentWidth = std::max(0.0f, area.width - 16.0f);
            if (contentWidth <= 1.0f)
            {
                return;
            }
            const float contentTop = PaintOriginY();
            renderTarget->PushAxisAlignedClip(
                D2D1::RectF(area.x, area.y, area.x + area.width - 8.0f, area.y + area.height),
                D2D1_ANTIALIAS_MODE_ALIASED);
            const auto setAlpha = [&](float alpha)
            {
                ZufyUI::Color color = surface;
                color.a = std::clamp(alpha, 0.0f, 1.0f);
                brush->SetColor(color.ToD2D());
            };
            for (const PreviewRevealBlock& block : revealBlocks_)
            {
                const auto found = revealElapsed_.find(block.key);
                if (found == revealElapsed_.end() || found->second >= kRevealDuration)
                {
                    continue;
                }
                if (block.lastLine < firstVisibleLine - 1 || block.firstLine > lastVisibleLine + 1)
                {
                    continue;   // 屏外区块不参与遮罩绘制
                }
                const float t = std::min(1.0f, found->second / kRevealDuration);
                const float eased = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
                const float veil = (1.0f - eased) * 0.90f;
                if (veil <= 0.002f)
                {
                    continue;
                }
                const float top = contentTop + GetLineTopOffsetY(block.firstLine) - block.padTop;
                const float bottom = contentTop + GetLineTopOffsetY(block.lastLine + 1)
                    + block.padBottom;
                if (bottom < area.y || top > area.y + area.height)
                {
                    continue;
                }
                setAlpha(veil);
                const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                    D2D1::RectF(contentLeft, top, contentLeft + contentWidth, bottom),
                    block.radius, block.radius);
                renderTarget->FillRoundedRectangle(rr, brush.Get());
            }
            renderTarget->PopAxisAlignedClip();
        }

        void PlaceScrollBar()
        {
            if (scrollBarRight_ <= 0.0f)
            {
                return;
            }
            RefreshChildren();
            const auto& children = GetChildren();
            if (children.empty() || !children[0] || !children[0]->IsVisible())
            {
                return;
            }
            ZufyUI::UIElement* bar = children[0];   // 基类 RefreshChildren 先放纵向滚动条
            const ZufyUI::Rect rect = bar->GetArrangedRect();
            const float targetX = scrollBarRight_ - rect.width;
            if (std::abs(rect.x - targetX) > 0.5f)
            {
                bar->Arrange(ZufyUI::Rect(targetX, rect.y, rect.width, rect.height));
            }
        }

        float scrollBarRight_ = 0.0f;
        bool overlayScrollBarVisible_ = false;
        std::vector<PreviewEmbeddedImage> embeddedImages_;
        std::vector<PreviewEmbeddedDiagram> embeddedDiagrams_;
        std::vector<PreviewEmbeddedSequence> embeddedSequences_;
        std::vector<PreviewEmbeddedMath> embeddedMath_;
        std::vector<PreviewEmbeddedBullet> embeddedBullets_;
        std::vector<PreviewEmbeddedCheckbox> embeddedCheckboxes_;
        std::vector<PreviewEmbeddedCode> embeddedCode_;
        std::vector<int> ruleLines_;
        std::vector<PreviewRevealBlock> revealBlocks_;
        std::unordered_map<int, float> revealElapsed_;
        int activeCodeBlockId_ = -1;
        int hoveredCodeBlock_ = -1;
        int hoveredCodeFoldBlock_ = -1;
        int hoveredCodeFooterBlock_ = -1;
        int copiedCodeBlock_ = -1;
        float copyFeedbackTimer_ = 0.0f;
        std::shared_ptr<ZufyUI::TextEdit> inlineEditor_;
        std::shared_ptr<ZufyUI::TextEdit> cellEditor_;
        PreviewInlineCard inlineCard_;
        bool inlineCardPresent_ = false;
        std::wstring inlineSourceText_;
        std::vector<float> richMinHeights_;
        ZufyUI::Rect lastInlineEditorRect_;
        ZufyUI::Rect lastCellEditorRect_;
        bool hoveredInlineCopy_ = false;
        float inlineCopyFeedbackTimer_ = 0.0f;
        bool hoveredPreviewCopy_ = false;
        float previewCopyFeedbackTimer_ = 0.0f;
        int clickedGlyph_ = -1;
        DWRITE_TEXT_RANGE inlineRange_{};
        float inlineOriginalWidth_ = 0.0f;
        float inlineMaxWidth_ = 0.0f;
        float inlineWidth_ = 0.0f;
        bool inlineLineEditActive_ = false;
        bool inlineLineEditSpanMode_ = false;
        int inlineLineEditFirst_ = 0;
        int inlineLineEditLast_ = 0;
        float inlineLineEditInset_ = 0.0f;
        float inlineLineEditRightInset_ = 0.0f;
        int cellEditTableId_ = -1;
        int cellEditRow_ = 0;
        int cellEditColumn_ = 0;
    };

    /** @brief 编辑器纵向滚动条：每帧从 Scintilla 拉取行范围，交互与预览滚动条一致。 */
    class EditorScrollBar final : public ZufyUI::ScrollBar
    {
    public:
        using RefreshHandler = std::function<void()>;

        EditorScrollBar() : ZufyUI::ScrollBar(true)
        {
            SetBarWidth(10.0f);
            SetMinLength(26.0f);
            SetHitExtra(4.0f);
            // 分屏/编辑模式需要始终清晰可见的滚动条：关闭空闲缩小，避免静止后淡成细线。
            SetAutoShrink(false);
            SetIdleDelay(2.0f);
        }

        void SetRefreshHandler(RefreshHandler handler) { refresh_ = std::move(handler); }

        void UpdateAnimation(float deltaTime) override
        {
            if (refresh_)
            {
                refresh_();
            }
            ZufyUI::ScrollBar::UpdateAnimation(deltaTime);
        }

    private:
        RefreshHandler refresh_;
    };

    /** @brief 大纲侧边栏：驱动宽度展开/收起，并每帧回调刷新当前章节。 */
    class OutlineSidebar final : public ZufyUI::Card
    {
    public:
        std::function<void()> onFrame;
        std::function<void()> onWidthChanged;
        /** @brief 宽度动画结束回调：用于在展开动画完成后显示内容，避免动画期间内容溢出卡片。 */
        std::function<void()> onAnimationFinished;

        void AnimateWidthTo(float target, bool hideWhenDone)
        {
            startWidth_ = GetWidth();
            elapsed_ = 0.0f;
            targetWidth_ = std::max(0.0f, target);
            hideWhenDone_ = hideWhenDone;
            animating_ = true;
            if (targetWidth_ > 0.0f)
            {
                SetVisible(true);
            }
            RequestRepaint();
        }

        bool IsAnimating() const { return animating_; }
        bool HasActiveAnimation() const override
        {
            return animating_ || ZufyUI::Card::HasActiveAnimation();
        }

        void UpdateAnimation(float deltaTime) override
        {
            bool needsFrame = false;
            if (animating_)
            {
                elapsed_ += std::max(0.0f, deltaTime);
                const float progress = workspace::SidebarProgress(elapsed_);
                if (progress >= 1.0f)
                {
                    SetWidth(targetWidth_);
                    animating_ = false;
                    if (hideWhenDone_ && targetWidth_ <= 0.0f)
                    {
                        SetVisible(false);
                    }
                    if (onWidthChanged)
                    {
                        onWidthChanged();
                    }
                    if (onAnimationFinished)
                    {
                        onAnimationFinished();
                    }
                }
                else
                {
                    SetWidth(startWidth_ + (targetWidth_ - startWidth_) * progress);
                    needsFrame = true;
                    if (onWidthChanged)
                    {
                        onWidthChanged();
                    }
                }
            }
            if (onFrame)
            {
                onFrame();
            }
            if (needsFrame)
            {
                RequestRepaint();
            }
            ZufyUI::Card::UpdateAnimation(deltaTime);
        }

    private:
        float startWidth_ = 0.0f;
        float elapsed_ = 0.0f;
        float targetWidth_ = 0.0f;
        bool hideWhenDone_ = false;
        bool animating_ = false;
        bool fading_ = false;
    };

    // 将选中标记绘制在整行内，使关闭按钮和文档名随拖动一起移动。
    class DocumentTab final : public ZufyUI::RowBox
    {
    public:
        void Select(bool active)
        {
            active_ = active;
            RequestRepaint();
        }

        void Draw(ID2D1RenderTarget* rt) override
        {
            if (!active_ || !rt) return;
            const auto r = GetArrangedRect();
            if (r.width < 20.0f) return;
            const auto& p = GetUiPalette();
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (FAILED(rt->CreateSolidColorBrush(p.selected.ToD2D(), brush.GetAddressOf()))) return;
            rt->FillRoundedRectangle(D2D1::RoundedRect(r.ToD2D(), 7, 7), brush.Get());
            brush->SetColor(p.accent.ToD2D());
            const float y = r.y + r.height;
            rt->FillRoundedRectangle(D2D1::RoundedRect(
                D2D1::RectF(r.x + 9, y - 2, r.x + r.width - 9, y), 1, 1), brush.Get());
        }

    private:
        bool active_ = false;
    };

    /**
     * @brief 标签栏行容器：在 RowBox 布局之上提供「左右拖动排序」能力。
     *
     * 设计要点：
     *  - 拖动期间不重建子元素，也不修改布局；通过 GetChildRenderTransform 给标签叠加绘制平移：
     *    被拖动标签实时跟随鼠标，其余标签平滑移动到目标槽位；
     *  - 插入位置由被拖动标签中心与其余标签（保持原相对顺序、紧凑排列）的中点比较得出，
     *    结果限制在 [0, N-1]，因此拖到最左/最右或鼠标移出标签栏都能得到确定结果；
     *  - 松开鼠标后由宿主应用提交新顺序并重建标签，重建后通过 PlayLanding 把每个标签
     *    从松开瞬间的位置平滑过渡到新槽位（落位动画）；
     *  - 偏移只影响绘制，不影响布局与命中测试；拖动期间由本元素独占鼠标捕获，
     *    捕获被系统夺走时自动取消，不改变文档顺序。
     */
    class TabStripRow final : public ZufyUI::RowBox
    {
    public:
        using ReorderHandler = std::function<void(const std::vector<int>& order,
            const std::vector<float>& landingOffsets)>;

        /** @brief 设置排序提交回调：order 为文档下标的新顺序，landingOffsets 按槽位给出初始视觉偏移。 */
        void SetReorderHandler(ReorderHandler handler)
        {
            reorderHandler_ = std::move(handler);
        }

        /** @brief 是否有标签正在拖动（用于避免拖动结束时误触发标签切换）。 */
        bool IsDragActive() const
        {
            return dragActive_;
        }

        /** @brief 是否处于标签拖拽手势中（已按下待超过阈值，或正在拖动）。 */
        bool IsDragInteractionActive() const
        {
            return pending_ || dragActive_;
        }

        /** @brief 标签重建后同步文档数量（不含末尾“+”按钮）。 */
        void SetDocumentCount(int count)
        {
            docCount_ = count > 0 ? count : 0;
        }

        /** @brief 标签按下：记录起点并接管鼠标捕获；横向移动超过阈值后进入拖动。 */
        void ArmDrag(int docIndex, int docCount, float x, float y)
        {
            (void)y;   // 只按横向位移判定拖动
            CancelDragImmediate();
            RefreshChildren();
            const std::vector<ZufyUI::UIElement*>& children = GetChildren();
            if (docCount < 1 || docIndex < 0 || docIndex >= docCount
                || docCount > static_cast<int>(children.size()))
            {
                return;
            }
            docCount_ = docCount;
            pending_ = true;
            pendingDoc_ = docIndex;
            dragStartX_ = x;
            lastPointerX_ = x;
            const ZufyUI::Rect rect = children[static_cast<size_t>(docIndex)]->GetArrangedRect();
            grabOffset_ = ZufyUI::clamp(x - rect.x, 0.0f, rect.width);
            if (ZufyUI::Window* window = GetWindow())
            {
                window->SetMouseCapture(this);
            }
        }

        void OnMouseMove(float x, float y) override
        {
            (void)y;   // 拖动只跟随横向位置
            if (!pending_ && !dragActive_)
            {
                return;
            }
            lastPointerX_ = x;
            if (!dragActive_)
            {
                // 超过阈值才进入拖动，避免影响普通点击
                if (std::fabs(x - dragStartX_) < kDragThreshold)
                {
                    return;
                }
                if (!BeginDragVisual())
                {
                    pending_ = false;
                    if (ZufyUI::Window* window = GetWindow())
                    {
                        window->ReleaseMouseCapture(this);
                    }
                    return;
                }
            }
            UpdateDragVisual();
        }

        void OnMouseUp(float x, float y) override
        {
            (void)y;
            lastPointerX_ = x;
            if (dragActive_)
            {
                UpdateDragVisual();
                FinishDrag();
            }
            else
            {
                pending_ = false;
            }
            // 无论是否发生拖动都要释放元素级捕获，否则下一次点击会被本元素吞掉
            if (ZufyUI::Window* window = GetWindow())
            {
                window->ReleaseMouseCapture(this);
            }
        }

        /** @brief 鼠标捕获被系统夺走（切窗等）：取消拖动，保持原有顺序。 */
        void OnPointerCancel() override
        {
            const bool wasDragging = dragActive_;
            pending_ = false;
            if (wasDragging)
            {
                CancelDrag();
            }
            if (ZufyUI::Window* window = GetWindow())
            {
                window->ReleaseMouseCapture(this);
            }
        }

        /** @brief 标签重建前重置拖动状态，避免残留旧子元素指针。 */
        void ResetDragState()
        {
            CancelDragImmediate();
        }

        /** @brief 重建标签后播放落位动画：offsetsBySlot 为每个槽位的初始视觉偏移。 */
        void PlayLanding(const std::vector<float>& offsetsBySlot)
        {
            dragActive_ = false;
            draggedElement_ = nullptr;
            childrenDirty_ = true;
            RefreshChildren();
            slotElements_.clear();
            const std::vector<ZufyUI::UIElement*>& children = GetChildren();
            const int count = std::min(docCount_, static_cast<int>(children.size()));
            slotElements_.reserve(static_cast<size_t>(count));
            for (int index = 0; index < count; ++index)
            {
                slotElements_.push_back(children[static_cast<size_t>(index)]);
            }
            // offset_ / targetOffset_ / slotElements_ 三者长度必须一致：
            // 外部传入的落位偏移按槽位截断，避免越界或遗留上一轮拖动的长度。
            offset_.assign(static_cast<size_t>(count), 0.0f);
            const size_t offsetCount = std::min(offset_.size(), offsetsBySlot.size());
            for (size_t index = 0; index < offsetCount; ++index)
            {
                offset_[index] = offsetsBySlot[index];
            }
            targetOffset_.assign(static_cast<size_t>(count), 0.0f);
            landing_ = true;
            RequestRepaint();
        }

        D2D1::Matrix3x2F GetChildRenderTransform(ZufyUI::UIElement* child) const override
        {
            const size_t count = std::min(offset_.size(), slotElements_.size());
            for (size_t index = 0; index < count; ++index)
            {
                if (slotElements_[index] != child)
                {
                    continue;
                }
                if (std::fabs(offset_[index]) < 0.01f)
                {
                    return D2D1::Matrix3x2F::Identity();
                }
                return D2D1::Matrix3x2F::Translation(offset_[index], 0.0f);
            }
            return D2D1::Matrix3x2F::Identity();
        }

        void RefreshChildren() override
        {
            ZufyUI::RowBox::RefreshChildren();
            if (!dragActive_ || draggedElement_ == nullptr)
            {
                return;
            }
            auto it = std::find(childrenView_.begin(), childrenView_.end(), draggedElement_);
            if (it == childrenView_.end())
            {
                return;
            }
            // 被拖动标签最后绘制，避免与相邻标签重叠时被遮挡
            std::rotate(it, it + 1, childrenView_.end());
        }

        void UpdateAnimation(float deltaTime) override
        {
            ZufyUI::RowBox::UpdateAnimation(deltaTime);
            bool changed = false;
            const float factor = std::min(1.0f, std::max(0.0f, deltaTime * kAnimationSpeed));
            const size_t count = std::min(offset_.size(), targetOffset_.size());
            for (size_t index = 0; index < count; ++index)
            {
                if (dragActive_ && static_cast<int>(index) == draggedDoc_)
                {
                    continue;   // 被拖动标签由鼠标位置直接驱动
                }
                const float target = landing_ ? 0.0f : targetOffset_[index];
                const float diff = target - offset_[index];
                if (std::fabs(diff) <= kSnapThreshold)
                {
                    if (offset_[index] != target)
                    {
                        offset_[index] = target;
                        changed = true;
                    }
                    continue;
                }
                offset_[index] += diff * factor;
                changed = true;
            }
            if (changed)
            {
                RequestRepaint();
            }
        }

        bool HasActiveAnimation() const override
        {
            // 拖动期间只有偏移尚未收敛时才需要续帧；指针静止时由鼠标消息驱动重绘，
            // 不再无条件按帧率空转，避免长按拖动时的持续整窗合成造成卡顿。
            for (float value : offset_)
            {
                if (std::fabs(value) > kSnapThreshold)
                {
                    return true;
                }
            }
            return ZufyUI::RowBox::HasActiveAnimation();
        }

        void Draw(ID2D1RenderTarget* renderTarget) override
        {
            if (!dragActive_ || renderTarget == nullptr || draggedDoc_ < 0
                || draggedDoc_ >= static_cast<int>(targetX_.size())
                || draggedDoc_ >= static_cast<int>(widthOf_.size()))
            {
                return;
            }
            const ZufyUI::Color accent = ZufyUI::ThemeManager::AppTheme().Get(ZufyUI::ThemeRole::Accent);
            if (!indicatorBrush_)
            {
                if (FAILED(renderTarget->CreateSolidColorBrush(accent.ToD2D(),
                    indicatorBrush_.GetAddressOf())))
                {
                    return;
                }
            }
            const float holeX = targetX_[static_cast<size_t>(draggedDoc_)];
            const float holeWidth = widthOf_[static_cast<size_t>(draggedDoc_)];
            const float top = slotTop_ + 2.0f;
            const float bottom = slotTop_ + std::max(12.0f, slotHeight_ - 2.0f);

            // 目标槽位占位块：即使被拖动标签遮挡，也能提示松开后的落点
            ZufyUI::Color ghost = accent;
            ghost.a *= 0.16f;
            indicatorBrush_->SetColor(ghost.ToD2D());
            renderTarget->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(holeX, top, holeX + holeWidth, bottom), 8.0f, 8.0f),
                indicatorBrush_.Get());

            // 插入位置指示线：位于目标槽位之前的间隙中
            const float lineX = holeX - GetSpacing() * 0.5f;
            const float lineTop = slotTop_ + 6.0f;
            const float lineBottom = slotTop_ + std::max(12.0f, slotHeight_ - 6.0f);
            indicatorBrush_->SetColor(accent.ToD2D());
            renderTarget->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(lineX - 1.5f, lineTop, lineX + 1.5f, lineBottom), 1.5f, 1.5f),
                indicatorBrush_.Get());
        }

        void ReleaseDeviceResources() override
        {
            indicatorBrush_.Reset();
            ZufyUI::RowBox::ReleaseDeviceResources();
        }

    private:
        static constexpr float kDragThreshold = 4.0f;
        static constexpr float kAnimationSpeed = 22.0f;
        static constexpr float kSnapThreshold = 0.35f;

        bool BeginDragVisual()
        {
            RefreshChildren();
            const std::vector<ZufyUI::UIElement*>& children = GetChildren();
            if (pendingDoc_ < 0 || pendingDoc_ >= docCount_
                || docCount_ > static_cast<int>(children.size()))
            {
                return false;
            }

            dragActive_ = true;
            draggedDoc_ = pendingDoc_;
            draggedElement_ = children[static_cast<size_t>(draggedDoc_)];
            slotElements_.clear();
            layoutX_.assign(static_cast<size_t>(docCount_), 0.0f);
            widthOf_.assign(static_cast<size_t>(docCount_), 0.0f);
            targetX_.assign(static_cast<size_t>(docCount_), 0.0f);
            targetOffset_.assign(static_cast<size_t>(docCount_), 0.0f);
            offset_.assign(static_cast<size_t>(docCount_), 0.0f);
            for (int index = 0; index < docCount_; ++index)
            {
                const ZufyUI::Rect rect = children[static_cast<size_t>(index)]->GetArrangedRect();
                slotElements_.push_back(children[static_cast<size_t>(index)]);
                layoutX_[static_cast<size_t>(index)] = rect.x;
                widthOf_[static_cast<size_t>(index)] = rect.width;
                if (index == 0)
                {
                    layoutStartX_ = rect.x;
                    slotTop_ = rect.y;
                    slotHeight_ = rect.height;
                }
            }
            others_.clear();
            others_.reserve(static_cast<size_t>(docCount_ - 1));
            for (int index = 0; index < docCount_; ++index)
            {
                if (index != draggedDoc_)
                {
                    others_.push_back(index);
                }
            }
            // 其余标签保持原相对顺序并紧凑排列：其中点作为插入位置判定阈值（宽度不同也稳定）
            compactCenters_.clear();
            compactCenters_.reserve(others_.size());
            float cursorX = layoutStartX_;
            for (int doc : others_)
            {
                const float width = widthOf_[static_cast<size_t>(doc)];
                compactCenters_.push_back(cursorX + width * 0.5f);
                cursorX += width + GetSpacing();
            }
            dropSlot_ = draggedDoc_;
            RecomputeTargets();
            childrenDirty_ = true;   // 重建绘制列表，把被拖动标签放到最后
            RequestRepaint();
            return true;
        }

        void UpdateDragVisual()
        {
            if (!dragActive_)
            {
                return;
            }
            const float draggedCenter = lastPointerX_ - grabOffset_
                + widthOf_[static_cast<size_t>(draggedDoc_)] * 0.5f;
            int slot = 0;
            for (float center : compactCenters_)
            {
                if (draggedCenter > center)
                {
                    ++slot;
                }
            }
            slot = std::min(std::max(slot, 0), docCount_ - 1);
            if (slot != dropSlot_)
            {
                dropSlot_ = slot;
                RecomputeTargets();
            }
            // 被拖动标签直接跟随鼠标；其余标签由 UpdateAnimation 平滑趋近目标槽位
            offset_[static_cast<size_t>(draggedDoc_)] =
                (lastPointerX_ - grabOffset_) - layoutX_[static_cast<size_t>(draggedDoc_)];
            RequestRepaint();
        }

        void RecomputeTargets()
        {
            if (docCount_ < 1)
            {
                return;
            }
            order_ = taborder::buildOrder(docCount_, draggedDoc_, dropSlot_);
            if (static_cast<int>(order_.size()) != docCount_)
            {
                order_.clear();
                return;
            }

            float cursorX = layoutStartX_;
            for (int doc : order_)
            {
                targetX_[static_cast<size_t>(doc)] = cursorX;
                cursorX += widthOf_[static_cast<size_t>(doc)] + GetSpacing();
            }
            for (int doc = 0; doc < docCount_; ++doc)
            {
                targetOffset_[static_cast<size_t>(doc)] =
                    targetX_[static_cast<size_t>(doc)] - layoutX_[static_cast<size_t>(doc)];
            }
        }

        void FinishDrag()
        {
            RecomputeTargets();
            dragActive_ = false;
            pending_ = false;
            draggedElement_ = nullptr;
            childrenDirty_ = true;

            const std::vector<int> finalOrder = order_;
            if (static_cast<int>(finalOrder.size()) != docCount_)
            {
                CancelDrag();
                return;
            }
            std::vector<float> landingOffsets(static_cast<size_t>(docCount_), 0.0f);
            bool reordered = false;
            for (int slot = 0; slot < docCount_; ++slot)
            {
                const int doc = finalOrder[static_cast<size_t>(slot)];
                if (doc != slot)
                {
                    reordered = true;
                }
                const float visualX = layoutX_[static_cast<size_t>(doc)] + offset_[static_cast<size_t>(doc)];
                landingOffsets[static_cast<size_t>(slot)] = visualX - targetX_[static_cast<size_t>(doc)];
            }

            if (!reordered || !reorderHandler_)
            {
                CancelDrag();
                return;
            }

            // 先清空偏移进入落位态：宿主原地重排同一批子元素（不销毁、不重建），
            // 再由 PlayLanding 按新槽位把落位偏移装回去，避免松开瞬间闪烁。
            landing_ = true;
            offset_.assign(static_cast<size_t>(docCount_), 0.0f);
            targetOffset_.assign(static_cast<size_t>(docCount_), 0.0f);
            reorderHandler_(finalOrder, landingOffsets);
            RequestRepaint();
        }

        void CancelDrag()
        {
            dragActive_ = false;
            pending_ = false;
            landing_ = false;
            draggedElement_ = nullptr;
            dropSlot_ = -1;
            targetOffset_.assign(offset_.size(), 0.0f);
            order_.clear();
            childrenDirty_ = true;
            RequestRepaint();
        }

        void CancelDragImmediate()
        {
            dragActive_ = false;
            pending_ = false;
            landing_ = false;
            draggedElement_ = nullptr;
            pendingDoc_ = -1;
            draggedDoc_ = -1;
            dropSlot_ = -1;
            docCount_ = 0;
            order_.clear();
            others_.clear();
            offset_.clear();
            targetOffset_.clear();
            targetX_.clear();
            layoutX_.clear();
            widthOf_.clear();
            compactCenters_.clear();
            slotElements_.clear();
            childrenDirty_ = true;
        }

        ReorderHandler reorderHandler_;
        bool pending_ = false;
        bool dragActive_ = false;
        bool landing_ = false;
        int pendingDoc_ = -1;
        int draggedDoc_ = -1;
        int docCount_ = 0;
        int dropSlot_ = -1;
        float dragStartX_ = 0.0f;
        float lastPointerX_ = 0.0f;
        float grabOffset_ = 0.0f;
        float layoutStartX_ = 0.0f;
        float slotTop_ = 0.0f;
        float slotHeight_ = 0.0f;
        std::vector<int> order_;
        std::vector<int> others_;
        std::vector<float> layoutX_;
        std::vector<float> widthOf_;
        std::vector<float> targetX_;
        std::vector<float> offset_;
        std::vector<float> targetOffset_;
        std::vector<float> compactCenters_;
        std::vector<ZufyUI::UIElement*> slotElements_;
        ZufyUI::UIElement* draggedElement_ = nullptr;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> indicatorBrush_;
    };

    /** @brief 标签栏滚动容器：按激活标签平滑定位，忽略鼠标滚轮横向滚动。 */
    class TabScrollViewer final : public ZufyUI::ScrollViewer
    {
    public:
        /** @brief 请求在下次布局后把指定标签滚入可视区；无溢出时保持不动。 */
        void EnsureVisible(const std::shared_ptr<ZufyUI::UIElement>& target)
        {
            target_ = target;
            pending_ = true;
            InvalidateLayout();
        }

        bool OnMouseWheelAt(float x, float y, float deltaX, float deltaY) override
        {
            (void)deltaX;   // 标签栏不支持鼠标滚轮横向滚动
            return ZufyUI::ScrollViewer::OnMouseWheelAt(x, y, 0.0f, deltaY);
        }

        void ArrangeOverride(const ZufyUI::Rect& finalRect) override
        {
            ZufyUI::ScrollViewer::ArrangeOverride(finalRect);
            if (!pending_ || !target_)
            {
                return;
            }
            const ZufyUI::Rect child = target_->GetArrangedRect();
            if (child.width <= 0.0f)
            {
                return;   // 尚未排版，等待下一次布局
            }
            pending_ = false;

            constexpr float kEdgePadding = 8.0f;
            const float currentX = GetScrollOffsetX();
            const float left = child.x - finalRect.x;
            const float right = left + child.width;
            float desiredX = currentX;
            if (left < kEdgePadding)
            {
                desiredX = currentX + left - kEdgePadding;
            }
            else if (right > finalRect.width - kEdgePadding)
            {
                desiredX = currentX + right - finalRect.width + kEdgePadding;
            }
            ScrollTo(desiredX, GetScrollOffsetY(), true);
        }

    private:
        std::shared_ptr<ZufyUI::UIElement> target_;
        bool pending_ = false;
    };

    /** @brief 大文档预览懒加载状态：按块解析源码，滚动到已加载内容底部附近时再追加下一块。 */
    struct App::PreviewLazyState
    {
        bool active = false;
        int documentIndex = -1;
        std::string source;                          // 构建时的源码快照（与分块区间对应）
        std::vector<MarkdownPreviewChunkRange> ranges;
        std::size_t nextChunk = 0;                   // 下一个待解析分块下标
        int loadedLines = 0;                         // 已追加到预览控件的输出行数
        int targetLines = 0;                         // 重建（主题 / 尺寸变化）时需恢复到的已加载行数
        int nextBlockId = 1;
        int nextQuoteId = 1;
        int nextTableId = 0;
        std::size_t outlineCursor = 0;               // 已配对到的大纲条目游标
        MarkdownFootnoteState footnotes;
        bool footnotesAppended = false;
        std::shared_ptr<PreviewRenderStyle> style;   // 渲染上下文（主题 / 字体 / 宽度）
        MarkdownRenderOptions options;
        std::vector<MarkdownHeading> sourceHeadings; // 全文档源码标题
        PreviewScrollAnchor scrollAnchor;
        float previousOffset = 0.0f;
    };

    App::App() = default;

    App::~App()
    {
        if (editor_ && editor_->IsValid())
        {
            HWND editorHwnd = editor_->GetWindowHandle();
            RevokeDragDrop(editorHwnd);
            if (editor_->GetView())
            {
                HWND hostHwnd = editor_->GetView()->GetHostHwnd();
                if (hostHwnd != nullptr)
                {
                    RevokeDragDrop(hostHwnd);
                }
            }
        }
        editorDropTarget_.Reset();
        editorHostDropTarget_.Reset();
        editor_.reset();
        HWND hwnd = window_.GetHwnd();
        if (hwnd != nullptr)
        {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, 0);
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, 0);
        }
        if (iconLarge_ != nullptr)
        {
            DestroyIcon(iconLarge_);
            iconLarge_ = nullptr;
        }
        if (iconSmall_ != nullptr)
        {
            DestroyIcon(iconSmall_);
            iconSmall_ = nullptr;
        }
    }

    int App::Run(const std::vector<std::wstring>& startupFiles)
    {
        if (!CreateWindowAndUi())
        {
            return 1;
        }

        // 第四阶段观察与扩展基础：启动计数 + 注册内置扩展/命令描述（幂等）。
        ObservationMetrics::Instance().RecordAppStart();
        {
            ExtensionRegistry& registry = ExtensionRegistry::Instance();
            if (registry.Extensions().empty())
            {
                ExtensionDescriptor core;
                core.id = "easypad.core";
                core.name = "EasyPad 核心功能";
                core.version = "2.8.0";
                core.description = "内置 Markdown/Mermaid/数学公式/表格/JSON/YAML 与导出能力";
                core.capabilities = {
                    extension::kCapabilityDocumentFormat,
                    extension::kCapabilityMarkdownBlock,
                    extension::kCapabilityExport,
                    extension::kCapabilityCommand,
                };
                registry.RegisterExtension(std::move(core));
                const CommandDescriptor builtins[] = {
                    { "builtin.file.save", "保存当前文档", "文件", "Ctrl+S", true },
                    { "builtin.file.saveAs", "另存为", "文件", "Ctrl+Shift+S", true },
                    { "builtin.file.reload", "从磁盘重新加载", "文件", "F5", true },
                    { "builtin.file.encoding.utf8", "编码：UTF-8", "文件", "", true },
                    { "builtin.file.encoding.utf8bom", "编码：UTF-8 BOM", "文件", "", true },
                    { "builtin.file.encoding.utf16le", "编码：UTF-16 LE", "文件", "", true },
                    { "builtin.file.encoding.utf16be", "编码：UTF-16 BE", "文件", "", true },
                    { "builtin.file.eol.lf", "换行符：LF (Unix)", "文件", "", true },
                    { "builtin.file.eol.crlf", "换行符：CRLF (Windows)", "文件", "", true },
                    { "builtin.edit.find", "查找", "编辑", "Ctrl+F", true },
                    { "builtin.edit.replace", "替换", "编辑", "Ctrl+H", true },
                    { "builtin.edit.duplicateLine", "复制当前行", "编辑", "Ctrl+D", true },
                    { "builtin.edit.deleteLine", "删除当前行", "编辑", "", true },
                    { "builtin.edit.moveLineUp", "上移当前行", "编辑", "Alt+↑", true },
                    { "builtin.edit.moveLineDown", "下移当前行", "编辑", "Alt+↓", true },
                    { "builtin.edit.toggleComment", "切换行注释", "编辑", "Alt+C", true },
                    { "builtin.format.json", "格式化 JSON / YAML", "格式", "Ctrl+Shift+F", true },
                    { "builtin.validate.data", "校验 JSON / YAML", "格式", "Ctrl+Shift+K", true },
                    { "builtin.table.pasteCsv", "从剪贴板粘贴为表格", "格式", "", true },
                    { "builtin.table.copyCsv", "复制当前表格为 CSV", "格式", "", true },
                    { "builtin.export.bundle", "导出文档包", "文件", "", true },
                    { "builtin.export.html", "导出为 HTML", "文件", "", true },
                    { "builtin.view.preview", "切换预览模式", "视图", "Ctrl+Shift+V", true },
                    { "builtin.view.commandPalette", "命令面板", "视图", "Ctrl+Shift+P", true },
                };
                for (const CommandDescriptor& command : builtins)
                {
                    registry.RegisterCommand(command);
                }
            }
        }

        OpenPaths(startupFiles);

        // 显示前把窗口居中到主显示器工作区；每次启动都显式计算，不沿用上次位置。
        CenterMainWindow(window_.GetHwnd());
        window_.Show();
        window_.Run();
        if (wchar_t appData[MAX_PATH] = {}; GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH) > 0)
        {
            ObservationMetrics::Instance().SaveToFile(
                std::filesystem::path(appData) / L"EasyPad" / L"metrics.json");
        }
        editor_.reset();
        return 0;
    }

    bool App::CreateWindowAndUi()
    {
        // 固定初始尺寸：宽 38cm、高 25cm，按 96 DPI 换算为逻辑单位（DIP），
        // 由 ZufyUI 按系统 DPI 还原为物理尺寸，保证不同缩放下的物理大小一致。
        constexpr float kWindowWidthCm = 38.0f;
        constexpr float kWindowHeightCm = 25.0f;
        constexpr float kDipPerCm = 96.0f / 2.54f;
        const int initialWidth = static_cast<int>(std::lround(kWindowWidthCm * kDipPerCm));
        const int initialHeight = static_cast<int>(std::lround(kWindowHeightCm * kDipPerCm));

        if (!window_.Create(initialWidth, initialHeight, kAppTitle))
        {
            return false;
        }

        // 指针位于工具栏 / 标签栏 / 留白等非滚动元素上时，滚轮兜底转发给主滚动区域。
        window_.onWheelUnhandled = [this](float, float deltaY) { return HandleGlobalWheel(deltaY); };

        // 跟随系统明暗：系统个性化设置变化时立即重解析并应用主题
        window_.messageHandler = [this](UINT message, WPARAM wParam, LPARAM lParam,
            LRESULT* result) -> bool
        {
            (void)result;
            if (!insertPanel_.commands.empty() && HandleMarkdownInsertMenu(message, wParam, lParam))
                return true;
            // 全局键盘状态：准确跟踪 Ctrl 按下 / 释放，供预览 Ctrl+滚轮缩放使用。
            if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN)
            {
                if (wParam == VK_CONTROL || wParam == VK_LCONTROL || wParam == VK_RCONTROL)
                {
                    previewCtrlKeyDown_ = true;
                }
            }
            else if (message == WM_KEYUP || message == WM_SYSKEYUP)
            {
                if (wParam == VK_CONTROL || wParam == VK_LCONTROL || wParam == VK_RCONTROL)
                {
                    previewCtrlKeyDown_ = false;
                }
            }
            else if (message == WM_KILLFOCUS)
            {
                previewCtrlKeyDown_ = false;
            }
            // 分屏滚轮同步：预览区没有独立子窗口，滚轮消息先到达主窗口。
            // 命中预览/编辑面板时由同步逻辑接管，避免只滚动预览一侧。
            if (message == WM_MOUSEWHEEL)
            {
                POINT point;
                point.x = static_cast<short>(LOWORD(lParam));
                point.y = static_cast<short>(HIWORD(lParam));
                const int wheelDelta = static_cast<int>(GET_WHEEL_DELTA_WPARAM(wParam));
                // 预览区 Ctrl+滚轮优先拦截为字号缩放，不触发滚动或分屏同步。
                if (HandlePreviewZoomWheel(wheelDelta, point))
                {
                    return true;
                }
                if (HandleSplitWheel(wheelDelta, point))
                {
                    return true;
                }
            }
            if (message == kFocusEditorMessage)
            {
                if (editor_)
                {
                    editor_->FocusEditor();
                }
                return true;
            }
            if (message == kMarkdownInsertMenuMessage)
            {
                if (inlineEdit_.active && (inlineEdit_.spanEdit || inlineEdit_.lineEdit)
                    && window_.GetFocusedElement() == inlineSourceEdit_.get()
                    && inlineSourceEdit_->GetCursorPosition() == 1)
                {
                    const auto draft = inlineSourceEdit_->GetText();
                    if (!draft.empty() && IsMarkdownSlash(draft.front())) ShowMarkdownInsertMenu();
                }
                return true;
            }
            if (message == kFocusInlineEditorMessage)
            {
                if (inlineEdit_.active && inlineSourceEdit_ && inlineSourceEdit_->IsVisible())
                {
                    window_.FocusElement(inlineSourceEdit_.get());
                }
                return true;
            }
            if (message == kFocusTableCellEditorMessage)
            {
                if (tableCellEdit_.active && tableCellEditor_ && tableCellEditor_->IsVisible())
                {
                    window_.FocusElement(tableCellEditor_.get());
                }
                return true;
            }
            if (message == WM_ACTIVATE && LOWORD(wParam) != WA_INACTIVE)
            {
                // 窗口重新获得焦点：延迟投递检查消息，避免打断系统激活流程，也不在激活回调里弹模态框。
                PostMessageW(window_.GetHwnd(), kExternalChangeCheckMessage, 0, 0);
            }
            if (message == kExternalChangeCheckMessage)
            {
                CheckActiveDocumentExternalChange();
                return true;
            }
            if (message == kActivateTabMessage)
            {
                // 关键：标签切换延迟到输入事件派发结束后执行。
                // 若在标签按钮的 Clicked 回调里重建标签栏，ZufyUI 窗口仍持有
                // 指向旧按钮的悬停/焦点/按下指针，连续点击时内存被复用会直接崩溃。
                tabActivationPosted_ = false;
                // 拖拽手势进行中（点击后立即按住拖动）：放弃本次切换，
                // 避免拖动期间替换编辑器内容、变更字体导致标签几何缓存失效并卡顿。
                if (tabBar_ && tabBar_->IsDragInteractionActive())
                {
                    pendingTabIndex_ = -1;
                    return true;
                }
                const int index = pendingTabIndex_;
                pendingTabIndex_ = -1;
                if (index >= 0 && pendingTabEpoch_ == documentEpoch_
                    && index < static_cast<int>(documents_.size()))
                {
                    try
                    {
                        ActivateDocument(index);
                        RefreshFindDialog();
                    }
                    catch (const std::exception& error)
                    {
                        OutputDebugStringA("EasyPad: tab activation failed: ");
                        OutputDebugStringA(error.what());
                        OutputDebugStringA("\n");
                    }
                    catch (...)
                    {
                        OutputDebugStringW(L"EasyPad: tab activation failed with unknown exception.\n");
                    }
                }
                return true;
            }
            if (message == kOpenFilesMessage)
            {
                std::vector<std::wstring> paths;
                paths.swap(pendingOpenFiles_);
                OpenPaths(paths);
                ShowWindow(window_.GetHwnd(), SW_RESTORE);
                SetForegroundWindow(window_.GetHwnd());
                return true;
            }
            if (message == kRemoteImageMessage)
            {
                // 远程图片下载完成：延迟到内容定时器按最新源码重建预览。
                TextDocument* document = ActiveDocument();
                if (document != nullptr && document->language == TextLanguage::MARKDOWN
                    && previewCard_ && previewCard_->IsVisible())
                {
                    previewNeedsRefresh_ = true;
                    if (editor_)
                    {
                        editor_->ArmContentTimer(1);
                    }
                }
                return true;
            }
            if (message == WM_COPYDATA)
            {
                const auto* copyData = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
                if (copyData != nullptr
                    && copyData->dwData == static_cast<ULONG_PTR>(ipc::kOpenFilesData))
                {
                    const std::vector<std::wstring> paths =
                        ipc::decodeOpenPaths(copyData->lpData, copyData->cbData);
                    pendingOpenFiles_.insert(pendingOpenFiles_.end(), paths.begin(), paths.end());
                    if (PostMessageW(window_.GetHwnd(), kOpenFilesMessage, 0, 0))
                    {
                        if (result != nullptr)
                        {
                            *result = 1;
                        }
                        return true;
                    }
                    // 窗口正在销毁：直接打开，避免文件请求丢失。
                    std::vector<std::wstring> pending;
                    pending.swap(pendingOpenFiles_);
                    OpenPaths(pending);
                    if (result != nullptr)
                    {
                        *result = 1;
                    }
                    return true;
                }
                return false;
            }
            if (message == WM_SIZE && ((previewCard_ && previewCard_->IsVisible())
                || (outlineSidebar_ && sidebarState_.IsVisible())
                || recentSidebar_))
            {
                // 预览折行、分屏比例与两侧留白都依赖实际宽度：窗口缩放后按新布局重新计算，
                // 再在下一轮按最终宽度重建预览。
                previewLayoutPending_ = true;
                previewNeedsRefresh_ = previewCard_ && previewCard_->IsVisible();
                if (editor_)
                {
                    editor_->ArmContentTimer(200);
                }
            }
            if (message == WM_SETTINGCHANGE && lParam != 0
                && std::wcscmp(reinterpret_cast<const wchar_t*>(lParam),
                    L"ImmersiveColorSet") == 0
                && themeSystem_.FollowSystem())
            {
                themeSystem_.SetActiveId(themeSystem_.SystemDefaultId(), false);
                ApplyThemeConfig(themeSystem_.Resolved());
            }
            return false;
        };

        window_.SetMinSize(900, 600);

        // 全局快捷键：无论焦点在编辑器、预览还是面板，均响应保存 / 全选 / 查找
        window_.AddKeyHandler([this](int vk) -> bool
        {
            // 修饰键自身的按下事件也会进入快捷键处理：不得当作普通快捷键提交/退出内联编辑。
            if (vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL
                || vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU
                || vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT
                || vk == VK_LWIN || vk == VK_RWIN)
            {
                return false;
            }
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (vk == VK_F5 && !ctrl && !alt && !shift)
            {
                // 全局 F5：无论焦点在编辑器还是预览区，都按磁盘最新内容重新加载当前文档。
                ReloadDocumentFromDisk(activeIndex_, true);
                return true;
            }
            if (!ctrl || alt)
            {
                return false;
            }
            const bool inlineFocused = inlineEdit_.active && inlineSourceEdit_
                && window_.GetFocusedElement() == inlineSourceEdit_.get();
            const bool cellFocused = tableCellEdit_.active && tableCellEditor_
                && window_.GetFocusedElement() == tableCellEditor_.get();
            if (inlineFocused)
            {
                if (vk == 'S')
                {
                    FinishInlineObjectEdit();
                    SaveActiveDocument(shift);
                    return true;
                }
                if (vk == 'Z' || vk == 'Y' || vk == 'A' || vk == 'C' || vk == 'X' || vk == 'V')
                {
                    return false;   // 交给内联源码编辑框自身的撤销 / 选择 / 剪贴板处理
                }
                FinishInlineObjectEdit();   // 其他全局快捷键先提交并退出内联编辑
            }
            if (cellFocused)
            {
                if (vk == 'S')
                {
                    FinishTableCellEdit(false);
                    SaveActiveDocument(shift);
                    return true;
                }
                if (vk == 'Z' || vk == 'Y' || vk == 'A' || vk == 'C' || vk == 'X' || vk == 'V')
                {
                    return false;   // 交给单元格编辑框自身的撤销 / 选择 / 剪贴板处理
                }
                FinishTableCellEdit(false);
            }
            if (vk == 'Z')
            {
                if (editor_)
                {
                    if (shift)
                    {
                        editor_->Redo();
                    }
                    else
                    {
                        editor_->Undo();
                    }
                }
                return true;
            }
            if (vk == 'Y')
            {
                if (editor_)
                {
                    editor_->Redo();
                }
                return true;
            }
            if (vk == 'S')
            {
                SaveActiveDocument(shift);
                return true;
            }
            if (vk == 'B' && shift)
            {
                ToggleSidebar();
                return true;
            }
            if (vk == 'L' && shift)
            {
                ToggleRecentSidebar();
                return true;
            }
            if (vk == 'A')
            {
                if (editor_)
                {
                    editor_->SelectAll();
                }
                return true;
            }
            if (vk == 'F')
            {
                if (shift)
                {
                    FormatActiveDocument();
                }
                else
                {
                    ShowFind();
                }
                return true;
            }
            if (vk == 'H' && !shift)
            {
                ShowReplace();
                return true;
            }
            if (vk == 'P' && shift)
            {
                ShowCommandPalette();
                return true;
            }
            if (vk == 'W' && shift)
            {
                SetWysiwygEnabled(!wysiwygEnabled_);
                return true;
            }
            return false;
        });

        titleBar_ = std::make_shared<ZufyUI::DefaultTitleBar>();
        viewModeToggle_ = std::make_shared<ViewModeToggle>();
        titleBar_->AddCustomButton(viewModeToggle_);
        // 注册自定义按钮时标题栏会先写入系统按钮宽度。
        viewModeToggle_->SetButtonWidth(ViewModeToggle::PreferredWidth);
        viewModeToggle_->Connect(viewModeToggle_->ModeSelected, [this](int mode)
            { SetViewMode(mode); });
        window_.SetCustomTitleBar(titleBar_);

        themeSystem_.Load();
        wrap_ = themeSystem_.WordWrap();
        const ThemeConfig startupTheme = themeSystem_.Resolved();
        ZufyUI::ThemeManager::SetAppTheme(BuildChromeTheme(startupTheme));
        SetUiPalette(BuildUiPalette(startupTheme));
        window_.SetBorderColor(ToColorRef(
            ZufyUI::ThemeManager::AppTheme().Get(ZufyUI::ThemeRole::Border)));
        ApplyWindowBackdrop();
        window_.Connect(window_.BackdropUnsupported, [this]()
        {
            const ZufyUI::Color color = ZufyUI::ThemeManager::AppTheme()
                .Get(ZufyUI::ThemeRole::Backdrop);
            const DWORD tint = 0xFF000000u
                | (static_cast<DWORD>(std::lround(color.r * 255.0f)) << 16)
                | (static_cast<DWORD>(std::lround(color.g * 255.0f)) << 8)
                | static_cast<DWORD>(std::lround(color.b * 255.0f));
            window_.SetBackdrop(ZufyUI::Backdrop::None, tint);
        });
        window_.Connect(window_.Closing, [this](bool* cancel)
        {
            if (inlineEdit_.active)
            {
                FinishInlineObjectEdit();   // 关闭前写回内联编辑草稿
            }
            if (tableCellEdit_.active)
            {
                FinishTableCellEdit(false);   // 关闭前写回表格单元格草稿
            }
            // 关闭前先落盘会话（含未保存内容），与关闭确认结果无关，避免异常退出丢失
            SaveSession();
            std::string error;
            if (!sessionWriter_.Flush(error))
            {
                OutputDebugStringA(("EasyPad: session flush failed: " + error + "\n").c_str());
            }
            if (!CanCloseApplication() && cancel != nullptr)
            {
                *cancel = true;
            }
        });

        root_ = window_.GetRootColumnBox();
        root_->SetMargin(ZufyUI::Thickness(0, 0, 0, 0));
        root_->SetSpacing(0);

        BuildMenuBar();
        BuildToolbar();
        BuildTabStrip();

        EditorHost::Callbacks callbacks;
        callbacks.onTextModified = [this]() { OnTextModified(); };
        callbacks.onSelectionChanged = [this]()
        {
            UpdateCursorStatus();
            UpdateSidebarHighlight();
        };
        callbacks.onContentTimer = [this]() { OnContentTimer(); };
        callbacks.onValidationTimer = [this]() { OnValidationTimer(); };
        callbacks.onScroll = [this]() { UpdateEditorScrollBar(); };
        callbacks.onShortcut = [this](int key, int modifiers) { return OnEditorShortcut(key, modifiers); };
        callbacks.onWheel = [this](int delta, POINT screenPoint)
        {
            return HandleSplitWheel(delta, screenPoint);
        };
        callbacks.onEditorMouseDown = [this]()
        {
            if (inlineEdit_.active)
            {
                FinishInlineObjectEdit();
            }
            if (tableCellEdit_.active)
            {
                FinishTableCellEdit(false);
            }
            if (previewEdit_)
            {
                if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
                {
                    preview->SetActiveCodeBlockId(-1);
                }
            }
        };

        editor_ = std::make_unique<EditorHost>(window_, std::move(callbacks));
        if (!editor_->IsValid())
        {
            ShowMessage(L"启动失败", L"Scintilla 编辑控件创建失败。", ZufyUI::MessageBox::Icon::Error);
            return false;
        }
        editor_->SetWrapMode(static_cast<syntax::WrapMode>(themeSystem_.WrapMode()));
        editor_->ApplyPalette(BuildEditorPalette(startupTheme));
        editor_->SetWhitespaceVisible(showWhitespace_);

        BuildWorkspace();
        BuildProblemsPanel();
        BuildSearchResultsPanel();
        BuildStatusBar();
        ApplyChromeColors();
        statusFeedbackTimer_ = window_.CreateTimer(0);
        if (statusFeedbackTimer_)
        {
            statusFeedbackTimer_->Tick.connect([this]()
            {
                if (statusFeedbackTimer_)
                {
                    statusFeedbackTimer_->Stop();
                }
                if (statusFeedbackLabel_)
                {
                    statusFeedbackLabel_->SetVisible(false);
                }
            });
        }
        ApplyCodeHighlightSettings();

        ApplyWindowIcon();
        SetupFileDrop();

        // 优先恢复上次会话（含未保存内容）；没有可用会话时才显示欢迎文档。
        if (!RestoreSession())
        {
            AddWelcomeDocument();
        }

        UpdateToolbarVisibility();
        UpdateStatus();
        UpdateWindowTitle();
        single_instance::MarkWindow(window_.GetHwnd());
        return true;
    }

    void App::SetupFileDrop()
    {
        if (window_.GetHwnd() == nullptr)
        {
            return;
        }

        // Scintilla 自带文本拖放目标会截获文件拖入；撤销后在编辑窗口与其宿主
        // 重新注册文件落点，保证拖放区域覆盖整个应用窗口。
        if (editor_ && editor_->IsValid())
        {
            HWND editorHwnd = editor_->GetWindowHandle();
            RevokeDragDrop(editorHwnd);
            auto* target = new ZufyUI::detail::WindowDropTarget(&window_);
            if (FAILED(RegisterDragDrop(editorHwnd, target)))
            {
                target->Release();
            }
            else
            {
                editorDropTarget_.Attach(target);
            }

            HWND hostHwnd = editor_->GetView() ? editor_->GetView()->GetHostHwnd() : nullptr;
            if (hostHwnd != nullptr)
            {
                auto* hostTarget = new ZufyUI::detail::WindowDropTarget(&window_);
                if (FAILED(RegisterDragDrop(hostHwnd, hostTarget)))
                {
                    hostTarget->Release();
                }
                else
                {
                    editorHostDropTarget_.Attach(hostTarget);
                }
            }
        }

        window_.SetDropTargetEnabled(true);
        window_.Connect(window_.DragEnter, [this](ZufyUI::DragEventArgs& e) { HandleDragOver(e); });
        window_.Connect(window_.DragOver, [this](ZufyUI::DragEventArgs& e) { HandleDragOver(e); });
        window_.Connect(window_.DragLeave, [this](ZufyUI::DragEventArgs&) { SetDropActive(false); });
        window_.Connect(window_.Drop, [this](ZufyUI::DragEventArgs& e) { HandleFileDrop(e); });

        window_.Connect(ZufyUI::UIZSignals::DrawOverlay,
            [this](ZufyUI::Window* window, ID2D1RenderTarget* renderTarget)
            {
                if (window == &window_)
                {
                    DrawDropOverlay(renderTarget);
                    if (previewCard_ && previewCard_->IsVisible())
                    {
                        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
                        {
                            preview->DrawPreviewCopyOverlay(renderTarget);
                            DrawMarkdownInsertMenu(renderTarget);
                        }
                    }
                }
            });
        window_.Connect(ZufyUI::UIZSignals::GlobalMouseDown,
            [this](ZufyUI::Window* window, float x, float y)
            {
                if (window != &window_ || (!inlineEdit_.active && !tableCellEdit_.active)
                    || !previewEdit_)
                {
                    return;
                }
                if (previewCard_ && previewCard_->IsVisible())
                {
                    auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
                    if (inlineEdit_.active && preview && preview->IsPointInInlineCard(x, y))
                    {
                        return;   // 卡片内点击由预览控件自行处理并保持编辑态
                    }
                    if (tableCellEdit_.active && tableCellEditor_ && tableCellEditor_->IsVisible())
                    {
                        const ZufyUI::Rect cellEditorRect = tableCellEditor_->GetArrangedRect();
                        if (x >= cellEditorRect.x && x <= cellEditorRect.x + cellEditorRect.width
                            && y >= cellEditorRect.y
                            && y <= cellEditorRect.y + cellEditorRect.height)
                        {
                            return;   // 单元格编辑框内点击保持编辑态
                        }
                    }
                    const ZufyUI::Rect pane = previewEdit_->GetArrangedRect();
                    if (x >= pane.x && x <= pane.x + pane.width
                        && y >= pane.y && y <= pane.y + pane.height)
                    {
                        // 预览内其他位置：内联卡片交给 OnPreviewClicked 判断切换或退出；
                        // 表格单元格编辑由预览控件 OnMouseDown 触发提交后退出。
                        return;
                    }
                }
                if (inlineEdit_.active)
                {
                    FinishInlineObjectEdit();
                }
                if (tableCellEdit_.active)
                {
                    FinishTableCellEdit(false);
                }
            });
    }

    void App::HandleDragOver(ZufyUI::DragEventArgs& e)
    {
        const bool hasFiles = e.data.HasFiles();
        e.effect = hasFiles ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        SetDropActive(hasFiles);
    }

    void App::HandleFileDrop(ZufyUI::DragEventArgs& e)
    {
        std::vector<std::wstring> files;
        if (e.data.HasFiles())
        {
            for (const std::wstring& path : e.data.GetFiles())
            {
                std::error_code error;
                if (std::filesystem::is_regular_file(path, error))
                {
                    files.push_back(path);
                }
            }
        }

        e.effect = files.empty() ? DROPEFFECT_NONE : DROPEFFECT_COPY;
        SetDropActive(false);

        for (const std::wstring& path : files)
        {
            if (IsImageFile(path))
            {
                InsertDroppedImage(path, e.x, e.y);
            }
            else
            {
                OpenPath(path);
            }
        }
    }

    void App::InsertDroppedImage(const std::wstring& path, float xDip, float yDip)
    {
        if (editor_ == nullptr || !editor_->IsValid())
        {
            return;
        }
        if (ActiveDocument() == nullptr)
        {
            NewDocument(TextLanguage::MARKDOWN);
        }
        else if (!SupportsMarkdownEditing(ActiveDocument()->language))
        {
            ShowMessage(L"插入图片", L"拖入图片并插入引用仅支持 Markdown 与纯文本文档。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        // 拖到哪插到哪：窗口客户区 DIP 落点换算成屏幕坐标，落在编辑器内时把光标移过去。
        HWND sciHwnd = editor_->GetWindowHandle();
        POINT point{ static_cast<LONG>(xDip * window_.GetDpiScale() / 96.0f),
                     static_cast<LONG>(yDip * window_.GetDpiScale() / 96.0f) };
        ClientToScreen(window_.GetHwnd(), &point);
        RECT editorRect{};
        if (GetWindowRect(sciHwnd, &editorRect) && PtInRect(&editorRect, point))
        {
            ScreenToClient(sciHwnd, &point);
            const std::size_t position = editor_->PositionFromPoint(point.x, point.y);
            if (position != std::string::npos)
            {
                editor_->SelectRange(position, position);
            }
        }

        // Markdown 链接目标里反斜杠是转义符，统一换成正斜杠；尖括号包裹以支持空格路径。
        std::wstring ref = path;
        std::replace(ref.begin(), ref.end(), L'\\', L'/');

        std::wstring alt = FileNameOf(path);
        const std::size_t dot = alt.rfind(L'.');
        if (dot != std::wstring::npos && dot > 0)
        {
            alt.resize(dot);
        }
        // 文件名中的方括号会截断 ![] 语法，替换成空格。
        std::replace_if(alt.begin(), alt.end(),
            [](wchar_t ch) { return ch == L'[' || ch == L']'; }, L' ');

        editor_->InsertText(text::wideToUtf8(L"![" + alt + L"](<" + ref + L">)"));
        editor_->FocusEditor();
    }

    void App::SetDropActive(bool active)
    {
        if (dropActive_ == active)
        {
            return;
        }
        dropActive_ = active;
        if (HWND hwnd = window_.GetHwnd())
        {
            // 拖放期间消息队列被 OLE 连续占满，普通 InvalidateRect 的 WM_PAINT 会被饿死；
            // 用 UPDATENOW 同步重绘，保证拖入/离开时的视觉反馈立即出现。
            RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        }
    }

    void App::DrawDropOverlay(ID2D1RenderTarget* renderTarget)
    {
        if (!dropActive_ || renderTarget == nullptr)
        {
            return;
        }

        const float width = window_.GetClientWidthDip();
        const float height = window_.GetClientHeightDip();
        if (width <= 8.0f || height <= 8.0f)
        {
            return;
        }

        const ZufyUI::Color accent = GetUiPalette().accent;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush;
        if (FAILED(renderTarget->CreateSolidColorBrush(
            D2D1::ColorF(accent.r, accent.g, accent.b, 0.12f), fillBrush.GetAddressOf())))
        {
            return;
        }
        if (FAILED(renderTarget->CreateSolidColorBrush(
            D2D1::ColorF(accent.r, accent.g, accent.b, 1.0f), borderBrush.GetAddressOf())))
        {
            return;
        }

        const D2D1_ROUNDED_RECT outline = D2D1::RoundedRect(
            D2D1::RectF(6.0f, 6.0f, width - 6.0f, height - 6.0f), 14.0f, 14.0f);
        renderTarget->FillRoundedRectangle(outline, fillBrush.Get());
        renderTarget->DrawRoundedRectangle(outline, borderBrush.Get(), 2.5f);
    }

    void App::BuildMenuBar()
    {
        menuBar_ = std::make_shared<ZufyUI::MenuBar>();
        ZufyUI::Menu::DefaultFont = MakeFont(13.0f);
        menuBar_->SetFont(MakeFont(12.5f));

        auto fileMenu = std::make_shared<ZufyUI::Menu>();
        fileMenu->AddItem(L"新建文本          Ctrl+N", [this]() { NewDocument(TextLanguage::PLAIN_TEXT); });
        fileMenu->AddItem(L"新建 Markdown     Ctrl+Shift+N", [this]() { NewDocument(TextLanguage::MARKDOWN); });
        fileMenu->AddSeparator();
        fileMenu->AddItem(L"打开…             Ctrl+O", [this]() { OpenFilesDialog(); });
        fileMenu->AddItem(L"文档对比…         Ctrl+Shift+D", [this]() { ShowDiffWindow(); });
        fileMenu->AddSeparator();
        fileMenu->AddItem(L"保存              Ctrl+S", [this]() { SaveActiveDocument(false); });
        fileMenu->AddItem(L"另存为…           Ctrl+Shift+S", [this]() { SaveActiveDocument(true); });
        {
            auto encodingMenu = std::make_shared<ZufyUI::Menu>();
            encodingMenu->AddItem(L"UTF-8", [this]() { ConvertActiveEncoding(TextEncoding::UTF8); });
            encodingMenu->AddItem(L"UTF-8 BOM", [this]() { ConvertActiveEncoding(TextEncoding::UTF8_BOM); });
            encodingMenu->AddItem(L"UTF-16 LE", [this]() { ConvertActiveEncoding(TextEncoding::UTF16_LE); });
            encodingMenu->AddItem(L"UTF-16 BE", [this]() { ConvertActiveEncoding(TextEncoding::UTF16_BE); });
            fileMenu->AddSubmenu(L"编码", encodingMenu);
            auto eolMenu = std::make_shared<ZufyUI::Menu>();
            eolMenu->AddItem(L"LF (Unix)", [this]() { ConvertActiveEol(EolStyle::LF); });
            eolMenu->AddItem(L"CRLF (Windows)", [this]() { ConvertActiveEol(EolStyle::CRLF); });
            fileMenu->AddSubmenu(L"换行符", eolMenu);
        }
        fileMenu->AddItem(L"从磁盘重新加载    F5",
            [this]() { ReloadDocumentFromDisk(activeIndex_, true); });
        fileMenu->AddSeparator();
        fileMenu->AddItem(L"导出文档包…", [this]() { ExportDocumentBundle(); });
        fileMenu->AddSeparator();
        fileMenu->AddItem(L"打印…             Ctrl+P", [this]() { PrintActiveDocument(); });
        fileMenu->AddItem(L"导出为 PDF…", [this]() { ExportActivePdf(); });
        fileMenu->AddItem(L"导出为 HTML…", [this]() { ExportActiveDocumentAsHtml(); });
        fileMenu->AddSeparator();
        fileMenu->AddItem(L"关闭当前标签      Ctrl+W",
            [this]() { RequestCloseDocument(activeIndex_); });
        fileMenu->AddItem(L"退出",
            [this]() { PostMessageW(window_.GetHwnd(), WM_CLOSE, 0, 0); });
        menuBar_->AddMenu(L"文件(F)", fileMenu);

        auto editMenu = std::make_shared<ZufyUI::Menu>();
        editMenu->AddItem(L"撤销              Ctrl+Z", [this]() { if (editor_) editor_->Undo(); });
        editMenu->AddItem(L"重做              Ctrl+Y", [this]() { if (editor_) editor_->Redo(); });
        editMenu->AddSeparator();
        editMenu->AddItem(L"剪切              Ctrl+X", [this]() { if (editor_) editor_->Cut(); });
        editMenu->AddItem(L"复制              Ctrl+C", [this]() { if (editor_) editor_->Copy(); });
        editMenu->AddItem(L"粘贴              Ctrl+V", [this]() { if (editor_) editor_->Paste(); });
        editMenu->AddItem(L"全选              Ctrl+A", [this]() { if (editor_) editor_->SelectAll(); });
        editMenu->AddSeparator();
        editMenu->AddItem(L"复制当前行          Ctrl+D", [this]() { if (editor_) editor_->DuplicateLine(); });
        editMenu->AddItem(L"删除当前行", [this]() { if (editor_) editor_->DeleteLine(); });
        editMenu->AddItem(L"上移当前行          Alt+↑", [this]() { if (editor_) editor_->MoveLine(true); });
        editMenu->AddItem(L"下移当前行          Alt+↓", [this]() { if (editor_) editor_->MoveLine(false); });
        editMenu->AddItem(L"切换行注释          Alt+C", [this]() { if (editor_) editor_->ToggleLineComment(); });
        editMenu->AddSeparator();
        editMenu->AddItem(L"查找…             Ctrl+F", [this]() { ShowFind(); });
        editMenu->AddItem(L"替换…             Ctrl+H", [this]() { ShowReplace(); });
        menuBar_->AddMenu(L"编辑(E)", editMenu);

        auto formatMenu = std::make_shared<ZufyUI::Menu>();
        formatMenu->AddItem(L"格式化 JSON / YAML    Ctrl+Shift+F", [this]() { FormatActiveDocument(); });
        formatMenu->AddItem(L"校验 JSON / YAML      Ctrl+Shift+K",
            [this]() { ValidateData(true, true, true); });
        formatMenu->AddSeparator();
        {
            const auto ensureMarkdownEditing = [this]() -> bool
            {
                const TextDocument* document = ActiveDocument();
                if (document != nullptr && SupportsMarkdownEditing(document->language))
                {
                    return true;
                }
                ShowMessage(L"Markdown 列表", L"列表操作仅支持 Markdown 与纯文本文档。",
                    ZufyUI::MessageBox::Icon::Info);
                return false;
            };
            auto listMenu = std::make_shared<ZufyUI::Menu>();
            listMenu->AddItem(L"有序列表", [this, ensureMarkdownEditing]()
            {
                if (editor_ && ensureMarkdownEditing())
                {
                    editor_->ApplyListCommand(MarkdownListKind::ORDERED);
                }
            });
            listMenu->AddItem(L"无序列表", [this, ensureMarkdownEditing]()
            {
                if (editor_ && ensureMarkdownEditing())
                {
                    editor_->ApplyListCommand(MarkdownListKind::BULLET);
                }
            });
            listMenu->AddItem(L"任务列表", [this, ensureMarkdownEditing]()
            {
                if (editor_ && ensureMarkdownEditing())
                {
                    editor_->ApplyListCommand(MarkdownListKind::TASK);
                }
            });
            listMenu->AddSeparator();
            listMenu->AddItem(L"增加缩进", [this, ensureMarkdownEditing]()
            {
                if (editor_ && ensureMarkdownEditing())
                {
                    editor_->IndentSelection(true);
                }
            });
            listMenu->AddItem(L"减少缩进", [this, ensureMarkdownEditing]()
            {
                if (editor_ && ensureMarkdownEditing())
                {
                    editor_->IndentSelection(false);
                }
            });
            formatMenu->AddSubmenu(L"Markdown 列表", listMenu);
        }
        {
            auto tableMenu = std::make_shared<ZufyUI::Menu>();
            tableMenu->AddItem(L"插入表格…          Ctrl+T", [this]() { OpenInsertTableDialog(); });
            tableMenu->AddItem(L"插入代码块…        Ctrl+Shift+C", [this]() { OpenInsertCodeBlockDialog(); });
            tableMenu->AddItem(L"插入/编辑数学公式… Ctrl+Shift+E", [this]() { OpenMathEditor(); });
            tableMenu->AddItem(L"插入/编辑 Mermaid 图表… Ctrl+Shift+M", [this]() { OpenMermaidEditor(); });
            tableMenu->AddSeparator();
            tableMenu->AddItem(L"在下方插入行", [this]() { TableInsertRow(true); });
            tableMenu->AddItem(L"在上方插入行", [this]() { TableInsertRow(false); });
            tableMenu->AddItem(L"删除当前行", [this]() { TableDeleteRow(); });
            tableMenu->AddSeparator();
            tableMenu->AddItem(L"在右侧插入列", [this]() { TableInsertColumn(true); });
            tableMenu->AddItem(L"在左侧插入列", [this]() { TableInsertColumn(false); });
            tableMenu->AddItem(L"删除当前列", [this]() { TableDeleteColumn(); });
            tableMenu->AddSeparator();
            tableMenu->AddItem(L"合并单元格", [this]() { TableMergeCells(); });
            tableMenu->AddItem(L"拆分单元格", [this]() { TableSplitCell(); });
            tableMenu->AddSeparator();
            auto alignMenu = std::make_shared<ZufyUI::Menu>();
            alignMenu->AddItem(L"默认对齐", [this]() { TableSetAllAlignment(TableAlignment::DEFAULT); });
            alignMenu->AddItem(L"左对齐", [this]() { TableSetAllAlignment(TableAlignment::LEFT); });
            alignMenu->AddItem(L"居中对齐", [this]() { TableSetAllAlignment(TableAlignment::CENTER); });
            alignMenu->AddItem(L"右对齐", [this]() { TableSetAllAlignment(TableAlignment::RIGHT); });
            tableMenu->AddSubmenu(L"整表对齐", alignMenu);
            tableMenu->AddSeparator();
            tableMenu->AddItem(L"从剪贴板粘贴为表格 (CSV/TSV)",
                [this]() { PasteClipboardAsMarkdownTable(); });
            tableMenu->AddItem(L"复制当前表格为 CSV",
                [this]() { CopyCurrentTableAsCsv(); });
            formatMenu->AddSubmenu(L"Markdown 表格", tableMenu);
        }
        {
            auto viewMenu = std::make_shared<ZufyUI::Menu>();
            viewMenu->AddItem(L"编辑模式", [this]() { SetViewMode(0); });
            viewMenu->AddItem(L"分屏预览", [this]() { SetViewMode(1); });
            viewMenu->AddItem(L"仅预览", [this]() { SetViewMode(2); });
            viewMenu->AddSeparator();
            viewMenu->AddItem(L"所见即所得模式        Ctrl+Shift+W",
                [this]() { SetWysiwygEnabled(!wysiwygEnabled_); });
            formatMenu->AddSubmenu(L"Markdown 视图", viewMenu);
        }
        {
            const auto insertSnippet = [this](const std::string& snippet)
            {
                if (!CanInsertMarkdownBlock() || !editor_)
                {
                    ShowMessage(L"插入片段", L"Markdown 片段模板仅支持 Markdown 与纯文本文档。",
                        ZufyUI::MessageBox::Icon::Info);
                    return;
                }
                const std::string eol = CurrentEol();
                std::string converted = snippet;
                std::size_t pos = 0;
                while (pos < converted.size())
                {
                    const std::size_t found = converted.find('\n', pos);
                    if (found == std::string::npos)
                    {
                        break;
                    }
                    converted.replace(found, 1, eol);
                    pos = found + eol.size();
                }
                const std::size_t start = editor_->GetSelectionStart();
                const std::size_t end = editor_->GetSelectionEnd();
                const std::string text = editor_->GetText();
                const bool atLineStart = start == 0 || text[start - 1] == '\n';
                const bool endsWithEol = converted.size() >= eol.size()
                    && converted.compare(converted.size() - eol.size(), eol.size(), eol) == 0;
                std::string insertion;
                if (!atLineStart)
                {
                    insertion += eol;
                }
                insertion += converted;
                if (!endsWithEol)
                {
                    insertion += eol;
                }
                editor_->ReplaceTextRange(start, end, insertion);
                const std::size_t caret = start + insertion.size();
                editor_->SelectRange(caret, caret);
                PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
            };
            auto snippetMenu = std::make_shared<ZufyUI::Menu>();
            snippetMenu->AddItem(L"行内分式公式",
                [insertSnippet]() { insertSnippet(R"($\frac{a}{b}$)"); });
            snippetMenu->AddItem(L"块级积分公式",
                [insertSnippet]() { insertSnippet("$$\n\\int_{a}^{b} f(x) \\, dx = F(b) - F(a)\n$$"); });
            snippetMenu->AddItem(L"三阶矩阵 (bmatrix)",
                [insertSnippet]() { insertSnippet(
                    "$$\n\\mathbf{A} = \\begin{bmatrix}\n1 & 2 & 3 \\\\\n4 & 5 & 6 \\\\\n7 & 8 & 9\n\\end{bmatrix}\n$$"); });
            snippetMenu->AddItem(L"Mermaid 流程图（含子图）",
                [insertSnippet]() { insertSnippet(
                    "```mermaid\nflowchart TD\n    A[开始] --> B{是否通过}\n    B -->|是| C[结束]\n"
                    "    B -->|否| D[调整参数]\n    subgraph Core [核心处理]\n        D --> A\n    end\n```"); });
            snippetMenu->AddItem(L"Mermaid 时序图",
                [insertSnippet]() { insertSnippet(
                    "```mermaid\nsequenceDiagram\n    participant U as 用户\n    participant E as 编辑器\n"
                    "    U->>E: 输入内容\n    E-->>U: 实时预览\n```"); });
            snippetMenu->AddItem(L"任务清单模板",
                [insertSnippet]() { insertSnippet("- [ ] 待办事项\n- [x] 已完成事项"); });
            formatMenu->AddSubmenu(L"插入片段模板", snippetMenu);
        }
        menuBar_->AddMenu(L"格式(O)", formatMenu);

        auto viewMenu = std::make_shared<ZufyUI::Menu>();
        viewMenu->AddItem(L"命令面板…        Ctrl+Shift+P", [this]() { ShowCommandPalette(); });
        viewMenu->AddSeparator();
        wysiwygMenuItem_ = std::make_shared<ZufyUI::MenuItem>();
        wysiwygMenuItem_->type = ZufyUI::MenuItem::Type::Normal;
        wysiwygMenuItem_->text = L"所见即所得模式        Ctrl+Shift+W";
        wysiwygMenuItem_->checkable = true;
        wysiwygMenuItem_->checked = wysiwygEnabled_;
        window_.Connect(wysiwygMenuItem_->Clicked, [this]()
        {
            SetWysiwygEnabled(wysiwygMenuItem_ && wysiwygMenuItem_->checked);
        });
        viewMenu->items.push_back(wysiwygMenuItem_);
        recentSidebarMenuItem_ = std::make_shared<ZufyUI::MenuItem>();
        recentSidebarMenuItem_->type = ZufyUI::MenuItem::Type::Normal;
        recentSidebarMenuItem_->text = L"显示最近文件侧边栏        Ctrl+Shift+L";
        recentSidebarMenuItem_->checkable = true;
        recentSidebarMenuItem_->checked = recentSidebarExpanded_;
        window_.Connect(recentSidebarMenuItem_->Clicked, [this]()
        {
            SetRecentSidebarExpanded(recentSidebarMenuItem_ && recentSidebarMenuItem_->checked);
        });
        viewMenu->items.push_back(recentSidebarMenuItem_);
        outlineSidebarMenuItem_ = std::make_shared<ZufyUI::MenuItem>();
        outlineSidebarMenuItem_->type = ZufyUI::MenuItem::Type::Normal;
        outlineSidebarMenuItem_->text = L"显示侧边栏        Ctrl+Shift+B";
        outlineSidebarMenuItem_->checkable = true;
        outlineSidebarMenuItem_->checked = sidebarState_.IsVisible();
        window_.Connect(outlineSidebarMenuItem_->Clicked, [this]()
        {
            SetSidebarVisible(outlineSidebarMenuItem_ && outlineSidebarMenuItem_->checked);
        });
        viewMenu->items.push_back(outlineSidebarMenuItem_);
        // 菜单打开时以实际状态为准：关闭按钮隐藏后选项仍保持同步。
        viewMenu->onOpening = [this](ZufyUI::Menu&)
        {
            if (outlineSidebarMenuItem_)
            {
                outlineSidebarMenuItem_->checked = sidebarState_.IsVisible();
            }
            if (recentSidebarMenuItem_)
            {
                recentSidebarMenuItem_->checked = recentSidebarExpanded_;
            }
            if (wysiwygMenuItem_)
            {
                wysiwygMenuItem_->checked = wysiwygEnabled_;
            }
        };
        viewMenu->AddSeparator();
        viewMenu->AddCheckItemCb(L"自动换行          Alt+Z", wrap_, [this](bool on)
        {
            wrap_ = on;
            themeSystem_.SetWrapMode(on ? 1 : 0, true);
            if (editor_)
            {
                editor_->SetWrapMode(static_cast<syntax::WrapMode>(themeSystem_.WrapMode()));
            }
        });
        viewMenu->AddCheckItemCb(L"显示空格与 Tab 标记", showWhitespace_, [this](bool on)
        {
            SetWhitespaceVisible(on);
        });
        viewMenu->AddItem(L"显示/隐藏问题面板", [this]() { ToggleProblems(); });
        menuBar_->AddMenu(L"视图(V)", viewMenu);

        auto settingsMenu = std::make_shared<ZufyUI::Menu>();
        settingsMenu->AddItem(L"主题预览中心…", [this]() { OpenThemeCenter(); });
        settingsMenu->AddItem(L"代码展示设置…", [this]() { OpenCodeHighlightSettings(); });
        menuBar_->AddMenu(L"设置(S)", settingsMenu);

        auto helpMenu = std::make_shared<ZufyUI::Menu>();
        helpMenu->AddItem(L"快捷键说明          Ctrl+/", [this]() { ShowShortcuts(); });
        helpMenu->AddSeparator();
        helpMenu->AddItem(L"关于 EasyPad", [this]() { ShowAbout(); });
        menuBar_->AddMenu(L"帮助(H)", helpMenu);

        window_.SetMenuBar(menuBar_);
    }

    void App::BuildToolbar()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color transparent = Transparent();

        toolbar_ = std::make_shared<ZufyUI::RowBox>();
        toolbar_->SetHeight(34.0f);
        toolbar_->SetSpacing(1.0f);
        toolbar_->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        auto toolbarCard = std::make_shared<ZufyUI::Card>();
        toolbarCard_ = toolbarCard;
        toolbarCard->SetHeight(42.0f);
        toolbarCard->SetMargin(ZufyUI::Thickness(0, 0, 0, 0));
        toolbarCard->SetPadding(4.0f);
        toolbar_->SetMargin(ZufyUI::Thickness(8, 0, 8, 0));
        toolbarCard->SetCornerRadius(0.0f);
        toolbarCard->SetShadow(false);
        toolbarCard->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        toolbarCard->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        toolbarCard->SetContent(toolbar_);

        auto addDivider = [this, theme]()
        {
            auto divider = std::make_shared<ZufyUI::Label>(L"");
            divider->SetWidth(1.0f);
            divider->SetHeight(18.0f);
            divider->SetMargin(ZufyUI::Thickness(5, 0, 5, 0));
            divider->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Divider));
            divider->SetBackgroundCornerRadius(0.5f);
            toolbar_->AddChild(divider);
            return divider;
        };

        auto makeIconButton = [this, transparent, theme](ZufyUI::Icon icon,
            const std::wstring& accessibleName, const std::wstring& tooltip, std::function<void()> action)
        {
            auto button = std::make_shared<ZufyUI::Button>(L"");
            button->SetWidth(30.0f);
            button->SetHeight(30.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(6.0f);
            button->SetIcon(icon, 16.5f);
            button->SetIconColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            button->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            button->SetColors(transparent,
                theme.Get(ZufyUI::ThemeRole::ControlHover),
                theme.Get(ZufyUI::ThemeRole::ControlPressed));
            button->SetAccessibleName(accessibleName);
            button->SetToolTip(tooltip);
            button->SetVerticalStretchWeight(0.0f);
            button->SetHorizontalStretchWeight(0.0f);
            button->SetAutoSizeToText(false);
            ApplyHoverTiming(button);
            button->Connect(button->Clicked, [action = std::move(action)]() { action(); });
            toolbar_->AddChild(button);
            return button;
        };

        constexpr auto iconCode = static_cast<ZufyUI::Icon>(0xE943);       // Code
        constexpr auto iconBulletList = static_cast<ZufyUI::Icon>(0xE8FD); // BulletedList

        auto makeTextIconButton = [this, transparent, theme](const std::wstring& text,
            const std::wstring& accessibleName, const std::wstring& tooltip, std::function<void()> action)
        {
            auto button = std::make_shared<ZufyUI::Button>(text);
            button->SetWidth(30.0f);
            button->SetHeight(30.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(6.0f);
            button->SetFont(MakeFont(13.0f, true));
            button->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            button->SetColors(transparent,
                theme.Get(ZufyUI::ThemeRole::ControlHover),
                theme.Get(ZufyUI::ThemeRole::ControlPressed));
            button->SetAccessibleName(accessibleName);
            button->SetToolTip(tooltip);
            button->SetVerticalStretchWeight(0.0f);
            button->SetHorizontalStretchWeight(0.0f);
            button->SetAutoSizeToText(false);
            ApplyHoverTiming(button);
            button->Connect(button->Clicked, [action = std::move(action)]() { action(); });
            toolbar_->AddChild(button);
            return button;
        };

        newTextButton_ = makeIconButton(ZufyUI::Icon::File, L"新建文本",
            L"新建普通文本（Ctrl+N）", [this]() { NewDocument(TextLanguage::PLAIN_TEXT); });
        // 紧邻「新建文本」：自定义折角文档 + M 图标，避免与空白页入口混淆。
        newMarkdownButton_ = makeIconButton(ZufyUI::Icon::None,
            L"新建 Markdown 文档", L"新建 Markdown 文档",
            [this]()
            {
                // 防抖：300ms 内的重复点击只生效一次，避免连点创建多个文档。
                const auto now = std::chrono::steady_clock::now();
                if (now - lastNewMarkdownClick_ < std::chrono::milliseconds(300))
                {
                    return;
                }
                lastNewMarkdownClick_ = now;
                NewDocument(TextLanguage::MARKDOWN);
            });
        newMarkdownButton_->SetContent(std::make_shared<MarkdownFileIcon>());
        openButton_ = makeIconButton(ZufyUI::Icon::Open, L"打开",
            L"打开文本文件（Ctrl+O）", [this]() { OpenFilesDialog(); });
        saveButton_ = makeIconButton(ZufyUI::Icon::Save, L"保存",
            L"保存当前文档（Ctrl+S）", [this]() { SaveActiveDocument(false); });
        // 文件操作组内紧随保存：全局可用，与当前文档格式无关。
        diffButton_ = makeIconButton(ZufyUI::Icon::None, L"文档对比",
            L"文档对比（Ctrl+Shift+D）", [this]() { ShowDiffWindow(); });
        diffButton_->SetContent(std::make_shared<DiffCompareIcon>());

        toolbarDividerAfterFile_ = addDivider();
        undoButton_ = makeIconButton(ZufyUI::Icon::Undo, L"撤销",
            L"撤销（Ctrl+Z）", [this]() { if (editor_) editor_->Undo(); });
        redoButton_ = makeIconButton(ZufyUI::Icon::Redo, L"重做",
            L"重做（Ctrl+Y）", [this]() { if (editor_) editor_->Redo(); });
        toolbarDividerAfterHistory_ = addDivider();

        headingButton_ = makeTextIconButton(L"H", L"标题", L"切换标题级别（# / ## / ###）",
            [this]() { if (editor_) editor_->ToggleHeading(); });
        headingButton_->SetFont(MakeFont(14.0f, true));

        boldButton_ = makeTextIconButton(L"B", L"加粗", L"加粗（Ctrl+B）",
            [this]() { if (editor_) editor_->ToggleInlineWrap("**", "**"); });
        italicButton_ = makeTextIconButton(L"I", L"斜体", L"斜体（Ctrl+I）",
            [this]() { if (editor_) editor_->ToggleInlineWrap("*", "*"); });
        italicButton_->SetFont(MakeFont(13.5f, true, true));
        strikethroughButton_ = makeTextIconButton(L"~~", L"删除线",
            L"删除线（~~文字~~）",
            [this]() { if (editor_) editor_->ToggleInlineWrap("~~", "~~"); });
        strikethroughButton_->SetFont(MakeFont(11.5f, true));

        linkButton_ = makeIconButton(ZufyUI::Icon::Link, L"链接", L"插入链接（Ctrl+K）",
            [this]() { if (editor_) editor_->InsertLink(); });

        textColorButton_ = makeTextIconButton(L"A", L"文字颜色",
            L"设置选中文字颜色（<span style=\"color:#…\">）", [this]() { PickTextColor(); });
        textColorButton_->SetFont(MakeFont(14.0f, true));

        toolbarDividerBeforeLists_ = addDivider();
        bulletButton_ = makeIconButton(iconBulletList, L"无序列表", L"切换无序列表",
            [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::BULLET); });
        orderedButton_ = makeTextIconButton(L"1.", L"有序列表", L"切换有序列表",
            [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::ORDERED); });
        taskButton_ = makeIconButton(static_cast<ZufyUI::Icon>(0xE9D5), L"任务列表",
            L"切换任务列表",
            [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::TASK); });
        quoteButton_ = makeTextIconButton(L"\u275D", L"引用", L"切换引用块",
            [this]() { if (editor_) editor_->ToggleBlockQuote(); });
        codeButton_ = makeIconButton(iconCode, L"行内代码", L"行内代码（Ctrl+`）",
            [this]() { if (editor_) editor_->ToggleInlineWrap("`", "`"); });
        footnoteButton_ = makeTextIconButton(L"[^1]", L"脚注",
            L"插入脚注引用与文末定义（[^1]）",
            [this]() { if (editor_) editor_->InsertFootnote(); });
        footnoteButton_->SetFont(MakeFont(10.0f, true));

        toolbarDividerBeforeInsert_ = addDivider();
        insertTableButton_ = makeIconButton(ZufyUI::Icon::None, L"插入表格",
            L"插入 Markdown 表格（Ctrl+T）", [this]() { OpenInsertTableDialog(); });
        insertTableButton_->SetContent(std::make_shared<TableInsertIcon>());
        insertCodeBlockButton_ = makeTextIconButton(L"{}", L"插入代码块",
            L"插入 Markdown 代码块（Ctrl+Shift+C）",
            [this]() { OpenInsertCodeBlockDialog(); });
        insertMathButton_ = makeTextIconButton(L"\u2211", L"数学公式",
            L"插入/编辑数学公式（Ctrl+Shift+E）", [this]() { OpenMathEditor(); });
        insertMathButton_->SetFont(MakeFont(15.0f, true, false, fonts::Role::LATIN));
        insertMermaidButton_ = makeIconButton(ZufyUI::Icon::None, L"编辑 Mermaid 图表",
            L"插入/编辑 Mermaid 图表（Ctrl+Shift+M）", [this]() { OpenMermaidEditor(); });
        insertMermaidButton_->SetContent(std::make_shared<MermaidInsertIcon>());
        toolbarDividerAfterFormat_ = addDivider();

        formatButton_ = makeTextIconButton(L"格式化", L"格式化", L"格式化 JSON / YAML（Ctrl+Shift+F）",
            [this]() { FormatActiveDocument(); });
        formatButton_->SetWidth(58.0f);
        formatButton_->SetFont(MakeFont(11.5f));

        validateButton_ = makeTextIconButton(L"校验", L"校验", L"校验 JSON / YAML（Ctrl+Shift+K）",
            [this]() { ValidateData(true, true, true); });
        validateButton_->SetWidth(48.0f);
        validateButton_->SetFont(MakeFont(11.5f));

        auto stretch = std::make_shared<ZufyUI::Label>(L"");
        stretch->SetHeight(1.0f);
        stretch->SetHorizontalStretchWeight(1.0f);
        toolbar_->AddChild(stretch);

        // 主视图侧边栏显隐入口：左侧最近文件栏与右侧大纲栏各自独立开关。
        recentSidebarToggleButton_ = makeIconButton(ZufyUI::Icon::None, L"切换最近文件侧边栏",
            L"展开/收起最近文件侧边栏（Ctrl+Shift+L）", [this]() { ToggleRecentSidebar(); });
        recentSidebarToggleIcon_ = std::make_shared<SidebarToggleIcon>(true);
        recentSidebarToggleButton_->SetContent(recentSidebarToggleIcon_);

        sidebarToggleButton_ = makeIconButton(ZufyUI::Icon::None, L"切换侧边栏",
            L"显示/隐藏侧边栏（Ctrl+Shift+B）", [this]() { ToggleSidebar(); });
        sidebarToggleIcon_ = std::make_shared<SidebarToggleIcon>();
        sidebarToggleButton_->SetContent(sidebarToggleIcon_);

        settingsButton_ = makeIconButton(ZufyUI::Icon::Settings, L"设置",
            L"打开主题预览中心", [this]() { OpenThemeCenter(); });

        root_->AddChild(toolbarCard);
    }

    void App::BuildTabStrip()
    {
        tabBar_ = std::make_shared<TabStripRow>();
        tabBar_->SetSpacing(4.0f);
        tabBar_->SetHeight(32.0f);
        tabBar_->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        // 标签按文件名自适应宽度，超出视口交给横向滚动，避免等比压缩产生截断与空白
        tabBar_->SetFitToAvailable(false);
        tabBar_->SetReorderHandler([this](const std::vector<int>& order,
            const std::vector<float>& landingOffsets)
        {
            ApplyTabReorder(order, landingOffsets);
        });

        tabScroll_ = std::make_shared<TabScrollViewer>();
        tabScroll_->SetHeight(38.0f);
        tabScroll_->SetMargin(ZufyUI::Thickness(12, 5, 12, 1));
        tabScroll_->SetHorizontalScrollEnabled(true);
        tabScroll_->SetVerticalScrollEnabled(false);
        tabScroll_->SetVerticalScrollBarVisibility(ZufyUI::ScrollViewer::ScrollBarVisibility::Hidden);
        tabScroll_->SetHorizontalScrollBarVisibility(ZufyUI::ScrollViewer::ScrollBarVisibility::Auto);
        tabScroll_->SetScrollBarWidth(6.0f);
        tabScroll_->SetContent(tabBar_);

        root_->AddChild(tabScroll_);
    }

    void App::BuildWorkspace()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();

        workspace_ = std::make_shared<ZufyUI::RowBox>();
        workspace_->SetSpacing(2.0f);
        workspace_->SetFillHeight(true);
        workspace_->SetHorizontalStretchWeight(1.0f);
        workspace_->SetVerticalStretchWeight(1.0f);

        editorPane_ = std::make_shared<ZufyUI::Card>();
        editorPane_->SetPadding(0.0f);
        editorPane_->SetCornerRadius(8.0f);
        editorPane_->SetShadow(false);
        editorPane_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        editorPane_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        editorPane_->SetFillWidth(true);
        editorPane_->SetFillHeight(true);
        editorPane_->SetHorizontalStretchWeight(1.0f);
        editor_->GetView()->SetFillWidth(true);
        editor_->GetView()->SetFillHeight(true);
        // 编辑器右侧留出独立条带放自定义滚动条：Scintilla 是浮动的顶层窗口，
        // 画在其上的 ZufyUI 元素会被 airspace 遮住，因此滚动条必须与编辑视图并排。
        auto editorScroll = std::make_shared<EditorScrollBar>();
        editorScroll->SetWidth(12.0f);
        editorScroll->SetFillHeight(true);
        editorScroll->SetVisible(false);
        editorScroll_ = editorScroll;
        editorScroll->ValueChanged = [this](float value, bool)
        {
            if (!editor_)
            {
                return;
            }
            const float dpi = window_.GetDpiScale() > 0.0f ? window_.GetDpiScale() : 96.0f;
            const float lineHeight = editor_->GetLineHeightPx() * 96.0f / dpi;
            if (lineHeight <= 0.0f)
            {
                return;
            }
            editor_->SetTopVisibleLine(
                static_cast<int>(std::lround(value / lineHeight)));
            if (IsSplitScrollSyncActive())
            {
                SyncPreviewToEditor();
            }
        };
        editorScroll->SetRefreshHandler([this]() { UpdateEditorScrollBar(); });
        auto editorRow = std::make_shared<ZufyUI::RowBox>();
        editorRow->SetSpacing(0.0f);
        editorRow->SetFillWidth(true);
        editorRow->SetFillHeight(true);
        // 分屏对齐：预览卡片有 18 DIP 内边距 + 2 DIP 文本顶距，编辑区使用相同顶部留白，
        // 使左右两侧正文行盒顶部处于同一水平线上。

        editorRow->AddChild(editor_->GetView());
        editorRow->AddChild(editorScroll);
        // 分屏标题各占 24 DIP，保留两侧正文相同的首行基线。
        auto paneContent = [](const std::shared_ptr<ZufyUI::UIElement>& body,
            std::shared_ptr<ZufyUI::Label>& caption, const wchar_t* title, float inset)
        {
            auto column = std::make_shared<ZufyUI::ColumnBox>();
            // 把上边距放在卡片内容层，避免伸缩行重复占用分配给正文的高度。
            column->SetMargin(ZufyUI::Thickness(0, inset, 0, 0));
            column->SetSpacing(inset > 0 ? 2.0f : 0.0f);
            column->SetFillHeight(true);
            column->SetFillWidth(true);
            caption = std::make_shared<ZufyUI::Label>(title);
            caption->SetFont(MakeFont(12.0f, true));
            caption->SetHeight(24);
            caption->SetMargin(ZufyUI::Thickness(inset, 0, 0, 0));
            caption->SetVisible(false);
            column->AddChild(caption);
            column->AddChild(body);
            return column;
        };
        editorRow->SetVerticalStretchWeight(1.0f);
        editorPane_->SetContent(paneContent(editorRow, sourceCaption_, L"Markdown 源码", 18));
        workspace_->AddChild(editorPane_);

        previewCard_ = std::make_shared<ZufyUI::Card>();
        previewCard_->SetFillWidth(true);
        previewCard_->SetFillHeight(true);
        previewCard_->SetHorizontalStretchWeight(1.0f);
        previewCard_->SetPadding(18.0f);
        previewCard_->SetCornerRadius(8.0f);
        previewCard_->SetShadow(false);
        previewCard_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        previewCard_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        previewCard_->SetVisible(false);

        previewEdit_ = std::make_shared<PreviewTextEdit>();
        previewEdit_->SetBaseFont(MakeFont(17.0f));
        // 预览统一使用 1.35 倍行距，标题、列表、表格等样式按同一倍率放大。
        previewEdit_->SetLineSpacingScale(1.35f);
        // 预览中的富文本行高包含字体回退度量，源码按常规正文行距排版。
        if (editor_)
        {
            editor_->SetPlainTextLineHeightDip(28.0f);
        }
        // 预览隐藏行号；正文在 BuildPreview 中按实际字体度量折行（含代码块长行），
        // 控件本身保持 NoWrap，保证富文本多色 Run 按单行精确绘制、右侧内容不被裁切。
        previewEdit_->SetWrapMode(ZufyUI::TextEdit::WrapMode::NoWrap);
        previewEdit_->SetShowLineNumbers(false);
        previewEdit_->SetTabSize(4);
        previewEdit_->SetInsertSpaces(true);
        previewEdit_->SetShowNewlines(false);
        previewEdit_->SetShowCurrentLine(false);
        previewEdit_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        previewEdit_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        previewEdit_->SetSelectionColor(theme.Get(ZufyUI::ThemeRole::Selection));
        previewEdit_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Surface));
        previewEdit_->SetCornerRadius(0.0f);
        previewEdit_->SetScrollBarWidth(10.0f);
        previewEdit_->SetScrollBarAutoShrink(false);
        previewEdit_->SetFillWidth(true);
        previewEdit_->SetFillHeight(true);
        previewEdit_->SetVerticalStretchWeight(1.0f);
        previewEdit_->Connect(previewEdit_->Clicked, [this](int pos) { OnPreviewClicked(pos); });
        previewEdit_->Connect(previewEdit_->TableAppendRequested,
            [this](int tableId, int axis) { OnPreviewTableAppend(tableId, axis); });
        previewEdit_->Connect(previewEdit_->TableDeleteRequested,
            [this]() { OnPreviewTableDelete(); });
        previewEdit_->SetContextMenuFactory([this]() { return BuildPreviewTableMenu(); });

        inlineSourceEdit_ = std::make_shared<InlineSourceTextEdit>();
        inlineSourceEdit_->SetBaseFont(MakeFont(13.5f, false, false, fonts::Role::CODE));
        inlineSourceEdit_->SetShowLineNumbers(true);
        inlineSourceEdit_->SetWrapMode(ZufyUI::TextEdit::WrapMode::WidgetWidth);
        inlineSourceEdit_->SetLineSpacingScale(1.3f);
        inlineSourceEdit_->SetTabSize(4);
        inlineSourceEdit_->SetInsertSpaces(true);
        inlineSourceEdit_->SetShowNewlines(false);
        inlineSourceEdit_->SetShowCurrentLine(false);
        inlineSourceEdit_->SetVisible(false);
        inlineSourceEdit_->Connect(inlineSourceEdit_->TextChanged,
            [this](const std::wstring& draft) { OnInlineSourceChanged(draft); });
        inlineSourceEdit_->onEscape = [this]() { FinishInlineObjectEdit(); };
        inlineSourceEdit_->onCommit = [this]() { FinishInlineObjectEdit(); };
        inlineSourceEdit_->onBackspaceAtStart = [this]() { return HandleInlineBackspaceAtStart(); };
        inlineSourceEdit_->onInput = [this](wchar_t ch) { HandleInlineInput(ch); };

        tableCellEditor_ = std::make_shared<TableCellTextEdit>();
        tableCellEditor_->SetBaseFont(MakeFont(previewFontSize_, false, false, fonts::Role::UI));
        tableCellEditor_->SetWrapMode(ZufyUI::TextEdit::WrapMode::WidgetWidth);
        tableCellEditor_->SetShowLineNumbers(false);
        tableCellEditor_->SetShowNewlines(false);
        tableCellEditor_->SetShowCurrentLine(false);
        tableCellEditor_->SetLineSpacingScale(1.2f);
        tableCellEditor_->SetTabSize(4);
        tableCellEditor_->SetCornerRadius(6.0f);
        tableCellEditor_->SetVisible(false);
        tableCellEditor_->onCommit = [this]() { FinishTableCellEdit(false); };
        tableCellEditor_->onCancel = [this]() { FinishTableCellEdit(true); };
        tableCellEditor_->onNavigate = [this](int dx, int dy) { NavigateTableCell(dx, dy); };
        tableCellEditor_->onTab = [this](bool backward)
        {
            const TableCellEditState state = tableCellEdit_;
            if (!FinishTableCellEdit(false))
            {
                return;
            }
            if (!state.active || state.tableId < 0
                || state.tableId >= static_cast<int>(previewTables_.size()))
            {
                return;
            }
            const PreviewTableGrid& table = previewTables_[static_cast<std::size_t>(state.tableId)];
            const int columns = table.columnCount;
            const int total = table.rowCount * columns;
            if (columns <= 0 || total <= 0
                || static_cast<int>(table.cells.size()) < total)
            {
                return;
            }
            const int current = state.row * columns + state.column;
            for (int step = 1; step < total; ++step)
            {
                const int raw = current + (backward ? -step : step);
                const int index = ((raw % total) + total) % total;
                if (index == current)
                {
                    break;
                }
                const PreviewTableCell& cell = table.cells[static_cast<std::size_t>(index)];
                if (cell.covered)
                {
                    continue;
                }
                StartTableCellEdit(state.tableId, index / columns, index % columns);
                return;
            }
        };
        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
        {
            preview->SetInlineEditor(inlineSourceEdit_);
            preview->SetCellEditor(tableCellEditor_);
            // 用户滚动（滚轮 / 滚动条拖动）接近已加载内容底部时按需追加后续分块。
            preview->onUserScroll = [this]() { EnsurePreviewChunksLoaded(); };
            preview->onWidthChanged = [this]()
            {
                if (editor_ && previewCard_->IsVisible())
                {
                    previewLayoutPending_ = true;
                    editor_->ArmContentTimer(100);
                }
            };
            preview->onInlineCardPressed = [this]()
            {
                PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
            };
            preview->onLineStartSlash = [this](int line, wchar_t ch)
            {
                if (!wysiwygEnabled_ || tableCellEdit_.active || !ActiveDocument()
                    || ActiveDocument()->language != TextLanguage::MARKDOWN) return;
                if (!inlineEdit_.active)
                {
                    const auto it = previewLineSourceOffsets_.find(line);
                    if (it == previewLineSourceOffsets_.end() || it->second > ActiveDocument()->text.size()) return;
                    StartInlineLineEdit(it->second, line);
                    if (inlineEdit_.active) inlineSourceEdit_->SetCursorPosition(0);
                }
                if (!inlineEdit_.active || !(inlineEdit_.lineEdit || inlineEdit_.spanEdit)) return;
                window_.FocusElement(inlineSourceEdit_.get());
                inlineSourceEdit_->OnChar(ch);
            };
            preview->onInlineLineEditDismiss = [this]() { FinishInlineObjectEdit(); };
            preview->onToggleCodeFold = [this](int blockId) { TogglePreviewCodeFold(blockId); };
            preview->onTableCellClicked = [this](int tableId, int row, int column)
            {
                OnPreviewTableCellClicked(tableId, row, column);
            };
            preview->onTableCellEditCommitRequested = [this]() { FinishTableCellEdit(false); };
        }
        StyleInlineSourceEditor();
        StyleTableCellEditor();
        previewCard_->SetContent(paneContent(previewEdit_, previewCaption_, L"实时预览", 0));
        workspace_->AddChild(previewCard_);

        editorPane_->SetMinWidth(1.0f);
        previewCard_->SetMinWidth(1.0f);

        splitDivider_ = std::make_shared<SplitDivider>();
        auto divider = std::static_pointer_cast<SplitDivider>(splitDivider_);
        divider->SetRatioHandler([this](float x)
        {
            const ZufyUI::Rect rect = workspace_->GetArrangedRect();
            const float workspaceWidth = workspace_->GetWidth() > 0.0f
                ? workspace_->GetWidth() : rect.width;
            const float spacing = workspace_->GetSpacing();
            const float dividerWidth = splitDivider_->GetWidth() > 0.0f
                ? splitDivider_->GetWidth() : 10.0f;
            if (workspaceWidth <= 0.0f)
            {
                return;
            }
            // 可用宽度：去掉两侧 spacing 与分隔条自身宽度
            const float usable = workspaceWidth - spacing * 2.0f - dividerWidth;
            if (usable <= 0.0f)
            {
                return;
            }
            // 目标：分界线中心跟随鼠标（分隔条紧跟编辑区面板，间隔一个 spacing）
            float editorWidth = x - rect.x - spacing - dividerWidth * 0.5f;
            splitRatio_ = workspace::PaneWidth(usable, editorWidth / usable) / usable;
            ApplySplitRatio();
            if (previewCard_ && previewCard_->IsVisible())
            {
                // 比例变化会改变预览控件宽度：下一轮按新宽度重算留白，再重建保证折行正确
                previewLayoutPending_ = true;
                previewNeedsRefresh_ = true;
                if (editor_)
                {
                    editor_->ArmContentTimer(120);
                }
            }
        });
        workspace_->InsertChild(1, splitDivider_);
        splitDivider_->SetVisible(false);
        ApplySplitRatio();

        // 工作区与大纲侧边栏并排：侧边栏与编辑卡片同高，宽度随窗口响应式调整。
        workspaceRow_ = std::make_shared<ZufyUI::RowBox>();
        workspaceRow_->SetSpacing(8.0f);
        workspaceRow_->SetFillWidth(true);
        workspaceRow_->SetFillHeight(true);
        workspaceRow_->SetHorizontalStretchWeight(1.0f);
        workspaceRow_->SetVerticalStretchWeight(1.0f);
        workspaceRow_->SetMargin(ZufyUI::Thickness(12, 0, 12, 0));
        workspace_->SetMargin(ZufyUI::Thickness(0, 0, 0, 0));

        auto sidebar = std::make_shared<OutlineSidebar>();
        outlineSidebar_ = sidebar;
        sidebar->SetWidth(200.0f);
        sidebar->SetFillHeight(true);
        sidebar->SetCornerRadius(8.0f);
        sidebar->SetShadow(false);
        sidebar->SetPadding(10.0f);
        sidebar->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        sidebar->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        sidebar->onWidthChanged = [this]() { ApplySplitRatio(); };
        sidebar->onFrame = [this]() { UpdateSidebarHighlight(); };

        // 侧边栏功能按钮组：大纲 / 函数列表（复用同一展示区域，默认隐藏）。
        sidebarTabOutline_ = std::make_shared<OutlineToggleButton>(
            0.0f, 28.0f, true, L"大纲", 12.5f);
        sidebarTabOutline_->SetFillWidth(true);
        sidebarTabOutline_->SetHorizontalStretchWeight(1.0f);
        sidebarTabOutline_->Connect(sidebarTabOutline_->Clicked, [this]()
        {
            SetSidebarPanel(SidebarPanel::OUTLINE);
        });
        sidebarTabFunctions_ = std::make_shared<OutlineToggleButton>(
            0.0f, 28.0f, false, L"函数列表", 12.5f);
        sidebarTabFunctions_->SetFillWidth(true);
        sidebarTabFunctions_->SetHorizontalStretchWeight(1.0f);
        sidebarTabFunctions_->Connect(sidebarTabFunctions_->Clicked, [this]()
        {
            SetSidebarPanel(SidebarPanel::FUNCTIONS);
        });

        outlineCloseButton_ = std::make_shared<ZufyUI::Button>(L"×");
        outlineCloseButton_->SetAutoSizeToText(false);
        outlineCloseButton_->SetWidth(24.0f);
        outlineCloseButton_->SetHeight(22.0f);
        outlineCloseButton_->SetCornerRadius(6.0f);
        outlineCloseButton_->SetPadding(0.0f);
        outlineCloseButton_->SetFont(MakeFont(14.0f, false, false, fonts::Role::UI));
        ApplyHoverTiming(outlineCloseButton_);
        outlineCloseButton_->Connect(outlineCloseButton_->Clicked, [this]()
        {
            SetSidebarVisible(false);
        });

        auto sidebarHeader = std::make_shared<ZufyUI::RowBox>();
        sidebarHeader->SetSpacing(4.0f);
        sidebarHeader->SetHeight(28.0f);
        sidebarHeader->AddChild(sidebarTabOutline_);
        sidebarHeader->AddChild(sidebarTabFunctions_);
        sidebarHeader->AddChild(outlineCloseButton_);

        // 展开/收起按钮：自绘悬浮反馈（强调色底纹、描边、轻微缩放），响应延迟 40ms。
        outlineCollapseAllButton_ = std::make_shared<OutlineToggleButton>(
            44.0f, 22.0f, false, L"收起", 11.0f);
        outlineCollapseAllButton_->Connect(outlineCollapseAllButton_->Clicked, [this]()
        {
            bool anyExpanded = false;
            for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
            {
                if (outlineChildCount_.size() > i && outlineChildCount_[i] > 0
                    && !IsOutlineCollapsed(static_cast<int>(i)))
                {
                    anyExpanded = true;
                    break;
                }
            }
            SetAllOutlineCollapsed(anyExpanded);
        });

        auto outlineTools = std::make_shared<ZufyUI::RowBox>();
        outlineTools->SetSpacing(4.0f);
        outlineTools->SetHeight(22.0f);
        outlineCount_ = std::make_shared<ZufyUI::Label>(L"");
        outlineCount_->SetFont(MakeFont(11.0f));
        outlineCount_->SetMargin(ZufyUI::Thickness(5, 0, 0, 0));
        outlineCount_->SetAlignment(ZufyUI::Label::HAlign::Left, ZufyUI::Label::VAlign::Center);
        outlineTools->AddChild(outlineCount_);
        auto toolsStretch = std::make_shared<ZufyUI::Label>(L"");
        toolsStretch->SetHeight(1.0f);
        toolsStretch->SetFillWidth(true);
        toolsStretch->SetHorizontalStretchWeight(1.0f);
        outlineTools->AddChild(toolsStretch);
        outlineTools->AddChild(outlineCollapseAllButton_);

        outlineList_ = std::make_shared<ZufyUI::ColumnBox>();
        outlineList_->SetSpacing(2.0f);

        outlinePanel_ = std::make_shared<ZufyUI::ColumnBox>();
        outlinePanel_->SetSpacing(4.0f);
        outlinePanel_->SetFillWidth(true);
        outlinePanel_->AddChild(outlineTools);
        outlinePanel_->AddChild(outlineList_);

        functionList_ = std::make_shared<ZufyUI::ColumnBox>();
        functionList_->SetSpacing(2.0f);
        functionPanel_ = std::make_shared<ZufyUI::ColumnBox>();
        functionPanel_->SetSpacing(4.0f);
        functionPanel_->SetFillWidth(true);
        functionPanel_->AddChild(functionList_);

        // 大纲与函数列表共享同一滚动展示区域，由宿主切换可见面板并带滑入过渡。
        sidebarPanelHost_ = std::make_shared<SidebarPanelHost>();
        sidebarPanelHost_->AddPanel(outlinePanel_);
        sidebarPanelHost_->AddPanel(functionPanel_);

        outlineScroll_ = std::make_shared<ZufyUI::ScrollViewer>();
        outlineScroll_->SetContent(sidebarPanelHost_);
        outlineScroll_->SetVerticalScrollEnabled(true);
        outlineScroll_->SetHorizontalScrollEnabled(false);
        outlineScroll_->SetHorizontalScrollBarVisibility(
            ZufyUI::ScrollViewer::ScrollBarVisibility::Hidden);
        outlineScroll_->SetScrollBarWidth(6.0f);
        outlineScroll_->SetFillHeight(true);
        outlineScroll_->SetVerticalStretchWeight(1.0f);

        auto sidebarColumn = std::make_shared<ZufyUI::ColumnBox>();
        sidebarColumn->SetSpacing(6.0f);
        sidebarColumn->SetFillHeight(true);
        sidebarColumn->AddChild(sidebarHeader);
        sidebarColumn->AddChild(outlineScroll_);
        sidebar->SetContent(sidebarColumn);

        // 左侧历史文件侧边栏：默认完全隐藏，通过顶部开关 / 状态栏按钮 / 快捷键展开。
        auto recentSidebar = std::make_shared<OutlineSidebar>();
        recentSidebar_ = recentSidebar;
        recentSidebar->SetWidth(0.0f);
        recentSidebar->SetVisible(false);
        recentSidebar->SetFillHeight(true);
        recentSidebar->SetCornerRadius(8.0f);
        recentSidebar->SetShadow(false);
        recentSidebar->SetPadding(10.0f);
        recentSidebar->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        recentSidebar->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        recentSidebar->onWidthChanged = [this]() { ApplySplitRatio(); };
        recentSidebar->onAnimationFinished = [this]()
        {
            // 展开动画结束再显示内容，避免卡片很窄时标题与列表溢出边界。
            if (recentExpandedColumn_)
            {
                recentExpandedColumn_->SetVisible(recentSidebarExpanded_);
            }
        };

        recentTitleLabel_ = std::make_shared<ZufyUI::Label>(L"最近文件");
        recentTitleLabel_->SetFont(MakeFont(13.5f, true, false, fonts::Role::UI));
        recentTitleLabel_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        recentTitleLabel_->SetFillWidth(true);
        recentTitleLabel_->SetHorizontalStretchWeight(1.0f);
        recentTitleLabel_->SetHeight(24.0f);
        recentTitleLabel_->SetAlignment(ZufyUI::Label::HAlign::Left, ZufyUI::Label::VAlign::Center);

        recentCollapseButton_ = std::make_shared<ZufyUI::Button>(L"\u00AB");
        recentCollapseButton_->SetAutoSizeToText(false);
        recentCollapseButton_->SetWidth(24.0f);
        recentCollapseButton_->SetHeight(22.0f);
        recentCollapseButton_->SetCornerRadius(6.0f);
        recentCollapseButton_->SetPadding(0.0f);
        recentCollapseButton_->SetFont(MakeFont(14.0f, false, false, fonts::Role::UI));
        recentCollapseButton_->SetToolTip(L"收起最近文件");
        ApplyHoverTiming(recentCollapseButton_);
        recentCollapseButton_->Connect(recentCollapseButton_->Clicked, [this]()
        {
            SetRecentSidebarExpanded(false);
        });

        auto recentHeader = std::make_shared<ZufyUI::RowBox>();
        recentHeader->SetSpacing(4.0f);
        recentHeader->SetHeight(24.0f);
        recentHeader->AddChild(recentTitleLabel_);
        recentHeader->AddChild(recentCollapseButton_);

        recentList_ = std::make_shared<ZufyUI::ColumnBox>();
        recentList_->SetSpacing(2.0f);

        recentScroll_ = std::make_shared<ZufyUI::ScrollViewer>();
        recentScroll_->SetContent(recentList_);
        recentScroll_->SetVerticalScrollEnabled(true);
        recentScroll_->SetHorizontalScrollEnabled(false);
        recentScroll_->SetHorizontalScrollBarVisibility(
            ZufyUI::ScrollViewer::ScrollBarVisibility::Hidden);
        recentScroll_->SetScrollBarWidth(6.0f);
        recentScroll_->SetFillHeight(true);
        recentScroll_->SetVerticalStretchWeight(1.0f);

        recentExpandedColumn_ = std::make_shared<ZufyUI::ColumnBox>();
        recentExpandedColumn_->SetSpacing(6.0f);
        recentExpandedColumn_->SetFillHeight(true);
        recentExpandedColumn_->AddChild(recentHeader);
        recentExpandedColumn_->AddChild(recentScroll_);
        recentExpandedColumn_->SetVisible(false);
        recentSidebar->SetContent(recentExpandedColumn_);

        workspaceRow_->AddChild(recentSidebar_);
        workspaceRow_->AddChild(workspace_);
        workspaceRow_->AddChild(outlineSidebar_);
        root_->AddChild(workspaceRow_);

        UpdateSidebarTabs();
        if (sidebarPanelHost_)
        {
            sidebarPanelHost_->SwitchTo(static_cast<int>(sidebarState_.ActivePanel()), false);
        }
        SetSidebarVisible(sidebarState_.IsVisible(), false);
        RebuildRecentFileRows();
        SetRecentSidebarExpanded(false, false);
        StyleSidebarButtons();
        ApplyScrollBarPalette();
        ApplySplitRatio();
    }

    void App::SyncOutlineWorkspaceWidth()
    {
        if (!workspace_)
        {
            return;
        }
        const bool rightVisible = outlineSidebar_ && outlineSidebar_->IsVisible()
            && outlineSidebar_->GetWidth() > 0.5f;
        const bool leftVisible = recentSidebar_ && recentSidebar_->IsVisible()
            && recentSidebar_->GetWidth() > 0.5f;
        const float leftWidth = leftVisible ? recentSidebar_->GetWidth() : 0.0f;
        float rowWidth = workspaceRow_ ? workspaceRow_->GetArrangedRect().width : 0.0f;
        if (rowWidth <= 1.0f && root_)
        {
            // 首帧布局前：用根布局宽度估算，保证工作区显式宽度一开始就正确。
            const ZufyUI::Thickness rowMargin = workspaceRow_
                ? workspaceRow_->GetMargin() : ZufyUI::Thickness(12, 0, 12, 0);
            rowWidth = root_->GetArrangedRect().width - rowMargin.left - rowMargin.right;
        }
        if (rowWidth <= 1.0f)
        {
            return;
        }
        if (rightVisible && !static_cast<OutlineSidebar*>(outlineSidebar_.get())->IsAnimating())
        {
            const float target = OutlineSidebarTargetWidth();
            if (std::abs(outlineSidebar_->GetWidth() - target) > 0.5f)
            {
                outlineSidebar_->SetWidth(target);
            }
        }
        const float spacing = workspaceRow_ ? workspaceRow_->GetSpacing() : 8.0f;
        const float rightWidth = rightVisible ? outlineSidebar_->GetWidth() : 0.0f;
        // 按可见子元素数量计算间距：左侧边栏默认隐藏，展开/收起动画期间按实际宽度参与布局。
        const float spacingTotal = spacing * ((leftVisible ? 1.0f : 0.0f) + (rightVisible ? 1.0f : 0.0f));
        const float wsWidth = std::max(280.0f,
            rowWidth - spacingTotal - leftWidth - rightWidth);
        if (std::abs(workspace_->GetWidth() - wsWidth) > 0.5f)
        {
            workspace_->SetWidth(wsWidth);
        }
    }

    void App::ApplySplitRatio()
    {
        if (!editorPane_ || !previewCard_ || !workspace_)
        {
            return;
        }
        SyncOutlineWorkspaceWidth();
        // 只有分屏才使用显式宽度；单栏/仅预览由权重布局占满，避免残留比例把内容压窄。
        if (!splitDivider_ || !splitDivider_->IsVisible())
        {
            return;
        }
        const ZufyUI::Rect rect = workspace_->GetArrangedRect();
        const float workspaceWidth = workspace_->GetWidth() > 0.0f
            ? workspace_->GetWidth() : rect.width;
        const float spacing = workspace_->GetSpacing();
        const float dividerWidth = splitDivider_->GetWidth() > 0.0f
            ? splitDivider_->GetWidth() : 10.0f;
        const float ratio = std::max(0.05f, std::min(0.95f, splitRatio_));
        if (workspaceWidth > spacing * 2.0f + dividerWidth)
        {
            // 分屏下使用显式宽度：RowBox 的权重只分配 leftover（扣除各面板内容期望宽度
            // 后的剩余空间），按权重换算比例会让分界线偏离鼠标且存在死区；
            // 显式宽度让 splitRatio_ 成为唯一事实来源，窗口缩放后由定时器重新应用。
            const float usable = workspaceWidth - spacing * 2.0f - dividerWidth;
            const float editorWidth = workspace::PaneWidth(usable, ratio);
            editorPane_->SetWidth(editorWidth);
            previewCard_->SetWidth(std::max(1.0f, usable - editorWidth));
        }
        else
        {
            // 布局尚未完成（首次进入/启动）：先按权重占位，布局完成后由定时器重新应用
            editorPane_->SetHorizontalStretchWeight(ratio);
            previewCard_->SetHorizontalStretchWeight(1.0f - ratio);
        }
        workspace_->InvalidateLayout();
    }

    void App::UpdatePreviewMargins()
    {
        if (!previewCard_ || !previewEdit_)
        {
            return;
        }
        const ZufyUI::Rect rect = previewCard_->GetArrangedRect();
        if (rect.width <= 0.0f)
        {
            // 布局尚未完成：保持现有留白，下一轮定时器再按实际宽度计算
            return;
        }
        const bool splitMode = splitDivider_ && splitDivider_->IsVisible();
        // 仅预览模式收窄卡片内边距，把空间让给中间展示区；分屏保持原内边距
        const float cardPadding = splitMode ? 18.0f : 14.0f;
        if (std::abs(previewCardPadding_ - cardPadding) > 0.5f)
        {
            previewCard_->SetPadding(cardPadding);
            previewCardPadding_ = cardPadding;
        }
        const float innerWidth = std::max(1.0f, rect.width - cardPadding * 2.0f);

        // 阅读列只由可用空间决定，重命名或移动标签不会改变换行。
        const float side = workspace::ReadingInset(innerWidth, splitMode);

        const ZufyUI::Thickness margin = previewEdit_->GetMargin();
        if (std::abs(margin.left - side) > 0.5f || std::abs(margin.right - side) > 0.5f)
        {
            previewEdit_->SetMargin(ZufyUI::Thickness(side, 0.0f, side, 0.0f));
        }
    }

    bool App::IsSplitScrollSyncActive() const
    {
        const TextDocument* document = ActiveDocument();
        return document != nullptr
            && document->language == TextLanguage::MARKDOWN
            && document->viewMode == 1
            && editorPane_ && editorPane_->IsVisible()
            && previewCard_ && previewCard_->IsVisible()
            && splitDivider_ && splitDivider_->IsVisible();
    }

    bool App::IsPointInPane(const std::shared_ptr<ZufyUI::UIElement>& pane,
        POINT screenPoint) const
    {
        if (!pane || !pane->IsVisible() || window_.GetHwnd() == nullptr)
        {
            return false;
        }
        POINT client = screenPoint;
        if (!ScreenToClient(window_.GetHwnd(), &client))
        {
            return false;
        }
        const float x = window_.ScreenPxToDipX(client.x);
        const float y = window_.ScreenPxToDipY(client.y);
        const ZufyUI::Rect rect = pane->GetArrangedRect();
        return x >= rect.x && x <= rect.x + rect.width
            && y >= rect.y && y <= rect.y + rect.height;
    }

    void App::ApplySplitScrollRatio(float ratio, bool animatePreview)
    {
        const float clamped = scrollSync::clampRatio(ratio);
        if (editor_)
        {
            const float maxTopLine = static_cast<float>(editor_->GetMaxTopVisibleLine());
            editor_->SetTopVisibleLine(static_cast<int>(
                std::lround(scrollSync::offsetFromRatio(clamped, maxTopLine))));
        }
        if (previewEdit_)
        {
            const float target = scrollSync::offsetFromRatio(
                clamped, previewEdit_->GetMaxScrollOffsetY());
            if (animatePreview)
            {
                previewEdit_->AnimateScrollOffsetY(target);
            }
            else
            {
                previewEdit_->SnapScrollOffsetY(target);
            }
        }

        // 记录共享进度与目标位置：小增量可继续累积，外部滚动可被识别。
        splitScrollRatio_ = clamped;
        splitScrollRatioValid_ = editor_ && previewEdit_;
        splitSyncEditorTopLine_ = editor_ ? editor_->GetTopVisibleLine() : 0;
        splitSyncPreviewOffset_ = previewEdit_ ? previewEdit_->GetTargetScrollOffsetY() : 0.0f;
        // 分屏滚动到已加载内容底部附近时，按需追加后续分块。
        EnsurePreviewChunksLoaded();
    }

    void App::ResetSplitScrollSync()
    {
        splitScrollRatioValid_ = false;
    }

    void App::SyncPreviewToEditor()
    {
        if (!IsSplitScrollSyncActive() || !editor_)
        {
            return;
        }
        ApplySplitScrollRatio(scrollSync::ratioFromOffset(
            static_cast<float>(editor_->GetTopVisibleLine()),
            static_cast<float>(editor_->GetMaxTopVisibleLine())));
    }

    App::PreviewScrollAnchor App::CapturePreviewScrollAnchor()
    {
        PreviewScrollAnchor anchor;
        if (!previewEdit_ || previewPlainLines_.empty())
        {
            return anchor;
        }
        anchor.valid = true;
        const float offset = previewEdit_->GetScrollOffsetY();
        const float maxScroll = previewEdit_->GetMaxScrollOffsetY();
        anchor.ratio = maxScroll > 0.0f ? std::clamp(offset / maxScroll, 0.0f, 1.0f) : 0.0f;
        const int top = previewEdit_->GetTopVisibleLineIndex();
        anchor.topLine = top;
        if (top >= 0 && top < static_cast<int>(previewPlainLines_.size()))
        {
            // 顶行为空白 / 公式占位行时寻找邻近可见文本行作为锚点：
            // 占位空格在文档中大量重复，直接作为锚点会匹配到顶部附近导致跳回顶部。
            const int anchorLine = scrollSync::findAnchorLine(previewPlainLines_, top);
            if (anchorLine >= 0)
            {
                anchor.topLine = anchorLine;
                anchor.topText = previewPlainLines_[static_cast<std::size_t>(anchorLine)];
                anchor.offsetInLine = offset - previewEdit_->GetLineTopOffsetY(anchorLine);
            }
            else
            {
                anchor.topLine = top;
                anchor.offsetInLine = 0.0f;
            }
        }
        return anchor;
    }

    void App::RestorePreviewScrollAnchor(const PreviewScrollAnchor& anchor, float fallbackOffset)
    {
        if (!previewEdit_)
        {
            return;
        }
        // 先触发一次度量，确保新内容的最大滚动范围与行位置已经就绪。
        previewEdit_->GetLineTopOffsetY(0);
        const float maxScroll = previewEdit_->GetMaxScrollOffsetY();
        float target = fallbackOffset;
        if (anchor.valid)
        {
            const int match = scrollSync::findNearestAnchorMatch(
                previewPlainLines_, anchor.topLine, anchor.topText, 32);
            target = match >= 0
                ? previewEdit_->GetLineTopOffsetY(match) + anchor.offsetInLine
                : anchor.ratio * maxScroll;
        }
        previewEdit_->SnapScrollOffsetY(std::clamp(target, 0.0f, maxScroll));
    }

    bool App::HandleSplitWheel(int wheelDelta, POINT screenPoint)
    {
        if (HandlePreviewZoomWheel(wheelDelta, screenPoint))
        {
            return true;
        }
        if (!IsSplitScrollSyncActive() || wheelDelta == 0 || !editor_ || !previewEdit_)
        {
            return false;
        }
        // Shift+滚轮保留横向滚动语义，不参与纵向同步。
        if ((GetKeyState(VK_SHIFT) & 0x8000) != 0)
        {
            return false;
        }

        const bool overPreview = IsPointInPane(previewCard_, screenPoint);
        const bool overEditor = IsPointInPane(editorPane_, screenPoint);
        if (!overPreview && !overEditor)
        {
            return false;
        }

        // 以编辑区行范围作为共享刻度：换行宽度或预览高度变化时仍保持同一进度。
        const int maxTopLine = editor_->GetMaxTopVisibleLine();
        const int stepLines = std::max(4, editor_->GetWheelStepLines());
        if (maxTopLine <= 0 || stepLines <= 0)
        {
            // 编辑区无法滚动（或系统禁用滚轮）时，分屏两侧都保持当前位置。
            return true;
        }

        const float notches = static_cast<float>(wheelDelta)
            / static_cast<float>(WHEEL_DELTA);
        const float previewOffset = previewEdit_->GetTargetScrollOffsetY();
        const float actual = overPreview
            ? scrollSync::ratioFromOffset(previewOffset,
                previewEdit_->GetMaxScrollOffsetY())
            : scrollSync::ratioFromOffset(
                static_cast<float>(editor_->GetTopVisibleLine()),
                static_cast<float>(maxTopLine));
        // 位置与上次同步结果一致时沿用共享进度，使小于一格的滚轮增量可以累积；
        // 用户拖动滚动条/键盘滚动造成偏差时重新从实际位置起算。
        const bool sourceUnchanged = splitScrollRatioValid_ && (overPreview
            ? std::fabs(previewOffset - splitSyncPreviewOffset_) <= 1.0f
            : editor_->GetTopVisibleLine() == splitSyncEditorTopLine_);
        ApplySplitScrollRatio(scrollSync::advanceRatio(
            sourceUnchanged ? splitScrollRatio_ : actual, notches,
            static_cast<float>(stepLines), static_cast<float>(maxTopLine)), true);
        return true;
    }

    bool App::IsPreviewZoomModifierDown()
    {
        // 以系统全局键态为准同步标志：编辑器子窗口或其它窗口持有焦点时，
        // 主窗口可能收不到 WM_KEYUP，单靠消息标志会残留按下状态。
        const bool systemDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0
            || (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        previewCtrlKeyDown_ = systemDown;
        return previewCtrlKeyDown_;
    }

    bool App::HandlePreviewZoomWheel(int wheelDelta, POINT screenPoint)
    {
        if (wheelDelta == 0 || !previewCard_ || !previewEdit_ || !previewCard_->IsVisible())
        {
            return false;
        }
        const TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN)
        {
            return false;
        }
        if (!IsPreviewZoomModifierDown())
        {
            // 松开 Ctrl 后重置零头，避免下次缩放携带上一次的残余增量。
            previewZoomWheelRemainder_ = 0.0f;
            return false;
        }
        if (!IsPointInPane(previewCard_, screenPoint))
        {
            return false;
        }
        previewZoomWheelRemainder_ += static_cast<float>(wheelDelta);
        const int steps = static_cast<int>(previewZoomWheelRemainder_
            / static_cast<float>(WHEEL_DELTA));
        if (steps != 0)
        {
            previewZoomWheelRemainder_ -= static_cast<float>(steps * WHEEL_DELTA);
            ApplyPreviewZoomSteps(steps);
        }
        return true;   // Ctrl+滚轮已被缩放消费，不再滚动页面或触发其它快捷键行为
    }

    void App::ApplyPreviewZoomSteps(int steps)
    {
        if (steps == 0)
        {
            return;
        }
        // 滚轮向上（正增量）放大字号，向下（负增量）缩小字号，限制在 12–32px。
        const float target = std::clamp(previewFontSize_
            + static_cast<float>(steps) * kPreviewFontSizeStep,
            kPreviewFontSizeMin, kPreviewFontSizeMax);
        if (std::fabs(target - previewFontSize_) <= 0.01f)
        {
            previewZoomWheelRemainder_ = 0.0f;
            return;
        }
        if (tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }
        previewFontSize_ = target;
        // 立即按新字号重建预览；BuildPreview 内部记录并恢复阅读位置，无需刷新页面。
        BuildPreview(false);
    }

    bool App::HandleGlobalWheel(float deltaY)
    {
        if (deltaY == 0.0f || (GetKeyState(VK_SHIFT) & 0x8000) != 0)
        {
            return false;
        }
        if (IsSplitScrollSyncActive())
        {
            const int wheelDelta = static_cast<int>(std::lround(deltaY * WHEEL_DELTA));
            const int maxTopLine = editor_->GetMaxTopVisibleLine();
            const int stepLines = std::max(4, editor_->GetWheelStepLines());
            if (maxTopLine <= 0 || stepLines <= 0)
            {
                return true;
            }
            const float actual = splitScrollRatioValid_
                ? splitScrollRatio_
                : scrollSync::ratioFromOffset(previewEdit_->GetTargetScrollOffsetY(),
                    previewEdit_->GetMaxScrollOffsetY());
            ApplySplitScrollRatio(scrollSync::advanceRatio(actual,
                static_cast<float>(wheelDelta) / static_cast<float>(WHEEL_DELTA),
                static_cast<float>(stepLines), static_cast<float>(maxTopLine)), true);
            return true;
        }
        if (previewCard_ && previewCard_->IsVisible() && previewEdit_)
        {
            return previewEdit_->OnMouseWheelAt(0.0f, 0.0f, 0.0f, deltaY);
        }
        return false;
    }

    void App::BuildProblemsPanel()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();

        problemsCard_ = std::make_shared<ZufyUI::Card>();
        problemsCard_->SetHeight(160.0f);
        problemsCard_->SetMargin(ZufyUI::Thickness(12, 0, 12, 8));
        problemsCard_->SetPadding(8.0f);
        problemsCard_->SetCornerRadius(8.0f);
        problemsCard_->SetShadow(false);
        problemsCard_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::SurfaceRaised));
        problemsCard_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        problemsCard_->SetVisible(false);

        auto column = std::make_shared<ZufyUI::ColumnBox>();
        column->SetSpacing(4.0f);

        auto headerRow = std::make_shared<ZufyUI::RowBox>();
        headerRow->SetHeight(26.0f);
        headerRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        problemsTitle_ = std::make_shared<ZufyUI::Label>(L"问题 (0)");
        problemsTitle_->SetFont(MakeFont(12.0f, true));
        problemsTitle_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        problemsTitle_->SetFillWidth(true);
        headerRow->AddChild(problemsTitle_);
        auto closeButton = std::make_shared<ZufyUI::Button>(L"\u00D7");
        closeButton->SetWidth(26.0f);
        closeButton->SetHeight(24.0f);
        closeButton->SetPadding(0.0f);
        closeButton->SetCornerRadius(5.0f);
        closeButton->SetFont(MakeFont(12.0f));
        closeButton->SetToolTip(L"关闭问题面板");
        closeButton->Connect(closeButton->Clicked, [this]() { SetProblemsVisible(false); });
        headerRow->AddChild(closeButton);
        column->AddChild(headerRow);

        problemsList_ = std::make_shared<ZufyUI::ListView>();
        problemsList_->SetFillWidth(true);
        problemsList_->SetFillHeight(true);
        problemsList_->SetVerticalStretchWeight(1.0f);
        problemsList_->SetItemHeight(26.0f);
        problemsList_->SetSelectionMode(ZufyUI::ListView::SelectionMode::Single);
        problemsList_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        problemsList_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        problemsList_->Connect(problemsList_->ItemClicked, [this](int index) { OnProblemClicked(index); });
        column->AddChild(problemsList_);

        problemsCard_->SetContent(column);
        root_->AddChild(problemsCard_);
    }

    void App::BuildSearchResultsPanel()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();

        searchResultsCard_ = std::make_shared<ZufyUI::Card>();
        searchResultsCard_->SetHeight(190.0f);
        searchResultsCard_->SetMargin(ZufyUI::Thickness(12, 0, 12, 8));
        searchResultsCard_->SetPadding(8.0f);
        searchResultsCard_->SetCornerRadius(8.0f);
        searchResultsCard_->SetShadow(false);
        searchResultsCard_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::SurfaceRaised));
        searchResultsCard_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        searchResultsCard_->SetVisible(false);

        auto column = std::make_shared<ZufyUI::ColumnBox>();
        column->SetSpacing(4.0f);

        auto headerRow = std::make_shared<ZufyUI::RowBox>();
        headerRow->SetHeight(26.0f);
        headerRow->SetSpacing(12.0f);
        headerRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto title = std::make_shared<ZufyUI::Label>(L"查找结果");
        title->SetFont(MakeFont(12.0f, true));
        title->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        headerRow->AddChild(title);
        searchResultsStats_ = std::make_shared<ZufyUI::Label>(
            L"已查找文件：0 个，匹配到关键字：0 处");
        searchResultsStats_->SetFont(MakeFont(11.5f));
        searchResultsStats_->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
        searchResultsStats_->SetFillWidth(true);
        headerRow->AddChild(searchResultsStats_);
        auto closeButton = std::make_shared<ZufyUI::Button>(L"\u00D7");
        closeButton->SetWidth(26.0f);
        closeButton->SetHeight(24.0f);
        closeButton->SetPadding(0.0f);
        closeButton->SetCornerRadius(5.0f);
        closeButton->SetFont(MakeFont(12.0f));
        closeButton->SetToolTip(L"关闭查找结果面板");
        closeButton->Connect(closeButton->Clicked, [this]() { SetSearchResultsVisible(false); });
        headerRow->AddChild(closeButton);
        column->AddChild(headerRow);

        searchResultsList_ = std::make_shared<ZufyUI::ListView>();
        searchResultsList_->SetFillWidth(true);
        searchResultsList_->SetFillHeight(true);
        searchResultsList_->SetVerticalStretchWeight(1.0f);
        searchResultsList_->SetItemHeight(24.0f);
        searchResultsList_->SetSelectionMode(ZufyUI::ListView::SelectionMode::Single);
        searchResultsList_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        searchResultsList_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        searchResultsList_->Connect(searchResultsList_->ItemClicked,
            [this](int index) { OnSearchResultClicked(index); });
        column->AddChild(searchResultsList_);

        searchResultsCard_->SetContent(column);
        root_->AddChild(searchResultsCard_);
    }

    void App::SetSearchResultsVisible(bool visible)
    {
        showSearchResults_ = visible;
        if (searchResultsCard_)
        {
            searchResultsCard_->SetVisible(visible);
        }
    }

    void App::ShowGlobalSearchResults(const std::wstring& query,
        const SearchOptions& options)
    {
        globalSearchQuery_ = query;
        globalSearchOptions_ = options;
        searchResultsRefreshPending_ = false;
        RefreshGlobalSearchResults();
        SetSearchResultsVisible(true);
    }

    void App::RefreshGlobalSearchResults()
    {
        if (!searchResultsList_ || globalSearchQuery_.empty())
        {
            return;
        }

        // 活动文档内容可能尚未写回 document->text，先同步一次，保证统计实时。
        if (TextDocument* active = ActiveDocument(); active != nullptr && editor_)
        {
            active->text = editor_->GetText();
        }

        const std::string needle = ExpandSearchQuery(text::wideToUtf8(globalSearchQuery_),
            globalSearchOptions_.newlineMode);
        auto lineSnippet = [](const std::string& text, std::size_t offset) -> std::wstring
        {
            std::size_t lineStart = offset == 0 ? 0 : offset - 1;
            const std::size_t found = text.rfind('\n', lineStart);
            lineStart = found == std::string::npos ? 0 : found + 1;
            std::size_t lineEnd = text.find('\n', offset);
            if (lineEnd == std::string::npos)
            {
                lineEnd = text.size();
            }
            std::string line = text.substr(lineStart, lineEnd - lineStart);
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            std::wstring wide = text::utf8ToWide(line);
            std::replace(wide.begin(), wide.end(), L'\t', L' ');
            const std::size_t first = wide.find_first_not_of(L' ');
            if (first != std::wstring::npos)
            {
                wide = wide.substr(first);
            }
            if (wide.size() > 160)
            {
                wide.resize(160);
                wide += L"\u2026";
            }
            return wide;
        };

        globalSearchHits_.clear();
        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            const TextDocument& document = documents_[i];
            if (document.text.empty())
            {
                continue;
            }
            const auto matches = text::findAllMatches(document.text, needle,
                globalSearchOptions_.matchCase, globalSearchOptions_.wholeWord,
                globalSearchOptions_.useRegex);
            for (const auto& match : matches)
            {
                const TextPosition position = text::positionAt(document.text, match.first);
                GlobalSearchHit hit;
                hit.path = document.path;
                hit.name = document.name;
                hit.line = position.line;
                hit.column = position.column;
                hit.snippet = lineSnippet(document.text, match.first);
                globalSearchHits_.push_back(std::move(hit));
            }
        }

        // 按文件分组：文件名行可折叠，展开后逐行列出命中行号与上下文。
        struct SearchGroup
        {
            std::wstring key;
            std::wstring name;
            std::vector<int> hits;
        };
        std::vector<SearchGroup> groups;
        std::map<std::wstring, int> groupIndex;
        for (int i = 0; i < static_cast<int>(globalSearchHits_.size()); ++i)
        {
            const GlobalSearchHit& hit = globalSearchHits_[i];
            const std::wstring key = hit.path.empty() ? (L"untitled:" + hit.name) : hit.path;
            auto found = groupIndex.find(key);
            if (found == groupIndex.end())
            {
                groupIndex[key] = static_cast<int>(groups.size());
                SearchGroup group;
                group.key = key;
                group.name = hit.name;
                groups.push_back(std::move(group));
                found = groupIndex.find(key);
            }
            groups[found->second].hits.push_back(i);
        }

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color textColor = theme.Get(ZufyUI::ThemeRole::Text);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const ZufyUI::Color hitColor = theme.Get(ZufyUI::ThemeRole::Warning);
        const ZufyUI::FontSpec headerFont = MakeFont(12.0f);
        const ZufyUI::FontSpec headerSecondaryFont = MakeFont(11.5f);
        const ZufyUI::FontSpec lineFont = MakeFont(11.0f, false, false, fonts::Role::CODE);
        const ZufyUI::FontSpec hitFont = MakeFont(11.0f, true, false, fonts::Role::CODE);

        const auto appendRuns = [](std::vector<ZufyUI::LabelRun>& runs,
            const std::wstring& snippet, const std::wstring& query, bool matchCase,
            const ZufyUI::FontSpec& normalFont, const ZufyUI::FontSpec& highlightFont,
            ZufyUI::Color normalColor, ZufyUI::Color highlightColor)
        {
            const auto lowerAscii = [matchCase](std::wstring value)
            {
                if (matchCase)
                {
                    return value;
                }
                for (wchar_t& ch : value)
                {
                    if (ch >= L'A' && ch <= L'Z')
                    {
                        ch = static_cast<wchar_t>(ch - L'A' + L'a');
                    }
                }
                return value;
            };
            const std::wstring haystack = lowerAscii(snippet);
            const std::wstring needle = lowerAscii(query);
            std::size_t cursor = 0;
            while (!needle.empty() && cursor < snippet.size())
            {
                const std::size_t found = haystack.find(needle, cursor);
                if (found == std::wstring::npos)
                {
                    break;
                }
                if (found > cursor)
                {
                    ZufyUI::LabelRun plainRun;
                    plainRun.text = snippet.substr(cursor, found - cursor);
                    plainRun.font = normalFont;
                    plainRun.color = normalColor;
                    runs.push_back(std::move(plainRun));
                }
                ZufyUI::LabelRun highlightRun;
                highlightRun.text = snippet.substr(found, needle.size());
                highlightRun.font = highlightFont;
                highlightRun.color = highlightColor;
                runs.push_back(std::move(highlightRun));
                cursor = found + needle.size();
            }
            if (cursor < snippet.size())
            {
                ZufyUI::LabelRun restRun;
                restRun.text = snippet.substr(cursor);
                restRun.font = normalFont;
                restRun.color = normalColor;
                runs.push_back(std::move(restRun));
            }
            // 普通空格在相邻富文本段边界可能被排版丢弃：改为不换行空格，
            // 并把段尾空白移到下一段开头，确保「alpha beta」保持原样。
            for (ZufyUI::LabelRun& run : runs)
            {
                std::replace(run.text.begin(), run.text.end(), L' ', L'\u00A0');
            }
            for (std::size_t i = 0; i + 1 < runs.size(); ++i)
            {
                std::wstring& current = runs[i].text;
                std::size_t end = current.size();
                while (end > 0 && current[end - 1] == L'\u00A0')
                {
                    --end;
                }
                if (end < current.size())
                {
                    runs[i + 1].text.insert(0, current.substr(end));
                    current.erase(end);
                }
            }
        };

        searchResultsList_->Clear();
        searchResultRowHits_.clear();
        searchResultRowKeys_.clear();
        for (const SearchGroup& group : groups)
        {
            auto expandedIt = searchGroupExpanded_.find(group.key);
            const bool expanded = expandedIt == searchGroupExpanded_.end()
                ? true
                : expandedIt->second;

            ZufyUI::LabelRun chevronRun;
            chevronRun.text = expanded ? L"\u25BE  " : L"\u25B8  ";
            chevronRun.font = MakeFont(13.0f);
            chevronRun.color = secondary;
            ZufyUI::LabelRun nameRun;
            nameRun.text = group.name;
            nameRun.font = headerFont;
            nameRun.color = textColor;
            ZufyUI::LabelRun countRun;
            countRun.text = L"（匹配 " + std::to_wstring(group.hits.size()) + L" 次）";
            countRun.font = headerSecondaryFont;
            countRun.color = secondary;
            auto header = std::make_shared<ZufyUI::Label>();
            header->SetRichText({ chevronRun, nameRun, countRun });
            searchResultsList_->AddItemWidget(header);
            searchResultRowHits_.push_back(-1);
            searchResultRowKeys_.push_back(group.key);

            if (!expanded)
            {
                continue;
            }
            for (const int hitIndex : group.hits)
            {
                const GlobalSearchHit& hit = globalSearchHits_[hitIndex];
                std::vector<ZufyUI::LabelRun> runs;
                ZufyUI::LabelRun lineRun;
                lineRun.text = L"     行 " + std::to_wstring(hit.line) + L"： ";
                lineRun.font = lineFont;
                lineRun.color = secondary;
                runs.push_back(std::move(lineRun));
                appendRuns(runs, hit.snippet, globalSearchQuery_,
                    globalSearchOptions_.matchCase, lineFont, hitFont, textColor, hitColor);
                auto row = std::make_shared<ZufyUI::Label>();
                row->SetRichText(runs);
                searchResultsList_->AddItemWidget(row);
                searchResultRowHits_.push_back(hitIndex);
                searchResultRowKeys_.push_back(L"");
            }
        }
        if (globalSearchHits_.empty())
        {
            searchResultsList_->AddItem(L"未找到匹配");
            searchResultsList_->SetItemDisabled(0, true);
            searchResultRowHits_.push_back(-1);
            searchResultRowKeys_.push_back(L"");
        }
        searchResultsList_->ScrollToItem(0);
        searchResultsStats_->SetText(L"已查找文件："
            + std::to_wstring(documents_.size()) + L" 个，匹配到关键字："
            + std::to_wstring(globalSearchHits_.size()) + L" 处");
    }

    void App::OnSearchResultClicked(int index)
    {
        if (index < 0 || index >= static_cast<int>(searchResultRowHits_.size()))
        {
            return;
        }

        // 文件标题行：切换该文件的折叠状态并重建列表，只影响当前分组。
        if (searchResultRowHits_[index] < 0)
        {
            const std::wstring key = searchResultRowKeys_[index];
            if (key.empty())
            {
                return;
            }
            auto found = searchGroupExpanded_.find(key);
            const bool expanded = found == searchGroupExpanded_.end() ? true : found->second;
            searchGroupExpanded_[key] = !expanded;
            RefreshGlobalSearchResults();
            return;
        }

        const GlobalSearchHit hit = globalSearchHits_[searchResultRowHits_[index]];
        int target = -1;
        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            const TextDocument& document = documents_[i];
            const bool sameFile = !hit.path.empty() && document.path == hit.path;
            const bool sameUntitled = hit.path.empty() && document.path.empty()
                && document.name == hit.name;
            if (sameFile || sameUntitled)
            {
                target = i;
                break;
            }
        }
        if (target < 0 || !editor_)
        {
            return;
        }
        if (target != activeIndex_) ActivateDocument(target, true);
        const auto offset = text::offsetAt(editor_->GetText(), TextPosition{ hit.line, hit.column });
        editor_->SetCursorPosition(offset);
        if (!RefreshFindDialog()) SearchDocuments(globalSearchQuery_, globalSearchOptions_, false);
        if (editorPane_->IsVisible()) editor_->FocusEditor();
    }

    void App::BuildStatusBar()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const ZufyUI::Color divider = theme.Get(ZufyUI::ThemeRole::Divider);
        const ZufyUI::Color transparent = Transparent();
        const ZufyUI::Color hover = theme.Get(ZufyUI::ThemeRole::ControlHover);
        const ZufyUI::Color pressed = theme.Get(ZufyUI::ThemeRole::ControlPressed);

        statusCard_ = std::make_shared<ZufyUI::Card>();
        statusCard_->SetHeight(32.0f);
        statusCard_->SetPadding(0.0f);
        statusCard_->SetMargin(ZufyUI::Thickness(0, 6, 0, 0));
        statusCard_->SetCornerRadius(0.0f);
        statusCard_->SetShadow(false);
        statusCard_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        statusCard_->SetBorderColor(divider);

        auto row = std::make_shared<ZufyUI::RowBox>();
        row->SetHeight(32.0f);
        row->SetSpacing(0.0f);
        row->SetMargin(ZufyUI::Thickness(14, 0, 14, 0));
        row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        auto makeItem = [this, row, secondary](const std::wstring& text,
            ZufyUI::Icon icon = ZufyUI::Icon::None) -> std::shared_ptr<ZufyUI::Label>
        {
            auto label = std::make_shared<ZufyUI::Label>(text);
            label->SetFont(MakeFont(11.5f));
            label->SetTextColor(secondary);
            if (icon != ZufyUI::Icon::None)
            {
                label->SetIcon(icon, 12.5f);
            }
            label->SetMargin(ZufyUI::Thickness(0, 0, 14, 0));
            row->AddChild(label);
            return label;
        };

        auto addSeparator = [this, row, divider]()
        {
            auto separator = std::make_shared<ZufyUI::Label>(L"");
            separator->SetWidth(1.0f);
            separator->SetHeight(14.0f);
            separator->SetMargin(ZufyUI::Thickness(0, 0, 14, 0));
            separator->SetBackgroundColor(divider);
            statusRules_.push_back(separator);
            separator->SetBackgroundCornerRadius(0.5f);
            row->AddChild(separator);
        };

        // 左下角固定快捷操作：展开最近文件侧边栏（与顶部开关、Ctrl+Shift+L 等效）。
        statusRecentButton_ = std::make_shared<ZufyUI::Button>(L"最近文件");
        statusRecentButton_->SetIcon(ZufyUI::Icon::Open, 13.0f);
        statusRecentButton_->SetAutoSizeToText(false);
        statusRecentButton_->SetWidth(80.0f);
        statusRecentButton_->SetHeight(22.0f);
        statusRecentButton_->SetPadding(0.0f);
        statusRecentButton_->SetCornerRadius(6.0f);
        statusRecentButton_->SetFont(MakeFont(11.5f));
        statusRecentButton_->SetTextColor(secondary);
        statusRecentButton_->SetColors(transparent, hover, pressed);
        statusRecentButton_->SetAccessibleName(L"最近文件");
        statusRecentButton_->SetToolTip(L"切换最近文件侧边栏（Ctrl+Shift+L）");
        statusRecentButton_->SetMargin(ZufyUI::Thickness(0, 0, 8, 0));
        ApplyHoverTiming(statusRecentButton_);
        statusRecentButton_->Connect(statusRecentButton_->Clicked, [this]()
        {
            ToggleRecentSidebar();
        });
        row->AddChild(statusRecentButton_);

        // 状态栏左侧临时保存反馈（表格修改自动保存成功 / 失败、权限拒绝等），由定时器自动隐藏。
        statusFeedbackLabel_ = std::make_shared<ZufyUI::Label>(L"");
        statusFeedbackLabel_->SetFont(MakeFont(11.5f, true));
        statusFeedbackLabel_->SetTextColor(secondary);
        statusFeedbackLabel_->SetMargin(ZufyUI::Thickness(4, 0, 12, 0));
        statusFeedbackLabel_->SetHeight(23);
        statusFeedbackLabel_->SetMaxWidth(260);
        statusFeedbackLabel_->SetPadding(ZufyUI::Thickness(9, 0, 9, 0));
        statusFeedbackLabel_->SetTextOverflow(ZufyUI::Label::TextOverflow::Ellipsis);
        statusFeedbackLabel_->SetBackgroundCornerRadius(6);
        statusFeedbackLabel_->SetVisible(false);
        row->AddChild(statusFeedbackLabel_);

        // 前部弹性占位：把格式 / 行列 / 字数等信息统一推到状态栏右侧
        auto stretch = std::make_shared<ZufyUI::Label>(L"");
        stretch->SetHeight(1.0f);
        stretch->SetHorizontalStretchWeight(1.0f);
        row->AddChild(stretch);

        statusLanguageLabel_ = makeItem(L"纯文本", ZufyUI::Icon::File);
        addSeparator();
        statusEncodingLabel_ = makeItem(L"UTF-8");
        addSeparator();
        statusEolLabel_ = makeItem(L"CRLF");
        addSeparator();
        statusCursorLabel_ = makeItem(L"行 1, 列 1");
        addSeparator();
        statusWordsLabel_ = makeItem(L"字数: 0");
        addSeparator();
        statusSelectionLabel_ = makeItem(L"选中: 0");
        statusIssuesLabel_ = makeItem(L"无问题");
        statusIssuesLabel_->SetVisible(false);

        statusCard_->SetContent(row);
        root_->AddChild(statusCard_);
    }

    void App::AddWelcomeDocument()
    {
        TextDocument welcome;
        welcome.name = L"欢迎使用.md";
        welcome.language = TextLanguage::MARKDOWN;
        welcome.encoding = TextEncoding::UTF8;
        welcome.eol = EolStyle::CRLF;
        welcome.viewMode = 1;
        welcome.text =
            "# 欢迎使用 EasyPad\n"
            "\n"
            "一个基于 **ZufyUI + C++20 + Scintilla** 的现代文本编辑器。\n"
            "默认左右分屏：左侧编辑、右侧实时预览；"
            "右上角可切换“编辑 / 分屏 / 预览”三种视图。\n"
            "\n"
            "## 快速开始\n"
            "\n"
            "- 使用工具栏新建或打开文本或 **Markdown** 文档\n"
            "- `Ctrl+O` 打开文件、`Ctrl+S` 保存、`Ctrl+N` 新建标签\n"
            "- 支持 YAML 文档及完整格式化、快速预览与语法高亮\n"
            "\n"
            "## Markdown 列表\n"
            "\n"
            "1. 有序列表支持自动编号\n"
            "2. 在列表标记后自动缩进编号\n"
            "   - 使用 `Tab` / `Shift+Tab` 调整层级\n"
            "   - 以任务列表的形式展示\n"
            "     - 任务项示例\n"
            "\n"
            "## Markdown 表格\n"
            "\n"
            "| 功能 | 状态 | 说明 |\n"
            "|:---:|:---:|---|\n"
            "| 表格 | 已支持 | 可插入、编辑、合并与对齐 |\n"
            "| 代码块 | 已支持 | 支持语法着色与缩进整理 |\n"
            "\n"
            "## 数据格式示例\n"
            "\n"
            "```json\n"
            "{\n"
            "  \"name\": \"EasyPad\",\n"
            "  \"features\": [\"Markdown\", \"JSON\", \"YAML\"]\n"
            "}\n"
            "```\n";
        welcome.savedText = welcome.text;
        welcome.hasSavedText = true;
        welcome.dirty = false;

        documents_.push_back(std::move(welcome));
        ActivateDocument(static_cast<int>(documents_.size()) - 1, true);
    }

    void App::SaveSession()
    {
        // 活动文档以编辑器中的实时内容为准，确保未保存修改也被完整记录。
        if (editor_ && activeIndex_ >= 0 && activeIndex_ < static_cast<int>(documents_.size()))
        {
            documents_[activeIndex_].text = editor_->GetText();
            // 光标位置由选择变更/输入回调持续维护；此处不覆盖，
            // 避免刚恢复文档、窗口尚未显示时读取光标得到 0 而丢失上次位置。
        }

        SessionState state;
        state.activeIndex = documents_.empty() ? -1 : activeIndex_;
        state.recentFiles = recentFiles_;
        state.documents.reserve(documents_.size());
        for (const TextDocument& document : documents_)
        {
            SessionDocumentState saved;
            saved.path = document.path;
            saved.name = document.name;
            saved.language = document.language;
            saved.encoding = document.encoding;
            saved.eol = document.eol;
            saved.text = document.text;
            saved.caret = document.caret;
            saved.dirty = document.dirty;
            saved.tabColor = document.tabColor;
            if (document.path.empty() && document.hasSavedText)
            {
                // 未命名文档无法从磁盘重建基线：持久化初始内容基线，重启后按真实差异判断未保存修改。
                saved.savedText = document.savedText;
                saved.hasSavedText = true;
            }
            state.documents.push_back(std::move(saved));
        }

        sessionWriter_.Submit(std::move(state));
        lastSessionSave_ = std::chrono::steady_clock::now();
        pendingSessionFlush_ = false;
    }

    bool App::RestoreSession()
    {
        SessionState state;
        std::string error;
        if (!LoadSessionState(DefaultSessionFilePath(), state, error)
            || state.documents.empty())
        {
            return false;
        }

        std::vector<TextDocument> restored;
        restored.reserve(state.documents.size());
        for (const SessionDocumentState& saved : state.documents)
        {
            TextDocument document;
            document.path = saved.path;
            document.name = saved.name;
            document.language = saved.language;
            document.encoding = saved.encoding;
            document.eol = saved.eol;
            document.savedEncoding = document.encoding;
            document.savedEol = document.eol;
            document.text = saved.text;
            document.caret = saved.caret;
            document.tabColor = saved.tabColor;
            document.viewMode = document.language == TextLanguage::MARKDOWN ? 2 : 0;

            if (!document.path.empty())
            {
                if (document.name.empty())
                {
                    document.name = std::filesystem::path(document.path).filename().wstring();
                }
                DecodedText decoded;
                std::string loadError;
                if (loadTextFile(std::filesystem::path(document.path), decoded, loadError))
                {
                    // 以磁盘真实内容、编码与换行为基线：一致即无未保存修改，忽略会话中可能过期的脏标记。
                    document.encoding = decoded.encoding;
                    document.eol = decoded.eol;
                    document.savedEncoding = decoded.encoding;
                    document.savedEol = decoded.eol;
                    document.savedText = decoded.text;
                    document.hasSavedText = true;
                    document.dirty = !text::sameTextIgnoringEol(document.text, decoded.text);
                    RefreshDocumentDiskState(document);
                }
                else
                {
                    // 文件已被删除或不可读：保留完整内容并转为未命名文档，避免丢失编辑
                    document.path.clear();
                    document.hasSavedText = false;
                    document.dirty = true;
                    document.savedEncoding = document.encoding;
                    document.savedEol = document.eol;
                }
            }
            else
            {
                // 未命名文档：优先用会话保存的内容基线按真实差异判断，避免过期脏标记导致退出误弹确认框。
                if (saved.hasSavedText)
                {
                    document.savedText = saved.savedText;
                    document.hasSavedText = true;
                    document.dirty = !text::sameTextIgnoringEol(document.text, document.savedText);
                }
                else if (saved.dirty)
                {
                    document.hasSavedText = false;
                    document.dirty = true;
                }
                else
                {
                    document.savedText = document.text;
                    document.hasSavedText = true;
                    document.dirty = false;
                }
            }

            if (document.name.empty())
            {
                ++untitledCounter_;
                document.name = L"未命名-" + std::to_wstring(untitledCounter_)
                    + LanguageExtensionWide(document.language);
            }
            restored.push_back(std::move(document));
        }

        if (restored.empty())
        {
            return false;
        }

        documents_ = std::move(restored);
        recentFiles_.clear();
        auto addRecent = [this](const std::wstring& path)
        {
            if (path.empty() || recentFiles_.size() >= kRecentFilesMax)
            {
                return;
            }
            for (const std::wstring& item : recentFiles_)
            {
                if (_wcsicmp(item.c_str(), path.c_str()) == 0)
                {
                    return;
                }
            }
            recentFiles_.push_back(path);
        };
        for (const std::wstring& path : state.recentFiles)
        {
            addRecent(path);
        }
        if (recentFiles_.empty())
        {
            // 旧会话没有最近文件字段：用恢复会话中有磁盘路径的文档按标签顺序初始化。
            for (const TextDocument& document : documents_)
            {
                addRecent(document.path);
            }
        }
        RebuildRecentFileRows();
        activeIndex_ = -1;
        int active = state.activeIndex;
        if (active < 0 || active >= static_cast<int>(documents_.size()))
        {
            active = 0;
        }
        ActivateDocument(active, true);
        return true;
    }

    std::wstring App::NextUntitledName(TextLanguage language) const
    {
        const std::wstring extension = LanguageExtensionWide(language);
        int counter = untitledCounter_;
        for (;;)
        {
            const std::wstring name = L"未命名-" + std::to_wstring(counter) + extension;
            bool exists = false;
            for (const TextDocument& document : documents_)
            {
                if (document.name == name)
                {
                    exists = true;
                    break;
                }
            }
            if (!exists)
            {
                return name;
            }
            ++counter;
        }
    }

    void App::NewDocument(TextLanguage language)
    {
        TextDocument document;
        document.name = NextUntitledName(language);
        untitledCounter_ = std::max(untitledCounter_ + 1, 1);
        document.language = language;
        document.encoding = TextEncoding::UTF8;
        document.eol = EolStyle::CRLF;
        document.savedEncoding = document.encoding;
        document.savedEol = document.eol;
        document.viewMode = language == TextLanguage::MARKDOWN ? 2 : 0;
        document.savedText.clear();
        document.hasSavedText = true;
        document.dirty = false;

        documents_.push_back(std::move(document));
        ActivateDocument(static_cast<int>(documents_.size()) - 1, true);
        if (editor_)
        {
            editor_->FocusEditor();
        }
    }

    void App::OpenFilesDialog()
    {
        ZufyUI::FileDialogOptions options;
        options.title = L"打开文本文件";
        options.multiSelect = true;
        options.addAllFiles = true;
        options.filters = BuildFilters(TextLanguage::PLAIN_TEXT, false);

        const std::vector<std::wstring> files = ZufyUI::FileDialog::OpenFiles(window_.GetHwnd(), options);
        for (const std::wstring& file : files)
        {
            OpenPath(file);
        }
    }

    bool App::OpenPath(const std::wstring& path)
    {
        const int existing = FindDocumentByPath(path);
        if (existing >= 0)
        {
            ActivateDocument(existing);
            RecordRecentFile(path);
            return true;
        }

        DecodedText decoded;
        std::string error;
        if (!loadTextFile(std::filesystem::path(path), decoded, error))
        {
            ShowMessage(L"无法打开文件", Utf8ToWide(error) + L"\n\n" + path,
                ZufyUI::MessageBox::Icon::Error);
            return false;
        }

        TextDocument document;
        document.name = FileNameOf(path);
        document.path = path;
        document.language = LanguageOfPath(path);
        document.encoding = decoded.encoding;
        document.eol = decoded.eol;
        document.savedEncoding = document.encoding;
        document.savedEol = document.eol;
        document.text = std::move(decoded.text);
        document.savedText = document.text;
        document.hasSavedText = true;
        document.dirty = false;
        document.viewMode = document.language == TextLanguage::MARKDOWN ? 2 : 0;
        RefreshDocumentDiskState(document);

        documents_.push_back(std::move(document));
        const int index = static_cast<int>(documents_.size()) - 1;
        ActivateDocument(index, true);
        RecordRecentFile(path);

        const TextDocument* active = ActiveDocument();
        if (active != nullptr && (active->language == TextLanguage::JSON
            || active->language == TextLanguage::YAML))
        {
            ValidateData(false, false, false);
        }
        return true;
    }

    void App::OpenPaths(const std::vector<std::wstring>& paths)
    {
        for (const std::wstring& path : paths)
        {
            if (path.empty())
            {
                continue;
            }
            try
            {
                OpenPath(path);
            }
            catch (const std::exception& error)
            {
                OutputDebugStringA("EasyPad: open forwarded file failed: ");
                OutputDebugStringA(error.what());
                OutputDebugStringA("\n");
            }
            catch (...)
            {
                OutputDebugStringW(L"EasyPad: open forwarded file failed with unknown exception.\n");
            }
        }
    }

    bool App::SaveActiveDocument(bool saveAs)
    {
        if (inlineEdit_.active)
        {
            FinishInlineObjectEdit();
        }
        if (tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }
        return SaveDocument(activeIndex_, saveAs);
    }

    bool App::SaveDocument(int index, bool saveAs)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return false;
        }

        TextDocument& document = documents_[index];
        if (index == activeIndex_ && editor_)
        {
            document.text = editor_->GetText();
            document.caret = editor_->GetCursorPosition();
        }

        std::filesystem::path targetPath = document.path;
        if (saveAs || targetPath.empty())
        {
            ZufyUI::FileDialogOptions options;
            options.title = L"保存文件";
            options.save = true;
            options.addAllFiles = true;
            options.defaultFileName = document.name;
            options.filters = BuildFilters(document.language, true);
            options.filterIndex = 1;
            if (!document.path.empty())
            {
                options.initialDir = ParentPathOf(document.path);
            }
            const std::wstring extension = LanguageExtensionWide(document.language);
            if (!extension.empty())
            {
                options.defaultExtension = extension.substr(1);
            }

            const std::optional<std::wstring> selected =
                ZufyUI::FileDialog::SaveOne(window_.GetHwnd(), options);
            if (!selected.has_value() || selected->empty())
            {
                return false;
            }
            targetPath = EnsureExtension(std::filesystem::path(*selected), document.language);
        }

        std::string error;
        if (!saveTextFile(targetPath, document.text, document.encoding, document.eol, error))
        {
            ShowMessage(L"保存失败", Utf8ToWide(error) + L"\n\n" + targetPath.wstring(),
                ZufyUI::MessageBox::Icon::Error);
            return false;
        }

        const std::wstring newPath = targetPath.wstring();
        const TextLanguage newLanguage = LanguageOfPath(newPath);
        const bool languageChanged = newLanguage != document.language;
        if (languageChanged)
        {
            document.language = newLanguage;
            document.issues.clear();
            document.viewMode = newLanguage == TextLanguage::MARKDOWN ? 2 : 0;
            if (index == activeIndex_ && editor_)
            {
                editor_->SetLanguage(newLanguage);
                editor_->SetIssues(document.issues);
            }
        }

        document.path = newPath;
        document.name = FileNameOf(newPath);
        document.savedText = document.text;
        document.hasSavedText = true;
        document.savedEncoding = document.encoding;
        document.savedEol = document.eol;
        document.dirty = false;
        document.editedInSession = false;
        RefreshDocumentDiskState(document);
        RecordRecentFile(newPath);

        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
        if (index == activeIndex_)
        {
            UpdateToolbarVisibility();
            ApplyViewMode();
            if (document.language == TextLanguage::JSON || document.language == TextLanguage::YAML)
            {
                ValidateData(false, false, false);
            }
            if (showProblems_ && (document.language != TextLanguage::JSON
                && document.language != TextLanguage::YAML))
            {
                SetProblemsVisible(false);
            }
        }
        return true;
    }

    void App::RefreshDocumentDiskState(TextDocument& document)
    {
        document.diskStateKnown = false;
        if (document.path.empty())
        {
            return;
        }
        const std::filesystem::path diskPath(document.path);
        std::error_code ec;
        const std::filesystem::file_time_type writeTime =
            std::filesystem::last_write_time(diskPath, ec);
        if (ec)
        {
            return;
        }
        const std::uintmax_t size = std::filesystem::file_size(diskPath, ec);
        if (ec)
        {
            return;
        }
        document.diskWriteTime = writeTime;
        document.diskSize = size;
        document.diskStateKnown = true;
    }

    void App::CheckActiveDocumentExternalChange()
    {
        if (externalChangePromptActive_ || inlineEdit_.active || tableCellEdit_.active)
        {
            return;
        }
        const int index = activeIndex_;
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }
        TextDocument& document = documents_[index];
        if (document.path.empty() || !document.diskStateKnown)
        {
            return;
        }
        const std::filesystem::path diskPath(document.path);
        std::error_code ec;
        const std::filesystem::file_time_type writeTime =
            std::filesystem::last_write_time(diskPath, ec);
        if (ec)
        {
            // 文件已被删除或暂时不可访问：不打断当前编辑，用户可按 F5 手动重试。
            return;
        }
        const std::uintmax_t size = std::filesystem::file_size(diskPath, ec);
        if (ec)
        {
            return;
        }
        if (writeTime == document.diskWriteTime && size == document.diskSize)
        {
            return;
        }

        // 先记录新的磁盘状态：无论用户是否重载，都不对同一次外部修改反复弹窗。
        document.diskWriteTime = writeTime;
        document.diskSize = size;

        const std::string currentText = (index == activeIndex_ && editor_)
            ? editor_->GetText() : document.text;
        const bool contentDirty = document.hasSavedText
            ? !text::sameTextIgnoringEol(currentText, document.savedText) : document.dirty;
        const bool hasUnsaved = contentDirty || document.encoding != document.savedEncoding
            || document.eol != document.savedEol;

        std::wstring message = L"文件已被其他程序修改：\n" + document.path
            + L"\n\n是否从磁盘重新加载最新内容？";
        if (hasUnsaved)
        {
            message += L"\n当前文档有未保存的修改，重新加载会丢弃这些修改。";
        }
        externalChangePromptActive_ = true;
        const ZufyUI::FastButton answer = ShowMessage(L"文件已在外部修改", message,
            ZufyUI::MessageBox::Icon::Warning,
            ZufyUI::FastButton::Yes | ZufyUI::FastButton::No);
        externalChangePromptActive_ = false;
        if (ZufyUI::HasFlag(answer, ZufyUI::FastButton::Yes))
        {
            // 提示中已说明未保存修改会被丢弃，这里不再二次确认。
            ReloadDocumentFromDisk(index, false);
        }
    }

    void App::ReloadDocumentFromDisk(int index, bool confirm)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }
        if (inlineEdit_.active)
        {
            FinishInlineObjectEdit();
        }
        if (tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }
        TextDocument& document = documents_[index];
        if (document.path.empty())
        {
            ShowMessage(L"从磁盘重新加载", L"当前文档尚未保存到磁盘，没有可重新加载的文件。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        if (index == activeIndex_ && editor_)
        {
            document.text = editor_->GetText();
            document.caret = editor_->GetCursorPosition();
        }
        const bool contentDirty = document.hasSavedText
            ? !text::sameTextIgnoringEol(document.text, document.savedText) : document.dirty;
        const bool hasUnsaved = contentDirty || document.encoding != document.savedEncoding
            || document.eol != document.savedEol;
        if (confirm && hasUnsaved)
        {
            const ZufyUI::FastButton answer = ShowMessage(L"从磁盘重新加载",
                L"当前文档有未保存的修改，重新加载将丢弃这些修改。\n\n是否继续？",
                ZufyUI::MessageBox::Icon::Warning,
                ZufyUI::FastButton::Yes | ZufyUI::FastButton::No);
            if (!ZufyUI::HasFlag(answer, ZufyUI::FastButton::Yes))
            {
                return;
            }
        }

        DecodedText decoded;
        std::string error;
        if (!loadTextFile(std::filesystem::path(document.path), decoded, error))
        {
            ShowMessage(L"重新加载失败", Utf8ToWide(error) + L"\n\n" + document.path,
                ZufyUI::MessageBox::Icon::Error);
            return;
        }

        // 以磁盘真实内容、编码与换行重建文档基线；光标尽量保留，超出新内容时收到末尾。
        document.text = std::move(decoded.text);
        document.encoding = decoded.encoding;
        document.eol = decoded.eol;
        document.savedEncoding = decoded.encoding;
        document.savedEol = decoded.eol;
        document.savedText = document.text;
        document.hasSavedText = true;
        document.dirty = false;
        document.editedInSession = false;
        document.issues.clear();
        document.caret = std::min(document.caret, document.text.size());
        RefreshDocumentDiskState(document);

        if (index == activeIndex_ && editor_)
        {
            // 强制刷新当前标签：重建编辑区文本、撤销栈与相关面板状态。
            ActivateDocument(index, true);
            if (document.language == TextLanguage::JSON || document.language == TextLanguage::YAML)
            {
                ValidateData(false, false, false);
            }
            editor_->ArmContentTimer(120);
        }
        else
        {
            RefreshTabStrip();
            UpdateWindowTitle();
            UpdateStatus();
        }
    }

    void App::ConvertActiveEncoding(TextEncoding encoding)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->encoding == encoding)
        {
            return;
        }
        if (inlineEdit_.active)
        {
            FinishInlineObjectEdit();
        }
        if (tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }
        if (editor_)
        {
            document->text = editor_->GetText();
            document->caret = editor_->GetCursorPosition();
        }
        document->encoding = encoding;
        // 切换保存编码属于文件格式变更：内容未改动也视为未保存，下次保存按新编码写盘。
        RefreshDocumentDirty(activeIndex_);
        if (document->dirty)
        {
            document->editedInSession = true;
        }
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
        if (editor_)
        {
            editor_->ArmContentTimer(90);
        }
    }

    void App::ConvertActiveEol(EolStyle eol)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->eol == eol)
        {
            return;
        }
        if (inlineEdit_.active)
        {
            FinishInlineObjectEdit();
        }
        if (tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }
        if (editor_)
        {
            document->text = editor_->GetText();
            document->caret = editor_->GetCursorPosition();
        }
        document->eol = eol;
        // 切换换行风格属于文件格式变更：内容未改动也视为未保存，下次保存按新换行写盘。
        RefreshDocumentDirty(activeIndex_);
        if (document->dirty)
        {
            document->editedInSession = true;
        }
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
        if (editor_)
        {
            editor_->ArmContentTimer(90);
        }
    }

    void App::ExportActiveDocumentAsHtml()
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || editor_ == nullptr)
        {
            return;
        }
        const std::string markdown = editor_->GetText();
        HtmlExportOptions exportOptions;
        std::wstring title = document->name;
        const std::size_t dot = title.rfind(L'.');
        if (dot != std::wstring::npos && dot > 0)
        {
            title.resize(dot);
        }
        exportOptions.title = text::wideToUtf8(title);

        ZufyUI::FileDialogOptions saveOptions;
        saveOptions.title = L"导出为 HTML";
        saveOptions.save = true;
        saveOptions.addAllFiles = false;
        saveOptions.defaultFileName = (title.empty() ? std::wstring(L"EasyPad 文档") : title) + L".html";
        saveOptions.defaultExtension = L"html";
        ZufyUI::FileFilter filter;
        filter.label = L"HTML 网页文件";
        filter.patterns = { L"*.html", L"*.htm" };
        saveOptions.filters = { filter };
        if (!document->path.empty())
        {
            saveOptions.initialDir = ParentPathOf(document->path);
        }
        const std::optional<std::wstring> picked =
            ZufyUI::FileDialog::SaveOne(window_.GetHwnd(), saveOptions);
        if (!picked.has_value() || picked->empty())
        {
            return;
        }
        const std::string html = exportMarkdownToHtml(markdown, exportOptions);
        std::string error;
        if (!saveTextFile(std::filesystem::path(*picked), html, TextEncoding::UTF8,
                EolStyle::LF, error))
        {
            ShowMessage(L"导出 HTML 失败", Utf8ToWide(error), ZufyUI::MessageBox::Icon::Error);
            return;
        }
        ShowSuccessMessage(L"导出为 HTML", L"已导出：\n" + *picked);
    }

    void App::ExportDocumentBundle()
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || editor_ == nullptr)
        {
            return;
        }

        ZufyUI::FileDialogOptions options;
        options.title = L"选择导出目录";
        const std::optional<std::wstring> picked =
            ZufyUI::FileDialog::PickFolder(window_.GetHwnd(), options);
        if (!picked.has_value() || picked->empty())
        {
            return;
        }

        const std::string currentText = editor_->GetText();

        // 包目录：<目标目录>/<文档名>；已存在同名目录时依次追加 (2)、(3)…
        const std::wstring fileName = document->name.empty() ? L"document.md" : document->name;
        std::wstring stem = fileName;
        const std::size_t dot = stem.rfind(L'.');
        if (dot != std::wstring::npos && dot > 0)
        {
            stem.resize(dot);
        }
        if (stem.empty())
        {
            stem = L"document";
        }
        const std::filesystem::path root(*picked);
        std::filesystem::path bundleDir = root / stem;
        std::error_code ec;
        for (int suffix = 2; std::filesystem::exists(bundleDir, ec) && !ec; ++suffix)
        {
            bundleDir = root / (stem + L" (" + std::to_wstring(suffix) + L")");
        }
        const std::filesystem::path assetsDir = bundleDir / L"assets";
        std::filesystem::create_directories(assetsDir, ec);
        if (ec)
        {
            ShowMessage(L"导出文档包", L"无法创建导出目录：\n" + bundleDir.wstring(),
                ZufyUI::MessageBox::Icon::Error);
            return;
        }

        const std::filesystem::path documentDir = document->path.empty()
            ? std::filesystem::path()
            : std::filesystem::path(document->path).parent_path();
        const std::vector<MarkdownImageRef> refs = FindImageReferences(currentText);

        std::vector<std::wstring> usedNames;
        const auto sanitizeFileName = [](std::wstring name) -> std::wstring
        {
            for (wchar_t& ch : name)
            {
                if (ch < 0x20 || ch == L'<' || ch == L'>' || ch == L':' || ch == L'"'
                    || ch == L'/' || ch == L'\\' || ch == L'|' || ch == L'?' || ch == L'*')
                {
                    ch = L'_';
                }
            }
            while (!name.empty() && (name.back() == L'.' || name.back() == L' '))
            {
                name.pop_back();
            }
            return name.empty() ? std::wstring(L"image") : name;
        };
        const auto makeUniqueName = [&usedNames](const std::wstring& name) -> std::wstring
        {
            const auto lower = [](std::wstring value)
            {
                for (wchar_t& ch : value)
                {
                    if (ch >= L'A' && ch <= L'Z')
                    {
                        ch = static_cast<wchar_t>(ch - L'A' + L'a');
                    }
                }
                return value;
            };
            const std::size_t extPos = name.rfind(L'.');
            const std::wstring ext = (extPos != std::wstring::npos && extPos > 0)
                ? name.substr(extPos) : std::wstring();
            const std::wstring base = ext.empty() ? name : name.substr(0, name.size() - ext.size());
            std::wstring candidate = name;
            for (int suffix = 2;; ++suffix)
            {
                const std::wstring key = lower(candidate);
                if (std::find(usedNames.begin(), usedNames.end(), key) == usedNames.end())
                {
                    usedNames.push_back(key);
                    return candidate;
                }
                candidate = base + L"-" + std::to_wstring(suffix) + ext;
            }
        };
        const auto extensionFromBytes = [](const std::vector<unsigned char>& bytes) -> std::wstring
        {
            if (bytes.size() >= 8 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N'
                && bytes[3] == 'G')
            {
                return L".png";
            }
            if (bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF)
            {
                return L".jpg";
            }
            if (bytes.size() >= 4 && bytes[0] == 'G' && bytes[1] == 'I' && bytes[2] == 'F')
            {
                return L".gif";
            }
            if (bytes.size() >= 2 && bytes[0] == 'B' && bytes[1] == 'M')
            {
                return L".bmp";
            }
            if (bytes.size() >= 12 && bytes[8] == 'W' && bytes[9] == 'E' && bytes[10] == 'B'
                && bytes[11] == 'P')
            {
                return L".webp";
            }
            return {};
        };

        std::vector<std::string> replacements;
        replacements.reserve(refs.size());
        int bundled = 0;
        int skipped = 0;
        for (const MarkdownImageRef& ref : refs)
        {
            replacements.push_back(currentText.substr(ref.start, ref.end - ref.start));
            if (IsDataImageSource(ref.source))
            {
                continue;   // data URI 自带数据，无需打包
            }
            const bool remote = IsRemoteImageSource(ref.source);
            std::wstring baseName;
            std::filesystem::path localPath;
            std::vector<unsigned char> remoteBytes;
            if (remote)
            {
                const std::wstring url = Utf8ToWide(ref.source);
                std::wstring tail = url;
                const std::size_t query = tail.find_first_of(L"?#");
                if (query != std::wstring::npos)
                {
                    tail.resize(query);
                }
                const std::size_t slash = tail.find_last_of(L'/');
                if (slash != std::wstring::npos)
                {
                    baseName = tail.substr(slash + 1);
                }
                remoteBytes = DownloadRemoteImage(url);
                if (remoteBytes.empty())
                {
                    ++skipped;
                    continue;
                }
                if (baseName.empty() || baseName.find(L'.') == std::wstring::npos)
                {
                    baseName += extensionFromBytes(remoteBytes);
                }
                if (baseName.empty() || baseName == L".")
                {
                    baseName = L"remote-image";
                }
            }
            else
            {
                std::string pathUtf8 = ref.source;
                if (pathUtf8.rfind("file://", 0) == 0)
                {
                    pathUtf8 = pathUtf8.substr(7);
                    if (pathUtf8.size() >= 3 && pathUtf8[0] == '/' && pathUtf8[2] == ':')
                    {
                        pathUtf8.erase(0, 1);
                    }
                }
                pathUtf8 = PercentDecodePath(pathUtf8);
                localPath = std::filesystem::path(Utf8ToWide(pathUtf8));
                if (localPath.is_relative())
                {
                    if (documentDir.empty())
                    {
                        ++skipped;
                        continue;
                    }
                    localPath = documentDir / localPath;
                }
                if (!std::filesystem::is_regular_file(localPath, ec) || ec)
                {
                    ++skipped;
                    continue;
                }
                baseName = localPath.filename().wstring();
            }

            const std::wstring uniqueName = makeUniqueName(sanitizeFileName(baseName));
            const std::filesystem::path targetPath = assetsDir / uniqueName;
            if (remote)
            {
                std::ofstream stream(targetPath, std::ios::binary | std::ios::trunc);
                stream.write(reinterpret_cast<const char*>(remoteBytes.data()),
                    static_cast<std::streamsize>(remoteBytes.size()));
                if (!stream)
                {
                    ++skipped;
                    continue;
                }
            }
            else
            {
                std::filesystem::copy_file(localPath, targetPath,
                    std::filesystem::copy_options::overwrite_existing, ec);
                if (ec)
                {
                    ++skipped;
                    continue;
                }
            }

            const std::string relative = "assets/" + text::wideToUtf8(uniqueName);
            replacements.back() = ref.html ? relative : FormatMarkdownImageDestination(relative);
            ++bundled;
        }

        const std::string outputText = ReplaceImageReferences(currentText, refs, replacements);
        const std::wstring targetName = (dot != std::wstring::npos && dot > 0)
            ? fileName : (stem + L".md");
        std::string error;
        if (!saveTextFile(bundleDir / targetName, outputText, TextEncoding::UTF8, document->eol, error))
        {
            ShowMessage(L"导出文档包", L"写入文档失败：" + Utf8ToWide(error),
                ZufyUI::MessageBox::Icon::Error);
            return;
        }

        std::wstring summary = L"已导出文档包：\n" + (bundleDir / targetName).wstring()
            + L"\n\n已打包图片 " + std::to_wstring(bundled) + L" 张";
        if (skipped > 0)
        {
            summary += L"，跳过 " + std::to_wstring(skipped)
                + L" 张（文件不存在或下载失败，原引用保持不变）";
        }
        summary += L"。";
        ShowSuccessMessage(L"导出文档包", summary);
    }

    bool App::RefreshDocumentDirty(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return false;
        }
        TextDocument& document = documents_[index];
        if (index == activeIndex_ && editor_)
        {
            document.text = editor_->GetText();
        }
        if (document.hasSavedText)
        {
            document.dirty = !text::sameTextIgnoringEol(document.text, document.savedText)
                || document.encoding != document.savedEncoding
                || document.eol != document.savedEol;
        }
        return document.dirty;
    }

    std::vector<UnsavedFileEntry> App::CollectUnsavedFiles(const std::vector<int>& indices)
    {
        // 仅本次运行内经 EasyPad 实际修改过的文档才提示保存；会话恢复带入的旧未保存内容不弹框，
        // 关闭时仍会写入会话，下次启动可继续编辑。
        std::vector<UnsavedFileEntry> unsavedFiles;
        for (int index : indices)
        {
            if (RefreshDocumentDirty(index) && documents_[index].editedInSession)
            {
                const TextDocument& document = documents_[index];
                std::wstring fullPath = document.path;
                if (!fullPath.empty())
                {
                    std::error_code ec;
                    const auto absolute = std::filesystem::absolute(std::filesystem::path(fullPath), ec);
                    if (!ec)
                    {
                        fullPath = absolute.wstring();
                    }
                }
                unsavedFiles.push_back({ document.name, fullPath });
            }
        }
        return unsavedFiles;
    }

    bool App::CloseTabs(const std::vector<int>& indices)
    {
        std::vector<int> targets;
        targets.reserve(indices.size());
        for (int index : indices)
        {
            if (index >= 0 && index < static_cast<int>(documents_.size())
                && std::find(targets.begin(), targets.end(), index) == targets.end())
            {
                targets.push_back(index);
            }
        }
        if (targets.empty())
        {
            return true;
        }
        if (inlineEdit_.active && activeIndex_ >= 0
            && std::find(targets.begin(), targets.end(), activeIndex_) != targets.end())
        {
            FinishInlineObjectEdit();
        }
        if (tableCellEdit_.active && activeIndex_ >= 0
            && std::find(targets.begin(), targets.end(), activeIndex_) != targets.end())
        {
            FinishTableCellEdit(false);
        }

        const std::vector<UnsavedFileEntry> unsavedFiles = CollectUnsavedFiles(targets);
        if (!unsavedFiles.empty())
        {
            const ExitChoice choice = ShowCloseTabsDialog(window_, unsavedFiles);
            if (choice == ExitChoice::CANCEL)
            {
                return false;
            }
            if (choice == ExitChoice::SAVE)
            {
                for (int index : targets)
                {
                    if (RefreshDocumentDirty(index) && documents_[index].editedInSession
                        && !SaveDocument(index, false))
                    {
                        return false;
                    }
                }
            }
        }

        // 按下标从大到小关闭，避免前项删除导致后续下标失效。
        std::sort(targets.begin(), targets.end());
        for (auto it = targets.rbegin(); it != targets.rend(); ++it)
        {
            CloseDocument(*it);
        }
        return true;
    }

    bool App::RequestCloseDocument(int index)
    {
        return CloseTabs({ index });
    }

    void App::CloseTabsToLeft(int index)
    {
        std::vector<int> targets;
        for (int i = 0; i < index && i < static_cast<int>(documents_.size()); ++i)
        {
            targets.push_back(i);
        }
        CloseTabs(targets);
    }

    void App::CloseTabsToRight(int index)
    {
        std::vector<int> targets;
        for (int i = index + 1; i < static_cast<int>(documents_.size()); ++i)
        {
            targets.push_back(i);
        }
        CloseTabs(targets);
    }

    void App::CloseOtherTabs(int index)
    {
        std::vector<int> targets;
        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            if (i != index)
            {
                targets.push_back(i);
            }
        }
        CloseTabs(targets);
    }

    void App::RenameTab(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }
        const std::wstring name = ShowRenameTabDialog(window_, documents_[index].name);
        if (name.empty() || name == documents_[index].name)
        {
            return;
        }
        documents_[index].name = name;
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
    }

    void App::SetTabColor(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }
        const uint32_t color = ShowTabColorDialog(window_, documents_[index].tabColor);
        if (color == 0 || color == documents_[index].tabColor)
        {
            return;
        }
        documents_[index].tabColor = color;
        RefreshTabStrip();
        SaveSession();
    }

    void App::ResetTabColor(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }
        documents_[index].tabColor = 0;
        RefreshTabStrip();
        SaveSession();
    }

    void App::CloseDocument(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }

        const bool wasActive = index == activeIndex_;
        documents_.erase(documents_.begin() + index);

        if (documents_.empty())
        {
            activeIndex_ = -1;
            NewDocument(TextLanguage::PLAIN_TEXT);
            if (showSearchResults_ && !globalSearchQuery_.empty())
            {
                RefreshGlobalSearchResults();
            }
            return;
        }

        if (wasActive)
        {
            activeIndex_ = -1;
            const int next = std::min(index, static_cast<int>(documents_.size()) - 1);
            ActivateDocument(next, true);
        }
        else
        {
            if (index < activeIndex_)
            {
                --activeIndex_;
            }
            RefreshTabStrip();
            UpdateWindowTitle();
        }

        if (showSearchResults_ && !globalSearchQuery_.empty())
        {
            RefreshGlobalSearchResults();
        }
        SaveSession();
    }

    bool App::CanCloseApplication()
    {
        if (allowClose_)
        {
            return true;
        }

        std::vector<int> indices(static_cast<std::size_t>(documents_.size()));
        for (std::size_t i = 0; i < indices.size(); ++i)
        {
            indices[i] = static_cast<int>(i);
        }
        const std::vector<UnsavedFileEntry> unsavedFiles = CollectUnsavedFiles(indices);
        if (unsavedFiles.empty())
        {
            allowClose_ = true;
            return true;
        }

        const ExitChoice choice = ShowExitDialog(window_, unsavedFiles);
        if (choice == ExitChoice::CANCEL)
        {
            return false;
        }
        if (choice == ExitChoice::DISCARD)
        {
            allowClose_ = true;
            return true;
        }

        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            if (RefreshDocumentDirty(i) && documents_[i].editedInSession
                && !SaveDocument(i, false))
            {
                return false;
            }
        }
        allowClose_ = true;
        return true;
    }

    void App::RequestActivateDocument(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }

        // 只保留最后一次点击：连续快速点击 10 次也只会执行一次真正的切换。
        pendingTabIndex_ = index;
        pendingTabEpoch_ = documentEpoch_;
        if (tabActivationPosted_)
        {
            return;
        }
        tabActivationPosted_ = true;
        if (!PostMessageW(window_.GetHwnd(), kActivateTabMessage, 0, 0))
        {
            OutputDebugStringA(("EasyPad: tab activation post failed win32="
                + std::to_string(GetLastError()) + "\n").c_str());
            // 窗口正在销毁或消息投递失败：放弃本轮请求，避免留下无法消费的挂起状态。
            tabActivationPosted_ = false;
            pendingTabIndex_ = -1;
        }
    }

    void App::ActivateDocument(int index, bool force)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }
        if (inlineEdit_.active)
        {
            FinishInlineObjectEdit();
        }
        if (tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }

        if (!force && index == activeIndex_)
        {
            if (editor_)
            {
                editor_->FocusEditor();
            }
            return;
        }

        const auto started = std::chrono::steady_clock::now();
        if (editor_ && activeIndex_ >= 0 && activeIndex_ < static_cast<int>(documents_.size())
            && activeIndex_ != index)
        {
            documents_[activeIndex_].text = editor_->GetText();
            documents_[activeIndex_].caret = editor_->GetCursorPosition();
        }

        if (editor_)
        {
            editor_->CancelTimers();
        }

        previewMatches_.clear();
        previewMatchDocument_ = -1;
        UpdatePreviewSearch(false);
        activeIndex_ = index;
        txtEditing_ = false;   // 切换文档时回到渲染视图
        TextDocument& document = documents_[index];

        if (editor_)
        {
            // 语言未变化时跳过 Lexer 重建与整篇重新着色，降低连续切换开销。
            if (editor_->GetLanguage() != document.language)
            {
                editor_->SetLanguage(document.language);
            }
            editor_->SetTextSilently(document.text, document.caret);
            editor_->SetIssues(document.issues);
            editor_->SetWrap(wrap_);
        }

        if (document.language != TextLanguage::JSON && document.language != TextLanguage::YAML)
        {
            if (showProblems_)
            {
                showProblems_ = false;
                if (problemsCard_)
                {
                    problemsCard_->SetVisible(false);
                }
            }
        }

        // 标签数量一致时只原地更新选中样式，避免销毁仍被鼠标/焦点引用的按钮；
        // 新增、关闭、恢复会话等结构变化仍需重建标签栏。
        if (tabButtons_.size() != documents_.size())
        {
            RefreshTabStrip();
        }
        else
        {
            UpdateTabStripSelection();
        }
        UpdateToolbarVisibility();
        UpdateStatus();
        UpdateWindowTitle();
        ApplyViewMode();

        if (showProblems_)
        {
            UpdateProblemsPanel();
        }

        if (editor_ && !(SupportsMarkdownEditing(document.language) && document.viewMode == 2))
        {
            editor_->FocusEditor();
        }

        const auto updated = std::chrono::steady_clock::now();
        SaveSession();
        const auto finished = std::chrono::steady_clock::now();
        const auto uiMs = std::chrono::duration_cast<std::chrono::milliseconds>(updated - started).count();
        const auto snapshotMs = std::chrono::duration_cast<std::chrono::milliseconds>(finished - updated).count();
        if (uiMs + snapshotMs >= 50)
        {
            OutputDebugStringA(("EasyPad: slow tab activation index=" + std::to_string(index)
                + " tabs=" + std::to_string(documents_.size())
                + " bytes=" + std::to_string(document.text.size())
                + " ui_ms=" + std::to_string(uiMs)
                + " snapshot_ms=" + std::to_string(snapshotMs) + "\n").c_str());
        }
        // 标签切换后同样检查目标文件是否被外部修改：延迟到当前输入派发结束后处理，
        // 避免在标签按钮回调内直接弹模态框干扰 ZufyUI 的悬停/焦点状态。
        if (HWND hwnd = window_.GetHwnd())
        {
            PostMessageW(hwnd, kExternalChangeCheckMessage, 0, 0);
        }
    }

    void App::CycleDocument(int delta)
    {
        if (documents_.empty())
        {
            return;
        }
        int next = activeIndex_ + delta;
        const int count = static_cast<int>(documents_.size());
        next = (next % count + count) % count;
        ActivateDocument(next);
    }

    int App::FindDocumentByPath(const std::wstring& path) const
    {
        if (path.empty())
        {
            return -1;
        }
        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            if (!documents_[i].path.empty() && _wcsicmp(documents_[i].path.c_str(), path.c_str()) == 0)
            {
                return i;
            }
        }
        return -1;
    }

    void App::RefreshTabStrip()
    {
        if (!tabBar_)
        {
            return;
        }

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color hover = theme.Get(ZufyUI::ThemeRole::ControlHover);
        const ZufyUI::Color pressed = theme.Get(ZufyUI::ThemeRole::ControlPressed);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const bool dark = themeSystem_.Resolved().dark;

        // 文档结构发生变化：代数递增，之前排队的切换请求自动作废。
        ++documentEpoch_;

        // 先释放按钮引用，再清空标签栏，确保旧按钮在本次重建中即被销毁。
        tabButtons_.clear();
        tabItems_.clear();
        tabSlots_.clear();
        tabBar_->ResetDragState();
        tabBar_->ClearChildren();
        tabButtons_.reserve(documents_.size());
        tabItems_.reserve(documents_.size());
        tabSlots_.reserve(documents_.size());

        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            const TextDocument& document = documents_[i];
            const bool active = i == activeIndex_;
            // 槽位令牌：拖动排序后只更新令牌值即可，按钮回调始终读到当前下标。
            const auto slot = std::make_shared<int>(i);

            auto item = std::make_shared<DocumentTab>();
            item->Select(active);
            item->SetSpacing(0.0f);
            item->SetHeight(32.0f);
            item->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

            std::wstring label = document.name;
            if (document.dirty)
            {
                label += L" \u25CF";
            }

            auto tabButton = std::make_shared<ZufyUI::Button>(label);
            tabButton->SetHeight(28.0f);
            // Button 默认显式宽 120，会让 RowBox 忽略按文字测出的宽度，导致截断与右侧留白
            tabButton->SetWidth(0.0f);
            tabButton->SetIcon(ZufyUI::Icon::File, 13.0f);
            tabButton->SetIconColor(active ? GetUiPalette().accentText : secondary);
            ApplyHoverTiming(tabButton);
            tabButton->SetPadding(9.0f);
            tabButton->SetCornerRadius(8.0f);
            tabButton->SetFont(MakeFont(12.0f, active));
            tabButton->SetHorizontalStretchWeight(0.0f);
            tabButton->SetToolTip(document.path.empty() ? document.name : document.path);
            if (active)
            {
                tabButton->SetColors(Transparent(), Transparent(), pressed);
                tabButton->SetTextColor(GetUiPalette().accentText);
            }
            else
            {
                tabButton->SetColors(Transparent(), hover, pressed);
                tabButton->SetTextColor(secondary);
            }
            ZufyUI::Color tabNormal;
            ZufyUI::Color tabHover;
            ZufyUI::Color tabPressed;
            ZufyUI::Color tabText;
            TabFillColors(document.tabColor, dark, tabNormal, tabHover, tabPressed, tabText);
            if ((document.tabColor >> 24) == 0xFF)
            {
                tabButton->SetColors(tabNormal, tabHover, tabPressed);
                tabButton->SetTextColor(tabText);
                tabButton->SetIconColor(tabText);
            }
            tabButton->Connect(tabButton->Clicked, [this, slot]()
            {
                // 拖动排序结束的松开动作可能仍会触发 Clicked，此处跳过以避免误切换
                if (tabBar_ && tabBar_->IsDragActive())
                {
                    return;
                }
                RequestActivateDocument(*slot);
            });
            tabButton->Connect(tabButton->MouseDown, [this, slot](float x, float y)
            {
                if (tabBar_)
                {
                    tabBar_->ArmDrag(*slot, static_cast<int>(documents_.size()), x, y);
                }
            });
            const auto tabMenuFactory = [this, slot]()
            {
                auto menu = std::make_shared<ZufyUI::Menu>();
                menu->AddItem(L"关闭左侧所有标签", [this, slot]() { CloseTabsToLeft(*slot); });
                menu->AddItem(L"关闭右侧所有标签", [this, slot]() { CloseTabsToRight(*slot); });
                menu->AddItem(L"关闭其他所有标签", [this, slot]() { CloseOtherTabs(*slot); });
                menu->AddSeparator();
                menu->AddItem(L"重命名标签…", [this, slot]() { RenameTab(*slot); });
                menu->AddItem(L"设置标签颜色…", [this, slot]() { SetTabColor(*slot); });
                menu->AddItem(L"恢复默认颜色", [this, slot]() { ResetTabColor(*slot); });
                return menu;
            };
            tabButton->SetContextMenuFactory(tabMenuFactory);
            // 按钮文字由内部 Label 命中，右键工厂需同时挂到该 Label 才能覆盖文字区域
            if (const std::shared_ptr<ZufyUI::Label> tabLabel = tabButton->GetLabel())
            {
                tabLabel->SetContextMenuFactory(tabMenuFactory);
            }
            item->SetContextMenuFactory(tabMenuFactory);
            item->AddChild(tabButton);
            tabButtons_.push_back(tabButton);
            tabItems_.push_back(item);
            tabSlots_.push_back(slot);

            auto closeButton = std::make_shared<ZufyUI::Button>(L"\u00D7");
            closeButton->SetWidth(24.0f);
            closeButton->SetHeight(24.0f);
            closeButton->SetMargin(ZufyUI::Thickness(0, 0, 4, 0));
            closeButton->SetPadding(0.0f);
            closeButton->SetCornerRadius(8.0f);
            closeButton->SetFont(MakeFont(12.0f));
            closeButton->SetHorizontalStretchWeight(0.0f);
            closeButton->SetTextColor(secondary);
            closeButton->SetColors(Transparent(), WithAlpha(theme.Get(ZufyUI::ThemeRole::Danger), 0.16f),
                WithAlpha(theme.Get(ZufyUI::ThemeRole::Danger), 0.28f));
            closeButton->SetToolTip(L"关闭标签");
            closeButton->Connect(closeButton->Clicked, [this, slot]() { RequestCloseDocument(*slot); });
            item->AddChild(closeButton);

            tabBar_->AddChild(item);
        }

        auto addButton = std::make_shared<ZufyUI::Button>(L"+");
        addButton->SetWidth(30.0f);
        addButton->SetHeight(30.0f);
        addButton->SetPadding(0.0f);
        addButton->SetCornerRadius(6.0f);
        addButton->SetFont(MakeFont(15.0f, true));
        addButton->SetHorizontalStretchWeight(0.0f);
        addButton->SetColors(Transparent(), hover, pressed);
        addButton->SetTextColor(secondary);
        addButton->SetToolTip(L"新建文本");
        addButton->Connect(addButton->Clicked, [this]() { NewDocument(TextLanguage::PLAIN_TEXT); });
        tabBar_->AddChild(addButton);
        tabBar_->SetDocumentCount(static_cast<int>(documents_.size()));
        styledActiveIndex_ = activeIndex_;
        if (tabScroll_ && activeIndex_ >= 0
            && activeIndex_ < static_cast<int>(tabItems_.size()))
        {
            tabScroll_->EnsureVisible(tabItems_[static_cast<std::size_t>(activeIndex_)]);
        }
    }

    void App::UpdateTabStripSelection()
    {
        if (!tabBar_ || tabButtons_.empty())
        {
            return;
        }
        const int count = std::min(static_cast<int>(tabButtons_.size()),
            static_cast<int>(documents_.size()));
        if (count <= 0)
        {
            return;
        }

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color hover = theme.Get(ZufyUI::ThemeRole::ControlHover);
        const ZufyUI::Color pressed = theme.Get(ZufyUI::ThemeRole::ControlPressed);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const bool dark = themeSystem_.Resolved().dark;

        const auto styleButton = [&](int index)
        {
            if (index < 0 || index >= count || !tabButtons_[static_cast<std::size_t>(index)])
            {
                return;
            }
            ZufyUI::Button& button = *tabButtons_[static_cast<std::size_t>(index)];
            const bool active = index == activeIndex_;
            std::static_pointer_cast<DocumentTab>(tabItems_[index])->Select(active);
            button.SetIconColor(active ? GetUiPalette().accentText : secondary);
            if (active)
            {
                button.SetColors(Transparent(), Transparent(), pressed);
                button.SetTextColor(GetUiPalette().accentText);
                button.SetFont(MakeFont(12.0f, true));
            }
            else
            {
                button.SetColors(Transparent(), hover, pressed);
                button.SetTextColor(secondary);
                button.SetFont(MakeFont(12.0f, false));
            }
            const uint32_t tabColor = documents_[static_cast<std::size_t>(index)].tabColor;
            ZufyUI::Color tabNormal;
            ZufyUI::Color tabHover;
            ZufyUI::Color tabPressed;
            ZufyUI::Color tabText;
            TabFillColors(tabColor, dark, tabNormal, tabHover, tabPressed, tabText);
            if ((tabColor >> 24) == 0xFF)
            {
                button.SetColors(tabNormal, tabHover, tabPressed);
                button.SetTextColor(tabText);
                button.SetIconColor(tabText);
            }
        };

        // 只刷新受影响的两个按钮（旧选中项与新选中项），避免整条标签栏重排。
        styleButton(styledActiveIndex_);
        styleButton(activeIndex_);
        styledActiveIndex_ = activeIndex_;
        if (tabScroll_ && activeIndex_ >= 0 && activeIndex_ < count)
        {
            tabScroll_->EnsureVisible(tabItems_[static_cast<std::size_t>(activeIndex_)]);
        }
    }

    void App::ApplyTabReorder(const std::vector<int>& order, const std::vector<float>& landingOffsets)
    {
        const int count = static_cast<int>(documents_.size());
        if (count == 0 || !tabBar_ || !taborder::isPermutation(order, count))
        {
            return;
        }

        // 标签按钮与文档必须一一对应。结构不同步时退回整栏重建，
        // 保证后续回调里的槽位令牌与 documents_ 下标一致。
        if (static_cast<int>(tabItems_.size()) != count
            || static_cast<int>(tabButtons_.size()) != count
            || static_cast<int>(tabSlots_.size()) != count)
        {
            RefreshTabStrip();
            return;
        }

        // 先整理新顺序下的引用：标签栏子元素原地移动，不销毁任何按钮 / 标签。
        // 旧实现会在松开鼠标的同一调用栈里 ClearChildren + 重建全部按钮，
        // 此时 ZufyUI 窗口仍持有旧按钮的按下 / 悬停 / 捕获指针，内存被复用后会悬垂访问。
        std::vector<std::shared_ptr<ZufyUI::RowBox>> items;
        std::vector<std::shared_ptr<ZufyUI::Button>> buttons;
        std::vector<std::shared_ptr<int>> slots;
        items.reserve(order.size());
        buttons.reserve(order.size());
        slots.reserve(order.size());
        for (int index : order)
        {
            items.push_back(tabItems_[static_cast<size_t>(index)]);
            buttons.push_back(tabButtons_[static_cast<size_t>(index)]);
            slots.push_back(tabSlots_[static_cast<size_t>(index)]);
        }

        for (int slot = 0; slot < count; ++slot)
        {
            tabBar_->RefreshChildren();
            const std::vector<ZufyUI::UIElement*>& children = tabBar_->GetChildren();
            const ZufyUI::UIElement* wanted = items[static_cast<size_t>(slot)].get();
            int from = -1;
            const int limit = std::min(count, static_cast<int>(children.size()));
            for (int index = slot; index < limit; ++index)
            {
                if (children[static_cast<size_t>(index)] == wanted)
                {
                    from = index;
                    break;
                }
            }
            if (from > slot)
            {
                tabBar_->MoveChild(from, slot);
            }
        }

        std::vector<TextDocument> reordered;
        reordered.reserve(order.size());
        for (int index : order)
        {
            reordered.push_back(std::move(documents_[static_cast<size_t>(index)]));
        }

        const int newActive = taborder::slotOf(order, activeIndex_);
        documents_ = std::move(reordered);
        activeIndex_ = newActive;
        tabItems_ = std::move(items);
        tabButtons_ = std::move(buttons);
        tabSlots_ = std::move(slots);
        for (int slot = 0; slot < count; ++slot)
        {
            *tabSlots_[static_cast<size_t>(slot)] = slot;
        }

        // 下标语义已变化：让排队中、尚未执行的标签切换请求自动作废。
        ++documentEpoch_;
        pendingTabIndex_ = -1;
        tabBar_->SetDocumentCount(count);
        // 原地刷新选中样式（不重建按钮），再播放落位动画。
        UpdateTabStripSelection();
        if (static_cast<int>(landingOffsets.size()) == count)
        {
            tabBar_->PlayLanding(landingOffsets);
        }
        if (showSearchResults_)
        {
            RefreshGlobalSearchResults();
        }
        SaveSession();
    }

    void App::UpdateWindowTitle()
    {
        const TextDocument* document = ActiveDocument();
        if (document == nullptr)
        {
            window_.SetTitle(kAppTitle);
            return;
        }
        std::wstring title = document->name;
        if (document->dirty)
        {
            title += L" *";
        }
        title += L" - ";
        title += kAppTitle;
        window_.SetTitle(title);
    }

    void App::UpdateToolbarVisibility()
    {
        const TextDocument* document = ActiveDocument();
        const bool isMarkdownLike = document != nullptr
            && (document->language == TextLanguage::MARKDOWN
                || document->language == TextLanguage::PLAIN_TEXT);
        const bool isPlainText = document != nullptr
            && document->language == TextLanguage::PLAIN_TEXT;
        const bool isData = document != nullptr
            && (document->language == TextLanguage::JSON || document->language == TextLanguage::YAML);

        // 仅 Markdown 语义的排版按钮：TXT 与代码等格式不可用，直接隐藏避免占位。
        const std::shared_ptr<ZufyUI::Button> markdownOnlyButtons[] = {
            headingButton_, boldButton_, italicButton_, strikethroughButton_, linkButton_,
            textColorButton_, taskButton_, quoteButton_, codeButton_, footnoteButton_,
            insertCodeBlockButton_, insertMathButton_, insertMermaidButton_
        };
        for (const std::shared_ptr<ZufyUI::Button>& button : markdownOnlyButtons)
        {
            if (button)
            {
                button->SetVisible(isMarkdownLike && !isPlainText);
                button->SetEnabled(isMarkdownLike);
            }
        }

        // 列表与表格按钮：Markdown 与 TXT 可用；代码与数据文档不可用，直接隐藏。
        const std::shared_ptr<ZufyUI::Button> listButtons[] = {
            orderedButton_, bulletButton_, insertTableButton_
        };
        for (const std::shared_ptr<ZufyUI::Button>& button : listButtons)
        {
            if (button)
            {
                button->SetVisible(isMarkdownLike);
                button->SetEnabled(isMarkdownLike);
            }
        }

        if (settingsButton_)
        {
            // 所有类型均可从工具栏切换主题。
            settingsButton_->SetVisible(true);
        }

        if (formatButton_)
        {
            formatButton_->SetVisible(isData);
        }
        if (validateButton_)
        {
            validateButton_->SetVisible(isData);
        }
        toolbarDividerBeforeLists_->SetVisible(isMarkdownLike && !isPlainText);
        toolbarDividerBeforeInsert_->SetVisible(isMarkdownLike);
        toolbarDividerAfterHistory_->SetVisible(isMarkdownLike);
        if (toolbarDividerAfterFormat_)
        {
            // 格式化 / 校验整组隐藏时同步隐藏分隔线，避免残留占位。
            toolbarDividerAfterFormat_->SetVisible(isData);
        }
    }

    void App::ShowStatusFeedback(const std::wstring& text, bool error, bool warning)
    {
        if (!statusFeedbackLabel_)
        {
            return;
        }
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const auto tone = theme.Get(error ? ZufyUI::ThemeRole::Danger
            : (warning ? ZufyUI::ThemeRole::Warning : ZufyUI::ThemeRole::Success));
        const auto fill = ZufyUI::Color::Lerp(GetUiPalette().surface, tone, theme.isDark ? 0.17f : 0.11f);
        statusFeedbackLabel_->SetText((error ? L"错误  " : warning ? L"提示  " : L"✓  ") + text);
        statusFeedbackLabel_->SetToolTip(text);
        statusFeedbackLabel_->SetBackgroundColor(fill);
        statusFeedbackLabel_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        statusFeedbackLabel_->SetVisible(true);
        if (statusFeedbackTimer_)
        {
            statusFeedbackTimer_->Start(error ? 6500 : (warning ? 4800 : 3000));
        }
    }

    void App::UpdateStatus()
    {
        if (!statusLanguageLabel_ || !statusCursorLabel_)
        {
            return;
        }

        const TextDocument* document = ActiveDocument();
        if (document == nullptr || !editor_)
        {
            statusLanguageLabel_->SetText(L"纯文本");
            statusEncodingLabel_->SetText(L"UTF-8");
            statusEolLabel_->SetText(L"CRLF");
            statusCursorLabel_->SetText(L"行 1, 列 1");
            statusWordsLabel_->SetText(L"字数: 0");
            statusSelectionLabel_->SetText(L"选中: 0");
            statusIssuesLabel_->SetVisible(false);
            return;
        }

        UpdateCursorStatus();

        const std::size_t words = text::countWords(document->text);
        statusWordsLabel_->SetText(L"字数: " + std::to_wstring(words));
        statusLanguageLabel_->SetText(Utf8ToWide(text::languageDisplayName(document->language)));
        statusLanguageLabel_->SetIcon(
            document->language == TextLanguage::MARKDOWN ? ZufyUI::Icon::File : ZufyUI::Icon::Edit,
            12.5f);
        statusEncodingLabel_->SetText(Utf8ToWide(encodingDisplayName(document->encoding)));
        statusEolLabel_->SetText(document->eol == EolStyle::CRLF ? L"CRLF" : L"LF");

        int errors = 0;
        int warnings = 0;
        for (const TextIssue& issue : document->issues)
        {
            if (issue.severity == IssueSeverity::ERROR_LEVEL)
            {
                ++errors;
            }
            else
            {
                ++warnings;
            }
        }

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        if (errors > 0 || warnings > 0)
        {
            std::wstring issuesText;
            if (errors > 0)
            {
                issuesText = L"错误 " + std::to_wstring(errors);
            }
            if (warnings > 0)
            {
                if (!issuesText.empty())
                {
                    issuesText += L" · ";
                }
                issuesText += L"警告 " + std::to_wstring(warnings);
            }
            statusIssuesLabel_->SetText(issuesText);
            statusIssuesLabel_->SetTextColor(errors > 0
                ? theme.Get(ZufyUI::ThemeRole::Danger)
                : theme.Get(ZufyUI::ThemeRole::Warning));
            statusIssuesLabel_->SetVisible(true);
        }
        else
        {
            statusIssuesLabel_->SetVisible(false);
        }
    }

    void App::UpdateCursorStatus()
    {
        if (!statusCursorLabel_ || !statusSelectionLabel_ || !editor_)
        {
            return;
        }
        statusCursorLabel_->SetText(L"行 " + std::to_wstring(editor_->GetCursorLine())
            + L", 列 " + std::to_wstring(editor_->GetCursorColumn()));
        statusSelectionLabel_->SetText(L"选中: " + std::to_wstring(editor_->GetSelectionCharCount()));
        if (TextDocument* document = ActiveDocument())
        {
            document->caret = editor_->GetCursorPosition();
        }
    }

    void App::UpdateProblemsPanel()
    {
        if (!problemsList_ || !problemsTitle_)
        {
            return;
        }

        const TextDocument* document = ActiveDocument();
        const std::vector<TextIssue> empty;
        const std::vector<TextIssue>& issues = document != nullptr ? document->issues : empty;
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();

        problemsList_->Clear();
        problemsTitle_->SetText(L"问题 (" + std::to_wstring(issues.size()) + L")");

        if (issues.empty())
        {
            problemsList_->AddItem(L"未发现问题");
            problemsList_->SetItemDisabled(0, true);
            problemsList_->SetItemTextColor(0, theme.Get(ZufyUI::ThemeRole::Success));
            return;
        }

        for (int i = 0; i < static_cast<int>(issues.size()); ++i)
        {
            const TextIssue& issue = issues[i];
            const std::wstring prefix = issue.severity == IssueSeverity::ERROR_LEVEL ? L"错误" : L"警告";
            const std::wstring text = prefix + L"  第 " + std::to_wstring(issue.start.line)
                + L" 行, 第 " + std::to_wstring(issue.start.column) + L" 列  ·  "
                + Utf8ToWide(issue.message);
            problemsList_->AddItem(text);
            problemsList_->SetItemTextColor(i, issue.severity == IssueSeverity::ERROR_LEVEL
                ? theme.Get(ZufyUI::ThemeRole::Danger)
                : theme.Get(ZufyUI::ThemeRole::Warning));
        }
    }

    void App::SetProblemsVisible(bool visible)
    {
        const TextDocument* document = ActiveDocument();
        const bool isData = document != nullptr
            && (document->language == TextLanguage::JSON || document->language == TextLanguage::YAML);
        if (visible && !isData)
        {
            showProblems_ = false;
            if (problemsCard_)
            {
                problemsCard_->SetVisible(false);
            }
            return;
        }

        showProblems_ = visible && isData;
        if (problemsCard_)
        {
            problemsCard_->SetVisible(showProblems_);
        }
        if (showProblems_)
        {
            UpdateProblemsPanel();
        }
    }

    void App::ToggleProblems()
    {
        SetProblemsVisible(!showProblems_);
    }

    void App::OnTextModified()
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr)
        {
            return;
        }

        if (!previewMatches_.empty())
        {
            previewMatches_.clear();
            UpdatePreviewSearch(false);
        }
        const bool wasDirty = document->dirty;
        document->dirty = true;
        document->editedInSession = true;
        // 仅 Markdown 需要重建预览；纯文本直接显示原始内容，不触发任何预览刷新。
        if (document->language == TextLanguage::MARKDOWN)
        {
            previewNeedsRefresh_ = true;
        }
        pendingSessionFlush_ = true;
        if (editor_)
        {
            document->caret = editor_->GetCursorPosition();
            editor_->ArmContentTimer(90);
        }
        if (!wasDirty)
        {
            RefreshTabStrip();
        }
        // 查找结果面板可见时，内容稳定后自动重算统计与列表。
        if (showSearchResults_ && !globalSearchQuery_.empty())
        {
            searchResultsRefreshPending_ = true;
        }
        UpdateWindowTitle();
    }

    void App::OnContentTimer()
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || !editor_)
        {
            return;
        }

        document->text = editor_->GetText();
        document->caret = editor_->GetCursorPosition();
        // 内容稳定后按保存基线校正脏状态：撤销回原样 / 写回相同文本时不再误标为已修改；
        // 内容与基线一致但编码或换行已切换时仍视为未保存。
        const bool wasDirty = document->dirty;
        if (document->hasSavedText)
        {
            document->dirty = !text::sameTextIgnoringEol(document->text, document->savedText)
                || document->encoding != document->savedEncoding
                || document->eol != document->savedEol;
        }
        if (wasDirty != document->dirty)
        {
            RefreshTabStrip();
            UpdateWindowTitle();
        }
        UpdateStatus();

        if (searchResultsRefreshPending_ && showSearchResults_)
        {
            searchResultsRefreshPending_ = false;
            RefreshGlobalSearchResults();
        }

        // 崩溃容错：编辑过程中最多每 2 秒静默持久化一次会话；
        // 若本次内容变动落在节流窗口内，按剩余时间补排一次延迟快照，避免崩溃时丢失最后输入。
        const auto now = std::chrono::steady_clock::now();
        const auto sinceLastSave = now - lastSessionSave_;
        if (sinceLastSave >= std::chrono::seconds(2))
        {
            SaveSession();
        }
        else if (pendingSessionFlush_ && editor_)
        {
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::seconds(2) - sinceLastSave).count();
            editor_->ArmContentTimer(static_cast<int>(std::clamp<long long>(remaining, 50, 2000)));
        }

        // 分屏 / 仅预览模式下，左侧内容稳定后自动重建右侧，无需手动触发。
        if (previewCard_ && previewCard_->IsVisible() && previewLayoutPending_)
        {
            // 窗口缩放、分屏拖动或首次进入后：在新布局下按保存的比例重新应用显式宽度，
            // 并按实际卡片宽度更新两侧留白；下一轮再按最终宽度重建预览，
            // 保证折行与居中在不同屏幕尺寸下一致。
            previewLayoutPending_ = false;
            if (splitDivider_ && splitDivider_->IsVisible())
            {
                ApplySplitRatio();
            }
            UpdatePreviewMargins();
            previewNeedsRefresh_ = true;
            if (editor_)
            {
                editor_->ArmContentTimer(120);
            }
        }
        else if (previewCard_ && previewCard_->IsVisible() && previewNeedsRefresh_)
        {
            try
            {
                BuildPreview(false);
            }
            catch (...)
            {
                // 解析或排版异常时保留上一次成功的预览，标记保持为真以便下次输入重试。
                OutputDebugStringW(L"EasyPad: preview refresh failed, keeping last good frame.\n");
            }
        }

        UpdateEditorScrollBar();
        // 窗口缩放后工作区显式宽需要跟着新行宽重算（侧边栏可见时尤其重要）。
        SyncOutlineWorkspaceWidth();
        // 编辑模式下预览不刷新，但源码标题 / 函数定义可能变化：随内容防抖同步侧边栏。
        RefreshSidebar();
        // 懒加载预览：内容变化或视口变化后确认已加载分块仍覆盖视口附近。
        EnsurePreviewChunksLoaded();
    }

    void App::OnValidationTimer()
    {
        ValidateData(false, false, false);
    }

    void App::ValidateData(bool manual, bool openPanel, bool jumpToFirst)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || !editor_)
        {
            return;
        }
        if (document->language != TextLanguage::JSON && document->language != TextLanguage::YAML)
        {
            return;
        }

        document->text = editor_->GetText();
        const ValidationResult result = document->language == TextLanguage::JSON
            ? validateJson(document->text)
            : validateYaml(document->text);
        document->issues = result.issues;
        editor_->SetIssues(document->issues);
        UpdateStatus();

        if (openPanel)
        {
            SetProblemsVisible(true);
        }
        else if (showProblems_)
        {
            UpdateProblemsPanel();
        }

        if (jumpToFirst && !document->issues.empty())
        {
            JumpToFirstIssue();
        }
        (void)manual;
    }

    void App::FormatActiveDocument()
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || !editor_)
        {
            return;
        }
        if (document->language != TextLanguage::JSON && document->language != TextLanguage::YAML)
        {
            return;
        }

        const std::string original = editor_->GetText();
        const FormatResult result = document->language == TextLanguage::JSON
            ? formatJson(original)
            : formatYaml(original);

        if (!result.ok)
        {
            document->text = original;
            document->issues = result.issues;
            editor_->SetIssues(document->issues);
            SetProblemsVisible(true);
            UpdateStatus();
            UpdateProblemsPanel();
            if (!document->issues.empty())
            {
                JumpToFirstIssue();
                const TextIssue& issue = document->issues.front();
                ShowFormatErrorDialog(window_, issue.start.line, issue.start.column,
                    Utf8ToWide(issue.message),
                    document->language == TextLanguage::JSON ? L"JSON" : L"YAML");
            }
            return;
        }

        editor_->ReplaceAllText(result.text);
        document->text = result.text;
        document->dirty = true;
        document->issues.clear();
        editor_->SetIssues(document->issues);
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
        if (showProblems_)
        {
            UpdateProblemsPanel();
        }
        ValidateData(false, false, false);
        editor_->FocusEditor();
    }

    void App::JumpToFirstIssue()
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || !editor_ || document->issues.empty())
        {
            return;
        }
        if (problemsList_)
        {
            problemsList_->ScrollToItem(0);
        }
        editor_->JumpToIssue(document->issues.front());
    }

    void App::OnProblemClicked(int index)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || !editor_ || index < 0
            || index >= static_cast<int>(document->issues.size()))
        {
            return;
        }
        editor_->JumpToIssue(document->issues[index]);
    }

    void App::CycleViewMode()
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN)
        {
            return;
        }
        SetViewMode((document->viewMode + 1) % 3);
    }

    void App::SetViewMode(int mode)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN)
        {
            return;
        }
        if (inlineEdit_.active)
        {
            FinishInlineObjectEdit();
        }
        if (tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }
        document->viewMode = std::max(0, std::min(mode, 2));
        ApplyViewMode();
        UpdateToolbarVisibility();
    }

    void App::SetWysiwygEnabled(bool enabled)
    {
        if (!enabled && inlineEdit_.active && (inlineEdit_.blockEdit || inlineEdit_.lineEdit
            || inlineEdit_.spanEdit))
        {
            FinishInlineObjectEdit();
        }
        if (!enabled && tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }
        wysiwygEnabled_ = enabled;
        if (previewCard_ && previewCard_->IsVisible()) BuildPreview(true);
        if (wysiwygMenuItem_)
        {
            wysiwygMenuItem_->checked = enabled;
        }
        if (enabled)
        {
            TextDocument* document = ActiveDocument();
            if (document != nullptr && document->language == TextLanguage::MARKDOWN
                && document->viewMode != 2)
            {
                SetViewMode(2);
            }
        }
    }

    void App::ApplyViewMode()
    {
        const TextDocument* document = ActiveDocument();
        const bool isMarkdown = document != nullptr && document->language == TextLanguage::MARKDOWN;
        const int mode = isMarkdown ? document->viewMode : 0;

        // 0 = 仅编辑；1 = 左编辑 / 右预览；2 = 仅预览
        // 纯文本始终显示编辑器中的原始内容，不启用预览，也不存在预览刷新。
        const bool showEditor = !isMarkdown || mode != 2;
        const bool showPreview = isMarkdown && mode != 0;
        const bool previewWasVisible = previewCard_ && previewCard_->IsVisible();

        if (editorPane_)
        {
            editorPane_->SetVisible(showEditor);
        }
        if (editor_ && editor_->GetView())
        {
            editor_->GetView()->SetVisible(showEditor);
        }
        if (previewCard_)
        {
            previewCard_->SetVisible(showPreview);
        }
        if (splitDivider_)
        {
            sourceCaption_->SetVisible(mode == 1);
            previewCaption_->SetVisible(mode == 1);
            splitDivider_->SetVisible(showPreview && mode == 1);
        }
        if (mode == 1)
        {
            ApplySplitRatio();
        }
        else
        {
            // 单栏模式下让可见区域独占剩余宽度：清除分屏显式宽度并恢复权重占满，
            // 避免沿用分屏比例留下空白
            if (editorPane_)
            {
                editorPane_->SetWidth(0.0f);
            }
            if (previewCard_)
            {
                previewCard_->SetWidth(0.0f);
            }
            editorPane_->SetHorizontalStretchWeight(1.0f);
            previewCard_->SetHorizontalStretchWeight(1.0f);
            workspace_->InvalidateLayout();
        }
        if (showPreview)
        {
            // 视图切换后面板可见性与宽度都会变化：等布局完成后按实际宽度更新
            // 分屏比例（首次进入时尚无有效宽度）与预览内容两侧留白
            previewLayoutPending_ = true;
        }

        if (showPreview && previewCard_ && previewCard_->IsVisible())
        {
            if (!previewWasVisible)
            {
                pendingPreviewRatio_ = -1.0f;
                if (mode == 2 && editor_ && editor_->GetMaxTopVisibleLine() > 0)
                {
                    pendingPreviewRatio_ = std::clamp(
                        static_cast<float>(editor_->GetTopVisibleLine())
                            / static_cast<float>(editor_->GetMaxTopVisibleLine()),
                        0.0f, 1.0f);
                }
            }
            else if (mode == 2)
            {
                // 分屏 -> 仅预览：保留当前预览位置，重建后按顶部行锚点恢复，避免回到顶部。
                pendingPreviewRatio_ = -1.0f;
            }
            else if (mode == 1 && editor_ && previewEdit_
                && previewEdit_->GetMaxScrollOffsetY() > 0.0f)
            {
                // 仅预览 -> 分屏：编辑区先对齐到当前预览进度，避免重建后把预览拉回编辑区位置。
                const float ratio = std::clamp(
                    previewEdit_->GetScrollOffsetY() / previewEdit_->GetMaxScrollOffsetY(),
                    0.0f, 1.0f);
                editor_->SetTopVisibleLine(static_cast<int>(std::lround(
                    scrollSync::offsetFromRatio(ratio,
                        static_cast<float>(editor_->GetMaxTopVisibleLine())))));
            }
            // SetVisible 后布局尚未 Arrange，此时立即 BuildPreview 会拿到无效宽度，
            // 只能走 460px 回退值，表现为首次进入分屏/预览时提前换行。
            // 延时到布局完成后再重建，切标签再切回时结果与此一致。
            previewNeedsRefresh_ = true;
            if (editor_)
            {
                editor_->ArmContentTimer(120);
            }
        }

        // 模式/标签切换后旧进度不再可信，预览重建时会按编辑区重新对齐并刷新。
        ResetSplitScrollSync();
        RefreshSidebar();
        UpdateEditorScrollBar();
        UpdateViewModeToggle();
    }

    void App::OnPreviewClicked(int previewPos)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || previewEdit_ == nullptr || previewCard_ == nullptr
            || !previewCard_->IsVisible())
        {
            return;
        }

        // 由字符位置换算到被点击的渲染行
        int previewLine = 0;
        int lineStart = 0;
        int offset = 0;
        for (std::size_t i = 0; i < previewPlainLines_.size(); ++i)
        {
            const int length = static_cast<int>(previewPlainLines_[i].size());
            previewLine = static_cast<int>(i);
            lineStart = offset;
            if (previewPos <= offset + length)
            {
                break;
            }
            offset += length + 1;   // 行间换行符
        }
        const int caretColumn = previewPos - lineStart;
        const auto clickedPreview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
        const int glyph = clickedPreview ? clickedPreview->ClickedGlyph() : -1;
        const int column = glyph >= lineStart ? glyph - lineStart : caretColumn;

        if (document->language == TextLanguage::MARKDOWN)
        {
            if (inlineEdit_.active && editor_)
            {
                if (inlineEdit_.blockEdit)
                {
                    // 所见即所得块编辑：点击卡片外先写回草稿并立即重渲染预览。
                    FinishInlineObjectEdit();
                    return;
                }
                if (inlineEdit_.lineEdit || inlineEdit_.spanEdit)
                {
                    // 行内文本编辑：点击其他位置时提交当前内容并退出。
                    FinishInlineObjectEdit();
                    return;
                }
                // 内联编辑期间点击卡片外：点中另一个公式 / 图表则切换对象，否则提交并退出。
                bool targetIsMermaid = false;
                bool hasTarget = false;
                MarkdownMermaidRange targetMermaid;
                MarkdownMathRange targetMath;
                const auto mermaidIt = previewMermaidRanges_.find(previewLine);
                if (mermaidIt != previewMermaidRanges_.end())
                {
                    if (findMermaidBlockAt(editor_->GetText(), mermaidIt->second.sourceStart,
                            targetMermaid))
                    {
                        targetIsMermaid = true;
                        hasTarget = true;
                    }
                }
                else
                {
                    const auto mathIt = previewMathRanges_.find(previewLine);
                    if (mathIt != previewMathRanges_.end())
                    {
                        for (const PreviewMathRange& span : mathIt->second)
                        {
                            if (!span.display && (column < span.runStart
                                || column >= span.runStart + span.runLength))
                            {
                                continue;
                            }
                            targetMath.start = span.sourceStart;
                            targetMath.end = span.sourceEnd;
                            targetMath.contentStart = span.contentStart;
                            targetMath.contentEnd = span.contentEnd;
                            targetMath.display = span.display;
                            targetMath.multiline = span.multiline;
                            hasTarget = true;
                            break;
                        }
                    }
                }
                if (!hasTarget)
                {
                    FinishInlineObjectEdit();
                    return;   // 点击超出对象范围：退出编辑，仅展示渲染结果
                }
                const bool sameTarget = targetIsMermaid
                    ? (inlineEdit_.kind == MarkdownObjectKind::MERMAID
                        && inlineEdit_.sourceStart == targetMermaid.start
                        && inlineEdit_.sourceEnd == targetMermaid.end)
                    : (inlineEdit_.kind != MarkdownObjectKind::MERMAID
                        && inlineEdit_.sourceStart == targetMath.start
                        && inlineEdit_.sourceEnd == targetMath.end);
                if (sameTarget)
                {
                    // 点击当前对象自身：保持编辑，稍后把焦点交还源码框。
                    PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
                    return;
                }
                const std::size_t oldStart = inlineEdit_.sourceStart;
                const std::size_t oldEnd = inlineEdit_.sourceEnd;
                const std::ptrdiff_t delta = FinishInlineObjectEdit();
                auto adjustOffset = [&](std::size_t& value)
                {
                    if (value != std::string::npos && oldStart != std::string::npos
                        && oldEnd != std::string::npos && value >= oldEnd)
                    {
                        value = static_cast<std::size_t>(
                            static_cast<std::ptrdiff_t>(value) + delta);
                    }
                };
                if (targetIsMermaid)
                {
                    adjustOffset(targetMermaid.start);
                    adjustOffset(targetMermaid.end);
                    adjustOffset(targetMermaid.contentStart);
                    adjustOffset(targetMermaid.contentEnd);
                    StartInlineMermaidEdit(targetMermaid);
                }
                else
                {
                    adjustOffset(targetMath.start);
                    adjustOffset(targetMath.end);
                    adjustOffset(targetMath.contentStart);
                    adjustOffset(targetMath.contentEnd);
                    StartInlineMathEdit(targetMath);
                }
                return;
            }

            // 点击链接：所见即所得编辑态下普通点击改为切换该链接区域为源码编辑，
            // Ctrl+点击（或关闭所见即所得时）才用系统默认程序打开 http / https / mailto 链接。
            const bool openLinks = !wysiwygEnabled_
                || (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const auto linkIt = previewLinks_.find(previewLine);
            if (linkIt != previewLinks_.end())
            {
                for (const PreviewLinkRange& link : linkIt->second)
                {
                    if (column < link.runStart || column >= link.runStart + link.runLength)
                    {
                        continue;
                    }
                    if (!openLinks)
                    {
                        break;   // 交给下方行内片段编辑：仅把被点击的链接切换为源码
                    }
                    const std::size_t colon = link.url.find(L':');
                    std::wstring scheme = colon == std::wstring::npos
                        ? std::wstring{} : link.url.substr(0, colon);
                    for (wchar_t& ch : scheme)
                    {
                        if (ch >= L'A' && ch <= L'Z')
                        {
                            ch = static_cast<wchar_t>(ch - L'A' + L'a');
                        }
                    }
                    if (scheme == L"http" || scheme == L"https" || scheme == L"mailto")
                    {
                        const INT_PTR result = reinterpret_cast<INT_PTR>(ShellExecuteW(
                            nullptr, L"open", link.url.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
                        if (result <= 32)
                        {
                            ShowMessage(L"打开链接", L"无法打开链接：" + link.url);
                        }
                    }
                    else
                    {
                        ShowMessage(L"打开链接", L"仅支持在预览中打开 http / https / mailto 链接。");
                    }
                    return;
                }
            }

            // 点击折叠块标题 / 三角箭头：切换该 <details> 内容展开与折叠（不修改源码）。
            const auto detailsIt = previewDetailsMarkers_.find(previewLine);
            if (detailsIt != previewDetailsMarkers_.end())
            {
                const std::size_t detailsOffset = detailsIt->second;
                const float scrollBefore = previewEdit_->GetScrollOffsetY();
                const bool collapsed = collapsedDetailsOffsets_.erase(detailsOffset) == 0;
                if (collapsed)
                {
                    collapsedDetailsOffsets_.insert(detailsOffset);
                }
                BuildPreview(false);
                previewEdit_->SnapScrollOffsetY(std::min(scrollBefore,
                    previewEdit_->GetMaxScrollOffsetY()));
                return;
            }

            // 点击 Mermaid 图表 / 数学公式：打开实时编辑器修改对应源码。
            if (editor_)
            {
                const auto mermaidIt = previewMermaidRanges_.find(previewLine);
                if (mermaidIt != previewMermaidRanges_.end())
                {
                    MarkdownMermaidRange range;
                    if (findMermaidBlockAt(editor_->GetText(), mermaidIt->second.sourceStart, range))
                    {
                        OpenMermaidEditorForRange(range);
                    }
                    return;
                }
                const auto mathIt = previewMathRanges_.find(previewLine);
                if (mathIt != previewMathRanges_.end())
                {
                    for (const PreviewMathRange& span : mathIt->second)
                    {
                        if (!span.display && (column < span.runStart
                            || column >= span.runStart + span.runLength))
                        {
                            continue;
                        }
                        MarkdownMathRange range;
                        range.start = span.sourceStart;
                        range.end = span.sourceEnd;
                        range.contentStart = span.contentStart;
                        range.contentEnd = span.contentEnd;
                        range.display = span.display;
                        range.multiline = span.multiline;
                        OpenMathEditorForRange(range);
                        return;
                    }
                }
            }

            // 点击任务列表复选框：把 [ ] / [x] 切换写回源码（单步撤销），重渲染预览。
            const auto marker = previewTaskMarkers_.find(previewLine);
            if (marker != previewTaskMarkers_.end() && editor_ != nullptr)
            {
                const PreviewTaskMarker& task = marker->second;
                if (column >= task.runStart && column < task.runStart + task.runLength
                    && task.sourceOffset != std::string::npos)
                {
                    std::string text = editor_->GetText();
                    if (toggleTaskMarkerAt(text, task.sourceOffset))
                    {
                        const std::string replacement(1, text[task.sourceOffset]);
                        const float previewOffset = previewEdit_->GetScrollOffsetY();
                        editor_->ReplaceTextRange(task.sourceOffset, task.sourceOffset + 1,
                            replacement);
                        document->text = editor_->GetText();
                        document->dirty = true;
                        BuildPreview(false);
                        previewEdit_->SnapScrollOffsetY(previewOffset);
                        RefreshTabStrip();
                        UpdateWindowTitle();
                        UpdateStatus();
                        return;
                    }
                }
            }

            // 所见即所得模式：仅把点击处的行内片段切换为源码编辑（其余内容保持 Markdown 渲染）；
            // 图片等无逐字源码映射的特殊行以及代码块继续走既有整体编辑路径。
            if (wysiwygEnabled_ && editor_ != nullptr && previewEdit_ != nullptr)
            {
                const std::string markdown = editor_->GetText();
                const std::vector<ZufyUI::TextRun>& runs =
                    previewEdit_->GetRichLineRuns(previewLine);
                int start = 0;
                bool mappedLine = false;
                for (const auto& run : runs)
                {
                    const int length = static_cast<int>(run.text.size());
                    if (run.sourceStart < run.sourceEnd && run.sourceEnd <= markdown.size())
                    {
                        mappedLine = true;
                        if (glyph >= 0 && column >= start && column < start + length)
                        {
                            std::size_t caret = std::string::npos;
                            MarkdownInlineEditSpan span;
                            if (run.footnoteRef)
                            {
                                span = findMarkdownInlineEditSpanAt(markdown, run.sourceStart);
                                caret = span.contentStart;
                            }
                            else
                            {
                                span = resolveMarkdownInlineEdit(markdown, run.sourceStart,
                                    run.sourceEnd, run.text, column - start,
                                    std::clamp(caretColumn - start, 0, length), caret);
                            }
                            if (span.valid)
                                StartInlineSpanEdit(markdown, span, caret, previewLine);
                            return;
                        }
                    }
                    start += length;
                }
                // 行尾空白、装饰条及生成的标签不能触发邻近模块或整行源码。
                if (mappedLine) return;

                const auto anchorIt = previewLineSourceOffsets_.find(previewLine);
                if (anchorIt != previewLineSourceOffsets_.end()
                    && anchorIt->second != std::string::npos)
                {
                    const auto at = anchorIt->second;
                    if (at <= markdown.size() && (!at || markdown[at - 1] == '\n')
                        && (at == markdown.size() || markdown[at] == '\n' || markdown[at] == '\r'))
                    {
                        StartInlineLineEdit(at, previewLine);
                        return;
                    }
                    if (anchorIt->second < markdown.size())
                    {
                        const MarkdownEditBlock block = findEditableMarkdownBlockAt(markdown,
                            anchorIt->second);
                        if (block.valid)
                        {
                            if (block.kind == MarkdownEditBlockKind::CODE)
                            {
                                StartInlineBlockEdit(block.start, block.end,
                                    EditableBlockCardLabel(block.kind));
                            }
                            else if (markdown.compare(anchorIt->second, 2, "![") == 0
                                || (anchorIt->second >= 2 && markdown.compare(anchorIt->second - 2, 2, "![") == 0))
                            {
                                StartInlineLineEdit(anchorIt->second, previewLine);
                            }
                            return;
                        }
                    }
                }
            }

            // 点击非可编辑区域（空白行 / 生成行）不启动编辑。
            return;
        }

        if (document->language != TextLanguage::PLAIN_TEXT)
        {
            return;
        }
        BeginTxtSourceEditing(previewLine);
    }

    void App::TogglePreviewCodeFold(int blockId)
    {
        if (blockId < 0 || !previewEdit_)
        {
            return;
        }
        const float scrollBefore = previewEdit_->GetScrollOffsetY();
        if (!expandedCodeBlocks_.insert(blockId).second)
        {
            expandedCodeBlocks_.erase(blockId);
        }
        BuildPreview(false);
        previewEdit_->SnapScrollOffsetY(std::min(scrollBefore,
            previewEdit_->GetMaxScrollOffsetY()));
    }

    void App::OnPreviewTableAppend(int tableId, int axis)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN
            || editor_ == nullptr || tableId < 0
            || tableId >= static_cast<int>(previewTables_.size()))
        {
            return;
        }
        if (const TableEditPermission permission = CheckTableCellEditPermission(*document);
            permission != TableEditPermission::PERMITTED)
        {
            ShowStatusFeedback(TableEditPermissionMessage(permission), true);
            return;
        }
        const PreviewTableGrid& preview = previewTables_[static_cast<std::size_t>(tableId)];
        if (preview.sourceStart == std::string::npos
            || preview.sourceEnd <= preview.sourceStart)
        {
            return;
        }

        // 表格位置必须与最近一次预览一致；源码已变化时等待下一次预览刷新，
        // 避免把内容写到错误位置。
        const std::string text = editor_->GetText();
        ParsedTable table;
        if (!parseMarkdownTableAt(text, preview.sourceStart + 1, table)
            || table.start != preview.sourceStart
            || table.end != preview.sourceEnd)
        {
            return;
        }

        TableGrid grid = buildTableGrid(table);
        if (axis == 1)
        {
            // 新列沿用最后一列的对齐方式，分隔行格式与现有列保持一致
            const TableAlignment inherited = grid.alignments.empty()
                ? TableAlignment::DEFAULT
                : grid.alignments.back();
            insertTableGridColumn(grid, grid.columns);
            if (!grid.alignments.empty())
            {
                grid.alignments.back() = inherited;
            }
        }
        else
        {
            insertTableGridRow(grid, static_cast<int>(grid.cells.size()));
        }

        const std::string rebuilt = serializeTableGrid(grid, table.eol);
        const float previewOffset = previewEdit_ ? previewEdit_->GetScrollOffsetY() : 0.0f;
        editor_->ReplaceTextRange(table.start, table.end, rebuilt);
        document->text = editor_->GetText();
        document->dirty = true;
        document->editedInSession = true;
        BuildPreview(false);
        if (previewEdit_)
        {
            // 表格在预览内操作：重建后保持预览当前位置，不跟随编辑区跳回顶部。
            previewEdit_->SnapScrollOffsetY(previewOffset);
        }
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
    }

    std::shared_ptr<ZufyUI::Menu> App::BuildPreviewTableMenu()
    {
        if (!previewEdit_)
        {
            return nullptr;
        }
        const ZufyUI::TextEdit::TableSelection selection = previewEdit_->GetTableSelection();
        const ZufyUI::TableSelectionHit hit = previewEdit_->GetContextTableHit();
        auto menu = std::make_shared<ZufyUI::Menu>();
        bool hasItem = false;
        const auto addItem = [&](const std::wstring& text, bool enabled, bool danger,
            std::function<void()> action)
        {
            auto item = ZufyUI::Menu::MakeItem(text, std::move(action));
            item->enabled = enabled;
            item->danger = danger;
            menu->items.push_back(std::move(item));
        };
        if (previewEdit_->HasSelection())
        {
            menu->AddItem(L"复制选中代码", [this]() { previewEdit_->Copy(); });
            hasItem = true;
        }
        const int tableCount = static_cast<int>(previewTables_.size());
        const bool contextValid = hit.tableId >= 0 && hit.tableId < tableCount;
        const bool selectionValid = !selection.Empty() && selection.tableId >= 0
            && selection.tableId < tableCount;
        if (contextValid || selectionValid)
        {
            const int tableId = contextValid ? hit.tableId : selection.tableId;
            const bool selectionOnTable = selection.tableId == tableId;
            // 插入位置优先取右键命中的单元格；多选时按当前轴选区边界插入，保证任意行列之间都可操作。
            int rowFirst = contextValid ? hit.row : 1;
            int rowLast = rowFirst;
            int columnFirst = contextValid ? hit.column : 0;
            int columnLast = columnFirst;
            if (selectionOnTable && selection.HasRows())
            {
                rowFirst = selection.firstRow;
                rowLast = selection.lastRow;
            }
            if (selectionOnTable && selection.HasColumns())
            {
                columnFirst = selection.firstColumn;
                columnLast = selection.lastColumn;
            }
            if (hasItem)
            {
                menu->AddSeparator();
            }
            addItem(L"在上方插入行", true, false, [this, tableId, rowFirst]()
            {
                OnPreviewTableInsertRow(tableId, rowFirst, false);
            });
            addItem(L"在下方插入行", true, false, [this, tableId, rowLast]()
            {
                OnPreviewTableInsertRow(tableId, rowLast, true);
            });
            addItem(L"在左侧插入列", true, false, [this, tableId, columnFirst]()
            {
                OnPreviewTableInsertColumn(tableId, columnFirst, false);
            });
            addItem(L"在右侧插入列", true, false, [this, tableId, columnLast]()
            {
                OnPreviewTableInsertColumn(tableId, columnLast, true);
            });
            menu->AddSeparator();
            const bool hasRows = selectionOnTable && selection.HasRows();
            const bool hasColumns = selectionOnTable && selection.HasColumns();
            addItem(L"删除选中行", hasRows, hasRows, [this]()
            {
                DeletePreviewTableSelection(true, false);
            });
            addItem(L"删除选中列", hasColumns, hasColumns, [this]()
            {
                DeletePreviewTableSelection(false, true);
            });
            hasItem = true;
        }
        return hasItem ? menu : nullptr;
    }

    void App::OnPreviewTableInsertRow(int tableId, int row, bool below)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN
            || editor_ == nullptr || previewEdit_ == nullptr || tableId < 0
            || tableId >= static_cast<int>(previewTables_.size()))
        {
            return;
        }
        if (const TableEditPermission permission = CheckTableCellEditPermission(*document);
            permission != TableEditPermission::PERMITTED)
        {
            ShowStatusFeedback(TableEditPermissionMessage(permission), true);
            return;
        }
        const PreviewTableGrid& preview = previewTables_[static_cast<std::size_t>(tableId)];
        if (preview.sourceStart == std::string::npos
            || preview.sourceEnd <= preview.sourceStart)
        {
            return;
        }
        const std::string text = editor_->GetText();
        ParsedTable table;
        if (!parseMarkdownTableAt(text, preview.sourceStart + 1, table)
            || table.start != preview.sourceStart
            || table.end != preview.sourceEnd)
        {
            return;
        }

        TableGrid grid = buildTableGrid(table);
        const int insertIndex = below ? row + 1 : row;
        insertTableGridRow(grid, insertIndex);
        const std::string rebuilt = serializeTableGrid(grid, table.eol);
        const float previewOffset = previewEdit_->GetScrollOffsetY();
        editor_->ReplaceTextRange(table.start, table.end, rebuilt);
        document->text = editor_->GetText();
        document->dirty = true;
        document->editedInSession = true;
        previewEdit_->ClearTableSelection();
        BuildPreview(false);
        previewEdit_->SnapScrollOffsetY(previewOffset);
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
    }

    void App::OnPreviewTableInsertColumn(int tableId, int column, bool right)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN
            || editor_ == nullptr || previewEdit_ == nullptr || tableId < 0
            || tableId >= static_cast<int>(previewTables_.size()))
        {
            return;
        }
        if (const TableEditPermission permission = CheckTableCellEditPermission(*document);
            permission != TableEditPermission::PERMITTED)
        {
            ShowStatusFeedback(TableEditPermissionMessage(permission), true);
            return;
        }
        const PreviewTableGrid& preview = previewTables_[static_cast<std::size_t>(tableId)];
        if (preview.sourceStart == std::string::npos
            || preview.sourceEnd <= preview.sourceStart)
        {
            return;
        }
        const std::string text = editor_->GetText();
        ParsedTable table;
        if (!parseMarkdownTableAt(text, preview.sourceStart + 1, table)
            || table.start != preview.sourceStart
            || table.end != preview.sourceEnd)
        {
            return;
        }

        TableGrid grid = buildTableGrid(table);
        if (grid.columns <= 0)
        {
            return;
        }
        // 新列沿用所点击列的对齐方式，避免分隔行退化为默认格式。
        const int reference = std::clamp(column, 0, grid.columns - 1);
        const TableAlignment inherited = grid.alignments.empty()
            ? TableAlignment::DEFAULT
            : grid.alignments[static_cast<std::size_t>(reference)];
        const int insertIndex = right ? column + 1 : column;
        insertTableGridColumn(grid, insertIndex);
        if (insertIndex >= 0 && insertIndex < static_cast<int>(grid.alignments.size()))
        {
            grid.alignments[static_cast<std::size_t>(insertIndex)] = inherited;
        }

        const std::string rebuilt = serializeTableGrid(grid, table.eol);
        const float previewOffset = previewEdit_->GetScrollOffsetY();
        editor_->ReplaceTextRange(table.start, table.end, rebuilt);
        document->text = editor_->GetText();
        document->dirty = true;
        document->editedInSession = true;
        previewEdit_->ClearTableSelection();
        BuildPreview(false);
        previewEdit_->SnapScrollOffsetY(previewOffset);
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
    }

    void App::OnPreviewTableDelete()
    {
        if (!previewEdit_)
        {
            return;
        }
        const ZufyUI::TextEdit::TableSelection selection = previewEdit_->GetTableSelection();
        if (selection.Empty())
        {
            ShowMessage(L"删除表格行列", L"请先在预览中右键点击要删除的行或列，再执行删除。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        DeletePreviewTableSelection(selection.HasRows(), selection.HasColumns());
    }

    void App::DeletePreviewTableSelection(bool rows, bool columns)
    {
        if ((!rows && !columns) || previewEdit_ == nullptr)
        {
            return;
        }
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN
            || editor_ == nullptr)
        {
            return;
        }
        if (const TableEditPermission permission = CheckTableCellEditPermission(*document);
            permission != TableEditPermission::PERMITTED)
        {
            ShowStatusFeedback(TableEditPermissionMessage(permission), true);
            return;
        }

        const ZufyUI::TextEdit::TableSelection selection = previewEdit_->GetTableSelection();
        if (selection.Empty())
        {
            ShowMessage(L"删除表格行列", L"请先在预览中右键点击要删除的行或列，再执行删除。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        if (selection.tableId < 0
            || selection.tableId >= static_cast<int>(previewTables_.size()))
        {
            return;
        }
        const PreviewTableGrid& preview = previewTables_[static_cast<std::size_t>(selection.tableId)];
        if (preview.sourceStart == std::string::npos || preview.sourceEnd <= preview.sourceStart)
        {
            return;
        }

        const bool wantsRows = rows && selection.HasRows();
        const bool wantsColumns = columns && selection.HasColumns();
        if (!wantsRows && !wantsColumns)
        {
            const std::wstring title = rows ? L"删除选中行" : L"删除选中列";
            const std::wstring content = rows
                ? L"请先右键点击数据行选中要删除的行（表头行不可删除）。"
                : L"请先右键点击表头选中要删除的列。";
            ShowMessage(title, content, ZufyUI::MessageBox::Icon::Info);
            return;
        }

        // 行只允许删除数据行；列始终保留至少一列。
        const int headerRows = std::max(1, preview.headerRows);
        int firstRow = -1;
        int lastRow = -1;
        int rowCount = 0;
        if (wantsRows)
        {
            firstRow = std::max(selection.firstRow, headerRows);
            lastRow = std::min(selection.lastRow, preview.rowCount - 1);
            rowCount = lastRow >= firstRow ? lastRow - firstRow + 1 : 0;
        }
        int firstColumn = -1;
        int lastColumn = -1;
        int columnCount = 0;
        if (wantsColumns)
        {
            firstColumn = std::max(0, selection.firstColumn);
            lastColumn = std::min(selection.lastColumn, preview.columnCount - 1);
            columnCount = lastColumn >= firstColumn ? lastColumn - firstColumn + 1 : 0;
        }
        if (wantsRows && rowCount <= 0)
        {
            ShowMessage(L"删除选中行", L"表头行不可删除，请先选中要删除的数据行。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        if (wantsColumns && columnCount <= 0)
        {
            ShowMessage(L"删除选中列", L"请先右键点击表头选中要删除的列。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        if (wantsColumns && columnCount >= preview.columnCount)
        {
            ShowMessage(L"删除选中列", L"表格至少保留一列，无法删除全部列。\n请先取消部分列的选择。",
                ZufyUI::MessageBox::Icon::Warning);
            return;
        }

        const auto rangeText = [](int first, int last) -> std::wstring
        {
            return first == last
                ? L"第 " + std::to_wstring(first) + L" 行"
                : L"第 " + std::to_wstring(first) + L"\u2013" + std::to_wstring(last) + L" 行";
        };
        const auto columnRangeText = [](int first, int last) -> std::wstring
        {
            return first == last
                ? L"第 " + std::to_wstring(first) + L" 列"
                : L"第 " + std::to_wstring(first) + L"\u2013" + std::to_wstring(last) + L" 列";
        };

        std::wstring title;
        std::wstring detail;
        std::wstring confirmLabel;
        if (wantsRows && wantsColumns)
        {
            title = L"删除选中行列";
            confirmLabel = L"删除所选";
            detail = L"将同时删除选中的 " + std::to_wstring(rowCount) + L" 行数据（"
                + rangeText(firstRow - headerRows + 1, lastRow - headerRows + 1)
                + L"）和 " + std::to_wstring(columnCount) + L" 列（"
                + columnRangeText(firstColumn + 1, lastColumn + 1) + L"）。";
        }
        else if (wantsRows)
        {
            title = L"删除选中行";
            confirmLabel = L"删除 " + std::to_wstring(rowCount) + L" 行";
            detail = L"将删除选中的 " + std::to_wstring(rowCount) + L" 行数据（"
                + rangeText(firstRow - headerRows + 1, lastRow - headerRows + 1) + L"）。";
        }
        else
        {
            title = L"删除选中列";
            confirmLabel = L"删除 " + std::to_wstring(columnCount) + L" 列";
            detail = L"将删除选中的 " + std::to_wstring(columnCount) + L" 列（"
                + columnRangeText(firstColumn + 1, lastColumn + 1) + L"）。";
        }

        CalmMessageOptions options;
        options.title = title;
        options.content = detail + L"\n\n删除后可通过 Ctrl+Z 撤销，是否继续？";
        options.kind = MessageKind::Warning;
        options.buttons = ZufyUI::FastButton::Yes | ZufyUI::FastButton::No;
        options.primaryLabel = confirmLabel;
        options.secondaryLabel = L"取消";
        options.dangerLabel = confirmLabel;
        const ZufyUI::FastButton answer = ShowCalmMessageBox(window_, options);
        if (!ZufyUI::HasFlag(answer, ZufyUI::FastButton::Yes))
        {
            return;
        }

        // 预览位置必须与源码一致，避免源码已变化时删错区域。
        const std::string text = editor_->GetText();
        ParsedTable table;
        if (!parseMarkdownTableAt(text, preview.sourceStart + 1, table)
            || table.start != preview.sourceStart
            || table.end != preview.sourceEnd)
        {
            ShowMessage(title, L"表格内容已变化，请重试。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        TableGrid grid = buildTableGrid(table);
        if (!eraseTableGridSelection(grid,
            wantsRows ? firstRow : -1, wantsRows ? lastRow : -1,
            wantsColumns ? firstColumn : -1, wantsColumns ? lastColumn : -1))
        {
            const std::wstring failure = wantsRows && wantsColumns
                ? L"所选行和列无法删除。"
                : (wantsRows ? L"所选行无法删除。" : L"所选列无法删除。");
            ShowMessage(title, failure, ZufyUI::MessageBox::Icon::Warning);
            return;
        }

        const std::string rebuilt = serializeTableGrid(grid, table.eol);
        const float previewOffset = previewEdit_->GetScrollOffsetY();
        editor_->ReplaceTextRange(table.start, table.end, rebuilt);
        document->text = editor_->GetText();
        document->dirty = true;
        document->editedInSession = true;
        previewEdit_->ClearTableSelection();
        BuildPreview(false);
        // 删除行列后保持预览滚动位置；分屏同步不应把预览拉回编辑区顶部。
        previewEdit_->SnapScrollOffsetY(previewOffset);
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
    }

    TableEditPermission App::CheckTableCellEditPermission(const TextDocument& document) const
    {
        TableEditContext context;
        context.markdownDocument = document.language == TextLanguage::MARKDOWN;
        context.documentLocked = false;
        if (!document.path.empty())
        {
            context.hasFilePath = true;
            const DWORD attributes = GetFileAttributesW(document.path.c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES)
            {
                if ((attributes & FILE_ATTRIBUTE_READONLY) != 0)
                {
                    context.fileReadOnly = true;
                    context.fileWritable = false;
                }
                else
                {
                    HANDLE handle = CreateFileW(document.path.c_str(), GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (handle == INVALID_HANDLE_VALUE)
                    {
                        context.fileWritable = false;
                    }
                    else
                    {
                        CloseHandle(handle);
                    }
                }
            }
        }
        return evaluateTableEditPermission(context);
    }

    void App::OnPreviewTableCellClicked(int tableId, int row, int column)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || editor_ == nullptr || previewEdit_ == nullptr)
        {
            return;
        }
        if (inlineEdit_.active)
        {
            FinishInlineObjectEdit();
        }
        if (tableCellEdit_.active && !FinishTableCellEdit(false))
        {
            return;
        }
        const TableEditPermission permission = CheckTableCellEditPermission(*document);
        if (permission != TableEditPermission::PERMITTED)
        {
            ShowStatusFeedback(TableEditPermissionMessage(permission), true);
            return;
        }
        StartTableCellEdit(tableId, row, column);
    }

    void App::NavigateTableCell(int dx, int dy)
    {
        const auto state = tableCellEdit_;
        if (!state.active || state.tableId < 0
            || state.tableId >= static_cast<int>(previewTables_.size())) return;
        const auto& table = previewTables_[state.tableId];
        const int cols = table.columnCount;
        if (state.column < 0 || state.column >= cols || state.row < 0 || state.row >= table.rowCount
            || table.cells.size() < static_cast<std::size_t>(cols * table.rowCount)) return;
        const auto& current = table.cells[state.row * cols + state.column];
        const int row = state.row + (dy > 0 ? current.vspan : dy);
        const int col = state.column + (dx > 0 ? current.hspan : dx);
        if (row < 0 || col < 0 || col >= cols) return;
        if (row >= table.rowCount)
        {
            // 提交会重新排版整张表，必须使用新表尾定位后面的正文。
            if (!FinishTableCellEdit(false) || !ActiveDocument()
                || state.tableId >= static_cast<int>(previewTables_.size())) return;
            const auto& updated = previewTables_[state.tableId];
            const auto& source = ActiveDocument()->text;
            if (updated.sourceStart != state.tableStart || updated.sourceEnd > source.size()) return;
            const auto newline = source.find('\n', updated.sourceEnd);
            const auto next = newline == std::string::npos ? source.size() : newline + 1;
            const auto content = source.find_first_not_of(" \t\r\n", next);
            const auto start = content == std::string::npos ? next : source.rfind('\n', content) + 1;
            ResumeMarkdownLine(start, false);
            if (inlineEdit_.active) return;
            for (int i = 0; i < static_cast<int>(previewTables_.size()); ++i)
                if (previewTables_[i].sourceStart == start)
                {
                    StartTableCellEdit(i, 0, 0);
                    return;
                }
            const auto block = findEditableMarkdownBlockAt(source, start);
            if (block.valid && block.kind == MarkdownEditBlockKind::CODE)
                StartInlineBlockEdit(block.start, block.end, EditableBlockCardLabel(block.kind));
            else if (next != start) ResumeMarkdownLine(next, false);
            return;
        }
        // 合并单元格只在左上角有编辑入口。
        for (int r = row; r >= 0; --r)
            for (int c = col; c >= 0; --c)
            {
                const auto& cell = table.cells[r * cols + c];
                if (cell.covered || r + cell.vspan <= row || c + cell.hspan <= col) continue;
                if (!FinishTableCellEdit(false)) return;
                StartTableCellEdit(state.tableId, r, c);
                if (dx > 0 && tableCellEdit_.active) tableCellEditor_->SetCursorPosition(0);
                return;
            }
    }

    void App::StartTableCellEdit(int tableId, int row, int column)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN || editor_ == nullptr
            || previewEdit_ == nullptr || tableCellEditor_ == nullptr)
        {
            return;
        }
        if (tableId < 0 || tableId >= static_cast<int>(previewTables_.size()))
        {
            return;
        }
        const PreviewTableGrid& previewTable = previewTables_[static_cast<std::size_t>(tableId)];
        if (previewTable.sourceStart == std::string::npos
            || previewTable.sourceEnd <= previewTable.sourceStart)
        {
            return;
        }
        const std::string markdown = editor_->GetText();
        ParsedTable parsed;
        if (!parseMarkdownTableAt(markdown, previewTable.sourceStart + 1, parsed)
            || parsed.start != previewTable.sourceStart || parsed.end != previewTable.sourceEnd)
        {
            ShowStatusFeedback(L"表格内容已变化，请重新单击单元格编辑。", true);
            return;
        }
        TableGrid grid = buildTableGrid(parsed);
        if (row < 0 || row >= static_cast<int>(grid.cells.size()) || column < 0
            || column >= grid.columns)
        {
            return;
        }
        const TableGridCell& cell = grid.cells[static_cast<std::size_t>(row)]
            [static_cast<std::size_t>(column)];
        if (cell.covered)
        {
            return;
        }
        auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
        if (preview && preview->IsCellEditActive())
        {
            preview->ClearCellEdit();
        }
        tableCellEdit_ = TableCellEditState{};
        tableCellEdit_.active = true;
        tableCellEdit_.tableId = tableId;
        tableCellEdit_.row = row;
        tableCellEdit_.column = column;
        tableCellEdit_.header = row < previewTable.headerRows;
        tableCellEdit_.tableStart = parsed.start;
        tableCellEdit_.tableEnd = parsed.end;
        tableCellEdit_.originalText = cell.text;

        StyleTableCellEditor();
        const std::wstring initial = text::utf8ToWide(cell.text);
        tableCellEditor_->SetPlainText(initial);
        tableCellEditor_->SetCursorPosition(static_cast<int>(initial.size()));
        tableCellEditor_->SetVisible(true);
        if (preview)
        {
            preview->BeginCellEdit(tableId, row, column);
        }
        PostMessageW(window_.GetHwnd(), kFocusTableCellEditorMessage, 0, 0);
    }

    bool App::FinishTableCellEdit(bool cancel)
    {
        if (!tableCellEdit_.active || editor_ == nullptr)
        {
            return false;
        }
        const TableCellEditState state = tableCellEdit_;
        auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
        const std::wstring draftWide = (tableCellEditor_ && !cancel)
            ? tableCellEditor_->GetText() : std::wstring();
        const std::string rawDraft = text::wideToUtf8(draftWide);
        const std::string normalizedDraft = normalizeTableCellText(rawDraft);
        const bool changed = !cancel
            && normalizedDraft != normalizeTableCellText(state.originalText);
        if (!cancel && changed)
        {
            const std::string markdown = editor_->GetText();
            ParsedTable parsed;
            if (state.tableStart == std::string::npos || state.tableEnd > markdown.size()
                || !parseMarkdownTableAt(markdown, state.tableStart + 1, parsed)
                || parsed.start != state.tableStart || parsed.end != state.tableEnd)
            {
                ShowStatusFeedback(L"表格内容已变化，无法提交单元格修改，请重试。", true);
                return false;   // 保留编辑状态与草稿，避免内容丢失
            }
            TableGrid grid = buildTableGrid(parsed);
            if (!updateTableGridCell(grid, state.row, state.column, rawDraft))
            {
                ShowStatusFeedback(L"无法更新该单元格。", true);
                return false;
            }
            const std::string rebuilt = serializeTableGrid(grid, parsed.eol);
            const std::string oldTable = markdown.substr(state.tableStart,
                state.tableEnd - state.tableStart);

            tableCellEdit_ = TableCellEditState{};
            if (tableCellEditor_)
            {
                tableCellEditor_->SetVisible(false);
            }
            if (preview)
            {
                preview->ClearCellEdit();
            }
            if (tableCellEditor_ && window_.GetFocusedElement() == tableCellEditor_.get())
            {
                window_.FocusElement(nullptr);
            }
            if (rebuilt != oldTable)
            {
                const float previewOffset = previewEdit_ ? previewEdit_->GetScrollOffsetY() : 0.0f;
                editor_->ReplaceTextRange(state.tableStart, state.tableEnd, rebuilt);
                TextDocument* document = ActiveDocument();
                if (document != nullptr)
                {
                    document->text = editor_->GetText();
                    document->dirty = true;
                    document->editedInSession = true;
                }
                if (previewEdit_)
                {
                    previewEdit_->ClearTableSelection();
                    BuildPreview(false);
                    previewEdit_->SnapScrollOffsetY(previewOffset);
                }
                RefreshTabStrip();
                UpdateWindowTitle();
                UpdateStatus();
                if (document != nullptr)
                {
                    SaveTableCellEditToDisk(*document);
                }
            }
            else if (previewEdit_)
            {
                previewEdit_->RequestRepaint();
            }
            return true;
        }
        tableCellEdit_ = TableCellEditState{};
        if (tableCellEditor_)
        {
            tableCellEditor_->SetVisible(false);
        }
        if (preview)
        {
            preview->ClearCellEdit();
        }
        if (tableCellEditor_ && window_.GetFocusedElement() == tableCellEditor_.get())
        {
            window_.FocusElement(nullptr);
        }
        if (previewEdit_)
        {
            previewEdit_->RequestRepaint();
        }
        if (cancel)
        {
            ShowStatusFeedback(L"已取消单元格编辑", false, true);
        }
        return true;
    }

    void App::SaveTableCellEditToDisk(TextDocument& document)
    {
        if (document.path.empty())
        {
            document.dirty = true;
            document.editedInSession = true;
            RefreshTabStrip();
            UpdateWindowTitle();
            UpdateStatus();
            ShowStatusFeedback(L"表格已更新（尚未保存到磁盘，请按 Ctrl+S 保存）", false, true);
            return;
        }
        std::string error;
        if (!saveTextFile(std::filesystem::path(document.path), document.text,
                document.encoding, document.eol, error))
        {
            document.dirty = true;
            document.editedInSession = true;
            RefreshTabStrip();
            UpdateWindowTitle();
            UpdateStatus();
            ShowStatusFeedback(L"表格已更新，但保存失败：" + Utf8ToWide(error), true);
            return;
        }
        document.savedText = document.text;
        document.hasSavedText = true;
        document.savedEncoding = document.encoding;
        document.savedEol = document.eol;
        document.dirty = false;
        document.editedInSession = false;
        RefreshDocumentDiskState(document);
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
        ShowStatusFeedback(L"已保存表格修改", false);
    }

    void App::BeginTxtSourceEditing(int previewLine)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::PLAIN_TEXT || !editor_)
        {
            return;
        }

        // 渲染行 → 源码行（BuildPreview 阶段已建立单调映射）
        int sourceLine = 0;
        if (previewLine >= 0 && previewLine < static_cast<int>(previewSourceLines_.size()))
        {
            sourceLine = previewSourceLines_[static_cast<std::size_t>(previewLine)];
        }

        const std::wstring source = text::utf8ToWide(editor_->GetText());
        std::size_t sourceOffset = 0;
        for (int line = 0; line < sourceLine; ++line)
        {
            const std::size_t newline = source.find(L'\n', sourceOffset);
            if (newline == std::wstring::npos)
            {
                sourceOffset = source.size();
                break;
            }
            sourceOffset = newline + 1;
        }

        // 同一区域切换为源码编辑，不产生分栏
        txtEditing_ = true;
        ApplyViewMode();
        const std::size_t byteOffset = text::wideToUtf8(source.substr(0, sourceOffset)).size();
        editor_->SetCursorPosition(byteOffset);
        editor_->FocusEditor();
        editor_->ArmContentTimer(2000);   // 仅点按未输入时给出查看源码的缓冲，输入后按 500ms 回到渲染
    }

    void App::UpdateViewModeToggle()
    {
        if (!viewModeToggle_)
        {
            return;
        }

        const TextDocument* document = ActiveDocument();
        // 「编辑 / 分屏 / 预览」仅对 Markdown 文档显示；其它格式完全隐藏且不占布局空间
        const bool isMarkdown = document != nullptr && document->language == TextLanguage::MARKDOWN;
        if (viewModeToggle_->IsVisible() != isMarkdown)
        {
            viewModeToggle_->SetVisible(isMarkdown);
            if (titleBar_)
            {
                titleBar_->InvalidateLayout();
            }
        }
        viewModeToggle_->SetAvailable(isMarkdown);
        viewModeToggle_->SetMode(isMarkdown && document != nullptr ? document->viewMode : 0);
    }

    void App::ApplyThemeById(const std::string& id, bool save)
    {
        if (!themeSystem_.SetActiveId(id, save))
        {
            return;
        }
        ApplyThemeConfig(themeSystem_.Resolved());
    }

    void App::ApplyThemeConfig(const ThemeConfig& config)
    {
        if (tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }
        ZufyUI::ThemeManager::SetAppTheme(BuildChromeTheme(config));
        SetUiPalette(BuildUiPalette(config));
        window_.SetBorderColor(ToColorRef(
            ZufyUI::ThemeManager::AppTheme().Get(ZufyUI::ThemeRole::Border)));
        ApplyWindowBackdrop();

        if (editor_)
        {
            editor_->ApplyPalette(BuildEditorPalette(config));
        }

        ApplyChromeColors();
        RefreshTabStrip();
        UpdateProblemsPanel();
        if (showSearchResults_ && !globalSearchQuery_.empty())
        {
            RefreshGlobalSearchResults();
        }
        if (previewCard_ && previewCard_->IsVisible())
        {
            // 主题切换直接按新配色重绘，不重播整页渐显，避免闪烁。
            BuildPreview();
        }
        if (viewModeToggle_)
        {
            viewModeToggle_->RequestRepaint();
        }
        UpdateStatus();
    }

    void App::OpenThemeCenter()
    {
        const std::string originalId = themeSystem_.ActiveId();
        const bool originalFollow = themeSystem_.FollowSystem();
        const bool originalHasAccent = themeSystem_.HasAccentOverride();
        const uint32_t originalAccent = themeSystem_.AccentOverride();

        // 柔色强调色按视觉舒适度排列：绿 → 蓝 → 暖沙 → 玫瑰。
        // 以下名称、场景与 SoftAccentRole / SoftAccentSlot 的枚举顺序一一对应。
        const wchar_t* softNames[] = { L"鼠尾草绿", L"雾霾蓝", L"暖沙色", L"灰玫瑰" };
        const wchar_t* softScenarios[] = { L"次要按钮", L"状态标签", L"装饰元素", L"提醒标签" };
        SoftAccentResolved originalSoft[4];
        for (int i = 0; i < 4; ++i)
        {
            originalSoft[i] = themeSystem_.SoftAccent(static_cast<SoftAccentRole>(i));
        }

        ThemeCenterHost host;
        for (const ThemeConfig& theme : themeSystem_.Themes())
        {
            ThemeCenterItem item;
            item.name = Utf8ToWide(theme.name);
            item.dark = theme.dark;
            item.palette = BuildUiPalette(theme);
            host.items.push_back(std::move(item));
        }
        for (int i = 0; i < 4; ++i)
        {
            ThemeCenterSoftAccent option;
            option.slot = static_cast<SoftAccentSlot>(i);
            option.name = softNames[i];
            option.scenario = softScenarios[i];
            option.enabled = originalSoft[i].enabled;
            option.fill = originalSoft[i].fill;
            option.textOnLight = originalSoft[i].textOnLight;
            option.textOnDark = originalSoft[i].textOnDark;
            host.softAccents.push_back(std::move(option));
        }
        host.selected = std::max(0, themeSystem_.IndexOf(originalId));
        host.followSystem = originalFollow;
        host.accent = originalHasAccent ? originalAccent : 0;

        host.onPreview = [this](int index)
        {
            const std::vector<ThemeConfig>& themes = themeSystem_.Themes();
            if (index >= 0 && index < static_cast<int>(themes.size()))
            {
                ApplyThemeById(themes[index].id, false);
            }
        };
        host.onFollowSystem = [this](bool on)
        {
            themeSystem_.SetFollowSystem(on, false);
            if (on)
            {
                ApplyThemeById(themeSystem_.ActiveId(), false);
            }
        };
        host.onAccent = [this](uint32_t rgb)
        {
            if (rgb == 0)
            {
                themeSystem_.ClearAccentOverride(false);
            }
            else
            {
                themeSystem_.SetAccentOverride(rgb, false);
            }
            ApplyThemeConfig(themeSystem_.Resolved());
        };
        host.onSoftAccentToggle = [this](int index, bool enabled)
        {
            if (index >= 0 && index < 4)
            {
                themeSystem_.SetSoftAccentEnabled(static_cast<SoftAccentRole>(index),
                    enabled, false);
                ApplyThemeConfig(themeSystem_.Resolved());
            }
        };
        host.onSoftAccentColor = [this](int index, uint32_t fill)
        {
            if (index >= 0 && index < 4)
            {
                themeSystem_.SetSoftAccentFill(static_cast<SoftAccentRole>(index), fill, false);
                ApplyThemeConfig(themeSystem_.Resolved());
            }
        };
        host.onImport = [this]()
        {
            const std::wstring path = BrowseThemeFile(window_.GetHwnd(), false);
            if (path.empty())
            {
                return;
            }
            std::string importedId;
            std::string error;
            if (themeSystem_.Import(path, importedId, error))
            {
                ApplyThemeById(importedId, true);
                ShowSuccessMessage(L"导入主题", L"主题已导入并应用。");
            }
            else
            {
                ShowMessage(L"导入失败", Utf8ToWide(error), ZufyUI::MessageBox::Icon::Warning);
            }
        };
        host.onExport = [this]()
        {
            const std::wstring path = BrowseThemeFile(window_.GetHwnd(), true);
            if (path.empty())
            {
                return;
            }
            std::string error;
            if (themeSystem_.Export(path, error))
            {
                ShowSuccessMessage(L"导出主题", L"当前主题已导出为 JSON。");
            }
            else
            {
                ShowMessage(L"导出失败", Utf8ToWide(error), ZufyUI::MessageBox::Icon::Warning);
            }
        };
        host.onCommit = [this]()
        {
            themeSystem_.Persist();
        };
        host.onCancel = [this, originalId, originalFollow, originalHasAccent, originalAccent,
            originalSoft]()
        {
            if (originalHasAccent)
            {
                themeSystem_.SetAccentOverride(originalAccent, false);
            }
            else
            {
                themeSystem_.ClearAccentOverride(false);
            }
            for (int i = 0; i < 4; ++i)
            {
                const SoftAccentRole role = static_cast<SoftAccentRole>(i);
                themeSystem_.SetSoftAccentEnabled(role, originalSoft[i].enabled, false);
                themeSystem_.SetSoftAccentFill(role, originalSoft[i].overrideFill, false);
            }
            themeSystem_.SetFollowSystem(originalFollow, false);
            ApplyThemeById(originalId, false);
        };

        ShowThemeCenterDialog(window_, std::move(host));
    }

    void App::ApplyCodeHighlightSettings()
    {
        if (!editor_)
        {
            return;
        }
        if (tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }
        const syntax::SyntaxHighlightSettings& settings = themeSystem_.HighlightSettings();
        const std::string codeFont = fonts::resolveFamilyUtf8(settings.codeFont, fonts::Role::CODE);
        wrap_ = settings.wrapMode != 0;
        editor_->SetCodeHighlightSettings(settings, codeFont);
        if (previewCard_ && previewCard_->IsVisible())
        {
            // 排版切换保持现有渐显进度，仅按新字号/行高重排。
            BuildPreview();
        }
    }

    void App::OpenCodeHighlightSettings()
    {
        CodeHighlightDialogState state;
        state.settings = themeSystem_.HighlightSettings();
        state.themeColors = themeSystem_.Active().syntax;
        const TextLanguage current = editor_ ? editor_->GetLanguage() : TextLanguage::CPP;
        if (syntax::IsCodeLanguage(current))
        {
            state.selectedLanguage = syntax::LanguageId(current);
        }
        if (!ShowCodeHighlightSettingsDialog(window_, state))
        {
            return;
        }
        themeSystem_.SetHighlightSettings(state.settings, true);
        ApplyCodeHighlightSettings();
        if (editor_)
        {
            editor_->FocusEditor();
        }
    }

    void App::ApplyChromeColors()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color transparent = Transparent();
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const ZufyUI::Color hover = theme.Get(ZufyUI::ThemeRole::ControlHover);
        const ZufyUI::Color pressed = theme.Get(ZufyUI::ThemeRole::ControlPressed);
        const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
        const ZufyUI::Color border = theme.Get(ZufyUI::ThemeRole::Border);

        outlineCount_->SetTextColor(secondary);
        sourceCaption_->SetTextColor(GetUiPalette().accentText);
        previewCaption_->SetTextColor(GetUiPalette().accentText);
        for (const auto& rule : statusRules_) rule->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Divider));
        if (toolbarCard_)
        {
            toolbarCard_->SetBackgroundColor(surface);
            toolbarCard_->SetBorderColor(border);
        }

        if (menuBar_)
        {
            menuBar_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
            menuBar_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Backdrop));
            menuBar_->SetHoverColor(hover);
            menuBar_->SetOpenColor(GetUiPalette().selected);
        }
        for (const auto& rule : { toolbarDividerAfterFile_, toolbarDividerAfterHistory_,
            toolbarDividerAfterFormat_, toolbarDividerBeforeLists_, toolbarDividerBeforeInsert_ })
        {
            if (rule) rule->SetBackgroundColor(ZufyUI::Color::Lerp(border, secondary, 0.28f));
        }
        const std::shared_ptr<ZufyUI::Button> iconButtons[] = {
            newTextButton_, newMarkdownButton_, openButton_, saveButton_, diffButton_, undoButton_, redoButton_,
            insertTableButton_, insertCodeBlockButton_, insertMathButton_, insertMermaidButton_,
            headingButton_, boldButton_, italicButton_, strikethroughButton_, linkButton_,
            textColorButton_, orderedButton_, bulletButton_, taskButton_, quoteButton_,
            codeButton_, footnoteButton_, formatButton_, validateButton_,
            recentSidebarToggleButton_, sidebarToggleButton_, settingsButton_
        };
        for (const std::shared_ptr<ZufyUI::Button>& button : iconButtons)
        {
            if (!button)
            {
                continue;
            }
            StyleDisabledButton(*button);
            button->SetIconColor(secondary);
            button->SetTextColor(secondary);
            button->SetColors(transparent, hover, pressed);
        }
        if (settingsButton_)
        {
            settingsButton_->SetIconColor(secondary);
        }
        if (saveButton_)
        {
            saveButton_->SetColors(GetUiPalette().selected, pressed, hover);
            saveButton_->SetIconColor(GetUiPalette().accentText);
        }

        if (editorPane_)
        {
            editorPane_->SetBackgroundColor(UiColor(themeSystem_.Resolved().editorBackground));
            editorPane_->SetBorderColor(border);
        }
        if (previewCard_)
        {
            previewCard_->SetBackgroundColor(surface);
            previewCard_->SetBorderColor(border);
        }
        if (previewEdit_)
        {
            previewEdit_->SetBackgroundColor(surface);
            previewEdit_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
            previewEdit_->SetSelectionColor(theme.Get(ZufyUI::ThemeRole::Selection));
            previewEdit_->SetBorderColor(surface);
            ApplyScrollBarPalette();
        }
        if (outlineSidebar_)
        {
            outlineSidebar_->SetBackgroundColor(surface);
            outlineSidebar_->SetBorderColor(border);
        }
        if (recentSidebar_)
        {
            recentSidebar_->SetBackgroundColor(surface);
            recentSidebar_->SetBorderColor(border);
        }
        // 主题变化后同步侧边栏标签按钮、大纲/函数行与显隐入口的配色。
        StyleSidebarButtons();
        StyleRecentSidebarButtons();
        RefreshSidebar();
        if (problemsCard_)
        {
            problemsCard_->SetBackgroundColor(surface);
            problemsCard_->SetBorderColor(border);
        }
        if (problemsTitle_)
        {
            problemsTitle_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        }
        if (problemsList_)
        {
            problemsList_->SetBackgroundColor(surface);
            problemsList_->SetBorderColor(border);
        }
        if (searchResultsCard_)
        {
            searchResultsCard_->SetBackgroundColor(surface);
            searchResultsCard_->SetBorderColor(border);
        }
        if (searchResultsStats_)
        {
            searchResultsStats_->SetTextColor(secondary);
        }
        if (searchResultsList_)
        {
            searchResultsList_->SetBackgroundColor(surface);
            searchResultsList_->SetBorderColor(border);
        }
        if (statusCard_)
        {
            statusCard_->SetBackgroundColor(surface);
            statusCard_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Divider));
        }
        const std::shared_ptr<ZufyUI::Label> statusLabels[] = {
            statusLanguageLabel_, statusEncodingLabel_, statusEolLabel_,
            statusCursorLabel_, statusWordsLabel_, statusSelectionLabel_
        };
        for (const std::shared_ptr<ZufyUI::Label>& label : statusLabels)
        {
            if (label)
            {
                label->SetTextColor(secondary);
            }
        }
        statusLanguageLabel_->SetTextColor(GetUiPalette().accentText);
        statusLanguageLabel_->SetBackgroundColor(GetUiPalette().selected);
        statusLanguageLabel_->SetBackgroundCornerRadius(5.0f);
        statusLanguageLabel_->SetPadding(ZufyUI::Thickness(7, 2, 7, 2));
        if (statusRecentButton_)
        {
            statusRecentButton_->SetIconColor(secondary);
            statusRecentButton_->SetTextColor(secondary);
            statusRecentButton_->SetColors(transparent, hover, pressed);
        }
        if (statusFeedbackLabel_ && !statusFeedbackLabel_->IsVisible())
        {
            statusFeedbackLabel_->SetTextColor(secondary);
        }
        StyleInlineSourceEditor();
        StyleTableCellEditor();
        UpdateSidebarToggleVisual();
    }

    void App::ApplyWindowBackdrop()
    {
        // 设计规范为纯净浅色底，不使用云母壁纸，避免外部颜色干扰
        const ZufyUI::Color color = ZufyUI::ThemeManager::AppTheme()
            .Get(ZufyUI::ThemeRole::Backdrop);
        const DWORD tint = 0xFF000000u
            | (static_cast<DWORD>(std::lround(color.r * 255.0f)) << 16)
            | (static_cast<DWORD>(std::lround(color.g * 255.0f)) << 8)
            | static_cast<DWORD>(std::lround(color.b * 255.0f));
        window_.SetBackdrop(ZufyUI::Backdrop::None, tint);
    }

    void App::ApplyWindowIcon()
    {
        HWND hwnd = window_.GetHwnd();
        if (hwnd == nullptr)
        {
            return;
        }

        UINT dpi = GetDpiForWindow(hwnd);
        if (dpi == 0)
        {
            dpi = 96;
        }
        const int largeSize = MulDiv(32, static_cast<int>(dpi), 96);
        const int smallSize = MulDiv(16, static_cast<int>(dpi), 96);
        HINSTANCE instance = GetModuleHandleW(nullptr);

        iconLarge_ = static_cast<HICON>(LoadImageW(instance,
            MAKEINTRESOURCEW(kAppIconResourceId), IMAGE_ICON, largeSize, largeSize, 0));
        iconSmall_ = static_cast<HICON>(LoadImageW(instance,
            MAKEINTRESOURCEW(kAppIconResourceId), IMAGE_ICON, smallSize, smallSize, 0));
        if (iconLarge_ != nullptr || iconSmall_ != nullptr)
        {
            // 2.0 起 SetIcon 会同时同步原生窗口和自定义标题栏图标。
            window_.SetIcon(iconLarge_, iconSmall_);
        }
    }

    void App::SetWhitespaceVisible(bool visible)
    {
        showWhitespace_ = visible;
        if (editor_)
        {
            editor_->SetWhitespaceVisible(visible);
        }
    }

    std::shared_ptr<ZufyUI::Image> App::LoadPreviewImage(const std::string& source)
    {
        const std::size_t first = source.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
        {
            return {};
        }
        const std::size_t last = source.find_last_not_of(" \t\r\n");
        const std::string trimmed = source.substr(first, last - first + 1);
        if (trimmed.empty())
        {
            return {};
        }
        std::string lower;
        lower.reserve(trimmed.size());
        for (const char ch : trimmed)
        {
            lower.push_back(ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch);
        }
        if (lower.rfind("http://", 0) == 0 || lower.rfind("https://", 0) == 0)
        {
            const std::wstring url = text::utf8ToWide(trimmed);
            const std::wstring cacheKey = L"url:" + url;
            const auto found = previewImageCache_.find(cacheKey);
            if (found != previewImageCache_.end())
            {
                if (found->second)
                {
                    return found->second;
                }
                previewImageCache_.erase(found);
            }
            std::vector<unsigned char> bytes;
            bool ready = false;
            bool needRequest = false;
            {
                std::lock_guard<std::mutex> lock(RemoteImageMutex());
                auto& entries = RemoteImageEntries();
                const auto entry = entries.find(url);
                if (entry == entries.end())
                {
                    needRequest = true;
                }
                else if (entry->second.done)
                {
                    if (!entry->second.bytes.empty())
                    {
                        bytes = entry->second.bytes;
                        ready = true;
                    }
                    else if (std::chrono::steady_clock::now() >= entry->second.retryAfter)
                    {
                        entries.erase(entry);
                        needRequest = true;
                    }
                }
            }
            if (!ready)
            {
                // 后台下载期间或失败退避窗口内返回空，预览回退显示替代文本；
                // 到重试时间后再次发起后台下载，恢复网络后可自动显示图片。
                if (needRequest)
                {
                    RequestRemoteImage(url, window_.GetHwnd());
                }
                return {};
            }
            if (previewImageCache_.size() >= 64)
            {
                previewImageCache_.clear();
            }
            std::shared_ptr<ZufyUI::Image> image =
                ZufyUI::Image::FromMemory(bytes.data(), bytes.size());
            previewImageCache_[cacheKey] = image;
            return image;
        }
        if (lower.rfind("data:", 0) == 0)
        {
            const std::wstring key = text::utf8ToWide(trimmed);
            const auto found = previewImageCache_.find(key);
            if (found != previewImageCache_.end())
            {
                return found->second;
            }
            if (previewImageCache_.size() >= 64)
            {
                previewImageCache_.clear();
            }
            std::shared_ptr<ZufyUI::Image> image = ZufyUI::Image::FromBase64(trimmed);
            previewImageCache_[key] = image;
            return image;
        }
        std::string pathUtf8 = trimmed;
        if (lower.rfind("file://", 0) == 0)
        {
            pathUtf8 = trimmed.substr(7);
            if (pathUtf8.size() >= 3 && pathUtf8[0] == '/' && pathUtf8[2] == ':')
            {
                pathUtf8.erase(0, 1);   // file:///C:/... → C:/...
            }
        }
        pathUtf8 = PercentDecodePath(pathUtf8);
        std::filesystem::path path(text::utf8ToWide(pathUtf8));
        if (path.is_relative())
        {
            const TextDocument* document = ActiveDocument();
            if (document != nullptr && !document->path.empty())
            {
                const std::filesystem::path base = std::filesystem::path(document->path).parent_path();
                if (!base.empty())
                {
                    path = base / path;
                }
            }
        }
        std::error_code error;
        const std::filesystem::path canonical = std::filesystem::weakly_canonical(path, error);
        const std::filesystem::path resolved = error ? path : canonical;
        std::wstring key = resolved.wstring();
        std::error_code timeError;
        const auto writeTime = std::filesystem::last_write_time(resolved, timeError);
        if (!timeError)
        {
            key += L"|" + std::to_wstring(writeTime.time_since_epoch().count());
        }
        const auto found = previewImageCache_.find(key);
        if (found != previewImageCache_.end())
        {
            return found->second;
        }
        if (previewImageCache_.size() >= 64)
        {
            previewImageCache_.clear();
        }
        std::shared_ptr<ZufyUI::Image> image = ZufyUI::Image::FromFile(resolved.wstring());
        previewImageCache_[key] = image;
        return image;
    }

    // ===================== 大文档预览懒加载（分块解析 + 按需追加） =====================

    /** @brief 触发预览懒加载的文档体积下限（字节）：超过后按块解析，滚动到附近再加载下一块。 */
    constexpr std::size_t kPreviewLazyThresholdBytes = 2 * 1024 * 1024;
    /** @brief 懒加载分块目标字节数：实际切点会吸附到安全块边界。 */
    constexpr std::size_t kPreviewLazyChunkBytes = 32 * 1024;

    /** @brief 预览转换上下文：主题配色、字体与排版宽度（分块懒加载时逐块复用）。 */
    struct App::PreviewRenderStyle
    {
        ZufyUI::Color surface;
        ZufyUI::Color textColor;
        ZufyUI::Color secondaryColor;
        ZufyUI::Color accentColor;
        ZufyUI::Color codeColor;
        ZufyUI::Color selectionColor;
        ThemeSyntaxColors syntax;
        PreviewTableStyle tableStyle;
        ZufyUI::FontSpec bodyFont;
        ZufyUI::FontSpec inlineMathFont;
        ZufyUI::FontSpec displayMathFont;
        ZufyUI::FontSpec monoFont;
        ZufyUI::FontSpec tableFont;
        ZufyUI::FontSpec tableCellFont;
        ZufyUI::FontSpec tableHeaderFont;
        ZufyUI::FontSpec tableCodeFont;
        ThemeConfig resolvedTheme;
        ZufyUI::Color checkedTaskColor;
        ZufyUI::Color previewFill;
        ZufyUI::Color previewLine;
        ZufyUI::Color codeCardFill;
        ZufyUI::Color codeCardBorder;
        uint32_t highlightRgb = 0;
        ZufyUI::Color highlightColor;
        ZufyUI::Color quoteFill;
        ZufyUI::Color quoteBar;
        float arrangedWidth = 0.0f;
        float fontScale = 1.0f;   // Ctrl+滚轮字号缩放比例（以默认 17px 为 1.0）
        TextLanguage language = TextLanguage::MARKDOWN;
        bool hasActiveInlineCard = false;
        float inlineCardHeight = 0.0f;
        /** @brief 用于折行后保留精确的源码边界。 */
        const std::string* markdown = nullptr;
    };

    /** @brief 预览模型转换结果：行号均为相对本次转换首行的偏移，由调用方决定整篇替换或追加。 */
    struct App::PreviewConverted
    {
        std::vector<std::vector<ZufyUI::TextRun>> lines;
        std::vector<PreviewEmbeddedImage> embeddedImages;
        std::vector<PreviewEmbeddedDiagram> embeddedDiagrams;
        std::vector<PreviewEmbeddedSequence> embeddedSequences;
        std::vector<PreviewEmbeddedMath> embeddedMath;
        std::vector<PreviewEmbeddedBullet> embeddedBullets;
        std::vector<PreviewEmbeddedCheckbox> embeddedCheckboxes;
        std::vector<PreviewEmbeddedCode> embeddedCodes;
        std::vector<PreviewRevealBlock> revealBlocks;
        std::vector<ZufyUI::RichLineBand> bands;
        std::vector<ZufyUI::RichTableGrid> grids;
        std::vector<float> lineMinHeights;
        std::vector<int> horizontalRuleLines;
        std::vector<PreviewTableGrid> tables;
        std::vector<std::wstring> plainLines;
        std::map<int, PreviewTaskMarker> taskMarkers;
        std::map<int, std::vector<PreviewLinkRange>> linkRanges;
        std::map<int, std::vector<PreviewMathRange>> mathRanges;
        std::map<int, PreviewMermaidRange> mermaidRanges;
        std::map<int, std::size_t> detailsMarkers;
        std::map<int, std::size_t> lineSourceOffsets;
        std::vector<OutlineEntry> headings;   // previewLine 为相对行号，sourceLine 为 -1
        int inlineCardLine = -1;
        bool hasInlineCard = false;
    };

    App::PreviewRenderStyle App::BuildPreviewRenderStyle(const TextDocument& document,
        float arrangedWidth)
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        PreviewRenderStyle style;
        style.surface = theme.Get(ZufyUI::ThemeRole::Surface);
        style.textColor = theme.Get(ZufyUI::ThemeRole::Text);
        style.secondaryColor = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        style.accentColor = GetUiPalette().accentText;
        style.selectionColor = theme.Get(ZufyUI::ThemeRole::Selection);
        style.syntax = themeSystem_.Resolved().syntax;
        style.codeColor = theme.isDark
            ? ZufyUI::Color::FromArgb(255, 206, 145, 120)
            : UiColor(style.syntax.code);

        const syntax::SyntaxHighlightSettings& highlightSettings = themeSystem_.HighlightSettings();
        const std::wstring codeFontFamily = text::utf8ToWide(
            fonts::resolveFamilyUtf8(highlightSettings.codeFont, fonts::Role::CODE));
        const float codeFontSize = static_cast<float>(
            syntax::ClampCodeFontSize(highlightSettings.codeFontSize));

        // 预览表格按 Velora forest 主题排版：默认 17px 正文字号、42px 最小行高、10/7 内边距。
        // Ctrl+滚轮缩放时按比例同步字号、行高与内边距，使整篇预览协调缩放。
        const float baseFontSize = std::clamp(previewFontSize_,
            kPreviewFontSizeMin, kPreviewFontSizeMax);
        const float fontScale = baseFontSize / kPreviewFontSizeDefault;
        style.fontScale = fontScale;
        auto& table = style.tableStyle;
        const auto& p = GetUiPalette();
        table.border = p.border;
        table.headerBackground = p.selected;
        table.headerText = p.accentText;
        table.bodyBackground = p.surface;
        table.zebraBackground = ZufyUI::Color::Lerp(p.surface, p.text, 0.032f);
        table.bodyText = p.text;
        table.codeText = style.codeColor;
        table.mutedText = p.textSecondary;
        table.appendBackground = p.surfaceAlt;
        table.appendHoverBackground = p.selected;
        table.appendText = p.accentText;
        table.cornerRadius = 7.0f;
        style.tableStyle.textSize = baseFontSize;
        style.tableStyle.codeSize = 15.0f * fontScale;
        style.tableStyle.cellPaddingY = 7.0f * fontScale;
        style.tableStyle.minRowHeight = 42.0f * fontScale;
        style.bodyFont = MakeFont(style.tableStyle.textSize, false, false, fonts::Role::UI);
        style.inlineMathFont = MakeFont(17.5f * fontScale, false, true, fonts::Role::UI);
        style.displayMathFont = MakeFont(19.0f * fontScale, false, true, fonts::Role::UI);
        style.monoFont = MakeFont((codeFontSize + 1.0f) * fontScale, false, false,
            fonts::Role::CODE, codeFontFamily);
        // 表格用等宽字体：单元格按等宽单元补齐空格，列宽与字符位置一一对应。
        style.tableFont = MakeFont((codeFontSize + 2.0f) * fontScale, false, false,
            fonts::Role::CODE, codeFontFamily);
        style.tableCellFont = MakeFont(style.tableStyle.textSize, false, false, fonts::Role::UI);
        style.tableHeaderFont = MakeFont(style.tableStyle.textSize, true, false, fonts::Role::UI);
        style.tableCodeFont = MakeFont((codeFontSize + 3.0f) * fontScale, false, false,
            fonts::Role::CODE, codeFontFamily);

        style.resolvedTheme = themeSystem_.Resolved();
        const ThemeConfig& resolvedTheme = style.resolvedTheme;
        // 已完成任务置灰：比次要文字色更实一些，避免淡到难以辨认。
        style.checkedTaskColor = UiColor(MixThemeColor(
            resolvedTheme.textSecondary, resolvedTheme.text, 0.35f));
        style.previewFill = UiColor(
            MixThemeColor(resolvedTheme.surface, resolvedTheme.text, theme.isDark ? 0.10f : 0.055f));
        style.previewLine = UiColor(
            MixThemeColor(resolvedTheme.surface, resolvedTheme.text, theme.isDark ? 0.24f : 0.16f));
        // 代码块卡片底色与边框：浅色主题对齐参考图 #EFF5EA / #DDE7D8，深色主题保留同系低饱和绿调。
        style.codeCardFill = theme.isDark
            ? UiColor(MixThemeColor(resolvedTheme.surface, 0x28C840, 0.06f))
            : UiColor(0xEFF5EAu);
        style.codeCardBorder = theme.isDark
            ? UiColor(MixThemeColor(resolvedTheme.surface, resolvedTheme.text, 0.16f))
            : UiColor(0xDDE7D8u);
        // ==高亮== 底色跟随主题强调色，与预览底色混合出柔和底；自定义文字颜色以此为对比度基准。
        style.highlightRgb = MixThemeColor(resolvedTheme.surface, resolvedTheme.accent,
            theme.isDark ? 0.34f : 0.26f);
        style.highlightColor = UiColor(style.highlightRgb);
        // 一级引用：柔和底色 + 左侧贯穿竖线，完整包裹引用块全部内容。
        style.quoteFill = UiColor(theme.isDark
            ? MixThemeColor(resolvedTheme.surface, resolvedTheme.accent, 0.16f)
            : MixThemeColor(resolvedTheme.surface, resolvedTheme.accent, 0.09f));
        style.quoteBar = style.accentColor;
        style.arrangedWidth = arrangedWidth;
        style.language = document.language;
        style.markdown = &document.text;
        if (inlineEdit_.active && inlineSourceEdit_ && !inlineEdit_.lineEdit && !inlineEdit_.spanEdit)
        {
            PreviewInlineCard card;
            if (inlineEdit_.blockEdit)
            {
                card = BuildBlockEditCard(inlineSourceEdit_->GetText(), inlineEdit_.blockLabel, -1);
            }
            else
            {
                const float innerWidth = std::max(80.0f,
                    std::max(40.0f, arrangedWidth - 16.0f) - 2.0f * kInlineCardPadX);
                card = BuildInlineCardForSource(
                    inlineSourceEdit_->GetText(), inlineEdit_.kind, innerWidth, -1);
            }
            style.hasActiveInlineCard = true;
            style.inlineCardHeight = card.height;
        }
        return style;
    }

    App::PreviewConverted App::ConvertPreviewModel(const PreviewDocument& model,
        const PreviewRenderStyle& style, int tableIdBase)
    {
        PreviewConverted out;
        const ZufyUI::Color surface = style.surface;
        const ZufyUI::Color textColor = style.textColor;
        const ZufyUI::Color secondaryColor = style.secondaryColor;
        const ZufyUI::Color accentColor = style.accentColor;
        const ZufyUI::Color codeColor = style.codeColor;
        const ThemeSyntaxColors& syntax = style.syntax;
        const PreviewTableStyle tableStyle = style.tableStyle;
        const ZufyUI::FontSpec bodyFont = style.bodyFont;
        const ZufyUI::FontSpec inlineMathFont = style.inlineMathFont;
        const ZufyUI::FontSpec displayMathFont = style.displayMathFont;
        const ZufyUI::FontSpec monoFont = style.monoFont;
        const ZufyUI::FontSpec tableFont = style.tableFont;
        const ZufyUI::FontSpec tableCellFont = style.tableCellFont;
        const ZufyUI::FontSpec tableHeaderFont = style.tableHeaderFont;
        const ZufyUI::FontSpec tableCodeFont = style.tableCodeFont;
        const float fontScale = style.fontScale;
        const ThemeConfig resolvedTheme = style.resolvedTheme;
        const ZufyUI::Color checkedTaskColor = style.checkedTaskColor;
        const ZufyUI::Color previewFill = style.previewFill;
        const ZufyUI::Color previewLine = style.previewLine;
        const ZufyUI::Color codeCardFill = style.codeCardFill;
        const ZufyUI::Color codeCardBorder = style.codeCardBorder;
        const uint32_t highlightRgb = style.highlightRgb;
        const ZufyUI::Color highlightColor = style.highlightColor;
        const ZufyUI::Color quoteFill = style.quoteFill;
        const ZufyUI::Color quoteBar = style.quoteBar;
        const float arrangedWidth = style.arrangedWidth;
        const TextLanguage language = style.language;
        std::vector<std::vector<ZufyUI::TextRun>>& lines = out.lines;
        lines.reserve(model.lines.size());
        std::vector<PreviewEmbeddedImage>& embeddedImages = out.embeddedImages;
        std::vector<PreviewEmbeddedDiagram>& embeddedDiagrams = out.embeddedDiagrams;
        std::vector<PreviewEmbeddedSequence>& embeddedSequences = out.embeddedSequences;
        std::vector<PreviewEmbeddedMath>& embeddedMath = out.embeddedMath;
        std::vector<PreviewEmbeddedBullet>& embeddedBullets = out.embeddedBullets;
        struct PendingInlineMath
        {
            MathTypeset formula;
        };
        std::vector<PendingInlineMath> pendingInlineMath;
        const auto findImageBlock = [&model](int line) -> const PreviewImageBlock*
        {
            for (const PreviewImageBlock& block : model.images)
            {
                if (block.line == line)
                {
                    return &block;
                }
            }
            return nullptr;
        };
        const auto findMermaidBlock = [&model](int line) -> const PreviewMermaidBlock*
        {
            for (const PreviewMermaidBlock& block : model.mermaid)
            {
                if (block.line == line)
                {
                    return &block;
                }
            }
            return nullptr;
        };
        const float previewContentWidth = std::max(40.0f, arrangedWidth - 16.0f);

        const bool hasActiveInlineCard = style.hasActiveInlineCard;
        int inlineCardLine = -1;
        const auto pushInlineCardPlaceholder = [&]()
        {
            ZufyUI::TextRun placeholder;
            placeholder.text = L" ";
            placeholder.font = bodyFont;
            placeholder.color = surface;
            lines.push_back({ placeholder });
            inlineCardLine = static_cast<int>(lines.size()) - 1;
            return inlineCardLine;
        };

        // 所见即所得块编辑：命中的源块范围内所有预览行合并替换为一张源码编辑卡片。
        const bool blockEditing = hasActiveInlineCard && inlineEdit_.blockEdit
            && inlineEdit_.sourceStart != std::string::npos
            && inlineEdit_.sourceEnd > inlineEdit_.sourceStart;
        std::vector<bool> blockOwned(model.lines.size(), false);
        if (blockEditing)
        {
            std::set<int> ownedCodeBlocks;
            for (std::size_t i = 0; i < model.lines.size(); ++i)
            {
                const PreviewLine& modelLine = model.lines[i];
                if (modelLine.sourceStart != std::string::npos
                    && modelLine.sourceStart >= inlineEdit_.sourceStart
                    && modelLine.sourceStart < inlineEdit_.sourceEnd)
                {
                    blockOwned[i] = true;
                    if (modelLine.blockId >= 0 && modelLine.style == PreviewLineStyle::CODE)
                    {
                        ownedCodeBlocks.insert(modelLine.blockId);
                    }
                }
            }
            if (!ownedCodeBlocks.empty())
            {
                // 代码块的语言标签行等生成行没有源偏移：按 blockId 一并归入当前编辑块。
                for (std::size_t i = 0; i < model.lines.size(); ++i)
                {
                    const PreviewLine& modelLine = model.lines[i];
                    if (modelLine.blockId >= 0 && modelLine.style == PreviewLineStyle::CODE
                        && ownedCodeBlocks.count(modelLine.blockId) > 0)
                    {
                        blockOwned[i] = true;
                    }
                }
            }
            for (int pass = 0; pass < 2; ++pass)
            {
                for (std::size_t i = 0; i < model.lines.size(); ++i)
                {
                    if (blockOwned[i] || model.lines[i].style != PreviewLineStyle::BLANK)
                    {
                        continue;
                    }
                    std::size_t previous = i;
                    while (previous > 0 && !blockOwned[previous - 1])
                    {
                        if (model.lines[previous - 1].style != PreviewLineStyle::BLANK)
                        {
                            break;
                        }
                        --previous;
                    }
                    std::size_t next = i;
                    while (next + 1 < model.lines.size() && !blockOwned[next + 1])
                    {
                        if (model.lines[next + 1].style != PreviewLineStyle::BLANK)
                        {
                            break;
                        }
                        ++next;
                    }
                    const bool leftOwned = previous > 0 && blockOwned[previous - 1];
                    const bool rightOwned = next + 1 < model.lines.size() && blockOwned[next + 1];
                    if (leftOwned && rightOwned)
                    {
                        blockOwned[i] = true;
                    }
                }
            }
        }

        struct BlockBandRange
        {
            int blockId = -1;
            int firstLine = 0;
            int lastLine = 0;
            int quoteDepth = 1;
        };
        std::vector<BlockBandRange> bandRanges;
        // 每条预览行在最终输出行中的首行索引（表格网格据此换算位置）
        std::vector<int> firstOutputLine(model.lines.size(), -1);
        std::unordered_map<int, std::wstring> codeTextByBlock;
        std::unordered_map<int, int> codeLineCountByBlock;
        std::unordered_map<int, std::wstring> codeHeaderLabelByBlock;
        for (const PreviewLine& modelLine : model.lines)
        {
            if (modelLine.blockId >= 0 && modelLine.style == PreviewLineStyle::CODE)
            {
                bool labelOnly = false;
                for (const PreviewRun& run : modelLine.runs)
                {
                    if (run.style.codeLabel)
                    {
                        labelOnly = true;
                        break;
                    }
                }
                if (!labelOnly)
                {
                    ++codeLineCountByBlock[modelLine.blockId];
                }
            }
        }
        constexpr int kFoldedCodePreviewLines = 3;
        std::unordered_map<int, int> codeLineOrdinalByBlock;
        std::set<int> codeBlocksWithHeaderLine;
        std::unordered_map<int, int> codeFooterLineByBlock;
        std::vector<int> codeFooterOutputLines;
        std::vector<int> codeHeaderOutputLines;
        std::vector<int> horizontalRuleLines;
        std::unordered_map<int, std::size_t> codeAnchorByBlock;
        out.taskMarkers.clear();
        out.linkRanges.clear();
        out.mathRanges.clear();
        out.mermaidRanges.clear();
        out.detailsMarkers.clear();
        out.lineSourceOffsets.clear();

        for (std::size_t lineIndex = 0; lineIndex < model.lines.size(); ++lineIndex)
        {
            const PreviewLine& line = model.lines[lineIndex];
            if (blockEditing && blockOwned[lineIndex])
            {
                if (inlineCardLine < 0)
                {
                    pushInlineCardPlaceholder();
                }
                firstOutputLine[lineIndex] = -1;
                continue;   // 当前块由源码编辑卡片占位，完成后整篇重渲染
            }
            if (line.blockId >= 0 && line.style == PreviewLineStyle::CODE
                && line.sourceStart != std::string::npos)
            {
                const auto found = codeAnchorByBlock.find(line.blockId);
                if (found == codeAnchorByBlock.end() || line.sourceStart < found->second)
                {
                    codeAnchorByBlock[line.blockId] = line.sourceStart;
                }
            }
            // 代码块文本按 blockId 聚合，供右上角复制按钮使用：跳过语言标签行并去掉预览缩进前缀。
            if (line.blockId >= 0 && line.style == PreviewLineStyle::CODE)
            {
                bool labelOnly = false;
                std::wstring codeLine;
                for (const PreviewRun& run : line.runs)
                {
                    if (run.style.codeLabel)
                    {
                        labelOnly = true;
                        break;
                    }
                    codeLine += run.text;
                }
                if (!labelOnly)
                {
                    if (codeLine.size() >= 2 && codeLine[0] == L' ' && codeLine[1] == L' ')
                    {
                        codeLine.erase(0, 2);
                    }
                    auto inserted = codeTextByBlock.emplace(line.blockId, std::wstring{});
                    if (!inserted.second)
                    {
                        inserted.first->second += L'\n';
                    }
                    inserted.first->second += codeLine;
                }
            }
            // 代码块折叠由 App 层按「默认折叠、仅展示前 3 行 + 底部展开提示」处理：
            // 折叠逻辑只影响最终输出的预览行，复制仍使用上面聚合的完整代码文本。
            const bool codeBlockLine = line.style == PreviewLineStyle::CODE && line.blockId >= 0;
            bool codeLabelLine = false;
            if (codeBlockLine)
            {
                std::wstring labelText;
                for (const PreviewRun& run : line.runs)
                {
                    if (run.style.codeLabel)
                    {
                        codeLabelLine = true;
                        labelText += run.text;
                    }
                }
                if (codeLabelLine && !labelText.empty())
                {
                    codeHeaderLabelByBlock[line.blockId] = std::move(labelText);
                }
            }

            // 每个代码块（无论是否声明语言、是否折叠）统一只输出一行头部占位行：
            // 头部行承载红黄绿三圆点、分割线、语言徽标与右上角按钮，语言行本身不再单独成正文行。
            auto pushCodeHeaderLine = [&](int blockId, std::size_t modelLineIndex)
            {
                if (!codeBlocksWithHeaderLine.insert(blockId).second)
                {
                    return;
                }
                ZufyUI::TextRun headerSpacer;
                headerSpacer.text = L" ";
                headerSpacer.font = monoFont;
                headerSpacer.font.size = 11.0f;
                headerSpacer.color = ZufyUI::Color(0.0f, 0.0f, 0.0f, 0.0f);
                headerSpacer.lineHeightScale = 1.0f;
                const int headerLine = static_cast<int>(lines.size());
                lines.push_back({ headerSpacer });
                codeHeaderOutputLines.push_back(headerLine);
                const auto codeAnchor = codeAnchorByBlock.find(blockId);
                if (codeAnchor != codeAnchorByBlock.end())
                {
                    out.lineSourceOffsets[headerLine] = codeAnchor->second;
                }
                firstOutputLine[modelLineIndex] = headerLine;
                if (!bandRanges.empty() && bandRanges.back().blockId == blockId
                    && bandRanges.back().lastLine + 1 == headerLine)
                {
                    bandRanges.back().lastLine = headerLine;
                }
                else
                {
                    bandRanges.push_back({ blockId, headerLine, headerLine });
                }
            };

            if (codeLabelLine)
            {
                pushCodeHeaderLine(line.blockId, lineIndex);
                continue;
            }
            const int codeTotalLines = codeBlockLine ? codeLineCountByBlock[line.blockId] : 0;
            const bool codeFoldable = codeBlockLine && codeTotalLines > kFoldedCodePreviewLines;
            const bool codeFolded = codeFoldable && expandedCodeBlocks_.count(line.blockId) == 0;
            int codeContentOrdinal = -1;
            if (codeBlockLine)
            {
                codeContentOrdinal = codeLineOrdinalByBlock[line.blockId]++;
                if (codeContentOrdinal == 0)
                {
                    pushCodeHeaderLine(line.blockId, lineIndex);
                }
                if (codeFolded && codeContentOrdinal >= kFoldedCodePreviewLines)
                {
                    continue;   // 折叠状态只展示前 3 行源码，其余隐藏
                }
            }
            // 记录任务列表复选框在预览行内的字符区间，供点击命中判断。
            int taskRunStart = -1;
            int taskRunLength = 0;
            if (line.taskMarkerOffset != std::string::npos)
            {
                int runOffset = 0;
                for (const PreviewRun& run : line.runs)
                {
                    if (run.style.taskCheckbox)
                    {
                        taskRunStart = runOffset;
                        taskRunLength = static_cast<int>(run.text.size());
                        break;
                    }
                    runOffset += static_cast<int>(run.text.size());
                }
            }
            ZufyUI::FontSpec lineFont = bodyFont;
            ZufyUI::Color lineColor = textColor;
            bool lineBold = false;
            bool lineItalic = false;

            // 活动内联编辑的行内公式：在正文行上方插入一张源码 + 实时预览卡片。
            if (hasActiveInlineCard && inlineEdit_.kind == MarkdownObjectKind::MATH_INLINE)
            {
                bool ownsLine = false;
                for (const PreviewRun& run : line.runs)
                {
                    if (run.mathSourceStart == inlineEdit_.sourceStart
                        && run.mathSourceEnd == inlineEdit_.sourceEnd)
                    {
                        ownsLine = true;
                        break;
                    }
                }
                if (ownsLine && inlineCardLine < 0)
                {
                    pushInlineCardPlaceholder();
                }
            }

            // 图片 / Mermaid 占位行：不生成普通文本，交给预览控件按嵌入块绘制。
            if (line.style == PreviewLineStyle::IMAGE || line.style == PreviewLineStyle::MERMAID)
            {
                firstOutputLine[lineIndex] = static_cast<int>(lines.size());
                ZufyUI::TextRun placeholder;
                placeholder.text = L" ";
                placeholder.font = bodyFont;
                placeholder.color = surface;
                if (line.style == PreviewLineStyle::IMAGE)
                {
                    const PreviewImageBlock* block = findImageBlock(static_cast<int>(lineIndex));
                    bool placed = false;
                    if (block != nullptr && !block->source.empty())
                    {
                        const std::shared_ptr<ZufyUI::Image> image = LoadPreviewImage(block->source);
                        if (image && !image->IsNull() && image->Width() > 0 && image->Height() > 0)
                        {
                            const float naturalWidth = static_cast<float>(image->Width());
                            const float naturalHeight = static_cast<float>(image->Height());
                            constexpr float kMaxImageHeight = 560.0f;
                            float scale = 1.0f;
                            if (naturalWidth > previewContentWidth)
                            {
                                scale = std::min(scale, previewContentWidth / naturalWidth);
                            }
                            const float scaledHeight = naturalHeight * scale;
                            if (scaledHeight > kMaxImageHeight)
                            {
                                scale = std::min(scale, kMaxImageHeight / naturalHeight);
                            }
                            const float width = std::max(1.0f, naturalWidth * scale);
                            const float height = std::max(1.0f, naturalHeight * scale);
                            lines.push_back({ placeholder });
                            embeddedImages.push_back({ static_cast<int>(lines.size()) - 1,
                                image, width, height, block->alt });
                            if (line.sourceStart != std::string::npos)
                            {
                                out.lineSourceOffsets[static_cast<int>(lines.size()) - 1]
                                    = line.sourceStart;
                            }
                            placed = true;
                        }
                    }
                    if (!placed)
                    {
                        std::wstring fallbackText = L"[\u56FE\u7247]";
                        if (block != nullptr && !block->alt.empty())
                        {
                            fallbackText += L" " + block->alt;
                        }
                        else if (block != nullptr && !block->source.empty())
                        {
                            fallbackText += L" " + text::utf8ToWide(block->source);
                        }
                        ZufyUI::TextRun altRun;
                        altRun.text = fallbackText;
                        altRun.font = bodyFont;
                        altRun.color = secondaryColor;
                        lines.push_back({ std::move(altRun) });
                        if (line.sourceStart != std::string::npos)
                        {
                            out.lineSourceOffsets[static_cast<int>(lines.size()) - 1]
                                = line.sourceStart;
                        }
                    }
                    continue;
                }

                const PreviewMermaidBlock* block = findMermaidBlock(static_cast<int>(lineIndex));
                bool placed = false;
                if (block != nullptr && hasActiveInlineCard
                    && inlineEdit_.kind == MarkdownObjectKind::MERMAID
                    && inlineEdit_.sourceStart == block->sourceStart
                    && inlineEdit_.sourceEnd == block->sourceEnd)
                {
                    // 活动 Mermaid 对象：以卡片占位行替换正常图表绘制，卡片内展示源码与实时预览。
                    pushInlineCardPlaceholder();
                    firstOutputLine[lineIndex] = inlineCardLine;
                    continue;
                }
                if (block != nullptr && !block->source.empty())
                {
                    MermaidFlowchart chart;
                    if (parseMermaidFlowchart(block->source, chart))
                    {
                        MermaidLayout layout = layoutMermaidFlowchart(chart, previewContentWidth - 8.0f);
                        if (layout.width > 0.0f && !layout.nodes.empty())
                        {
                            lines.push_back({ placeholder });
                            const int outputLine = static_cast<int>(lines.size()) - 1;
                            embeddedDiagrams.push_back({ outputLine,
                                std::move(chart), std::move(layout) });
                            if (line.sourceStart != std::string::npos)
                            {
                                out.lineSourceOffsets[outputLine] = line.sourceStart;
                            }
                            out.mermaidRanges[outputLine] = { block->sourceStart,
                                block->sourceEnd, block->contentStart, block->contentEnd,
                                block->source };
                            placed = true;
                        }
                    }
                    if (!placed)
                    {
                        MermaidSequence sequence;
                        if (parseMermaidSequence(block->source, sequence))
                        {
                            MermaidSequenceLayout layout = layoutMermaidSequence(sequence,
                                previewContentWidth - 8.0f);
                            if (layout.width > 0.0f && !layout.centerX.empty())
                            {
                                lines.push_back({ placeholder });
                                const int outputLine = static_cast<int>(lines.size()) - 1;
                                embeddedSequences.push_back({ outputLine,
                                    std::move(sequence), std::move(layout) });
                                if (line.sourceStart != std::string::npos)
                                {
                                    out.lineSourceOffsets[outputLine] = line.sourceStart;
                                }
                                out.mermaidRanges[outputLine] = { block->sourceStart,
                                    block->sourceEnd, block->contentStart, block->contentEnd,
                                    block->source };
                                placed = true;
                            }
                        }
                    }
                }
                if (!placed)
                {
                    // 解析失败时退化为代码文本，保证内容仍可读。
                    const std::wstring source = block != nullptr
                        ? text::utf8ToWide(block->source) : std::wstring();
                    if (source.empty())
                    {
                        lines.push_back({ placeholder });
                    }
                    else
                    {
                        std::size_t start = 0;
                        while (start <= source.size())
                        {
                            const std::size_t newline = source.find(L'\n', start);
                            std::wstring segment = newline == std::wstring::npos
                                ? source.substr(start)
                                : source.substr(start, newline - start);
                            if (!segment.empty() && segment.back() == L'\r')
                            {
                                segment.pop_back();
                            }
                            ZufyUI::TextRun run;
                            run.text = L"  " + segment;
                            run.font = monoFont;
                            run.color = codeColor;
                            lines.push_back({ std::move(run) });
                            if (line.sourceStart != std::string::npos)
                            {
                                out.lineSourceOffsets[static_cast<int>(lines.size()) - 1]
                                    = line.sourceStart;
                            }
                            if (newline == std::wstring::npos)
                            {
                                break;
                            }
                            start = newline + 1;
                            if (start >= source.size())
                            {
                                break;
                            }
                        }
                    }
                }
                continue;
            }

            // 块级数学公式：优先使用排版引擎绘制，失败时回退为 Unicode 文本行。
            if (line.style == PreviewLineStyle::MATH_DISPLAY)
            {
                if (hasActiveInlineCard && inlineEdit_.kind == MarkdownObjectKind::MATH_DISPLAY)
                {
                    bool ownsLine = false;
                    for (const PreviewRun& run : line.runs)
                    {
                        if (run.mathSourceStart == inlineEdit_.sourceStart
                            && run.mathSourceEnd == inlineEdit_.sourceEnd)
                        {
                            ownsLine = true;
                            break;
                        }
                    }
                    if (ownsLine)
                    {
                        pushInlineCardPlaceholder();
                        firstOutputLine[lineIndex] = inlineCardLine;
                        continue;
                    }
                }
                firstOutputLine[lineIndex] = static_cast<int>(lines.size());
                std::wstring latex;
                for (const PreviewRun& run : line.runs)
                {
                    if (!run.mathSource.empty())
                    {
                        latex = run.mathSource;
                        break;
                    }
                    latex += run.text;
                }
                const MathTypeset formula = typesetLatexMath(latex, 17.5f * fontScale);
                if (formula.valid() && formula.width > 0.0f)
                {
                    ZufyUI::TextRun placeholder;
                    placeholder.text = L" ";
                    placeholder.font = bodyFont;
                    placeholder.color = surface;
                    lines.push_back({ placeholder });
                    const int mathLine = static_cast<int>(lines.size()) - 1;
                    if (line.sourceStart != std::string::npos)
                    {
                        out.lineSourceOffsets[mathLine] = line.sourceStart;
                    }
                    embeddedMath.push_back({ mathLine, 0.0f, true, formula });
                    // 记录块级公式源码范围，供点击命中进入内联编辑。
                    for (const PreviewRun& run : line.runs)
                    {
                        if (run.mathSourceStart != std::string::npos)
                        {
                            out.mathRanges[mathLine] = { { 0, 1, run.mathSourceStart,
                                run.mathSourceEnd, run.mathContentStart, run.mathContentEnd,
                                true, run.mathMultiline } };
                            break;
                        }
                    }
                    continue;
                }
            }

            switch (line.style)
            {
            case PreviewLineStyle::MATH_DISPLAY:
                lineFont = displayMathFont;
                lineColor = textColor;
                break;
            case PreviewLineStyle::IMAGE:
            case PreviewLineStyle::MERMAID:
                break;
            case PreviewLineStyle::HEADING_1:
                lineFont.size = 30.0f * fontScale;
                lineBold = true;
                lineColor = textColor;
                break;
            case PreviewLineStyle::HEADING_2:
                lineFont.size = 22.0f * fontScale;
                lineBold = true;
                lineColor = accentColor;
                break;
            case PreviewLineStyle::HEADING_3:
                lineFont.size = 20.5f * fontScale;
                lineBold = true;
                lineColor = accentColor;
                break;
            case PreviewLineStyle::HEADING_4:
                lineFont.size = 18.5f * fontScale;
                lineBold = true;
                lineColor = accentColor;
                break;
            case PreviewLineStyle::HEADING_5:
            case PreviewLineStyle::HEADING_6:
                lineFont.size = 17.5f * fontScale;
                lineBold = true;
                lineColor = accentColor;
                break;
            case PreviewLineStyle::QUOTE:
                // 一级与嵌套引用统一字色与字形，由背景带和左侧引用线承载引用样式。
                break;
            case PreviewLineStyle::DETAILS_SUMMARY:
                // <details><summary> 折叠块标题：小标题外观 + 折叠前缀标记
                lineFont.size = 18.5f * fontScale;
                lineBold = true;
                lineColor = accentColor;
                break;
            case PreviewLineStyle::CODE:
                lineFont = monoFont;
                lineColor = codeColor;
                break;
            case PreviewLineStyle::TABLE:
                lineFont = tableFont;
                break;
            case PreviewLineStyle::TABLE_HEADER:
                lineFont = tableFont;
                lineBold = true;
                break;
            case PreviewLineStyle::HORIZONTAL_RULE:
                lineColor = secondaryColor;
                break;
            case PreviewLineStyle::FOOTNOTE:
                lineFont.size = 15.0f * fontScale;
                lineColor = secondaryColor;
                break;
            case PreviewLineStyle::LIST_ITEM:
                // 列表正文字号比普通正文放大一号（按缩放比例），保持紧凑行距下的可读性。
                lineFont.size = bodyFont.size + 1.0f * fontScale;
                break;
            case PreviewLineStyle::BLANK:
            case PreviewLineStyle::PARAGRAPH:
            default:
                break;
            }

            if (lineBold)
            {
                lineFont.weight = DWRITE_FONT_WEIGHT_BOLD;
            }
            if (lineItalic)
            {
                lineFont.style = DWRITE_FONT_STYLE_ITALIC;
            }

            bool checkedTaskLine = false;
            for (const PreviewRun& run : line.runs)
            {
                if (run.style.taskCheckbox && run.style.taskChecked)
                {
                    checkedTaskLine = true;
                    break;
                }
            }

            std::vector<ZufyUI::TextRun> runs;
            runs.reserve(line.runs.size());
            for (const PreviewRun& run : line.runs)
            {
                if (run.text.empty())
                {
                    continue;
                }
                ZufyUI::FontSpec font = lineFont;
                ZufyUI::Color color = lineColor;
                bool underline = false;
                bool strikethrough = false;

                if (run.style.strong)
                {
                    font.weight = DWRITE_FONT_WEIGHT_BOLD;
                }
                if (run.style.emphasis)
                {
                    font.style = DWRITE_FONT_STYLE_ITALIC;
                }
                if (run.style.code)
                {
                    // 表格行内代码保持表格字体，否则字号不同会破坏等宽对齐
                    const bool tableLine = line.style == PreviewLineStyle::TABLE
                        || line.style == PreviewLineStyle::TABLE_HEADER;
                    font = tableLine ? lineFont : monoFont;
                    color = codeColor;
                }
                if (run.style.codeComment)
                {
                    color = UiColor(syntax.comment);
                }
                else if (run.style.codeKeyword)
                {
                    color = UiColor(syntax.keyword);
                }
                else if (run.style.codeString)
                {
                    color = UiColor(syntax.string);
                }
                else if (run.style.codeNumber)
                {
                    color = UiColor(syntax.number);
                }
                else if (run.style.codeProperty)
                {
                    color = UiColor(syntax.property);
                }
                if (run.style.codeLabel)
                {
                    // 语言标识：强调色小号字（随预览字号缩放）
                    color = accentColor;
                    font.size = 11.0f * fontScale;
                }
                if (run.style.link)
                {
                    color = accentColor;
                    underline = true;
                }
                if (run.style.strikethrough)
                {
                    strikethrough = true;
                }
                if (run.style.footnoteRef)
                {
                    color = accentColor;
                    font.size = std::max(7.0f, font.size * 0.78f);
                    font.weight = DWRITE_FONT_WEIGHT_BOLD;
                }
                if (run.style.marker)
                {
                    if (line.style == PreviewLineStyle::TABLE
                        || line.style == PreviewLineStyle::TABLE_HEADER)
                    {
                        // 表格分割线使用中性浅灰，接近办公软件的细浅线条
                        color = previewLine;
                    }
                    else
                    {
                        color = (line.style == PreviewLineStyle::LIST_ITEM
                            || line.style == PreviewLineStyle::DETAILS_SUMMARY)
                            ? accentColor
                            : secondaryColor;
                    }
                }
                if (run.style.textColor != 0)
                {
                    // 用户指定颜色按预览底色自动调整到 WCAG AA；高亮范围内按高亮底色计算。
                    const uint32_t backdrop = run.style.highlight
                        ? highlightRgb
                        : resolvedTheme.surface;
                    color = UiColor(EnsureReadableContrast(run.style.textColor, backdrop));
                }
                if (checkedTaskLine && !run.style.taskCheckbox)
                {
                    // 已完成任务整体置灰，字号与行高与未完成任务保持一致（不因勾选变大）。
                    color = checkedTaskColor;
                }
                if (run.style.marker && line.style == PreviewLineStyle::LIST_ITEM)
                {
                    const auto isBullet = [](wchar_t ch)
                    {
                        return ch == L'\u2022' || ch == L'\u25E6' || ch == L'\u25AA';
                    };
                    if (run.text.find_first_of(L"\u2022\u25E6\u25AA") != std::wstring::npos)
                    {
                        // 项目符号仍占用排版宽度，但由预览控件叠绘到整行垂直中心；
                        // 缩进与尾随空格保持列表正文字号，避免基线对齐造成图案偏上。
                        std::size_t at = 0;
                        while (at < run.text.size())
                        {
                            const bool bullet = isBullet(run.text[at]);
                            std::size_t end = at + 1;
                            while (end < run.text.size() && isBullet(run.text[end]) == bullet)
                            {
                                ++end;
                            }
                            ZufyUI::TextRun piece;
                            piece.text = run.text.substr(at, end - at);
                            piece.font = font;
                            piece.color = color;
                            piece.underline = underline;
                            piece.strikethrough = strikethrough;
                            piece.bulletOverlay = bullet;
                            piece.markerPrefix = bullet;
                            runs.push_back(std::move(piece));
                            at = end;
                        }
                        continue;
                    }
                }
                if (run.style.taskCheckbox)
                {
                    // 占位文本保持正文字号，复选框由预览控件按固定尺寸矢量叠绘，
                    // 勾选前后排版度量完全一致，不会让整行字号或行高变大。
                    ZufyUI::TextRun checkRun;
                    checkRun.text = run.text;
                    checkRun.font = lineFont;
                    checkRun.color = lineColor;
                    checkRun.markerPrefix = true;
                    checkRun.taskCheckbox = true;
                    checkRun.taskChecked = run.style.taskChecked;
                    runs.push_back(std::move(checkRun));
                    continue;
                }
                if (run.style.math)
                {
                    if (!run.mathSource.empty())
                    {
                        const MathTypeset formula = typesetLatexMath(run.mathSource,
                            15.0f * fontScale);
                        if (formula.valid() && formula.width > 0.0f)
                        {
                            const float spaceWidth = std::max(1.0f,
                                MeasurePreviewSpaceWidth(bodyFont));
                            const int count = std::max(1, static_cast<int>(
                                std::ceil(formula.width / spaceWidth)));
                            ZufyUI::TextRun placeholder;
                            placeholder.text.assign(static_cast<std::size_t>(count), L'\u00A0');
                            placeholder.font = bodyFont;
                            placeholder.color = lineColor;
                            placeholder.mathId = static_cast<int>(pendingInlineMath.size());
                            placeholder.linkUrl = run.linkUrl;
                            placeholder.mathSourceStart = run.mathSourceStart;
                            placeholder.mathSourceEnd = run.mathSourceEnd;
                            placeholder.mathContentStart = run.mathContentStart;
                            placeholder.mathContentEnd = run.mathContentEnd;
                            placeholder.mathDisplay = run.mathDisplay;
                            placeholder.mathMultiline = run.mathMultiline;
                            pendingInlineMath.push_back({ formula });
                            runs.push_back(std::move(placeholder));
                            continue;
                        }
                    }
                    font = inlineMathFont;
                    color = lineColor;
                    underline = false;
                }

                ZufyUI::TextRun textRun;
                textRun.text = run.text;
                textRun.font = font;
                textRun.color = color;
                textRun.underline = underline;
                textRun.strikethrough = strikethrough;
                textRun.linkUrl = run.linkUrl;
                textRun.markerPrefix = run.style.marker;
                textRun.mathSourceStart = run.mathSourceStart;
                textRun.mathSourceEnd = run.mathSourceEnd;
                textRun.mathContentStart = run.mathContentStart;
                textRun.mathContentEnd = run.mathContentEnd;
                textRun.mathDisplay = run.mathDisplay;
                textRun.mathMultiline = run.mathMultiline;
                textRun.sourceStart = run.sourceStart;
                textRun.sourceEnd = run.sourceEnd;
                textRun.footnoteRef = run.style.footnoteRef;
                if (run.style.code && line.style != PreviewLineStyle::CODE && !run.style.codeLabel)
                {
                    textRun.background = previewFill;
                }
                if (run.style.highlight)
                {
                    textRun.background = highlightColor;
                }
                runs.push_back(std::move(textRun));
            }

            if (line.style == PreviewLineStyle::CODE)
            {
                // 代码正文行距略紧凑于 1.5 倍正文行距，配合卡片头部形成清晰的代码区块节奏（不小于字形高度）。
                for (ZufyUI::TextRun& piece : runs)
                {
                    piece.lineHeightScale = 0.82f;
                }
            }
            if (line.style == PreviewLineStyle::HORIZONTAL_RULE)
            {
                // 分割线改由控件按设计稿矢量绘制（横线 + 居中菱形），文本仅留透明占位。
                runs.clear();
                ZufyUI::TextRun ruleSpacer;
                ruleSpacer.text = L" ";
                ruleSpacer.font = bodyFont;
                ruleSpacer.color = ZufyUI::Color(0.0f, 0.0f, 0.0f, 0.0f);
                runs.push_back(std::move(ruleSpacer));
            }

            if (!runs.empty()
                && (line.style == PreviewLineStyle::HEADING_2
                    || line.style == PreviewLineStyle::HEADING_3))
            {
                ZufyUI::TextRun bar;
                bar.text = L"\u258E ";
                bar.font = lineFont;
                bar.color = accentColor;
                runs.insert(runs.begin(), std::move(bar));
            }

            if (runs.empty())
            {
                ZufyUI::TextRun blankRun;
                blankRun.text = L" ";
                blankRun.font = lineFont;
                blankRun.color = lineColor;
                runs.push_back(std::move(blankRun));
            }

            const int firstLineIndex = static_cast<int>(lines.size());
            firstOutputLine[lineIndex] = firstLineIndex;
            if (line.style == PreviewLineStyle::DETAILS_SUMMARY
                && line.detailsOffset != std::string::npos)
            {
                out.detailsMarkers[firstLineIndex] = line.detailsOffset;
            }
            // 空行压缩规则：正文段落 / 列表 / 标题之间的空行保持紧凑（接近零高）；
            // 表格、引用块、代码块属于结构化块，其前后必须保留完整的一行空行间隔，
            // 禁止与相邻正文直接紧贴。
            bool preserveBlank = false;
            if (line.style == PreviewLineStyle::BLANK)
            {
                const auto isSeparatedBlock = [](PreviewLineStyle style)
                {
                    return style == PreviewLineStyle::TABLE
                        || style == PreviewLineStyle::TABLE_HEADER
                        || style == PreviewLineStyle::QUOTE
                        || style == PreviewLineStyle::CODE;
                };
                std::size_t previous = lineIndex;
                while (previous > 0
                    && model.lines[previous - 1].style == PreviewLineStyle::BLANK)
                {
                    --previous;
                }
                std::size_t next = lineIndex + 1;
                while (next < model.lines.size()
                    && model.lines[next].style == PreviewLineStyle::BLANK)
                {
                    ++next;
                }
                const bool adjacentRule = (previous > 0
                        && model.lines[previous - 1].style == PreviewLineStyle::HORIZONTAL_RULE)
                    || (next < model.lines.size()
                        && model.lines[next].style == PreviewLineStyle::HORIZONTAL_RULE);
                if (!adjacentRule)
                {
                    preserveBlank = (previous > 0
                            && isSeparatedBlock(model.lines[previous - 1].style))
                        || (next < model.lines.size()
                            && isSeparatedBlock(model.lines[next].style));
                }
            }
            const float blankGapScale = line.style == PreviewLineStyle::BLANK
                ? (preserveBlank ? 1.0f : 0.01f) : 1.0f;
            if (blankGapScale != 1.0f)
            {
                for (ZufyUI::TextRun& piece : runs)
                {
                    piece.lineHeightScale = blankGapScale;
                }
            }
            if (taskRunStart >= 0 && line.taskMarkerOffset != std::string::npos)
            {
                out.taskMarkers[firstLineIndex] = { line.taskMarkerOffset, taskRunStart,
                    taskRunLength };
            }
            if (line.style == PreviewLineStyle::TABLE || line.style == PreviewLineStyle::TABLE_HEADER)
            {
                // 表格行不参与换行：每个单元格行必须严格占一个视觉行，网格才能对齐；
                // 单元格内容由表格渲染器在列宽内自动换行。
                lines.push_back(std::move(runs));
            }
            else
            {
                // 按卡片内真实文字显示区域宽度折行（隐藏行号，预留 4px 文本内边距、
                // 右侧纵向滚动条宽度与 4px 安全边距）；代码块长行同样换行，避免右侧内容被裁切遮挡。
                // 按钮已移至独立头部栏，代码正文不再预留按钮宽度，仅留卡片右缘内边距。
                const float codeCardRightReserve = line.style == PreviewLineStyle::CODE
                    ? 20.0f : 0.0f;
                // 引用块：文字需为底色外留白与块内右内边距让出空间，避免延伸到引用块右缘。
                const float quoteRightReserve = line.quoteDepth > 0
                    ? kQuoteOuterInset + kQuoteInnerPadX
                    : 0.0f;
                // 预留 20px（而非 16px）：预览纵向滚动条为浮层，TextEdit 仍按其宽度计算横向溢出阈值，
                // 多留 4px 可避免贴边折行的正文误触发底部横向滚动条。
                const float availableWidth = arrangedWidth - 20.0f
                    - codeCardRightReserve - quoteRightReserve;
                const bool allowListIndent = line.style != PreviewLineStyle::CODE
                    && line.style != PreviewLineStyle::MATH_DISPLAY;
                std::vector<std::vector<ZufyUI::TextRun>> wrapped =
                    WrapPreviewRuns(runs, availableWidth, bodyFont, allowListIndent,
                        line.quoteDepth > 0, style.markdown);
                for (std::size_t wrappedIndex = 0; wrappedIndex < wrapped.size(); ++wrappedIndex)
                {
                    std::vector<ZufyUI::TextRun>& wrappedLine = wrapped[wrappedIndex];
                    if (line.style == PreviewLineStyle::MATH_DISPLAY && !wrappedLine.empty())
                    {
                        // 块级公式居中显示：按实际宽度在左侧补空格。
                        std::wstring formulaText;
                        for (const ZufyUI::TextRun& piece : wrappedLine)
                        {
                            formulaText += piece.text;
                        }
                        const float textWidth = MeasurePreviewTextWidth(formulaText, displayMathFont);
                        const float spaceWidth = MeasurePreviewSpaceWidth(displayMathFont);
                        if (spaceWidth > 0.5f && textWidth < availableWidth)
                        {
                            const int padCount = std::clamp(
                                static_cast<int>(std::lround((availableWidth - textWidth)
                                    / (spaceWidth * 2.0f))), 0, 200);
                            if (padCount > 0)
                            {
                                std::wstring padding(static_cast<std::size_t>(padCount), L' ');
                                ZufyUI::TextRun padRun;
                                padRun.text = std::move(padding);
                                padRun.font = displayMathFont;
                                padRun.color = lineColor;
                                wrappedLine.insert(wrappedLine.begin(), std::move(padRun));
                            }
                        }
                    }
                    lines.push_back(std::move(wrappedLine));
                    if (line.sourceStart != std::string::npos)
                    {
                        out.lineSourceOffsets[static_cast<int>(lines.size()) - 1]
                            = line.sourceStart;
                    }
                    if (line.style == PreviewLineStyle::HORIZONTAL_RULE)
                    {
                        horizontalRuleLines.push_back(static_cast<int>(lines.size()) - 1);
                    }
                }
            }

            // 记录实际输出行中的链接区间：按文本 Run 扫描，天然适配折行、表格与标题前缀。
            if (language == TextLanguage::MARKDOWN)
            {
                for (int outputLine = firstLineIndex;
                    outputLine < static_cast<int>(lines.size()); ++outputLine)
                {
                    int column = 0;
                    std::vector<PreviewLinkRange> ranges;
                    for (const ZufyUI::TextRun& textRun : lines[static_cast<std::size_t>(outputLine)])
                    {
                        if (!textRun.linkUrl.empty() && !textRun.text.empty())
                        {
                            ranges.push_back({ column, static_cast<int>(textRun.text.size()),
                                textRun.linkUrl });
                        }
                        column += static_cast<int>(textRun.text.size());
                    }
                    if (!ranges.empty())
                    {
                        out.linkRanges[outputLine] = std::move(ranges);
                    }
                }
            }

            if (line.blockId >= 0 && static_cast<int>(lines.size()) > firstLineIndex)
            {
                const int lastLineIndex = static_cast<int>(lines.size()) - 1;
                if (!bandRanges.empty() && bandRanges.back().blockId == line.blockId
                    && bandRanges.back().lastLine + 1 == firstLineIndex)
                {
                    bandRanges.back().lastLine = lastLineIndex;
                }
                else
                {
                    bandRanges.push_back({ line.blockId, firstLineIndex, lastLineIndex });
                }
            }
            // 折叠代码块展示完前 3 行后追加底部提示占位行：视觉上的「展开全部」胶囊由 DrawEmbedded 绘制。
            if (codeFolded && codeContentOrdinal == kFoldedCodePreviewLines - 1)
            {
                ZufyUI::TextRun footerSpacer;
                footerSpacer.text = L" ";
                footerSpacer.font = monoFont;
                footerSpacer.color = codeColor;
                const int footerLine = static_cast<int>(lines.size());
                lines.push_back({ footerSpacer });
                const auto codeAnchor = codeAnchorByBlock.find(line.blockId);
                if (codeAnchor != codeAnchorByBlock.end())
                {
                    out.lineSourceOffsets[footerLine] = codeAnchor->second;
                }
                if (!bandRanges.empty() && bandRanges.back().blockId == line.blockId
                    && bandRanges.back().lastLine + 1 == footerLine)
                {
                    bandRanges.back().lastLine = footerLine;
                }
                else
                {
                    bandRanges.push_back({ line.blockId, footerLine, footerLine });
                }
                codeFooterLineByBlock[line.blockId] = footerLine;
                codeFooterOutputLines.push_back(footerLine);
            }
        }

        // 引用块背景带：一级与嵌套引用共用主题配色。一级引用按 quoteId 覆盖整块背景与左侧引用线；
        // 嵌套层级按深度单独生成内缩引用线，保留层级差异而不是把样式拉平。
        std::vector<BlockBandRange> quoteRanges;
        int maxQuoteDepth = 0;
        for (const PreviewLine& line : model.lines)
        {
            maxQuoteDepth = std::max(maxQuoteDepth, line.quoteDepth);
        }
        for (int depth = 1; depth <= maxQuoteDepth; ++depth)
        {
            for (std::size_t i = 0; i < model.lines.size(); ++i)
            {
                const PreviewLine& modelLine = model.lines[i];
                if (modelLine.quoteId < 0 || modelLine.quoteDepth < depth
                    || firstOutputLine[i] < 0)
                {
                    continue;
                }
                const int first = firstOutputLine[i];
                int last = static_cast<int>(lines.size()) - 1;
                for (std::size_t j = i + 1; j < model.lines.size(); ++j)
                {
                    if (firstOutputLine[j] >= 0)
                    {
                        last = firstOutputLine[j] - 1;
                        break;
                    }
                }
                if (last < first)
                {
                    continue;
                }
                if (!quoteRanges.empty() && quoteRanges.back().blockId == modelLine.quoteId
                    && quoteRanges.back().quoteDepth == depth
                    && quoteRanges.back().lastLine + 1 == first)
                {
                    quoteRanges.back().lastLine = last;
                }
                else
                {
                    quoteRanges.push_back({ modelLine.quoteId, first, last, depth });
                }
            }
        }


        for (int lineIndex = 0; lineIndex < static_cast<int>(lines.size()); ++lineIndex)
        {
            int column = 0;
            std::vector<PreviewMathRange> ranges;
            for (const ZufyUI::TextRun& textRun : lines[static_cast<std::size_t>(lineIndex)])
            {
                if (textRun.mathSourceStart != std::string::npos)
                {
                    ranges.push_back({ column, static_cast<int>(textRun.text.size()),
                        textRun.mathSourceStart, textRun.mathSourceEnd,
                        textRun.mathContentStart, textRun.mathContentEnd,
                        textRun.mathDisplay, textRun.mathMultiline });
                }
                column += static_cast<int>(textRun.text.size());
            }
            if (!ranges.empty())
            {
                out.mathRanges[lineIndex] = std::move(ranges);
            }
        }

        // 记录逐行纯文本：供纯文本渲染视图点击定位源码使用
        out.plainLines.clear();
        out.plainLines.reserve(lines.size());
        for (const std::vector<ZufyUI::TextRun>& lineRuns : lines)
        {
            std::wstring plain;
            for (const ZufyUI::TextRun& textRun : lineRuns)
            {
                plain += textRun.text;
            }
            out.plainLines.push_back(std::move(plain));
        }
        // 行内公式占位：按折行后的最终行计算文本偏移，供叠绘排版公式。
        if (!pendingInlineMath.empty())
        {
            for (int lineIndex = 0; lineIndex < static_cast<int>(lines.size()); ++lineIndex)
            {
                const std::vector<ZufyUI::TextRun>& lineRuns =
                    lines[static_cast<std::size_t>(lineIndex)];
                bool hasMath = false;
                for (const ZufyUI::TextRun& textRun : lineRuns)
                {
                    if (textRun.mathId >= 0)
                    {
                        hasMath = true;
                        break;
                    }
                }
                if (!hasMath)
                {
                    continue;
                }
                float x = 0.0f;
                for (const ZufyUI::TextRun& textRun : lineRuns)
                {
                    if (textRun.mathId >= 0
                        && textRun.mathId < static_cast<int>(pendingInlineMath.size()))
                    {
                        embeddedMath.push_back({ lineIndex, x, false,
                            pendingInlineMath[static_cast<std::size_t>(textRun.mathId)].formula });
                    }
                    x += MeasurePreviewTextWidth(textRun.text, textRun.font);
                }
            }
        }

        // 块级公式在主循环内入列、行内公式在循环后追加，合并后须按行号重排：
        // DrawEmbedded 依赖行号升序做二分裁剪，乱序会让首屏后续行内公式被提前截断而漏绘。
        std::stable_sort(embeddedMath.begin(), embeddedMath.end(),
            [](const PreviewEmbeddedMath& a, const PreviewEmbeddedMath& b)
            {
                return a.line < b.line;
            });

        // 列表符号占位：仅对真正含符号的预览行测量 Run 宽度，并缓存符号宽度供每帧绘制复用。
        for (int lineIndex = 0; lineIndex < static_cast<int>(lines.size()); ++lineIndex)
        {
            const std::vector<ZufyUI::TextRun>& lineRuns =
                lines[static_cast<std::size_t>(lineIndex)];
            bool hasBullet = false;
            std::size_t lastBullet = 0;
            for (std::size_t k = 0; k < lineRuns.size(); ++k)
            {
                if (lineRuns[k].bulletOverlay && !lineRuns[k].text.empty())
                {
                    hasBullet = true;
                    lastBullet = k;
                }
            }
            if (!hasBullet)
            {
                continue;
            }
            float x = 0.0f;
            for (std::size_t k = 0; k <= lastBullet; ++k)
            {
                const ZufyUI::TextRun& textRun = lineRuns[k];
                const float width = MeasurePreviewTextWidth(textRun.text, textRun.font);
                if (textRun.bulletOverlay && !textRun.text.empty())
                {
                    embeddedBullets.push_back({ lineIndex, x, width, textRun.text,
                        textRun.font, textRun.color });
                }
                x += width;
            }
        }

        // 任务复选框占位：按最终输出行计算偏移，由预览控件矢量叠绘固定尺寸方框。
        std::vector<PreviewEmbeddedCheckbox> embeddedCheckboxes;
        for (int lineIndex = 0; lineIndex < static_cast<int>(lines.size()); ++lineIndex)
        {
            const std::vector<ZufyUI::TextRun>& lineRuns =
                lines[static_cast<std::size_t>(lineIndex)];
            bool hasTaskCheckbox = false;
            for (const ZufyUI::TextRun& textRun : lineRuns)
            {
                if (textRun.taskCheckbox)
                {
                    hasTaskCheckbox = true;
                    break;
                }
            }
            if (!hasTaskCheckbox)
            {
                continue;   // 无复选框的行无需逐 Run 测量宽度（大文档分块转换的主要开销）
            }
            float x = 0.0f;
            for (const ZufyUI::TextRun& textRun : lineRuns)
            {
                const float width = MeasurePreviewTextWidth(textRun.text, textRun.font);
                if (textRun.taskCheckbox)
                {
                    embeddedCheckboxes.push_back({ lineIndex, x, 16.0f,
                        textRun.taskChecked });
                }
                x += width;
            }
        }

        std::vector<float> lineMinHeights(lines.size(), 0.0f);
        for (int ruleLine : horizontalRuleLines)
        {
            if (ruleLine >= 0 && ruleLine < static_cast<int>(lineMinHeights.size()))
            {
                // 分割线行盒留出上下留白（参考设计稿：约半行高的上间距与下间距）。
                lineMinHeights[static_cast<std::size_t>(ruleLine)] = std::max(
                    lineMinHeights[static_cast<std::size_t>(ruleLine)], 56.0f);
            }
        }
        for (int footerLine : codeFooterOutputLines)
        {
            if (footerLine >= 0 && footerLine < static_cast<int>(lineMinHeights.size()))
            {
                lineMinHeights[static_cast<std::size_t>(footerLine)] = std::max(
                    lineMinHeights[static_cast<std::size_t>(footerLine)], 36.0f);
            }
        }
        for (int headerLine : codeHeaderOutputLines)
        {
            if (headerLine >= 0 && headerLine < static_cast<int>(lineMinHeights.size()))
            {
                lineMinHeights[static_cast<std::size_t>(headerLine)] = std::max(
                    lineMinHeights[static_cast<std::size_t>(headerLine)], kCodeHeaderLineMinHeight);
            }
        }
        for (const PreviewEmbeddedImage& item : embeddedImages)
        {
            if (item.line >= 0 && item.line < static_cast<int>(lineMinHeights.size()))
            {
                lineMinHeights[static_cast<std::size_t>(item.line)] = std::max(
                    lineMinHeights[static_cast<std::size_t>(item.line)], item.height + 12.0f);
            }
        }
        for (const PreviewEmbeddedDiagram& item : embeddedDiagrams)
        {
            if (item.line >= 0 && item.line < static_cast<int>(lineMinHeights.size()))
            {
                lineMinHeights[static_cast<std::size_t>(item.line)] = std::max(
                    lineMinHeights[static_cast<std::size_t>(item.line)],
                    item.layout.height + 16.0f);
            }
        }
        for (const PreviewEmbeddedSequence& item : embeddedSequences)
        {
            if (item.line >= 0 && item.line < static_cast<int>(lineMinHeights.size()))
            {
                lineMinHeights[static_cast<std::size_t>(item.line)] = std::max(
                    lineMinHeights[static_cast<std::size_t>(item.line)],
                    item.layout.height + 16.0f);
            }
        }
        for (const PreviewEmbeddedMath& item : embeddedMath)
        {
            if (item.line >= 0 && item.line < static_cast<int>(lineMinHeights.size()))
            {
                const float required = item.display
                    ? item.formula.ascent + item.formula.descent + 18.0f
                    : item.formula.ascent + item.formula.descent + 4.0f;
                lineMinHeights[static_cast<std::size_t>(item.line)] = std::max(
                    lineMinHeights[static_cast<std::size_t>(item.line)], required);
            }
        }
        if (hasActiveInlineCard && inlineCardLine >= 0
            && inlineCardLine < static_cast<int>(lineMinHeights.size()))
        {
            lineMinHeights[static_cast<std::size_t>(inlineCardLine)] = std::max(
                lineMinHeights[static_cast<std::size_t>(inlineCardLine)],
                style.inlineCardHeight + kInlineCardLinePad * 2.0f);
        }
        std::vector<ZufyUI::RichLineBand> bands;
        bands.reserve(bandRanges.size() + quoteRanges.size());
        const float quoteSpaceWidth = MeasurePreviewSpaceWidth(bodyFont);
        // 嵌套引用线相对上一级的内缩量与正文前缀保持一致（每层 5 个空格宽）。
        const float quoteIndentStep = quoteSpaceWidth > 0.5f
            ? quoteSpaceWidth * 5.0f : 21.0f;
        for (const BlockBandRange& range : bandRanges)
        {
            ZufyUI::RichLineBand band;
            band.firstLine = range.firstLine;
            band.lastLine = range.lastLine;
            band.fill = codeCardFill;
            band.border = codeCardBorder;
            band.borderWidth = 1.0f;
            band.radius = kCodeCardRadius;
            band.padTop = kCodeCardPadTop;
            band.padBottom = kCodeCardPadBottom;
            band.insetLeft = kCodeCardInsetLeft;
            band.insetRight = kCodeCardInsetRight;
            bands.push_back(std::move(band));
        }
        for (const BlockBandRange& range : quoteRanges)
        {
            const bool nestedQuote = range.quoteDepth > 1;
            ZufyUI::RichLineBand band;
            band.firstLine = range.firstLine;
            band.lastLine = range.lastLine;
            if (!nestedQuote)
            {
                band.fill = quoteFill;
            }
            band.leftBar = quoteBar;
            band.leftBarWidth = 3.0f;
            band.radius = 4.0f;
            band.padTop = 6.0f;
            band.padBottom = 6.0f;
            // 底色相对正文列左右各内缩 kQuoteOuterInset；右缘按内容总宽对齐，不受滚动条显隐影响。
            band.insetLeft = kQuoteTextLeft + kQuoteOuterInset + (nestedQuote
                ? quoteIndentStep * static_cast<float>(range.quoteDepth - 1) : 0.0f);
            band.insetRight = kQuoteTextRight + kQuoteOuterInset;
            band.alignRightToContent = true;
            bands.push_back(std::move(band));
        }
        std::vector<ZufyUI::RichTableGrid> grids;
        grids.reserve(model.tables.size());
        for (std::size_t tableIndex = 0; tableIndex < model.tables.size(); ++tableIndex)
        {
            const PreviewTableGrid& table = model.tables[tableIndex];
            if (table.firstLine < 0
                || table.firstLine >= static_cast<int>(firstOutputLine.size()))
            {
                continue;
            }
            const int outputFirst = firstOutputLine[static_cast<std::size_t>(table.firstLine)];
            if (outputFirst < 0)
            {
                continue;
            }
            ZufyUI::RichTableGrid grid;
            grid.firstLine = outputFirst;
            grid.rowCount = table.rowCount;
            grid.headerRows = table.headerRows;
            grid.prefixChars = table.prefixChars;
            grid.columnCells = table.columnCells;
            grid.rowCellChars = table.rowCellChars;
            grid.horizontal = table.horizontal;
            grid.vertical = table.vertical;
            grid.lineColor = tableStyle.border;
            grid.headerFill = tableStyle.headerBackground;
            grid.zebraFill = tableStyle.zebraBackground;
            grid.lineWidth = tableStyle.lineWidth;
            grid.bodyFont = tableCellFont;
            grid.headerFont = tableHeaderFont;
            grid.bodyFill = tableStyle.bodyBackground;
            grid.headerTextColor = tableStyle.headerText;
            grid.bodyTextColor = tableStyle.bodyText;
            grid.cellPaddingX = tableStyle.cellPaddingX;
            grid.cellPaddingY = tableStyle.cellPaddingY;
            grid.rowMinHeight = tableStyle.minRowHeight;
            grid.cornerRadius = tableStyle.cornerRadius;
            grid.tableWidthRatio = tableStyle.tableWidthRatio;
            grid.tableId = tableIdBase + static_cast<int>(tableIndex);
            grid.interactive = table.sourceStart != std::string::npos;
            grid.appendButtonBg = tableStyle.appendBackground;
            grid.appendButtonHoverBg = tableStyle.appendHoverBackground;
            grid.appendButtonText = tableStyle.appendText;
            grid.appendButtonExtent = tableStyle.appendButtonExtent;
            grid.appendButtonInset = tableStyle.appendButtonInset;
            grid.appendActivationBand = tableStyle.appendActivationBand;

            const int columns = table.columnCount;
            if (columns > 0 && table.rowCount > 0)
            {
                grid.cells.reserve(static_cast<std::size_t>(table.rowCount)
                    * static_cast<std::size_t>(columns));
                for (int row = 0; row < table.rowCount; ++row)
                {
                    const bool headerRow = row < table.headerRows;
                    for (int column = 0; column < columns; ++column)
                    {
                        ZufyUI::RichTableCell target;
                        const std::size_t cellIndex = static_cast<std::size_t>(row)
                            * static_cast<std::size_t>(columns)
                            + static_cast<std::size_t>(column);
                        if (cellIndex >= table.cells.size())
                        {
                            target.covered = true;
                            grid.cells.push_back(std::move(target));
                            continue;
                        }

                        const PreviewTableCell& source = table.cells[cellIndex];
                        target.covered = source.covered;
                        target.hspan = source.hspan;
                        target.vspan = source.vspan;
                        if (!source.covered)
                        {
                            target.runs.reserve(source.runs.size());
                            for (const PreviewRun& run : source.runs)
                            {
                                if (run.text.empty())
                                {
                                    continue;
                                }
                                ZufyUI::TextRun textRun;
                                textRun.text = run.text;
                                textRun.font = headerRow ? tableHeaderFont : tableCellFont;
                                textRun.color = headerRow
                                    ? tableStyle.headerText
                                    : tableStyle.bodyText;
                                if (run.style.strong)
                                {
                                    textRun.font.weight = DWRITE_FONT_WEIGHT_BOLD;
                                }
                                if (run.style.emphasis)
                                {
                                    textRun.font.style = DWRITE_FONT_STYLE_ITALIC;
                                }
                                if (run.style.code)
                                {
                                    textRun.font = tableCodeFont;
                                    textRun.color = tableStyle.codeText;
                                    textRun.background = previewFill;
                                }
                                if (run.style.link)
                                {
                                    textRun.color = tableStyle.headerText;
                                    textRun.underline = true;
                                }
                                if (run.style.strikethrough)
                                {
                                    textRun.strikethrough = true;
                                }
                                if (run.style.footnoteRef)
                                {
                                    textRun.font.size = std::max(7.0f, textRun.font.size * 0.78f);
                                    textRun.font.weight = DWRITE_FONT_WEIGHT_BOLD;
                                }
                                if (run.style.marker)
                                {
                                    textRun.color = tableStyle.mutedText;
                                }
                                if (run.style.highlight)
                                {
                                    textRun.background = highlightColor;
                                }
                                if (run.style.textColor != 0)
                                {
                                    const uint32_t backdrop = run.style.highlight
                                        ? highlightRgb
                                        : resolvedTheme.surface;
                                    textRun.color = UiColor(EnsureReadableContrast(
                                        run.style.textColor, backdrop));
                                }
                                target.runs.push_back(std::move(textRun));
                            }
                            switch (source.alignment)
                            {
                            case PreviewTableAlignment::CENTER:
                                target.alignment = 0.5f;
                                break;
                            case PreviewTableAlignment::RIGHT:
                                target.alignment = 1.0f;
                                break;
                            case PreviewTableAlignment::LEFT:
                                target.alignment = 0.0f;
                                break;
                            default:
                                // Velora：表头默认居中，正文默认左对齐
                                target.alignment = headerRow ? 0.5f : 0.0f;
                                break;
                            }
                        }
                        grid.cells.push_back(std::move(target));
                    }
                }
            }
            grids.push_back(std::move(grid));
        }
        std::vector<PreviewRevealBlock> revealBlocks;
        revealBlocks.reserve(grids.size() + bandRanges.size());
        for (std::size_t i = 0; i < grids.size(); ++i)
        {
            if (grids[i].firstLine >= 0 && grids[i].rowCount > 0)
            {
                revealBlocks.push_back({ 200000 + static_cast<int>(i), grids[i].firstLine,
                    grids[i].firstLine + grids[i].rowCount - 1, 0.0f, 0.0f, 8.0f });
            }
        }
        std::vector<PreviewEmbeddedCode> embeddedCodes;
        embeddedCodes.reserve(bandRanges.size());
        for (const BlockBandRange& range : bandRanges)
        {
            const auto found = codeTextByBlock.find(range.blockId);
            if (found != codeTextByBlock.end())
            {
                const int totalLines = codeLineCountByBlock[range.blockId];
                const bool foldable = totalLines > kFoldedCodePreviewLines;
                const bool folded = foldable && expandedCodeBlocks_.count(range.blockId) == 0;
                const auto footerIt = codeFooterLineByBlock.find(range.blockId);
                const int footerLine = (folded && footerIt != codeFooterLineByBlock.end())
                    ? footerIt->second : -1;
                const auto labelIt = codeHeaderLabelByBlock.find(range.blockId);
                const std::wstring headerLabel = labelIt != codeHeaderLabelByBlock.end()
                    ? labelIt->second : std::wstring{};
                embeddedCodes.push_back({ range.firstLine, range.lastLine, found->second,
                    range.blockId, folded, foldable, totalLines,
                    folded ? totalLines - kFoldedCodePreviewLines : 0, footerLine, headerLabel,
                    codeCardFill, codeCardBorder });
                revealBlocks.push_back({ 100000 + range.blockId, range.firstLine, range.lastLine,
                    kCodeCardPadTop, kCodeCardPadBottom, kCodeCardRadius });
            }
        }
        out.tables = model.tables;
        out.embeddedCheckboxes = std::move(embeddedCheckboxes);
        out.horizontalRuleLines = std::move(horizontalRuleLines);
        out.lineMinHeights = std::move(lineMinHeights);
        out.bands = std::move(bands);
        out.grids = std::move(grids);
        out.embeddedCodes = std::move(embeddedCodes);
        out.revealBlocks = std::move(revealBlocks);
        out.inlineCardLine = inlineCardLine;
        out.hasInlineCard = hasActiveInlineCard;

        // 大纲标题：只收集层级、文本与相对行号，源码行由调用方按出现顺序配对。
        for (std::size_t i = 0; i < model.lines.size(); ++i)
        {
            const PreviewLine& line = model.lines[i];
            int level = 0;
            switch (line.style)
            {
            case PreviewLineStyle::HEADING_1: level = 1; break;
            case PreviewLineStyle::HEADING_2: level = 2; break;
            case PreviewLineStyle::HEADING_3: level = 3; break;
            case PreviewLineStyle::HEADING_4: level = 4; break;
            case PreviewLineStyle::HEADING_5: level = 5; break;
            case PreviewLineStyle::HEADING_6: level = 6; break;
            default: continue;
            }
            OutlineEntry entry;
            entry.level = level;
            for (const PreviewRun& run : line.runs)
            {
                entry.text += run.text;
            }
            entry.previewLine = firstOutputLine[i] >= 0 ? firstOutputLine[i] : 0;
            entry.sourceLine = -1;
            out.headings.push_back(std::move(entry));
        }
        return out;
    }

    void App::ApplyPreviewConverted(PreviewConverted&& out, const PreviewRenderStyle& style,
        int lineOffset, bool append, bool documentChanged,
        const PreviewScrollAnchor* scrollAnchor, float previousOffset)
    {
        auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
        std::unique_lock<std::recursive_mutex> previewUpdateLock;
        if (preview)
        {
            previewUpdateLock = preview->LockForPreviewUpdate();
        }
        bool inlineCardLost = false;
        if (!append)
        {
            // 折行已在构建 lines 时按实际字体度量完成；控件保持 NoWrap 以精确绘制多色 Run。
            previewEdit_->SetWrapMode(ZufyUI::TextEdit::WrapMode::NoWrap);
            previewEdit_->SetBaseFont(style.bodyFont);
            previewEdit_->SetBackgroundColor(style.surface);
            previewEdit_->SetTextColor(style.textColor);
            previewEdit_->SetSelectionColor(style.selectionColor);
            previewEdit_->SetBorderColor(style.surface);

            if (out.lines.empty())
            {
                std::vector<ZufyUI::TextRun> placeholder;
                ZufyUI::TextRun run;
                run.text = L"在左侧输入内容，这里会实时显示预览。";
                run.font = style.bodyFont;
                run.color = style.secondaryColor;
                placeholder.push_back(std::move(run));
                out.lines.push_back(std::move(placeholder));
                out.plainLines.push_back(L"在左侧输入内容，这里会实时显示预览。");
            }
            previewEdit_->SetRichText(out.lines);
            if (preview)
            {
                preview->SetLineMinHeights(std::move(out.lineMinHeights));
            }
            else
            {
                previewEdit_->SetRichLineMinHeights(std::move(out.lineMinHeights));
            }
            previewEdit_->SetRichLineBands(std::move(out.bands));
            previewEdit_->SetRichTableGrids(std::move(out.grids));

            previewTaskMarkers_ = std::move(out.taskMarkers);
            previewLinks_ = std::move(out.linkRanges);
            previewMathRanges_ = std::move(out.mathRanges);
            previewMermaidRanges_ = std::move(out.mermaidRanges);
            previewDetailsMarkers_ = std::move(out.detailsMarkers);
            previewLineSourceOffsets_ = std::move(out.lineSourceOffsets);
            previewPlainLines_ = std::move(out.plainLines);
            previewTables_ = std::move(out.tables);

            if (preview)
            {
                if (documentChanged)
                {
                    preview->SetActiveCodeBlockId(-1);
                }
                preview->SetEmbeddedBlocks(std::move(out.embeddedImages), std::move(out.embeddedDiagrams),
                    std::move(out.embeddedSequences), std::move(out.embeddedMath),
                    std::move(out.embeddedBullets), std::move(out.embeddedCodes),
                    std::move(out.embeddedCheckboxes), std::move(out.horizontalRuleLines));
                if (out.hasInlineCard && out.inlineCardLine >= 0)
                {
                    inlineEdit_.cardLine = out.inlineCardLine;
                    PreviewInlineCard card;
                    if (inlineEdit_.blockEdit)
                    {
                        card = BuildBlockEditCard(inlineSourceEdit_->GetText(),
                            inlineEdit_.blockLabel, out.inlineCardLine);
                    }
                    else
                    {
                        card = BuildInlineCardForSource(inlineSourceEdit_->GetText(),
                            inlineEdit_.kind,
                            std::max(80.0f, style.arrangedWidth - 16.0f - 2.0f * kInlineCardPadX),
                            out.inlineCardLine);
                    }
                    StyleInlineSourceEditor();
                    preview->SetInlineCard(std::move(card), inlineSourceEdit_->GetText());
                }
                else
                {
                    preview->ClearInlineCard();
                    inlineCardLost = out.hasInlineCard && out.inlineCardLine < 0;
                }
                // 仅文档切换/首次加载时重置全部区块渐显；主题、排版、尺寸切换保持完成态，避免整页闪烁。
                const bool resetReveal = previewRevealPending_ || documentChanged;
                preview->SetRevealBlocks(std::move(out.revealBlocks), resetReveal);
                previewRevealPending_ = false;
                if (inlineEdit_.active && inlineEdit_.spanEdit)
                {
                    if (!style.markdown || !SyncInlineSpanEdit(*style.markdown, -1))
                        inlineCardLost = true;
                }
            }

            if (pendingPreviewRatio_ >= 0.0f)
            {
                previewEdit_->GetLineTopOffsetY(0);
                previewEdit_->SnapScrollOffsetY(std::clamp(pendingPreviewRatio_, 0.0f, 1.0f)
                    * previewEdit_->GetMaxScrollOffsetY());
                pendingPreviewRatio_ = -1.0f;
            }
            else if (IsSplitScrollSyncActive())
            {
                // 分屏下预览与编辑区共用滚动进度：重建后按编辑区位置重新对齐，
                // 避免内容高度变化后沿用旧偏移导致两侧错位。
                SyncPreviewToEditor();
            }
            else if (documentChanged)
            {
                // 切换文档不沿用上一篇的滚动锚点/比例，新文档从顶部开始阅读。
                previewEdit_->SnapScrollOffsetY(0.0f);
            }
            else if (scrollAnchor != nullptr)
            {
                // 以顶部行内容为锚点恢复阅读位置：主题/字号/宽度切换后即使总高度变化也不跳走。
                RestorePreviewScrollAnchor(*scrollAnchor, previousOffset);
            }
        }
        else
        {
            // 追加：前缀行保持不变，只合并新增分块的索引并测量新增行。
            for (const auto& entry : out.taskMarkers)
            {
                previewTaskMarkers_[entry.first + lineOffset] = entry.second;
            }
            for (auto& entry : out.linkRanges)
            {
                previewLinks_[entry.first + lineOffset] = std::move(entry.second);
            }
            for (auto& entry : out.mathRanges)
            {
                previewMathRanges_[entry.first + lineOffset] = std::move(entry.second);
            }
            for (auto& entry : out.mermaidRanges)
            {
                previewMermaidRanges_[entry.first + lineOffset] = std::move(entry.second);
            }
            for (const auto& entry : out.detailsMarkers)
            {
                previewDetailsMarkers_[entry.first + lineOffset] = entry.second;
            }
            for (const auto& entry : out.lineSourceOffsets)
            {
                previewLineSourceOffsets_[entry.first + lineOffset] = entry.second;
            }
            previewPlainLines_.insert(previewPlainLines_.end(),
                out.plainLines.begin(), out.plainLines.end());
            for (PreviewTableGrid& table : out.tables)
            {
                previewTables_.push_back(std::move(table));
            }
            previewEdit_->AppendRichLines(out.lines, out.bands, out.grids, out.lineMinHeights);
            if (preview)
            {
                preview->AppendEmbeddedBlocks(lineOffset,
                    std::move(out.embeddedImages), std::move(out.embeddedDiagrams),
                    std::move(out.embeddedSequences), std::move(out.embeddedMath),
                    std::move(out.embeddedBullets), std::move(out.embeddedCodes),
                    std::move(out.embeddedCheckboxes), std::move(out.horizontalRuleLines));
                preview->AppendRevealBlocks(std::move(out.revealBlocks), lineOffset);
            }
        }
        if (previewUpdateLock.owns_lock())
        {
            previewUpdateLock.unlock();
        }
        if (inlineCardLost)
        {
            AbandonInlineObjectEdit();
        }
    }

    void App::AppendOutlineHeadings(const std::vector<OutlineEntry>& headings,
        const std::vector<MarkdownHeading>& sourceHeadings, std::size_t& sourceCursor,
        int lineOffset, std::vector<OutlineEntry>& target)
    {
        for (const OutlineEntry& heading : headings)
        {
            OutlineEntry entry = heading;
            entry.previewLine = entry.previewLine >= 0 ? entry.previewLine + lineOffset : -1;
            entry.sourceLine = -1;
            if (sourceCursor < sourceHeadings.size())
            {
                entry.sourceLine = sourceHeadings[sourceCursor].line;
                ++sourceCursor;
            }
            if (entry.text.empty() && entry.sourceLine >= 0)
            {
                for (const MarkdownHeading& source : sourceHeadings)
                {
                    if (source.line == entry.sourceLine)
                    {
                        entry.text = source.text;
                        break;
                    }
                }
            }
            target.push_back(std::move(entry));
        }
    }

    void App::BuildLazyPreview(const TextDocument& document, const PreviewRenderStyle& style,
        const MarkdownRenderOptions& markdownOptions, bool documentChanged,
        const PreviewScrollAnchor& scrollAnchor)
    {
        // 同一文档因主题 / 宽度变化重建时尽量恢复之前已加载的行数，避免阅读位置丢失；
        // 切换文档则从首块开始。
        int restoreLines = 0;
        if (!documentChanged && previewLazy_ && previewLazy_->active
            && previewLazy_->documentIndex == activeIndex_
            && previewLazy_->source == document.text)
        {
            restoreLines = previewLazy_->loadedLines;
        }

        auto lazy = std::make_unique<PreviewLazyState>();
        lazy->active = true;
        lazy->documentIndex = activeIndex_;
        lazy->source = document.text;
        lazy->ranges = planMarkdownPreviewChunks(lazy->source, kPreviewLazyChunkBytes);
        lazy->options = markdownOptions;
        lazy->style = std::make_shared<PreviewRenderStyle>(style);
        lazy->style->markdown = &lazy->source;
        lazy->sourceHeadings = extractMarkdownHeadings(lazy->source);
        lazy->targetLines = restoreLines;
        lazy->scrollAnchor = scrollAnchor;
        lazy->previousOffset = previewEdit_->GetScrollOffsetY();
        scanMarkdownFootnoteDefinitions(lazy->source, lazy->footnotes.defs);
        previewLazy_ = std::move(lazy);

        // 清空控件与行索引，首屏内容由 AppendNextPreviewChunk 逐块追加。
        previewTaskMarkers_.clear();
        previewLinks_.clear();
        previewMathRanges_.clear();
        previewMermaidRanges_.clear();
        previewDetailsMarkers_.clear();
        previewPlainLines_.clear();
        previewSourceLines_.clear();
        previewTables_.clear();

        // 全文档大纲：源码标题全部列出，未加载分块的标题 previewLine 暂为 -1。
        outlineEntries_.clear();
        for (const MarkdownHeading& heading : previewLazy_->sourceHeadings)
        {
            OutlineEntry entry;
            entry.level = heading.level;
            entry.text = heading.text;
            entry.sourceLine = heading.line;
            entry.previewLine = -1;
            outlineEntries_.push_back(std::move(entry));
        }
        outlineDocumentIndex_ = activeIndex_;
        outlineCurrentIndex_ = -2;

        previewEdit_->SetWrapMode(ZufyUI::TextEdit::WrapMode::NoWrap);
        previewEdit_->SetBaseFont(style.bodyFont);
        previewEdit_->SetBackgroundColor(style.surface);
        previewEdit_->SetTextColor(style.textColor);
        previewEdit_->SetSelectionColor(style.selectionColor);
        previewEdit_->SetBorderColor(style.surface);
        previewEdit_->SetRichText({});

        // 同步加载首屏（或重建前已加载的部分），其余分块在滚动到附近时按需追加。
        EnsurePreviewChunksLoaded();

        if (pendingPreviewRatio_ >= 0.0f)
        {
            previewEdit_->GetLineTopOffsetY(0);
            previewEdit_->SnapScrollOffsetY(std::clamp(pendingPreviewRatio_, 0.0f, 1.0f)
                * previewEdit_->GetMaxScrollOffsetY());
            pendingPreviewRatio_ = -1.0f;
        }
        else if (IsSplitScrollSyncActive())
        {
            SyncPreviewToEditor();
        }
        else if (documentChanged)
        {
            previewEdit_->SnapScrollOffsetY(0.0f);
        }
        else
        {
            RestorePreviewScrollAnchor(scrollAnchor, previewLazy_->previousOffset);
        }

        RefreshSidebar();
        previewBuiltDocumentIndex_ = activeIndex_;
        previewNeedsRefresh_ = false;
    }

    bool App::AppendNextPreviewChunk()
    {
        if (!previewLazy_ || !previewLazy_->active || !previewLazy_->style || !previewEdit_)
        {
            return false;
        }
        const bool wasBusy = previewLazyBusy_;
        previewLazyBusy_ = true;
        struct BusyRestore
        {
            bool& flag;
            bool value;
            ~BusyRestore() { flag = value; }
        } busyRestore{ previewLazyBusy_, wasBusy };

        PreviewLazyState& lazy = *previewLazy_;
        if (lazy.nextChunk >= lazy.ranges.size())
        {
            // 全部分块已加载：追加文末脚注汇总区（仅一次）。
            if (lazy.footnotesAppended || lazy.footnotes.order.empty())
            {
                return false;
            }
            lazy.footnotesAppended = true;
            const PreviewDocument section = buildMarkdownFootnoteSection(lazy.footnotes, lazy.options);
            if (section.lines.empty())
            {
                return false;
            }
            PreviewConverted converted = ConvertPreviewModel(section, *lazy.style, lazy.nextTableId);
            lazy.nextTableId += static_cast<int>(section.tables.size());
            const int added = static_cast<int>(converted.lines.size());
            const int offset = lazy.loadedLines;
            ApplyPreviewConverted(std::move(converted), *lazy.style, offset, true, false, nullptr, 0.0f);
            lazy.loadedLines += added;
            return added > 0;
        }

        const MarkdownPreviewChunkRange range = lazy.ranges[lazy.nextChunk];
        const bool firstChunk = lazy.nextChunk == 0;
        const bool lastChunk = lazy.nextChunk + 1 >= lazy.ranges.size();
        MarkdownPreviewChunkModel chunk = buildMarkdownPreviewChunk(lazy.source, range.start,
            range.end, lazy.options, lazy.nextBlockId, lazy.nextQuoteId, &lazy.footnotes);
        lazy.nextBlockId = chunk.nextBlockId;
        lazy.nextQuoteId = chunk.nextQuoteId;
        ++lazy.nextChunk;
        // 块首空行（md4c 为块起始补出的空行）在非首块时裁掉，避免接缝处多出空行；末尾空行仅最后一块裁剪。
        trimPreviewDocumentBlanks(chunk.document, !firstChunk, lastChunk);

        PreviewConverted converted = ConvertPreviewModel(chunk.document, *lazy.style, lazy.nextTableId);
        lazy.nextTableId += static_cast<int>(chunk.document.tables.size());
        AppendOutlineHeadings(converted.headings, lazy.sourceHeadings, lazy.outlineCursor,
            lazy.loadedLines, outlineEntries_);
        const int added = static_cast<int>(converted.lines.size());
        const int offset = lazy.loadedLines;
        ApplyPreviewConverted(std::move(converted), *lazy.style, offset, true, false, nullptr, 0.0f);
        lazy.loadedLines += added;

        if (lastChunk && !lazy.footnotes.order.empty())
        {
            AppendNextPreviewChunk();   // 追加文末脚注汇总区
        }
        return true;
    }

    void App::EnsurePreviewChunksLoaded()
    {
        if (!previewLazy_ || !previewLazy_->active || !previewEdit_ || previewLazyBusy_)
        {
            return;
        }
        const bool wasBusy = previewLazyBusy_;
        previewLazyBusy_ = true;
        struct BusyRestore
        {
            bool& flag;
            bool value;
            ~BusyRestore() { flag = value; }
        } busyRestore{ previewLazyBusy_, wasBusy };

        PreviewLazyState& lazy = *previewLazy_;
        const float viewport = std::max(1.0f, previewEdit_->GetArrangedRect().height);
        const auto previousChunk = lazy.nextChunk;
        for (int guard = 0; guard < 256 && lazy.nextChunk < lazy.ranges.size(); ++guard)
        {
            if (lazy.loadedLines > 0 && lazy.loadedLines >= lazy.targetLines)
            {
                previewEdit_->GetLineTopOffsetY(0);   // 触发度量更新，取得最新内容高度
                const float maxY = previewEdit_->GetMaxScrollOffsetY();
                const float targetY = previewEdit_->GetTargetScrollOffsetY();
                if (targetY + viewport * 2.0f < maxY + viewport)
                {
                    break;   // 视口下方仍有充足内容，暂不加载下一块
                }
            }
            if (!AppendNextPreviewChunk())
            {
                break;
            }
        }
        if (previousChunk != lazy.nextChunk && !previewMatches_.empty())
            UpdatePreviewSearch(false);
    }

    void App::BuildPreview(bool syncFromEditor)
    {
        if (!previewEdit_ || !previewCard_ || !previewCard_->IsVisible())
        {
            return;
        }

        // 预览控件尚未完成布局时不能按固定宽度折行，否则首次进入分屏会提前换行。
        // 保留上一帧，等布局完成后由内容定时器重建。
        const float arrangedWidth = previewEdit_->GetArrangedRect().width;
        if (arrangedWidth <= 100.0f)
        {
            previewNeedsRefresh_ = true;
            if (editor_)
            {
                editor_->ArmContentTimer(120);
            }
            return;
        }

        TextDocument* document = ActiveDocument();
        // 预览仅服务 Markdown；纯文本直接展示原始内容，不参与预览刷新机制。
        if (document == nullptr || document->language != TextLanguage::MARKDOWN)
        {
            return;
        }
        if (editor_ && syncFromEditor)
        {
            document->text = editor_->GetText();
        }
        const bool documentChanged = previewBuiltDocumentIndex_ != activeIndex_;
        if (documentChanged)
        {
            collapsedDetailsOffsets_.clear();
            expandedCodeBlocks_.clear();
        }
        PreviewScrollAnchor scrollAnchor;
        if (!documentChanged && previewCard_ && previewCard_->IsVisible()
            && previewPlainLines_.size() > 0)
        {
            scrollAnchor = CapturePreviewScrollAnchor();
        }

        const PreviewRenderStyle style = BuildPreviewRenderStyle(*document, arrangedWidth);
        MarkdownRenderOptions markdownOptions;
        markdownOptions.preserveLineBreaks = wysiwygEnabled_;
        markdownOptions.collapsedDetails.assign(collapsedDetailsOffsets_.begin(),
            collapsedDetailsOffsets_.end());

        // 大文档：按块懒加载，只渲染首屏附近的分块，其余在滚动到附近时按需追加。
        if (document->text.size() >= kPreviewLazyThresholdBytes && !inlineEdit_.active)
        {
            BuildLazyPreview(*document, style, markdownOptions, documentChanged, scrollAnchor);
            UpdatePreviewSearch(true);
            return;
        }
        previewLazy_.reset();

        const PreviewDocument model = buildMarkdownPreview(document->text, markdownOptions);
        PreviewConverted converted = ConvertPreviewModel(model, style, 0);

        // 纯文本：建立渲染行 → 源码行的单调映射（点按渲染内容定位源码）
        previewSourceLines_.clear();
        if (document->language == TextLanguage::PLAIN_TEXT)
        {
            const std::vector<std::wstring> plainLines = converted.lines.empty()
                ? std::vector<std::wstring>{ L"在左侧输入内容，这里会实时显示预览。" }
                : converted.plainLines;
            std::vector<std::wstring> sourceLines;
            const std::wstring sourceText = text::utf8ToWide(document->text);
            std::size_t lineBegin = 0;
            while (true)
            {
                const std::size_t lineEnd = sourceText.find(L'\n', lineBegin);
                std::wstring lineText = sourceText.substr(lineBegin,
                    (lineEnd == std::wstring::npos ? sourceText.size() : lineEnd) - lineBegin);
                if (!lineText.empty() && lineText.back() == L'\r')
                {
                    lineText.pop_back();
                }
                sourceLines.push_back(std::move(lineText));
                if (lineEnd == std::wstring::npos)
                {
                    break;
                }
                lineBegin = lineEnd + 1;
            }

            int searchFrom = 0;
            int lastMatched = 0;
            previewSourceLines_.reserve(plainLines.size());
            for (const std::wstring& plain : plainLines)
            {
                const std::wstring token = LongestToken(plain);
                if (!token.empty())
                {
                    for (int i = searchFrom; i < static_cast<int>(sourceLines.size()); ++i)
                    {
                        if (sourceLines[static_cast<std::size_t>(i)].find(token) != std::wstring::npos)
                        {
                            lastMatched = i;
                            searchFrom = i + 1;
                            break;
                        }
                    }
                }
                previewSourceLines_.push_back(lastMatched);
            }
        }

        // 右侧悬浮大纲：层级与标题文本来自预览模型，渲染行用于跳转，
        // 源码行用于分屏时把编辑区顶部同步到同一标题。
        const std::vector<MarkdownHeading> sourceHeadings =
            extractMarkdownHeadings(document->text);
        std::vector<OutlineEntry> outline;
        std::size_t sourceCursor = 0;
        AppendOutlineHeadings(converted.headings, sourceHeadings, sourceCursor, 0, outline);

        const float previousOffset = previewEdit_->GetScrollOffsetY();
        ApplyPreviewConverted(std::move(converted), style, 0, false, documentChanged,
            &scrollAnchor, previousOffset);

        outlineEntries_ = std::move(outline);
        outlineDocumentIndex_ = activeIndex_;
        outlineCurrentIndex_ = -2;
        RefreshSidebar();

        previewBuiltDocumentIndex_ = activeIndex_;
        previewNeedsRefresh_ = false;
        UpdatePreviewSearch(true);
    }


    void App::RebuildOutlineFromSource()
    {
        outlineEntries_.clear();
        outlineDocumentIndex_ = activeIndex_;
        const TextDocument* document = ActiveDocument();
        if (!document)
        {
            return;
        }
        for (const MarkdownHeading& heading : extractMarkdownHeadings(document->text))
        {
            OutlineEntry entry;
            entry.level = heading.level;
            entry.text = heading.text;
            entry.sourceLine = heading.line;
            entry.previewLine = -1;
            outlineEntries_.push_back(std::move(entry));
        }
    }

    bool App::IsOutlineCollapsed(int index) const
    {
        if (index < 0 || index >= static_cast<int>(outlineEntries_.size()))
        {
            return false;
        }
        const OutlineEntry& entry = outlineEntries_[static_cast<std::size_t>(index)];
        return outlineCollapsed_.count(
            std::to_wstring(entry.sourceLine) + L"|" + entry.text) > 0;
    }

    int App::ResolveVisibleOutlineEntry(int index) const
    {
        while (index >= 0 && index < static_cast<int>(outlineEntryVisible_.size())
            && !outlineEntryVisible_[static_cast<std::size_t>(index)])
        {
            index = index < static_cast<int>(outlineParent_.size())
                ? outlineParent_[static_cast<std::size_t>(index)] : -1;
        }
        return index >= 0 && index < static_cast<int>(outlineEntryVisible_.size())
            ? index : -1;
    }

    float App::OutlineSidebarTargetWidth() const
    {
        float total = workspaceRow_ ? workspaceRow_->GetArrangedRect().width : 0.0f;
        if (total <= 0.0f && workspace_)
        {
            total = workspace_->GetArrangedRect().width + 200.0f;
        }
        if (total <= 0.0f)
        {
            total = 1000.0f;
        }
        return std::max(160.0f, std::min(240.0f, total * 0.18f));
    }

    void App::RefreshOutline()
    {
        if (!outlineSidebar_ || !outlineList_)
        {
            return;
        }

        const bool previewVisible = previewCard_ && previewCard_->IsVisible();
        if (outlineDocumentIndex_ != activeIndex_ || !previewVisible)
        {
            RebuildOutlineFromSource();
        }
        if (!sidebarState_.IsVisible())
        {
            return;
        }
        outlineSidebar_->SetVisible(true);

        // 标题树：父级为最近一个层级更小的标题，供缩进与折叠使用。
        const std::size_t count = outlineEntries_.size();
        outlineParent_.assign(count, -1);
        outlineChildCount_.assign(count, 0);
        std::vector<int> stack;
        stack.reserve(8);
        for (std::size_t i = 0; i < count; ++i)
        {
            while (!stack.empty()
                && outlineEntries_[static_cast<std::size_t>(stack.back())].level
                    >= outlineEntries_[i].level)
            {
                stack.pop_back();
            }
            if (!stack.empty())
            {
                outlineParent_[i] = stack.back();
                ++outlineChildCount_[static_cast<std::size_t>(stack.back())];
            }
            stack.push_back(static_cast<int>(i));
        }

        std::wstring signature;
        for (const OutlineEntry& entry : outlineEntries_)
        {
            signature += std::to_wstring(entry.level);
            signature += L'|';
            signature += entry.text;
            signature += L'|';
            signature += std::to_wstring(entry.previewLine);
            signature += L'|';
            signature += std::to_wstring(entry.sourceLine);
            signature += L'\n';
        }
        if (signature != outlineSignature_ || !outlineRowsValid_)
        {
            outlineSignature_ = std::move(signature);
            outlinePinnedIndex_ = -1;
            RebuildOutlineRows();
        }
        else
        {
            StyleSidebarButtons();
        }
        if (sidebarState_.ActivePanel() == SidebarPanel::OUTLINE)
        {
            UpdateOutlineHighlight();
        }
    }

    void App::RefreshSidebar()
    {
        if (!outlineSidebar_ || !sidebarState_.IsVisible())
        {
            return;
        }
        RefreshOutline();
        if (sidebarState_.ActivePanel() == SidebarPanel::FUNCTIONS)
        {
            RefreshFunctionList();
        }
    }

    void App::RefreshFunctionList()
    {
        if (!functionList_ || !sidebarState_.IsVisible())
        {
            return;
        }
        const TextDocument* document = ActiveDocument();
        const std::string text = document != nullptr ? document->text : std::string();
        // 以长度 + FNV-1a 哈希判断源码是否变化；未变化时跳过重新扫描与重建。
        std::uint64_t hash = 1469598103934665603ull;
        for (const unsigned char ch : text)
        {
            hash ^= ch;
            hash *= 1099511628211ull;
        }
        const bool sourceChanged = functionDocumentIndex_ != activeIndex_
            || functionSourceLength_ != text.size() || functionSourceHash_ != hash
            || !functionRowsValid_;
        if (sourceChanged)
        {
            functionDocumentIndex_ = activeIndex_;
            functionSourceLength_ = text.size();
            functionSourceHash_ = hash;
            functions_.clear();
            if (document != nullptr)
            {
                functions_ = ExtractFunctions(text, document->language);
            }
            std::wstring signature;
            for (const FunctionEntry& entry : functions_)
            {
                signature += text::utf8ToWide(entry.name);
                signature += L'|';
                signature += std::to_wstring(entry.line);
                signature += L'\n';
            }
            if (signature != functionSignature_ || !functionRowsValid_)
            {
                functionSignature_ = std::move(signature);
                RebuildFunctionRows();
            }
            else
            {
                StyleSidebarButtons();
            }
        }
        UpdateFunctionHighlight();
    }

    void App::RebuildFunctionRows()
    {
        if (!functionList_)
        {
            return;
        }
        functionList_->ClearChildren();
        functionRows_.clear();
        functionRowEntries_.clear();

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        if (functions_.empty())
        {
            auto empty = std::make_shared<ZufyUI::Label>(L"当前文档没有可识别的函数");
            empty->SetFont(MakeFont(11.5f, false, false, fonts::Role::UI));
            empty->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            empty->SetHeight(48.0f);
            empty->SetAlignment(ZufyUI::Label::HAlign::Left, ZufyUI::Label::VAlign::Center);
            functionList_->AddChild(empty);
            functionRowsValid_ = true;
            return;
        }

        const std::size_t count = functions_.size();
        std::vector<std::vector<int>> children(count);
        std::vector<int> roots;
        for (std::size_t i = 0; i < count; ++i)
        {
            const int parent = functions_[i].parent;
            if (parent >= 0 && parent < static_cast<int>(count))
            {
                children[static_cast<std::size_t>(parent)].push_back(static_cast<int>(i));
            }
            else
            {
                roots.push_back(static_cast<int>(i));
            }
        }

        // 深度优先按层级顺序生成可见行；折叠的容器只显示自身，不展开子节点。
        std::function<void(int)> addRow = [&](int index)
        {
            const FunctionEntry& entry = functions_[static_cast<std::size_t>(index)];
            const bool hasChildren = !children[static_cast<std::size_t>(index)].empty();
            const bool expanded = hasChildren && functionCollapsed_.count(index) == 0;

            // 悬浮提示保留完整关键信息（名称 / 完整定义 / 参数 / 返回 / 行范围）。
            std::wstring paramsText;
            if (entry.structured)
            {
                if (entry.parameters.empty())
                {
                    paramsText = L"无";
                }
                else
                {
                    for (std::size_t k = 0; k < entry.parameters.size(); ++k)
                    {
                        if (k > 0)
                        {
                            paramsText += L"；";
                        }
                        const FunctionParameter& param = entry.parameters[k];
                        paramsText += text::utf8ToWide(param.name);
                        if (param.hasAnnotation)
                        {
                            paramsText += L": " + text::utf8ToWide(param.annotation);
                        }
                        if (param.hasDefault)
                        {
                            paramsText += L" = " + text::utf8ToWide(param.defaultValue);
                        }
                    }
                }
            }
            const std::wstring returnText = entry.hasReturnType
                ? text::utf8ToWide(entry.returnType) : std::wstring(L"未标注");
            const std::wstring definitionText = text::utf8ToWide(entry.signature);
            std::wstring tip = text::utf8ToWide(entry.name);
            if (!definitionText.empty())
            {
                tip += L"\n" + definitionText;
            }
            if (entry.structured)
            {
                tip += L"\n参数：" + paramsText + L"\n返回：" + returnText;
            }
            tip += L"\n第 " + std::to_wstring(entry.line + 1) + L" 行";
            if (entry.bodyEndLine > entry.line)
            {
                tip += L" - 第 " + std::to_wstring(entry.bodyEndLine + 1) + L" 行";
            }

            auto row = std::make_shared<SymbolRowElement>(index, entry.kind, entry.depth,
                hasChildren, expanded, text::utf8ToWide(entry.name));
            row->SetToolTip(tip);
            row->Connect(row->Activated, [this, index]()
            {
                OnFunctionClicked(index);
            });
            row->Connect(row->Toggled, [this, index]()
            {
                ToggleFunctionCollapsed(index);
            });
            functionList_->AddChild(row);
            functionRows_.push_back(row);
            functionRowEntries_.push_back(index);
            if (expanded)
            {
                for (const int child : children[static_cast<std::size_t>(index)])
                {
                    addRow(child);
                }
            }
        };
        for (const int root : roots)
        {
            addRow(root);
        }
        functionRowsValid_ = true;
        StyleSidebarButtons();
    }

    void App::ToggleFunctionCollapsed(int entryIndex)
    {
        if (entryIndex < 0 || entryIndex >= static_cast<int>(functions_.size()))
        {
            return;
        }
        if (functions_[static_cast<std::size_t>(entryIndex)].childCount <= 0)
        {
            return;
        }
        if (functionCollapsed_.count(entryIndex) > 0)
        {
            functionCollapsed_.erase(entryIndex);
        }
        else
        {
            functionCollapsed_.insert(entryIndex);
        }
        RebuildFunctionRows();
        UpdateFunctionHighlight();
    }

    void App::UpdateSidebarHighlight()
    {
        if (!sidebarState_.IsVisible())
        {
            return;
        }
        if (sidebarState_.ActivePanel() == SidebarPanel::FUNCTIONS)
        {
            UpdateFunctionHighlight();
        }
        else
        {
            UpdateOutlineHighlight();
        }
    }

    void App::UpdateFunctionHighlight()
    {
        if (functions_.empty() || functionRows_.empty() || !editor_)
        {
            return;
        }
        const int cursorLine = editor_->GetCursorLine() - 1;   // 转为 0 基源码行号
        int current = -1;
        int bestDepth = -1;
        for (std::size_t i = 0; i < functions_.size(); ++i)
        {
            const FunctionEntry& entry = functions_[i];
            if (cursorLine >= entry.line && cursorLine <= entry.bodyEndLine
                && entry.depth > bestDepth)
            {
                current = static_cast<int>(i);
                bestDepth = entry.depth;
            }
        }
        // 当前符号位于已折叠容器内时，高亮其最近的可见祖先。
        const auto isVisibleRow = [this](int index)
        {
            return std::find(functionRowEntries_.begin(), functionRowEntries_.end(), index)
                != functionRowEntries_.end();
        };
        if (current >= 0 && !isVisibleRow(current))
        {
            int parent = functions_[static_cast<std::size_t>(current)].parent;
            while (parent >= 0 && !isVisibleRow(parent))
            {
                parent = functions_[static_cast<std::size_t>(parent)].parent;
            }
            current = parent;
        }
        if (current == functionCurrentIndex_)
        {
            return;
        }
        functionCurrentIndex_ = current;
        StyleSidebarButtons();
    }

    void App::OnFunctionClicked(int index)
    {
        if (index < 0 || index >= static_cast<int>(functions_.size()) || !editor_)
        {
            return;
        }
        editor_->GoToLine(functions_[static_cast<std::size_t>(index)].line, true);
        functionCurrentIndex_ = index;
        StyleSidebarButtons();
    }

    void App::RebuildOutlineRows()
    {
        if (!outlineList_)
        {
            return;
        }
        outlineList_->ClearChildren();
        outlineButtons_.clear();
        outlineExpanders_.clear();
        outlineRowEntries_.clear();
        outlineCount_->SetText(outlineEntries_.empty() ? L"" :
            std::to_wstring(outlineEntries_.size()) + L" 个标题");

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        if (outlineEntries_.empty())
        {
            auto empty = std::make_shared<ZufyUI::Label>(L"当前文档没有标题");
            empty->SetFont(MakeFont(11.5f, false, false, fonts::Role::UI));
            empty->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            empty->SetHeight(48.0f);
            empty->SetAlignment(ZufyUI::Label::HAlign::Left, ZufyUI::Label::VAlign::Center);
            outlineList_->AddChild(empty);
            if (outlineCollapseAllButton_)
            {
                outlineCollapseAllButton_->SetVisible(false);
            }
            outlineRowsValid_ = true;
            outlineCurrentIndex_ = -1;
            return;
        }

        // 重新计算可见性：任一祖先折叠时该条目不渲染。
        outlineEntryVisible_.assign(outlineEntries_.size(), true);
        for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
        {
            for (int p = outlineParent_[i]; p >= 0;
                p = outlineParent_[static_cast<std::size_t>(p)])
            {
                if (IsOutlineCollapsed(p))
                {
                    outlineEntryVisible_[i] = false;
                    break;
                }
            }
        }

        bool hasChildren = false;
        bool allCollapsed = true;
        for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
        {
            if (outlineChildCount_[i] <= 0)
            {
                continue;
            }
            hasChildren = true;
            if (!IsOutlineCollapsed(static_cast<int>(i)))
            {
                allCollapsed = false;
            }
        }

        for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
        {
            if (!outlineEntryVisible_[i])
            {
                continue;
            }
            const OutlineEntry& entry = outlineEntries_[i];
            const float rowHeight = entry.level <= 2 ? 31.0f : 27.0f;

            auto row = std::make_shared<ZufyUI::RowBox>();
            row->SetSpacing(3.0f);
            row->SetFillWidth(true);
            row->SetHeight(rowHeight);

            auto indent = std::make_shared<ZufyUI::Label>(L"");
            indent->SetWidth(static_cast<float>(std::max(0, entry.level - 1)) * 10.0f);
            indent->SetHeight(1.0f);
            row->AddChild(indent);

            std::shared_ptr<OutlineToggleButton> expander;
            if (outlineChildCount_[i] > 0)
            {
                const int index = static_cast<int>(i);
                expander = std::make_shared<OutlineToggleButton>(16.0f, rowHeight,
                    !IsOutlineCollapsed(index), L"", 10.0f);
                expander->Connect(expander->Clicked, [this, index]()
                {
                    ToggleOutlineExpanded(index);
                });
            }
            else
            {
                auto spacer = std::make_shared<ZufyUI::Label>(L"");
                spacer->SetWidth(16.0f);
                spacer->SetHeight(1.0f);
                row->AddChild(spacer);
            }
            if (expander)
            {
                row->AddChild(expander);
            }

            auto button = std::make_shared<ZufyUI::Button>(entry.text);
            button->SetAutoSizeToText(false);
            button->SetFillWidth(true);
            button->SetHorizontalStretchWeight(1.0f);
            button->SetHeight(rowHeight);
            button->SetCornerRadius(6.0f);
            button->SetPadding(6.0f);
            button->SetTextAlignment(ZufyUI::Label::HAlign::Left);
            button->SetFont(MakeFont(entry.level <= 2 ? 13.0f : 12.5f,
                entry.level == 1, false, fonts::Role::UI));
            button->SetToolTip(entry.text);
            ApplyHoverTiming(button);
            const int index = static_cast<int>(i);
            button->Connect(button->Clicked, [this, index]()
            {
                OnOutlineHeadingClicked(index);
            });
            row->AddChild(button);

            outlineList_->AddChild(row);
            outlineRowEntries_.push_back(static_cast<int>(i));
            outlineButtons_.push_back(std::move(button));
            outlineExpanders_.push_back(std::move(expander));
        }

        if (outlineCollapseAllButton_)
        {
            outlineCollapseAllButton_->SetVisible(hasChildren);
            outlineCollapseAllButton_->SetText(allCollapsed ? L"展开" : L"收起");
        }
        outlineRowsValid_ = true;
        outlinePinnedIndex_ = -1;
        outlineCurrentIndex_ = -2;
        StyleSidebarButtons();
    }

    void App::ToggleOutlineExpanded(int index)
    {
        if (index < 0 || index >= static_cast<int>(outlineEntries_.size())
            || index >= static_cast<int>(outlineChildCount_.size())
            || outlineChildCount_[static_cast<std::size_t>(index)] <= 0)
        {
            return;
        }
        const OutlineEntry& entry = outlineEntries_[static_cast<std::size_t>(index)];
        const std::wstring key = std::to_wstring(entry.sourceLine) + L"|" + entry.text;
        if (outlineCollapsed_.erase(key) == 0)
        {
            outlineCollapsed_.insert(key);
        }
        RebuildOutlineRows();
        UpdateOutlineHighlight();
    }

    void App::SetAllOutlineCollapsed(bool collapse)
    {
        for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
        {
            if (i >= outlineChildCount_.size() || outlineChildCount_[i] <= 0)
            {
                continue;
            }
            const OutlineEntry& entry = outlineEntries_[i];
            const std::wstring key = std::to_wstring(entry.sourceLine) + L"|" + entry.text;
            if (collapse)
            {
                outlineCollapsed_.insert(key);
            }
            else
            {
                outlineCollapsed_.erase(key);
            }
        }
        RebuildOutlineRows();
        UpdateOutlineHighlight();
    }

    void App::StyleSidebarButtons()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
        const ZufyUI::Color text = theme.Get(ZufyUI::ThemeRole::Text);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
        auto mix = [](const ZufyUI::Color& a, const ZufyUI::Color& b, float t)
        {
            return ZufyUI::Color(
                a.r + (b.r - a.r) * t,
                a.g + (b.g - a.g) * t,
                a.b + (b.b - a.b) * t,
                a.a + (b.a - a.a) * t);
        };
        const ZufyUI::Color transparent(0.0f, 0.0f, 0.0f, 0.0f);
        const ZufyUI::Color hover = mix(surface, text, 0.10f);
        const ZufyUI::Color pressed = mix(surface, text, 0.16f);

        // 功能按钮组（大纲 / 函数列表）与展开按钮：自绘控件直接读取当前主题色。
        if (sidebarTabOutline_)
        {
            sidebarTabOutline_->SetCurrent(sidebarState_.ActivePanel() == SidebarPanel::OUTLINE);
            sidebarTabOutline_->RequestRepaint();
        }
        if (sidebarTabFunctions_)
        {
            sidebarTabFunctions_->SetCurrent(sidebarState_.ActivePanel() == SidebarPanel::FUNCTIONS);
            sidebarTabFunctions_->RequestRepaint();
        }
        if (outlineCollapseAllButton_)
        {
            outlineCollapseAllButton_->RequestRepaint();
        }
        if (outlineCloseButton_)
        {
            outlineCloseButton_->SetColors(transparent, hover, pressed);
            outlineCloseButton_->SetTextColor(secondary);
        }

        for (std::size_t row = 0; row < outlineButtons_.size(); ++row)
        {
            const bool current = row < outlineRowEntries_.size()
                && outlineRowEntries_[row] == outlineCurrentIndex_;
            const ZufyUI::Color normal = current
                ? ZufyUI::Color(accent.r, accent.g, accent.b, 0.14f) : transparent;
            const ZufyUI::Color rowHover = current
                ? ZufyUI::Color(accent.r, accent.g, accent.b, 0.22f) : hover;
            const ZufyUI::Color rowPressed = current
                ? ZufyUI::Color(accent.r, accent.g, accent.b, 0.30f) : pressed;
            outlineButtons_[row]->SetColors(normal, rowHover, rowPressed);
            outlineButtons_[row]->SetTextColor(current ? GetUiPalette().accentText : secondary);

            if (row < outlineExpanders_.size() && outlineExpanders_[row])
            {
                outlineExpanders_[row]->SetCurrent(current);
                outlineExpanders_[row]->RequestRepaint();
            }
        }

        for (std::size_t row = 0; row < functionRows_.size(); ++row)
        {
            if (!functionRows_[row])
            {
                continue;
            }
            const bool current = row < functionRowEntries_.size()
                && functionRowEntries_[row] == functionCurrentIndex_;
            functionRows_[row]->SetCurrent(current);
            functionRows_[row]->RequestRepaint();
        }
        UpdateSidebarToggleVisual();
    }

    void App::UpdateOutlineHighlight()
    {
        if (!outlineSidebar_ || !outlineSidebar_->IsVisible() || outlineEntries_.empty()
            || outlineRowEntries_.empty())
        {
            return;
        }
        const bool previewVisible = previewCard_ && previewCard_->IsVisible() && previewEdit_;
        // 点击的章节若已到文档末尾、无法滚动到顶部，保持点击项高亮直到用户再次滚动。
        if (outlinePinnedIndex_ >= 0 && previewVisible)
        {
            if (std::abs(previewEdit_->GetScrollOffsetY() - outlinePinnedOffset_) < 0.5f)
            {
                const int pinned = ResolveVisibleOutlineEntry(outlinePinnedIndex_);
                if (pinned != outlineCurrentIndex_)
                {
                    outlineCurrentIndex_ = pinned;
                    StyleSidebarButtons();
                }
                return;
            }
            outlinePinnedIndex_ = -1;
        }

        int current = -1;
        if (previewVisible)
        {
            const int topLine = previewEdit_->GetTopVisibleLineIndex();
            for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
            {
                if (outlineEntries_[i].previewLine >= 0 && outlineEntries_[i].previewLine <= topLine)
                {
                    current = static_cast<int>(i);
                }
                else if (outlineEntries_[i].previewLine > topLine)
                {
                    break;
                }
            }
        }
        else if (editor_)
        {
            const int topLine = editor_->GetTopVisibleLine();
            for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
            {
                if (outlineEntries_[i].sourceLine <= topLine)
                {
                    current = static_cast<int>(i);
                }
                else
                {
                    break;
                }
            }
        }
        current = ResolveVisibleOutlineEntry(current);
        if (current == outlineCurrentIndex_)
        {
            return;
        }
        outlineCurrentIndex_ = current;
        StyleSidebarButtons();
    }

    void App::OnOutlineHeadingClicked(int index)
    {
        if (index < 0 || index >= static_cast<int>(outlineEntries_.size()))
        {
            return;
        }
        // 懒加载预览：目标标题所在分块尚未加载时，按顺序追加分块直到该标题可用。
        if (previewLazy_ && previewLazy_->active && previewEdit_ && previewCard_
            && previewCard_->IsVisible() && outlineEntries_[static_cast<std::size_t>(index)].previewLine < 0)
        {
            while (index < static_cast<int>(outlineEntries_.size())
                && outlineEntries_[static_cast<std::size_t>(index)].previewLine < 0
                && previewLazy_->nextChunk < previewLazy_->ranges.size())
            {
                if (!AppendNextPreviewChunk())
                {
                    break;
                }
            }
            RefreshSidebar();
        }
        if (index >= static_cast<int>(outlineEntries_.size()))
        {
            return;
        }
        const OutlineEntry entry = outlineEntries_[static_cast<std::size_t>(index)];
        if (editor_ && entry.sourceLine >= 0)
        {
            editor_->SetTopVisibleLine(entry.sourceLine);
        }
        if (previewEdit_ && previewCard_ && previewCard_->IsVisible() && entry.previewLine >= 0)
        {
            // 顶部精确对齐标题行：偏移早一像素都会被判定为上一个章节。
            previewEdit_->SnapScrollOffsetY(
                previewEdit_->GetLineTopOffsetY(entry.previewLine));
            outlinePinnedIndex_ = index;
            outlinePinnedOffset_ = previewEdit_->GetScrollOffsetY();
        }
        else
        {
            outlinePinnedIndex_ = -1;
        }
        splitScrollRatioValid_ = false;
        UpdateOutlineHighlight();
    }

    void App::SetSidebarVisible(bool visible, bool animate)
    {
        animate = animate && UiMotionEnabled();
        sidebarState_.SetVisible(visible);
        if (outlineSidebarMenuItem_)
        {
            outlineSidebarMenuItem_->checked = visible;
        }
        UpdateSidebarToggleVisual();
        if (!outlineSidebar_)
        {
            return;
        }
        auto* sidebar = static_cast<OutlineSidebar*>(outlineSidebar_.get());
        if (visible)
        {
            UpdateSidebarTabs();
            if (sidebarPanelHost_)
            {
                sidebarPanelHost_->SwitchTo(static_cast<int>(sidebarState_.ActivePanel()), false);
            }
            RefreshSidebar();
            const float target = OutlineSidebarTargetWidth();
            if (animate)
            {
                if (!sidebar->IsVisible() || sidebar->GetWidth() <= 1.0f)
                {
                    sidebar->SetWidth(0.0f);
                    sidebar->SetVisible(true);
                    ApplySplitRatio();
                }
                sidebar->AnimateWidthTo(target, false);
            }
            else
            {
                sidebar->SetVisible(true);
                sidebar->SetWidth(target);
                ApplySplitRatio();
            }
        }
        else if (animate && sidebar->IsVisible())
        {
            // 点击关闭后先快速收拢宽度，动画结束再真正隐藏。
            sidebar->AnimateWidthTo(0.0f, true);
        }
        else
        {
            sidebar->SetWidth(0.0f);
            sidebar->SetVisible(false);
            ApplySplitRatio();
        }
    }

    void App::ToggleSidebar()
    {
        SetSidebarVisible(!sidebarState_.IsVisible());
    }

    void App::SetSidebarPanel(SidebarPanel panel, bool animate)
    {
        const bool changed = sidebarState_.SetPanel(panel);
        UpdateSidebarTabs();
        if (sidebarPanelHost_)
        {
            sidebarPanelHost_->SwitchTo(static_cast<int>(panel), animate && changed && UiMotionEnabled());
        }
        if (changed)
        {
            functionCurrentIndex_ = -1;
            RefreshSidebar();
            UpdateSidebarHighlight();
        }
    }

    void App::UpdateSidebarTabs()
    {
        if (sidebarTabOutline_)
        {
            sidebarTabOutline_->SetCurrent(sidebarState_.ActivePanel() == SidebarPanel::OUTLINE);
        }
        if (sidebarTabFunctions_)
        {
            sidebarTabFunctions_->SetCurrent(sidebarState_.ActivePanel() == SidebarPanel::FUNCTIONS);
        }
    }

    void App::UpdateSidebarToggleVisual()
    {
        const auto& p = GetUiPalette();
        const auto style = [&](const std::shared_ptr<ZufyUI::Button>& button, bool open)
        {
            if (button) button->SetColors(open ? p.selected : Transparent(),
                ZufyUI::Color::Lerp(p.surface, p.accent, 0.18f),
                ZufyUI::Color::Lerp(p.surface, p.accent, 0.24f));
        };
        style(sidebarToggleButton_, sidebarState_.IsVisible());
        style(recentSidebarToggleButton_, recentSidebarExpanded_);
        if (sidebarToggleIcon_)
        {
            sidebarToggleIcon_->SetActive(sidebarState_.IsVisible());
        }
        if (recentSidebarToggleIcon_)
        {
            recentSidebarToggleIcon_->SetActive(recentSidebarExpanded_);
        }
    }

    float App::RecentSidebarTargetWidth() const
    {
        return recentSidebarExpanded_ ? kRecentSidebarExpandedWidth : 0.0f;
    }

    void App::SetRecentSidebarExpanded(bool expanded, bool animate)
    {
        animate = animate && UiMotionEnabled();
        recentSidebarExpanded_ = expanded;
        if (recentSidebarMenuItem_)
        {
            recentSidebarMenuItem_->checked = expanded;
        }
        UpdateSidebarToggleVisual();
        if (!recentSidebar_)
        {
            return;
        }
        auto* sidebar = static_cast<OutlineSidebar*>(recentSidebar_.get());
        const float target = RecentSidebarTargetWidth();
        if (expanded)
        {
            RebuildRecentFileRows();
        }
        if (animate)
        {
            // 动画期间先隐藏内容避免窄宽度下溢出；展开完成由 onAnimationFinished 重新显示。
            if (recentExpandedColumn_)
            {
                recentExpandedColumn_->SetVisible(false);
            }
            sidebar->AnimateWidthTo(target, !expanded);
        }
        else
        {
            if (recentExpandedColumn_)
            {
                recentExpandedColumn_->SetVisible(expanded);
            }
            sidebar->SetWidth(target);
            sidebar->SetVisible(expanded);
            ApplySplitRatio();
        }
    }

    void App::ToggleRecentSidebar()
    {
        SetRecentSidebarExpanded(!recentSidebarExpanded_);
    }

    void App::RecordRecentFile(const std::wstring& path)
    {
        if (path.empty())
        {
            return;
        }
        std::wstring normalized = path;
        std::error_code error;
        const std::filesystem::path resolved =
            std::filesystem::absolute(std::filesystem::path(path), error);
        if (!error)
        {
            normalized = resolved.lexically_normal().wstring();
        }

        const bool unchanged = !recentFiles_.empty()
            && _wcsicmp(recentFiles_.front().c_str(), normalized.c_str()) == 0
            && std::none_of(recentFiles_.begin() + 1, recentFiles_.end(),
                [&normalized](const std::wstring& item)
                {
                    return _wcsicmp(item.c_str(), normalized.c_str()) == 0;
                });
        if (unchanged)
        {
            return;
        }

        recentFiles_.erase(std::remove_if(recentFiles_.begin(), recentFiles_.end(),
            [&normalized](const std::wstring& item)
            {
                return _wcsicmp(item.c_str(), normalized.c_str()) == 0;
            }), recentFiles_.end());
        recentFiles_.insert(recentFiles_.begin(), normalized);
        if (recentFiles_.size() > kRecentFilesMax)
        {
            recentFiles_.resize(kRecentFilesMax);
        }
        RebuildRecentFileRows();
        SaveSession();
    }

    void App::RebuildRecentFileRows()
    {
        if (!recentList_)
        {
            return;
        }
        recentList_->ClearChildren();
        recentFileButtons_.clear();
        recentEmptyLabel_.reset();

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        if (recentFiles_.empty())
        {
            recentEmptyLabel_ = std::make_shared<ZufyUI::Label>(L"暂无历史文件");
            recentEmptyLabel_->SetFont(MakeFont(11.5f, false, false, fonts::Role::UI));
            recentEmptyLabel_->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            recentEmptyLabel_->SetHeight(48.0f);
            recentEmptyLabel_->SetAlignment(ZufyUI::Label::HAlign::Left, ZufyUI::Label::VAlign::Center);
            recentList_->AddChild(recentEmptyLabel_);
            return;
        }

        for (const std::wstring& path : recentFiles_)
        {
            std::wstring name = std::filesystem::path(path).filename().wstring();
            if (name.empty())
            {
                name = path;
            }
            auto button = std::make_shared<ZufyUI::Button>(name);
            button->SetIcon(ZufyUI::Icon::File, 14.0f);
            button->SetAutoSizeToText(false);
            button->SetFillWidth(true);
            button->SetHorizontalStretchWeight(1.0f);
            button->SetHeight(32.0f);
            button->SetCornerRadius(6.0f);
            button->SetPadding(6.0f);
            button->SetTextAlignment(ZufyUI::Label::HAlign::Left);
            button->SetFont(MakeFont(12.5f, false, false, fonts::Role::UI));
            button->SetToolTip(path);
            ApplyHoverTiming(button);
            const std::wstring target = path;
            button->Connect(button->Clicked, [this, target]()
            {
                OpenPath(target);
            });
            recentList_->AddChild(button);
            recentFileButtons_.push_back(std::move(button));
        }
        StyleRecentSidebarButtons();
    }

    void App::StyleRecentSidebarButtons()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
        const ZufyUI::Color text = theme.Get(ZufyUI::ThemeRole::Text);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        auto mix = [](const ZufyUI::Color& a, const ZufyUI::Color& b, float t)
        {
            return ZufyUI::Color(
                a.r + (b.r - a.r) * t,
                a.g + (b.g - a.g) * t,
                a.b + (b.b - a.b) * t,
                a.a + (b.a - a.a) * t);
        };
        const ZufyUI::Color transparent(0.0f, 0.0f, 0.0f, 0.0f);
        const ZufyUI::Color hover = mix(surface, text, 0.10f);
        const ZufyUI::Color pressed = mix(surface, text, 0.16f);

        if (recentTitleLabel_)
        {
            recentTitleLabel_->SetTextColor(text);
        }
        if (recentEmptyLabel_)
        {
            recentEmptyLabel_->SetTextColor(secondary);
        }
        if (recentCollapseButton_)
        {
            recentCollapseButton_->SetColors(transparent, hover, pressed);
            recentCollapseButton_->SetTextColor(secondary);
        }
        for (const std::shared_ptr<ZufyUI::Button>& button : recentFileButtons_)
        {
            button->SetColors(transparent, hover, pressed);
            button->SetTextColor(text);
            button->SetIconColor(secondary);
        }
    }

    void App::UpdateEditorScrollBar()
    {
        if (!editorScroll_ || !editor_)
        {
            return;
        }
        const float dpi = window_.GetDpiScale() > 0.0f ? window_.GetDpiScale() : 96.0f;
        const float lineHeight = editor_->GetLineHeightPx() * 96.0f / dpi;
        if (lineHeight <= 0.0f)
        {
            editorScroll_->SetVisible(false);
            return;
        }
        const float maxValue = static_cast<float>(editor_->GetMaxTopVisibleLine()) * lineHeight;
        const float value = static_cast<float>(editor_->GetTopVisibleLine()) * lineHeight;
        const bool show = maxValue > 1.0f;
        if (editorScroll_->IsVisible() != show)
        {
            // 显隐会改变编辑器宽度（滚动条占据独立条带），必须触发布局。
            editorScroll_->SetVisible(show);
        }
        if (!show)
        {
            lastEditorScrollValue_ = 0.0f;
            return;
        }
        editorScroll_->SetRange(value, maxValue, editorScroll_->GetArrangedRect().height);
        if (std::abs(lastEditorScrollValue_ - value) > 0.01f)
        {
            lastEditorScrollValue_ = value;
            editorScroll_->RequestRepaint();
        }
    }

    void App::ApplyScrollBarPalette()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ThemeConfig resolved = themeSystem_.Resolved();
        const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
        const ZufyUI::Color textSecondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const ZufyUI::Color border = theme.Get(ZufyUI::ThemeRole::Border);
        const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
        // 滑块取主题 scrollbar 色并略向正文次级色加深，保证在浅/深色表面都清晰可见。
        ZufyUI::Color thumb = ZufyUI::Color::Lerp(UiColor(resolved.scrollbar), textSecondary,
            theme.isDark ? 0.25f : 0.38f);
        thumb.a = 0.86f;
        const ZufyUI::Color hover(accent.r, accent.g, accent.b, 0.92f);
        // 轨道使用极淡的边框色，与整体卡片圆角风格统一又不抢正文视觉。
        ZufyUI::Color track = ZufyUI::Color::Lerp(surface, border, 0.60f);
        track.a = 0.55f;
        if (editorScroll_)
        {
            editorScroll_->SetBarWidth(10.0f);
            editorScroll_->SetColors(thumb.ToD2D(), hover.ToD2D(), track.ToD2D());
        }
        if (previewEdit_)
        {
            previewEdit_->SetScrollBarWidth(10.0f);
            previewEdit_->SetScrollBarColors(thumb, hover, track);
        }
    }

    void App::ToggleWrap()
    {
        wrap_ = !wrap_;
        themeSystem_.SetWrapMode(wrap_ ? 1 : 0, true);
        if (editor_)
        {
            editor_->SetWrapMode(static_cast<syntax::WrapMode>(themeSystem_.WrapMode()));
        }
    }

    bool App::CanInsertMarkdownBlock() const
    {
        const TextDocument* document = ActiveDocument();
        return document != nullptr && editor_ != nullptr
            && SupportsMarkdownEditing(document->language);
    }

    std::string App::CurrentEol() const
    {
        const TextDocument* document = ActiveDocument();
        return document != nullptr && document->eol == EolStyle::CRLF ? "\r\n" : "\n";
    }

    void App::OpenInsertTableDialog()
    {
        if (!CanInsertMarkdownBlock())
        {
            ShowMessage(L"插入表格", L"表格插入仅支持 Markdown 与纯文本文档。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        TableInsertHost host;
        host.onInsert = [this](int rows, int columns, int preset)
        {
            InsertMarkdownTable(rows, columns, preset);
        };
        ShowInsertTableDialog(window_, host);
    }

    void App::OpenInsertCodeBlockDialog()
    {
        if (!CanInsertMarkdownBlock())
        {
            ShowMessage(L"插入代码块", L"代码块插入仅支持 Markdown 与纯文本文档。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        CodeBlockInsertHost host;
        host.onInsert = [this](const std::string& fence, CodeIndentStyle style)
        {
            InsertMarkdownCodeBlock(fence, style);
        };
        ShowInsertCodeBlockDialog(window_, host);
    }

    void App::InsertMarkdownTable(int rows, int columns, int preset)
    {
        if (!CanInsertMarkdownBlock() || !editor_)
        {
            return;
        }

        TableSpec spec;
        spec.rows = rows;
        spec.columns = columns;
        spec.alignment = preset == 1 ? TableAlignment::CENTER
            : (preset == 2 ? TableAlignment::RIGHT : TableAlignment::DEFAULT);

        const std::string eol = CurrentEol();
        const std::string table = buildMarkdownTable(spec, eol);

        const std::size_t selectionStart = editor_->GetSelectionStart();
        const std::size_t selectionEnd = editor_->GetSelectionEnd();
        const std::string text = editor_->GetText();
        const bool atLineStart = selectionStart == 0 || text[selectionStart - 1] == '\n';

        std::string insertion;
        if (!atLineStart)
        {
            insertion += eol;
        }
        insertion += table;
        insertion += eol;

        editor_->ReplaceTextRange(selectionStart, selectionEnd, insertion);

        const std::size_t cellOffset = insertion.find("| ");
        if (cellOffset != std::string::npos)
        {
            const std::size_t cellContent = cellOffset + 2;
            const std::size_t cellEnd = insertion.find(" |", cellContent);
            const std::size_t caret = selectionStart + cellContent;
            editor_->SelectRange(caret, cellEnd == std::string::npos
                ? caret
                : selectionStart + cellEnd);
        }
        else
        {
            const std::size_t caret = selectionStart + (atLineStart ? 0 : eol.size());
            editor_->SelectRange(caret, caret);
        }
        PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
    }

    void App::PasteClipboardAsMarkdownTable()
    {
        if (!CanInsertMarkdownBlock() || !editor_)
        {
            ShowMessage(L"粘贴为表格", L"表格粘贴仅支持 Markdown 与纯文本文档。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        std::wstring clipboard;
        if (!ReadTextFromClipboard(clipboard))
        {
            ShowMessage(L"粘贴为表格", L"剪贴板中没有可用的文本内容。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        const std::string eol = CurrentEol();
        const std::string table = parseDelimitedToMarkdownTable(text::wideToUtf8(clipboard), eol);
        if (table.empty())
        {
            ShowMessage(L"粘贴为表格", L"剪贴板中没有可转换为表格的 CSV / TSV 文本。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        const std::size_t selectionStart = editor_->GetSelectionStart();
        const std::size_t selectionEnd = editor_->GetSelectionEnd();
        const std::string text = editor_->GetText();
        const bool atLineStart = selectionStart == 0 || text[selectionStart - 1] == '\n';
        std::string insertion;
        if (!atLineStart)
        {
            insertion += eol;
        }
        insertion += table;
        insertion += eol;
        editor_->ReplaceTextRange(selectionStart, selectionEnd, insertion);
        const std::size_t caret = selectionStart + insertion.size();
        editor_->SelectRange(caret, caret);
        PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
    }

    void App::CopyCurrentTableAsCsv()
    {
        if (!CanInsertMarkdownBlock() || !editor_)
        {
            ShowMessage(L"复制表格", L"仅 Markdown 与纯文本文档支持表格复制。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        const std::string text = editor_->GetText();
        ParsedTable table;
        if (!parseMarkdownTableAt(text, editor_->GetSelectionStart(), table))
        {
            ShowMessage(L"复制表格", L"请先将光标放在 Markdown 表格内。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        const std::string csv = formatTableAsDelimited(table.rows, ',', "\r\n");
        if (csv.empty() || !CopyTextToClipboard(text::utf8ToWide(csv)))
        {
            ShowMessage(L"复制表格", L"复制表格到剪贴板失败。",
                ZufyUI::MessageBox::Icon::Warning);
            return;
        }
        ShowSuccessMessage(L"复制表格",
            L"已复制当前表格为 CSV（" + std::to_wstring(table.rows.size()) + L" 行 × "
                + std::to_wstring(table.alignments.empty() ? 0 : table.alignments.size())
                + L" 列）。");
    }

    void App::ApplyMarkdownSourceEdit(std::size_t from, std::size_t to,
        const std::string& replacement)
    {
        if (!editor_)
        {
            return;
        }
        const float previewOffset = previewEdit_ ? previewEdit_->GetScrollOffsetY() : 0.0f;
        editor_->ReplaceTextRange(from, to, replacement);
        if (TextDocument* document = ActiveDocument())
        {
            document->text = editor_->GetText();
            document->dirty = true;
        }
        BuildPreview(false);
        if (previewEdit_)
        {
            previewEdit_->SnapScrollOffsetY(previewOffset);
        }
        const std::size_t caret = std::min(editor_->GetText().size(), from + replacement.size());
        editor_->SelectRange(caret, caret);
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
        PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
    }

    void App::StyleInlineSourceEditor()
    {
        if (!inlineSourceEdit_)
        {
            return;
        }
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
        const ZufyUI::Color textColor = theme.Get(ZufyUI::ThemeRole::Text);
        if (inlineEdit_.active && (inlineEdit_.lineEdit || inlineEdit_.spanEdit))
        {
            // 行内文本 / 行内片段编辑：沿用预览中该行的字号 / 字重 / 字色，无卡片、无行号。
            const float baseSize = std::clamp(previewFontSize_, kPreviewFontSizeMin,
                kPreviewFontSizeMax);
            const float fontScale = baseSize / kPreviewFontSizeDefault;
            const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
            const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
            float fontSize = baseSize;
            bool bold = false;
            ZufyUI::Color textFill = textColor;
            ZufyUI::Color editorFill = surface;
            switch (inlineEdit_.lineKind)
            {
            case MarkdownEditBlockKind::HEADING:
                bold = true;
                switch (inlineEdit_.lineHeadingLevel)
                {
                case 1:
                    fontSize = 30.0f * fontScale;
                    textFill = textColor;
                    break;
                case 2:
                    fontSize = 22.0f * fontScale;
                    textFill = accent;
                    break;
                case 3:
                    fontSize = 20.5f * fontScale;
                    textFill = accent;
                    break;
                case 4:
                    fontSize = 18.5f * fontScale;
                    textFill = accent;
                    break;
                default:
                    fontSize = 17.5f * fontScale;
                    textFill = accent;
                    break;
                }
                break;
            case MarkdownEditBlockKind::LIST:
                fontSize = baseSize + 1.0f * fontScale;
                if (inlineEdit_.lineCheckedTask)
                {
                    textFill = ZufyUI::Color::Lerp(secondary, textColor, 0.35f);
                }
                break;
            case MarkdownEditBlockKind::FOOTNOTE:
                fontSize = 15.0f * fontScale;
                textFill = secondary;
                break;
            case MarkdownEditBlockKind::QUOTE:
                editorFill = ZufyUI::Color::Lerp(surface, accent,
                    theme.isDark ? 0.16f : 0.09f);
                break;
            default:
                break;
            }
            inlineSourceEdit_->SetBaseFont(MakeFont(fontSize, bold, false, fonts::Role::UI));
            inlineSourceEdit_->SetShowLineNumbers(false);
            inlineSourceEdit_->SetWrapMode(ZufyUI::TextEdit::WrapMode::NoWrap);
            inlineSourceEdit_->SetLineSpacingScale(1.35f);
            inlineSourceEdit_->SetShowNewlines(false);
            inlineSourceEdit_->SetShowCurrentLine(false);
            inlineSourceEdit_->SetBackgroundColor(editorFill);
            inlineSourceEdit_->SetTextColor(textFill);
            inlineSourceEdit_->SetSelectionColor(theme.Get(ZufyUI::ThemeRole::Selection));
            inlineSourceEdit_->SetGutterBackgroundColor(editorFill);
            inlineSourceEdit_->SetGutterTextColor(secondary);
            inlineSourceEdit_->SetCurrentLineColor(ZufyUI::Color::FromArgb(0, 0, 0, 0));
            inlineSourceEdit_->SetCursorColor(textFill);
            inlineSourceEdit_->SetBorderColor(editorFill);
            inlineSourceEdit_->SetCornerRadius(0.0f);
            inlineSourceEdit_->SetScrollBarsEnabled(false);
            return;
        }
        inlineSourceEdit_->SetScrollBarsEnabled(true);
        inlineSourceEdit_->SetBaseFont(MakeFont(13.5f, false, false, fonts::Role::CODE));
        inlineSourceEdit_->SetShowLineNumbers(true);
        inlineSourceEdit_->SetWrapMode(ZufyUI::TextEdit::WrapMode::WidgetWidth);
        inlineSourceEdit_->SetLineSpacingScale(1.3f);
        inlineSourceEdit_->SetShowNewlines(false);
        inlineSourceEdit_->SetShowCurrentLine(false);
        const ZufyUI::Color cardFill = ZufyUI::Color::Lerp(surface, textColor,
            theme.isDark ? 0.10f : 0.055f);
        inlineSourceEdit_->SetBackgroundColor(cardFill);
        inlineSourceEdit_->SetTextColor(textColor);
        inlineSourceEdit_->SetSelectionColor(theme.Get(ZufyUI::ThemeRole::Selection));
        inlineSourceEdit_->SetGutterBackgroundColor(cardFill);
        inlineSourceEdit_->SetGutterTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
        inlineSourceEdit_->SetCurrentLineColor(WithAlpha(theme.Get(ZufyUI::ThemeRole::Accent), 0.08f));
        inlineSourceEdit_->SetCursorColor(textColor);
        inlineSourceEdit_->SetBorderColor(GetUiPalette().accent);
        inlineSourceEdit_->SetCornerRadius(6.0f);
    }

    void App::StyleTableCellEditor()
    {
        if (!tableCellEditor_)
        {
            return;
        }
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
        const ZufyUI::Color textColor = theme.Get(ZufyUI::ThemeRole::Text);
        const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
        const float fontSize = std::clamp(previewFontSize_, kPreviewFontSizeMin,
            kPreviewFontSizeMax);
        tableCellEditor_->SetBaseFont(MakeFont(fontSize, tableCellEdit_.header, false,
            fonts::Role::UI));
        tableCellEditor_->SetBackgroundColor(ZufyUI::Color::Lerp(surface, accent, 0.05f));
        tableCellEditor_->SetTextColor(textColor);
        tableCellEditor_->SetSelectionColor(theme.Get(ZufyUI::ThemeRole::Selection));
        tableCellEditor_->SetCurrentLineColor(WithAlpha(accent, 0.06f));
        tableCellEditor_->SetCursorColor(textColor);
        tableCellEditor_->SetBorderColor(accent);
        tableCellEditor_->SetCornerRadius(6.0f);
    }

    void App::StartInlineMathEdit(const MarkdownMathRange& range)
    {
        if (!editor_ || !inlineSourceEdit_ || !previewEdit_ || !previewCard_
            || !previewCard_->IsVisible())
        {
            return;
        }
        if (inlineEdit_.active)
        {
            if (inlineEdit_.kind != MarkdownObjectKind::MERMAID
                && inlineEdit_.sourceStart == range.start && inlineEdit_.sourceEnd == range.end)
            {
                PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
            }
            return;
        }
        const std::string text = editor_->GetText();
        if (range.start == std::string::npos || range.start > range.end || range.end > text.size()
            || range.contentStart > range.contentEnd || range.contentEnd > range.end)
        {
            return;
        }
        const std::string initial = trimMarkdownObjectSource(text.substr(range.contentStart,
            range.contentEnd - range.contentStart));
        inlineEdit_ = InlineObjectEditState{};
        inlineEdit_.active = true;
        inlineEdit_.kind = range.display ? MarkdownObjectKind::MATH_DISPLAY
            : MarkdownObjectKind::MATH_INLINE;
        inlineEdit_.sourceStart = range.start;
        inlineEdit_.sourceEnd = range.end;
        inlineEdit_.contentStart = range.contentStart;
        inlineEdit_.contentEnd = range.contentEnd;
        inlineEdit_.multiline = range.multiline;

        inlineUpdatingSource_ = true;
        inlineSourceEdit_->SetPlainText(text::utf8ToWide(initial));
        inlineSourceEdit_->SetCursorPosition(static_cast<int>(inlineSourceEdit_->GetText().size()));
        inlineUpdatingSource_ = false;
        inlineSourceEdit_->SetVisible(true);
        StyleInlineSourceEditor();
        BuildPreview(false);
        if (inlineEdit_.active && inlineSourceEdit_ && inlineSourceEdit_->IsVisible())
        {
            if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
            {
                preview->EnsureInlineCardVisible();
            }
            PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
        }
    }

    void App::StartInlineMermaidEdit(const MarkdownMermaidRange& range)
    {
        if (!editor_ || !inlineSourceEdit_ || !previewEdit_ || !previewCard_
            || !previewCard_->IsVisible())
        {
            return;
        }
        if (inlineEdit_.active)
        {
            if (inlineEdit_.kind == MarkdownObjectKind::MERMAID
                && inlineEdit_.sourceStart == range.start && inlineEdit_.sourceEnd == range.end)
            {
                PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
            }
            return;
        }
        const std::string text = editor_->GetText();
        if (range.start == std::string::npos || range.start > range.end || range.end > text.size()
            || range.contentStart > range.contentEnd || range.contentEnd > range.end)
        {
            return;
        }
        const std::string initial = trimMarkdownObjectSource(text.substr(range.contentStart,
            range.contentEnd - range.contentStart));
        inlineEdit_ = InlineObjectEditState{};
        inlineEdit_.active = true;
        inlineEdit_.kind = MarkdownObjectKind::MERMAID;
        inlineEdit_.sourceStart = range.start;
        inlineEdit_.sourceEnd = range.end;
        inlineEdit_.contentStart = range.contentStart;
        inlineEdit_.contentEnd = range.contentEnd;
        inlineEdit_.mermaidRange = range;

        inlineUpdatingSource_ = true;
        inlineSourceEdit_->SetPlainText(text::utf8ToWide(initial));
        inlineSourceEdit_->SetCursorPosition(static_cast<int>(inlineSourceEdit_->GetText().size()));
        inlineUpdatingSource_ = false;
        inlineSourceEdit_->SetVisible(true);
        StyleInlineSourceEditor();
        BuildPreview(false);
        if (inlineEdit_.active && inlineSourceEdit_ && inlineSourceEdit_->IsVisible())
        {
            if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
            {
                preview->EnsureInlineCardVisible();
            }
            PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
        }
    }

    void App::StartInlineBlockEdit(std::size_t sourceStart, std::size_t sourceEnd,
        const std::wstring& label)
    {
        if (!editor_ || !inlineSourceEdit_ || !previewEdit_ || !previewCard_
            || !previewCard_->IsVisible())
        {
            return;
        }
        if (inlineEdit_.active)
        {
            if (inlineEdit_.blockEdit && inlineEdit_.sourceStart == sourceStart
                && inlineEdit_.sourceEnd == sourceEnd)
            {
                PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
            }
            return;
        }
        const std::string markdown = editor_->GetText();
        if (sourceStart == std::string::npos || sourceStart > sourceEnd
            || sourceEnd > markdown.size())
        {
            return;
        }
        std::string initial = markdown.substr(sourceStart, sourceEnd - sourceStart);
        while (!initial.empty() && (initial.back() == '\n' || initial.back() == '\r'))
        {
            initial.pop_back();
        }
        inlineEdit_ = InlineObjectEditState{};
        inlineEdit_.active = true;
        inlineEdit_.blockEdit = true;
        inlineEdit_.blockLabel = label;
        inlineEdit_.sourceStart = sourceStart;
        inlineEdit_.sourceEnd = sourceEnd;
        inlineUpdatingSource_ = true;
        inlineSourceEdit_->SetPlainText(text::utf8ToWide(initial));
        inlineSourceEdit_->SetCursorPosition(static_cast<int>(inlineSourceEdit_->GetText().size()));
        inlineUpdatingSource_ = false;
        inlineSourceEdit_->SetVisible(true);
        StyleInlineSourceEditor();
        BuildPreview(false);
        if (inlineEdit_.active && inlineSourceEdit_ && inlineSourceEdit_->IsVisible())
        {
            if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
            {
                preview->EnsureInlineCardVisible();
            }
            PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
        }
    }

    namespace
    {
        struct InlineLineVisualMeta
        {
            int headingLevel = 0;
            bool checkedTask = false;
        };

        /** @brief 解析源行的标题级别与任务勾选态，供行内编辑框沿用预览外观。 */
        InlineLineVisualMeta ResolveInlineLineVisualMeta(const std::string& markdown,
            const MarkdownEditableLine& line)
        {
            InlineLineVisualMeta meta;
            if (line.kind == MarkdownEditBlockKind::HEADING)
            {
                meta.headingLevel = static_cast<int>(std::count(line.prefix.begin(),
                    line.prefix.end(), '#'));
                if (meta.headingLevel <= 0)
                {
                    // Setext 标题没有 # 前缀：按下一行下划线判断一级 / 二级。
                    const std::size_t nextLine = markdown.find('\n', line.lineEnd);
                    std::size_t cursor = nextLine == std::string::npos
                        ? std::string::npos : nextLine + 1;
                    while (cursor != std::string::npos && cursor < markdown.size()
                        && (markdown[cursor] == ' ' || markdown[cursor] == '\t'))
                    {
                        ++cursor;
                    }
                    meta.headingLevel = (cursor != std::string::npos && cursor < markdown.size()
                        && markdown[cursor] == '-') ? 2 : 1;
                }
                meta.headingLevel = std::clamp(meta.headingLevel, 1, 6);
            }
            for (std::size_t i = 0; i + 2 < line.prefix.size(); ++i)
            {
                if (line.prefix[i] == '[' && line.prefix[i + 2] == ']'
                    && (line.prefix[i + 1] == 'x' || line.prefix[i + 1] == 'X'))
                {
                    meta.checkedTask = true;
                    break;
                }
            }
            return meta;
        }
    }

    void App::StartInlineLineEdit(std::size_t sourceOffset, int previewLine)
    {
        if (!editor_ || !inlineSourceEdit_ || !previewEdit_ || !previewCard_
            || !previewCard_->IsVisible() || inlineEdit_.active)
        {
            return;
        }
        const std::string markdown = editor_->GetText();
        MarkdownEditableLine line = findEditableMarkdownLineAt(markdown, sourceOffset);
        const bool afterTable = sourceOffset == markdown.size() && !previewTables_.empty()
            && previewTables_.back().sourceEnd == sourceOffset && sourceOffset > 0
            && markdown.back() != '\n';
        if (sourceOffset <= markdown.size() && (afterTable || !sourceOffset || markdown[sourceOffset - 1] == '\n')
            && (sourceOffset == markdown.size() || markdown[sourceOffset] == '\n'
                || markdown[sourceOffset] == '\r'))
        {
            line.valid = true;
            line.lineStart = line.contentStart = line.lineEnd = sourceOffset;
        }
        if (!line.valid)
        {
            return;
        }
        // 同一源行的自动折行由同一个编辑框整体覆盖，避免原文字重复显示。
        int firstLine = std::max(0, previewLine);
        int lastLine = firstLine;
        for (const auto& entry : previewLineSourceOffsets_)
        {
            if (entry.first < 0 || entry.second == std::string::npos)
            {
                continue;
            }
            if (entry.second >= line.lineStart && entry.second <= line.lineEnd)
            {
                firstLine = std::min(firstLine, entry.first);
                lastLine = std::max(lastLine, entry.first);
            }
        }
        const InlineLineVisualMeta meta = ResolveInlineLineVisualMeta(markdown, line);
        float lineInset = 0.0f;
        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
        {
            lineInset = preview->InlineLinePrefixWidth(firstLine);
        }

        inlineEdit_ = InlineObjectEditState{};
        inlineEdit_.active = true;
        inlineEdit_.lineEdit = true;
        inlineEdit_.sourceStart = line.lineStart;
        inlineEdit_.sourceEnd = line.lineEnd;
        inlineEdit_.afterTable = afterTable;
        inlineEdit_.linePrefix = line.prefix;
        inlineEdit_.lineKind = line.kind;
        inlineEdit_.lineHeadingLevel = meta.headingLevel;
        inlineEdit_.lineInset = lineInset;
        inlineEdit_.lineCheckedTask = meta.checkedTask;
        StyleInlineSourceEditor();
        inlineUpdatingSource_ = true;
        inlineSourceEdit_->SetPlainText(text::utf8ToWide(
            markdown.substr(line.contentStart, line.lineEnd - line.contentStart)));
        inlineSourceEdit_->SetCursorPosition(
            static_cast<int>(inlineSourceEdit_->GetText().size()));
        inlineUpdatingSource_ = false;
        inlineSourceEdit_->SetVisible(true);
        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
        {
            preview->BeginInlineLineEdit(firstLine, lastLine, lineInset,
                line.kind == MarkdownEditBlockKind::QUOTE ? 6.0f : 0.0f);
        }
        PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
    }

    // 正常点击只检查当前视觉行。缩放或窗口变化后再用源码锚点找到新的视觉行。
    bool App::SyncInlineSpanEdit(const std::string& markdown, int previewLine)
    {
        auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
        if (!preview || !inlineEdit_.spanEdit) return false;
        const auto& state = inlineEdit_;
        const int begin = previewLine < 0 ? 0 : previewLine;
        const int end = previewLine < 0 ? preview->LineCount() : previewLine + 1;
        for (int line = begin; line < end; ++line)
        {
            const auto& runs = preview->GetRichLineRuns(line);
            int column = 0, first = -1, last = 0;
            const ZufyUI::TextRun* hit = nullptr;
            for (const auto& run : runs)
            {
                const int length = static_cast<int>(run.text.size());
                if (run.sourceStart < state.sourceEnd && run.sourceEnd > state.sourceStart
                    && run.sourceEnd <= markdown.size())
                {
                    int from = 0, to = length;
                    if (run.sourceStart < state.sourceStart || run.sourceEnd > state.sourceEnd)
                    {
                        const auto map = mapRenderedTextToSource(markdown, run.sourceStart,
                            run.sourceEnd, run.text);
                        from = static_cast<int>(std::lower_bound(map.begin(), map.end(),
                            state.sourceStart) - map.begin());
                        to = std::min(length, static_cast<int>(std::lower_bound(map.begin(),
                            map.end(), state.sourceEnd) - map.begin()));
                    }
                    if (to > from)
                    {
                        if (first < 0) first = column + from;
                        last = column + to;
                        if (!hit || (state.spanAnchor >= run.sourceStart && state.spanAnchor < run.sourceEnd))
                            hit = &run;
                    }
                }
                column += length;
            }
            if (hit && (previewLine >= 0 || (state.spanAnchor >= hit->sourceStart
                && state.spanAnchor < hit->sourceEnd)))
            {
                const bool unchangedPlain = state.spanPlain && previewLine >= 0;
                return preview->BeginInlineSpanEdit(line, first, last - first, *hit, unchangedPlain);
            }
        }
        return false;
    }

    void App::StartInlineSpanEdit(const std::string& markdown, const MarkdownInlineEditSpan& span,
        std::size_t clickSourceOffset, int previewLine)
    {
        if (!editor_ || !inlineSourceEdit_ || !previewEdit_ || inlineEdit_.active) return;
        if (!span.valid || span.end > markdown.size() || span.end <= span.start) return;
        inlineEdit_ = InlineObjectEditState{};
        inlineEdit_.active = true;
        inlineEdit_.spanEdit = true;
        inlineEdit_.spanPlain = span.kind == MarkdownInlineEditKind::PLAIN;
        inlineEdit_.sourceStart = span.start;
        inlineEdit_.sourceEnd = span.end;
        inlineEdit_.spanAnchor = std::clamp(clickSourceOffset, span.contentStart,
            std::max(span.contentStart, span.contentEnd - 1));
        StyleInlineSourceEditor();
        inlineUpdatingSource_ = true;
        inlineSourceEdit_->SetPlainText(text::utf8ToWide(
            markdown.substr(span.start, span.end - span.start)));
        const std::size_t caret = std::clamp(clickSourceOffset, span.start, span.end);
        inlineSourceEdit_->SetCursorPosition(static_cast<int>(text::utf8ToWide(
            markdown.substr(span.start, caret - span.start)).size()));
        inlineUpdatingSource_ = false;
        if (!SyncInlineSpanEdit(markdown, previewLine))
        {
            AbandonInlineObjectEdit();
            return;
        }
        PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
    }

    bool App::HandleInlineBackspaceAtStart()
    {
        if (!editor_ || !inlineSourceEdit_ || !inlineEdit_.active
            || !(inlineEdit_.spanEdit || inlineEdit_.lineEdit))
        {
            return false;
        }
        const InlineObjectEditState state = inlineEdit_;
        const std::string markdown = editor_->GetText();
        if (state.afterTable) return true;
        if (state.lineKind == MarkdownEditBlockKind::HEADING && !state.linePrefix.empty())
        {
            inlineEdit_.linePrefix.clear();
            inlineEdit_.lineKind = MarkdownEditBlockKind::PARAGRAPH;
            inlineEdit_.lineHeadingLevel = 0;
            StyleInlineSourceEditor();
            return true;
        }
        if (state.lineEdit && state.sourceStart == state.sourceEnd && state.sourceStart > 0
            && state.sourceStart <= markdown.size() && markdown[state.sourceStart - 1] != '\n')
        {
            // 关闭标记后的空插入点：退格重新展开前一片段，保留后续草稿。
            FinishInlineObjectEdit();
            OpenInlineEditAtSourceCaret(editor_->GetText(), state.sourceStart);
            return true;
        }
        if (state.lineEdit && state.sourceStart == state.sourceEnd && state.sourceStart > 0
            && state.sourceStart <= markdown.size() && markdown[state.sourceStart - 1] == '\n')
        {
            auto from = state.sourceStart - 1;
            if (from && markdown[from - 1] == '\r') --from;
            ApplyInlineStructuralEdit(from, state.sourceStart, text::convertEol(
                text::wideToUtf8(inlineSourceEdit_->GetText()), ActiveDocument()->eol), from);
            return true;
        }
        if (state.sourceStart == std::string::npos || state.sourceStart >= markdown.size()
            || state.sourceEnd > markdown.size())
        {
            return false;
        }
        const MarkdownEditableLine line = findEditableMarkdownLineAt(markdown, state.sourceStart);
        if (!line.valid || state.sourceStart > line.contentStart)
        {
            return false;
        }
        // 只有整行正文都在当前片段内时才允许整行合并；局部片段（同一行还有粗体 / 链接等）不误删。
        const std::size_t tailFrom = std::min(std::max(state.sourceEnd, line.contentStart),
            line.lineEnd);
        for (std::size_t i = tailFrom; i < line.lineEnd; ++i)
        {
            if (markdown[i] != ' ' && markdown[i] != '\t')
            {
                return false;
            }
        }
        const MarkdownPreviousLineJoin join = findMarkdownPreviousLineJoin(markdown,
            line.contentStart, line.lineEnd);
        if (!join.valid)
        {
            return false;
        }
        const std::string draft = text::wideToUtf8(inlineSourceEdit_->GetText());
        std::string replacement = draft;
        if (!draft.empty() && tailFrom < line.lineEnd)
        {
            replacement += markdown.substr(tailFrom, line.lineEnd - tailFrom);
        }
        ApplyInlineStructuralEdit(join.from, join.to, replacement, join.caret);
        return true;
    }

    bool App::OpenInlineEditAtSourceCaret(const std::string& markdown, std::size_t caretPos)
    {
        if (!editor_ || !inlineSourceEdit_ || !previewEdit_ || inlineEdit_.active
            || markdown.empty())
        {
            return false;
        }
        // 合并后光标可能停在换行 / 空白处，向前找最近的可见字符以重新定位到上一行末尾。
        std::size_t probe = std::min(caretPos, markdown.size());
        while (probe > 0)
        {
            const char ch = markdown[probe - 1];
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n')
            {
                break;
            }
            --probe;
        }
        if (probe == 0)
        {
            return false;
        }
        --probe;
        const MarkdownInlineEditSpan span = findMarkdownInlineEditSpanAt(markdown, probe);
        if (!span.valid)
        {
            return false;
        }
        StartInlineSpanEdit(markdown, span, caretPos, -1);
        return inlineEdit_.active;
    }

    void App::ApplyInlineStructuralEdit(std::size_t from, std::size_t to,
        const std::string& replacement, std::size_t caretPos)
    {
        if (!editor_)
        {
            return;
        }
        const std::string markdown = editor_->GetText();
        if (from > to || to > markdown.size())
        {
            return;
        }
        inlineEdit_ = InlineObjectEditState{};
        if (inlineSourceEdit_)
        {
            inlineSourceEdit_->SetVisible(false);
        }
        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
        {
            preview->ClearInlineLineEdit();
        }
        if (inlineSourceEdit_ && window_.GetFocusedElement() == inlineSourceEdit_.get())
        {
            window_.FocusElement(nullptr);
        }
        editor_->ReplaceTextRange(from, to, replacement);
        if (TextDocument* document = ActiveDocument())
        {
            document->text = editor_->GetText();
            document->dirty = true;
        }
        if (previewCard_ && previewCard_->IsVisible())
        {
            BuildPreview(false);
        }
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
        const std::string updated = editor_->GetText();
        OpenInlineEditAtSourceCaret(updated,
            std::min(caretPos, updated.size()));
    }

    void App::HandleInlineInput(wchar_t ch)
    {
        if (!inlineEdit_.active || !(inlineEdit_.lineEdit || inlineEdit_.spanEdit)
            || !editor_ || !ActiveDocument()) return;
        const auto draft = inlineSourceEdit_->GetText();
        const auto pos = static_cast<std::size_t>(inlineSourceEdit_->GetCursorPosition());
        if (!pos || pos > draft.size() || draft[pos - 1] != ch) return;
        const auto start = inlineEdit_.sourceStart;
        const auto gap = inlineEdit_.afterTable ? CurrentEol().size() : 0;
        const auto end = inlineEdit_.sourceEnd;
        if (ch == L'\n')
        {
            const auto caret = start + gap + inlineEdit_.linePrefix.size()
                + text::convertEol(text::wideToUtf8(draft.substr(0, pos)), ActiveDocument()->eol).size();
            FinishInlineObjectEdit();
            ResumeMarkdownLine(caret, false);
            return;
        }
        if (ch == L' ' && (pos > 7 || draft.find_first_not_of(L'#') != pos - 1 || pos < 2))
            return;
        if (ch != L' ' && pos != draft.size()) return;
        const auto& source = ActiveDocument()->text;
        if (end > source.size() || start > end) return;
        const bool atStart = inlineEdit_.linePrefix.empty() && (gap || !start || source[start - 1] == '\n');
        if (ch == L' ')
        {
            if (!atStart) return;
            // 标题前缀进入隐藏区，后续输入直接沿用标题字形。
            inlineEdit_.linePrefix = text::wideToUtf8(draft.substr(0, pos));
            inlineEdit_.lineKind = MarkdownEditBlockKind::HEADING;
            inlineEdit_.lineHeadingLevel = static_cast<int>(pos - 1);
            StyleInlineSourceEditor();
            inlineSourceEdit_->SetPlainText(draft.substr(pos));
            inlineSourceEdit_->SetCursorPosition(0);
            return;
        }
        if (end < source.size() && source[end] != '\r' && source[end] != '\n') return;
        const auto prev = start ? source.rfind('\n', start - 1) : std::string::npos;
        const auto base = gap ? start : (prev == std::string::npos ? 0 : prev + 1);
        const auto line = source.substr(base, start - base) + inlineEdit_.linePrefix
            + text::wideToUtf8(draft);
        if (!endsWithCompletedMarkdownSpan(line)) return;
        FinishInlineObjectEdit();
        ResumeMarkdownLine(base + gap + line.size(), true);
    }

    void App::ResumeMarkdownLine(std::size_t caret, bool afterMarkup)
    {
        const auto& source = ActiveDocument()->text;
        if (caret > source.size()) return;
        const auto prev = caret ? source.rfind('\n', caret - 1) : std::string::npos;
        const bool afterTable = !afterMarkup && caret == source.size() && !previewTables_.empty()
            && previewTables_.back().sourceEnd == caret;
        const auto start = afterTable ? caret : (prev == std::string::npos ? 0 : prev + 1);
        const auto end = source.find_first_of("\r\n", start);
        int line = -1;
        for (const auto& [index, offset] : previewLineSourceOffsets_)
        {
            if (offset == std::string::npos || offset < start || offset > end) continue;
            line = index;
            if (!afterMarkup) break;
        }
        if (line < 0) return;
        if (!afterMarkup)
        {
            StartInlineLineEdit(caret, line);
            if (inlineEdit_.active) inlineSourceEdit_->SetCursorPosition(0);
            return;
        }

        // 已闭合的片段保留在预览中。新草稿只占据它右侧的空白，源码范围初始为空。
        auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
        int length = 0;
        for (const auto& run : previewEdit_->GetRichLineRuns(line))
            length += static_cast<int>(run.text.size());
        ZufyUI::Rect rect;
        float spare = 0;
        if (!preview || !preview->GetRichTextRangeRect(line, 0, length, rect, spare)) return;
        inlineEdit_ = InlineObjectEditState{};
        inlineEdit_.active = inlineEdit_.lineEdit = true;
        inlineEdit_.sourceStart = inlineEdit_.sourceEnd = caret;
        const auto editable = findEditableMarkdownLineAt(source, start);
        inlineEdit_.lineKind = editable.kind;
        inlineEdit_.lineHeadingLevel = ResolveInlineLineVisualMeta(source, editable).headingLevel;
        inlineEdit_.lineInset = rect.x + rect.width - preview->GetArrangedRect().x;
        StyleInlineSourceEditor();
        inlineUpdatingSource_ = true;
        inlineSourceEdit_->SetPlainText(L"");
        inlineUpdatingSource_ = false;
        preview->BeginInlineLineEdit(line, line, inlineEdit_.lineInset);
        PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
    }

    void App::ShowMarkdownInsertMenu()
    {
        InsertPanel panel;
        const auto add = [&](const wchar_t* label, std::wstring snippet, std::wstring field = L"")
        {
            std::wstring name(label);
            const auto split = name.find(L"    ");
            const auto hint = split == std::wstring::npos ? L"" : name.substr(split + 4);
            panel.commands.push_back({name.substr(0, split), hint, [this, snippet, field]()
            {
                if (!inlineEdit_.active || !(inlineEdit_.lineEdit || inlineEdit_.spanEdit)) return;
                const auto draft = inlineSourceEdit_->GetText();
                if (draft.empty() || !IsMarkdownSlash(draft.front())) return;
                const auto start = inlineEdit_.sourceStart + (inlineEdit_.afterTable ? CurrentEol().size() : 0);
                const auto tail = draft.substr(1);
                const auto at = snippet.find(field);
                if (!field.empty() && at != std::wstring::npos && snippet.find(L'\n') == std::wstring::npos)
                {
                    auto value = snippet;
                    if (!tail.empty()) value.replace(at, field.size(), tail);
                    inlineSourceEdit_->SetPlainText(value);
                    const bool heading = snippet.front() == L'#';
                    if (heading)
                    {
                        inlineSourceEdit_->SetCursorPosition(static_cast<int>(at));
                        HandleInlineInput(L' ');
                    }
                    const int from = heading ? 0 : static_cast<int>(at);
                    inlineSourceEdit_->SetSelection(from,
                        from + static_cast<int>(tail.empty() ? field.size() : tail.size()));
                    PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
                    return;
                }
                inlineSourceEdit_->SetPlainText(snippet + L"\n" + tail);
                FinishInlineObjectEdit();
                const auto& source = ActiveDocument()->text;
                if (snippet.front() == L'|')
                {
                    for (int i = 0; i < static_cast<int>(previewTables_.size()); ++i)
                        if (previewTables_[i].sourceStart == start)
                        {
                            StartTableCellEdit(i, 0, 0);
                            return;
                        }
                }
                MarkdownMermaidRange range;
                if (findMermaidBlockAt(source, start, range))
                    StartInlineMermaidEdit(range);
                else if (!field.empty())
                {
                    const auto block = findEditableMarkdownBlockAt(source, start);
                    if (block.valid && block.kind == MarkdownEditBlockKind::CODE)
                    {
                        StartInlineBlockEdit(block.start, block.end, EditableBlockCardLabel(block.kind));
                        inlineSourceEdit_->SetSelection(static_cast<int>(at), static_cast<int>(at + field.size()));
                    }
                }
                else ResumeMarkdownLine(start + text::convertEol(text::wideToUtf8(snippet + L"\n"),
                    ActiveDocument()->eol).size(), false);
            }});
        };
        add(L"一级标题    #", L"# 标题", L"标题");
        add(L"二级标题    ##", L"## 标题", L"标题");
        add(L"三级标题    ###", L"### 标题", L"标题");
        add(L"无序列表    -", L"- 列表项", L"列表项");
        add(L"有序列表    1.", L"1. 列表项", L"列表项");
        add(L"待办事项    - [ ]", L"- [ ] 待办事项", L"待办事项");
        add(L"引用    >", L"> 引用内容", L"引用内容");
        add(L"分隔线    ***", L"***");
        add(L"表格    3 × 3", text::utf8ToWide(buildMarkdownTable({})));
        add(L"流程图    Mermaid", L"```mermaid\nflowchart TD\n    A[开始] --> B[处理]\n    B --> C[结束]\n```");
        add(L"代码块", L"```\n代码\n```", L"代码");
        add(L"高亮    ==", L"==重点==", L"重点");
        add(L"粗体    **", L"**粗体**", L"粗体");
        add(L"链接    [ ]( )", L"[链接文字](https://example.com)", L"链接文字");
        add(L"行内公式    $", L"$x^2$", L"x^2");

        // 与正文共用主窗口渲染目标，绘制与命中测试都使用客户区 DIP。
        auto lock = window_.LockRender();
        const auto anchor = inlineSourceEdit_->GetArrangedRect();
        const auto view = previewCard_->GetArrangedRect();
        const float width = std::min(232.0f, view.width - 16.0f);
        const float left = view.x + 8.0f;
        const float top = view.y + 6.0f;
        const float bottom = view.y + view.height - 6.0f;
        const float below = anchor.y + anchor.height + 3.0f;
        const float above = anchor.y - 3.0f;
        const float fixed = panel.header + panel.padding;
        if (width < 100.0f || bottom - top < fixed + panel.row) return;
        const int count = static_cast<int>(panel.commands.size());
        const float room = std::max(bottom - below, above - top);
        const int minimum = std::min(5, static_cast<int>((bottom - top - fixed) / panel.row));
        panel.visible = std::clamp(static_cast<int>((room - fixed) / panel.row), minimum, count);
        const float height = fixed + panel.visible * panel.row;
        const float y = bottom - below >= height || bottom - below >= above - top ? below : above - height;
        panel.bounds = ZufyUI::Rect(std::clamp(anchor.x, left, view.x + view.width - width - 8.0f),
            std::clamp(y, top, bottom - height), width, height);
        insertPanel_ = std::move(panel);
        previewEdit_->RequestRepaint();
    }

    void App::CloseMarkdownInsertMenu()
    {
        if (insertPanel_.commands.empty()) return;
        auto lock = window_.LockRender();
        insertPanel_ = {};
        previewEdit_->RequestRepaint();
    }

    bool App::HandleMarkdownInsertMenu(UINT message, WPARAM key, LPARAM data)
    {
        auto& panel = insertPanel_;
        const auto& bounds = panel.bounds;
        const int count = static_cast<int>(panel.commands.size());
        int index = panel.selected;
        bool activate = false;
        switch (message)
        {
        case WM_KEYDOWN:
            switch (key)
            {
            case VK_UP: index = (index + count - 1) % count; break;
            case VK_DOWN: index = (index + 1) % count; break;
            case VK_HOME: index = 0; break;
            case VK_END: index = count - 1; break;
            case VK_RETURN: activate = true; break;
            case VK_ESCAPE: CloseMarkdownInsertMenu(); return true;
            case VK_SHIFT: case VK_CONTROL: return false;
            default: CloseMarkdownInsertMenu(); return false;
            }
            break;
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_MOUSEWHEEL:
        {
            POINT pt{GET_X_LPARAM(data), GET_Y_LPARAM(data)};
            if (message == WM_MOUSEWHEEL) ScreenToClient(window_.GetHwnd(), &pt);
            const float scale = 96.0f / window_.GetDpiScale();
            const float x = pt.x * scale, y = pt.y * scale;
            if (!bounds.Contains(x, y))
            {
                if (message != WM_MOUSEMOVE) CloseMarkdownInsertMenu();
                return false;
            }
            if (message == WM_MOUSEWHEEL)
            {
                index = std::clamp(index + (GET_WHEEL_DELTA_WPARAM(key) > 0 ? -1 : 1), 0, count - 1);
            }
            else
            {
                const float offset = y - bounds.y - panel.header;
                if (offset < 0 || offset >= panel.visible * panel.row) return true;
                index = panel.first + static_cast<int>(offset / panel.row);
                activate = message == WM_LBUTTONDOWN;
            }
            break;
        }
        case WM_KILLFOCUS: case WM_SIZE: case WM_RBUTTONDOWN: case WM_CANCELMODE:
        case WM_NCLBUTTONDOWN: case WM_SYSKEYDOWN:
            CloseMarkdownInsertMenu();
            return false;
        default: return false;
        }
        if (activate)
        {
            auto run = panel.commands[index].run;
            CloseMarkdownInsertMenu();
            run();
        }
        else if (index != panel.selected)
        {
            auto lock = window_.LockRender();
            panel.selected = index;
            panel.first = std::clamp(panel.first, index - panel.visible + 1, index);
            previewEdit_->RequestRepaint();
        }
        return true;
    }

    void App::DrawMarkdownInsertMenu(ID2D1RenderTarget* target)
    {
        const auto& panel = insertPanel_;
        if (!target || panel.commands.empty()) return;
        const bool dark = ZufyUI::ThemeManager::AppTheme().isDark;
        using Color = ZufyUI::Color;
        const auto surface = dark ? Color::FromArgb(255, 38, 42, 50) : Color::FromArgb(255, 255, 255, 255);
        const auto ink = dark ? Color::FromArgb(255, 246, 248, 252) : Color::FromArgb(255, 27, 35, 49);
        const auto muted = dark ? Color::FromArgb(255, 190, 201, 220) : Color::FromArgb(255, 81, 96, 119);
        const auto highlight = Color::FromArgb(255, 31, 94, 195);
        const auto white = Color::FromArgb(255, 255, 255, 255);
        const auto& b = panel.bounds;
        const auto box = D2D1::RoundedRect(D2D1::RectF(b.x, b.y, b.x+b.width, b.y+b.height), 9, 9);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
        if (FAILED(target->CreateSolidColorBrush(surface.ToD2D(), brush.GetAddressOf()))) return;
        target->FillRoundedRectangle(box, brush.Get());
        brush->SetColor(muted.ToD2D());
        target->DrawRoundedRectangle(box, brush.Get(), 1.0f);
        const auto label = MakeFont(14.0f);
        const auto hint = MakeFont(12.0f);
        DrawPreviewTextInRect(target, L"快速插入", MakeFont(13.0f, true), muted,
            {b.x + 7, b.y, 72, panel.header});
        DrawPreviewTextInRect(target, std::to_wstring(panel.selected + 1) + L" / "
            + std::to_wstring(panel.commands.size()), hint, muted,
            {b.x + b.width - 66, b.y, 60, panel.header});
        for (int row = 0; row < panel.visible; ++row)
        {
            const int index = panel.first + row;
            const auto& item = panel.commands[index];
            const float y = b.y + panel.header + row * panel.row;
            const bool selected = index == panel.selected;
            if (selected)
            {
                brush->SetColor(highlight.ToD2D());
                target->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(
                    b.x + 5, y, b.x + b.width - 5, y + panel.row), 5, 5), brush.Get());
            }
            const float w = MeasurePreviewTextWidth(item.label, label) + 4;
            DrawPreviewTextInRect(target, item.label, label, selected ? white : ink,
                {b.x + 14, y, w, panel.row});
            if (!item.hint.empty() && b.width >= 180)
                DrawPreviewTextInRect(target, item.hint, hint, selected ? white : muted,
                    {b.x + b.width - 88, y, 78, panel.row});
        }
    }

    void App::OnInlineSourceChanged(const std::wstring& draft)
    {
        CloseMarkdownInsertMenu();
        if (inlineUpdatingSource_ || !inlineEdit_.active) return;
        if (inlineEdit_.spanEdit || inlineEdit_.lineEdit)
        {
            // 编辑框和输入法都通过 TextChanged 提交文字。等焦点与布局更新后再显示菜单。
            if (!draft.empty() && IsMarkdownSlash(draft.front())
                && inlineSourceEdit_->GetCursorPosition() == 1 && ActiveDocument())
            {
                const auto& source = ActiveDocument()->text;
                const auto start = inlineEdit_.sourceStart;
                if (start <= source.size() && (inlineEdit_.afterTable || !start || source[start - 1] == '\n'))
                    PostMessageW(window_.GetHwnd(), kMarkdownInsertMenuMessage, 0, 0);
            }
            if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
                preview->UpdateInlineEditLayout();
            return;
        }
        RefreshInlineObjectCard();
    }

    void App::RefreshInlineObjectCard()
    {
        if (!inlineEdit_.active || inlineEdit_.lineEdit || inlineEdit_.spanEdit
            || !inlineSourceEdit_ || !previewEdit_ || inlineEdit_.cardLine < 0)
        {
            return;
        }
        auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
        if (!preview)
        {
            return;
        }
        const float arrangedWidth = previewEdit_->GetArrangedRect().width;
        if (arrangedWidth <= 100.0f)
        {
            return;
        }
        const float previewContentWidth = std::max(40.0f, arrangedWidth - 16.0f);
        const float innerWidth = std::max(80.0f, previewContentWidth - 2.0f * kInlineCardPadX);
        const std::wstring source = inlineSourceEdit_->GetText();
        PreviewInlineCard card = inlineEdit_.blockEdit
            ? BuildBlockEditCard(source, inlineEdit_.blockLabel, inlineEdit_.cardLine)
            : BuildInlineCardForSource(source, inlineEdit_.kind, innerWidth,
                inlineEdit_.cardLine);
        preview->UpdateInlineCard(card, source);
    }

    std::ptrdiff_t App::FinishInlineObjectEdit()
    {
        CloseMarkdownInsertMenu();
        if (!inlineEdit_.active || !editor_)
        {
            return 0;
        }
        const InlineObjectEditState state = inlineEdit_;
        const std::string draft = inlineSourceEdit_ ? text::wideToUtf8(inlineSourceEdit_->GetText())
            : std::string();
        const std::string markdown = editor_->GetText();
        std::string replacement;
        if (state.spanEdit || state.lineEdit)
        {
            // 保留草稿末尾的换行；片段之外已有的行分隔符不属于本次替换范围。
            const auto* document = ActiveDocument();
            replacement = (state.afterTable && !draft.empty() ? CurrentEol() : std::string())
                + state.linePrefix + text::convertEol(draft,
                document ? document->eol : EolStyle::LF);
        }
        else if (state.blockEdit)
        {
            // 块编辑：保留原块使用的换行风格，草稿统一为文档换行符后写回。
            std::string eol = CurrentEol();
            if (state.sourceStart != std::string::npos && state.sourceEnd <= markdown.size()
                && state.sourceEnd > state.sourceStart)
            {
                const std::string original = markdown.substr(state.sourceStart,
                    state.sourceEnd - state.sourceStart);
                if (original.find("\r\n") != std::string::npos)
                {
                    eol = "\r\n";
                }
                else if (original.find('\r') != std::string::npos)
                {
                    eol = "\r";
                }
                else if (original.find('\n') != std::string::npos)
                {
                    eol = "\n";
                }
            }
            replacement.reserve(draft.size() + 8);
            for (std::size_t i = 0; i < draft.size(); ++i)
            {
                const char ch = draft[i];
                if (ch == '\r')
                {
                    if (i + 1 < draft.size() && draft[i + 1] == '\n')
                    {
                        ++i;
                    }
                    replacement += eol;
                }
                else if (ch == '\n')
                {
                    replacement += eol;
                }
                else
                {
                    replacement += ch;
                }
            }
        }
        else if (state.kind == MarkdownObjectKind::MERMAID)
        {
            if (state.mermaidRange.start != std::string::npos
                && state.mermaidRange.end <= markdown.size())
            {
                replacement = rebuildMermaidBlock(markdown, state.mermaidRange, draft);
            }
        }
        else
        {
            replacement = formatMathSource(draft, state.kind == MarkdownObjectKind::MATH_DISPLAY,
                state.multiline, CurrentEol());
        }
        std::ptrdiff_t delta = 0;
        bool changed = false;
        const bool rangeValid = state.sourceStart != std::string::npos
            && state.sourceEnd >= state.sourceStart && state.sourceEnd <= markdown.size();
        if (rangeValid && (state.blockEdit || state.spanEdit || state.lineEdit
            || !replacement.empty()))
        {
            const std::string original = markdown.substr(state.sourceStart,
                state.sourceEnd - state.sourceStart);
            if (replacement != original)
            {
                delta = static_cast<std::ptrdiff_t>(replacement.size())
                    - static_cast<std::ptrdiff_t>(state.sourceEnd - state.sourceStart);
                changed = true;
            }
        }

        // 先退出内联态，再重建预览，避免 BuildPreview 再次按活动卡片布局。
        inlineEdit_ = InlineObjectEditState{};
        if (inlineSourceEdit_)
        {
            inlineSourceEdit_->SetVisible(false);
        }
        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
        {
            if (state.lineEdit || state.spanEdit)
            {
                preview->ClearInlineLineEdit();
            }
            else
            {
                preview->ClearInlineCard();
            }
        }
        if (inlineSourceEdit_ && window_.GetFocusedElement() == inlineSourceEdit_.get())
        {
            window_.FocusElement(nullptr);
        }
        if (changed)
        {
            editor_->ReplaceTextRange(state.sourceStart, state.sourceEnd, replacement);
            if (TextDocument* document = ActiveDocument())
            {
                document->text = editor_->GetText();
                document->dirty = true;
            }
        }
        if ((changed || !state.spanEdit) && previewCard_ && previewCard_->IsVisible())
        {
            BuildPreview(false);
        }
        if (changed)
        {
            RefreshTabStrip();
            UpdateWindowTitle();
            UpdateStatus();
        }
        return delta;
    }

    void App::AbandonInlineObjectEdit()
    {
        CloseMarkdownInsertMenu();
        if (!inlineEdit_.active)
        {
            return;
        }
        const bool lineEdit = inlineEdit_.lineEdit || inlineEdit_.spanEdit;
        inlineEdit_ = InlineObjectEditState{};
        if (inlineSourceEdit_)
        {
            inlineSourceEdit_->SetVisible(false);
        }
        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
        {
            if (lineEdit)
            {
                preview->ClearInlineLineEdit();
            }
            else
            {
                preview->ClearInlineCard();
            }
        }
        if (inlineSourceEdit_ && window_.GetFocusedElement() == inlineSourceEdit_.get())
        {
            window_.FocusElement(nullptr);
        }
    }

    void App::OpenMathEditor()
    {
        if (!CanInsertMarkdownBlock() || !editor_)
        {
            ShowMessage(L"数学公式", L"公式编辑仅支持 Markdown 与纯文本文档。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        const std::string text = editor_->GetText();
        const std::size_t selectionStart = editor_->GetSelectionStart();
        const std::size_t selectionEnd = editor_->GetSelectionEnd();
        if (selectionStart == selectionEnd)
        {
            MarkdownMathRange range;
            if (findMathRangeAt(text, selectionStart, range))
            {
                OpenMathEditorForRange(range);
                return;
            }
        }

        const bool hasSelection = selectionEnd > selectionStart;
        std::string initial = hasSelection
            ? trimMarkdownObjectSource(text.substr(selectionStart, selectionEnd - selectionStart))
            : std::string("E = mc^2");
        const bool display = hasSelection && initial.find('\n') != std::string::npos;
        const bool multiline = display;

        MarkdownObjectEditorHost host;
        host.kind = display ? MarkdownObjectKind::MATH_DISPLAY
            : MarkdownObjectKind::MATH_INLINE;
        host.title = hasSelection
            ? (display ? L"插入块级数学公式" : L"插入行内数学公式")
            : L"插入数学公式";
        host.source = initial;
        host.inserting = true;
        host.onApply = [this, selectionStart, selectionEnd, display, multiline](
            const std::string& source)
        {
            const std::string eol = CurrentEol();
            const std::string replacement = formatMathSource(source, display, multiline, eol);
            if (replacement.empty() || !editor_)
            {
                return;
            }
            if (!display)
            {
                ApplyMarkdownSourceEdit(selectionStart, selectionEnd, replacement);
                return;
            }
            const std::string current = editor_->GetText();
            std::string insertion;
            const bool atLineStart = selectionStart == 0
                || current[selectionStart - 1] == '\n';
            if (!atLineStart)
            {
                insertion += eol;
            }
            insertion += replacement;
            if (selectionEnd < current.size() && current[selectionEnd] != '\n')
            {
                insertion += eol;
            }
            ApplyMarkdownSourceEdit(selectionStart, selectionEnd, insertion);
        };
        ShowMarkdownObjectEditorDialog(window_, std::move(host));
    }

    void App::OpenMathEditorForRange(const MarkdownMathRange& range)
    {
        if (!editor_ || range.start == std::string::npos || range.end > editor_->GetText().size()
            || range.contentStart > range.contentEnd || range.contentEnd > range.end)
        {
            return;
        }
        if (previewCard_ && previewCard_->IsVisible() && previewEdit_ && inlineSourceEdit_)
        {
            StartInlineMathEdit(range);
            if (inlineEdit_.active)
            {
                return;
            }
        }
        const std::string text = editor_->GetText();
        const std::string initial = trimMarkdownObjectSource(text.substr(range.contentStart,
            range.contentEnd - range.contentStart));
        MarkdownObjectEditorHost host;
        host.kind = range.display ? MarkdownObjectKind::MATH_DISPLAY
            : MarkdownObjectKind::MATH_INLINE;
        host.title = range.display ? L"编辑块级数学公式" : L"编辑行内数学公式";
        host.source = initial;
        host.inserting = false;
        host.onApply = [this, range](const std::string& source)
        {
            const std::string replacement = formatMathSource(source, range.display,
                range.multiline, CurrentEol());
            if (replacement.empty() || !editor_ || range.end > editor_->GetText().size())
            {
                return;
            }
            ApplyMarkdownSourceEdit(range.start, range.end, replacement);
        };
        ShowMarkdownObjectEditorDialog(window_, std::move(host));
    }

    void App::OpenMermaidEditor()
    {
        if (!CanInsertMarkdownBlock() || !editor_)
        {
            ShowMessage(L"Mermaid 图表", L"Mermaid 图表编辑仅支持 Markdown 与纯文本文档。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        const std::string text = editor_->GetText();
        const std::size_t selectionStart = editor_->GetSelectionStart();
        const std::size_t selectionEnd = editor_->GetSelectionEnd();
        if (selectionStart == selectionEnd)
        {
            MarkdownMermaidRange range;
            if (findMermaidBlockAt(text, selectionStart, range))
            {
                OpenMermaidEditorForRange(range);
                return;
            }
        }

        const bool hasSelection = selectionEnd > selectionStart;
        const std::string templateSource =
            "flowchart TD\n    A[开始] --> B[处理]\n    B --> C[结束]";
        MarkdownObjectEditorHost host;
        host.kind = MarkdownObjectKind::MERMAID;
        host.title = hasSelection ? L"从选区创建 Mermaid 图表" : L"插入 Mermaid 图表";
        host.source = hasSelection
            ? trimMarkdownObjectSource(text.substr(selectionStart, selectionEnd - selectionStart))
            : templateSource;
        host.inserting = true;
        host.onApply = [this, selectionStart, selectionEnd](const std::string& source)
        {
            if (!editor_)
            {
                return;
            }
            const std::string eol = CurrentEol();
            const std::string block = buildMermaidBlock(source, eol);
            const std::string current = editor_->GetText();
            std::string insertion = block;
            const bool atLineStart = selectionStart == 0
                || current[selectionStart - 1] == '\n';
            if (!atLineStart)
            {
                insertion = eol + insertion;
            }
            if (selectionEnd < current.size() && current[selectionEnd] != '\n')
            {
                insertion += eol;
            }
            ApplyMarkdownSourceEdit(selectionStart, selectionEnd, insertion);
        };
        ShowMarkdownObjectEditorDialog(window_, std::move(host));
    }

    void App::OpenMermaidEditorForRange(const MarkdownMermaidRange& range)
    {
        if (!editor_ || range.start == std::string::npos || range.start > range.end
            || range.end > editor_->GetText().size())
        {
            return;
        }
        if (previewCard_ && previewCard_->IsVisible() && previewEdit_ && inlineSourceEdit_)
        {
            StartInlineMermaidEdit(range);
            if (inlineEdit_.active)
            {
                return;
            }
        }
        MarkdownObjectEditorHost host;
        host.kind = MarkdownObjectKind::MERMAID;
        host.title = L"编辑 Mermaid 图表";
        host.source = trimMarkdownObjectSource(range.source);
        host.inserting = false;
        host.onApply = [this, range](const std::string& source)
        {
            if (!editor_)
            {
                return;
            }
            const std::string markdown = editor_->GetText();
            if (range.end > markdown.size())
            {
                return;
            }
            const std::string block = rebuildMermaidBlock(markdown, range, source);
            ApplyMarkdownSourceEdit(range.start, range.end, block);
        };
        ShowMarkdownObjectEditorDialog(window_, std::move(host));
    }

    void App::PickTextColor()
    {
        const TextDocument* document = ActiveDocument();
        if (document == nullptr || !SupportsMarkdownEditing(document->language) || !editor_)
        {
            ShowMessage(L"文字颜色", L"文字颜色标记仅支持 Markdown 与纯文本文档。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        const uint32_t picked = ShowTabColorDialog(window_, 0);
        if (picked == 0)
        {
            return;
        }
        char open[48] = {};
        std::snprintf(open, sizeof(open), "<span style=\"color:#%06X\">", picked & 0xFFFFFFu);
        editor_->WrapSelection(open, "</span>");
        PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
    }

    void App::InsertMarkdownCodeBlock(const std::string& fence, CodeIndentStyle style)
    {
        if (!CanInsertMarkdownBlock() || !editor_)
        {
            return;
        }

        const std::size_t selectionStart = editor_->GetSelectionStart();
        const std::size_t selectionEnd = editor_->GetSelectionEnd();
        const std::string text = editor_->GetText();
        const std::string selected = selectionStart < selectionEnd
            ? text.substr(selectionStart, selectionEnd - selectionStart)
            : std::string();
        const std::string eol = CurrentEol();

        const std::size_t newlineBefore = selectionStart == 0
            ? std::string::npos
            : text.rfind('\n', selectionStart - 1);
        const std::size_t lineBegin = newlineBefore == std::string::npos
            ? 0
            : newlineBefore + 1;
        std::size_t indentEnd = lineBegin;
        while (indentEnd < text.size() && (text[indentEnd] == ' ' || text[indentEnd] == '\t'))
        {
            ++indentEnd;
        }
        const std::string baseIndent = text.substr(lineBegin, indentEnd - lineBegin);

        std::string block = buildFencedCodeBlock(fence, selected, style, baseIndent);
        if (eol != "\n")
        {
            std::size_t position = 0;
            while ((position = block.find('\n', position)) != std::string::npos)
            {
                block.replace(position, 1, eol);
                position += eol.size();
            }
        }

        std::string insertion = block;
        std::size_t leading = 0;
        if (selected.empty())
        {
            const bool atLineStart = selectionStart == 0 || text[selectionStart - 1] == '\n';
            if (!atLineStart)
            {
                insertion = eol + block;
                leading = eol.size();
            }
            if (selectionEnd < text.size() && text[selectionEnd] != '\n')
            {
                insertion += eol;
            }
        }

        editor_->ReplaceTextRange(selectionStart, selectionEnd, insertion);

        std::size_t caret = selectionStart + leading;
        const std::size_t fenceBreak = insertion.find(eol, leading);
        if (fenceBreak != std::string::npos)
        {
            caret = selectionStart + fenceBreak + eol.size();
        }
        editor_->SelectRange(caret, caret);
        PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
    }

    bool App::LoadTableAtCaret(ParsedTable& table)
    {
        if (!editor_)
        {
            return false;
        }
        const std::string text = editor_->GetText();
        return parseMarkdownTableAt(text, editor_->GetCursorPosition(), table);
    }

    bool App::LoadTableAtSelection(ParsedTable& table)
    {
        if (!editor_)
        {
            return false;
        }
        const std::string text = editor_->GetText();
        return parseMarkdownTableForSelection(text, editor_->GetSelectionStart(),
            editor_->GetSelectionEnd(), table);
    }

    void App::ApplyTableGrid(const ParsedTable& table, const TableGrid& grid)
    {
        if (!editor_ || grid.cells.empty() || grid.columns <= 0)
        {
            return;
        }
        const std::string rebuilt = serializeTableGrid(grid, table.eol);
        editor_->ReplaceTextRange(table.start, table.end, rebuilt);
        editor_->SelectRange(table.start, table.start);
        PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
    }

    void App::ApplyTableEdit(const ParsedTable& table,
        std::vector<std::vector<std::string>> rows,
        std::vector<TableAlignment> alignments)
    {
        if (!editor_ || rows.empty())
        {
            return;
        }
        const std::string rebuilt = formatMarkdownTable(rows, alignments, table.eol);
        editor_->ReplaceTextRange(table.start, table.end, rebuilt);
        editor_->SelectRange(table.start, table.start);
        PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
    }

    void App::TableInsertRow(bool below)
    {
        ParsedTable table;
        if (!LoadTableAtCaret(table))
        {
            ShowMessage(L"表格编辑", L"请先将光标放在 Markdown 表格内。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        TableGrid grid = buildTableGrid(table);
        int insertIndex = 1;
        if (table.caretRow > 0)
        {
            insertIndex = below ? table.caretRow + 1 : table.caretRow;
        }
        insertTableGridRow(grid, insertIndex);
        ApplyTableGrid(table, grid);
    }

    void App::TableDeleteRow()
    {
        ParsedTable table;
        if (!LoadTableAtSelection(table))
        {
            ShowMessage(L"表格编辑", L"请先将光标放在 Markdown 表格内。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        const int firstRow = table.hasSelection ? table.selectionFirstRow : table.caretRow;
        const int lastRow = table.hasSelection ? table.selectionLastRow : table.caretRow;
        TableGrid grid = buildTableGrid(table);
        if (!eraseTableGridRows(grid, firstRow, lastRow))
        {
            ShowMessage(L"表格编辑", L"表头行不可删除，请选中数据行。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        ApplyTableGrid(table, grid);
    }

    void App::TableInsertColumn(bool right)
    {
        ParsedTable table;
        if (!LoadTableAtCaret(table))
        {
            ShowMessage(L"表格编辑", L"请先将光标放在 Markdown 表格内。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        TableGrid grid = buildTableGrid(table);
        if (grid.columns <= 0)
        {
            return;
        }
        const int reference = std::clamp(table.caretColumn, 0, grid.columns - 1);
        const TableAlignment inherited = grid.alignments.empty()
            ? TableAlignment::DEFAULT
            : grid.alignments[static_cast<std::size_t>(reference)];
        const int insertIndex = right ? table.caretColumn + 1 : table.caretColumn;
        insertTableGridColumn(grid, insertIndex);
        if (insertIndex >= 0 && insertIndex < static_cast<int>(grid.alignments.size()))
        {
            grid.alignments[static_cast<std::size_t>(insertIndex)] = inherited;
        }
        ApplyTableGrid(table, grid);
    }

    void App::TableDeleteColumn()
    {
        ParsedTable table;
        if (!LoadTableAtSelection(table))
        {
            ShowMessage(L"表格编辑", L"请先将光标放在 Markdown 表格内。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        const int firstColumn = table.hasSelection
            ? table.selectionFirstColumn
            : table.caretColumn;
        const int lastColumn = table.hasSelection
            ? table.selectionLastColumn
            : table.caretColumn;
        TableGrid grid = buildTableGrid(table);
        if (!eraseTableGridColumns(grid, firstColumn, lastColumn))
        {
            ShowMessage(L"表格编辑", L"表格至少保留一列。", ZufyUI::MessageBox::Icon::Info);
            return;
        }
        ApplyTableGrid(table, grid);
    }

    void App::TableMergeCells()
    {
        ParsedTable table;
        if (!LoadTableAtSelection(table))
        {
            ShowMessage(L"表格编辑", L"请先将光标放在 Markdown 表格内。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        const int firstRow = table.hasSelection ? table.selectionFirstRow : table.caretRow;
        const int lastRow = table.hasSelection ? table.selectionLastRow : table.caretRow;
        const int firstColumn = table.hasSelection
            ? table.selectionFirstColumn
            : table.caretColumn;
        const int lastColumn = table.hasSelection
            ? table.selectionLastColumn
            : table.caretColumn;
        if (firstRow == lastRow && firstColumn == lastColumn)
        {
            ShowMessage(L"合并单元格", L"请先选中要合并的多个单元格。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        TableGrid grid = buildTableGrid(table);
        if (!mergeTableGridCells(grid, firstRow, firstColumn, lastRow, lastColumn))
        {
            ShowMessage(L"合并单元格", L"所选区域无法合并。",
                ZufyUI::MessageBox::Icon::Warning);
            return;
        }
        ApplyTableGrid(table, grid);
    }

    void App::TableSplitCell()
    {
        ParsedTable table;
        if (!LoadTableAtCaret(table))
        {
            ShowMessage(L"表格编辑", L"请先将光标放在 Markdown 表格内。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        TableGrid grid = buildTableGrid(table);
        if (!splitTableGridCell(grid, table.caretRow, table.caretColumn))
        {
            ShowMessage(L"合并单元格", L"当前单元格未合并，无需拆分。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        ApplyTableGrid(table, grid);
    }

    void App::TableSetAllAlignment(TableAlignment alignment)
    {
        ParsedTable table;
        if (!LoadTableAtCaret(table))
        {
            ShowMessage(L"表格编辑", L"请先将光标放在 Markdown 表格内。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }
        std::vector<TableAlignment> alignments = table.alignments;
        std::fill(alignments.begin(), alignments.end(), alignment);
        ApplyTableEdit(table, table.rows, std::move(alignments));
    }

    bool App::OnEditorShortcut(int key, int modifiers)
    {
        const bool ctrl = (modifiers & SCMOD_CTRL) != 0;
        const bool shift = (modifiers & SCMOD_SHIFT) != 0;
        const bool alt = (modifiers & SCMOD_ALT) != 0;

        // F5 必须先于字母键归一化判断：VK_F5(0x74) 落在 'a'..'z' 区间，归一化后会被误当成 'T'。
        if (!ctrl && !alt && !shift && key == VK_F5)
        {
            ReloadDocumentFromDisk(activeIndex_, true);
            return true;
        }

        int keyCode = key;
        if (keyCode >= 'a' && keyCode <= 'z')
        {
            keyCode -= 'a' - 'A';
        }

        // Markdown 排版快捷键只在支持 Markdown 编辑的文档中生效，其他格式同步禁用。
        const TextDocument* activeDocument = ActiveDocument();
        const bool markdownEditing = activeDocument != nullptr
            && SupportsMarkdownEditing(activeDocument->language);

        if (ctrl && !alt && !shift && keyCode == 'D')
        {
            if (editor_)
            {
                editor_->DuplicateLine();
            }
            return true;
        }
        if (alt && !ctrl && !shift && keyCode == 'C')
        {
            if (editor_)
            {
                editor_->ToggleLineComment();
            }
            return true;
        }
        if (alt && !ctrl && !shift && (keyCode == VK_UP || keyCode == VK_DOWN))
        {
            if (editor_)
            {
                editor_->MoveLine(keyCode == VK_UP);
            }
            return true;
        }
        if (ctrl && !alt && keyCode == 'S')
        {
            SaveActiveDocument(shift);
            return true;
        }
        if (ctrl && !alt && keyCode == 'O')
        {
            OpenFilesDialog();
            return true;
        }
        if (ctrl && !alt && keyCode == 'N')
        {
            NewDocument(shift ? TextLanguage::MARKDOWN : TextLanguage::PLAIN_TEXT);
            return true;
        }
        if (ctrl && !alt && !shift && keyCode == 'W')
        {
            RequestCloseDocument(activeIndex_);
            return true;
        }
        if (ctrl && shift && !alt && keyCode == 'W')
        {
            SetWysiwygEnabled(!wysiwygEnabled_);
            return true;
        }
        if (ctrl && !alt && keyCode == VK_TAB)
        {
            CycleDocument(shift ? -1 : 1);
            return true;
        }
        if (ctrl && shift && keyCode == 'V')
        {
            CycleViewMode();
            return true;
        }
        if (ctrl && shift && keyCode == 'C')
        {
            if (!markdownEditing)
            {
                return false;
            }
            OpenInsertCodeBlockDialog();
            return true;
        }
        if (ctrl && shift && !alt && keyCode == 'E')
        {
            if (!markdownEditing)
            {
                return false;
            }
            OpenMathEditor();
            return true;
        }
        if (ctrl && shift && !alt && keyCode == 'M')
        {
            if (!markdownEditing)
            {
                return false;
            }
            OpenMermaidEditor();
            return true;
        }
        if (ctrl && shift && !alt && keyCode == 'D')
        {
            ShowDiffWindow();
            return true;
        }
        if (ctrl && !alt && !shift && keyCode == 'T')
        {
            if (!markdownEditing)
            {
                return false;
            }
            OpenInsertTableDialog();
            return true;
        }
        if (ctrl && !alt && !shift && keyCode == 'F')
        {
            ShowFind();
            return true;
        }
        if (ctrl && !alt && !shift && keyCode == 'H')
        {
            ShowReplace();
            return true;
        }
        if (ctrl && shift && !alt && keyCode == 'P')
        {
            ShowCommandPalette();
            return true;
        }
        if (ctrl && !alt && !shift && keyCode == 'P')
        {
            PrintActiveDocument();
            return true;
        }
        if (ctrl && !alt && !shift && keyCode == 'B')
        {
            if (editor_ && markdownEditing)
            {
                editor_->ToggleInlineWrap("**", "**");
            }
            return markdownEditing;
        }
        if (ctrl && shift && !alt && keyCode == 'B')
        {
            ToggleSidebar();
            return true;
        }
        if (alt && !ctrl && keyCode == '0')
        {
            if (editor_)
            {
                editor_->FoldAll(shift);
            }
            return true;
        }
        if (ctrl && alt && keyCode == 'F')
        {
            if (editor_)
            {
                editor_->FoldCurrentLevel(shift);
            }
            return true;
        }
        if (ctrl && !alt && !shift && keyCode == 'I')
        {
            if (editor_ && markdownEditing)
            {
                editor_->ToggleInlineWrap("*", "*");
            }
            return markdownEditing;
        }
        if (ctrl && !alt && !shift && keyCode == 'K')
        {
            if (editor_ && markdownEditing)
            {
                editor_->InsertLink();
            }
            return markdownEditing;
        }
        if (ctrl && !alt && keyCode == VK_OEM_3)
        {
            if (editor_ && markdownEditing)
            {
                editor_->ToggleInlineWrap("`", "`");
            }
            return markdownEditing;
        }
        if (ctrl && shift && keyCode == 'F')
        {
            FormatActiveDocument();
            return true;
        }
        if (ctrl && shift && keyCode == 'K')
        {
            ValidateData(true, true, true);
            return true;
        }
        if (ctrl && !alt && keyCode == VK_OEM_2)
        {
            ShowShortcuts();
            return true;
        }
        if (alt && !ctrl && keyCode == 'Z')
        {
            ToggleWrap();
            return true;
        }
        if (alt && shift && keyCode == 'F')
        {
            FormatActiveDocument();
            return true;
        }
        if (alt && shift && keyCode == 'V')
        {
            ValidateData(true, true, true);
            return true;
        }
        if (keyCode == VK_TAB && !ctrl && !alt)
        {
            const TextDocument* document = ActiveDocument();
            if (document != nullptr && SupportsMarkdownEditing(document->language) && editor_)
            {
                editor_->IndentSelection(!shift);
            }
            else if (editor_)
            {
                editor_->IndentWithTab(shift);
            }
            return true;
        }
        if (keyCode == VK_RETURN && !ctrl && !alt)
        {
            const TextDocument* document = ActiveDocument();
            if (document != nullptr && SupportsMarkdownEditing(document->language) && editor_)
            {
                if (editor_->HandleListEnter())
                {
                    return true;
                }
            }
        }

        return false;
    }

    void App::ShowAbout()
    {
        std::vector<ThemeLicenseEntry> licenses;
        for (const ThemeConfig& theme : themeSystem_.Themes())
        {
            if (theme.id == "easypad-fresh")
            {
                continue;
            }
            ThemeLicenseEntry entry;
            entry.name = Utf8ToWide(theme.name);
            entry.author = Utf8ToWide(theme.author);
            entry.license = Utf8ToWide(theme.license);
            entry.url = Utf8ToWide(theme.url);
            licenses.push_back(std::move(entry));
        }
        ShowAboutDialog(window_, licenses);
    }

    void App::ShowShortcuts()
    {
        ShowShortcutsDialog(window_);
    }

    void App::ShowCommandPalette()
    {
        std::vector<CommandPaletteEntry> entries;
        for (const CommandDescriptor& command : ExtensionRegistry::Instance().Commands())
        {
            if (!command.enabled)
            {
                continue;
            }
            CommandPaletteEntry entry;
            entry.id = command.id;
            entry.title = Utf8ToWide(command.title);
            entry.category = Utf8ToWide(command.category);
            entry.shortcut = Utf8ToWide(command.shortcut);
            entries.push_back(std::move(entry));
        }
        ShowCommandPaletteDialog(window_, entries, [this](const std::string& id)
        {
            ObservationMetrics::Instance().RecordCommand(id);
            if (id == "builtin.file.save")
            {
                SaveActiveDocument(false);
            }
            else if (id == "builtin.file.saveAs")
            {
                SaveActiveDocument(true);
            }
            else if (id == "builtin.file.reload")
            {
                ReloadDocumentFromDisk(activeIndex_, true);
            }
            else if (id == "builtin.file.encoding.utf8")
            {
                ConvertActiveEncoding(TextEncoding::UTF8);
            }
            else if (id == "builtin.file.encoding.utf8bom")
            {
                ConvertActiveEncoding(TextEncoding::UTF8_BOM);
            }
            else if (id == "builtin.file.encoding.utf16le")
            {
                ConvertActiveEncoding(TextEncoding::UTF16_LE);
            }
            else if (id == "builtin.file.encoding.utf16be")
            {
                ConvertActiveEncoding(TextEncoding::UTF16_BE);
            }
            else if (id == "builtin.file.eol.lf")
            {
                ConvertActiveEol(EolStyle::LF);
            }
            else if (id == "builtin.file.eol.crlf")
            {
                ConvertActiveEol(EolStyle::CRLF);
            }
            else if (id == "builtin.edit.find")
            {
                ShowFind();
            }
            else if (id == "builtin.edit.replace")
            {
                ShowReplace();
            }
            else if (id == "builtin.edit.duplicateLine")
            {
                if (editor_)
                {
                    editor_->DuplicateLine();
                }
            }
            else if (id == "builtin.edit.deleteLine")
            {
                if (editor_)
                {
                    editor_->DeleteLine();
                }
            }
            else if (id == "builtin.edit.moveLineUp")
            {
                if (editor_)
                {
                    editor_->MoveLine(true);
                }
            }
            else if (id == "builtin.edit.moveLineDown")
            {
                if (editor_)
                {
                    editor_->MoveLine(false);
                }
            }
            else if (id == "builtin.edit.toggleComment")
            {
                if (editor_)
                {
                    editor_->ToggleLineComment();
                }
            }
            else if (id == "builtin.format.json")
            {
                FormatActiveDocument();
            }
            else if (id == "builtin.validate.data")
            {
                ValidateData(true, true, true);
            }
            else if (id == "builtin.table.pasteCsv")
            {
                PasteClipboardAsMarkdownTable();
            }
            else if (id == "builtin.table.copyCsv")
            {
                CopyCurrentTableAsCsv();
            }
            else if (id == "builtin.export.bundle")
            {
                ExportDocumentBundle();
            }
            else if (id == "builtin.export.html")
            {
                ExportActiveDocumentAsHtml();
            }
            else if (id == "builtin.view.preview")
            {
                CycleViewMode();
            }
            else if (id == "builtin.view.commandPalette")
            {
                ShowCommandPalette();
            }
        });
        PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
    }

    void App::ShowDiffWindow()
    {
        // 文档对比窗口直接复用当前主题解析出的编辑器调色板，保证与主编辑器同一主题。
        ShowDiffWindowDialog(window_, BuildEditorPalette(themeSystem_.Resolved()));
        PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
    }

    void App::ShowFind()
    {
        ShowFindReplaceDialog(window_, BuildFindReplaceHost(), false);
        if (editorPane_->IsVisible() && GetForegroundWindow() == window_.GetHwnd())
            PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
    }

    void App::ShowReplace()
    {
        ShowFindReplaceDialog(window_, BuildFindReplaceHost(), true);
        if (editorPane_->IsVisible() && GetForegroundWindow() == window_.GetHwnd())
            PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
    }

    void App::PrintActiveDocument()
    {
        RunPrintFlow(false);
    }

    void App::ExportActivePdf()
    {
        RunPrintFlow(true);
    }

    void App::RunPrintFlow(bool exportPdf)
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || editor_ == nullptr)
        {
            return;
        }
        const std::size_t selectionStart = editor_->GetSelectionStart();
        const std::size_t selectionEnd = editor_->GetSelectionEnd();
        const bool hasSelection = selectionEnd > selectionStart;

        PrintSettingsHost host;
        host.settings = printSettings_;
        host.documentTitle = document->name;
        host.hasSelection = hasSelection;
        host.selectionOnly = hasSelection;
        ShowPrintSettingsDialog(window_, host);
        if (!host.accepted)
        {
            return;
        }
        printSettings_ = host.settings;
        const bool selectionOnly = host.selectionOnly && hasSelection;

        PrintJobOptions options;
        options.title = document->name.empty() ? L"EasyPad 文档" : document->name;
        options.markdown = document->language == TextLanguage::MARKDOWN;
        options.text = selectionOnly
            ? editor_->GetTextRange(selectionStart, selectionEnd)
            : editor_->GetText();
        options.baseDir = document->path.empty() ? std::wstring() : ParentPathOf(document->path);
        const syntax::SyntaxHighlightSettings& highlightSettings = themeSystem_.HighlightSettings();
        options.codeFontFamily = text::utf8ToWide(
            fonts::resolveFamilyUtf8(highlightSettings.codeFont, fonts::Role::CODE));
        options.settings = host.settings;

        if (exportPdf)
        {
            std::wstring stem = options.title;
            const std::size_t dot = stem.rfind(L'.');
            if (dot != std::wstring::npos && dot > 0)
            {
                stem.resize(dot);
            }
            ZufyUI::FileDialogOptions saveOptions;
            saveOptions.title = L"导出为 PDF";
            saveOptions.save = true;
            saveOptions.addAllFiles = false;
            saveOptions.defaultFileName = stem + L".pdf";
            saveOptions.defaultExtension = L"pdf";
            ZufyUI::FileFilter filter;
            filter.label = L"PDF 文件";
            filter.patterns = { L"*.pdf" };
            saveOptions.filters = { filter };
            if (!document->path.empty())
            {
                saveOptions.initialDir = ParentPathOf(document->path);
            }
            const std::optional<std::wstring> picked =
                ZufyUI::FileDialog::SaveOne(window_.GetHwnd(), saveOptions);
            if (!picked.has_value() || picked->empty())
            {
                return;
            }
            std::wstring error;
            if (!ExportDocumentToPdf(options, *picked, error))
            {
                ShowMessage(L"导出 PDF 失败", error, ZufyUI::MessageBox::Icon::Error);
                return;
            }
            ShowSuccessMessage(L"导出为 PDF", L"已导出：\n" + *picked);
            return;
        }

        std::wstring error;
        if (!PrintDocumentInteractive(window_.GetHwnd(), options, error))
        {
            if (!error.empty())
            {
                ShowMessage(L"打印失败", error, ZufyUI::MessageBox::Icon::Error);
            }
            return;
        }
    }

    FindReplaceHost App::BuildFindReplaceHost()
    {
        if (inlineEdit_.active) FinishInlineObjectEdit();
        if (tableCellEdit_.active) FinishTableCellEdit(false);
        FindReplaceHost host;
        const bool previewOnly = previewCard_ && previewCard_->IsVisible()
            && editorPane_ && !editorPane_->IsVisible();
        host.initialQuery = previewOnly ? lastFindQuery_ : PreferredSearchQuery(editor_.get(), lastFindQuery_);
        if (previewEdit_ && previewCard_ && previewCard_->IsVisible() && previewEdit_->HasSelection())
        {
            const auto selected = previewEdit_->GetSelectedText();
            if (selected.size() <= 512 && selected.find_first_of(L"\r\n") == std::wstring::npos)
                host.initialQuery = selected;
        }
        host.initialReplacement = lastReplaceText_;
        host.initialOptions = lastSearchOptions_;
        host.search = [this](const std::wstring& query, const SearchOptions& options, bool advance)
        {
            return SearchDocuments(query, options, advance);
        };
        host.showGlobalResults = [this](const std::wstring& query,
            const SearchOptions& options)
        {
            lastFindQuery_ = query;
            lastSearchOptions_ = options;
            ShowGlobalSearchResults(query, options);
            return static_cast<int>(globalSearchHits_.size());
        };
        host.refreshGlobalResults = [this](const std::wstring& query,
            const SearchOptions& options)
        {
            if (!showSearchResults_ || query.empty())
            {
                return;
            }
            globalSearchQuery_ = query;
            globalSearchOptions_ = options;
            RefreshGlobalSearchResults();
        };
        host.replaceCurrent = [this](const std::wstring& query,
            const std::wstring& replacement, const SearchOptions& options) -> int
        {
            lastFindQuery_ = query;
            lastReplaceText_ = replacement;
            lastSearchOptions_ = options;
            if (!editor_)
            {
                return 0;
            }
            // 重新核对非模态窗口打开期间可能变化的选区和文件。
            auto current = SearchDocuments(query, options, false);
            if (!current.current && current.total) current = SearchDocuments(query, options, true);
            if (!current.current) return 0;
            const int replaced = editor_->ReplaceCurrent(text::wideToUtf8(query),
                text::wideToUtf8(replacement), ToEditorSearchOptions(options));
            if (replaced > 0)
            {
                TextDocument* document = ActiveDocument();
                if (document != nullptr)
                {
                    document->text = editor_->GetText();
                    document->dirty = true;
                    document->editedInSession = true;
                    document->issues.clear();
                    editor_->SetIssues(document->issues);
                    BuildPreview(false);
                    RefreshTabStrip();
                    UpdateWindowTitle();
                    UpdateStatus();
                    if (showProblems_)
                    {
                        UpdateProblemsPanel();
                    }
                    if (showSearchResults_ && !globalSearchQuery_.empty())
                    {
                        RefreshGlobalSearchResults();
                    }
                }
            }
            return replaced;
        };
        host.replaceAll = [this](const std::wstring& query,
            const std::wstring& replacement, const SearchOptions& options) -> int
        {
            lastFindQuery_ = query;
            lastReplaceText_ = replacement;
            lastSearchOptions_ = options;
            const std::string needle = ExpandSearchQuery(text::wideToUtf8(query),
                options.newlineMode);
            const std::string replacementText = text::wideToUtf8(replacement);
            if (needle.empty())
            {
                return 0;
            }

            if (inlineEdit_.active) FinishInlineObjectEdit();
            if (tableCellEdit_.active) FinishTableCellEdit(false);
            const int activeReplaced = editor_ ? editor_->ReplaceAll(text::wideToUtf8(query),
                replacementText, ToEditorSearchOptions(options)) : 0;
            int total = activeReplaced;
            if (options.global)
            {
                for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
                {
                    TextDocument& document = documents_[i];
                    if (i == activeIndex_) continue;
                    const int matches = static_cast<int>(text::findAllMatches(
                        document.text, needle, options.matchCase, options.wholeWord,
                        options.useRegex).size());
                    if (matches == 0)
                    {
                        continue;
                    }
                    document.text = text::replaceAllMatches(document.text, needle,
                        replacementText, options.matchCase, options.wholeWord,
                        options.useRegex);
                    total += matches;
                    document.dirty = true;
                    document.editedInSession = true;
                    document.issues.clear();
                }
            }

            TextDocument* document = ActiveDocument();
            if (document != nullptr && editor_)
            {
                document->text = editor_->GetText();
                if (activeReplaced > 0)
                {
                    document->dirty = true;
                    document->editedInSession = true;
                    document->issues.clear();
                    editor_->SetIssues(document->issues);
                    BuildPreview(false);
                }
            }
            RefreshTabStrip();
            UpdateWindowTitle();
            UpdateStatus();
            if (showProblems_)
            {
                UpdateProblemsPanel();
            }
            if (showSearchResults_ && !globalSearchQuery_.empty())
            {
                RefreshGlobalSearchResults();
            }
            return total;
        };
        return host;
    }

    SearchHit App::SearchDocuments(const std::wstring& query, const SearchOptions& options,
        bool advance)
    {
        SearchHit hit;
        if (!editor_ || !ActiveDocument()) return hit;
        const std::string needle = ExpandSearchQuery(text::wideToUtf8(query), options.newlineMode);
        if (needle.empty())
        {
            editor_->ClearSearchHighlights();
            previewMatches_.clear();
            UpdatePreviewSearch(false);
            return hit;
        }
        lastFindQuery_ = query;
        lastSearchOptions_ = options;
        if (inlineEdit_.active) FinishInlineObjectEdit();
        if (tableCellEdit_.active) FinishTableCellEdit(false);
        ActiveDocument()->text = editor_->GetText();
        std::vector<text::MatchRanges> files(documents_.size());
        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            if (i != activeIndex_ && !options.global) continue;
            files[i] = text::findAllMatches(documents_[i].text, needle, options.matchCase,
                options.wholeWord, options.useRegex);
        }
        const auto position = text::locateMatch(files, activeIndex_, editor_->GetSelectionStart(),
            editor_->GetSelectionEnd(), advance);
        hit.total = position.total;
        hit.current = position.current;
        if (position.document >= 0 && position.document != activeIndex_)
            ActivateDocument(position.document, true);
        if (previewNeedsRefresh_ && previewCard_ && previewCard_->IsVisible()) BuildPreview(false);
        if (editorPane_->IsVisible())
            editor_->HighlightMatches(text::wideToUtf8(query), ToEditorSearchOptions(options));
        if (position.index >= 0)
        {
            const auto& range = files[activeIndex_][position.index];
            editor_->SelectRange(range.first, range.second);
            hit.location = documents_[activeIndex_].name;
        }
        previewMatchDocument_ = activeIndex_;
        previewMatchIndex_ = position.index;
        previewMatches_ = std::move(files[activeIndex_]);
        UpdatePreviewSearch(true);
        return hit;
    }

    void App::UpdatePreviewSearch(bool reveal)
    {
        auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
        if (!preview) return;
        if (previewMatchDocument_ != activeIndex_ || previewMatches_.empty()
            || !previewCard_ || !previewCard_->IsVisible() || !ActiveDocument())
        {
            preview->SetSearchMarks({});
            return;
        }
        const auto& source = ActiveDocument()->text;
        const auto& matches = previewMatches_;
        const bool current = previewMatchIndex_ >= 0 && previewMatchIndex_ < static_cast<int>(matches.size());
        if (reveal && current && previewLazy_ && !previewLazyBusy_)
        {
            // 只加载到目标所在分块，避免为一次查找排版整篇长文档。
            while (previewLazy_->nextChunk < previewLazy_->ranges.size()
                && previewLazy_->ranges[previewLazy_->nextChunk].start < matches[previewMatchIndex_].second)
            {
                if (!AppendNextPreviewChunk()) break;
            }
        }
        std::vector<PreviewTextEdit::SearchMark> marks;
        int target = -1;
        for (int line = 0; line < preview->LineCount(); ++line)
        {
            int column = 0;
            for (const auto& run : preview->GetRichLineRuns(line))
            {
                const int base = column;
                column += static_cast<int>(run.text.size());
                if (run.sourceStart >= run.sourceEnd || run.sourceEnd > source.size()) continue;
                auto it = std::lower_bound(matches.begin(), matches.end(), run.sourceStart,
                    [](const auto& range, std::size_t start) { return range.second <= start; });
                if (it == matches.end() || it->first >= run.sourceEnd) continue;
                const auto map = mapRenderedTextToSource(source, run.sourceStart, run.sourceEnd, run.text);
                auto offset = [&](std::size_t byte)
                {
                    return static_cast<int>(std::lower_bound(map.begin(), map.end() - 1, byte) - map.begin());
                };
                for (; it != matches.end() && it->first < run.sourceEnd; ++it)
                {
                    const int from = offset(it->first), to = offset(it->second);
                    if (to <= from) continue;
                    const bool selected = it - matches.begin() == previewMatchIndex_;
                    marks.push_back({line, base + from, to - from, selected});
                    if (selected && target < 0) target = line;
                }
            }
        }
        preview->SetSearchMarks(std::move(marks));
        if (!reveal || !current) return;
        // 链接地址等不直接显示的 Markdown 源码仍可定位到对应的渲染行。
        if (target < 0)
        {
            std::size_t nearest = 0;
            for (const auto& [line, start] : previewLineSourceOffsets_)
            {
                if (start <= matches[previewMatchIndex_].first && start >= nearest)
                {
                    nearest = start;
                    target = line;
                }
            }
        }
        if (target >= 0)
        {
            const float top = preview->GetLineTopOffsetY(target);
            const float height = preview->GetArrangedRect().height;
            const float scroll = preview->GetScrollOffsetY();
            // 居中的查找窗口会挡住正文中部，目标尽量停在视口上方。
            if (top < scroll || top + 36 > scroll + height || (top > scroll + height * 0.3f
                && top < scroll + height * 0.7f))
                preview->SnapScrollOffsetY(std::max(0.0f, top - height * 0.22f));
        }
    }

    ZufyUI::FastButton App::ShowMessage(const std::wstring& title, const std::wstring& content,
        ZufyUI::MessageBox::Icon icon, ZufyUI::FastButton buttons)
    {
        CalmMessageOptions options;
        options.title = title;
        options.content = content;
        switch (icon)
        {
        case ZufyUI::MessageBox::Icon::Warning:
            options.kind = MessageKind::Warning;
            break;
        case ZufyUI::MessageBox::Icon::Error:
            options.kind = MessageKind::Error;
            break;
        case ZufyUI::MessageBox::Icon::Info:
        case ZufyUI::MessageBox::Icon::Question:
        case ZufyUI::MessageBox::Icon::None:
        default:
            options.kind = MessageKind::Info;
            break;
        }
        options.buttons = buttons;
        if (ZufyUI::HasFlag(buttons, ZufyUI::FastButton::Yes))
        {
            options.secondaryLabel = L"取消";
            if (title.find(L"删除") != std::wstring::npos)
            {
                options.primaryLabel = L"删除";
                options.dangerLabel = L"删除";
            }
            else if (title.find(L"重新加载") != std::wstring::npos)
            {
                options.primaryLabel = L"重新加载";
            }
            else
            {
                options.primaryLabel = L"确定";
            }
        }
        return ShowCalmMessageBox(window_, options);
    }

    ZufyUI::FastButton App::ShowSuccessMessage(const std::wstring& title, const std::wstring& content)
    {
        CalmMessageOptions options;
        options.title = title;
        options.content = content;
        options.kind = MessageKind::Success;
        options.buttons = ZufyUI::FastButton::OK;
        return ShowCalmMessageBox(window_, options);
    }

    App::TextDocument* App::ActiveDocument()
    {
        if (activeIndex_ < 0 || activeIndex_ >= static_cast<int>(documents_.size()))
        {
            return nullptr;
        }
        return &documents_[activeIndex_];
    }

    const App::TextDocument* App::ActiveDocument() const
    {
        if (activeIndex_ < 0 || activeIndex_ >= static_cast<int>(documents_.size()))
        {
            return nullptr;
        }
        return &documents_[activeIndex_];
    }
}
