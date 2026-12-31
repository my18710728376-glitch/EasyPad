#include "AppUi.h"
#include "AppPreviewTypes.h"

namespace easypad
{
    void App::AddWelcomeDocument()
    {
        TextDocument welcome;
        welcome.name = L"欢迎使用.md";
        welcome.language = TextLanguage::MARKDOWN;
        welcome.encoding = TextEncoding::UTF8;
        welcome.eol = EolStyle::CRLF;
        welcome.viewMode = 1;
        welcome.snapshot = std::make_shared<const std::string>(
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
            "```\n");
        welcome.savedText = welcome.snapshot;
        welcome.hasSavedText = true;
        welcome.dirty = false;

        documents_.push_back(std::move(welcome));
        ActivateDocument(static_cast<int>(documents_.size()) - 1, true);
    }

    void App::SaveSession()
    {
        if (batchOpening_) return;
        // 活动文档以编辑器中的实时内容为准，确保未保存修改也被完整记录。
        if (editor_ && activeIndex_ >= 0 && activeIndex_ < static_cast<int>(documents_.size()))
        {
            documents_[activeIndex_].snapshot = editor_->TextSnapshot();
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
            saved.snapshot = document.snapshot;
            saved.caret = document.caret;
            saved.dirty = document.dirty;
            saved.tabColor = document.tabColor;
            if (document.path.empty() && document.hasSavedText)
            {
                // 未命名文档无法从磁盘重建基线：持久化初始内容基线，重启后按真实差异判断未保存修改。
                saved.baseline = document.savedText;
                saved.hasSavedText = true;
            }
            state.documents.push_back(std::move(saved));
        }

        sessionWriter_.Submit(std::move(state));
        if (!backupTimer_ && saveState_)
        {
            backupTimer_ = window_.CreateTimer(0);
            if (backupTimer_) backupTimer_->Tick.connect([this]() {
                auto result = sessionWriter_.LastResult();
                if (!result) return;
                backupTimer_->Stop();
                if (!*result) ShowStatusFeedback(L"会话备份失败", true);
                else if (ActiveDocument() && ActiveDocument()->dirty && !pendingSessionFlush_)
                    saveState_->SetText(L"● 未保存 · 已备份");
            });
        }
        if (backupTimer_) backupTimer_->Start(400);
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
        for (SessionDocumentState& saved : state.documents)
        {
            TextDocument document;
            document.path = saved.path;
            document.name = saved.name;
            document.language = saved.language;
            document.encoding = saved.encoding;
            document.eol = saved.eol;
            document.savedEncoding = document.encoding;
            document.savedEol = document.eol;
            document.snapshot = std::make_shared<const std::string>(std::move(saved.text));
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
                    document.savedText = decoded.text == document.Text() ? document.snapshot
                        : std::make_shared<const std::string>(std::move(decoded.text));
                    document.hasSavedText = true;
                    document.dirty = !text::sameTextIgnoringEol(document.Text(), *document.savedText);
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
                    document.savedText = std::make_shared<const std::string>(std::move(saved.savedText));
                    document.hasSavedText = true;
                    document.dirty = !text::sameTextIgnoringEol(document.Text(), *document.savedText);
                }
                else if (saved.dirty)
                {
                    document.hasSavedText = false;
                    document.dirty = true;
                }
                else
                {
                    document.savedText = document.snapshot;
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
        document.savedText = document.snapshot;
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
        OpenPaths(files);
    }

    bool App::OpenPath(const std::wstring& path)
    {
        const int existing = FindDocumentByPath(path);
        if (existing >= 0)
        {
            if (batchOpening_) batchTarget_ = existing;
            else ActivateDocument(existing);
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
        document.snapshot = std::make_shared<const std::string>(std::move(decoded.text));
        document.savedText = document.snapshot;
        document.hasSavedText = true;
        document.dirty = false;
        document.viewMode = document.language == TextLanguage::MARKDOWN ? 2 : 0;
        RefreshDocumentDiskState(document);

        documents_.push_back(std::move(document));
        const int index = static_cast<int>(documents_.size()) - 1;
        if (batchOpening_)
        {
            batchTarget_ = index;
            RecordRecentFile(path);
            return true;
        }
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
        const bool batch = paths.size() > 1 && !batchOpening_;
        if (batch) { batchOpening_ = true; batchTarget_ = -1; }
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
        if (batch)
        {
            batchOpening_ = false;
            RebuildRecentFileRows();
            if (batchTarget_ >= 0)
            {
                if (batchTarget_ == activeIndex_) { RefreshTabStrip(); SaveSession(); }
                else ActivateDocument(batchTarget_, true);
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
            document.snapshot = editor_->TextSnapshot();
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
        if (!saveTextFile(targetPath, document.Text(), document.encoding, document.eol, error))
        {
            ShowStatusFeedback(L"保存失败", true);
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

        if (document.path != newPath || document.name != FileNameOf(newPath))
            searchSources_.clear();
        document.path = newPath;
        document.name = FileNameOf(newPath);
        document.savedText = document.snapshot;
        document.hasSavedText = true;
        document.savedEncoding = document.encoding;
        document.savedEol = document.eol;
        document.dirty = false;
        document.editedInSession = false;
        RefreshDocumentDiskState(document);
        RecordRecentFile(newPath);
        if (showSearchResults_) RefreshGlobalSearchResults();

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
            ? editor_->GetText() : document.Text();
        const bool contentDirty = document.hasSavedText
            ? !text::sameTextIgnoringEol(currentText, *document.savedText) : document.dirty;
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
            document.snapshot = editor_->TextSnapshot();
            document.caret = editor_->GetCursorPosition();
        }
        const bool contentDirty = document.hasSavedText
            ? !text::sameTextIgnoringEol(document.Text(), *document.savedText) : document.dirty;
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
        document.snapshot = std::make_shared<const std::string>(std::move(decoded.text));
        document.encoding = decoded.encoding;
        document.eol = decoded.eol;
        document.savedEncoding = decoded.encoding;
        document.savedEol = decoded.eol;
        document.savedText = document.snapshot;
        document.hasSavedText = true;
        document.dirty = false;
        document.editedInSession = false;
        document.issues.clear();
        document.caret = std::min(document.caret, document.Text().size());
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
            document->snapshot = editor_->TextSnapshot();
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
            document->snapshot = editor_->TextSnapshot();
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

}
