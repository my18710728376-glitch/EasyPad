#include "AppUi.h"

namespace easypad
{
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

        if (document->countedSnapshot.lock() != document->snapshot)
        {
            document->wordCount = text::countWords(document->Text());
            document->countedSnapshot = document->snapshot;
        }
        const std::size_t words = document->wordCount;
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

        if (visible) SetSearchResultsVisible(false);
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
        if (editor_)
        {
            document->caret = editor_->GetCursorPosition();
            editor_->ArmContentTimer(90);
            if (document->language == TextLanguage::JSON || document->language == TextLanguage::YAML)
                editor_->ArmValidationTimer(340);
            // Continuous typing resets the content debounce, never the save deadline.
            if (!pendingSessionFlush_)
            {
                pendingSessionFlush_ = true;
                const auto elapsed = std::chrono::steady_clock::now() - lastSessionSave_;
                const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::seconds(2) - elapsed).count();
                editor_->ArmSessionTimer(static_cast<int>(std::clamp<long long>(remaining, 100, 2000)));
            }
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

        document->snapshot = editor_->TextSnapshot();
        document->caret = editor_->GetCursorPosition();
        // 内容稳定后按保存基线校正脏状态：撤销回原样 / 写回相同文本时不再误标为已修改；
        // 内容与基线一致但编码或换行已切换时仍视为未保存。
        const bool wasDirty = document->dirty;
        if (document->hasSavedText)
        {
            document->dirty = !text::sameTextIgnoringEol(document->Text(), *document->savedText)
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

        document->snapshot = editor_->TextSnapshot();
        const ValidationResult result = document->language == TextLanguage::JSON
            ? validateJson(document->Text())
            : validateYaml(document->Text());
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

        const auto originalSnapshot = editor_->TextSnapshot();
        const auto& original = *originalSnapshot;
        const FormatResult result = document->language == TextLanguage::JSON
            ? formatJson(original)
            : formatYaml(original);

        if (!result.ok)
        {
            document->snapshot = editor_->TextSnapshot();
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
        document->snapshot = editor_->TextSnapshot();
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

}
