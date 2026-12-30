#include "AppUi.h"

namespace easypad
{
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

}
