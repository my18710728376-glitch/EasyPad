#include "DiffWindow.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <commctrl.h>
#include <commdlg.h>
#include <windows.h>

#include "Scintilla.h"

#include "AppFonts.h"
#include "EditorHost.h"
#include "ZDataViewer.h"
#include "UiMessageBox.h"
#include "UiTheme.h"
#include "ZufyUIWindowTool.h"
#include "core/DiffService.h"
#include "core/DocumentIO.h"
#include "core/TextUtils.h"

#undef min
#undef max

namespace easypad
{
    namespace
    {
        /** @brief 对比窗口非模态复用状态：同一时间只保留一个对比窗口。 */
        thread_local HWND g_diffWindowHwnd = nullptr;

        const wchar_t kTextFileFilter[] =
            L"文本文件 (*.txt;*.md;*.json;*.yaml;*.yml;*.xml;*.csv;*.log;*.ini;*.toml;*.html;*.css;*.js;*.ts;*.py;*.c;*.cpp;*.h;*.java;*.cs;*.go;*.rs;*.sql)\0"
            L"*.txt;*.md;*.markdown;*.json;*.yaml;*.yml;*.xml;*.csv;*.tsv;*.log;*.ini;*.conf;*.cfg;*.toml;*.html;*.htm;*.css;*.js;*.mjs;*.ts;*.jsx;*.tsx;*.py;*.c;*.cc;*.cpp;*.h;*.hpp;*.java;*.cs;*.go;*.rs;*.sql;*.bat;*.cmd;*.ps1;*.sh;*.properties\0"
            L"所有文件 (*.*)\0*.*\0";

        ZufyUI::Color Hex(std::uint32_t rrggbb, float alpha = 1.0f)
        {
            return ZufyUI::Color::FromArgb(
                static_cast<std::uint8_t>(std::lround(alpha * 255.0f)),
                static_cast<std::uint8_t>((rrggbb >> 16) & 0xFF),
                static_cast<std::uint8_t>((rrggbb >> 8) & 0xFF),
                static_cast<std::uint8_t>(rrggbb & 0xFF));
        }

        ZufyUI::FontSpec Font(float size, bool bold = false, bool italic = false,
            fonts::Role role = fonts::Role::UI)
        {
            return fonts::make(size, bold, italic, role);
        }

        COLORREF ToColorRef(const ZufyUI::Color& color)
        {
            return RGB(
                static_cast<int>(color.r * 255.0f + 0.5f),
                static_cast<int>(color.g * 255.0f + 0.5f),
                static_cast<int>(color.b * 255.0f + 0.5f));
        }

        std::shared_ptr<ZufyUI::Label> MakeLabel(const std::wstring& text, float size,
            const ZufyUI::Color& color, bool bold = false,
            fonts::Role role = fonts::Role::UI)
        {
            auto label = std::make_shared<ZufyUI::Label>(text);
            label->SetFont(Font(size, bold, false, role));
            label->SetTextColor(color);
            label->SetTextOverflow(ZufyUI::Label::TextOverflow::Ellipsis);
            return label;
        }

        std::shared_ptr<ZufyUI::Button> MakeSoftButton(const std::wstring& text, float width)
        {
            const UiPalette& palette = GetUiPalette();
            auto button = std::make_shared<ZufyUI::Button>(text);
            StyleDisabledButton(*button);
            button->SetWidth(width);
            button->SetHeight(32.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(6.0f);
            button->SetFont(Font(11.5f, true));
            button->SetAutoSizeToText(false);
            button->SetColors(
                UiColor(MixThemeColor(palette.surfaceValue, palette.accentValue, 0.10f)),
                UiColor(MixThemeColor(palette.surfaceValue, palette.accentValue, 0.18f)),
                UiColor(MixThemeColor(palette.surfaceValue, palette.accentValue, 0.26f)));
            button->SetTextColor(palette.accentText);
            return button;
        }

        std::shared_ptr<ZufyUI::Button> MakeGhostButton(const std::wstring& text, float width)
        {
            const UiPalette& palette = GetUiPalette();
            auto button = std::make_shared<ZufyUI::Button>(text);
            StyleDisabledButton(*button);
            button->SetWidth(width);
            button->SetHeight(32.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(6.0f);
            button->SetFont(Font(11.5f, true));
            button->SetAutoSizeToText(false);
            button->SetColors(palette.surface, palette.surfaceAlt,
                UiColor(MixThemeColor(palette.surfaceValue, palette.accentValue, 0.12f)));
            button->SetTextColor(palette.textSecondary);
            return button;
        }

        std::wstring FileNameOf(const std::wstring& path)
        {
            if (path.empty())
            {
                return L"";
            }
            return std::filesystem::path(path).filename().wstring();
        }

        /** @brief 把差异行转为适合列表展示的单行摘要。 */
        std::wstring SummarizeLine(const std::string& line)
        {
            std::wstring wide = text::utf8ToWide(line);
            for (wchar_t& ch : wide)
            {
                if (ch == L'\t')
                {
                    ch = L' ';
                }
            }
            const std::size_t first = wide.find_first_not_of(L' ');
            if (first == std::wstring::npos)
            {
                return L"（空行）";
            }
            const std::size_t last = wide.find_last_not_of(L' ');
            wide = wide.substr(first, last - first + 1);
            constexpr std::size_t kMaxLength = 48;
            if (wide.size() > kMaxLength)
            {
                wide = wide.substr(0, kMaxLength) + L"…";
            }
            return wide;
        }

        std::wstring PickTextFile(HWND owner, const wchar_t* title)
        {
            std::vector<wchar_t> buffer(32768, L'\0');
            OPENFILENAMEW dialog{};
            dialog.lStructSize = sizeof(dialog);
            dialog.hwndOwner = owner;
            dialog.lpstrFilter = kTextFileFilter;
            dialog.lpstrFile = buffer.data();
            dialog.nMaxFile = static_cast<DWORD>(buffer.size());
            dialog.lpstrTitle = title;
            dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
            if (!GetOpenFileNameW(&dialog))
            {
                return L"";
            }
            return std::wstring(buffer.data());
        }

        /** @brief 对比窗口：在尺寸变化时通知控制器调整响应式布局。 */
        class DiffWindowFrame final : public ZufyUI::Window
        {
        public:
            std::function<void()> sizeHandler;

            void OnWindowSize() override
            {
                if (sizeHandler)
                {
                    sizeHandler();
                }
            }
        };

        /**
         * @brief 只读差异展示面板。
         * @details 复用 EditorHost 的 Scintilla 宿主能力，叠加行背景 Marker、
         *          字符级 Indicator，并把滚动事件回调给对比窗口做双向同步。
         */
        class DiffPane
        {
        public:
            explicit DiffPane(ZufyUI::Window& window, const EditorPalette& palette)
            {
                host_ = std::make_unique<EditorHost>(window, EditorHost::Callbacks{});
                if (!host_->IsValid())
                {
                    host_.reset();
                    return;
                }

                sciWindow_ = host_->GetWindowHandle();
                palette_ = palette;
                host_->ApplyPalette(palette_);
                ConfigureReadOnly();
                SendMessageW(sciWindow_, SCI_SETSCROLLWIDTH, 1, 0);
                SetupIndicators();
                SetupMarkers();
                host_->GetView()->SetFillWidth(true);
                host_->GetView()->SetFillHeight(true);
                host_->GetView()->SetHorizontalStretchWeight(1.0f);
                host_->GetView()->SetVerticalStretchWeight(1.0f);
                SetWindowSubclass(sciWindow_, &DiffPane::ScrollProc, kSubclassId,
                    reinterpret_cast<DWORD_PTR>(this));
            }

            ~DiffPane()
            {
                onScrolled = nullptr;
                onKeyDown = nullptr;
                if (sciWindow_ != nullptr)
                {
                    RemoveWindowSubclass(sciWindow_, &DiffPane::ScrollProc, kSubclassId);
                    sciWindow_ = nullptr;
                }
                host_.reset();
            }

            DiffPane(const DiffPane&) = delete;
            DiffPane& operator=(const DiffPane&) = delete;

            bool IsValid() const { return sciWindow_ != nullptr; }
            std::shared_ptr<ZufyUI::HwndView> GetView() const
            {
                return host_ ? host_->GetView() : nullptr;
            }

            std::function<void()> onScrolled;
            std::function<bool(int)> onKeyDown;

            void SetContent(const std::string& utf8Text, TextLanguage language)
            {
                if (!host_)
                {
                    return;
                }
                // Scintilla 在只读状态下会忽略 SCI_SETTEXT，写入前需临时解除只读。
                SendMessageW(sciWindow_, SCI_SETREADONLY, FALSE, 0);
                host_->SetLanguage(language);
                host_->SetTextSilently(utf8Text);
                SendMessageW(sciWindow_, SCI_SETREADONLY, TRUE, 0);
                UpdateLineNumberMargin();
                SendMessageW(sciWindow_, SCI_SETFIRSTVISIBLELINE, 0, 0);
                SendMessageW(sciWindow_, SCI_SETXOFFSET, 0, 0);
            }

            void ClearHighlights()
            {
                if (sciWindow_ == nullptr)
                {
                    return;
                }
                const int markers[] = {
                    kModifiedBackgroundMarker, kAddedBackgroundMarker, kRemovedBackgroundMarker,
                    kModifiedMarginMarker, kAddedMarginMarker, kRemovedMarginMarker
                };
                for (const int marker : markers)
                {
                    SendMessageW(sciWindow_, SCI_MARKERDELETEALL, marker, 0);
                }
                const std::size_t length = static_cast<std::size_t>(
                    SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
                const int indicators[] = {
                    kModifiedIndicator, kAddedIndicator, kRemovedIndicator, kCurrentIndicator
                };
                for (const int indicator : indicators)
                {
                    SendMessageW(sciWindow_, SCI_SETINDICATORCURRENT, indicator, 0);
                    SendMessageW(sciWindow_, SCI_INDICATORCLEARRANGE, 0,
                        static_cast<sptr_t>(length));
                }
            }

            void ApplyDiff(const DiffResult& result, bool leftSide)
            {
                ClearHighlights();
                for (const DiffHunk& hunk : result.hunks)
                {
                    for (const DiffLinePair& pair : hunk.lines)
                    {
                        const int line = leftSide ? pair.leftLine : pair.rightLine;
                        if (line < 0)
                        {
                            continue;
                        }

                        int backgroundMarker = kModifiedBackgroundMarker;
                        int marginMarker = kModifiedMarginMarker;
                        int indicator = kModifiedIndicator;
                        switch (pair.kind)
                        {
                        case DiffChangeKind::ADDED:
                            backgroundMarker = kAddedBackgroundMarker;
                            marginMarker = kAddedMarginMarker;
                            indicator = kAddedIndicator;
                            break;
                        case DiffChangeKind::REMOVED:
                            backgroundMarker = kRemovedBackgroundMarker;
                            marginMarker = kRemovedMarginMarker;
                            indicator = kRemovedIndicator;
                            break;
                        case DiffChangeKind::MODIFIED:
                        default:
                            break;
                        }

                        SendMessageW(sciWindow_, SCI_MARKERADD, line, backgroundMarker);
                        SendMessageW(sciWindow_, SCI_MARKERADD, line, marginMarker);

                        const std::vector<DiffRange>& ranges = leftSide
                            ? pair.leftRanges
                            : pair.rightRanges;
                        if (indicator != kAddedIndicator && !ranges.empty())
                        {
                            FillRanges(line, ranges, indicator);
                        }
                    }
                }
            }

            void ApplyCurrentHunk(const DiffHunk& hunk, bool leftSide)
            {
                if (sciWindow_ == nullptr)
                {
                    return;
                }
                const std::size_t length = static_cast<std::size_t>(
                    SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
                SendMessageW(sciWindow_, SCI_SETINDICATORCURRENT, kCurrentIndicator, 0);
                SendMessageW(sciWindow_, SCI_INDICATORCLEARRANGE, 0,
                    static_cast<sptr_t>(length));

                const int lineCount = GetLineCount();
                if (lineCount <= 0)
                {
                    return;
                }
                int start = leftSide ? hunk.leftStartLine : hunk.rightStartLine;
                int count = leftSide ? hunk.leftLineCount : hunk.rightLineCount;
                start = std::clamp(start, 0, lineCount - 1);
                if (count <= 0)
                {
                    count = 1;
                }
                const int last = std::min(lineCount - 1, start + count - 1);
                const std::size_t from = LineStartPosition(start);
                const std::size_t to = LineEndPosition(last);
                if (to > from)
                {
                    SendMessageW(sciWindow_, SCI_INDICATORFILLRANGE,
                        static_cast<WPARAM>(from), static_cast<sptr_t>(to - from));
                }
            }

            int FirstVisibleLine() const
            {
                return static_cast<int>(SendMessageW(sciWindow_, SCI_GETFIRSTVISIBLELINE, 0, 0));
            }

            void SetFirstVisibleLine(int line)
            {
                SendMessageW(sciWindow_, SCI_SETFIRSTVISIBLELINE, std::max(0, line), 0);
            }

            int VisibleLineCount() const
            {
                const int lines = static_cast<int>(
                    SendMessageW(sciWindow_, SCI_LINESONSCREEN, 0, 0));
                return lines > 0 ? lines : 20;
            }

            int XOffset() const
            {
                return static_cast<int>(SendMessageW(sciWindow_, SCI_GETXOFFSET, 0, 0));
            }

            void SetXOffset(int offset)
            {
                SendMessageW(sciWindow_, SCI_SETXOFFSET, offset, 0);
            }

            int GetLineCount() const
            {
                return static_cast<int>(SendMessageW(sciWindow_, SCI_GETLINECOUNT, 0, 0));
            }

            void Focus()
            {
                if (sciWindow_ != nullptr)
                {
                    SetFocus(sciWindow_);
                }
            }

        private:
            static constexpr int kModifiedBackgroundMarker = 20;
            static constexpr int kAddedBackgroundMarker = 21;
            static constexpr int kRemovedBackgroundMarker = 22;
            static constexpr int kModifiedMarginMarker = 23;
            static constexpr int kAddedMarginMarker = 24;
            static constexpr int kRemovedMarginMarker = 25;

            static constexpr int kModifiedIndicator = 3;
            static constexpr int kAddedIndicator = 4;
            static constexpr int kRemovedIndicator = 5;
            static constexpr int kCurrentIndicator = 6;

            static constexpr UINT_PTR kSubclassId = 0x51A7;

            void ConfigureReadOnly()
            {
                SendMessageW(sciWindow_, SCI_SETCARETSTYLE, CARETSTYLE_INVISIBLE, 0);
                SendMessageW(sciWindow_, SCI_SETCARETLINEVISIBLE, FALSE, 0);
                SendMessageW(sciWindow_, SCI_SETCARETLINEVISIBLEALWAYS, FALSE, 0);
                SendMessageW(sciWindow_, SCI_SETMARGINTYPEN, 1, SC_MARGIN_SYMBOL);
                SendMessageW(sciWindow_, SCI_SETMARGINWIDTHN, 1, 14);
                // 默认 mask 只覆盖 marker 0..24（25..31 留给折叠标记），删除 marker 25 会被过滤，
                // 因此显式指定本面板需要的三个差异标记。
                SendMessageW(sciWindow_, SCI_SETMARGINMASKN, 1,
                    (1 << kModifiedMarginMarker) | (1 << kAddedMarginMarker)
                    | (1 << kRemovedMarginMarker));
                SendMessageW(sciWindow_, SCI_SETMARGINBACKN, 1, palette_.background);
                SendMessageW(sciWindow_, SCI_SETMARGINLEFT, 1, 8);
                SendMessageW(sciWindow_, SCI_SETMARGINRIGHT, 1, 0);
            }

            void SetupIndicator(int indicator, COLORREF color, int alpha, int outlineAlpha)
            {
                SendMessageW(sciWindow_, SCI_INDICSETSTYLE, indicator, INDIC_STRAIGHTBOX);
                SendMessageW(sciWindow_, SCI_INDICSETFORE, indicator, color);
                SendMessageW(sciWindow_, SCI_INDICSETALPHA, indicator, alpha);
                SendMessageW(sciWindow_, SCI_INDICSETOUTLINEALPHA, indicator, outlineAlpha);
                SendMessageW(sciWindow_, SCI_INDICSETUNDER, indicator, TRUE);
            }

            void SetupIndicators()
            {
                const bool dark = palette_.isDark;
                const COLORREF red = ToColorRef(GetUiPalette().danger);
                const COLORREF green = ToColorRef(GetUiPalette().success);
                const COLORREF current = ToColorRef(GetUiPalette().accent);
                SetupIndicator(kModifiedIndicator, ToColorRef(GetUiPalette().warning), dark ? 70 : 52, dark ? 190 : 140);
                SetupIndicator(kAddedIndicator, green, dark ? 70 : 52, dark ? 190 : 140);
                SetupIndicator(kRemovedIndicator, red, dark ? 78 : 58, dark ? 200 : 150);
                SetupIndicator(kCurrentIndicator, current, dark ? 42 : 34, 150);
            }

            void SetupMarkers()
            {
                const bool dark = palette_.isDark;
                struct MarkerStyle
                {
                    int number;
                    int type;
                    COLORREF color;
                };
                const auto& p = GetUiPalette();
                const auto tint = [&](ZufyUI::Color color)
                {
                    return ToColorRef(ZufyUI::Color::Lerp(p.surface, color, dark ? 0.17f : 0.10f));
                };
                const MarkerStyle styles[] = {
                    { kModifiedBackgroundMarker, SC_MARK_BACKGROUND,
                        tint(p.warning) },
                    { kAddedBackgroundMarker, SC_MARK_BACKGROUND,
                        tint(p.success) },
                    { kRemovedBackgroundMarker, SC_MARK_BACKGROUND,
                        tint(p.danger) },
                    { kModifiedMarginMarker, SC_MARK_SMALLRECT,
                        ToColorRef(p.warning) },
                    { kAddedMarginMarker, SC_MARK_SMALLRECT,
                        ToColorRef(p.success) },
                    { kRemovedMarginMarker, SC_MARK_SMALLRECT,
                        ToColorRef(p.danger) }
                };
                for (const MarkerStyle& style : styles)
                {
                    SendMessageW(sciWindow_, SCI_MARKERDEFINE, style.number, style.type);
                    SendMessageW(sciWindow_, SCI_MARKERSETBACK, style.number, style.color);
                    SendMessageW(sciWindow_, SCI_MARKERSETFORE, style.number, style.color);
                    if (style.type == SC_MARK_BACKGROUND)
                    {
                        // SCI_MARKERSETALPHA 的 lParam 是 Alpha 枚举：NoAlpha(256) 保持 Base 层，
                        // 行背景绘制在文字下方；传 Opaque(255) 会被改为 OverText 层并整行盖住文字。
                        SendMessageW(sciWindow_, SCI_MARKERSETALPHA, style.number, SC_ALPHA_NOALPHA);
                    }
                }
            }

            void UpdateLineNumberMargin()
            {
                int lineCount = GetLineCount();
                int digits = 1;
                while (lineCount >= 10)
                {
                    lineCount /= 10;
                    ++digits;
                }
                const int width = 20 + digits * 9;
                SendMessageW(sciWindow_, SCI_SETMARGINWIDTHN, 0, width);
            }

            std::size_t LineStartPosition(int line) const
            {
                return static_cast<std::size_t>(
                    SendMessageW(sciWindow_, SCI_POSITIONFROMLINE, line, 0));
            }

            std::size_t LineEndPosition(int line) const
            {
                return static_cast<std::size_t>(
                    SendMessageW(sciWindow_, SCI_GETLINEENDPOSITION, line, 0));
            }

            void FillRanges(int line, const std::vector<DiffRange>& ranges, int indicator)
            {
                const std::size_t lineStart = LineStartPosition(line);
                SendMessageW(sciWindow_, SCI_SETINDICATORCURRENT, indicator, 0);
                for (const DiffRange& range : ranges)
                {
                    if (range.length == 0)
                    {
                        continue;
                    }
                    SendMessageW(sciWindow_, SCI_INDICATORFILLRANGE,
                        static_cast<WPARAM>(lineStart + range.start),
                        static_cast<sptr_t>(range.length));
                }
            }

            static LRESULT CALLBACK ScrollProc(HWND hwnd, UINT message, WPARAM wParam,
                LPARAM lParam, UINT_PTR, DWORD_PTR referenceData)
            {
                auto* self = reinterpret_cast<DiffPane*>(referenceData);
                if (self == nullptr)
                {
                    return DefSubclassProc(hwnd, message, wParam, lParam);
                }

                if (message == WM_KEYDOWN && self->onKeyDown
                    && self->onKeyDown(static_cast<int>(wParam)))
                {
                    return 0;
                }

                const LRESULT result = DefSubclassProc(hwnd, message, wParam, lParam);
                if (self->onScrolled
                    && (message == WM_VSCROLL || message == WM_HSCROLL
                        || message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL
                        || message == WM_KEYDOWN || message == WM_SYSKEYDOWN))
                {
                    self->onScrolled();
                }
                return result;
            }

            std::unique_ptr<EditorHost> host_;
            HWND sciWindow_ = nullptr;
            EditorPalette palette_;
        };

        struct DiffRow
        {
            DiffChangeKind kind = DiffChangeKind::MODIFIED;
            int leftStart = 0;
            int leftCount = 0;
            int rightStart = 0;
            int rightCount = 0;
            std::wstring location;
            std::wstring summary;
        };

        /** @brief 把一行差异渲染为「类型徽标 + 行号 + 摘要 + 定位入口」的富文本行。 */
        void FillDiffRowLabel(const std::vector<DiffRow>& rows, const UiPalette& palette,
            int index, ZufyUI::Label& label)
        {
            if (index < 0 || index >= static_cast<int>(rows.size()))
            {
                label.SetTextFast(L"");
                return;
            }
            const DiffRow& row = rows[static_cast<std::size_t>(index)];

            ZufyUI::LabelRun badge;
            badge.font = Font(10.5f, true);
            switch (row.kind)
            {
            case DiffChangeKind::ADDED:
                badge.text = L"新增";
                badge.color = palette.success;
                break;
            case DiffChangeKind::REMOVED:
                badge.text = L"删除";
                badge.color = palette.danger;
                break;
            case DiffChangeKind::MODIFIED:
            default:
                badge.text = L"修改";
                badge.color = palette.danger;
                break;
            }

            ZufyUI::LabelRun location;
            location.text = L"  " + row.location + L"  ";
            location.font = Font(10.0f, false, false, fonts::Role::LATIN);
            location.color = palette.textSecondary;

            ZufyUI::LabelRun summary;
            summary.text = row.summary;
            summary.font = Font(11.0f);
            summary.color = palette.text;

            ZufyUI::LabelRun action;
            action.text = L"  定位 ›";
            action.font = Font(10.5f, true);
            action.color = palette.accentPressed;

            std::vector<ZufyUI::LabelRun> runs{ badge, location, summary, action };
            // 相邻富文本段边界的普通空格可能被排版丢弃，改用不换行空格保留间距。
            for (ZufyUI::LabelRun& run : runs)
            {
                std::replace(run.text.begin(), run.text.end(), L' ', L'\u00A0');
            }
            label.SetRichText(runs);
        }

        /** @brief 对比窗口控制器：负责文件加载、差异计算、导航和滚动同步。 */
        class DiffWindowController
        {
        public:
            DiffWindowController(std::shared_ptr<DiffWindowFrame> dialog,
                const EditorPalette& palette)
                : dialog_(std::move(dialog)), palette_(palette)
            {
            }

            ~DiffWindowController()
            {
                if (dialog_)
                {
                    dialog_->sizeHandler = nullptr;
                }
                if (diffList_)
                {
                    diffList_->SetItemLabelProvider(0, nullptr);
                }
            }

            DiffWindowController(const DiffWindowController&) = delete;
            DiffWindowController& operator=(const DiffWindowController&) = delete;

            bool BuildUi()
            {
                if (!dialog_ || !dialog_->IsValid())
                {
                    return false;
                }
                leftPane_ = std::make_unique<DiffPane>(*dialog_, palette_);
                rightPane_ = std::make_unique<DiffPane>(*dialog_, palette_);
                if (!leftPane_->IsValid() || !rightPane_->IsValid())
                {
                    return false;
                }

                leftPane_->onScrolled = [this]() { SyncScroll(0); };
                rightPane_->onScrolled = [this]() { SyncScroll(1); };
                leftPane_->onKeyDown = [this](int key) { return HandlePaneKey(key); };
                rightPane_->onKeyDown = [this](int key) { return HandlePaneKey(key); };

                const UiPalette& palette = GetUiPalette();
                auto root = dialog_->GetRootColumnBox();
                if (!root)
                {
                    return false;
                }
                root->SetMargin(ZufyUI::Thickness(14, 12, 14, 14));
                root->SetSpacing(10.0f);
                root->AddChild(BuildHeader(palette));
                root->AddChild(BuildPanes(palette));
                UpdateResponsiveLayout();
                return true;
            }

            void OnWindowSize()
            {
                UpdateResponsiveLayout();
            }

            void LoadInitialFiles(const std::wstring& leftPath, const std::wstring& rightPath)
            {
                if (!leftPath.empty())
                {
                    LoadFile(true, leftPath);
                }
                if (!rightPath.empty())
                {
                    LoadFile(false, rightPath);
                }
            }

        private:
            std::shared_ptr<ZufyUI::Card> BuildHeader(const UiPalette& palette)
            {
                auto card = std::make_shared<ZufyUI::Card>();
                card->SetCornerRadius(8.0f);
                card->SetPadding(10.0f);
                card->SetShadow(false);
                card->SetBackgroundColor(palette.surface);
                card->SetBorderColor(palette.border);

                auto column = std::make_shared<ZufyUI::ColumnBox>();
                column->SetSpacing(6.0f);

                auto pathRow = std::make_shared<ZufyUI::RowBox>();
                pathRow->SetHeight(32.0f);
                pathRow->SetSpacing(8.0f);
                pathRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

                auto leftButton = MakeSoftButton(L"选择左侧文件…", 118.0f);
                leftButton->SetToolTip(L"导入左侧待对比文件");
                leftButton->Connect(leftButton->Clicked, [this]() { ChooseFile(true); });
                pathRow->AddChild(leftButton);

                leftPathLabel_ = MakeLabel(L"尚未选择文件", 11.0f, palette.textSecondary);
                leftPathLabel_->SetHorizontalStretchWeight(1.0f);
                pathRow->AddChild(leftPathLabel_);

                swapButton_ = MakeGhostButton(L"⇄", 38.0f);
                swapButton_->SetToolTip(L"交换左右文件");
                swapButton_->Connect(swapButton_->Clicked, [this]() { SwapSides(); });
                pathRow->AddChild(swapButton_);

                auto rightButton = MakeSoftButton(L"选择右侧文件…", 118.0f);
                rightButton->SetToolTip(L"导入右侧待对比文件");
                rightButton->Connect(rightButton->Clicked, [this]() { ChooseFile(false); });
                pathRow->AddChild(rightButton);

                rightPathLabel_ = MakeLabel(L"尚未选择文件", 11.0f, palette.textSecondary);
                rightPathLabel_->SetHorizontalStretchWeight(1.0f);
                pathRow->AddChild(rightPathLabel_);
                column->AddChild(pathRow);

                auto actionRow = std::make_shared<ZufyUI::RowBox>();
                actionRow->SetHeight(32.0f);
                actionRow->SetSpacing(8.0f);
                actionRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

                reloadButton_ = MakeGhostButton(L"重新对比", 96.0f);
                reloadButton_->SetToolTip(L"从磁盘重新读取两个文件并对比");
                reloadButton_->Connect(reloadButton_->Clicked, [this]() { ReloadFiles(); });
                actionRow->AddChild(reloadButton_);

                statsLabel_ = MakeLabel(L"请选择两个文件开始对比", 11.5f, palette.textSecondary);
                statsLabel_->SetHorizontalStretchWeight(1.0f);
                actionRow->AddChild(statsLabel_);

                currentLabel_ = MakeLabel(L"", 11.0f, palette.textSecondary);
                currentLabel_->SetWidth(104.0f);
                actionRow->AddChild(currentLabel_);

                prevButton_ = MakeGhostButton(L"上一个差异", 100.0f);
                prevButton_->SetToolTip(L"定位到上一个差异（Shift+F7）");
                prevButton_->Connect(prevButton_->Clicked, [this]() { Navigate(-1); });
                actionRow->AddChild(prevButton_);

                nextButton_ = MakeSoftButton(L"下一个差异", 100.0f);
                nextButton_->SetToolTip(L"定位到下一个差异（F7）");
                nextButton_->Connect(nextButton_->Clicked, [this]() { Navigate(1); });
                actionRow->AddChild(nextButton_);

                reloadButton_->SetEnabled(false);
                prevButton_->SetEnabled(false);
                nextButton_->SetEnabled(false);
                column->AddChild(actionRow);

                card->SetContent(column);
                return card;
            }

            std::shared_ptr<ZufyUI::Card> BuildPaneCard(const UiPalette& palette,
                const std::wstring& title, DiffPane& pane, std::shared_ptr<ZufyUI::Label>& meta)
            {
                auto card = std::make_shared<ZufyUI::Card>();
                card->SetPadding(0.0f);
                card->SetCornerRadius(8.0f);
                card->SetShadow(false);
                card->SetBackgroundColor(palette.surface);
                card->SetBorderColor(palette.border);
                card->SetFillWidth(true);
                card->SetFillHeight(true);
                card->SetHorizontalStretchWeight(1.0f);
                card->SetVerticalStretchWeight(1.0f);

                auto column = std::make_shared<ZufyUI::ColumnBox>();
                column->SetSpacing(0.0f);

                auto header = std::make_shared<ZufyUI::RowBox>();
                header->SetHeight(34.0f);
                header->SetSpacing(8.0f);
                header->SetMargin(ZufyUI::Thickness(12, 0, 12, 0));
                header->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

                header->AddChild(MakeLabel(title, 12.0f, palette.text, true));
                meta = MakeLabel(L"未选择文件", 11.0f, palette.textSecondary);
                meta->SetHorizontalStretchWeight(1.0f);
                header->AddChild(meta);
                column->AddChild(header);

                auto view = pane.GetView();
                view->SetFillWidth(true);
                view->SetFillHeight(true);
                view->SetVerticalStretchWeight(1.0f);
                column->AddChild(view);

                card->SetContent(column);
                return card;
            }

            std::shared_ptr<ZufyUI::RowBox> BuildPanes(const UiPalette& palette)
            {
                auto row = std::make_shared<ZufyUI::RowBox>();
                row->SetSpacing(8.0f);
                row->SetFillHeight(true);
                row->SetVerticalStretchWeight(1.0f);

                row->AddChild(BuildPaneCard(palette, L"左侧文件", *leftPane_, leftMetaLabel_));
                row->AddChild(BuildPaneCard(palette, L"右侧文件", *rightPane_, rightMetaLabel_));
                row->AddChild(BuildDiffListCard(palette));
                return row;
            }

            std::shared_ptr<ZufyUI::Card> BuildDiffListCard(const UiPalette& palette)
            {
                auto card = std::make_shared<ZufyUI::Card>();
                card->SetWidth(300.0f);
                card->SetPadding(0.0f);
                card->SetCornerRadius(8.0f);
                card->SetShadow(false);
                card->SetBackgroundColor(palette.surface);
                card->SetBorderColor(palette.border);
                card->SetFillHeight(true);
                card->SetVerticalStretchWeight(1.0f);
                listCard_ = card;

                auto column = std::make_shared<ZufyUI::ColumnBox>();
                column->SetSpacing(0.0f);

                auto header = std::make_shared<ZufyUI::RowBox>();
                header->SetHeight(34.0f);
                header->SetSpacing(8.0f);
                header->SetMargin(ZufyUI::Thickness(12, 0, 12, 0));
                header->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
                header->AddChild(MakeLabel(L"差异列表", 12.0f, palette.text, true));
                listCountLabel_ = MakeLabel(L"0 处差异", 11.0f, palette.textSecondary);
                listCountLabel_->SetHorizontalStretchWeight(1.0f);
                listCountLabel_->SetAlignment(ZufyUI::Label::HAlign::Right,
                    ZufyUI::Label::VAlign::Center);
                header->AddChild(listCountLabel_);
                column->AddChild(header);

                diffList_ = std::make_shared<ZufyUI::ListView>();
                diffList_->SetItemHeight(34.0f);
                diffList_->SetFont(Font(11.0f));
                diffList_->SetBackgroundColor(palette.surface);
                diffList_->SetTextColor(palette.text);
                diffList_->SetSelectedColor(
                    UiColor(MixThemeColor(palette.surfaceValue, palette.accentValue, 0.16f)));
                diffList_->SetHoverColor(
                    UiColor(MixThemeColor(palette.surfaceValue, palette.accentValue, 0.08f)));
                diffList_->SetIndicatorColor(palette.accent);
                diffList_->SetBorderColor(Hex(0x000000, 0.0f));
                diffList_->SetScrollBarColors(palette.background, palette.border,
                    UiColor(MixThemeColor(palette.surfaceValue, palette.accentValue, 0.24f)));
                diffList_->SetVerticalStretchWeight(1.0f);
                diffList_->SetFillWidth(true);
                diffList_->SetFillHeight(true);
                diffList_->Connect(diffList_->ItemClicked, [this](int index)
                {
                    JumpToHunk(index, true);
                });
                column->AddChild(diffList_);

                auto legend = std::make_shared<ZufyUI::RowBox>();
                legend->SetHeight(30.0f);
                legend->SetSpacing(10.0f);
                legend->SetMargin(ZufyUI::Thickness(12, 0, 12, 0));
                legend->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
                legend->AddChild(MakeLabel(L"● 修改", 11.5f, palette.warning));
                legend->AddChild(MakeLabel(L"● 新增", 11.5f, palette.success));
                legend->AddChild(MakeLabel(L"● 删除", 11.5f, palette.danger));
                auto spacer = MakeLabel(L"", 10.5f, palette.textSecondary);
                spacer->SetHorizontalStretchWeight(1.0f);
                legend->AddChild(spacer);
                column->AddChild(legend);

                card->SetContent(column);
                return card;
            }

            void UpdateResponsiveLayout()
            {
                if (!dialog_ || !listCard_)
                {
                    return;
                }
                const float width = dialog_->GetClientWidthDip();
                const bool showList = width >= 940.0f;
                if (listCard_->IsVisible() != showList)
                {
                    listCard_->SetVisible(showList);
                }
            }

            void ChooseFile(bool leftSide)
            {
                const std::wstring path = PickTextFile(dialog_->GetHwnd(),
                    leftSide ? L"选择左侧文件" : L"选择右侧文件");
                if (path.empty())
                {
                    return;
                }
                LoadFile(leftSide, path);
            }

            bool ReadFileText(const std::wstring& path, std::string& content,
                std::wstring& error) const
            {
                DecodedText decoded;
                std::string detail;
                if (!loadTextFile(std::filesystem::path(path), decoded, detail))
                {
                    error = text::utf8ToWide(detail.empty() ? "无法读取文件。" : detail);
                    return false;
                }
                if (text::isProbablyBinary(decoded.text))
                {
                    error = L"该文件看起来是二进制文件，无法进行文本对比。";
                    return false;
                }
                content = std::move(decoded.text);
                return true;
            }

            bool LoadFile(bool leftSide, const std::wstring& path)
            {
                std::string content;
                std::wstring error;
                if (!ReadFileText(path, content, error))
                {
                    ShowError(error);
                    return false;
                }

                const std::wstring name = FileNameOf(path);
                const TextLanguage language =
                    text::detectLanguageFromName(text::wideToUtf8(name));
                if (leftSide)
                {
                    leftPath_ = path;
                    leftName_ = name;
                    leftText_ = std::move(content);
                    leftLoaded_ = true;
                    leftPane_->SetContent(leftText_, language);
                    leftPathLabel_->SetText(path);
                    leftPathLabel_->SetToolTip(path);
                }
                else
                {
                    rightPath_ = path;
                    rightName_ = name;
                    rightText_ = std::move(content);
                    rightLoaded_ = true;
                    rightPane_->SetContent(rightText_, language);
                    rightPathLabel_->SetText(path);
                    rightPathLabel_->SetToolTip(path);
                }

                reloadButton_->SetEnabled(leftLoaded_ || rightLoaded_);
                if (!suppressCompare_ && leftLoaded_ && rightLoaded_)
                {
                    Compare();
                }
                else if (!leftLoaded_ || !rightLoaded_)
                {
                    statsLabel_->SetText(L"请选择另一个文件开始对比");
                }
                return true;
            }

            void ReloadFiles()
            {
                if (!leftLoaded_ && !rightLoaded_)
                {
                    return;
                }
                bool success = true;
                suppressCompare_ = true;
                if (leftLoaded_ && !LoadFile(true, leftPath_))
                {
                    success = false;
                }
                if (rightLoaded_ && !LoadFile(false, rightPath_))
                {
                    success = false;
                }
                suppressCompare_ = false;
                if (success && leftLoaded_ && rightLoaded_)
                {
                    Compare();
                }
            }

            void SwapSides()
            {
                std::swap(leftPath_, rightPath_);
                std::swap(leftName_, rightName_);
                std::swap(leftText_, rightText_);
                std::swap(leftLoaded_, rightLoaded_);

                const TextLanguage leftLanguage =
                    text::detectLanguageFromName(text::wideToUtf8(leftName_));
                const TextLanguage rightLanguage =
                    text::detectLanguageFromName(text::wideToUtf8(rightName_));
                if (leftLoaded_)
                {
                    leftPane_->SetContent(leftText_, leftLanguage);
                    leftPathLabel_->SetText(leftPath_);
                    leftPathLabel_->SetToolTip(leftPath_);
                }
                else
                {
                    leftPane_->SetContent("", TextLanguage::PLAIN_TEXT);
                    leftPathLabel_->SetText(L"尚未选择文件");
                    leftPathLabel_->SetToolTip(L"");
                }
                if (rightLoaded_)
                {
                    rightPane_->SetContent(rightText_, rightLanguage);
                    rightPathLabel_->SetText(rightPath_);
                    rightPathLabel_->SetToolTip(rightPath_);
                }
                else
                {
                    rightPane_->SetContent("", TextLanguage::PLAIN_TEXT);
                    rightPathLabel_->SetText(L"尚未选择文件");
                    rightPathLabel_->SetToolTip(L"");
                }

                if (leftLoaded_ && rightLoaded_)
                {
                    Compare();
                }
                else
                {
                    result_ = DiffResult{};
                    rows_.clear();
                    rowsSnapshot_.reset();
                    currentHunk_ = -1;
                    leftPane_->ClearHighlights();
                    rightPane_->ClearHighlights();
                    diffList_->SetItemLabelProvider(0, nullptr);
                    UpdateStats();
                    UpdateMetaLabels();
                }
            }

            void Compare()
            {
                statsLabel_->SetText(L"正在对比…");
                if (dialog_)
                {
                    dialog_->RenderNowSync();
                }

                result_ = computeDiff(leftText_, rightText_);
                leftLines_ = splitLines(leftText_);
                rightLines_ = splitLines(rightText_);
                rows_ = BuildRows();
                currentHunk_ = -1;

                leftPane_->ApplyDiff(result_, true);
                rightPane_->ApplyDiff(result_, false);
                leftPane_->SetFirstVisibleLine(0);
                rightPane_->SetFirstVisibleLine(0);

                rowsSnapshot_ = std::make_shared<const std::vector<DiffRow>>(rows_);
                const std::shared_ptr<const std::vector<DiffRow>> snapshot = rowsSnapshot_;
                const UiPalette paletteSnapshot = GetUiPalette();
                diffList_->SetItemLabelProvider(static_cast<int>(snapshot->size()),
                    [snapshot, paletteSnapshot](int index, ZufyUI::Label& label)
                    {
                        FillDiffRowLabel(*snapshot, paletteSnapshot, index, label);
                    });
                UpdateStats();
                UpdateMetaLabels();
            }

            std::vector<DiffRow> BuildRows() const
            {
                std::vector<DiffRow> rows;
                rows.reserve(result_.hunks.size());
                for (const DiffHunk& hunk : result_.hunks)
                {
                    DiffRow row;
                    row.kind = hunk.kind;
                    row.leftStart = hunk.leftStartLine;
                    row.leftCount = hunk.leftLineCount;
                    row.rightStart = hunk.rightStartLine;
                    row.rightCount = hunk.rightLineCount;
                    switch (hunk.kind)
                    {
                    case DiffChangeKind::ADDED:
                        row.location = L"R" + std::to_wstring(hunk.rightStartLine + 1);
                        if (hunk.rightLineCount > 1)
                        {
                            row.location += L"–" + std::to_wstring(
                                hunk.rightStartLine + hunk.rightLineCount);
                        }
                        break;
                    case DiffChangeKind::REMOVED:
                        row.location = L"L" + std::to_wstring(hunk.leftStartLine + 1);
                        if (hunk.leftLineCount > 1)
                        {
                            row.location += L"–" + std::to_wstring(
                                hunk.leftStartLine + hunk.leftLineCount);
                        }
                        break;
                    case DiffChangeKind::MODIFIED:
                    default:
                        row.location = L"L" + std::to_wstring(hunk.leftStartLine + 1)
                            + L" · R" + std::to_wstring(hunk.rightStartLine + 1);
                        break;
                    }

                    const bool useLeft = hunk.leftLineCount > 0;
                    const int line = useLeft ? hunk.leftStartLine : hunk.rightStartLine;
                    const std::vector<std::string>& lines = useLeft ? leftLines_ : rightLines_;
                    if (line >= 0 && line < static_cast<int>(lines.size()))
                    {
                        row.summary = SummarizeLine(lines[static_cast<std::size_t>(line)]);
                    }
                    else
                    {
                        row.summary = L"（空行）";
                    }
                    rows.push_back(std::move(row));
                }
                return rows;
            }

            void UpdateStats()
            {
                const int total = static_cast<int>(rows_.size());
                if (!leftLoaded_ || !rightLoaded_)
                {
                    statsLabel_->SetText(L"请选择两个文件开始对比");
                    listCountLabel_->SetText(L"0 处差异");
                    prevButton_->SetEnabled(false);
                    nextButton_->SetEnabled(false);
                    currentLabel_->SetText(L"");
                    return;
                }
                if (total == 0)
                {
                    statsLabel_->SetText(L"两个文件内容一致，未发现差异");
                    listCountLabel_->SetText(L"无差异");
                }
                else
                {
                    statsLabel_->SetText(L"共 " + std::to_wstring(total) + L" 处差异 · 修改 "
                        + std::to_wstring(result_.modifiedHunks) + L" · 新增 "
                        + std::to_wstring(result_.addedHunks) + L" · 删除 "
                        + std::to_wstring(result_.removedHunks));
                    listCountLabel_->SetText(std::to_wstring(total) + L" 处差异");
                }
                const bool hasDiffs = total > 0;
                prevButton_->SetEnabled(hasDiffs);
                nextButton_->SetEnabled(hasDiffs);
                if (currentHunk_ >= 0 && currentHunk_ < total)
                {
                    currentLabel_->SetText(L"第 " + std::to_wstring(currentHunk_ + 1)
                        + L" / " + std::to_wstring(total) + L" 处");
                }
                else
                {
                    currentLabel_->SetText(hasDiffs ? L"未定位差异" : L"");
                }
            }

            void UpdateMetaLabels()
            {
                if (!leftLoaded_)
                {
                    leftMetaLabel_->SetText(L"未选择文件");
                }
                else
                {
                    leftMetaLabel_->SetText(leftName_ + L" · "
                        + std::to_wstring(result_.leftLineCount) + L" 行");
                    leftMetaLabel_->SetToolTip(leftPath_);
                }
                if (!rightLoaded_)
                {
                    rightMetaLabel_->SetText(L"未选择文件");
                }
                else
                {
                    rightMetaLabel_->SetText(rightName_ + L" · "
                        + std::to_wstring(result_.rightLineCount) + L" 行");
                    rightMetaLabel_->SetToolTip(rightPath_);
                }
            }

            void SyncScroll(int source)
            {
                if (syncingScroll_ || !leftPane_ || !rightPane_)
                {
                    return;
                }
                DiffPane& from = source == 0 ? *leftPane_ : *rightPane_;
                DiffPane& to = source == 0 ? *rightPane_ : *leftPane_;
                syncingScroll_ = true;
                const int line = from.FirstVisibleLine();
                if (to.FirstVisibleLine() != line)
                {
                    to.SetFirstVisibleLine(line);
                }
                const int xOffset = from.XOffset();
                if (to.XOffset() != xOffset)
                {
                    to.SetXOffset(xOffset);
                }
                syncingScroll_ = false;
            }

            bool HandlePaneKey(int key)
            {
                if (key == VK_F7)
                {
                    const bool backward = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                    Navigate(backward ? -1 : 1);
                    return true;
                }
                if (key == VK_ESCAPE && dialog_)
                {
                    dialog_->RequestClose();
                    return true;
                }
                return false;
            }

            void Navigate(int delta)
            {
                const int total = static_cast<int>(rows_.size());
                if (total == 0)
                {
                    return;
                }
                int index = 0;
                if (currentHunk_ < 0)
                {
                    index = delta > 0 ? 0 : total - 1;
                }
                else
                {
                    index = (currentHunk_ + delta) % total;
                    if (index < 0)
                    {
                        index += total;
                    }
                }
                JumpToHunk(index, false);
            }

            void JumpToHunk(int index, bool fromList)
            {
                const int total = static_cast<int>(rows_.size());
                if (index < 0 || index >= total)
                {
                    return;
                }
                currentHunk_ = index;
                const DiffHunk& hunk = result_.hunks[static_cast<std::size_t>(index)];

                const int leftLineCount = leftPane_->GetLineCount();
                const int rightLineCount = rightPane_->GetLineCount();
                const int leftTarget = hunk.leftLineCount > 0
                    ? hunk.leftStartLine
                    : std::min(hunk.leftStartLine, std::max(0, leftLineCount - 1));
                const int rightTarget = hunk.rightLineCount > 0
                    ? hunk.rightStartLine
                    : std::min(hunk.rightStartLine, std::max(0, rightLineCount - 1));
                const int margin = std::max(2, leftPane_->VisibleLineCount() / 2);
                leftPane_->SetFirstVisibleLine(std::max(0, leftTarget - margin));
                rightPane_->SetFirstVisibleLine(std::max(0, rightTarget - margin));
                leftPane_->ApplyCurrentHunk(hunk, true);
                rightPane_->ApplyCurrentHunk(hunk, false);

                if (!fromList)
                {
                    diffList_->SetSelectedIndex(index);
                }
                UpdateStats();
                leftPane_->Focus();
            }

            void ShowError(const std::wstring& message)
            {
                CalmMessageOptions options;
                options.title = L"文档对比";
                options.content = message;
                options.kind = MessageKind::Error;
                options.buttons = ZufyUI::FastButton::OK;
                ShowCalmMessageBox(*dialog_, options);
            }

            std::shared_ptr<DiffWindowFrame> dialog_;
            EditorPalette palette_;
            std::unique_ptr<DiffPane> leftPane_;
            std::unique_ptr<DiffPane> rightPane_;
            std::shared_ptr<ZufyUI::Card> listCard_;
            std::shared_ptr<ZufyUI::ListView> diffList_;
            std::shared_ptr<ZufyUI::Label> leftPathLabel_;
            std::shared_ptr<ZufyUI::Label> rightPathLabel_;
            std::shared_ptr<ZufyUI::Label> leftMetaLabel_;
            std::shared_ptr<ZufyUI::Label> rightMetaLabel_;
            std::shared_ptr<ZufyUI::Label> statsLabel_;
            std::shared_ptr<ZufyUI::Label> listCountLabel_;
            std::shared_ptr<ZufyUI::Label> currentLabel_;
            std::shared_ptr<ZufyUI::Button> reloadButton_;
            std::shared_ptr<ZufyUI::Button> swapButton_;
            std::shared_ptr<ZufyUI::Button> prevButton_;
            std::shared_ptr<ZufyUI::Button> nextButton_;

            std::wstring leftPath_;
            std::wstring rightPath_;
            std::wstring leftName_;
            std::wstring rightName_;
            std::string leftText_;
            std::string rightText_;
            bool leftLoaded_ = false;
            bool rightLoaded_ = false;
            bool syncingScroll_ = false;
            bool suppressCompare_ = false;

            DiffResult result_;
            std::vector<DiffRow> rows_;
            std::shared_ptr<const std::vector<DiffRow>> rowsSnapshot_;
            std::vector<std::string> leftLines_;
            std::vector<std::string> rightLines_;
            int currentHunk_ = -1;
        };

        std::shared_ptr<DiffWindowFrame> CreateDiffWindow(ZufyUI::Window& owner)
        {
            auto dialog = std::make_shared<DiffWindowFrame>();
            dialog->SetOwner(&owner);

            int width = 1320;
            int height = 840;
            MONITORINFO monitorInfo{};
            monitorInfo.cbSize = sizeof(monitorInfo);
            const HMONITOR monitor = MonitorFromWindow(owner.GetHwnd(), MONITOR_DEFAULTTONEAREST);
            if (GetMonitorInfoW(monitor, &monitorInfo))
            {
                const int dpi = static_cast<int>(GetDpiForWindow(owner.GetHwnd()));
                const int safeDpi = dpi > 0 ? dpi : 96;
                const int workWidth = MulDiv(
                    static_cast<int>(monitorInfo.rcWork.right - monitorInfo.rcWork.left),
                    96, safeDpi);
                const int workHeight = MulDiv(
                    static_cast<int>(monitorInfo.rcWork.bottom - monitorInfo.rcWork.top),
                    96, safeDpi);
                width = std::min(width, std::max(760, workWidth - 60));
                height = std::min(height, std::max(520, workHeight - 60));
            }

            if (!dialog->Create(width, height, L"文档对比"))
            {
                return nullptr;
            }
            dialog->SetResizable(true);
            dialog->SetMinSize(std::min(900, width), std::min(600, height));
            dialog->SetPlacement(ZufyUI::Window::Placement::CenterOwner);
            dialog->SetCloseOnEscape(true);

            const UiPalette& palette = GetUiPalette();
            dialog->SetBackdrop(ZufyUI::Backdrop::None, 0xFF000000u | palette.backgroundValue);
            const bool motion = UiMotionEnabled();
            dialog->SetTransitionDurations(motion ? 150 : 0, motion ? 95 : 0);

            auto titleBar = std::make_shared<ZufyUI::DefaultTitleBar>();
            titleBar->SetBackgroundColor(palette.surface);
            titleBar->SetTitleColor(palette.text);
            dialog->SetCustomTitleBar(titleBar);

            dialog->SetBorderColor(ToColorRef(palette.border));
            if (HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101)))
            {
                dialog->SetIcon(icon, icon);
            }
            return dialog;
        }
    }

    void ShowDiffWindowDialog(ZufyUI::Window& owner, const EditorPalette& palette,
        const std::wstring& initialLeftPath, const std::wstring& initialRightPath)
    {
        if (g_diffWindowHwnd != nullptr && IsWindow(g_diffWindowHwnd))
        {
            SetForegroundWindow(g_diffWindowHwnd);
            return;
        }

        std::shared_ptr<DiffWindowFrame> dialog = CreateDiffWindow(owner);
        if (!dialog)
        {
            return;
        }

        DiffWindowController controller(dialog, palette);
        if (!controller.BuildUi())
        {
            return;
        }
        dialog->sizeHandler = [&controller]() { controller.OnWindowSize(); };
        controller.OnWindowSize();

        g_diffWindowHwnd = dialog->GetHwnd();
        controller.LoadInitialFiles(initialLeftPath, initialRightPath);
        dialog->Show();
        dialog->RunModal(&owner, false);
        g_diffWindowHwnd = nullptr;
    }
}
