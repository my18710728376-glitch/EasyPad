#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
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
        /** @brief 该 Run 文本内容在 Markdown 源文档中的起始字节偏移；无法对应源码时为 npos。 */
        std::size_t sourceStart = std::string::npos;
        /** @brief 该 Run 文本内容在 Markdown 源文档中的结束字节偏移（开区间）；无法对应源码时为 npos。 */
        std::size_t sourceEnd = std::string::npos;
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
        /** @brief 该行源文本在 Markdown 中的起始字节偏移（用于所见即所得定位源块）；无文本行为 npos。 */
        std::size_t sourceStart = std::string::npos;
        /** @brief 该行源文本在 Markdown 中的结束字节偏移（开区间）；无文本行为 npos。 */
        std::size_t sourceEnd = std::string::npos;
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

    /** @brief Markdown 预览构建时的运行时选项（仅承载预览交互状态，不属于用户配置）。 */
    struct MarkdownRenderOptions
    {
        /** @brief 需要折叠的 `<details>` 标签字节偏移；不修改源码，仅影响预览内容。 */
        std::vector<std::size_t> collapsedDetails;
        /** @brief 所见即所得编辑时按源码保留软换行和可继续输入的空行。 */
        bool preserveLineBreaks = false;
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
     * @param options 运行时选项（仅 `<details>` 折叠状态）。
     * @details 支持标题、段落、强调、删除线、行内代码、链接、脚注、列表、任务列表、引用、
     *          代码块、表格、分隔线、数学公式、图片与 Mermaid 流程图；不输出原始 HTML，
     *          避免预览注入；任务列表、数学公式、图片与 Mermaid 作为核心能力始终启用。
     */
    std::wstring markdownPlainText(const std::string& source, const MarkdownRenderOptions& options,
        std::size_t chunkSize);
    bool updatePlainTail(PreviewDocument& model, const std::string& previous, const std::string& source);

    PreviewDocument buildMarkdownPreview(const std::string& utf8Markdown,
        const MarkdownRenderOptions& options = {});

    /**
     * @brief 按行列范围生成预览表格选区的剪贴板文本。
     * @details 列间用制表符、行间用 CRLF 以保留行列结构；单元格取渲染文本（不含 Markdown
     *          语法标记），合并单元格的被覆盖槽位留空以保持列对齐。
     */
    std::wstring buildPreviewTableCopyText(const PreviewTableGrid& table,
        int firstRow, int lastRow, int firstColumn, int lastColumn);

    /** @brief Markdown 预览分块的源码字节区间（UTF-8，左闭右开）。 */
    struct MarkdownPreviewChunkRange
    {
        std::size_t start = 0;
        std::size_t end = 0;
    };

    /** @brief 单块解析结果及供下一块接续的代码块 / 引用块编号计数器。 */
    struct MarkdownPreviewChunkModel
    {
        PreviewDocument document;
        int nextBlockId = 1;
        int nextQuoteId = 1;
    };

    /** @brief 单个脚注定义（供跨分块解析脚注引用编号与文末汇总区）。 */
    struct MarkdownFootnoteDef
    {
        std::wstring label;   // 已归一化的脚注标签（去首尾空白、合并空白、小写）
        std::string body;     // 定义正文 Markdown（已去除首行标签前缀与续行缩进，保留换行）
    };

    /** @brief 分块解析时跨块共享的脚注状态（由调用方持有并逐块传入）。 */
    struct MarkdownFootnoteState
    {
        std::unordered_map<std::wstring, int> labelIds;   // 归一化标签 -> 全局脚注编号（按首次引用顺序分配，1 起）
        std::vector<MarkdownFootnoteDef> defs;            // 全文档脚注定义（源码顺序，由 scanMarkdownFootnoteDefinitions 填充）
        std::vector<std::pair<std::wstring, int>> order;  // 首次引用顺序：(归一化标签, 全局编号)
    };

    /** @brief 脚注定义在源码中的位置及正文范围。 */
    struct MarkdownFootnoteSpan
    {
        std::size_t start = 0;         // 定义首行起始字节
        std::size_t bodyStart = 0;     // 正文起始字节（首行标签之后）
        std::size_t end = 0;           // 定义结束字节（不含）
    };

    /**
     * @brief 扫描源码中的脚注定义（支持多行缩进续行，与 md4c 脚注定义规则保持一致）。
     * @details 返回定义按源码顺序排列；正文按"首行余部 + 续行去缩进"拼接为可直接解析的 Markdown。
     */
    std::vector<MarkdownFootnoteSpan> scanMarkdownFootnoteDefinitions(
        const std::string& utf8Markdown, std::vector<MarkdownFootnoteDef>& defs);

    /** @brief 把脚注标签归一化（去首尾空白、内部连续空白折叠为单个空格、ASCII 小写）。 */
    std::wstring normalizeFootnoteLabel(const std::wstring& label);

    /**
     * @brief 渲染脚注汇总区（分隔线 + 按编号顺序排列的脚注定义行），供懒加载分块在文末按需生成。
     * @param orderedBodies 已按显示顺序（即脚注编号 1..N）排好的脚注正文 Markdown。
     */
    PreviewDocument buildMarkdownFootnoteSection(
        const std::vector<std::string>& orderedBodies,
        const MarkdownRenderOptions& options = {});

    /** @brief 按分块解析累积的引用顺序，生成文末脚注汇总区（无引用时返回空文档）。 */
    PreviewDocument buildMarkdownFootnoteSection(
        const MarkdownFootnoteState& state,
        const MarkdownRenderOptions& options = {});

    /**
     * @brief 将 Markdown 源码划分为连续、无重叠的分块字节区间（用于大文件按需渲染）。
     * @param utf8Markdown UTF-8 Markdown 源码（需已归一化为 LF）。
     * @param targetChunkBytes 目标块字节数，实际切点会就近吸附到安全空行边界。
     * @details 切点避开围栏代码块、数学公式、<details> 块及列表项内部，优先选择块边界。
     *          返回区间连续覆盖 [0, utf8Markdown.size())；空文本返回空数组。
     */
    std::vector<MarkdownPreviewChunkRange> planMarkdownPreviewChunks(
        const std::string& utf8Markdown, std::size_t targetChunkBytes = 16 * 1024);

    /**
     * @brief 解析单个源码分块，输出偏移与编号均为全文档坐标系下的值。
     * @details 内部按子串局部偏移处理 <details> 折叠状态，返回前统一平移回全局字节偏移；
     *          代码块 blockId 与引用 quoteId 从 firstBlockId / firstQuoteId 起递增，
     *          保留末尾空行（供与下一块合并时按块边界去重），块首可保留 enterBlock 产生的空行。
     */
    MarkdownPreviewChunkModel buildMarkdownPreviewChunk(const std::string& utf8Markdown,
        std::size_t startByte, std::size_t endByte,
        const MarkdownRenderOptions& options = {},
        int firstBlockId = 1, int firstQuoteId = 1,
        MarkdownFootnoteState* footnotes = nullptr);

    /** @brief 裁剪预览模型首尾空行，并同步修正表格/图片/Mermaid 的行索引。 */
    void trimPreviewDocumentBlanks(PreviewDocument& doc, bool trimLeading, bool trimTrailing);

    /**
     * @brief 将下一块解析模型并入累计模型（调用方需保证按源码顺序合并）。
     * @details 接缝处相邻空行去重；isLastChunk 为 true 时裁剪全文末尾空行，与整篇解析结果一致。
     */
    void appendPreviewDocumentChunk(PreviewDocument& target, PreviewDocument&& chunk,
        bool isLastChunk);

    /**
     * @brief 切换任务列表项源码中 `[ ]` / `[x]` 标记。
     * @param utf8Markdown 与预览构建时一致的 UTF-8 Markdown 源码。
     * @param markerOffset `PreviewLine::taskMarkerOffset` 给出的字节偏移。
     * @return 偏移指向 ' '、'x' 或 'X' 且已切换时返回 true。
     */
    bool toggleTaskMarkerAt(std::string& utf8Markdown, std::size_t markerOffset);
}
