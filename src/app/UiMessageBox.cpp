#include "UiMessageBox.h"

#include "AppFonts.h"
#include "UiTheme.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <d2d1.h>
#include <dwmapi.h>
#include <windows.h>
#include <wrl/client.h>

#undef min
#undef max

namespace easypad
{
    namespace
    {
        using Microsoft::WRL::ComPtr;
        using ZufyUI::Color;

        constexpr UINT_PTR kAnimTimerId = 0x4D21;
        constexpr float kCardRadius = 12.0f;
        constexpr float kCardPadding = 22.0f;
        constexpr float kBadgeSize = 40.0f;
        constexpr float kBadgeRadius = 12.0f;
        constexpr float kActionHeight = 36.0f;
        constexpr float kActionGap = 10.0f;
        constexpr float kActionPadding = 36.0f;
        constexpr float kBodyLineHeight = 21.875f;   // 正文统一行高
        constexpr float kDetailLineHeight = 18.0f;
        constexpr float kShadowHaloDip = 72.0f;      // 软阴影外扩，窗口外扩留足绘制空间
        constexpr float kEntryDurationMs = 165.0f;
        constexpr float kScrimDurationMs = 140.0f;
        constexpr float kBadgeDelayMs = 20.0f;
        constexpr float kBadgeDurationMs = 145.0f;
        constexpr float kExitDurationMs = 95.0f;
        constexpr float kCopyFeedbackMs = 1600.0f;

        // ==================== 颜色工具 ====================

        Color Opaque(Color color)
        {
            color.a = 1.0f;
            return color;
        }

        Color WithAlpha(Color color, float alpha)
        {
            color.a = std::clamp(alpha, 0.0f, 1.0f);
            return color;
        }

        Color MixColor(const Color& from, const Color& to, float amount)
        {
            return Color::Lerp(from, to, std::clamp(amount, 0.0f, 1.0f));
        }

        float LinearizeChannel(float channel)
        {
            channel = std::clamp(channel, 0.0f, 1.0f);
            return channel <= 0.03928f ? channel / 12.92f
                                       : std::pow((channel + 0.055f) / 1.055f, 2.4f);
        }

        float RelativeLuminance(const Color& color)
        {
            return 0.2126f * LinearizeChannel(color.r)
                + 0.7152f * LinearizeChannel(color.g)
                + 0.0722f * LinearizeChannel(color.b);
        }

        float ContrastRatio(const Color& a, const Color& b)
        {
            float first = RelativeLuminance(a);
            float second = RelativeLuminance(b);
            if (first < second) std::swap(first, second);
            return (first + 0.05f) / (second + 0.05f);
        }

        /** @brief 保证前景色在指定背景上达到最低对比度；仅在不达标时按需调整。 */
        Color EnsureContrast(Color foreground, const Color& background, float minimumRatio)
        {
            const Color bg = Opaque(background);
            foreground = Opaque(foreground);
            if (ContrastRatio(foreground, bg) >= minimumRatio) return foreground;
            const Color toward = RelativeLuminance(bg) < 0.45f
                ? Color(1.0f, 1.0f, 1.0f, 1.0f)
                : Color(0.0f, 0.0f, 0.0f, 1.0f);
            Color best = foreground;
            float bestRatio = ContrastRatio(foreground, bg);
            for (int step = 1; step <= 20; ++step)
            {
                const Color candidate = MixColor(foreground, toward, static_cast<float>(step) / 20.0f);
                const float ratio = ContrastRatio(candidate, bg);
                if (ratio > bestRatio)
                {
                    best = candidate;
                    bestRatio = ratio;
                }
                if (ratio >= minimumRatio) return candidate;
            }
            return best;
        }

        /** @brief 为实色按钮选择高对比文字：浅色强调色用同色系深墨字，深色强调色用白字。 */
        Color ContrastInk(const Color& background)
        {
            const Color bg = Opaque(background);
            const Color white(1.0f, 1.0f, 1.0f, 1.0f);
            const Color darkInk = MixColor(bg, Color(0.0f, 0.0f, 0.0f, 1.0f), 0.86f);
            return ContrastRatio(white, bg) >= ContrastRatio(darkInk, bg) ? white : darkInk;
        }

        // ==================== 几何与布局工具 ====================

        D2D1_RECT_F MakeRect(float left, float top, float width, float height)
        {
            return D2D1::RectF(left, top, left + width, top + height);
        }

        D2D1_RECT_F GrowRect(const D2D1_RECT_F& r, float amount)
        {
            return D2D1::RectF(r.left - amount, r.top - amount, r.right + amount, r.bottom + amount);
        }

        D2D1_RECT_F ShrinkRect(const D2D1_RECT_F& r, float amount)
        {
            return GrowRect(r, -amount);
        }

        D2D1_RECT_F MoveRect(const D2D1_RECT_F& r, float dx, float dy)
        {
            return D2D1::RectF(r.left + dx, r.top + dy, r.right + dx, r.bottom + dy);
        }

        D2D1_POINT_2F MidPoint(const D2D1_RECT_F& r)
        {
            return D2D1::Point2F((r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f);
        }

        bool PointInside(const D2D1_RECT_F& r, float x, float y)
        {
            return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
        }

        // ==================== 缓动函数 ====================

        float EaseOutCubic(float t)
        {
            t = std::clamp(t, 0.0f, 1.0f);
            const float u = 1.0f - t;
            return 1.0f - u * u * u;
        }

        float EaseInOutCubic(float t)
        {
            t = std::clamp(t, 0.0f, 1.0f);
            if (t < 0.5f) return 4.0f * t * t * t;
            const float u = -2.0f * t + 2.0f;
            return 1.0f - u * u * u * 0.5f;
        }

        /** @brief CSS cubic-bezier(x1, y1, x2, y2) 求值（二分求解 x 方向，返回 y）。 */
        float CubicBezierValue(float x1, float y1, float x2, float y2, float x)
        {
            x = std::clamp(x, 0.0f, 1.0f);
            auto axis = [](float t, float p1, float p2)
            {
                const float u = 1.0f - t;
                return 3.0f * u * u * t * p1 + 3.0f * u * t * t * p2 + t * t * t;
            };
            float low = 0.0f;
            float high = 1.0f;
            for (int iteration = 0; iteration < 24; ++iteration)
            {
                const float mid = (low + high) * 0.5f;
                if (axis(mid, x1, x2) < x) low = mid;
                else high = mid;
            }
            return axis((low + high) * 0.5f, y1, y2);
        }

        // ==================== 内容解析 ====================

        struct ParsedMessageContent
        {
            std::wstring body;
            std::vector<std::wstring> details;
        };

        std::wstring NormalizeNewlines(const std::wstring& text)
        {
            std::wstring output;
            output.reserve(text.size());
            for (std::size_t i = 0; i < text.size(); ++i)
            {
                if (text[i] == L'\r')
                {
                    if (i + 1 < text.size() && text[i + 1] == L'\n') ++i;
                    output.push_back(L'\n');
                }
                else
                {
                    output.push_back(text[i]);
                }
            }
            return output;
        }

        std::wstring TrimLine(const std::wstring& text)
        {
            std::size_t begin = 0;
            std::size_t end = text.size();
            auto blank = [](wchar_t ch)
            {
                return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n' || ch == L'\u3000';
            };
            while (begin < end && blank(text[begin])) ++begin;
            while (end > begin && blank(text[end - 1])) --end;
            return text.substr(begin, end - begin);
        }

        /** @brief 判断整行是否为一个独立路径（盘符、UNC、POSIX 绝对路径或相对路径）。 */
        bool IsPathLikeLine(const std::wstring& line)
        {
            if (line.size() < 3 || line.size() > 300) return false;
            const wchar_t first = line[0];
            const bool driveLetter = ((first >= L'A' && first <= L'Z') || (first >= L'a' && first <= L'z'))
                && line[1] == L':' && (line[2] == L'\\' || line[2] == L'/');
            if (driveLetter) return true;
            if (line.size() >= 2 && line[0] == L'\\' && line[1] == L'\\') return true;
            if (line[0] == L'/' && line.find(L'/', 1) != std::wstring::npos) return true;
            if (line.rfind(L"./", 0) == 0 || line.rfind(L"../", 0) == 0) return true;
            return false;
        }

        /** @brief 从正文中剥离独立的路径行（保留在正文里的路径文字不受影响），供详情面板展示。 */
        ParsedMessageContent SplitMessageContent(const std::wstring& raw)
        {
            ParsedMessageContent result;
            const std::wstring normalized = NormalizeNewlines(raw);
            std::vector<std::vector<std::wstring>> blocks;
            std::vector<std::wstring> current;
            auto flushBlock = [&blocks, &current]()
            {
                if (!current.empty())
                {
                    blocks.push_back(current);
                    current.clear();
                }
            };

            std::size_t start = 0;
            while (start <= normalized.size())
            {
                const std::size_t breakPos = normalized.find(L'\n', start);
                const std::wstring rawLine = breakPos == std::wstring::npos
                    ? normalized.substr(start)
                    : normalized.substr(start, breakPos - start);
                const std::wstring line = TrimLine(rawLine);
                if (line.empty()) flushBlock();
                else current.push_back(line);
                if (breakPos == std::wstring::npos) break;
                start = breakPos + 1;
            }
            flushBlock();

            std::vector<std::wstring> details;
            std::vector<std::wstring> bodyBlocks;
            for (const std::vector<std::wstring>& block : blocks)
            {
                std::vector<std::wstring> kept;
                for (const std::wstring& line : block)
                {
                    if (IsPathLikeLine(line))
                    {
                        if (std::find(details.begin(), details.end(), line) == details.end())
                        {
                            details.push_back(line);
                        }
                    }
                    else
                    {
                        kept.push_back(line);
                    }
                }
                if (!kept.empty())
                {
                    std::wstring paragraph;
                    for (std::size_t i = 0; i < kept.size(); ++i)
                    {
                        if (i > 0) paragraph.push_back(L'\n');
                        paragraph += kept[i];
                    }
                    bodyBlocks.push_back(std::move(paragraph));
                }
            }

            if (details.empty())
            {
                std::wstring body = normalized;
                while (!body.empty() && (body.front() == L'\n' || body.front() == L'\r')) body.erase(body.begin());
                while (!body.empty() && (body.back() == L'\n' || body.back() == L'\r')) body.pop_back();
                result.body = std::move(body);
                return result;
            }

            for (std::size_t i = 0; i < bodyBlocks.size(); ++i)
            {
                if (i > 0) result.body += L"\n\n";
                result.body += bodyBlocks[i];
            }
            result.details = std::move(details);
            return result;
        }

        // ==================== 语义与按钮模型 ====================

        enum class Glyph
        {
            Success,
            Warning,
            Error,
            Info,
            Close,
            Copy,
            Check
        };

        Glyph GlyphForKind(MessageKind kind)
        {
            switch (kind)
            {
            case MessageKind::Success: return Glyph::Success;
            case MessageKind::Warning: return Glyph::Warning;
            case MessageKind::Error: return Glyph::Error;
            case MessageKind::Info:
            default: return Glyph::Info;
            }
        }

        enum class ActionStyle
        {
            Ghost,
            Primary,
            Danger
        };

        struct ActionButton
        {
            ZufyUI::FastButton result = ZufyUI::FastButton::None;
            std::wstring label;
            ActionStyle style = ActionStyle::Primary;
            D2D1_RECT_F relRect{};
            D2D1_RECT_F rect{};
            float hover = 0.0f;
            float press = 0.0f;
        };

        struct CalmVisuals
        {
            bool dark = true;
            Color cardTop, cardBottom, cardBorder, cardHighlight;
            Color title, body;
            Color panelBg, panelBorder, detailText;
            Color link, linkHover, linkHoverBg;
            Color closeIcon, closeHoverIcon, closeHoverBg, closePressBg;
            Color ghostText, ghostBorder, ghostHoverBg, ghostHoverBorder, ghostPressBg;
            Color focusRing;
            Color sem, semSoft, semBorder, semHighlight;
            Color primaryBg, primaryHover, primaryPress, primaryInk;
            Color dangerBg, dangerHover, dangerPress, dangerInk;
            Color scrim, shadow;
        };

        struct PaintCtx
        {
            ID2D1DeviceContext* rt = nullptr;
            ComPtr<ID2D1SolidColorBrush> brush;
            ID2D1StrokeStyle* stroke = nullptr;

            PaintCtx(ID2D1DeviceContext* context, ID2D1StrokeStyle* strokeStyle)
                : rt(context), stroke(strokeStyle)
            {
            }

            ID2D1SolidColorBrush* Brush(const Color& color)
            {
                if (!rt || color.a <= 0.0005f) return nullptr;
                if (!brush)
                {
                    if (FAILED(rt->CreateSolidColorBrush(color.ToD2D(), brush.GetAddressOf())) || !brush)
                    {
                        return nullptr;
                    }
                }
                else
                {
                    brush->SetColor(color.ToD2D());
                }
                return brush.Get();
            }

            void FillRound(const D2D1_RECT_F& rect, float radius, const Color& color)
            {
                if (ID2D1SolidColorBrush* b = Brush(color))
                {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), b);
                }
            }

            void StrokeRound(const D2D1_RECT_F& rect, float radius, const Color& color, float width)
            {
                if (ID2D1SolidColorBrush* b = Brush(color))
                {
                    rt->DrawRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), b, width);
                }
            }

            void Line(float x1, float y1, float x2, float y2, const Color& color, float width)
            {
                if (ID2D1SolidColorBrush* b = Brush(color))
                {
                    rt->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), b, width, stroke);
                }
            }

            void Text(IDWriteTextLayout* layout, float x, float y, const Color& color)
            {
                if (!layout) return;
                if (ID2D1SolidColorBrush* b = Brush(color))
                {
                    rt->DrawTextLayout(D2D1::Point2F(x, y), layout, b);
                }
            }
        };

        // ==================== 方案 A 弹窗窗口 ====================

        class CalmMessageWindow final : public ZufyUI::Window
        {
        public:
            explicit CalmMessageWindow(CalmMessageOptions options)
                : options_(std::move(options))
            {
            }

            bool Run(ZufyUI::Window& owner);
            ZufyUI::FastButton Result() const { return result_; }

        protected:
            DWORD GetCreateStyle() const override { return WS_POPUP; }
            bool WantDwmChrome() const override { return false; }
            bool WantBackdrop() const override { return false; }

            void RenderContent(ID2D1DeviceContext* rt) override;
            bool OnWindowKeyDown(int vk) override;
            bool OnWindowTimer(int id) override;
            bool OnWindowClosing() override;
            bool OnWindowMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT* result) override;

        private:
            struct FocusTarget
            {
                enum class Kind
                {
                    Action,
                    Copy,
                    Close
                };
                Kind kind = Kind::Action;
                int actionIndex = -1;
            };

            void PrepareModel();
            void BuildActions();
            void BuildCardLayout(float cardWidth);
            void ComputePlacement(const RECT& ownerRect);
            void FinalizePlacement();
            float TextContentWidth(IDWriteTextFormat* format, const std::wstring& text) const;

            CalmVisuals BuildVisuals() const;
            void EnsureGeometries(ID2D1DeviceContext* rt);
            void DrawCardSurface(ID2D1DeviceContext* rt, const CalmVisuals& visuals);
            void DrawGlyph(ID2D1DeviceContext* rt, Glyph glyph, const D2D1_RECT_F& bounds, const Color& color);
            void DrawButtonLabel(PaintCtx& paint, const ActionButton& button, const D2D1_RECT_F& rect,
                const Color& color);
            void DrawFocusRing(PaintCtx& paint, const D2D1_RECT_F& rect, float radius,
                const CalmVisuals& visuals, float inflate);

            void EnsureTimer();
            void StopTimer();
            void UpdateTimeline(ULONGLONG now);
            void Advance(ULONGLONG now);
            void InvalidateNow();

            int HitAction(float x, float y) const;
            bool HitClose(float x, float y) const;
            bool HitCopy(float x, float y) const;
            void TrackPointerLeave();
            void HandlePointerMove(float x, float y);
            void HandlePointerLeave();
            void HandlePointerDown(float x, float y);
            void HandlePointerUp(float x, float y);
            void HandleCaptureLost();
            void HandleCopyPath();
            void ActivateAction(int index);
            void ActivateFocusTarget();
            void BeginDismiss(ZufyUI::FastButton result);
            ZufyUI::FastButton CancelResult() const;
            bool FocusOn(FocusTarget::Kind kind, int actionIndex = -1) const;

            CalmMessageOptions options_;

            // 模型
            std::wstring title_;
            std::wstring bodyText_;
            std::wstring detailText_;
            std::vector<std::wstring> details_;
            MessageKind kind_ = MessageKind::Info;
            std::vector<ActionButton> actions_;
            int defaultActionIndex_ = -1;
            int cancelActionIndex_ = -1;

            // 字体与布局
            ZufyUI::FontSpec titleSpec_, bodySpec_, detailSpec_, linkSpec_, buttonSpec_;
            IDWriteTextFormat* titleFormat_ = nullptr;
            IDWriteTextFormat* bodyFormat_ = nullptr;
            IDWriteTextFormat* detailFormat_ = nullptr;
            IDWriteTextFormat* linkFormat_ = nullptr;
            IDWriteTextFormat* buttonFormat_ = nullptr;
            ComPtr<IDWriteTextLayout> titleLayout_;
            ComPtr<IDWriteTextLayout> bodyLayout_;
            ComPtr<IDWriteTextLayout> detailLayout_;
            ComPtr<IDWriteTextLayout> copyLayoutNormal_;
            ComPtr<IDWriteTextLayout> copyLayoutDone_;
            float cardWidth_ = 440.0f;
            float cardHeight_ = 0.0f;
            float bodyHeight_ = 0.0f;
            float panelHeight_ = 0.0f;
            float copyTextWidth_ = 0.0f;
            float linkWidth_ = 0.0f;
            float titleWidth_ = 0.0f;
            D2D1_RECT_F relBadge_{}, relClose_{}, relPanel_{}, relCopy_{};
            D2D1_POINT_2F relTitle_{}, relBody_{}, relDetailText_{};
            float relActionsTop_ = 0.0f;

            // 最终客户区 DIP 布局
            RECT windowRect_{};
            D2D1_RECT_F scrimRect_{}, cardRect_{}, badgeRect_{}, closeRect_{}, panelRect_{}, copyRect_{};
            D2D1_POINT_2F titleOrigin_{}, bodyOrigin_{}, detailTextOrigin_{};
            float scrimRadius_ = 8.0f;
            bool layoutReady_ = false;

            // 焦点目标
            std::vector<FocusTarget> focusTargets_;
            int defaultFocusIndex_ = 0;
            int focusIndex_ = 0;
            bool showFocusRing_ = false;
            float focusFade_ = 0.0f;

            // 时间线
            const bool motion_ = UiMotionEnabled();
            ULONGLONG showTick_ = 0;
            ULONGLONG exitStart_ = 0;
            ULONGLONG lastTick_ = 0;
            ULONGLONG copiedUntil_ = 0;
            float cardAlpha_ = 0.0f;
            float cardScale_ = 1.0f;
            float cardOffsetY_ = 0.0f;
            float scrimK_ = 0.0f;
            float badgeScale_ = 1.0f;
            float exitFromAlpha_ = 1.0f;
            float exitFromScale_ = 1.0f;
            float exitFromOffset_ = 0.0f;
            float exitFromScrim_ = 1.0f;

            // 状态
            bool timerActive_ = false;
            bool dismissing_ = false;
            bool closeIssued_ = false;
            bool allowDestroy_ = false;
            bool ownerVisible_ = false;
            ZufyUI::FastButton result_ = ZufyUI::FastButton::None;
            ZufyUI::FastButton dismissResult_ = ZufyUI::FastButton::None;

            // 交互状态
            int hoverAction_ = -1;
            int pressedAction_ = -1;
            bool hoverClose_ = false;
            bool hoverCopy_ = false;
            bool pressedClose_ = false;
            bool pressedCopy_ = false;
            float closeHover_ = 0.0f;
            float closePress_ = 0.0f;
            float copyHover_ = 0.0f;
            float copyPress_ = 0.0f;
            bool copied_ = false;
            bool cursorHand_ = false;

            // 矢量图标
            ComPtr<ID2D1PathGeometry> glyphCheck_;
            ComPtr<ID2D1PathGeometry> glyphWarning_;
            ComPtr<ID2D1PathGeometry> glyphWarningStem_;
            ComPtr<ID2D1PathGeometry> glyphError_;
            ComPtr<ID2D1PathGeometry> glyphInfoStem_;
            ComPtr<ID2D1PathGeometry> glyphClose_;
            ComPtr<ID2D1PathGeometry> glyphCopyBack_;
            ComPtr<ID2D1StrokeStyle> roundStroke_;
            bool geometriesReady_ = false;
        };

        bool CalmMessageWindow::Run(ZufyUI::Window& owner)
        {
            PrepareModel();

            SetBackdrop(ZufyUI::Backdrop::None, 0x00000000);
            SetTransitionDurations(0, 0);
            SetCloseOnEscape(false);
            SetMovable(false);
            SetResizable(false);

            HWND ownerHwnd = owner.GetHwnd();
            RECT ownerRect{};
            bool hasOwnerRect = false;
            ownerVisible_ = ownerHwnd != nullptr && IsWindowVisible(ownerHwnd) && !IsIconic(ownerHwnd);
            if (ownerHwnd != nullptr && IsWindow(ownerHwnd))
            {
                RECT client{};
                if (GetClientRect(ownerHwnd, &client) && client.right > client.left && client.bottom > client.top)
                {
                    POINT origin{ 0, 0 };
                    if (ClientToScreen(ownerHwnd, &origin))
                    {
                        ownerRect = { origin.x, origin.y, origin.x + client.right, origin.y + client.bottom };
                        hasOwnerRect = true;
                    }
                }
                if (!hasOwnerRect && GetWindowRect(ownerHwnd, &ownerRect))
                {
                    hasOwnerRect = ownerRect.right > ownerRect.left && ownerRect.bottom > ownerRect.top;
                }
                SetOwner(&owner);
            }
            if (!hasOwnerRect)
            {
                const int screenWidth = GetSystemMetrics(SM_CXSCREEN);
                const int screenHeight = GetSystemMetrics(SM_CYSCREEN);
                ownerRect = { 0, 0, screenWidth > 0 ? screenWidth : 1280, screenHeight > 0 ? screenHeight : 800 };
            }

            if (!Create(440, 260, title_, ownerRect.left, ownerRect.top))
            {
                return false;
            }

            // 覆盖主窗口的弹窗边框：Win11 下与主窗口一致的圆角；Win10 自动忽略。
            const int cornerPreference = 2;   // DWMWCP_ROUND
            DwmSetWindowAttribute(GetHwnd(), DWMWA_WINDOW_CORNER_PREFERENCE,
                &cornerPreference, sizeof(cornerPreference));
            const DWORD noBorder = 0xFFFFFFFEu;   // DWMWA_COLOR_NONE
            DwmSetWindowAttribute(GetHwnd(), DWMWA_BORDER_COLOR, &noBorder, sizeof(noBorder));

            ComputePlacement(ownerRect);
            if (!layoutReady_) return false;

            showTick_ = GetTickCount64();
            lastTick_ = showTick_;
            UpdateTimeline(showTick_);
            EnsureTimer();
            Show();
            RunModal(ownerHwnd != nullptr ? &owner : nullptr, true);
            return true;
        }

        void CalmMessageWindow::PrepareModel()
        {
            title_ = TrimLine(options_.title);
            if (title_.empty()) title_ = L"提示";
            const ParsedMessageContent parsed = SplitMessageContent(options_.content);
            bodyText_ = parsed.body;
            details_ = parsed.details;
            detailText_.clear();
            for (std::size_t i = 0; i < details_.size(); ++i)
            {
                if (i > 0) detailText_.push_back(L'\n');
                detailText_ += details_[i];
            }
            kind_ = options_.kind;
            BuildActions();
        }

        void CalmMessageWindow::BuildActions()
        {
            actions_.clear();
            defaultActionIndex_ = -1;
            cancelActionIndex_ = -1;
            const ZufyUI::FastButton flags = options_.buttons;
            if (flags == ZufyUI::FastButton::None) return;

            using ZufyUI::FastButton;
            const bool hasCancel = ZufyUI::HasFlag(flags, FastButton::Cancel);
            const bool hasNo = ZufyUI::HasFlag(flags, FastButton::No);
            const bool hasClose = ZufyUI::HasFlag(flags, FastButton::Close);
            const bool hasHelp = ZufyUI::HasFlag(flags, FastButton::Help);
            const bool hasYes = ZufyUI::HasFlag(flags, FastButton::Yes);
            const bool hasOk = ZufyUI::HasFlag(flags, FastButton::OK);
            const bool hasApply = ZufyUI::HasFlag(flags, FastButton::Apply);

            const auto secondaryLabel = [this](const wchar_t* fallback)
            {
                return options_.secondaryLabel.empty() ? std::wstring(fallback) : options_.secondaryLabel;
            };

            auto addGhost = [this](FastButton result, std::wstring label, bool cancelLike)
            {
                ActionButton button;
                button.result = result;
                button.label = std::move(label);
                button.style = ActionStyle::Ghost;
                actions_.push_back(std::move(button));
                if (cancelLike && cancelActionIndex_ < 0)
                {
                    cancelActionIndex_ = static_cast<int>(actions_.size()) - 1;
                }
            };

            if (hasCancel) addGhost(FastButton::Cancel, secondaryLabel(L"取消"), true);
            if (hasNo) addGhost(FastButton::No, secondaryLabel(hasCancel ? L"否" : L"取消"), true);
            if (hasClose) addGhost(FastButton::Close, secondaryLabel(L"关闭"), true);
            if (hasHelp) addGhost(FastButton::Help, L"帮助", false);

            const std::wstring okLabel = !options_.primaryLabel.empty()
                ? options_.primaryLabel
                : (kind_ == MessageKind::Success ? L"好的" : L"知道了");
            const std::wstring yesLabel = !options_.primaryLabel.empty() ? options_.primaryLabel : L"确定";
            bool dangerUsed = false;
            auto addPrimary = [this, &dangerUsed](FastButton result, std::wstring label, bool danger)
            {
                ActionButton button;
                button.result = result;
                button.label = std::move(label);
                button.style = danger ? ActionStyle::Danger : ActionStyle::Primary;
                actions_.push_back(std::move(button));
                if (defaultActionIndex_ < 0)
                {
                    defaultActionIndex_ = static_cast<int>(actions_.size()) - 1;
                }
                if (danger) dangerUsed = true;
            };

            if (hasYes)
            {
                const bool danger = !options_.dangerLabel.empty() && !dangerUsed;
                addPrimary(FastButton::Yes, danger ? options_.dangerLabel : yesLabel, danger);
            }
            if (hasOk)
            {
                const bool danger = !options_.dangerLabel.empty() && !dangerUsed;
                addPrimary(FastButton::OK, danger ? options_.dangerLabel : okLabel, danger);
            }
            if (hasApply)
            {
                const bool danger = !options_.dangerLabel.empty() && !dangerUsed;
                addPrimary(FastButton::Apply, danger ? options_.dangerLabel
                    : (options_.primaryLabel.empty() ? L"应用" : options_.primaryLabel), danger);
            }
            if (defaultActionIndex_ < 0 && !actions_.empty())
            {
                defaultActionIndex_ = 0;
            }
        }

        float CalmMessageWindow::TextContentWidth(IDWriteTextFormat* format, const std::wstring& text) const
        {
            if (!format || text.empty()) return 0.0f;
            const auto layout = ZufyUI::FontManager::Instance().GetStyledLayout(
                text, format, 1024.0f, 128.0f, true, 0, 0, 0.0f, 0);
            if (!layout) return 0.0f;
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            return metrics.widthIncludingTrailingWhitespace > 0.0f
                ? metrics.widthIncludingTrailingWhitespace
                : metrics.width;
        }

        void CalmMessageWindow::BuildCardLayout(float cardWidth)
        {
            cardWidth_ = cardWidth;

            titleSpec_ = fonts::make(17.0f, true);
            bodySpec_ = fonts::make(13.0f);
            detailSpec_ = fonts::make(11.0f, false, false, fonts::Role::CODE);
            linkSpec_ = fonts::make(11.0f);
            linkSpec_.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
            buttonSpec_ = fonts::make(12.0f);
            buttonSpec_.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;

            auto& manager = ZufyUI::FontManager::Instance();
            titleFormat_ = manager.GetFormat(titleSpec_);
            bodyFormat_ = manager.GetFormat(bodySpec_);
            detailFormat_ = manager.GetFormat(detailSpec_);
            linkFormat_ = manager.GetFormat(linkSpec_);
            buttonFormat_ = manager.GetFormat(buttonSpec_);

            const float innerWidth = cardWidth - kCardPadding * 2.0f;

            relBadge_ = MakeRect(kCardPadding, kCardPadding, kBadgeSize, kBadgeSize);
            relClose_ = MakeRect(cardWidth - 14.0f - 28.0f, 14.0f, 28.0f, 28.0f);
            const float titleX = kCardPadding + kBadgeSize + 14.0f;
            titleWidth_ = std::max(60.0f, (relClose_.left - 8.0f) - titleX);
            relTitle_ = D2D1::Point2F(titleX, kCardPadding);
            titleLayout_.Reset();
            if (titleFormat_)
            {
                titleLayout_ = manager.GetStyledLayout(title_, titleFormat_, titleWidth_, kBadgeSize,
                    true, 0, 1, 0.0f, 0);
            }

            float cursorY = kCardPadding + kBadgeSize;

            bodyLayout_.Reset();
            bodyHeight_ = 0.0f;
            if (!bodyText_.empty() && bodyFormat_)
            {
                bodyLayout_ = manager.GetStyledLayout(bodyText_, bodyFormat_, innerWidth, 4096.0f,
                    false, 0, 0, kBodyLineHeight, 0);
                DWRITE_TEXT_METRICS metrics{};
                if (bodyLayout_)
                {
                    bodyLayout_->GetMetrics(&metrics);
                    bodyHeight_ = std::ceil(std::max(0.0f, metrics.height));
                }
                if (bodyHeight_ > 0.0f)
                {
                    relBody_ = D2D1::Point2F(kCardPadding, cursorY + 14.0f);
                    cursorY = relBody_.y + bodyHeight_;
                }
                else
                {
                    bodyLayout_.Reset();
                }
            }

            detailLayout_.Reset();
            copyLayoutNormal_.Reset();
            copyLayoutDone_.Reset();
            panelHeight_ = 0.0f;
            copyTextWidth_ = 0.0f;
            linkWidth_ = 0.0f;
            if (!detailText_.empty() && detailFormat_ && linkFormat_)
            {
                copyTextWidth_ = std::max(TextContentWidth(linkFormat_, L"复制路径"),
                    TextContentWidth(linkFormat_, L"已复制")) + 6.0f;
                linkWidth_ = 6.0f + 12.0f + 5.0f + copyTextWidth_ + 6.0f;
                copyLayoutNormal_ = manager.GetStyledLayout(L"复制路径", linkFormat_, copyTextWidth_ + 4.0f, 24.0f,
                    true, 0, 1, 0.0f, 0);
                copyLayoutDone_ = manager.GetStyledLayout(L"已复制", linkFormat_, copyTextWidth_ + 4.0f, 24.0f,
                    true, 0, 1, 0.0f, 0);

                const float panelY = cursorY + 14.0f;
                const float detailWidth = std::max(40.0f, innerWidth - 12.0f - 8.0f - linkWidth_ - 10.0f);
                detailLayout_ = manager.GetStyledLayout(detailText_, detailFormat_, detailWidth, 512.0f,
                    false, 0, 0, kDetailLineHeight, 0);
                DWRITE_TEXT_METRICS metrics{};
                if (detailLayout_)
                {
                    detailLayout_->GetMetrics(&metrics);
                }
                panelHeight_ = std::max(34.0f, std::ceil(std::max(0.0f, metrics.height)) + 16.0f);
                relPanel_ = MakeRect(kCardPadding, panelY, innerWidth, panelHeight_);
                relDetailText_ = D2D1::Point2F(kCardPadding + 12.0f, panelY + 8.0f);
                relCopy_ = MakeRect(kCardPadding + innerWidth - 10.0f - linkWidth_,
                    panelY + (panelHeight_ - 24.0f) * 0.5f, linkWidth_, 24.0f);
                cursorY = panelY + panelHeight_;
            }

            relActionsTop_ = 0.0f;
            if (!actions_.empty())
            {
                relActionsTop_ = cursorY + 20.0f;
                std::vector<float> widths(actions_.size(), 56.0f);
                float totalWidth = 0.0f;
                for (std::size_t i = 0; i < actions_.size(); ++i)
                {
                    const float textWidth = TextContentWidth(buttonFormat_, actions_[i].label);
                    widths[i] = std::max(56.0f, std::ceil(textWidth) + kActionPadding);
                    totalWidth += widths[i];
                }
                totalWidth += kActionGap * static_cast<float>(actions_.size() - 1);
                float x = cardWidth - kCardPadding - totalWidth;
                for (std::size_t i = 0; i < actions_.size(); ++i)
                {
                    actions_[i].relRect = MakeRect(x, relActionsTop_, widths[i], kActionHeight);
                    x += widths[i] + kActionGap;
                }
                cursorY = relActionsTop_ + kActionHeight;
            }

            cardHeight_ = std::ceil(cursorY + 20.0f);
        }

        void CalmMessageWindow::ComputePlacement(const RECT& ownerRect)
        {
            HWND hwnd = GetHwnd();
            if (!hwnd) return;
            float dpi = static_cast<float>(GetDpiForWindow(hwnd));
            if (dpi <= 0.0f) dpi = 96.0f;
            const float scale = dpi / 96.0f;

            MONITORINFO monitorInfo{ sizeof(MONITORINFO) };
            RECT work{};
            if (!GetMonitorInfoW(MonitorFromRect(&ownerRect, MONITOR_DEFAULTTONEAREST), &monitorInfo))
            {
                SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
                if (work.right <= work.left || work.bottom <= work.top)
                {
                    work = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
                }
            }
            else
            {
                work = monitorInfo.rcWork;
            }

            const float workWidthDip = static_cast<float>(work.right - work.left) / scale;
            float cardWidth = std::min(440.0f, std::max(200.0f, workWidthDip - 32.0f));
            if (workWidthDip < 232.0f) cardWidth = std::max(120.0f, workWidthDip - 16.0f);
            cardWidth = std::max(120.0f, std::round(cardWidth * scale) / scale);

            BuildCardLayout(cardWidth);

            const float cardWidthPx = std::max(1.0f, std::round(cardWidth_ * scale));
            const float cardHeightPx = std::max(1.0f, std::round(cardHeight_ * scale));

            float centerX = (static_cast<float>(ownerRect.left) + static_cast<float>(ownerRect.right)) * 0.5f;
            float centerY = (static_cast<float>(ownerRect.top) + static_cast<float>(ownerRect.bottom)) * 0.5f;
            const float marginPx = 16.0f * scale;
            const float workLeft = static_cast<float>(work.left);
            const float workRight = static_cast<float>(work.right);
            const float workTop = static_cast<float>(work.top);
            const float workBottom = static_cast<float>(work.bottom);
            if (!ownerVisible_)
            {
                // 主窗口尚未显示（如启动阶段打开文件失败）或已最小化：居中到工作区，不绘制遮罩。
                centerX = (workLeft + workRight) * 0.5f;
                centerY = (workTop + workBottom) * 0.5f;
            }
            if (cardWidthPx + marginPx * 2.0f >= workRight - workLeft)
            {
                centerX = (workLeft + workRight) * 0.5f;
            }
            else
            {
                centerX = std::clamp(centerX, workLeft + marginPx + cardWidthPx * 0.5f,
                    workRight - marginPx - cardWidthPx * 0.5f);
            }
            if (cardHeightPx + marginPx * 2.0f >= workBottom - workTop)
            {
                centerY = (workTop + workBottom) * 0.5f;
            }
            else
            {
                centerY = std::clamp(centerY, workTop + marginPx + cardHeightPx * 0.5f,
                    workBottom - marginPx - cardHeightPx * 0.5f);
            }

            const LONG cardLeft = static_cast<LONG>(std::lround(centerX - cardWidthPx * 0.5f));
            const LONG cardTop = static_cast<LONG>(std::lround(centerY - cardHeightPx * 0.5f));
            RECT cardPx{ cardLeft, cardTop, cardLeft + static_cast<LONG>(std::lround(cardWidthPx)),
                cardTop + static_cast<LONG>(std::lround(cardHeightPx)) };
            const LONG haloPx = static_cast<LONG>(std::lround(kShadowHaloDip * scale));
            const RECT needed{ cardPx.left - haloPx, cardPx.top - haloPx,
                cardPx.right + haloPx, cardPx.bottom + haloPx };
            if (ownerVisible_)
            {
                UnionRect(&windowRect_, &ownerRect, &needed);
            }
            else
            {
                windowRect_ = needed;
            }

            SetWindowPos(hwnd, nullptr, windowRect_.left, windowRect_.top,
                windowRect_.right - windowRect_.left, windowRect_.bottom - windowRect_.top,
                SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);

            const float originX = static_cast<float>(windowRect_.left);
            const float originY = static_cast<float>(windowRect_.top);
            cardRect_ = D2D1::RectF(
                (static_cast<float>(cardPx.left) - originX) / scale,
                (static_cast<float>(cardPx.top) - originY) / scale,
                (static_cast<float>(cardPx.right) - originX) / scale,
                (static_cast<float>(cardPx.bottom) - originY) / scale);
            scrimRect_ = ownerVisible_
                ? D2D1::RectF(
                    (static_cast<float>(ownerRect.left) - originX) / scale,
                    (static_cast<float>(ownerRect.top) - originY) / scale,
                    (static_cast<float>(ownerRect.right) - originX) / scale,
                    (static_cast<float>(ownerRect.bottom) - originY) / scale)
                : D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
            const HWND ownerHwnd = ownerVisible_ ? GetWindow(hwnd, GW_OWNER) : nullptr;
            scrimRadius_ = (ownerHwnd != nullptr && IsZoomed(ownerHwnd)) ? 0.0f : 8.0f;

            FinalizePlacement();
        }

        void CalmMessageWindow::FinalizePlacement()
        {
            const float dx = cardRect_.left;
            const float dy = cardRect_.top;
            badgeRect_ = MoveRect(relBadge_, dx, dy);
            closeRect_ = MoveRect(relClose_, dx, dy);
            panelRect_ = MoveRect(relPanel_, dx, dy);
            copyRect_ = MoveRect(relCopy_, dx, dy);
            titleOrigin_ = D2D1::Point2F(relTitle_.x + dx, relTitle_.y + dy);
            bodyOrigin_ = D2D1::Point2F(relBody_.x + dx, relBody_.y + dy);
            detailTextOrigin_ = D2D1::Point2F(relDetailText_.x + dx, relDetailText_.y + dy);
            for (ActionButton& action : actions_)
            {
                action.rect = MoveRect(action.relRect, dx, dy);
            }

            focusTargets_.clear();
            for (int i = 0; i < static_cast<int>(actions_.size()); ++i)
            {
                FocusTarget target;
                target.kind = FocusTarget::Kind::Action;
                target.actionIndex = i;
                focusTargets_.push_back(target);
            }
            if (!detailText_.empty())
            {
                FocusTarget target;
                target.kind = FocusTarget::Kind::Copy;
                focusTargets_.push_back(target);
            }
            {
                FocusTarget target;
                target.kind = FocusTarget::Kind::Close;
                focusTargets_.push_back(target);
            }
            defaultFocusIndex_ = 0;
            for (int i = 0; i < static_cast<int>(focusTargets_.size()); ++i)
            {
                if (focusTargets_[i].kind == FocusTarget::Kind::Action
                    && focusTargets_[i].actionIndex == defaultActionIndex_)
                {
                    defaultFocusIndex_ = i;
                    break;
                }
            }
            focusIndex_ = defaultFocusIndex_;
            layoutReady_ = true;
        }

        CalmVisuals CalmMessageWindow::BuildVisuals() const
        {
            const UiPalette& palette = GetUiPalette();
            const bool dark = palette.dark;
            const Color white(1.0f, 1.0f, 1.0f, 1.0f);
            const Color black(0.0f, 0.0f, 0.0f, 1.0f);
            const Color surface = Opaque(palette.surface);
            const Color surfaceAlt = Opaque(palette.surfaceAlt);
            const Color text = Opaque(palette.text);
            const Color textSecondary = Opaque(palette.textSecondary);
            const Color accent = Opaque(palette.accent);
            const Color border = Opaque(palette.border);
            const Color danger = Opaque(palette.danger);

            CalmVisuals visuals;
            visuals.dark = dark;
            visuals.cardTop = dark ? MixColor(surface, surfaceAlt, 0.50f)
                                   : MixColor(surface, surfaceAlt, 0.22f);
            visuals.cardBottom = surface;
            visuals.cardBorder = dark ? Color(1.0f, 1.0f, 1.0f, 0.09f) : border;
            visuals.cardHighlight = dark ? Color(1.0f, 1.0f, 1.0f, 0.055f)
                                         : Color(1.0f, 1.0f, 1.0f, 0.0f);
            visuals.title = EnsureContrast(dark ? MixColor(text, white, 0.28f) : text,
                visuals.cardTop, 7.0f);
            visuals.body = EnsureContrast(dark ? MixColor(text, textSecondary, 0.42f) : textSecondary,
                visuals.cardBottom, 4.5f);

            visuals.panelBg = dark ? MixColor(surface, black, 0.28f)
                                   : MixColor(surface, surfaceAlt, 0.70f);
            visuals.panelBorder = dark ? MixColor(border, surface, 0.15f) : border;
            visuals.detailText = EnsureContrast(
                dark ? MixColor(textSecondary, text, 0.25f)
                     : MixColor(textSecondary, text, 0.20f),
                visuals.panelBg, 4.5f);
            visuals.link = EnsureContrast(accent, visuals.panelBg, 3.0f);
            visuals.linkHover = dark ? MixColor(visuals.link, white, 0.15f)
                                     : MixColor(visuals.link, black, 0.12f);
            visuals.linkHoverBg = WithAlpha(accent, dark ? 0.12f : 0.09f);

            visuals.closeIcon = dark ? MixColor(textSecondary, text, 0.35f)
                                     : MixColor(textSecondary, text, 0.25f);
            visuals.closeHoverIcon = visuals.title;
            visuals.closeHoverBg = dark ? Color(1.0f, 1.0f, 1.0f, 0.07f)
                                        : MixColor(surface, text, 0.07f);
            visuals.closePressBg = dark ? Color(1.0f, 1.0f, 1.0f, 0.11f)
                                        : MixColor(surface, text, 0.12f);

            visuals.ghostText = dark ? MixColor(text, textSecondary, 0.25f)
                                     : MixColor(text, textSecondary, 0.18f);
            visuals.ghostBorder = dark ? MixColor(border, text, 0.08f) : border;
            visuals.ghostHoverBg = dark ? MixColor(surface, text, 0.06f)
                                        : MixColor(surface, text, 0.05f);
            visuals.ghostHoverBorder = dark ? MixColor(border, text, 0.16f)
                                            : MixColor(border, text, 0.18f);
            visuals.ghostPressBg = dark ? MixColor(surfaceAlt, Opaque(palette.background), 0.35f)
                                        : MixColor(surfaceAlt, black, 0.06f);

            visuals.focusRing = WithAlpha(EnsureContrast(accent, visuals.cardBottom, 3.0f), 0.75f);

            Color semantic = Opaque(palette.accent);
            switch (kind_)
            {
            case MessageKind::Success: semantic = Opaque(palette.success); break;
            case MessageKind::Warning: semantic = Opaque(palette.warning); break;
            case MessageKind::Error: semantic = danger; break;
            case MessageKind::Info:
            default: semantic = accent; break;
            }
            if (!options_.dangerLabel.empty()) semantic = danger;
            visuals.sem = EnsureContrast(semantic, visuals.cardBottom, 2.8f);
            visuals.semSoft = WithAlpha(visuals.sem, dark ? 0.13f : 0.085f);
            visuals.semBorder = WithAlpha(visuals.sem, dark ? 0.25f : 0.19f);
            visuals.semHighlight = dark ? Color(1.0f, 1.0f, 1.0f, 0.07f)
                                        : Color(1.0f, 1.0f, 1.0f, 0.0f);

            visuals.primaryBg = accent;
            visuals.primaryHover = MixColor(accent, white, 0.06f);
            visuals.primaryPress = MixColor(accent, black, 0.14f);
            visuals.primaryInk = ContrastInk(accent);

            visuals.dangerBg = danger;
            visuals.dangerHover = MixColor(danger, white, 0.06f);
            visuals.dangerPress = MixColor(danger, black, 0.14f);
            visuals.dangerInk = ContrastInk(danger);

            visuals.scrim = MixColor(black, dark ? surface : text, 0.42f);
            visuals.shadow = Opaque(palette.shadow);
            return visuals;
        }

        void CalmMessageWindow::EnsureGeometries(ID2D1DeviceContext* rt)
        {
            if (geometriesReady_ || !rt) return;
            ComPtr<ID2D1Factory> factory;
            rt->GetFactory(&factory);
            if (!factory) return;

            const D2D1_STROKE_STYLE_PROPERTIES strokeProperties = D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                D2D1_LINE_JOIN_ROUND, 1.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
            factory->CreateStrokeStyle(strokeProperties, nullptr, 0, roundStroke_.GetAddressOf());

            auto makeGeometry = [&factory](const std::function<void(ID2D1GeometrySink*)>& build)
                -> ComPtr<ID2D1PathGeometry>
            {
                ComPtr<ID2D1PathGeometry> geometry;
                if (FAILED(factory->CreatePathGeometry(geometry.GetAddressOf())) || !geometry)
                {
                    return nullptr;
                }
                ComPtr<ID2D1GeometrySink> sink;
                if (FAILED(geometry->Open(sink.GetAddressOf())) || !sink) return nullptr;
                build(sink.Get());
                if (FAILED(sink->Close())) return nullptr;
                return geometry;
            };

            glyphCheck_ = makeGeometry([](ID2D1GeometrySink* sink)
            {
                sink->BeginFigure(D2D1::Point2F(5.0f, 12.6f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(9.2f, 16.8f));
                sink->AddLine(D2D1::Point2F(19.2f, 6.8f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            });
            glyphWarning_ = makeGeometry([](ID2D1GeometrySink* sink)
            {
                sink->BeginFigure(D2D1::Point2F(12.0f, 4.2f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(21.0f, 19.2f));
                sink->AddLine(D2D1::Point2F(3.0f, 19.2f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            });
            glyphWarningStem_ = makeGeometry([](ID2D1GeometrySink* sink)
            {
                sink->BeginFigure(D2D1::Point2F(12.0f, 9.6f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(12.0f, 14.4f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            });
            glyphError_ = makeGeometry([](ID2D1GeometrySink* sink)
            {
                sink->BeginFigure(D2D1::Point2F(9.0f, 9.0f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(15.0f, 15.0f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->BeginFigure(D2D1::Point2F(15.0f, 9.0f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(9.0f, 15.0f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            });
            glyphInfoStem_ = makeGeometry([](ID2D1GeometrySink* sink)
            {
                sink->BeginFigure(D2D1::Point2F(12.0f, 10.6f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(12.0f, 15.8f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            });
            glyphClose_ = makeGeometry([](ID2D1GeometrySink* sink)
            {
                sink->BeginFigure(D2D1::Point2F(6.0f, 6.0f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(18.0f, 18.0f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->BeginFigure(D2D1::Point2F(18.0f, 6.0f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(6.0f, 18.0f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            });
            glyphCopyBack_ = makeGeometry([](ID2D1GeometrySink* sink)
            {
                sink->BeginFigure(D2D1::Point2F(15.5f, 5.5f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(7.5f, 5.5f));
                sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(6.4f, 5.5f),
                    D2D1::Point2F(5.5f, 6.4f), D2D1::Point2F(5.5f, 7.5f)));
                sink->AddLine(D2D1::Point2F(5.5f, 15.5f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            });
            geometriesReady_ = true;
        }

        void CalmMessageWindow::DrawGlyph(ID2D1DeviceContext* rt, Glyph glyph,
            const D2D1_RECT_F& bounds, const Color& color)
        {
            if (!rt || !roundStroke_ || color.a <= 0.001f) return;
            const float width = bounds.right - bounds.left;
            const float height = bounds.bottom - bounds.top;
            const float size = std::min(width, height);
            if (size <= 0.0f) return;
            const float scale = size / 24.0f;
            const float originX = bounds.left + (width - 24.0f * scale) * 0.5f;
            const float originY = bounds.top + (height - 24.0f * scale) * 0.5f;

            D2D1_MATRIX_3X2_F oldTransform{};
            rt->GetTransform(&oldTransform);
            rt->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale)
                * D2D1::Matrix3x2F::Translation(originX, originY) * oldTransform);

            ComPtr<ID2D1SolidColorBrush> brush;
            if (SUCCEEDED(rt->CreateSolidColorBrush(color.ToD2D(), brush.GetAddressOf())) && brush)
            {
                ID2D1Brush* strokeBrush = brush.Get();
                ID2D1StrokeStyle* stroke = roundStroke_.Get();
                switch (glyph)
                {
                case Glyph::Success:
                case Glyph::Check:
                    if (glyphCheck_) rt->DrawGeometry(glyphCheck_.Get(), strokeBrush, 2.2f, stroke);
                    break;
                case Glyph::Warning:
                    if (glyphWarning_) rt->DrawGeometry(glyphWarning_.Get(), strokeBrush, 1.9f, stroke);
                    if (glyphWarningStem_) rt->DrawGeometry(glyphWarningStem_.Get(), strokeBrush, 2.0f, stroke);
                    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(12.0f, 16.6f), 1.05f, 1.05f), strokeBrush);
                    break;
                case Glyph::Error:
                    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(12.0f, 12.0f), 8.8f, 8.8f),
                        strokeBrush, 1.9f, stroke);
                    if (glyphError_) rt->DrawGeometry(glyphError_.Get(), strokeBrush, 2.0f, stroke);
                    break;
                case Glyph::Info:
                    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(12.0f, 12.0f), 8.8f, 8.8f),
                        strokeBrush, 1.9f, stroke);
                    if (glyphInfoStem_) rt->DrawGeometry(glyphInfoStem_.Get(), strokeBrush, 2.0f, stroke);
                    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(12.0f, 7.7f), 1.05f, 1.05f), strokeBrush);
                    break;
                case Glyph::Close:
                    if (glyphClose_) rt->DrawGeometry(glyphClose_.Get(), strokeBrush, 2.0f, stroke);
                    break;
                case Glyph::Copy:
                    rt->DrawRoundedRectangle(D2D1::RoundedRect(
                        D2D1::RectF(8.5f, 8.5f, 18.5f, 19.5f), 2.0f, 2.0f), strokeBrush, 1.8f, stroke);
                    if (glyphCopyBack_) rt->DrawGeometry(glyphCopyBack_.Get(), strokeBrush, 1.8f, stroke);
                    break;
                }
            }
            rt->SetTransform(oldTransform);
        }

        void CalmMessageWindow::DrawButtonLabel(PaintCtx& paint, const ActionButton& button,
            const D2D1_RECT_F& rect, const Color& color)
        {
            if (!buttonFormat_) return;
            const float width = rect.right - rect.left;
            const float height = rect.bottom - rect.top;
            auto layout = ZufyUI::FontManager::Instance().GetStyledLayout(
                button.label, buttonFormat_, width, height, true, 1, 1, 0.0f, 0);
            if (!layout) return;
            paint.Text(layout.Get(), rect.left, rect.top + 0.5f, color);
        }

        void CalmMessageWindow::DrawFocusRing(PaintCtx& paint, const D2D1_RECT_F& rect, float radius,
            const CalmVisuals& visuals, float inflate)
        {
            if (focusFade_ <= 0.01f) return;
            paint.StrokeRound(GrowRect(rect, inflate), radius + inflate,
                WithAlpha(visuals.focusRing, visuals.focusRing.a * focusFade_), 2.0f);
        }

        void CalmMessageWindow::DrawCardSurface(ID2D1DeviceContext* rt, const CalmVisuals& visuals)
        {
            PaintCtx paint(rt, roundStroke_.Get());
            const D2D1_RECT_F card = cardRect_;

            // 1) 软阴影（位于卡片之外）
            {
                const float shadowAlpha = visuals.dark ? 0.30f : 0.11f;
                const D2D1_COLOR_F shadowColor = D2D1::ColorF(
                    visuals.shadow.r, visuals.shadow.g, visuals.shadow.b, shadowAlpha);
                ZufyUI::detail::DrawSoftShadowOuter(rt, card, kCardRadius, 0.0f, 14.0f, 34.0f,
                    shadowColor, 28);
            }

            // 2) 卡片渐变底、描边、顶部内高光
            {
                D2D1_GRADIENT_STOP stops[3] = {
                    { 0.0f, visuals.cardTop.ToD2D() },
                    { 0.58f, visuals.cardBottom.ToD2D() },
                    { 1.0f, visuals.cardBottom.ToD2D() },
                };
                const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES gradientProps = D2D1::LinearGradientBrushProperties(
                    D2D1::Point2F(card.left, card.top), D2D1::Point2F(card.left, card.bottom));
                ComPtr<ID2D1GradientStopCollection> stopCollection;
                ComPtr<ID2D1LinearGradientBrush> background;
                if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 3, stopCollection.GetAddressOf()))
                    && stopCollection
                    && SUCCEEDED(rt->CreateLinearGradientBrush(&gradientProps, nullptr,
                        stopCollection.Get(), background.GetAddressOf())) && background)
                {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(card, kCardRadius, kCardRadius),
                        background.Get());
                }
                else
                {
                    paint.FillRound(card, kCardRadius, visuals.cardBottom);
                }
            }
            paint.StrokeRound(ShrinkRect(card, 0.5f), kCardRadius - 0.5f, visuals.cardBorder, 1.0f);
            if (visuals.cardHighlight.a > 0.001f)
            {
                paint.Line(card.left + 19.0f, card.top + 1.25f, card.right - 19.0f, card.top + 1.25f,
                    visuals.cardHighlight, 1.0f);
            }

            // 3) 语义图标徽章（带延迟弹入缩放）
            {
                const D2D1_POINT_2F center = MidPoint(badgeRect_);
                D2D1_MATRIX_3X2_F current{};
                rt->GetTransform(&current);
                rt->SetTransform(D2D1::Matrix3x2F::Translation(-center.x, -center.y)
                    * D2D1::Matrix3x2F::Scale(badgeScale_, badgeScale_)
                    * D2D1::Matrix3x2F::Translation(center.x, center.y)
                    * current);
                paint.FillRound(badgeRect_, kBadgeRadius, visuals.semSoft);
                paint.StrokeRound(ShrinkRect(badgeRect_, 0.5f), kBadgeRadius - 0.5f, visuals.semBorder, 1.0f);
                if (visuals.semHighlight.a > 0.001f)
                {
                    paint.Line(badgeRect_.left + 11.5f, badgeRect_.top + 1.25f,
                        badgeRect_.right - 11.5f, badgeRect_.top + 1.25f, visuals.semHighlight, 1.0f);
                }
                const float iconSize = 24.0f;
                DrawGlyph(rt, GlyphForKind(kind_),
                    MakeRect(center.x - iconSize * 0.5f, center.y - iconSize * 0.5f, iconSize, iconSize),
                    visuals.sem);
                rt->SetTransform(current);
            }

            // 4) 标题
            paint.Text(titleLayout_.Get(), titleOrigin_.x, titleOrigin_.y + 0.5f, visuals.title);

            // 5) 关闭按钮
            {
                const float active = std::max(closeHover_, closePress_);
                if (active > 0.001f)
                {
                    const Color hover = WithAlpha(visuals.closeHoverBg, visuals.closeHoverBg.a * closeHover_);
                    const Color press = WithAlpha(visuals.closePressBg, visuals.closePressBg.a * closePress_);
                    paint.FillRound(closeRect_, 8.0f, MixColor(hover, press, closePress_));
                }
                const Color iconColor = MixColor(visuals.closeIcon, visuals.closeHoverIcon, active);
                const D2D1_POINT_2F center = MidPoint(closeRect_);
                const float iconSize = 15.0f;
                DrawGlyph(rt, Glyph::Close,
                    MakeRect(center.x - iconSize * 0.5f, center.y - iconSize * 0.5f, iconSize, iconSize),
                    iconColor);
                if (FocusOn(FocusTarget::Kind::Close))
                {
                    DrawFocusRing(paint, closeRect_, 8.0f, visuals, 2.0f);
                }
            }

            // 6) 正文
            if (bodyLayout_)
            {
                paint.Text(bodyLayout_.Get(), bodyOrigin_.x, bodyOrigin_.y, visuals.body);
            }

            // 7) 路径详情面板与复制路径
            if (!detailText_.empty() && detailLayout_)
            {
                paint.FillRound(panelRect_, 10.0f, visuals.panelBg);
                paint.StrokeRound(ShrinkRect(panelRect_, 0.5f), 9.5f, visuals.panelBorder, 1.0f);
                paint.Text(detailLayout_.Get(), detailTextOrigin_.x, detailTextOrigin_.y, visuals.detailText);

                const float active = std::max(copyHover_, copyPress_);
                if (active > 0.001f)
                {
                    paint.FillRound(copyRect_, 6.0f, WithAlpha(visuals.linkHoverBg,
                        visuals.linkHoverBg.a * active));
                }
                const Color linkColor = MixColor(visuals.link, visuals.linkHover, active);
                const float iconSize = 12.0f;
                const float iconX = copyRect_.left + 6.0f;
                const float iconY = copyRect_.top + (24.0f - iconSize) * 0.5f;
                DrawGlyph(rt, copied_ ? Glyph::Check : Glyph::Copy,
                    MakeRect(iconX, iconY, iconSize, iconSize), linkColor);
                IDWriteTextLayout* copyLayout = (copied_ ? copyLayoutDone_ : copyLayoutNormal_).Get();
                paint.Text(copyLayout, iconX + iconSize + 5.0f, copyRect_.top, linkColor);
                if (FocusOn(FocusTarget::Kind::Copy))
                {
                    DrawFocusRing(paint, copyRect_, 6.0f, visuals, 2.5f);
                }
            }

            // 8) 底部操作按钮（次要在左，主操作在右）
            for (std::size_t i = 0; i < actions_.size(); ++i)
            {
                const ActionButton& action = actions_[i];
                const float hover = action.hover;
                const float press = action.press;
                const float offsetY = -1.0f * hover * (1.0f - press) + 1.0f * press;
                const D2D1_RECT_F rect = MoveRect(action.rect, 0.0f, offsetY);
                if (action.style == ActionStyle::Ghost)
                {
                    const float active = std::max(hover, press);
                    if (active > 0.001f)
                    {
                        const Color hoverColor = WithAlpha(visuals.ghostHoverBg,
                            visuals.ghostHoverBg.a * hover);
                        const Color pressColor = WithAlpha(visuals.ghostPressBg,
                            visuals.ghostPressBg.a * press);
                        paint.FillRound(rect, 7.0f, MixColor(hoverColor, pressColor, press));
                    }
                    paint.StrokeRound(ShrinkRect(rect, 0.5f), 9.5f,
                        MixColor(visuals.ghostBorder, visuals.ghostHoverBorder, active), 1.0f);
                    DrawButtonLabel(paint, action, rect, visuals.ghostText);
                }
                else
                {
                    const bool danger = action.style == ActionStyle::Danger;
                    const Color base = danger ? visuals.dangerBg : visuals.primaryBg;
                    const Color hoverColor = danger ? visuals.dangerHover : visuals.primaryHover;
                    const Color pressColor = danger ? visuals.dangerPress : visuals.primaryPress;
                    const Color ink = danger ? visuals.dangerInk : visuals.primaryInk;
                    if (press < 0.98f)
                    {
                        const float glowAlpha = (danger ? (visuals.dark ? 0.11f : 0.10f)
                                                        : (visuals.dark ? 0.12f : 0.10f))
                            * (1.0f - press * 0.5f) * (0.85f + 0.15f * hover);
                        const D2D1_COLOR_F glow = D2D1::ColorF(base.r, base.g, base.b, glowAlpha);
                        ZufyUI::detail::DrawSoftShadowOuter(rt, rect, 7.0f, 0.0f, 5.0f, 10.0f,
                            glow, 12);
                    }
                    paint.FillRound(rect, 7.0f, MixColor(MixColor(base, hoverColor, hover),
                        pressColor, press));
                    DrawButtonLabel(paint, action, rect, ink);
                }
                if (FocusOn(FocusTarget::Kind::Action, static_cast<int>(i)))
                {
                    DrawFocusRing(paint, rect, 7.0f, visuals, 3.0f);
                }
            }
        }

        void CalmMessageWindow::RenderContent(ID2D1DeviceContext* rt)
        {
            if (!rt || !layoutReady_) return;
            if (!geometriesReady_) EnsureGeometries(rt);
            UpdateTimeline(GetTickCount64());
            if (cardAlpha_ <= 0.001f && scrimK_ <= 0.001f) return;
            const CalmVisuals visuals = BuildVisuals();

            // 遮罩：覆盖主窗口客户区，径向渐变 + 140ms 淡入
            if (scrimK_ > 0.001f && scrimRect_.right > scrimRect_.left && scrimRect_.bottom > scrimRect_.top)
            {
                const float centerAlpha = (visuals.dark ? 0.32f : 0.14f) * scrimK_;
                const float edgeAlpha = (visuals.dark ? 0.39f : 0.22f) * scrimK_;
                const float scrimWidth = scrimRect_.right - scrimRect_.left;
                const float scrimHeight = scrimRect_.bottom - scrimRect_.top;
                const D2D1_POINT_2F center = D2D1::Point2F(scrimRect_.left + scrimWidth * 0.5f,
                    scrimRect_.top + scrimHeight * 0.48f);
                D2D1_GRADIENT_STOP stops[2] = {
                    { 0.0f, D2D1::ColorF(visuals.scrim.r, visuals.scrim.g, visuals.scrim.b, centerAlpha) },
                    { 1.0f, D2D1::ColorF(visuals.scrim.r, visuals.scrim.g, visuals.scrim.b, edgeAlpha) },
                };
                const D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES gradientProps = D2D1::RadialGradientBrushProperties(center,
                    D2D1::Point2F(0.0f, 0.0f), std::max(1.0f, scrimWidth * 0.65f),
                    std::max(1.0f, scrimHeight * 0.52f));
                ComPtr<ID2D1GradientStopCollection> stopCollection;
                ComPtr<ID2D1RadialGradientBrush> radial;
                if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, stopCollection.GetAddressOf()))
                    && stopCollection
                    && SUCCEEDED(rt->CreateRadialGradientBrush(&gradientProps, nullptr,
                        stopCollection.Get(), radial.GetAddressOf())) && radial)
                {
                    if (scrimRadius_ > 0.5f)
                    {
                        rt->FillRoundedRectangle(D2D1::RoundedRect(scrimRect_, scrimRadius_, scrimRadius_),
                            radial.Get());
                    }
                    else
                    {
                        rt->FillRectangle(scrimRect_, radial.Get());
                    }
                }
                else
                {
                    PaintCtx fallback(rt, roundStroke_.Get());
                    fallback.FillRound(scrimRect_, scrimRadius_,
                        WithAlpha(visuals.scrim, edgeAlpha));
                }
            }

            if (cardAlpha_ <= 0.001f) return;

            // 卡片变换（围绕卡片中心缩放/平移），整卡统一按入场/退场进度淡入淡出
            D2D1_MATRIX_3X2_F oldTransform{};
            rt->GetTransform(&oldTransform);
            const D2D1_POINT_2F center = D2D1::Point2F(
                (cardRect_.left + cardRect_.right) * 0.5f,
                (cardRect_.top + cardRect_.bottom) * 0.5f);
            const D2D1_MATRIX_3X2_F cardTransform = D2D1::Matrix3x2F::Translation(-center.x, -center.y)
                * D2D1::Matrix3x2F::Scale(cardScale_, cardScale_)
                * D2D1::Matrix3x2F::Translation(center.x, center.y + cardOffsetY_);
            rt->SetTransform(cardTransform * oldTransform);

            const D2D1_LAYER_PARAMETERS1 layerParameters = D2D1::LayerParameters1(
                D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                D2D1::IdentityMatrix(), cardAlpha_);
            rt->PushLayer(layerParameters, nullptr);
            DrawCardSurface(rt, visuals);
            rt->PopLayer();
            rt->SetTransform(oldTransform);
        }

        // ==================== 时间线与动画 ====================

        void CalmMessageWindow::EnsureTimer()
        {
            HWND hwnd = GetHwnd();
            if (!hwnd || timerActive_) return;
            lastTick_ = GetTickCount64();
            if (SetTimer(hwnd, kAnimTimerId, 10, nullptr) != 0)
            {
                timerActive_ = true;
            }
        }

        void CalmMessageWindow::StopTimer()
        {
            HWND hwnd = GetHwnd();
            if (hwnd && timerActive_)
            {
                KillTimer(hwnd, kAnimTimerId);
            }
            timerActive_ = false;
        }

        void CalmMessageWindow::InvalidateNow()
        {
            if (HWND hwnd = GetHwnd())
            {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }

        void CalmMessageWindow::UpdateTimeline(ULONGLONG now)
        {
            const float elapsed = motion_ ? static_cast<float>(now - showTick_) : kEntryDurationMs + kBadgeDurationMs;
            if (!dismissing_)
            {
                scrimK_ = EaseOutCubic(std::clamp(elapsed / kScrimDurationMs, 0.0f, 1.0f));
                const float t = std::clamp(elapsed / kEntryDurationMs, 0.0f, 1.0f);
                const float eased = CubicBezierValue(0.22f, 0.80f, 0.24f, 1.0f, t);
                cardAlpha_ = 0.30f + 0.70f * eased;
                cardScale_ = 0.985f + 0.015f * eased;
                cardOffsetY_ = 5.0f * (1.0f - eased);
            }
            else
            {
                const float t = std::clamp(static_cast<float>(now - exitStart_) / kExitDurationMs, 0.0f, 1.0f);
                const float eased = EaseOutCubic(t);
                cardAlpha_ = exitFromAlpha_ * (1.0f - eased);
                cardScale_ = exitFromScale_ - 0.015f * eased;
                cardOffsetY_ = exitFromOffset_ + 4.0f * eased;
                scrimK_ = exitFromScrim_ * (1.0f - eased);
            }

            const float badgeT = std::clamp((elapsed - kBadgeDelayMs) / kBadgeDurationMs, 0.0f, 1.0f);
            if (dismissing_ || badgeT >= 1.0f)
            {
                badgeScale_ = 1.0f;
            }
            else if (badgeT <= 0.0f)
            {
                badgeScale_ = 0.70f;
            }
            else if (badgeT < 0.55f)
            {
                const float u = badgeT / 0.55f;
                badgeScale_ = 0.70f + (1.06f - 0.70f) * EaseOutCubic(u);
            }
            else
            {
                const float u = (badgeT - 0.55f) / 0.45f;
                badgeScale_ = 1.06f + (1.0f - 1.06f) * EaseInOutCubic(u);
            }
        }

        void CalmMessageWindow::Advance(ULONGLONG now)
        {
            UpdateTimeline(now);
            const float dt = std::clamp(static_cast<float>(now - lastTick_) / 1000.0f, 0.0f, 0.05f);
            lastTick_ = now;
            bool active = (motion_ && now - showTick_ < 170) || dismissing_;

            auto approach = [&active, dt](float& value, float target, float speed)
            {
                if (value == target) return;
                const float next = value + (target - value) * (1.0f - std::exp(-speed * dt));
                value = std::fabs(next - target) < 0.002f ? target : next;
                active = true;
            };

            for (std::size_t i = 0; i < actions_.size(); ++i)
            {
                const bool hovered = hoverAction_ == static_cast<int>(i) && !dismissing_;
                approach(actions_[i].hover, hovered ? 1.0f : 0.0f, 20.0f);
                approach(actions_[i].press,
                    (pressedAction_ == static_cast<int>(i) && hovered) ? 1.0f : 0.0f, 30.0f);
            }
            approach(closeHover_, (hoverClose_ && !dismissing_) ? 1.0f : 0.0f, 20.0f);
            approach(closePress_, (pressedClose_ && hoverClose_ && !dismissing_) ? 1.0f : 0.0f, 30.0f);
            approach(copyHover_, (hoverCopy_ && !dismissing_) ? 1.0f : 0.0f, 20.0f);
            approach(copyPress_, (pressedCopy_ && hoverCopy_ && !dismissing_) ? 1.0f : 0.0f, 30.0f);
            approach(focusFade_, showFocusRing_ ? 1.0f : 0.0f, 24.0f);

            if (copied_ && now >= copiedUntil_)
            {
                copied_ = false;
                active = true;
            }

            if (dismissing_ && !closeIssued_ && now - exitStart_ >= static_cast<ULONGLONG>(kExitDurationMs))
            {
                closeIssued_ = true;
                allowDestroy_ = true;
                result_ = dismissResult_;
                StopTimer();
                InvalidateNow();
                ZufyUI::Window::Close();
                return;
            }

            if (active)
            {
                InvalidateNow();
            }
            else
            {
                StopTimer();
            }
        }

        bool CalmMessageWindow::OnWindowTimer(int id)
        {
            if (static_cast<UINT_PTR>(id) != kAnimTimerId) return false;
            Advance(GetTickCount64());
            return true;
        }

        bool CalmMessageWindow::OnWindowClosing()
        {
            if (allowDestroy_) return false;
            BeginDismiss(CancelResult());
            return true;
        }

        // ==================== 命中测试与交互 ====================

        int CalmMessageWindow::HitAction(float x, float y) const
        {
            for (int i = 0; i < static_cast<int>(actions_.size()); ++i)
            {
                if (PointInside(actions_[i].rect, x, y)) return i;
            }
            return -1;
        }

        bool CalmMessageWindow::HitClose(float x, float y) const
        {
            return PointInside(closeRect_, x, y);
        }

        bool CalmMessageWindow::HitCopy(float x, float y) const
        {
            return !detailText_.empty() && PointInside(copyRect_, x, y);
        }

        void CalmMessageWindow::TrackPointerLeave()
        {
            HWND hwnd = GetHwnd();
            if (!hwnd) return;
            TRACKMOUSEEVENT tracking{};
            tracking.cbSize = sizeof(tracking);
            tracking.dwFlags = TME_LEAVE;
            tracking.hwndTrack = hwnd;
            ::TrackMouseEvent(&tracking);
        }

        void CalmMessageWindow::HandlePointerMove(float x, float y)
        {
            if (dismissing_) return;
            const int action = HitAction(x, y);
            const bool overClose = action < 0 && HitClose(x, y);
            const bool overCopy = action < 0 && !overClose && HitCopy(x, y);
            const bool changed = action != hoverAction_ || overClose != hoverClose_ || overCopy != hoverCopy_;
            const bool hand = action >= 0 || overClose || overCopy;
            hoverAction_ = action;
            hoverClose_ = overClose;
            hoverCopy_ = overCopy;
            if (changed)
            {
                EnsureTimer();
                InvalidateNow();
            }
            if (hand != cursorHand_)
            {
                cursorHand_ = hand;
                SetCursor(LoadCursorW(nullptr, cursorHand_ ? IDC_HAND : IDC_ARROW));
            }
            if (showFocusRing_)
            {
                showFocusRing_ = false;
                EnsureTimer();
                InvalidateNow();
            }
        }

        void CalmMessageWindow::HandlePointerLeave()
        {
            if (dismissing_) return;
            const bool changed = hoverAction_ >= 0 || hoverClose_ || hoverCopy_ || cursorHand_;
            hoverAction_ = -1;
            hoverClose_ = false;
            hoverCopy_ = false;
            cursorHand_ = false;
            if (changed)
            {
                EnsureTimer();
                InvalidateNow();
            }
        }

        void CalmMessageWindow::HandlePointerDown(float x, float y)
        {
            if (dismissing_ || !layoutReady_) return;
            if (showFocusRing_)
            {
                showFocusRing_ = false;
                EnsureTimer();
            }
            const int action = HitAction(x, y);
            if (action >= 0)
            {
                hoverAction_ = action;
                pressedAction_ = action;
                hoverClose_ = hoverCopy_ = false;
                pressedClose_ = pressedCopy_ = false;
                if (HWND hwnd = GetHwnd()) SetCapture(hwnd);
                EnsureTimer();
                InvalidateNow();
                return;
            }
            if (HitClose(x, y))
            {
                hoverAction_ = -1;
                hoverClose_ = true;
                hoverCopy_ = false;
                pressedClose_ = true;
                pressedCopy_ = false;
                pressedAction_ = -1;
                if (HWND hwnd = GetHwnd()) SetCapture(hwnd);
                EnsureTimer();
                InvalidateNow();
                return;
            }
            if (HitCopy(x, y))
            {
                hoverAction_ = -1;
                hoverClose_ = false;
                hoverCopy_ = true;
                pressedClose_ = false;
                pressedCopy_ = true;
                pressedAction_ = -1;
                if (HWND hwnd = GetHwnd()) SetCapture(hwnd);
                EnsureTimer();
                InvalidateNow();
                return;
            }
            if (!PointInside(cardRect_, x, y))
            {
                BeginDismiss(CancelResult());
            }
        }

        void CalmMessageWindow::HandlePointerUp(float x, float y)
        {
            const int pressedAction = pressedAction_;
            const bool pressedClose = pressedClose_;
            const bool pressedCopy = pressedCopy_;
            pressedAction_ = -1;
            pressedClose_ = false;
            pressedCopy_ = false;
            if (HWND hwnd = GetHwnd())
            {
                if (GetCapture() == hwnd) ReleaseCapture();
            }
            if (dismissing_) return;
            const int action = HitAction(x, y);
            const bool overClose = action < 0 && HitClose(x, y);
            const bool overCopy = action < 0 && !overClose && HitCopy(x, y);
            hoverAction_ = action;
            hoverClose_ = overClose;
            hoverCopy_ = overCopy;
            cursorHand_ = action >= 0 || overClose || overCopy;
            EnsureTimer();
            InvalidateNow();
            if (pressedAction >= 0 && pressedAction == action)
            {
                ActivateAction(pressedAction);
                return;
            }
            if (pressedClose && overClose)
            {
                BeginDismiss(CancelResult());
                return;
            }
            if (pressedCopy && overCopy)
            {
                HandleCopyPath();
            }
        }

        void CalmMessageWindow::HandleCaptureLost()
        {
            pressedAction_ = -1;
            pressedClose_ = false;
            pressedCopy_ = false;
            if (!dismissing_)
            {
                EnsureTimer();
                InvalidateNow();
            }
        }

        void CalmMessageWindow::HandleCopyPath()
        {
            if (detailText_.empty()) return;
            HWND hwnd = GetHwnd();
            if (!hwnd || !OpenClipboard(hwnd)) return;
            bool copied = false;
            const std::size_t bytes = (detailText_.size() + 1) * sizeof(wchar_t);
            if (EmptyClipboard())
            {
                HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
                if (memory)
                {
                    void* target = GlobalLock(memory);
                    if (target)
                    {
                        std::memcpy(target, detailText_.c_str(), bytes);
                        GlobalUnlock(memory);
                        if (SetClipboardData(CF_UNICODETEXT, memory) != nullptr)
                        {
                            copied = true;
                            memory = nullptr;
                        }
                    }
                    if (memory) GlobalFree(memory);
                }
            }
            CloseClipboard();
            if (!copied) return;
            copied_ = true;
            copiedUntil_ = GetTickCount64() + static_cast<ULONGLONG>(kCopyFeedbackMs);
            EnsureTimer();
            InvalidateNow();
        }

        ZufyUI::FastButton CalmMessageWindow::CancelResult() const
        {
            if (cancelActionIndex_ >= 0 && cancelActionIndex_ < static_cast<int>(actions_.size()))
            {
                return actions_[cancelActionIndex_].result;
            }
            if (defaultActionIndex_ >= 0 && defaultActionIndex_ < static_cast<int>(actions_.size()))
            {
                return actions_[defaultActionIndex_].result;
            }
            return ZufyUI::FastButton::None;
        }

        void CalmMessageWindow::ActivateAction(int index)
        {
            if (dismissing_ || index < 0 || index >= static_cast<int>(actions_.size())) return;
            BeginDismiss(actions_[index].result);
        }

        void CalmMessageWindow::ActivateFocusTarget()
        {
            if (focusIndex_ < 0 || focusIndex_ >= static_cast<int>(focusTargets_.size()))
            {
                if (defaultActionIndex_ >= 0) ActivateAction(defaultActionIndex_);
                else BeginDismiss(ZufyUI::FastButton::None);
                return;
            }
            const FocusTarget& target = focusTargets_[focusIndex_];
            switch (target.kind)
            {
            case FocusTarget::Kind::Action:
                ActivateAction(target.actionIndex);
                break;
            case FocusTarget::Kind::Copy:
                HandleCopyPath();
                break;
            case FocusTarget::Kind::Close:
                BeginDismiss(CancelResult());
                break;
            }
        }

        void CalmMessageWindow::BeginDismiss(ZufyUI::FastButton result)
        {
            if (dismissing_) return;
            const ULONGLONG now = GetTickCount64();
            UpdateTimeline(now);
            exitFromAlpha_ = cardAlpha_;
            exitFromScale_ = cardScale_;
            exitFromOffset_ = cardOffsetY_;
            exitFromScrim_ = scrimK_;
            dismissing_ = true;
            dismissResult_ = result;
            exitStart_ = motion_ ? now : now - static_cast<ULONGLONG>(kExitDurationMs);
            hoverAction_ = -1;
            pressedAction_ = -1;
            hoverClose_ = hoverCopy_ = false;
            pressedClose_ = pressedCopy_ = false;
            showFocusRing_ = false;
            if (HWND hwnd = GetHwnd())
            {
                if (GetCapture() == hwnd) ReleaseCapture();
            }
            EnsureTimer();
            InvalidateNow();
        }

        bool CalmMessageWindow::FocusOn(FocusTarget::Kind kind, int actionIndex) const
        {
            if (focusFade_ <= 0.005f || focusIndex_ < 0
                || focusIndex_ >= static_cast<int>(focusTargets_.size()))
            {
                return false;
            }
            const FocusTarget& target = focusTargets_[focusIndex_];
            if (target.kind != kind) return false;
            return kind != FocusTarget::Kind::Action || target.actionIndex == actionIndex;
        }

        // ==================== 键盘与窗口消息 ====================

        bool CalmMessageWindow::OnWindowKeyDown(int vk)
        {
            if (!layoutReady_) return false;
            if (dismissing_)
            {
                switch (vk)
                {
                case VK_RETURN:
                case VK_ESCAPE:
                case VK_SPACE:
                case VK_TAB:
                case VK_LEFT:
                case VK_RIGHT:
                case VK_UP:
                case VK_DOWN:
                    return true;
                default:
                    return false;
                }
            }
            switch (vk)
            {
            case VK_RETURN:
                if (showFocusRing_ && focusFade_ > 0.05f)
                {
                    ActivateFocusTarget();
                }
                else if (defaultActionIndex_ >= 0)
                {
                    ActivateAction(defaultActionIndex_);
                }
                else
                {
                    BeginDismiss(ZufyUI::FastButton::None);
                }
                return true;
            case VK_SPACE:
                if (showFocusRing_)
                {
                    ActivateFocusTarget();
                }
                return true;
            case VK_ESCAPE:
                BeginDismiss(CancelResult());
                return true;
            case VK_TAB:
            case VK_LEFT:
            case VK_RIGHT:
            case VK_UP:
            case VK_DOWN:
            {
                if (focusTargets_.empty()) return true;
                const bool backward = vk == VK_LEFT || vk == VK_UP
                    || (vk == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000) != 0);
                if (!showFocusRing_)
                {
                    showFocusRing_ = true;
                    focusIndex_ = defaultFocusIndex_;
                }
                else if (focusTargets_.size() > 1)
                {
                    const int count = static_cast<int>(focusTargets_.size());
                    focusIndex_ = (focusIndex_ + (backward ? -1 : 1) + count) % count;
                }
                EnsureTimer();
                InvalidateNow();
                return true;
            }
            default:
                return false;
            }
        }

        bool CalmMessageWindow::OnWindowMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT* result)
        {
            (void)wParam;
            switch (message)
            {
            case WM_MOUSEACTIVATE:
                if (result) *result = MA_ACTIVATE;
                return true;
            case WM_NCACTIVATE:
                if (result) *result = TRUE;
                return true;
            case WM_SETCURSOR:
                if (LOWORD(lParam) == HTCLIENT)
                {
                    SetCursor(LoadCursorW(nullptr, cursorHand_ ? IDC_HAND : IDC_ARROW));
                    if (result) *result = TRUE;
                    return true;
                }
                break;
            case WM_MOUSEMOVE:
            {
                if (dismissing_) return true;
                const float x = ScreenPxToDipX(static_cast<int>(static_cast<short>(LOWORD(lParam))));
                const float y = ScreenPxToDipY(static_cast<int>(static_cast<short>(HIWORD(lParam))));
                TrackPointerLeave();
                HandlePointerMove(x, y);
                return true;
            }
            case WM_MOUSELEAVE:
                HandlePointerLeave();
                return true;
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
            {
                if (dismissing_) return true;
                const float x = ScreenPxToDipX(static_cast<int>(static_cast<short>(LOWORD(lParam))));
                const float y = ScreenPxToDipY(static_cast<int>(static_cast<short>(HIWORD(lParam))));
                HandlePointerDown(x, y);
                return true;
            }
            case WM_LBUTTONUP:
            {
                if (dismissing_)
                {
                    pressedAction_ = -1;
                    pressedClose_ = pressedCopy_ = false;
                    return true;
                }
                const float x = ScreenPxToDipX(static_cast<int>(static_cast<short>(LOWORD(lParam))));
                const float y = ScreenPxToDipY(static_cast<int>(static_cast<short>(HIWORD(lParam))));
                HandlePointerUp(x, y);
                return true;
            }
            case WM_CAPTURECHANGED:
                HandleCaptureLost();
                return true;
            case WM_ERASEBKGND:
                if (result) *result = 1;
                return true;
            default:
                break;
            }
            return false;
        }
    }

    ZufyUI::FastButton ShowCalmMessageBox(ZufyUI::Window& owner, const CalmMessageOptions& options)
    {
        CalmMessageWindow window(options);
        if (!window.Run(owner))
        {
            return ZufyUI::FastButton::None;
        }
        return window.Result();
    }
}
