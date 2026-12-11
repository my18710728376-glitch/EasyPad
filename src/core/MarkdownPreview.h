#pragma once

#include <string>
#include <vector>

namespace easypad
{
    /** @brief 预览行的块级样式，界面据此选择字号/颜色。 */
    enum class PreviewLineStyle
    {
        PARAGRAPH,
        HEADING_1,
        HEADING_2,
        HEADING_3,
        HEADING_4,
        HEADING_5,
        HEADING_6,
        LIST_ITEM,
        QUOTE,
        CODE,
        TABLE,
        TABLE_HEADER,
        HORIZONTAL_RULE,
        BLANK
    };

    /** @brief 预览文本片段的内联样式（可叠加）。 */
    struct PreviewInlineStyle
    {
        bool strong = false;
        bool emphasis = false;
        bool code = false;
        bool link = false;
        bool strikethrough = false;
        bool marker = false;
        // 代码块内的词法着色（仅代码块使用）。
        bool codeKeyword = false;
        bool codeString = false;
        bool codeComment = false;
        bool codeNumber = false;
        bool codeProperty = false;
        /** @brief 代码块左上角的语言标识行。 */
        bool codeLabel = false;

        bool operator==(const PreviewInlineStyle& other) const = default;
    };

    /** @brief 一段带样式的预览文本。 */
    struct PreviewRun
    {
        std::wstring text;
        PreviewInlineStyle style;
    };

    /** @brief 预览中的一行。 */
    struct PreviewLine
    {
        PreviewLineStyle style = PreviewLineStyle::PARAGRAPH;
        int indent = 0;
        /** @brief 所属整块区域的标识（代码块共用同一 id，用于绘制背景带）。 */
        int blockId = -1;
        std::vector<PreviewRun> runs;
    };

    /** @brief 预览表格列的对齐方式（与源 Markdown 分隔行一致）。 */
    enum class PreviewTableAlignment
    {
        DEFAULT,
        LEFT,
        CENTER,
        RIGHT
    };

    /** @brief 预览表格的一个单元格（合并信息与内联样式由解析阶段给出）。 */
    struct PreviewTableCell
    {
        std::vector<PreviewRun> runs;
        PreviewTableAlignment alignment = PreviewTableAlignment::DEFAULT;
        int hspan = 1;
        int vspan = 1;
        /** @brief 被左侧/上方合并单元格覆盖的占位槽位。 */
        bool covered = false;
    };

    /** @brief 预览表格的矢量网格描述：由界面按行列几何绘制连续边框。 */
    struct PreviewTableGrid
    {
        /** @brief 表格首行在 PreviewDocument::lines 中的索引。 */
        int firstLine = 0;
        int rowCount = 0;
        int headerRows = 0;
        int columnCount = 0;
        /** @brief 行首前缀字符数（引用等），网格从其右侧开始。 */
        int prefixChars = 0;
        /** @brief 列边界的显示单元偏移（CJK 占 2 格），大小 = columnCount + 1。 */
        std::vector<int> columnCells;
        /**
         * @brief 每行每列的起始字符索引，大小 = rowCount * (columnCount + 1)。
         * @details 各行按自身内容补齐空格，列边界的字符位置逐行不同；界面据此把线条
         *          画在真实排版位置上，保证单元格内容不会被相邻列吞并。
         */
        std::vector<int> rowCellChars;
        /** @brief 横线可见性，(rowCount + 1) * columnCount，按 row * columnCount + column 索引。 */
        std::vector<unsigned char> horizontal;
        /** @brief 竖线可见性，rowCount * (columnCount + 1)，按 row * (columnCount + 1) + boundary 索引。 */
        std::vector<unsigned char> vertical;
        /** @brief 结构化单元格，大小 = rowCount * columnCount；供界面重绘表格与追加行列使用。 */
        std::vector<PreviewTableCell> cells;
        /** @brief 该表格在源文档中的字节范围（含末尾换行）；未定位时为 npos。 */
        std::size_t sourceStart = std::string::npos;
        std::size_t sourceEnd = std::string::npos;
    };

    /** @brief 完整的 Markdown 预览文档。 */
    struct PreviewDocument
    {
        std::vector<PreviewLine> lines;
        std::vector<PreviewTableGrid> tables;
    };

    /** @brief 文档大纲中的一条标题。 */
    struct MarkdownHeading
    {
        int level = 1;          /**< 标题层级 1..6。 */
        std::wstring text;      /**< 去掉 # 前缀与收尾 # 后的标题文本。 */
        int line = 0;           /**< 标题在源码中的 0 基行号。 */
    };

    /**
     * @brief 扫描 Markdown 源码，按出现顺序提取 ATX 标题（# ~ ######）。
     * @details 忽略围栏代码块内的伪标题；不解析 Setext 标题与 HTML。
     */
    std::vector<MarkdownHeading> extractMarkdownHeadings(const std::string& utf8Markdown);

    /**
     * @brief 使用 md4c 把 Markdown 解析为带样式的预览行。
     * @param utf8Markdown UTF-8 编码的 Markdown 文本。
     * @details 支持标题、段落、强调、行内代码、链接、列表、任务列表、引用、
     *          代码块、表格与分隔线；不输出原始 HTML，避免预览注入。
     */
    PreviewDocument buildMarkdownPreview(const std::string& utf8Markdown);
}
