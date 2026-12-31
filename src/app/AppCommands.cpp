#include "AppUi.h"
#include "PreviewTextEdit.h"
#include "AppPreviewState.h"

namespace easypad
{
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
        options.bodyFontFamily = fonts::family(fonts::Role::UI);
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
            if (options.global && !advance && !query.empty() && editor_ && ActiveDocument())
            {
                ActiveDocument()->snapshot = editor_->TextSnapshot();
                if (!SearchCurrent(query, options) || searchTask_.valid())
                {
                    globalSearchQuery_ = query;
                    globalSearchOptions_ = options;
                    RefreshGlobalSearchResults();
                    if (searchTask_.valid()) return SearchHit{0, -1, {}};
                }
            }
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
                    document->snapshot = editor_->TextSnapshot();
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
                    std::size_t matches = 0;
                    auto updated = text::replaceAllMatches(document.Text(), needle, replacementText,
                        options.matchCase, options.wholeWord, options.useRegex, &matches);
                    if (!matches) continue;
                    document.snapshot = std::make_shared<const std::string>(std::move(updated));
                    total += static_cast<int>(matches);
                    document.dirty = true;
                    document.editedInSession = true;
                    document.issues.clear();
                }
            }

            TextDocument* document = ActiveDocument();
            if (document != nullptr && editor_)
            {
                document->snapshot = editor_->TextSnapshot();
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
            if (total > activeReplaced) SaveSession();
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
        ActiveDocument()->snapshot = editor_->TextSnapshot();
        const bool cached = options.global && !searchTask_.valid() && SearchCurrent(query, options)
            && searchRanges_.size() == documents_.size();
        std::vector<text::MatchRanges> scratch(cached ? 0 : documents_.size());
        auto& files = cached ? searchRanges_ : scratch;
        for (int i = 0; !cached && i < static_cast<int>(documents_.size()); ++i)
        {
            if (i != activeIndex_ && !options.global) continue;
            files[i] = text::findAllMatches(documents_[i].Text(), needle, options.matchCase,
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
        if (cached) previewMatches_ = files[activeIndex_];
        else previewMatches_ = std::move(files[activeIndex_]);
        UpdatePreviewSearch(true);
        return hit;
    }

    void App::UpdatePreviewSearch(bool reveal, int firstLine)
    {
        auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
        if (!preview) return;
        if (previewMatchDocument_ != activeIndex_ || previewMatches_.empty()
            || !previewCard_ || !previewCard_->IsVisible() || !ActiveDocument())
        {
            preview->SetSearchMarks({});
            return;
        }
        const auto sourceSnapshot = ActiveDocument()->snapshot;
        const auto& source = *sourceSnapshot;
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
        for (int line = firstLine; line < preview->LineCount(); ++line)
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
        preview->SetSearchMarks(std::move(marks), firstLine);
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
