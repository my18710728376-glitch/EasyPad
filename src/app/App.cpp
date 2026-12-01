#include "App.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Scintilla.h"

#include "core/DocumentIO.h"
#include "core/JsonService.h"
#include "core/MarkdownPreview.h"
#include "core/TextUtils.h"
#include "core/YamlService.h"

#undef min
#undef max

namespace notepad
{
    namespace
    {
        const wchar_t* kAppTitle = L"Notepad Studio";
        constexpr int kAppIconResourceId = 101;

        ZufyUI::FontSpec MakeFont(float size, bool bold = false, bool italic = false,
            const wchar_t* family = L"Segoe UI")
        {
            ZufyUI::FontSpec font;
            font.familyName = family;
            font.size = size;
            font.weight = bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
            font.style = italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
            return font;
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

        COLORREF ToColorRef(const ZufyUI::Color& color)
        {
            return RGB(
                static_cast<int>(std::lround(color.r * 255.0f)),
                static_cast<int>(std::lround(color.g * 255.0f)),
                static_cast<int>(std::lround(color.b * 255.0f)));
        }

        /** @brief 依据编辑器配色生成配套的界面主题，保证外壳与编辑区色调一致。 */
        ZufyUI::Theme BuildChromeTheme(EditorThemeId themeId)
        {
            if (themeId == EditorThemeId::LIGHT)
            {
                return ZufyUI::Theme::Light();
            }
            if (themeId == EditorThemeId::DARK)
            {
                return ZufyUI::Theme::Dark();
            }

            const EditorPalette& palette = GetEditorPalette(themeId);
            ZufyUI::Theme theme = palette.isDark ? ZufyUI::Theme::Dark() : ZufyUI::Theme::Light();
            theme.isDark = palette.isDark;
            theme.name = GetEditorThemeName(themeId);

            const int background = palette.background;
            const int foreground = palette.foreground;
            const int toward = palette.isDark ? 0xFFFFFF : 0x000000;
            const int surfaceAlt = MixRgb(background, toward, palette.isDark ? 0.09f : 0.045f);
            const int surfaceRaised = MixRgb(background, toward, palette.isDark ? 0.055f : 0.02f);
            const int controlHover = MixRgb(background, toward, palette.isDark ? 0.15f : 0.08f);
            const int controlPressed = MixRgb(background, toward, palette.isDark ? 0.22f : 0.13f);
            const int accent = palette.link;

            theme.Set(ZufyUI::ThemeRole::Text, FromRgb(foreground));
            theme.Set(ZufyUI::ThemeRole::TextSecondary, FromRgb(MixRgb(foreground, background, 0.35f)));
            theme.Set(ZufyUI::ThemeRole::TextDisabled, FromRgb(MixRgb(foreground, background, 0.55f)));
            theme.Set(ZufyUI::ThemeRole::TextOnAccent, ZufyUI::Color::FromArgb(255, 255, 255, 255));
            theme.Set(ZufyUI::ThemeRole::Surface, FromRgb(background));
            theme.Set(ZufyUI::ThemeRole::SurfaceAlt, FromRgb(surfaceAlt));
            theme.Set(ZufyUI::ThemeRole::SurfaceRaised, FromRgb(surfaceRaised));
            theme.Set(ZufyUI::ThemeRole::Backdrop, FromRgb(background));
            theme.Set(ZufyUI::ThemeRole::Control, FromRgb(surfaceAlt));
            theme.Set(ZufyUI::ThemeRole::ControlHover, FromRgb(controlHover));
            theme.Set(ZufyUI::ThemeRole::ControlPressed, FromRgb(controlPressed));
            theme.Set(ZufyUI::ThemeRole::ControlDisabled, FromRgb(MixRgb(background, toward, 0.025f)));
            theme.Set(ZufyUI::ThemeRole::Accent, FromRgb(accent));
            theme.Set(ZufyUI::ThemeRole::AccentHover, FromRgb(MixRgb(accent, 0xFFFFFF, 0.14f)));
            theme.Set(ZufyUI::ThemeRole::AccentPressed, FromRgb(MixRgb(accent, 0x000000, 0.14f)));
            theme.Set(ZufyUI::ThemeRole::Border, FromRgb(MixRgb(background, foreground, palette.isDark ? 0.30f : 0.32f)));
            theme.Set(ZufyUI::ThemeRole::Divider, FromRgb(MixRgb(background, foreground, palette.isDark ? 0.17f : 0.18f)));
            theme.Set(ZufyUI::ThemeRole::FocusRing, FromRgb(accent));
            theme.Set(ZufyUI::ThemeRole::Selection, FromRgb(palette.selection));
            theme.Set(ZufyUI::ThemeRole::ScrollTrack,
                WithAlpha(FromRgb(MixRgb(background, foreground, 0.18f)), 0.35f));
            theme.Set(ZufyUI::ThemeRole::ScrollThumb,
                WithAlpha(FromRgb(MixRgb(background, foreground, 0.42f)), 0.75f));
            theme.Set(ZufyUI::ThemeRole::ScrollThumbHover,
                WithAlpha(FromRgb(MixRgb(background, foreground, 0.62f)), 0.95f));
            theme.Set(ZufyUI::ThemeRole::Info, FromRgb(accent));
            return theme;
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

        std::wstring LanguageExtensionWide(TextLanguage language)
        {
            return Utf8ToWide(text::languageExtension(language));
        }

        std::vector<ZufyUI::FileFilter> BuildFilters(TextLanguage language, bool forSave)
        {
            std::vector<ZufyUI::FileFilter> filters;

            ZufyUI::FileFilter textFilter;
            textFilter.label = L"文本文件";
            textFilter.patterns = { L"*.txt", L"*.log", L"*.csv", L"*.ini", L"*.conf",
                L"*.xml", L"*.html", L"*.css", L"*.js", L"*.ts", L"*.py", L"*.cpp", L"*.h" };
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

        int DisplayUnits(wchar_t ch)
        {
            if (ch == L'\t')
            {
                return 4;
            }
            if ((ch >= 0x1100 && ch <= 0x115F) || (ch >= 0x2E80 && ch <= 0xA4CF)
                || (ch >= 0xAC00 && ch <= 0xD7A3) || (ch >= 0xF900 && ch <= 0xFAFF)
                || (ch >= 0xFE30 && ch <= 0xFE4F) || (ch >= 0xFF00 && ch <= 0xFF60)
                || (ch >= 0xFFE0 && ch <= 0xFFE6))
            {
                return 2;
            }
            return 1;
        }

        bool StartsWithListMarker(const std::wstring& text)
        {
            std::size_t index = 0;
            while (index < text.size() && (text[index] == L' ' || text[index] == L'\t'))
            {
                ++index;
            }
            if (index >= text.size())
            {
                return false;
            }
            const wchar_t first = text[index];
            if (first == L'\u258E' || first == L'\u2022' || first == L'\u2610'
                || first == L'\u2611')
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

        std::vector<std::vector<ZufyUI::TextRun>> WrapPreviewRuns(
            const std::vector<ZufyUI::TextRun>& runs, float availableWidth)
        {
            std::vector<std::vector<ZufyUI::TextRun>> lines;
            if (runs.empty())
            {
                return lines;
            }

            float fontSize = 15.0f;
            for (const ZufyUI::TextRun& run : runs)
            {
                fontSize = std::max(fontSize, run.font.size);
            }
            const double unitWidth = std::max(6.0, static_cast<double>(fontSize) * 0.5);
            const double maxUnits = std::max(24.0, static_cast<double>(availableWidth) / unitWidth);

            const bool indentContinuation = StartsWithListMarker(runs.front().text);
            const ZufyUI::FontSpec prefixFont = runs.front().font;
            const ZufyUI::Color prefixColor = runs.front().color;

            std::vector<ZufyUI::TextRun> currentLine;
            double usedUnits = 0.0;

            auto appendRun = [&currentLine](const ZufyUI::TextRun& templateRun, const std::wstring& text)
            {
                if (text.empty())
                {
                    return;
                }
                ZufyUI::TextRun run = templateRun;
                run.text = text;
                currentLine.push_back(std::move(run));
            };

            auto finishLine = [&]()
            {
                if (!currentLine.empty())
                {
                    lines.push_back(currentLine);
                    currentLine.clear();
                }
                usedUnits = 0.0;
            };

            auto startContinuation = [&]()
            {
                if (indentContinuation)
                {
                    ZufyUI::TextRun prefix;
                    prefix.text = L"  ";
                    prefix.font = prefixFont;
                    prefix.color = prefixColor;
                    currentLine.push_back(std::move(prefix));
                    usedUnits = 2.0;
                }
            };

            for (const ZufyUI::TextRun& run : runs)
            {
                std::wstring segment;
                for (wchar_t ch : run.text)
                {
                    const int units = DisplayUnits(ch);
                    if (!currentLine.empty() && usedUnits + units > maxUnits)
                    {
                        appendRun(run, segment);
                        segment.clear();
                        finishLine();
                        startContinuation();
                    }
                    segment.push_back(ch);
                    usedUnits += units;
                }
                appendRun(run, segment);
            }

            if (!currentLine.empty())
            {
                lines.push_back(std::move(currentLine));
            }
            return lines;
        }
    }

    App::App() = default;

    App::~App()
    {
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

    int App::Run(const std::wstring& startupFile)
    {
        if (!CreateWindowAndUi())
        {
            return 1;
        }

        if (!startupFile.empty())
        {
            OpenPath(startupFile);
        }

        window_.Show();
        window_.Run();
        editor_.reset();
        return 0;
    }

    bool App::CreateWindowAndUi()
    {
        RECT workArea{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        const int workWidth = workArea.right > workArea.left ? workArea.right - workArea.left : 1360;
        const int workHeight = workArea.bottom > workArea.top ? workArea.bottom - workArea.top : 820;
        const int initialWidth = std::max(900, std::min(1800, workWidth - 60));
        const int initialHeight = std::max(600, std::min(1040, workHeight - 60));

        if (!window_.Create(initialWidth, initialHeight, kAppTitle))
        {
            return false;
        }

        window_.SetMinSize(900, 600);

        titleBar_ = std::make_shared<ZufyUI::DefaultTitleBar>();
        viewModeToggle_ = std::make_shared<ViewModeToggle>();
        titleBar_->AddCustomButton(viewModeToggle_);
        viewModeToggle_->SetButtonWidth(96.0f);
        viewModeToggle_->Connect(viewModeToggle_->Clicked, [this]() { ToggleEditorPreview(); });
        window_.SetCustomTitleBar(titleBar_);

        ZufyUI::ThemeManager::SetAppTheme(BuildChromeTheme(editorTheme_));
        window_.SetBorderColor(ToColorRef(
            ZufyUI::ThemeManager::AppTheme().Get(ZufyUI::ThemeRole::Border)));
        ApplyWindowBackdrop();
        window_.BackdropUnsupported.connect([this]()
        {
            const ZufyUI::Color color = ZufyUI::ThemeManager::AppTheme()
                .Get(ZufyUI::ThemeRole::Backdrop);
            const DWORD tint = 0xFF000000u
                | (static_cast<DWORD>(std::lround(color.r * 255.0f)) << 16)
                | (static_cast<DWORD>(std::lround(color.g * 255.0f)) << 8)
                | static_cast<DWORD>(std::lround(color.b * 255.0f));
            window_.SetBackdrop(ZufyUI::Backdrop::None, tint);
        });
        window_.Closing.connect([this](bool* cancel)
        {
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
        callbacks.onSelectionChanged = [this]() { UpdateCursorStatus(); };
        callbacks.onContentTimer = [this]() { OnContentTimer(); };
        callbacks.onValidationTimer = [this]() { OnValidationTimer(); };
        callbacks.onShortcut = [this](int key, int modifiers) { return OnEditorShortcut(key, modifiers); };

        editor_ = std::make_unique<EditorHost>(window_, std::move(callbacks));
        if (!editor_->IsValid())
        {
            ShowMessage(L"启动失败", L"Scintilla 编辑控件创建失败。", ZufyUI::MessageBox::Icon::Error);
            return false;
        }
        editor_->SetWrap(wrap_);
        editor_->ApplyTheme(editorTheme_);
        editor_->SetWhitespaceVisible(showWhitespace_);

        BuildWorkspace();
        BuildProblemsPanel();
        BuildStatusBar();

        ApplyWindowIcon();

        AddWelcomeDocument();
        UpdateToolbarVisibility();
        UpdateStatus();
        UpdateWindowTitle();
        return true;
    }

    void App::BuildMenuBar()
    {
        menuBar_ = std::make_shared<ZufyUI::MenuBar>();

        auto fileMenu = std::make_shared<ZufyUI::Menu>();
        fileMenu->AddItem(L"新建文本          Ctrl+N", [this]() { NewDocument(TextLanguage::PLAIN_TEXT); });
        fileMenu->AddItem(L"新建 Markdown     Ctrl+Shift+N", [this]() { NewDocument(TextLanguage::MARKDOWN); });
        fileMenu->AddSeparator();
        fileMenu->AddItem(L"打开…             Ctrl+O", [this]() { OpenFilesDialog(); });
        fileMenu->AddItem(L"保存              Ctrl+S", [this]() { SaveActiveDocument(false); });
        fileMenu->AddItem(L"另存为…           Ctrl+Shift+S", [this]() { SaveActiveDocument(true); });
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
        menuBar_->AddMenu(L"编辑(E)", editMenu);

        auto formatMenu = std::make_shared<ZufyUI::Menu>();
        formatMenu->AddItem(L"格式化 JSON / YAML    Ctrl+Shift+F", [this]() { FormatActiveDocument(); });
        formatMenu->AddItem(L"校验 JSON / YAML      Ctrl+Shift+K",
            [this]() { ValidateData(true, true, true); });
        formatMenu->AddSeparator();
        {
            auto listMenu = std::make_shared<ZufyUI::Menu>();
            listMenu->AddItem(L"有序列表", [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::ORDERED); });
            listMenu->AddItem(L"无序列表", [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::BULLET); });
            listMenu->AddItem(L"任务列表", [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::TASK); });
            listMenu->AddSeparator();
            listMenu->AddItem(L"增加缩进", [this]() { if (editor_) editor_->IndentSelection(true); });
            listMenu->AddItem(L"减少缩进", [this]() { if (editor_) editor_->IndentSelection(false); });
            formatMenu->AddSubmenu(L"Markdown 列表", listMenu);
        }
        {
            auto viewMenu = std::make_shared<ZufyUI::Menu>();
            viewMenu->AddItem(L"编辑模式", [this]() { SetViewMode(0); });
            viewMenu->AddItem(L"分屏预览", [this]() { SetViewMode(1); });
            viewMenu->AddItem(L"仅预览", [this]() { SetViewMode(2); });
            formatMenu->AddSubmenu(L"Markdown 视图", viewMenu);
        }
        menuBar_->AddMenu(L"格式(O)", formatMenu);

        auto viewMenu = std::make_shared<ZufyUI::Menu>();
        viewMenu->AddCheckItemCb(L"自动换行          Alt+Z", wrap_, [this](bool on)
        {
            wrap_ = on;
            if (editor_)
            {
                editor_->SetWrap(wrap_);
            }
        });
        viewMenu->AddCheckItemCb(L"显示空格与 Tab 标记", showWhitespace_, [this](bool on)
        {
            SetWhitespaceVisible(on);
        });
        viewMenu->AddItem(L"显示/隐藏问题面板", [this]() { ToggleProblems(); });
        menuBar_->AddMenu(L"视图(V)", viewMenu);

        auto settingsMenu = std::make_shared<ZufyUI::Menu>();
        auto themeMenu = std::make_shared<ZufyUI::Menu>();
        for (EditorThemeId themeId : GetEditorThemeIds())
        {
            themeMenu->AddCheckItemImpl(GetEditorThemeName(themeId), themeId == editorTheme_,
                [this, themeId](bool on)
                {
                    if (on)
                    {
                        ApplyEditorTheme(themeId);
                    }
                },
                static_cast<int>(themeId), true);
        }
        ZufyUI::Menu* themeMenuRaw = themeMenu.get();
        themeMenu->onOpening = [this, themeMenuRaw](ZufyUI::Menu&)
        {
            if (themeMenuRaw == nullptr)
            {
                return;
            }
            for (const std::shared_ptr<ZufyUI::MenuItem>& item : themeMenuRaw->items)
            {
                if (item && item->radio)
                {
                    item->checked = item->id == static_cast<int>(editorTheme_);
                }
            }
        };
        settingsMenu->AddSubmenu(L"编辑器主题", themeMenu);
        menuBar_->AddMenu(L"设置(S)", settingsMenu);

        auto helpMenu = std::make_shared<ZufyUI::Menu>();
        helpMenu->AddItem(L"关于 Notepad Studio", [this]() { ShowAbout(); });
        helpMenu->AddItem(L"快捷键说明", [this]()
        {
            ShowMessage(L"快捷键",
                L"Ctrl+N 新建文本    Ctrl+Shift+N 新建 Markdown\n"
                L"Ctrl+O 打开文件    Ctrl+S 保存    Ctrl+Shift+S 另存为\n"
                L"Ctrl+W 关闭标签    Ctrl+Tab 切换标签\n"
                L"Ctrl+Shift+F 格式化数据    Ctrl+Shift+K 校验数据\n"
                L"Ctrl+Shift+V 切换 Markdown 视图    Alt+Z 自动换行\n"
                L"Tab / Shift+Tab 缩进 / 反缩进    回车自动续写 Markdown 列表",
                ZufyUI::MessageBox::Icon::Info);
        });
        menuBar_->AddMenu(L"帮助(H)", helpMenu);

        window_.SetMenuBar(menuBar_);
    }

    void App::BuildToolbar()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color transparent = Transparent();
        const ZufyUI::Color iconColor = theme.Get(ZufyUI::ThemeRole::TextSecondary);

        toolbar_ = std::make_shared<ZufyUI::RowBox>();
        toolbar_->SetHeight(30.0f);
        toolbar_->SetSpacing(3.0f);
        toolbar_->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        auto toolbarCard = std::make_shared<ZufyUI::Card>();
        toolbarCard_ = toolbarCard;
        toolbarCard->SetHeight(44.0f);
        toolbarCard->SetMargin(ZufyUI::Thickness(12, 8, 12, 6));
        toolbarCard->SetPadding(6.0f);
        toolbarCard->SetCornerRadius(8.0f);
        toolbarCard->SetShadow(false);
        toolbarCard->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        toolbarCard->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        toolbarCard->SetContent(toolbar_);

        auto addSpacer = [this](float width)
        {
            auto spacer = std::make_shared<ZufyUI::Label>(L"");
            spacer->SetWidth(width);
            spacer->SetHeight(1.0f);
            toolbar_->AddChild(spacer);
        };

        auto makeIconButton = [this, transparent, theme](ZufyUI::Icon icon,
            const std::wstring& accessibleName, const std::wstring& tooltip, std::function<void()> action)
        {
            auto button = std::make_shared<ZufyUI::Button>(L"");
            button->SetWidth(32.0f);
            button->SetHeight(30.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(6.0f);
            button->SetIcon(icon, 16.0f);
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
            button->Connect(button->Clicked, [action = std::move(action)]() { action(); });
            toolbar_->AddChild(button);
            return button;
        };

        constexpr auto iconFormat = static_cast<ZufyUI::Icon>(0xE943);       // Code
        constexpr auto iconBulletList = static_cast<ZufyUI::Icon>(0xE8FD);   // BulletedList
        constexpr auto iconTaskList = static_cast<ZufyUI::Icon>(0xE9D5);     // Checklist

        auto makeTextIconButton = [this, transparent, theme](const std::wstring& text,
            const std::wstring& accessibleName, const std::wstring& tooltip, std::function<void()> action)
        {
            auto button = std::make_shared<ZufyUI::Button>(text);
            button->SetWidth(32.0f);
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
            button->Connect(button->Clicked, [action = std::move(action)]() { action(); });
            toolbar_->AddChild(button);
            return button;
        };

        newTextButton_ = makeIconButton(ZufyUI::Icon::File, L"新建文本",
            L"新建普通文本（Ctrl+N）", [this]() { NewDocument(TextLanguage::PLAIN_TEXT); });
        newMarkdownButton_ = makeIconButton(ZufyUI::Icon::Edit, L"新建 Markdown",
            L"新建 Markdown 文档（Ctrl+Shift+N）", [this]() { NewDocument(TextLanguage::MARKDOWN); });
        openButton_ = makeIconButton(ZufyUI::Icon::Open, L"打开",
            L"打开文本文件（Ctrl+O）", [this]() { OpenFilesDialog(); });
        saveButton_ = makeIconButton(ZufyUI::Icon::Save, L"保存",
            L"保存当前文档（Ctrl+S）", [this]() { SaveActiveDocument(false); });

        addSpacer(10.0f);
        undoButton_ = makeIconButton(ZufyUI::Icon::Undo, L"撤销",
            L"撤销（Ctrl+Z）", [this]() { if (editor_) editor_->Undo(); });
        redoButton_ = makeIconButton(ZufyUI::Icon::Redo, L"重做",
            L"重做（Ctrl+Y）", [this]() { if (editor_) editor_->Redo(); });
        addSpacer(10.0f);

        formatButton_ = makeIconButton(iconFormat, L"格式化",
            L"格式化 JSON / YAML（Ctrl+Shift+F）", [this]() { FormatActiveDocument(); });
        validateButton_ = makeIconButton(ZufyUI::Icon::Check, L"校验",
            L"校验 JSON / YAML（Ctrl+Shift+K）", [this]() { ValidateData(true, true, true); });
        problemsButton_ = makeIconButton(ZufyUI::Icon::Warning, L"问题",
            L"显示问题面板", [this]() { ToggleProblems(); });

        orderedButton_ = makeTextIconButton(L"1.", L"有序列表", L"切换有序列表",
            [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::ORDERED); });
        bulletButton_ = makeIconButton(iconBulletList, L"无序列表", L"切换无序列表",
            [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::BULLET); });
        taskButton_ = makeIconButton(iconTaskList, L"任务列表", L"切换任务列表",
            [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::TASK); });
        addSpacer(6.0f);
        indentButton_ = makeIconButton(ZufyUI::Icon::Forward, L"增加缩进", L"增加列表缩进",
            [this]() { if (editor_) editor_->IndentSelection(true); });
        outdentButton_ = makeIconButton(ZufyUI::Icon::Back, L"减少缩进", L"减少列表缩进",
            [this]() { if (editor_) editor_->IndentSelection(false); });

        root_->AddChild(toolbarCard);
    }

    void App::BuildTabStrip()
    {
        tabBar_ = std::make_shared<ZufyUI::RowBox>();
        tabBar_->SetSpacing(4.0f);
        tabBar_->SetHeight(30.0f);
        tabBar_->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        tabScroll_ = std::make_shared<ZufyUI::ScrollViewer>();
        tabScroll_->SetHeight(36.0f);
        tabScroll_->SetMargin(ZufyUI::Thickness(12, 0, 12, 6));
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
        workspace_->SetSpacing(8.0f);
        workspace_->SetMargin(ZufyUI::Thickness(12, 0, 12, 8));
        workspace_->SetFillHeight(true);
        workspace_->SetVerticalStretchWeight(1.0f);

        editorPane_ = std::make_shared<ZufyUI::Card>();
        editorPane_->SetPadding(0.0f);
        editorPane_->SetCornerRadius(0.0f);
        editorPane_->SetShadow(false);
        editorPane_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        editorPane_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        editorPane_->SetFillWidth(true);
        editorPane_->SetFillHeight(true);
        editorPane_->SetHorizontalStretchWeight(1.0f);
        editor_->GetView()->SetFillWidth(true);
        editor_->GetView()->SetFillHeight(true);
        editorPane_->SetContent(editor_->GetView());
        workspace_->AddChild(editorPane_);

        previewCard_ = std::make_shared<ZufyUI::Card>();
        previewCard_->SetFillWidth(true);
        previewCard_->SetFillHeight(true);
        previewCard_->SetHorizontalStretchWeight(1.45f);
        previewCard_->SetPadding(10.0f);
        previewCard_->SetCornerRadius(10.0f);
        previewCard_->SetShadow(false);
        previewCard_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::SurfaceRaised));
        previewCard_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));

        auto previewColumn = std::make_shared<ZufyUI::ColumnBox>();
        previewColumn->SetSpacing(6.0f);

        auto headerRow = std::make_shared<ZufyUI::RowBox>();
        headerRow->SetHeight(24.0f);
        headerRow->SetSpacing(8.0f);
        headerRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        previewTitle_ = std::make_shared<ZufyUI::Label>(L"Markdown 预览");
        previewTitle_->SetFont(MakeFont(12.5f, true));
        previewTitle_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        previewTitle_->SetFillWidth(true);
        headerRow->AddChild(previewTitle_);
        auto liveLabel = std::make_shared<ZufyUI::Label>(L"实时同步");
        liveLabel->SetFont(MakeFont(11.0f));
        liveLabel->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
        previewLiveLabel_ = liveLabel;
        headerRow->AddChild(liveLabel);
        previewColumn->AddChild(headerRow);

        previewEdit_ = std::make_shared<ZufyUI::TextEdit>();
        previewEdit_->SetBaseFont(MakeFont(15.0f));
        previewEdit_->SetWrapMode(ZufyUI::TextEdit::WrapMode::WidgetWidth);
        previewEdit_->SetShowLineNumbers(false);
        previewEdit_->SetShowCurrentLine(false);
        previewEdit_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        previewEdit_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        previewEdit_->SetSelectionColor(theme.Get(ZufyUI::ThemeRole::Selection));
        previewEdit_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        previewEdit_->SetCornerRadius(6.0f);
        previewEdit_->SetFillWidth(true);
        previewEdit_->SetFillHeight(true);
        previewEdit_->SetVerticalStretchWeight(1.0f);
        previewColumn->AddChild(previewEdit_);

        previewCard_->SetContent(previewColumn);
        workspace_->AddChild(previewCard_);

        root_->AddChild(workspace_);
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

    void App::BuildStatusBar()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();

        statusBar_ = std::make_shared<ZufyUI::StatusBar>();
        statusCursorPanel_ = statusBar_->AddPanel(L"行 1, 列 1");
        statusSelectionPanel_ = statusBar_->AddPanel(L"选区 0");
        statusWordsPanel_ = statusBar_->AddPanel(L"字数 0");
        statusLanguagePanel_ = statusBar_->AddPanel(L"纯文本");
        statusEncodingPanel_ = statusBar_->AddPanel(L"UTF-8 · LF");
        statusIssuesPanel_ = statusBar_->AddPanel(L"无问题", true);
        statusBar_->SetFont(MakeFont(11.5f));
        statusBar_->SetColors(theme.Get(ZufyUI::ThemeRole::SurfaceAlt),
            theme.Get(ZufyUI::ThemeRole::Border),
            theme.Get(ZufyUI::ThemeRole::TextSecondary));
        window_.SetStatusBar(statusBar_);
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
            "# 欢迎使用 Notepad Studio\n"
            "\n"
            "一个基于 **ZufyUI + C++20 + Scintilla** 的现代文本编辑器。左侧编辑，右侧实时预览。\n"
            "\n"
            "## 快速开始\n"
            "\n"
            "- 使用工具栏新建普通文本或 Markdown 文档\n"
            "- `Ctrl+O` 打开文件，`Ctrl+S` 保存，`Ctrl+W` 关闭标签\n"
            "- JSON / YAML 文档支持格式化、语法高亮与错误定位\n"
            "\n"
            "## Markdown 列表\n"
            "\n"
            "1. 有序列表支持自动编号\n"
            "2. 在列表行按回车会继续编号\n"
            "   - 使用 Tab / Shift+Tab 调整层级\n"
            "- [x] 任务列表已完成项\n"
            "- [ ] 任务列表待办项\n"
            "\n"
            "## 数据格式示例\n"
            "\n"
            "```json\n"
            "{\n"
            "  \"name\": \"Notepad Studio\",\n"
            "  \"features\": [\"Markdown\", \"JSON\", \"YAML\"]\n"
            "}\n"
            "```\n"
            "\n"
            "| 功能 | 入口 |\n"
            "| --- | --- |\n"
            "| 格式化数据 | 工具栏「格式化」 |\n"
            "| 校验数据 | 工具栏「校验」 |\n"
            "\n"
            "> 提示：所有文档都在标签页中独立管理，关闭有未保存修改的标签时会提示保存。\n";
        welcome.dirty = false;

        documents_.push_back(std::move(welcome));
        ActivateDocument(static_cast<int>(documents_.size()) - 1, true);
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
        document.viewMode = language == TextLanguage::MARKDOWN ? 1 : 0;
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
        document.text = std::move(decoded.text);
        document.dirty = false;
        document.viewMode = document.language == TextLanguage::MARKDOWN ? 1 : 0;

        documents_.push_back(std::move(document));
        const int index = static_cast<int>(documents_.size()) - 1;
        ActivateDocument(index, true);

        const TextDocument* active = ActiveDocument();
        if (active != nullptr && (active->language == TextLanguage::JSON
            || active->language == TextLanguage::YAML))
        {
            ValidateData(false, false, false);
        }
        return true;
    }

    bool App::SaveActiveDocument(bool saveAs)
    {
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
            document.viewMode = newLanguage == TextLanguage::MARKDOWN ? 1 : 0;
            if (index == activeIndex_ && editor_)
            {
                editor_->SetLanguage(newLanguage);
                editor_->SetIssues(document.issues);
            }
        }

        document.path = newPath;
        document.name = FileNameOf(newPath);
        document.dirty = false;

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

    void App::RequestCloseDocument(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }

        const TextDocument& document = documents_[index];
        if (document.dirty)
        {
            const std::wstring content = L"是否保存对「" + document.name + L"」的修改？";
            const ZufyUI::FastButton result = ShowMessage(L"关闭文档", content,
                ZufyUI::MessageBox::Icon::Question,
                ZufyUI::FastButton::Yes | ZufyUI::FastButton::No | ZufyUI::FastButton::Cancel);
            if (ZufyUI::HasFlag(result, ZufyUI::FastButton::Cancel))
            {
                return;
            }
            if (ZufyUI::HasFlag(result, ZufyUI::FastButton::Yes))
            {
                if (!SaveDocument(index, false))
                {
                    return;
                }
            }
        }

        CloseDocument(index);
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
    }

    bool App::CanCloseApplication()
    {
        if (allowClose_)
        {
            return true;
        }

        bool hasDirty = false;
        for (const TextDocument& document : documents_)
        {
            if (document.dirty)
            {
                hasDirty = true;
                break;
            }
        }
        if (!hasDirty)
        {
            allowClose_ = true;
            return true;
        }

        const ZufyUI::FastButton result = ShowMessage(L"退出 Notepad Studio",
            L"有文档尚未保存，是否在退出前保存所有修改？",
            ZufyUI::MessageBox::Icon::Question,
            ZufyUI::FastButton::Yes | ZufyUI::FastButton::No | ZufyUI::FastButton::Cancel);
        if (ZufyUI::HasFlag(result, ZufyUI::FastButton::Cancel))
        {
            return false;
        }
        if (ZufyUI::HasFlag(result, ZufyUI::FastButton::No))
        {
            allowClose_ = true;
            return true;
        }

        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            if (documents_[i].dirty && !SaveDocument(i, false))
            {
                return false;
            }
        }
        allowClose_ = true;
        return true;
    }

    void App::ActivateDocument(int index, bool force)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }

        if (!force && index == activeIndex_)
        {
            if (editor_)
            {
                editor_->FocusEditor();
            }
            return;
        }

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

        activeIndex_ = index;
        TextDocument& document = documents_[index];

        if (editor_)
        {
            editor_->SetLanguage(document.language);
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

        RefreshTabStrip();
        UpdateToolbarVisibility();
        UpdateStatus();
        UpdateWindowTitle();
        ApplyViewMode();

        if (showProblems_)
        {
            UpdateProblemsPanel();
        }

        if (editor_ && !(document.language == TextLanguage::MARKDOWN && document.viewMode == 2))
        {
            editor_->FocusEditor();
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
        const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
        const ZufyUI::Color hover = theme.Get(ZufyUI::ThemeRole::ControlHover);
        const ZufyUI::Color pressed = theme.Get(ZufyUI::ThemeRole::ControlPressed);
        const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);

        tabBar_->ClearChildren();

        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            const TextDocument& document = documents_[i];
            const bool active = i == activeIndex_;

            auto item = std::make_shared<ZufyUI::RowBox>();
            item->SetSpacing(0.0f);
            item->SetHeight(30.0f);
            item->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

            std::wstring label = document.name;
            if (document.dirty)
            {
                label += L" \u25CF";
            }

            auto tabButton = std::make_shared<ZufyUI::Button>(label);
            tabButton->SetHeight(30.0f);
            tabButton->SetPadding(10.0f);
            tabButton->SetCornerRadius(6.0f);
            tabButton->SetFont(MakeFont(12.0f, active));
            tabButton->SetHorizontalStretchWeight(0.0f);
            tabButton->SetToolTip(document.path.empty() ? document.name : document.path);
            if (active)
            {
                tabButton->SetColors(WithAlpha(accent, 0.30f), WithAlpha(accent, 0.42f),
                    WithAlpha(accent, 0.52f));
                tabButton->SetTextColor(accent);
            }
            else
            {
                tabButton->SetColors(surface, hover, pressed);
                tabButton->SetTextColor(secondary);
            }
            tabButton->Connect(tabButton->Clicked, [this, i]() { ActivateDocument(i); });
            item->AddChild(tabButton);

            auto closeButton = std::make_shared<ZufyUI::Button>(L"\u00D7");
            closeButton->SetWidth(24.0f);
            closeButton->SetHeight(30.0f);
            closeButton->SetPadding(0.0f);
            closeButton->SetCornerRadius(6.0f);
            closeButton->SetFont(MakeFont(12.0f));
            closeButton->SetHorizontalStretchWeight(0.0f);
            closeButton->SetTextColor(secondary);
            closeButton->SetColors(Transparent(), WithAlpha(theme.Get(ZufyUI::ThemeRole::Danger), 0.16f),
                WithAlpha(theme.Get(ZufyUI::ThemeRole::Danger), 0.28f));
            closeButton->SetToolTip(L"关闭标签");
            closeButton->Connect(closeButton->Clicked, [this, i]() { RequestCloseDocument(i); });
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
        const bool isData = document != nullptr
            && (document->language == TextLanguage::JSON || document->language == TextLanguage::YAML);
        const bool isMarkdown = document != nullptr && document->language == TextLanguage::MARKDOWN;

        if (!formatButton_)
        {
            return;
        }

        formatButton_->SetVisible(isData);
        validateButton_->SetVisible(isData);
        problemsButton_->SetVisible(isData);
        orderedButton_->SetVisible(isMarkdown);
        bulletButton_->SetVisible(isMarkdown);
        taskButton_->SetVisible(isMarkdown);
        indentButton_->SetVisible(isMarkdown);
        outdentButton_->SetVisible(isMarkdown);
    }

    void App::UpdateStatus()
    {
        if (!statusBar_)
        {
            return;
        }

        const TextDocument* document = ActiveDocument();
        if (document == nullptr || !editor_)
        {
            statusBar_->SetPanelText(statusCursorPanel_, L"行 1, 列 1");
            statusBar_->SetPanelText(statusSelectionPanel_, L"选区 0");
            statusBar_->SetPanelText(statusWordsPanel_, L"字数 0");
            statusBar_->SetPanelText(statusLanguagePanel_, L"纯文本");
            statusBar_->SetPanelText(statusEncodingPanel_, L"UTF-8 · LF");
            statusBar_->SetPanelText(statusIssuesPanel_, L"无问题");
            return;
        }

        UpdateCursorStatus();

        const std::size_t words = text::countWords(document->text);
        statusBar_->SetPanelText(statusWordsPanel_, L"字数 " + std::to_wstring(words));
        statusBar_->SetPanelText(statusLanguagePanel_,
            Utf8ToWide(text::languageDisplayName(document->language)));

        std::wstring encoding = Utf8ToWide(encodingDisplayName(document->encoding));
        encoding += document->eol == EolStyle::CRLF ? L" · CRLF" : L" · LF";
        statusBar_->SetPanelText(statusEncodingPanel_, encoding);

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
        if (issuesText.empty())
        {
            issuesText = L"无问题";
        }
        statusBar_->SetPanelText(statusIssuesPanel_, issuesText);
    }

    void App::UpdateCursorStatus()
    {
        if (!statusBar_ || !editor_)
        {
            return;
        }
        statusBar_->SetPanelText(statusCursorPanel_,
            L"行 " + std::to_wstring(editor_->GetCursorLine())
            + L", 列 " + std::to_wstring(editor_->GetCursorColumn()));
        statusBar_->SetPanelText(statusSelectionPanel_,
            L"选区 " + std::to_wstring(editor_->GetSelectionCharCount()));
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

        const bool wasDirty = document->dirty;
        document->dirty = true;
        if (editor_)
        {
            document->caret = editor_->GetCursorPosition();
            editor_->ArmContentTimer(90);
        }
        if (!wasDirty)
        {
            RefreshTabStrip();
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
        UpdateStatus();

        if (document->language == TextLanguage::MARKDOWN)
        {
            BuildPreview();
        }
        else if (document->language == TextLanguage::JSON || document->language == TextLanguage::YAML)
        {
            editor_->ArmValidationTimer(250);
        }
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
                ShowMessage(L"格式化失败",
                    L"第 " + std::to_wstring(issue.start.line) + L" 行, 第 "
                    + std::to_wstring(issue.start.column) + L" 列\n" + Utf8ToWide(issue.message),
                    ZufyUI::MessageBox::Icon::Warning);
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
        document->viewMode = std::max(0, std::min(mode, 2));
        ApplyViewMode();
        UpdateToolbarVisibility();
    }

    void App::ApplyViewMode()
    {
        TextDocument* document = ActiveDocument();
        const bool isMarkdown = document != nullptr && document->language == TextLanguage::MARKDOWN;
        const int mode = isMarkdown ? document->viewMode : 0;

        if (editorPane_)
        {
            editorPane_->SetVisible(mode != 2);
        }
        if (editor_ && editor_->GetView())
        {
            editor_->GetView()->SetVisible(mode != 2);
        }
        if (previewCard_)
        {
            previewCard_->SetVisible(isMarkdown && mode != 0);
        }

        if (isMarkdown && mode != 0)
        {
            if (previewEdit_)
            {
                previewEdit_->SetScrollOffsetY(0.0f);
            }
            BuildPreview();
        }

        UpdateViewModeToggle();
    }

    void App::UpdateViewModeToggle()
    {
        if (!viewModeToggle_)
        {
            return;
        }

        const TextDocument* document = ActiveDocument();
        const bool isMarkdown = document != nullptr && document->language == TextLanguage::MARKDOWN;
        viewModeToggle_->SetAvailable(isMarkdown);
        viewModeToggle_->SetPreviewMode(isMarkdown && document->viewMode == 2);
    }

    void App::ToggleEditorPreview()
    {
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN)
        {
            return;
        }

        if (document->viewMode == 2)
        {
            SetViewMode(1);
        }
        else
        {
            SetViewMode(2);
        }
    }

    void App::ApplyEditorTheme(EditorThemeId themeId)
    {
        editorTheme_ = themeId;
        ZufyUI::ThemeManager::SetAppTheme(BuildChromeTheme(themeId));
        window_.SetBorderColor(ToColorRef(
            ZufyUI::ThemeManager::AppTheme().Get(ZufyUI::ThemeRole::Border)));
        ApplyWindowBackdrop();
        ApplyChromeColors();

        if (editor_)
        {
            editor_->ApplyTheme(themeId);
        }

        RefreshTabStrip();
        UpdateProblemsPanel();
        if (previewCard_ && previewCard_->IsVisible())
        {
            BuildPreview();
        }
        if (viewModeToggle_)
        {
            viewModeToggle_->RequestRepaint();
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

        if (toolbarCard_)
        {
            toolbarCard_->SetBackgroundColor(surface);
            toolbarCard_->SetBorderColor(border);
        }

        const std::shared_ptr<ZufyUI::Button> iconButtons[] = {
            newTextButton_, newMarkdownButton_, openButton_, saveButton_,
            undoButton_, redoButton_, formatButton_, validateButton_, problemsButton_,
            orderedButton_, bulletButton_, taskButton_, indentButton_, outdentButton_
        };
        for (const std::shared_ptr<ZufyUI::Button>& button : iconButtons)
        {
            if (!button)
            {
                continue;
            }
            button->SetIconColor(secondary);
            button->SetTextColor(secondary);
            button->SetColors(transparent, hover, pressed);
        }

        if (editorPane_)
        {
            editorPane_->SetBackgroundColor(surface);
            editorPane_->SetBorderColor(border);
        }
        if (previewCard_)
        {
            previewCard_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::SurfaceRaised));
            previewCard_->SetBorderColor(border);
        }
        if (previewTitle_)
        {
            previewTitle_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        }
        if (previewLiveLabel_)
        {
            previewLiveLabel_->SetTextColor(secondary);
        }
        if (previewEdit_)
        {
            previewEdit_->SetBackgroundColor(surface);
            previewEdit_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
            previewEdit_->SetSelectionColor(theme.Get(ZufyUI::ThemeRole::Selection));
            previewEdit_->SetBorderColor(border);
        }
        if (problemsCard_)
        {
            problemsCard_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::SurfaceRaised));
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
        if (statusBar_)
        {
            statusBar_->SetColors(theme.Get(ZufyUI::ThemeRole::SurfaceAlt),
                theme.Get(ZufyUI::ThemeRole::Divider), secondary);
        }
    }

    void App::ApplyWindowBackdrop()
    {
        if (editorTheme_ == EditorThemeId::LIGHT)
        {
            // 保留浅色主题原有的云母观感
            window_.SetBackdrop(ZufyUI::Backdrop::Mica, 0x00000000);
            return;
        }

        // 非默认主题使用与主题一致的纯色窗口底色，避免云母壁纸在深色主题下形成蓝色描边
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
        if (iconLarge_ != nullptr)
        {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(iconLarge_));
        }
        if (iconSmall_ != nullptr)
        {
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(iconSmall_));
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

    void App::BuildPreview()
    {
        if (!previewEdit_ || !previewCard_ || !previewCard_->IsVisible())
        {
            return;
        }

        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN)
        {
            return;
        }
        if (editor_)
        {
            document->text = editor_->GetText();
        }

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color textColor = theme.Get(ZufyUI::ThemeRole::Text);
        const ZufyUI::Color secondaryColor = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const ZufyUI::Color accentColor = theme.Get(ZufyUI::ThemeRole::Accent);
        const ZufyUI::Color codeColor = theme.isDark
            ? ZufyUI::Color::FromArgb(255, 206, 145, 120)
            : ZufyUI::Color::FromArgb(255, 130, 80, 223);

        const ZufyUI::FontSpec bodyFont = MakeFont(15.0f);
        const ZufyUI::FontSpec monoFont = MakeFont(14.0f, false, false, L"Consolas");

        const PreviewDocument model = buildMarkdownPreview(document->text);
        std::vector<std::vector<ZufyUI::TextRun>> lines;
        lines.reserve(model.lines.size());

        for (const PreviewLine& line : model.lines)
        {
            ZufyUI::FontSpec lineFont = bodyFont;
            ZufyUI::Color lineColor = textColor;
            bool lineBold = false;
            bool lineItalic = false;

            switch (line.style)
            {
            case PreviewLineStyle::HEADING_1:
                lineFont.size = 28.0f;
                lineBold = true;
                lineColor = accentColor;
                break;
            case PreviewLineStyle::HEADING_2:
                lineFont.size = 23.0f;
                lineBold = true;
                lineColor = accentColor;
                break;
            case PreviewLineStyle::HEADING_3:
                lineFont.size = 19.0f;
                lineBold = true;
                lineColor = accentColor;
                break;
            case PreviewLineStyle::HEADING_4:
                lineFont.size = 17.0f;
                lineBold = true;
                lineColor = accentColor;
                break;
            case PreviewLineStyle::HEADING_5:
            case PreviewLineStyle::HEADING_6:
                lineFont.size = 15.5f;
                lineBold = true;
                lineColor = accentColor;
                break;
            case PreviewLineStyle::QUOTE:
                lineColor = secondaryColor;
                lineItalic = true;
                break;
            case PreviewLineStyle::CODE:
                lineFont = monoFont;
                lineColor = codeColor;
                break;
            case PreviewLineStyle::TABLE:
                lineFont = MakeFont(13.0f, false, false, L"Consolas");
                break;
            case PreviewLineStyle::TABLE_HEADER:
                lineFont = MakeFont(13.0f, true, false, L"Consolas");
                break;
            case PreviewLineStyle::HORIZONTAL_RULE:
                lineColor = secondaryColor;
                break;
            case PreviewLineStyle::BLANK:
            case PreviewLineStyle::PARAGRAPH:
            case PreviewLineStyle::LIST_ITEM:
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
                    font = monoFont;
                    color = codeColor;
                }
                if (run.style.link)
                {
                    color = accentColor;
                    underline = true;
                }
                if (run.style.strikethrough)
                {
                    color = secondaryColor;
                    underline = true;
                }
                if (run.style.marker)
                {
                    color = secondaryColor;
                }

                ZufyUI::TextRun textRun;
                textRun.text = run.text;
                textRun.font = font;
                textRun.color = color;
                textRun.underline = underline;
                runs.push_back(std::move(textRun));
            }

            if (runs.empty())
            {
                ZufyUI::TextRun blankRun;
                blankRun.text = L" ";
                blankRun.font = lineFont;
                blankRun.color = lineColor;
                runs.push_back(std::move(blankRun));
            }

            const float availableWidth = previewEdit_->GetWidth() > 100.0f
                ? previewEdit_->GetWidth() - 18.0f
                : 460.0f;
            std::vector<std::vector<ZufyUI::TextRun>> wrapped =
                WrapPreviewRuns(runs, availableWidth);
            for (std::vector<ZufyUI::TextRun>& wrappedLine : wrapped)
            {
                lines.push_back(std::move(wrappedLine));
            }
        }

        if (lines.empty())
        {
            std::vector<ZufyUI::TextRun> placeholder;
            ZufyUI::TextRun run;
            run.text = L"在左侧输入 Markdown，这里会实时显示预览。";
            run.font = bodyFont;
            run.color = secondaryColor;
            placeholder.push_back(std::move(run));
            lines.push_back(std::move(placeholder));
        }

        const float previousOffset = previewEdit_->GetScrollOffsetY();
        previewEdit_->SetBaseFont(bodyFont);
        previewEdit_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        previewEdit_->SetTextColor(textColor);
        previewEdit_->SetSelectionColor(theme.Get(ZufyUI::ThemeRole::Selection));
        previewEdit_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        previewEdit_->SetRichText(lines);
        previewEdit_->SetScrollOffsetY(previousOffset);

        if (previewTitle_)
        {
            previewTitle_->SetText(L"Markdown 预览  ·  " + document->name);
        }
    }

    void App::ToggleWrap()
    {
        wrap_ = !wrap_;
        if (editor_)
        {
            editor_->SetWrap(wrap_);
        }
    }

    bool App::OnEditorShortcut(int key, int modifiers)
    {
        const bool ctrl = (modifiers & SCMOD_CTRL) != 0;
        const bool shift = (modifiers & SCMOD_SHIFT) != 0;
        const bool alt = (modifiers & SCMOD_ALT) != 0;

        int keyCode = key;
        if (keyCode >= 'a' && keyCode <= 'z')
        {
            keyCode -= 'a' - 'A';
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
        if (ctrl && !alt && keyCode == 'W')
        {
            RequestCloseDocument(activeIndex_);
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
            if (document != nullptr && document->language == TextLanguage::MARKDOWN && editor_)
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
            if (document != nullptr && document->language == TextLanguage::MARKDOWN && editor_)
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
        ShowMessage(L"关于 Notepad Studio",
            L"Notepad Studio 1.0\n\n"
            L"前端界面：ZufyUI（Direct2D / DirectComposition）\n"
            L"编辑引擎：Scintilla + Lexilla\n"
            L"数据校验：nlohmann/json、yaml-cpp\n"
            L"Markdown：md4c\n\n"
            L"支持普通文本、Markdown 实时预览、JSON/YAML 格式化与精确错误定位。",
            ZufyUI::MessageBox::Icon::Info);
    }

    ZufyUI::FastButton App::ShowMessage(const std::wstring& title, const std::wstring& content,
        ZufyUI::MessageBox::Icon icon, ZufyUI::FastButton buttons)
    {
        ZufyUI::MessageBox messageBox(&window_, title, content, icon, buttons);
        return messageBox.GetResult();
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
