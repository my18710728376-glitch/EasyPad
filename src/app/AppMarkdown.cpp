#include "AppUi.h"
#include "PreviewTextEdit.h"
#include "AppPreviewState.h"

#include <string_view>

namespace easypad
{
    namespace
    {
        std::size_t MarkdownLineStartAt(const std::string& markdown, std::size_t offset)
        {
            if (offset > markdown.size())
            {
                offset = markdown.size();
            }
            if (offset == 0)
            {
                return 0;
            }
            const std::size_t newline = markdown.rfind('\n', offset - 1);
            return newline == std::string::npos ? 0 : newline + 1;
        }

        std::size_t MarkdownLineContentEnd(const std::string& markdown, std::size_t lineStart)
        {
            const std::size_t end = markdown.find_first_of("\r\n", lineStart);
            return end == std::string::npos ? markdown.size() : end;
        }

        bool IsBlankMarkdownLine(const std::string& markdown, std::size_t lineStart,
            std::size_t lineEnd)
        {
            for (std::size_t i = lineStart; i < lineEnd; ++i)
            {
                if (markdown[i] != ' ' && markdown[i] != '\t')
                {
                    return false;
                }
            }
            return true;
        }

        bool IsSourceLineAnchoredByOtherPreviewLine(const std::map<int, std::size_t>& offsets,
            int previewLine, std::size_t lineStart, std::size_t lineEnd)
        {
            for (const auto& entry : offsets)
            {
                if (entry.first == previewLine || entry.second == std::string::npos)
                {
                    continue;
                }
                if (entry.second >= lineStart && entry.second <= lineEnd)
                {
                    return true;
                }
            }
            return false;
        }

        bool PreviewLineHasMarkerPrefix(const std::vector<ZufyUI::TextRun>& runs)
        {
            for (const auto& run : runs)
            {
                if (run.markerPrefix || run.taskCheckbox || run.bulletOverlay)
                {
                    return true;
                }
            }
            return false;
        }

        /** @brief 空行 / 纯空白行 / 仅含 Markdown 标记符号的行：定位到被点击预览行对应的源码行首。 */
        std::size_t ResolveEmptyPreviewLineStart(const std::string& markdown, int previewLine,
            const std::map<int, std::size_t>& offsets)
        {
            const auto it = offsets.find(previewLine);
            if (it == offsets.end() || it->second == std::string::npos
                || it->second > markdown.size())
            {
                return std::string::npos;
            }
            const std::size_t lineStart = MarkdownLineStartAt(markdown, it->second);
            const std::size_t lineEnd = MarkdownLineContentEnd(markdown, lineStart);
            // 预览行为空行时，若上一源码行仅含标记符号且没有被其他预览行占用，
            // 说明该行是被解析器省略后由空行占位，定位回该标记行。
            if (IsBlankMarkdownLine(markdown, lineStart, lineEnd) && lineStart > 0)
            {
                std::size_t prevEnd = lineStart - 1;   // 上一行行尾换行符位置
                if (prevEnd > 0 && markdown[prevEnd - 1] == '\r')
                {
                    --prevEnd;
                }
                const std::size_t prevStart = MarkdownLineStartAt(markdown, prevEnd);
                const std::string_view prevView(markdown.data() + prevStart, prevEnd - prevStart);
                if (isMarkdownMarkerOnlyLine(prevView)
                    && !IsSourceLineAnchoredByOtherPreviewLine(offsets, previewLine, prevStart,
                        prevEnd))
                {
                    return prevStart;
                }
            }
            return lineStart;
        }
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
        UpdateToolbarVisibility();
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
            if (!showPreview && remoteLoader_) remoteLoader_->ClearPending();
            if (!showPreview && imageViewportTimer_) imageViewportTimer_->Stop();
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
                        document->snapshot = editor_->TextSnapshot();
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
            // 点击行内空白区域时定位到该行最后一个已有内容的末尾，与点击内容区域行为一致；
            // 图片等无逐字源码映射的特殊行以及代码块继续走既有整体编辑路径。
            if (wysiwygEnabled_ && editor_ != nullptr && previewEdit_ != nullptr)
            {
                const auto markdownSnapshot = editor_->TextSnapshot();
                const auto& markdown = *markdownSnapshot;
                const std::vector<ZufyUI::TextRun>& runs =
                    previewEdit_->GetRichLineRuns(previewLine);
                // 表格行由单元格编辑负责，行内空白不能误触发单元格文本片段编辑。
                bool tableLine = false;
                for (const PreviewTableGrid& table : previewTables_)
                {
                    if (previewLine >= table.firstLine
                        && previewLine < table.firstLine + table.rowCount)
                    {
                        tableLine = true;
                        break;
                    }
                }

                int start = 0;
                bool mappedLine = false;
                const ZufyUI::TextRun* lastContent = nullptr;
                int lastContentLength = 0;
                for (const auto& run : runs)
                {
                    const int length = static_cast<int>(run.text.size());
                    if (run.sourceStart < run.sourceEnd && run.sourceEnd <= markdown.size())
                    {
                        mappedLine = true;
                        const bool content = length > 0 && !run.markerPrefix && !run.taskCheckbox
                            && run.text.find_first_not_of(L" \t\u3000") != std::wstring::npos;
                        if (content)
                        {
                            lastContent = &run;
                            lastContentLength = length;
                            if (!tableLine && glyph >= 0 && column >= start
                                && column < start + length)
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
                    }
                    start += length;
                }
                // 点击行尾空白、装饰条或生成的标签：只在本行最后一个已有内容处进入编辑，
                // 不跨行定位，避免误触发其他行或特殊块的编辑状态。
                if (!tableLine && lastContent != nullptr)
                {
                    const ZufyUI::TextRun& run = *lastContent;
                    std::size_t caret = std::string::npos;
                    MarkdownInlineEditSpan span;
                    if (run.footnoteRef)
                    {
                        span = findMarkdownInlineEditSpanAt(markdown, run.sourceStart);
                        caret = span.contentStart;
                    }
                    else
                    {
                        span = resolveMarkdownInlineEdit(markdown, run.sourceStart, run.sourceEnd,
                            run.text, static_cast<std::size_t>(lastContentLength - 1),
                            static_cast<std::size_t>(lastContentLength), caret);
                    }
                    if (span.valid)
                    {
                        if (caret == std::string::npos)
                        {
                            caret = span.contentStart;
                        }
                        StartInlineSpanEdit(markdown, span,
                            std::clamp(caret, span.start, span.end), previewLine);
                        return;
                    }
                }
                // 空行、纯空白行或仅含 Markdown 标记符号的行：与空行一致进入行内编辑，
                // 光标定位到该行最后一个内容的位置（行末），不跨行触发其他模块。
                if (!tableLine && lastContent == nullptr)
                {
                    const std::size_t lineStart = ResolveEmptyPreviewLineStart(
                        markdown, previewLine, previewLineSourceOffsets_);
                    if (lineStart != std::string::npos)
                    {
                        // 没有可见前缀占位（空行 / 空引用 / 空标题等）时编辑整行源码，
                        // 光标自然落在该行最后一个内容（标记符号）的末尾。
                        const bool rawSource = !PreviewLineHasMarkerPrefix(runs);
                        StartInlineLineEdit(lineStart, previewLine, rawSource);
                        if (inlineEdit_.active)
                        {
                            return;
                        }
                    }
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
        document->snapshot = editor_->TextSnapshot();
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

    bool App::CopyPreviewTableSelection()
    {
        auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
        if (!preview || !previewCard_ || !previewCard_->IsVisible())
        {
            return false;
        }
        const auto& sel = preview->GetCellRangeSelection();
        if (sel.Empty() || sel.tableId < 0
            || sel.tableId >= static_cast<int>(previewTables_.size()))
        {
            return false;
        }
        const std::wstring text = buildPreviewTableCopyText(previewTables_[
            static_cast<std::size_t>(sel.tableId)],
            sel.firstRow, sel.lastRow, sel.firstColumn, sel.lastColumn);
        return !text.empty() && CopyTextToClipboard(text);
    }

    std::shared_ptr<ZufyUI::Menu> App::BuildPreviewTableMenu()
    {
        if (!previewEdit_)
        {
            return nullptr;
        }
        auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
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
        if (preview && !preview->GetCellRangeSelection().Empty())
        {
            menu->AddItem(L"复制选中单元格", [this]() { CopyPreviewTableSelection(); });
            hasItem = true;
        }
        if (previewEdit_->HasSelection())
        {
            menu->AddItem(L"复制选中内容", [this]() { previewEdit_->Copy(); });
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
        document->snapshot = editor_->TextSnapshot();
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
        document->snapshot = editor_->TextSnapshot();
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
        const auto textSnapshot = editor_->TextSnapshot();
        const auto& text = *textSnapshot;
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
        document->snapshot = editor_->TextSnapshot();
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
            const auto sourceSnapshot = ActiveDocument()->snapshot;
            const auto& source = *sourceSnapshot;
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
            if (!EnterMarkdownCodeBlock(source, start, 1) && next != start)
                ResumeMarkdownLine(next, false);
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
        const auto markdownSnapshot = editor_->TextSnapshot();
        const auto& markdown = *markdownSnapshot;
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
            const auto markdownSnapshot = editor_->TextSnapshot();
            const auto& markdown = *markdownSnapshot;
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
                    document->snapshot = editor_->TextSnapshot();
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
        if (!saveTextFile(std::filesystem::path(document.path), document.Text(),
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
        document.savedText = document.snapshot;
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

    // Decode on a worker using its own WIC factory. CacheOnLoad detaches the
    // bitmap from the compressed buffer before the job hands it to the UI.
    static Microsoft::WRL::ComPtr<IWICBitmap> DecodePreviewBitmap(const std::vector<unsigned char>& bytes)
    {
        using Microsoft::WRL::ComPtr;
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return {};
        struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        ComPtr<IWICBitmap> bitmap;
        UINT w = 0, h = 0;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(factory.GetAddressOf())))
            || FAILED(factory->CreateStream(&stream))
            || FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size())))
            || FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder))
            || FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) || !w || !h)
            return {};

        // Preview height is limited to 560 DIP. Keep 2x pixels for high-DPI displays.
        ComPtr<IWICBitmapScaler> scaler;
        IWICBitmapSource* source = frame.Get();
        if (h > 1120 || w > 4096)
        {
            const double scale = std::min(1120.0 / h, 4096.0 / w);
            if (FAILED(factory->CreateBitmapScaler(&scaler))
                || FAILED(scaler->Initialize(frame.Get(), std::max(1u, static_cast<UINT>(w * scale)),
                    std::max(1u, static_cast<UINT>(h * scale)), WICBitmapInterpolationModeLinear))) return {};
            source = scaler.Get();
        }
        if (FAILED(factory->CreateFormatConverter(&converter))
            || FAILED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                nullptr, 0, WICBitmapPaletteTypeCustom))
            || FAILED(factory->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, &bitmap))) return {};
        return bitmap;
    }

    void App::CachePreviewImage(const std::wstring& key, const std::shared_ptr<ZufyUI::Image>& image)
    {
        if (!image || image->IsNull()) return;
        const std::size_t pixels = static_cast<std::size_t>(image->Width()) * image->Height();
        previewImageCache_.Put(key, image, pixels * 4 + key.size() * sizeof(wchar_t));
    }

    void App::ApplyRemoteImage()
    {
        RemoteLoader::Result result;
        if (!remoteLoader_ || !remoteLoader_->Take(result)) return;
        UINT width = 0, height = 0;
        if (!result.image || FAILED(result.image->GetSize(&width, &height)) || !width || !height)
        {
            if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
                preview->ResolveImage(result.url, {});
            return;
        }
        auto image = ZufyUI::Image::FromSource(result.image.Get(), static_cast<int>(width),
            static_cast<int>(height), true);
        CachePreviewImage(L"url:" + result.url, image);
        if (!previewCard_ || !previewCard_->IsVisible()) return;
        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
            preview->ResolveImage(result.url, image);
    }

    std::shared_ptr<ZufyUI::Image> App::LoadPreviewImage(const std::string& source, std::wstring& pendingUrl)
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
        if (IsRemoteImageSource(trimmed))
        {
            const std::wstring url = text::utf8ToWide(trimmed);
            const std::wstring cacheKey = L"url:" + url;
            if (imageViewportTimer_) imageViewportTimer_->Start(150);
            pendingUrl = url;
            if (auto cached = previewImageCache_.Find(cacheKey)) return cached;
            if (!remoteLoader_)
            {
                const HWND hwnd = window_.GetHwnd();
                remoteLoader_ = std::make_unique<RemoteLoader>(DownloadRemoteImage, DecodePreviewBitmap,
                    [hwnd] { PostMessageW(hwnd, kRemoteImageMessage, 0, 0); });
            }
            // The viewport requests only nearby images after the final line layout.
            if (!imageViewportTimer_) remoteLoader_->Request(url);
            return {};
        }
        if (IsDataImageSource(trimmed))
        {
            const std::wstring key = text::utf8ToWide(trimmed);
            if (auto cached = previewImageCache_.Find(key)) return cached;
            std::shared_ptr<ZufyUI::Image> image = ZufyUI::Image::FromBase64(trimmed);
            CachePreviewImage(key, image);
            return image;
        }
        std::string pathUtf8 = trimmed;
        if (_strnicmp(trimmed.c_str(), "file://", 7) == 0)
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
        if (auto cached = previewImageCache_.Find(key)) return cached;
        std::shared_ptr<ZufyUI::Image> image = ZufyUI::Image::FromFile(resolved.wstring());
        CachePreviewImage(key, image);
        return image;
    }

}
