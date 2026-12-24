#pragma once

#include <cstdint>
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
        BLANK,
        MATH_DISPLAY,   /**< 块级数学公式（居中显示）。 */
        IMAGE,          /**< 图片占位行（由预览控件加载并绘制图片）。 */
        MERMAID,        /**< Mermaid 流程图占位行（由预览控件绘制流程图）。 */
        FOOTNOTE,       /**< 文末脚注定义段落。 */
        DETAILS_SUMMARY /**< <details><summary> 折叠块标题行。 */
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
        /** @brief 数学公式内容（行内 / 块级公式）。 */
        bool math = false;
        /** @brief 任务列表复选框（☑ / ☐）。 */
        bool taskCheckbox = false;
        /** @brief 任务列表复选框已勾选。 */
        bool taskChecked = false;
        /** @brief 高亮写法 ==文字==。 */
        bool highlight = false;
        /** @brief 自定义文字颜色（<span style="color:...">）；0 表示未指定，否则为 0xRRGGBB。 */
        uint32_t textColor = 0;
        /** @brief 脚注引用标记（如 [1]）或脚注定义编号。 */
        bool footnoteRef = false;

        bool operator==(const PreviewInlineStyle& other) const = default;
    };

    /** @brief 一段带样式的预览文本。 */
    struct PreviewRun
    {
        std::wstring text;
        PreviewInlineStyle style;
        /** @brief 数学公式的原始 LaTeX 源码（仅数学 Run 非空，供界面排版使用）。 */
        std::wstring mathSource;
        /** @brief 数学公式在源文档中的完整范围（含定界符）；未定位时为 npos。 */
        std::size_t mathSourceStart = std::string::npos;
        std::size_t mathSourceEnd = std::string::npos;
        /** @brief 数学公式正文范围（不含定界符）。 */
        std::size_t mathContentStart = std::string::npos;
        std::size_t mathContentEnd = std::string::npos;
        /** @brief 是否为 $$...$$ 块级公式。 */
        bool mathDisplay = false;
        /** @brief 公式定界符是否跨行。 */
        bool mathMultiline = false;
        /** @brief 链接目标 URL（仅链接文本非空）。 */
        std::wstring linkUrl;
        /** @brief 链接标题（可选，来自 [text](url "title")）。 */
        std::wstring linkTitle;
    };

    /** @brief 预览中的一行。 */
    struct PreviewLine
    {
        PreviewLineStyle style = PreviewLineStyle::PARAGRAPH;
        int indent = 0;
        /** @brief 所属整块区域的标识（代码块共用同一 id，用于绘制背景带）。 */
        int blockId = -1;
        /** @brief 任务列表项源码中 `[ ]` 标记内字符（'x' / ' '）的字节偏移；非任务项为 npos。 */
        std::size_t taskMarkerOffset = std::string::npos;
        /** @brief 所属顶层引用块标识（同一引用块内所有行共用，供界面绘制连续包裹带）。 */
        int quoteId = -1;
        /** @brief 引用嵌套层级；0 表示不在引用内。 */
        int quoteDepth = 0;
        /** @brief DETAILS_SUMMARY 行对应 `<details>` 标签在源码中的字节偏移；其他行为 npos。 */
        std::size_t detailsOffset = std::string::npos;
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

    /** @brief 预览中的图片块（由界面按 source 加载并绘制）。 */
    struct PreviewImageBlock
    {
        /** @brief 占位行在 PreviewDocument::lines 中的索引。 */
        int line = 0;
        std::string source;
        std::string title;
        std::wstring alt;
    };

    /** @brief 预览中的 Mermaid 流程图代码块。 */
    struct PreviewMermaidBlock
    {
        /** @brief 占位行在 PreviewDocument::lines 中的索引。 */
        int line = 0;
        std::string source;
        /** @brief 整个围栏块在源文档中的字节范围（含围栏与末尾换行）。 */
        std::size_t sourceStart = std::string::npos;
        std::size_t sourceEnd = std::string::npos;
        /** @brief 围栏内源码的字节范围。 */
        std::size_t contentStart = std::string::npos;
        std::size_t contentEnd = std::string::npos;
    };

    /** @brief 完整的 Markdown 预览文档。 */
    struct PreviewDocument
    {
        std::vector<PreviewLine> lines;
        std::vector<PreviewTableGrid> tables;
        std::vector<PreviewImageBlock> images;
        std::vector<PreviewMermaidBlock> mermaid;
    };

    /** @brief Markdown 渲染功能独立开关（可逐项启用 / 禁用）。 */
    struct MarkdownRenderOptions
    {
        bool taskLists = true;   /**< 任务列表复选框。 */
        bool math = true;        /**< 数学公式（$...$ / $$...$$）。 */
        bool images = true;      /**< 图片展示。 */
        bool mermaid = true;     /**< Mermaid 流程图渲染。 */
        /** @brief 需要折叠的 `<details>` 标签字节偏移；不修改源码，仅影响预览内容。 */
        std::vector<std::size_t> collapsedDetails;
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
     * @param options 功能开关：任务列表、数学公式、图片与 Mermaid 可独立启用。
     * @details 支持标题、段落、强调、删除线、行内代码、链接、脚注、列表、任务列表、引用、
     *          代码块、表格、分隔线、数学公式、图片与 Mermaid 流程图；不输出原始 HTML，
     *          避免预览注入；禁用某项功能时保持标准 Markdown 文本行为。
     */
    PreviewDocument buildMarkdownPreview(const std::string& utf8Markdown,
        const MarkdownRenderOptions& options = {});

    /**
     * @brief 切换任务列表项源码中 `[ ]` / `[x]` 标记。
     * @param utf8Markdown 与预览构建时一致的 UTF-8 Markdown 源码。
     * @param markerOffset `PreviewLine::taskMarkerOffset` 给出的字节偏移。
     * @return 偏移指向 ' '、'x' 或 'X' 且已切换时返回 true。
     */
    bool toggleTaskMarkerAt(std::string& utf8Markdown, std::size_t markerOffset);
}
