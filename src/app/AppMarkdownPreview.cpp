#include "AppUi.h"
#include "PreviewTextEdit.h"
#include "AppPreviewState.h"

namespace easypad
{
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
        style.markdown = &document.Text();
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
        // The parser emits media in source order. Each lookup advances only once.
        auto imageIt = model.images.begin();
        auto diagramIt = model.mermaid.begin();
        const auto findImageBlock = [&](int line) -> const PreviewImageBlock*
        {
            while (imageIt != model.images.end() && imageIt->line < line) ++imageIt;
            return imageIt != model.images.end() && imageIt->line == line ? &*imageIt : nullptr;
        };
        const auto findMermaidBlock = [&](int line) -> const PreviewMermaidBlock*
        {
            while (diagramIt != model.mermaid.end() && diagramIt->line < line) ++diagramIt;
            return diagramIt != model.mermaid.end() && diagramIt->line == line ? &*diagramIt : nullptr;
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
                        std::wstring pendingUrl;
                        const auto image = LoadPreviewImage(block->source, pendingUrl);
                        const bool loaded = image && !image->IsNull() && image->Width() > 0 && image->Height() > 0;
                        if (loaded || !pendingUrl.empty())
                        {
                            lines.push_back({ placeholder });
                            PreviewEmbeddedImage item;
                            item.sourceStart = line.sourceStart;
                            item.sourceEnd = line.sourceEnd;
                            item.line = static_cast<int>(lines.size()) - 1;
                            item.alt = block->alt;
                            item.remoteUrl = pendingUrl;
                            item.availableWidth = previewContentWidth;
                            if (loaded)
                                item.Fit(image, previewContentWidth);
                            else
                            {
                                item.pendingUrl = std::move(pendingUrl);
                                item.failed = remoteLoader_ && remoteLoader_->Failed(item.pendingUrl);
                                item.height = 24.0f;
                            }
                            embeddedImages.push_back(std::move(item));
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
                    if (parseMermaidChart(block->source, chart))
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
                revealBlocks.push_back({ 200000 + grids[i].tableId, grids[i].firstLine,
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
        if (!append) splitAnchors_.clear();
        for (const auto& [line, offset] : out.lineSourceOffsets)
        {
            if (offset != std::string::npos && (splitAnchors_.empty() || offset > splitAnchors_.back().first))
                splitAnchors_.emplace_back(offset, line + lineOffset);
        }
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
            if (preview)
            {
                preview->ClearCellRangeSelection();
            }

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
                std::make_move_iterator(out.plainLines.begin()), std::make_move_iterator(out.plainLines.end()));
            for (PreviewTableGrid& table : out.tables)
            {
                // 分块追加的表格行号相对本块，需换算为预览控件中的绝对行号。
                table.firstLine += lineOffset;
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
            && (previewLazy_->source == document.snapshot || *previewLazy_->source == document.Text()))
        {
            restoreLines = previewLazy_->loadedLines;
        }

        auto lazy = std::make_unique<PreviewLazyState>();
        lazy->active = true;
        lazy->documentIndex = activeIndex_;
        lazy->source = document.snapshot;
        lazy->ranges = planMarkdownPreviewChunks(*lazy->source, kPreviewLazyChunkBytes);
        lazy->options = markdownOptions;
        lazy->style = std::make_shared<PreviewRenderStyle>(style);
        lazy->style->markdown = lazy->source.get();
        lazy->sourceHeadings = extractMarkdownHeadings(*lazy->source);
        lazy->targetLines = restoreLines;
        lazy->scrollAnchor = scrollAnchor;
        lazy->previousOffset = previewEdit_->GetScrollOffsetY();
        scanMarkdownFootnoteDefinitions(*lazy->source, lazy->footnotes.defs);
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
        outlineSource_.reset();
        outlineDocumentIndex_ = activeIndex_;
        outlineCurrentIndex_ = -2;

        previewEdit_->SetWrapMode(ZufyUI::TextEdit::WrapMode::NoWrap);
        previewEdit_->SetBaseFont(style.bodyFont);
        previewEdit_->SetBackgroundColor(style.surface);
        previewEdit_->SetTextColor(style.textColor);
        previewEdit_->SetSelectionColor(style.selectionColor);
        previewEdit_->SetBorderColor(style.surface);
        previewLineSourceOffsets_.clear();
        splitAnchors_.clear();
        previewEdit_->SetRichText({});
        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
        {
            preview->SetEmbeddedBlocks({}, {}, {}, {}, {}, {}, {}, {});
            preview->SetRevealBlocks({}, true);
            preview->SetLineMinHeights({});
        }

        // 同步加载首屏（或重建前已加载的部分），其余分块在滚动到附近时按需追加。
        EnsurePreviewChunksLoaded(true);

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
        MarkdownPreviewChunkModel chunk;
        if (lazy.prefetched.valid())
        {
            try
            {
                auto parsed = lazy.prefetched.get();
                chunk = std::move(parsed.chunk);
                lazy.footnotes = std::move(parsed.footnotes);
            }
            catch (const std::exception&)
            {
                OutputDebugStringW(L"EasyPad: background Markdown parse failed.\n");
                return false;
            }
        }
        else
        {
            chunk = buildMarkdownPreviewChunk(*lazy.source, range.start, range.end,
                lazy.options, lazy.nextBlockId, lazy.nextQuoteId, &lazy.footnotes);
        }
        lazy.nextBlockId = chunk.nextBlockId;
        lazy.nextQuoteId = chunk.nextQuoteId;
        ++lazy.nextChunk;
        // 块首空行（md4c 为块起始补出的空行）在非首块时裁掉，避免接缝处多出空行；末尾空行仅最后一块裁剪。
        trimPreviewDocumentBlanks(chunk.document, !firstChunk, lastChunk);

        PreviewConverted converted = ConvertPreviewModel(chunk.document, *lazy.style, lazy.nextTableId);
        lazy.nextTableId += static_cast<int>(chunk.document.tables.size());
        // The full source outline already exists. Fill its positions in place.
        for (const auto& heading : converted.headings)
        {
            if (lazy.outlineCursor >= outlineEntries_.size()) break;
            outlineEntries_[lazy.outlineCursor++].previewLine = heading.previewLine + lazy.loadedLines;
        }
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

    void App::SchedulePreviewChunk()
    {
        if (editor_ && previewLazy_ && previewLazy_->nextChunk < previewLazy_->ranges.size())
            editor_->ArmPreviewTimer();
    }

    void App::EnsurePreviewChunksLoaded(bool synchronous)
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
        if (!synchronous && (!previewCard_ || !previewCard_->IsVisible()
            || lazy.documentIndex != activeIndex_ || !ActiveDocument()
            || lazy.source != ActiveDocument()->snapshot)) return;

        const auto previousChunk = lazy.nextChunk;
        const int previousLines = lazy.loadedLines;
        while (lazy.nextChunk < lazy.ranges.size())
        {
            if (lazy.loadedLines > 0 && lazy.loadedLines >= lazy.targetLines)
            {
                previewEdit_->GetLineTopOffsetY(0);   // 触发度量更新，取得最新内容高度
                const float maxY = previewEdit_->GetMaxScrollOffsetY();
                const float targetY = previewEdit_->GetTargetScrollOffsetY();
                // Keep a single parsed chunk ahead. Only layout when within two screens.
                if (!lazy.prefetched.valid() && (!synchronous || targetY + viewport < maxY))
                {
                    if (!previewParser_) previewParser_ = std::make_unique<MarkdownPrefetch>();
                    lazy.prefetched = previewParser_->Submit(lazy.source, lazy.ranges[lazy.nextChunk],
                        lazy.options, lazy.nextBlockId, lazy.nextQuoteId, lazy.footnotes);
                }
                if (targetY + viewport * (synchronous ? 1.0f : 2.0f) < maxY) break;
                if (!synchronous && lazy.prefetched.wait_for(std::chrono::milliseconds(0))
                    != std::future_status::ready)
                {
                    SchedulePreviewChunk();
                    break;
                }
            }
            if (!AppendNextPreviewChunk()) break;
            if (!synchronous)
            {
                SchedulePreviewChunk();
                break;
            }
        }
        if (previousChunk != lazy.nextChunk && !previewMatches_.empty())
            UpdatePreviewSearch(false, previousLines);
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
            document->snapshot = editor_->TextSnapshot();
        }
        if (remoteLoader_) remoteLoader_->ClearPending();
        if (imageViewportTimer_) imageViewportTimer_->Stop();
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
        if (document->Text().size() >= kPreviewLazyThresholdBytes && !inlineEdit_.active)
        {
            parsedSource_.reset();
            parsedPreview_ = {};
            BuildLazyPreview(*document, style, markdownOptions, documentChanged, scrollAnchor);
            UpdatePreviewSearch(true);
            return;
        }
        previewLazy_.reset();

        const bool sameOptions = parsedOptions_.preserveLineBreaks == markdownOptions.preserveLineBreaks
            && parsedOptions_.collapsedDetails == markdownOptions.collapsedDetails;
        if (parsedSource_ != document->snapshot || !sameOptions)
        {
            if (!sameOptions || !parsedSource_ || documentChanged
                || !updatePlainTail(parsedPreview_, *parsedSource_, document->Text()))
                parsedPreview_ = buildMarkdownPreview(document->Text(), markdownOptions);
            parsedSource_ = document->snapshot;
            parsedOptions_ = markdownOptions;
        }
        PreviewConverted converted = ConvertPreviewModel(parsedPreview_, style, 0);

        // 纯文本：建立渲染行 → 源码行的单调映射（点按渲染内容定位源码）
        previewSourceLines_.clear();
        if (document->language == TextLanguage::PLAIN_TEXT)
        {
            const std::vector<std::wstring> plainLines = converted.lines.empty()
                ? std::vector<std::wstring>{ L"在左侧输入内容，这里会实时显示预览。" }
                : converted.plainLines;
            std::vector<std::wstring> sourceLines;
            const std::wstring sourceText = text::utf8ToWide(document->Text());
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
            extractMarkdownHeadings(document->Text());
        std::vector<OutlineEntry> outline;
        std::size_t sourceCursor = 0;
        AppendOutlineHeadings(converted.headings, sourceHeadings, sourceCursor, 0, outline);

        const float previousOffset = previewEdit_->GetScrollOffsetY();
        ApplyPreviewConverted(std::move(converted), style, 0, false, documentChanged,
            &scrollAnchor, previousOffset);

        outlineEntries_ = std::move(outline);
        outlineSource_.reset();
        outlineDocumentIndex_ = activeIndex_;
        outlineCurrentIndex_ = -2;
        RefreshSidebar();

        previewBuiltDocumentIndex_ = activeIndex_;
        previewNeedsRefresh_ = false;
        UpdatePreviewSearch(true);
    }

}
