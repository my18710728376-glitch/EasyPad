#pragma once

#include "AppPreviewTypes.h"
#include "core/MarkdownPrefetch.h"

namespace easypad
{
    /** @brief 大文档预览懒加载状态：按块解析源码，滚动到已加载内容底部附近时再追加下一块。 */
    struct App::PreviewLazyState
    {
        bool active = false;
        int documentIndex = -1;
        std::future<MarkdownPrefetch::Result> prefetched;
        std::shared_ptr<const std::string> source;                          // 构建时的源码快照（与分块区间对应）
        std::vector<MarkdownPreviewChunkRange> ranges;
        std::size_t nextChunk = 0;                   // 下一个待解析分块下标
        int loadedLines = 0;                         // 已追加到预览控件的输出行数
        int targetLines = 0;                         // 重建（主题 / 尺寸变化）时需恢复到的已加载行数
        int nextBlockId = 1;
        int nextQuoteId = 1;
        int nextTableId = 0;
        std::size_t outlineCursor = 0;               // 已配对到的大纲条目游标
        MarkdownFootnoteState footnotes;
        bool footnotesAppended = false;
        std::shared_ptr<PreviewRenderStyle> style;   // 渲染上下文（主题 / 字体 / 宽度）
        MarkdownRenderOptions options;
        std::vector<MarkdownHeading> sourceHeadings; // 全文档源码标题
        PreviewScrollAnchor scrollAnchor;
        float previousOffset = 0.0f;
    };

    // ===================== 大文档预览懒加载（分块解析 + 按需追加） =====================

    /** @brief 触发预览懒加载的文档体积下限（字节）：超过后按块解析，滚动到附近再加载下一块。 */
    constexpr std::size_t kPreviewLazyThresholdBytes = 2 * 1024 * 1024;
    /** @brief 懒加载分块目标字节数：实际切点会吸附到安全块边界。 */
    constexpr std::size_t kPreviewLazyChunkBytes = 16 * 1024;

    /** @brief 预览转换上下文：主题配色、字体与排版宽度（分块懒加载时逐块复用）。 */
    struct App::PreviewRenderStyle
    {
        ZufyUI::Color surface;
        ZufyUI::Color textColor;
        ZufyUI::Color secondaryColor;
        ZufyUI::Color accentColor;
        ZufyUI::Color codeColor;
        ZufyUI::Color selectionColor;
        ThemeSyntaxColors syntax;
        PreviewTableStyle tableStyle;
        ZufyUI::FontSpec bodyFont;
        ZufyUI::FontSpec inlineMathFont;
        ZufyUI::FontSpec displayMathFont;
        ZufyUI::FontSpec monoFont;
        ZufyUI::FontSpec tableFont;
        ZufyUI::FontSpec tableCellFont;
        ZufyUI::FontSpec tableHeaderFont;
        ZufyUI::FontSpec tableCodeFont;
        ThemeConfig resolvedTheme;
        ZufyUI::Color checkedTaskColor;
        ZufyUI::Color previewFill;
        ZufyUI::Color previewLine;
        ZufyUI::Color codeCardFill;
        ZufyUI::Color codeCardBorder;
        uint32_t highlightRgb = 0;
        ZufyUI::Color highlightColor;
        ZufyUI::Color quoteFill;
        ZufyUI::Color quoteBar;
        float arrangedWidth = 0.0f;
        float fontScale = 1.0f;   // Ctrl+滚轮字号缩放比例（以默认 17px 为 1.0）
        TextLanguage language = TextLanguage::MARKDOWN;
        bool hasActiveInlineCard = false;
        float inlineCardHeight = 0.0f;
        /** @brief 用于折行后保留精确的源码边界。 */
        const std::string* markdown = nullptr;
    };

    /** @brief 预览模型转换结果：行号均为相对本次转换首行的偏移，由调用方决定整篇替换或追加。 */
    struct App::PreviewConverted
    {
        std::vector<std::vector<ZufyUI::TextRun>> lines;
        std::vector<PreviewEmbeddedImage> embeddedImages;
        std::vector<PreviewEmbeddedDiagram> embeddedDiagrams;
        std::vector<PreviewEmbeddedSequence> embeddedSequences;
        std::vector<PreviewEmbeddedMath> embeddedMath;
        std::vector<PreviewEmbeddedBullet> embeddedBullets;
        std::vector<PreviewEmbeddedCheckbox> embeddedCheckboxes;
        std::vector<PreviewEmbeddedCode> embeddedCodes;
        std::vector<PreviewRevealBlock> revealBlocks;
        std::vector<ZufyUI::RichLineBand> bands;
        std::vector<ZufyUI::RichTableGrid> grids;
        std::vector<float> lineMinHeights;
        std::vector<int> horizontalRuleLines;
        std::vector<PreviewTableGrid> tables;
        std::vector<std::wstring> plainLines;
        std::map<int, PreviewTaskMarker> taskMarkers;
        std::map<int, std::vector<PreviewLinkRange>> linkRanges;
        std::map<int, std::vector<PreviewMathRange>> mathRanges;
        std::map<int, PreviewMermaidRange> mermaidRanges;
        std::map<int, std::size_t> detailsMarkers;
        std::map<int, std::size_t> lineSourceOffsets;
        std::vector<OutlineEntry> headings;   // previewLine 为相对行号，sourceLine 为 -1
        int inlineCardLine = -1;
        bool hasInlineCard = false;
    };
}
