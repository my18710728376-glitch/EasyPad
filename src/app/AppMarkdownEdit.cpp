#include "AppUi.h"
#include "PreviewTextEdit.h"

namespace easypad
{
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
            document->snapshot = editor_->TextSnapshot();
            document->dirty = true;
        }
        BuildPreview(false);
        if (previewEdit_)
        {
            previewEdit_->SnapScrollOffsetY(previewOffset);
        }
        const std::size_t caret = std::min(editor_->GetTextLength(), from + replacement.size());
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
        const auto markdownSnapshot = editor_->TextSnapshot();
        const auto& markdown = *markdownSnapshot;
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

    void App::StartInlineLineEdit(std::size_t sourceOffset, int previewLine,
        bool rawSource, int caretPosition)
    {
        if (!editor_ || !inlineSourceEdit_ || !previewEdit_ || !previewCard_
            || !previewCard_->IsVisible() || inlineEdit_.active)
        {
            return;
        }
        const auto markdownSnapshot = editor_->TextSnapshot();
        const auto& markdown = *markdownSnapshot;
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
        // 空列表项退出后留下的缩进空格行：隐藏缩进前缀并允许继续输入普通正文。
        if (!line.valid && sourceOffset <= markdown.size()
            && (sourceOffset == 0 || markdown[sourceOffset - 1] == '\n'))
        {
            const std::size_t eol = markdown.find_first_of("\r\n", sourceOffset);
            const std::size_t end = eol == std::string::npos ? markdown.size() : eol;
            bool blankWhitespace = end > sourceOffset;
            for (std::size_t i = sourceOffset; i < end && blankWhitespace; ++i)
            {
                blankWhitespace = markdown[i] == ' ' || markdown[i] == '\t';
            }
            if (blankWhitespace)
            {
                line.valid = true;
                line.kind = MarkdownEditBlockKind::PARAGRAPH;
                line.lineStart = sourceOffset;
                line.contentStart = end;
                line.lineEnd = end;
                line.prefix = markdown.substr(sourceOffset, end - sourceOffset);
            }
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

        const bool useRawSource = rawSource && !line.prefix.empty();
        inlineEdit_ = InlineObjectEditState{};
        inlineEdit_.active = true;
        inlineEdit_.lineEdit = true;
        inlineEdit_.sourceStart = line.lineStart;
        inlineEdit_.sourceEnd = line.lineEnd;
        inlineEdit_.afterTable = afterTable;
        inlineEdit_.linePrefix = useRawSource ? std::string() : line.prefix;
        inlineEdit_.lineKind = useRawSource ? MarkdownEditBlockKind::PARAGRAPH : line.kind;
        inlineEdit_.lineHeadingLevel = useRawSource ? 0 : meta.headingLevel;
        inlineEdit_.lineInset = useRawSource ? 0.0f : lineInset;
        inlineEdit_.lineCheckedTask = useRawSource ? false : meta.checkedTask;
        inlineEdit_.previewFirstLine = firstLine;
        inlineEdit_.previewLastLine = lastLine;
        inlineEdit_.spanFirstColumn = 0;
        inlineEdit_.spanLastColumn = 0;
        StyleInlineSourceEditor();
        const std::wstring draft = text::utf8ToWide(useRawSource
            ? markdown.substr(line.lineStart, line.lineEnd - line.lineStart)
            : markdown.substr(line.contentStart, line.lineEnd - line.contentStart));
        inlineUpdatingSource_ = true;
        inlineSourceEdit_->SetPlainText(draft);
        const int caret = caretPosition >= 0
            ? std::clamp(caretPosition, 0, static_cast<int>(draft.size()))
            : static_cast<int>(draft.size());
        inlineSourceEdit_->SetCursorPosition(caret);
        inlineUpdatingSource_ = false;
        inlineSourceEdit_->SetVisible(true);
        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
        {
            preview->BeginInlineLineEdit(firstLine, lastLine,
                useRawSource ? 0.0f : lineInset,
                !useRawSource && line.kind == MarkdownEditBlockKind::QUOTE ? 6.0f : 0.0f);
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
                const bool begun = preview->BeginInlineSpanEdit(line, first, last - first, *hit,
                    unchangedPlain);
                if (begun)
                {
                    inlineEdit_.previewFirstLine = line;
                    inlineEdit_.previewLastLine = line;
                    inlineEdit_.spanFirstColumn = first;
                    inlineEdit_.spanLastColumn = last;
                }
                return begun;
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

    bool App::EnterMarkdownCodeBlock(const std::string& markdown, std::size_t offset, int direction)
    {
        if (offset >= markdown.size()) return false;
        const auto block = findEditableMarkdownBlockAt(markdown, offset);
        if (!block.valid || block.kind != MarkdownEditBlockKind::CODE) return false;
        MarkdownMermaidRange range;
        // Mermaid 范围包含行尾，连续两个图表的边界可能重合。用围栏内部字节定位。
        if (findMermaidBlockAt(markdown, block.start + 1, range) && range.start == block.start)
            StartInlineMermaidEdit(range);
        else
            StartInlineBlockEdit(block.start, block.end, EditableBlockCardLabel(block.kind));
        if (!inlineEdit_.active) return false;
        inlineSourceEdit_->navigatingBlock = true;
        inlineSourceEdit_->SetCursorPosition(direction > 0 ? 0
            : static_cast<int>(inlineSourceEdit_->GetText().size()));
        inlineSourceEdit_->EnsureCursorVisible();
        window_.FocusElement(inlineSourceEdit_.get());
        return true;
    }

    bool App::NavigateInlineEdit(int dx, int dy)
    {
        const bool fromBlock = inlineEdit_.blockEdit || inlineEdit_.kind == MarkdownObjectKind::MERMAID;
        if (!inlineEdit_.active || !(inlineEdit_.lineEdit || inlineEdit_.spanEdit || (fromBlock && dy))
            || !editor_ || !previewEdit_ || !inlineSourceEdit_ || !wysiwygEnabled_)
        {
            return false;
        }
        TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN)
        {
            return false;
        }
        auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
        if (!preview)
        {
            return false;
        }
        if ((dx == 0) == (dy == 0))
        {
            return false;
        }

        const InlineObjectEditState state = inlineEdit_;
        const auto markdownBeforeSnapshot = editor_->TextSnapshot();
        const auto& markdownBefore = *markdownBeforeSnapshot;
        const int draftPos = inlineSourceEdit_->GetCursorPosition();
        if (state.sourceStart == std::string::npos || state.sourceEnd == std::string::npos
            || state.sourceEnd > markdownBefore.size() || state.sourceStart > state.sourceEnd)
        {
            return false;
        }

        // 判断片段内是否有可见（非空白）内容，避免把纯空白片段当成导航目标。
        const auto hasVisibleContent = [](const std::string& markdown,
            const MarkdownInlineEditSpan& span) -> bool
        {
            const std::size_t end = std::min(span.contentEnd, markdown.size());
            for (std::size_t i = span.contentStart; i < end; ++i)
            {
                const char ch = markdown[i];
                if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n')
                {
                    return true;
                }
            }
            return false;
        };

        // 普通文本片段只保留两侧无意义的排版空白，避免进入时把分隔空格带进编辑框。
        const auto normalizeSpan = [](const std::string& markdown, MarkdownInlineEditSpan span)
        {
            if (span.kind != MarkdownInlineEditKind::PLAIN || span.start >= markdown.size())
            {
                return span;
            }
            span.end = std::min(span.end, markdown.size());
            while (span.start < span.end
                && (markdown[span.start] == ' ' || markdown[span.start] == '\t'))
            {
                ++span.start;
            }
            while (span.end > span.start
                && (markdown[span.end - 1] == ' ' || markdown[span.end - 1] == '\t'))
            {
                --span.end;
            }
            span.contentStart = span.start;
            span.contentEnd = span.end;
            return span;
        };

        // 在当前预览中查找源码偏移对应的预览行。
        const auto previewLineForAnchor = [this](std::size_t offset) -> int
        {
            for (const auto& [line, anchor] : previewLineSourceOffsets_)
            {
                if (anchor == offset)
                {
                    return line;
                }
            }
            return -1;
        };

        // 针对带块级前缀的源行定位其预览行（锚点可能指向正文起点而非行首）。
        const auto previewLineForSourceLine = [this](std::size_t lineStart,
            std::size_t lineEnd) -> int
        {
            for (const auto& [line, anchor] : previewLineSourceOffsets_)
            {
                if (anchor == lineStart || (anchor >= lineStart && anchor <= lineEnd
                    && anchor != std::string::npos))
                {
                    return line;
                }
            }
            if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
            {
                for (int line = 0; line < preview->LineCount(); ++line)
                {
                    for (const auto& run : preview->GetRichLineRuns(line))
                    {
                        if (run.sourceStart != std::string::npos
                            && run.sourceStart >= lineStart && run.sourceStart <= lineEnd)
                        {
                            return line;
                        }
                    }
                }
            }
            return -1;
        };

        // 保持输入焦点在新进入的行内编辑框上，并确保目标行可见。
        const auto settleFocus = [this]() -> bool
        {
            if (inlineEdit_.active && inlineSourceEdit_ && inlineSourceEdit_->IsVisible())
            {
                if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
                {
                    if (inlineEdit_.blockEdit || inlineEdit_.kind == MarkdownObjectKind::MERMAID)
                        preview->EnsureInlineCardVisible();
                    else
                        preview->EnsureInlineEditorVisible();
                }
                window_.FocusElement(inlineSourceEdit_.get());
            }
            return true;
        };

        // 按源码方向查找相邻的可编辑片段（或可编辑空行）。
        const auto findHorizontalTarget = [&](const std::string& markdown, std::size_t from,
            int direction, MarkdownInlineEditSpan& outSpan, std::size_t& outCaret,
            std::size_t& outBlankLine, std::size_t& outSourceLine) -> bool
        {
            outSpan = {};
            outCaret = std::string::npos;
            outBlankLine = std::string::npos;
            outSourceLine = std::string::npos;
            if (markdown.empty())
            {
                return false;
            }
            if (direction > 0)
            {
                std::size_t pos = std::min(from, markdown.size());
                while (pos < markdown.size())
                {
                    const char ch = markdown[pos];
                    if (ch == '\r' || ch == '\n')
                    {
                        pos += (ch == '\r' && pos + 1 < markdown.size()
                            && markdown[pos + 1] == '\n') ? 2 : 1;
                        if (pos >= markdown.size())
                        {
                            break;
                        }
                        std::size_t lineEnd = pos;
                        while (lineEnd < markdown.size() && markdown[lineEnd] != '\n'
                            && markdown[lineEnd] != '\r')
                        {
                            ++lineEnd;
                        }
                        bool blank = true;
                        for (std::size_t i = pos; i < lineEnd; ++i)
                        {
                            if (markdown[i] != ' ' && markdown[i] != '\t')
                            {
                                blank = false;
                                break;
                            }
                        }
                        if (blank && lineEnd == pos)
                        {
                            outBlankLine = pos;
                            return previewLineForAnchor(pos) >= 0;
                        }
                        if (blank)
                        {
                            pos = lineEnd;
                            continue;
                        }
                        continue;
                    }
                    const MarkdownInlineEditSpan span = findMarkdownInlineEditSpanAt(markdown, pos);
                    if (span.valid && span.end > span.start)
                    {
                        const MarkdownInlineEditSpan target = normalizeSpan(markdown, span);
                        if (target.end > target.start && hasVisibleContent(markdown, target))
                        {
                            if (target.start < from)
                            {
                                // 已越过当前编辑块：跳过旧块继续向前寻找。
                                pos = std::max(pos + 1, span.end);
                                continue;
                            }
                            const MarkdownEditableLine line = findEditableMarkdownLineAt(markdown,
                                target.start);
                            if (line.valid && !line.prefix.empty() && target.end <= line.lineEnd)
                            {
                                outSourceLine = line.lineStart;
                                return true;
                            }
                            outSpan = target;
                            outCaret = std::clamp(pos, target.start, target.end);
                            return true;
                        }
                        pos = std::max(pos + 1, span.end);
                        continue;
                    }
                    ++pos;
                }
                return false;
            }

            if (from == 0)
            {
                return false;
            }
            std::size_t pos = std::min(from, markdown.size()) - 1;
            while (true)
            {
                const char ch = markdown[pos];
                if (ch == '\r' || ch == '\n')
                {
                    if (pos == 0)
                    {
                        break;
                    }
                    --pos;
                    continue;
                }
                const MarkdownInlineEditSpan span = findMarkdownInlineEditSpanAt(markdown, pos);
                if (span.valid && span.end > span.start)
                {
                    const MarkdownInlineEditSpan target = normalizeSpan(markdown, span);
                    if (target.end > target.start && hasVisibleContent(markdown, target))
                    {
                        if (target.end > from)
                        {
                            // 越过当前编辑块起点：继续向文档开头寻找。
                            if (pos == 0)
                            {
                                break;
                            }
                            --pos;
                            continue;
                        }
                        const MarkdownEditableLine line = findEditableMarkdownLineAt(markdown,
                            target.start);
                        if (line.valid && !line.prefix.empty() && target.end <= line.lineEnd)
                        {
                            outSourceLine = line.lineStart;
                            return true;
                        }
                        outSpan = target;
                        outCaret = std::clamp(pos + 1, target.start, target.end);
                        return true;
                    }
                }
                if (pos == 0)
                {
                    break;
                }
                --pos;
            }
            return false;
        };

        // 判断预览行是否包含可编辑目标（用于方向键越界前的预检查，避免在文档边界误退出编辑）。
        const auto lineHasTarget = [&](int line) -> bool
        {
            if (line < 0 || line >= preview->LineCount())
            {
                return false;
            }
            if (previewMermaidRanges_.count(line)) return true;
            for (const auto& run : preview->GetRichLineRuns(line))
            {
                if (!run.markerPrefix && !run.taskCheckbox && !run.text.empty()
                    && run.sourceStart != std::string::npos
                    && run.sourceStart < run.sourceEnd && run.sourceEnd <= markdownBefore.size())
                {
                    return true;
                }
            }
            const auto anchorIt = previewLineSourceOffsets_.find(line);
            if (anchorIt == previewLineSourceOffsets_.end()
                || anchorIt->second == std::string::npos
                || anchorIt->second > markdownBefore.size())
            {
                return false;
            }
            const std::size_t anchor = anchorIt->second;
            if (anchor < markdownBefore.size()
                && (markdownBefore[anchor] == '\n' || markdownBefore[anchor] == '\r')
                && (anchor == 0 || markdownBefore[anchor - 1] == '\n'))
            {
                return true;   // 空行
            }
            if (anchor == markdownBefore.size())
                return anchor == 0 || markdownBefore.back() == '\n';
            const auto block = findEditableMarkdownBlockAt(markdownBefore, anchor);
            return (block.valid && block.kind == MarkdownEditBlockKind::CODE)
                || findEditableMarkdownLineAt(markdownBefore, anchor).valid;
        };

        // 横向移动：左右跨片段。
        if (dx != 0)
        {
            if (dx < 0)
            {
                MarkdownInlineEditSpan probeSpan;
                std::size_t probeCaret = std::string::npos;
                std::size_t probeBlank = std::string::npos;
                std::size_t probeSourceLine = std::string::npos;
                if (!findHorizontalTarget(markdownBefore, state.sourceStart, -1,
                        probeSpan, probeCaret, probeBlank, probeSourceLine))
                {
                    return true;   // 已到文档开头：保持编辑不退出
                }
                FinishInlineObjectEdit();
                const auto markdownSnapshot = editor_->TextSnapshot();
                const auto& markdown = *markdownSnapshot;
                if (probeSourceLine != std::string::npos && !markdown.empty())
                {
                    const MarkdownEditableLine line = findEditableMarkdownLineAt(markdown,
                        std::min(probeSourceLine, markdown.size() - 1));
                    const int targetLine = line.valid
                        ? previewLineForSourceLine(line.lineStart, line.lineEnd) : -1;
                    if (line.valid && targetLine >= 0)
                    {
                        StartInlineLineEdit(line.lineStart, targetLine, true);
                    }
                }
                else if (probeBlank != std::string::npos)
                {
                    const int targetLine = previewLineForAnchor(probeBlank);
                    if (targetLine >= 0)
                    {
                        StartInlineLineEdit(probeBlank, targetLine);
                    }
                }
                else if (probeSpan.end <= markdown.size())
                {
                    StartInlineSpanEdit(markdown, probeSpan, probeCaret, -1);
                }
                return settleFocus();
            }

            MarkdownInlineEditSpan probeSpan;
            std::size_t probeCaret = std::string::npos;
            std::size_t probeBlank = std::string::npos;
            std::size_t probeSourceLine = std::string::npos;
            if (!findHorizontalTarget(markdownBefore, state.sourceEnd, 1,
                    probeSpan, probeCaret, probeBlank, probeSourceLine))
            {
                return true;   // 没有后续可编辑目标：保持编辑不退出
            }
            const std::ptrdiff_t delta = FinishInlineObjectEdit();
            const auto markdownSnapshot = editor_->TextSnapshot();
            const auto& markdown = *markdownSnapshot;
            const std::ptrdiff_t shiftedEnd = static_cast<std::ptrdiff_t>(state.sourceEnd) + delta;
            if (shiftedEnd < 0 || shiftedEnd > static_cast<std::ptrdiff_t>(markdown.size()))
            {
                return settleFocus();
            }
            MarkdownInlineEditSpan targetSpan;
            std::size_t targetCaret = std::string::npos;
            std::size_t targetBlank = std::string::npos;
            std::size_t targetSourceLine = std::string::npos;
            if (!findHorizontalTarget(markdown, static_cast<std::size_t>(shiftedEnd), 1,
                    targetSpan, targetCaret, targetBlank, targetSourceLine))
            {
                return settleFocus();
            }
            if (targetSourceLine != std::string::npos && !markdown.empty())
            {
                const MarkdownEditableLine line = findEditableMarkdownLineAt(markdown,
                    std::min(targetSourceLine, markdown.size() - 1));
                const int targetLine = line.valid
                    ? previewLineForSourceLine(line.lineStart, line.lineEnd) : -1;
                if (line.valid && targetLine >= 0)
                {
                    StartInlineLineEdit(line.lineStart, targetLine, true, 0);
                }
            }
            else if (targetBlank != std::string::npos)
            {
                const int targetLine = previewLineForAnchor(targetBlank);
                if (targetLine >= 0)
                {
                    StartInlineLineEdit(targetBlank, targetLine);
                }
            }
            else
            {
                StartInlineSpanEdit(markdown, targetSpan, targetCaret, -1);
            }
            return settleFocus();
        }

        // 纵向移动：按当前预览行的渲染列定位目标行，并沿方向寻找最近的可编辑行。
        int currentFirst = fromBlock ? state.cardLine : state.previewFirstLine;
        int currentLast = fromBlock ? state.cardLine : state.previewLastLine;
        if (currentFirst < 0)
        {
            for (int line = 0; line < preview->LineCount(); ++line)
            {
                bool hit = false;
                for (const auto& run : preview->GetRichLineRuns(line))
                {
                    if (run.sourceStart != std::string::npos && run.sourceStart < run.sourceEnd
                        && run.sourceEnd <= markdownBefore.size()
                        && run.sourceStart < state.sourceEnd && run.sourceEnd > state.sourceStart)
                    {
                        hit = true;
                        break;
                    }
                }
                if (hit)
                {
                    if (currentFirst < 0)
                    {
                        currentFirst = line;
                    }
                    currentLast = line;
                }
            }
        }
        if (currentFirst < 0)
        {
            return true;
        }
        if (currentLast < currentFirst)
        {
            currentLast = currentFirst;
        }

        int desiredColumn = fromBlock ? inlineSourceEdit_->GetCursorColumn() : state.spanFirstColumn;
        if (state.lineEdit)
        {
            int prefixChars = 0;
            if (currentFirst < preview->LineCount())
            {
                for (const auto& run : preview->GetRichLineRuns(currentFirst))
                {
                    if (run.markerPrefix || run.taskCheckbox)
                    {
                        prefixChars += static_cast<int>(run.text.size());
                    }
                    else
                    {
                        break;
                    }
                }
            }
            desiredColumn = prefixChars + std::max(0, draftPos);
        }
        else if (state.spanEdit)
        {
            const int width = std::max(1, state.spanLastColumn - state.spanFirstColumn);
            int lead = 0;
            if (state.contentStart != std::string::npos
                && state.contentStart >= state.sourceStart
                && state.contentStart <= markdownBefore.size())
            {
                lead = static_cast<int>(text::utf8ToWide(markdownBefore.substr(state.sourceStart,
                    state.contentStart - state.sourceStart)).size());
            }
            desiredColumn = state.spanFirstColumn + std::clamp(draftPos - lead, 0,
                std::max(0, width - 1));
        }

        bool hasVerticalTarget = false;
        if (dy < 0)
        {
            for (int line = currentFirst - 1; line >= 0; --line)
            {
                if (lineHasTarget(line))
                {
                    hasVerticalTarget = true;
                    break;
                }
            }
        }
        else
        {
            for (int line = currentLast + 1; line < preview->LineCount(); ++line)
            {
                if (lineHasTarget(line))
                {
                    hasVerticalTarget = true;
                    break;
                }
            }
        }
        if (!hasVerticalTarget)
        {
            return true;   // 已到文档边界：保持编辑不退出
        }

        const std::ptrdiff_t delta = FinishInlineObjectEdit();
        const auto markdownSnapshot = editor_->TextSnapshot();
        const auto& markdown = *markdownSnapshot;

        // 提交草稿后重新定位当前块覆盖的预览行，再沿方向寻找目标行。
        const std::size_t lo = std::min(state.sourceStart, markdown.size());
        std::ptrdiff_t shiftedEnd = static_cast<std::ptrdiff_t>(state.sourceEnd) + delta;
        if (shiftedEnd < static_cast<std::ptrdiff_t>(lo))
        {
            shiftedEnd = static_cast<std::ptrdiff_t>(lo);
        }
        if (shiftedEnd > static_cast<std::ptrdiff_t>(markdown.size()))
        {
            shiftedEnd = static_cast<std::ptrdiff_t>(markdown.size());
        }
        const std::size_t hi = std::max(lo, static_cast<std::size_t>(shiftedEnd));
        int resumeFirst = -1;
        int resumeLast = -1;
        for (int line = 0; line < preview->LineCount(); ++line)
        {
            bool hit = false;
            const auto anchorIt = previewLineSourceOffsets_.find(line);
            if (anchorIt != previewLineSourceOffsets_.end()
                && anchorIt->second != std::string::npos
                && anchorIt->second >= lo && (fromBlock ? anchorIt->second < hi : anchorIt->second <= hi))
            {
                hit = true;
            }
            const auto diagram = previewMermaidRanges_.find(line);
            if (diagram != previewMermaidRanges_.end() && diagram->second.sourceStart == lo)
                hit = true;
            if (!hit)
            {
                for (const auto& run : preview->GetRichLineRuns(line))
                {
                    if (run.sourceStart != std::string::npos && run.sourceStart < run.sourceEnd
                        && run.sourceEnd <= markdown.size()
                        && run.sourceStart < std::max(hi, lo + 1) && run.sourceEnd > lo)
                    {
                        hit = true;
                        break;
                    }
                }
            }
            if (hit)
            {
                if (resumeFirst < 0)
                {
                    resumeFirst = line;
                }
                resumeLast = line;
            }
        }
        if (resumeFirst < 0)
        {
            resumeFirst = currentFirst;
            resumeLast = currentLast;
        }

        const auto startOnPreviewLine = [&](int targetLine, int column) -> bool
        {
            if (targetLine < 0 || targetLine >= preview->LineCount())
            {
                return false;
            }
            const auto anchorIt = previewLineSourceOffsets_.find(targetLine);
            const auto diagram = previewMermaidRanges_.find(targetLine);
            const auto offset = diagram != previewMermaidRanges_.end() ? diagram->second.sourceStart
                : (anchorIt == previewLineSourceOffsets_.end() ? std::string::npos : anchorIt->second);
            if (EnterMarkdownCodeBlock(markdown, offset, dy)) return true;
            // 标题 / 列表 / 引用等带块级前缀的行：进入时以完整源码显示（含前缀标记）。
            if (anchorIt != previewLineSourceOffsets_.end()
                && anchorIt->second != std::string::npos
                && anchorIt->second <= markdown.size() && !markdown.empty())
            {
                const MarkdownEditableLine editable = findEditableMarkdownLineAt(markdown,
                    std::min(anchorIt->second, markdown.size() - 1));
                if (editable.valid && !editable.prefix.empty())
                {
                    int renderedPrefix = 0;
                    for (const auto& run : preview->GetRichLineRuns(targetLine))
                    {
                        if (run.markerPrefix || run.taskCheckbox)
                        {
                            renderedPrefix += static_cast<int>(run.text.size());
                        }
                        else
                        {
                            break;
                        }
                    }
                    const int prefixChars = static_cast<int>(
                        text::utf8ToWide(editable.prefix).size());
                    const int draftLength = static_cast<int>(text::utf8ToWide(
                        markdown.substr(editable.lineStart,
                            editable.lineEnd - editable.lineStart)).size());
                    const int rawCaret = std::clamp(prefixChars + std::max(0, column - renderedPrefix),
                        0, draftLength);
                    StartInlineLineEdit(editable.lineStart, targetLine, true, rawCaret);
                    if (inlineEdit_.active)
                    {
                        return true;
                    }
                }
            }
            struct MappedRun
            {
                const ZufyUI::TextRun* run;
                int start;
                int length;
            };
            std::vector<MappedRun> candidates;
            int start = 0;
            for (const auto& run : preview->GetRichLineRuns(targetLine))
            {
                const int length = static_cast<int>(run.text.size());
                if (length > 0 && !run.markerPrefix && !run.taskCheckbox
                    && run.sourceStart < run.sourceEnd && run.sourceEnd <= markdown.size())
                {
                    candidates.push_back({ &run, start, length });
                }
                start += length;
            }
            if (!candidates.empty())
            {
                const MappedRun* chosen = &candidates.back();
                int columnInRun = chosen->length;
                for (const MappedRun& candidate : candidates)
                {
                    if (column < candidate.start + candidate.length)
                    {
                        chosen = &candidate;
                        columnInRun = std::clamp(column - candidate.start, 0, candidate.length);
                        break;
                    }
                }
                if (column < chosen->start)
                {
                    columnInRun = 0;
                }
                const int glyph = std::min(columnInRun, chosen->length - 1);
                std::size_t caretByte = std::string::npos;
                MarkdownInlineEditSpan span;
                if (chosen->run->footnoteRef)
                {
                    span = findMarkdownInlineEditSpanAt(markdown, chosen->run->sourceStart);
                    if (span.valid)
                    {
                        caretByte = span.contentStart;
                    }
                }
                else
                {
                    span = resolveMarkdownInlineEdit(markdown, chosen->run->sourceStart,
                        chosen->run->sourceEnd, chosen->run->text,
                        static_cast<std::size_t>(glyph), static_cast<std::size_t>(columnInRun),
                        caretByte);
                }
                if (span.valid && span.end <= markdown.size() && span.end > span.start)
                {
                    const std::size_t caret = caretByte != std::string::npos
                        ? caretByte : span.contentStart;
                    StartInlineSpanEdit(markdown, span,
                        std::clamp(caret, span.start, span.end), targetLine);
                    if (inlineEdit_.active)
                    {
                        return true;
                    }
                }
            }
            if (anchorIt != previewLineSourceOffsets_.end()
                && anchorIt->second != std::string::npos
                && anchorIt->second <= markdown.size())
            {
                StartInlineLineEdit(anchorIt->second, targetLine);
                if (inlineEdit_.active)
                {
                    return true;
                }
            }
            return false;
        };

        // 离开源码卡片时越过排版空行；没有更多正文时，仍可停在末尾空行继续输入。
        int blank = -1;
        const int first = dy < 0 ? resumeFirst - 1 : resumeLast + 1;
        for (int line = first; line >= 0 && line < preview->LineCount(); line += dy)
        {
            const auto anchor = previewLineSourceOffsets_.find(line);
            if (fromBlock && anchor != previewLineSourceOffsets_.end())
            {
                const auto pos = anchor->second;
                if (pos <= markdown.size() && (!pos || markdown[pos - 1] == '\n'))
                {
                    const auto content = markdown.find_first_not_of(" \t", pos);
                    if (content == std::string::npos || markdown[content] == '\r' || markdown[content] == '\n')
                    {
                        if (blank < 0) blank = line;
                        continue;
                    }
                }
            }
            if (startOnPreviewLine(line, desiredColumn)) return settleFocus();
        }
        if (blank >= 0) startOnPreviewLine(blank, desiredColumn);
        return settleFocus();
    }

    bool App::HandleInlineBackspaceAtStart()
    {
        if (!editor_ || !inlineSourceEdit_ || !inlineEdit_.active)
        {
            return false;
        }
        if (!(inlineEdit_.spanEdit || inlineEdit_.lineEdit))
        {
            // 数学公式内容已删空时按退格：提交空内容以移除该公式节点。
            const bool mathObject = inlineEdit_.kind == MarkdownObjectKind::MATH_INLINE
                || inlineEdit_.kind == MarkdownObjectKind::MATH_DISPLAY;
            if (mathObject && trimMarkdownObjectSource(
                    text::wideToUtf8(inlineSourceEdit_->GetText())).empty())
            {
                FinishInlineObjectEdit();
                return true;
            }
            return false;
        }
        const InlineObjectEditState state = inlineEdit_;
        const auto markdownSnapshot = editor_->TextSnapshot();
        const auto& markdown = *markdownSnapshot;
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
        const auto markdownSnapshot = editor_->TextSnapshot();
        const auto& markdown = *markdownSnapshot;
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
            document->snapshot = editor_->TextSnapshot();
            document->dirty = true;
        }
        if (previewCard_ && previewCard_->IsVisible())
        {
            BuildPreview(false);
        }
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
        const auto updatedSnapshot = editor_->TextSnapshot();
        const auto& updated = *updatedSnapshot;
        OpenInlineEditAtSourceCaret(updated,
            std::min(caretPos, updated.size()));
    }

    bool App::HandleInlineListEnter(const std::wstring& draft, std::size_t pos)
    {
        TextDocument* document = ActiveDocument();
        if (!inlineEdit_.active || !(inlineEdit_.lineEdit || inlineEdit_.spanEdit)
            || !editor_ || document == nullptr
            || !SupportsMarkdownEditing(document->language) || pos > draft.size())
        {
            return false;
        }
        const InlineObjectEditState state = inlineEdit_;
        const auto sourceSnapshot = editor_->TextSnapshot();
        const auto& source = *sourceSnapshot;
        if (state.sourceStart == std::string::npos || state.sourceStart > source.size()
            || state.sourceEnd > source.size() || state.sourceEnd < state.sourceStart)
        {
            return false;
        }
        const std::string eol = CurrentEol();
        const std::string draftUtf8 = text::convertEol(text::wideToUtf8(draft), document->eol);
        const std::string beforeCaretUtf8 = text::convertEol(
            text::wideToUtf8(draft.substr(0, pos)), document->eol);
        const std::size_t gap = state.afterTable ? eol.size() : 0;
        const std::size_t caret = state.sourceStart + gap + state.linePrefix.size()
            + beforeCaretUtf8.size();

        // 先在草稿已应用的文本上探测是否需要列表续写，与源码编辑模式共用判定规则。
        std::string working = source.substr(0, state.sourceStart)
            + (state.afterTable && !draft.empty() ? eol : std::string())
            + state.linePrefix + draftUtf8 + source.substr(state.sourceEnd);
        if (caret > working.size() || !continueListOnEnter(working, caret).handled)
        {
            return false;
        }

        const float previewOffset = previewEdit_ ? previewEdit_->GetScrollOffsetY() : 0.0f;
        // 提交不含本次换行的行内容，回车与列表标记由 HandleListEnterAt 统一写入单个撤销步骤。
        inlineUpdatingSource_ = true;
        inlineSourceEdit_->SetPlainText(draft);
        inlineSourceEdit_->SetCursorPosition(static_cast<int>(pos));
        inlineUpdatingSource_ = false;
        FinishInlineObjectEdit(true);
        std::size_t actualCaret = std::min(caret, editor_->GetTextLength());
        editor_->SelectRange(actualCaret, actualCaret);
        editor_->FlushPendingListRenumber();
        actualCaret = std::min(editor_->GetSelectionStart(), editor_->GetTextLength());
        if (!editor_->HandleListEnterAt(actualCaret))
        {
            if (previewCard_ && previewCard_->IsVisible()) BuildPreview(false);
            ResumeMarkdownLine(actualCaret, false);
            return false;
        }
        editor_->FlushPendingListRenumber();
        const std::size_t newCaret = std::min(editor_->GetSelectionStart(),
            editor_->GetTextLength());
        document->snapshot = editor_->TextSnapshot();
        document->dirty = true;
        if (previewCard_ && previewCard_->IsVisible()) BuildPreview(false);
        if (previewEdit_) previewEdit_->SnapScrollOffsetY(previewOffset);
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
        ResumeMarkdownLine(newCaret, false);
        return true;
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
            // TextEdit 已在 pos-1 插入本次换行，列表判定与提交需要去掉这个换行再交给续写逻辑。
            const std::wstring contentDraft = draft.substr(0, pos - 1) + draft.substr(pos);
            if (HandleInlineListEnter(contentDraft, pos - 1)) return;
            FinishInlineObjectEdit();
            ResumeMarkdownLine(caret, false);
            return;
        }
        if (ch == L' ' && (pos > 7 || draft.find_first_not_of(L'#') != pos - 1 || pos < 2))
            return;
        if (ch != L' ' && pos != draft.size()) return;
        const auto sourceSnapshot = ActiveDocument()->snapshot;
        const auto& source = *sourceSnapshot;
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
        const auto sourceSnapshot = ActiveDocument()->snapshot;
        const auto& source = *sourceSnapshot;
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
            std::size_t editOffset = caret;
            const std::size_t lineStop = end == std::string::npos ? source.size() : end;
            bool blankWhitespace = lineStop > start;
            for (std::size_t i = start; i < lineStop && blankWhitespace; ++i)
            {
                blankWhitespace = source[i] == ' ' || source[i] == '\t';
            }
            if (blankWhitespace)
            {
                editOffset = start;
            }
            StartInlineLineEdit(editOffset, line);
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
        inlineEdit_.previewFirstLine = line;
        inlineEdit_.previewLastLine = line;
        inlineEdit_.spanFirstColumn = 0;
        inlineEdit_.spanLastColumn = 0;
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
                const auto sourceSnapshot = ActiveDocument()->snapshot;
                const auto& source = *sourceSnapshot;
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
        inlineSourceEdit_->navigatingBlock = false;
        if (inlineUpdatingSource_ || !inlineEdit_.active) return;
        if (inlineEdit_.spanEdit || inlineEdit_.lineEdit)
        {
            // 编辑框和输入法都通过 TextChanged 提交文字。等焦点与布局更新后再显示菜单。
            if (!draft.empty() && IsMarkdownSlash(draft.front())
                && inlineSourceEdit_->GetCursorPosition() == 1 && ActiveDocument())
            {
                const auto sourceSnapshot = ActiveDocument()->snapshot;
                const auto& source = *sourceSnapshot;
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

    std::ptrdiff_t App::FinishInlineObjectEdit(bool deferPreview)
    {
        CloseMarkdownInsertMenu();
        if (!inlineEdit_.active || !editor_)
        {
            return 0;
        }
        const InlineObjectEditState state = inlineEdit_;
        const std::string draft = inlineSourceEdit_ ? text::wideToUtf8(inlineSourceEdit_->GetText())
            : std::string();
        const auto markdownSnapshot = editor_->TextSnapshot();
        const auto& markdown = *markdownSnapshot;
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
                // 只经过图表时保留原始缩进、空白和换行，不让方向键产生修改记录。
                const auto initial = trimMarkdownObjectSource(markdown.substr(state.contentStart,
                    state.contentEnd - state.contentStart));
                replacement = text::sameTextIgnoringEol(initial, draft)
                    ? markdown.substr(state.sourceStart, state.sourceEnd - state.sourceStart)
                    : rebuildMermaidBlock(markdown, state.mermaidRange, draft);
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
        // 数学公式内容删空时 replacement 为空，需要执行空替换以移除整个公式节点。
        const bool mathObject = state.kind == MarkdownObjectKind::MATH_INLINE
            || state.kind == MarkdownObjectKind::MATH_DISPLAY;
        if (rangeValid && (state.blockEdit || state.spanEdit || state.lineEdit
            || !replacement.empty() || mathObject))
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
            // 删除/调整有序列表项后同步完成重排，避免行内编辑提交后源码与预览短暂错位。
            editor_->FlushPendingListRenumber();
            if (TextDocument* document = ActiveDocument())
            {
                document->snapshot = editor_->TextSnapshot();
                document->dirty = true;
            }
        }
        if (!deferPreview && (changed || (!state.spanEdit && !state.lineEdit))
            && previewCard_ && previewCard_->IsVisible())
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
            const auto currentSnapshot = editor_->TextSnapshot();
            const auto& current = *currentSnapshot;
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
        if (!editor_ || range.start == std::string::npos || range.end > editor_->GetTextLength()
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
            if (!editor_ || range.end > editor_->GetTextLength())
            {
                return;
            }
            const std::string replacement = formatMathSource(source, range.display,
                range.multiline, CurrentEol());
            // 清空已有公式内容时 replacement 为空，直接移除整个公式节点。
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
            const auto currentSnapshot = editor_->TextSnapshot();
            const auto& current = *currentSnapshot;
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
            || range.end > editor_->GetTextLength())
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
            const auto markdownSnapshot = editor_->TextSnapshot();
            const auto& markdown = *markdownSnapshot;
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
        return parseMarkdownTableAt(text, editor_->GetCursorPosition(), table);
    }

    bool App::LoadTableAtSelection(ParsedTable& table)
    {
        if (!editor_)
        {
            return false;
        }
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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

}
