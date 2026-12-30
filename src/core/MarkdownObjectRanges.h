#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace easypad
{
    /** @brief Markdown 中一个 Mermaid 围栏代码块的源码范围。 */
    struct MarkdownMermaidRange
    {
        std::size_t start = std::string::npos;          /**< 起始围栏行首字节偏移。 */
        std::size_t end = std::string::npos;            /**< 整个块结束偏移（含闭合围栏与行尾）。 */
        std::size_t contentStart = std::string::npos;   /**< 起始围栏下一行开头。 */
        std::size_t contentEnd = std::string::npos;     /**< 闭合围栏行开头（或文档末尾）。 */
        std::string source;                              /**< 围栏内源码，去掉末尾换行。 */
        std::string indent;                              /**< 起始围栏前的缩进。 */
        std::string eol = "\n";                          /**< 该块使用的换行符。 */
        bool closed = false;                             /**< 是否存在闭合围栏。 */
    };

    /** @brief Markdown 中一段数学公式的源码范围。 */
    struct MarkdownMathRange
    {
        std::size_t start = std::string::npos;          /**< 含定界符的起始偏移。 */
        std::size_t end = std::string::npos;            /**< 含定界符的结束偏移（开区间）。 */
        std::size_t contentStart = std::string::npos;   /**< 公式正文起始偏移。 */
        std::size_t contentEnd = std::string::npos;     /**< 公式正文结束偏移。 */
        bool display = false;                           /**< 是否为 $$...$$ 块级公式。 */
        bool multiline = false;                         /**< 定界符是否跨行。 */
        int line = 1;                                   /**< 起始行号（1 基）。 */
    };

    /** @brief 扫描顶层 Mermaid 围栏块（跳过普通代码块）。 */
    std::vector<MarkdownMermaidRange> scanMermaidBlocks(const std::string& markdown);

    /** @brief 扫描公式范围（跳过围栏代码块与行内代码）。 */
    std::vector<MarkdownMathRange> scanMathRanges(const std::string& markdown);

    /** @brief 查找包含指定偏移的 Mermaid 块（含围栏行）。 */
    bool findMermaidBlockAt(const std::string& markdown, std::size_t caret,
        MarkdownMermaidRange& out);

    /** @brief 查找包含指定偏移的数学公式（含定界符）。 */
    bool findMathRangeAt(const std::string& markdown, std::size_t caret,
        MarkdownMathRange& out);

    /** @brief 去掉源码首尾空白与末尾换行，供编辑器显示与写回。 */
    std::string trimMarkdownObjectSource(const std::string& source);

    /**
     * @brief 判断一行（不含行尾换行）是否仅由 Markdown 标记符号组成且没有正文。
     * @details 覆盖空引用（>、> >）、空标题（#、## ）、空无序 / 任务 / 有序列表项
     *          （-、- 、- [ ]、1.、1. ）等；纯空白行与分隔线（---、***）不算。
     */
    bool isMarkdownMarkerOnlyLine(std::string_view line);

    /** @brief 生成规范化数学公式源码（保留行内 / 块级与单行 / 多行风格）。 */
    std::string formatMathSource(const std::string& source, bool display, bool multiline,
        const std::string& eol = "\n");

    /** @brief 生成规范化 Mermaid 围栏块文本；不附带块后换行。 */
    std::string buildMermaidBlock(const std::string& source, const std::string& eol = "\n",
        const std::string& indent = {});

    /** @brief 可编辑 Markdown 源块类型（所见即所得模式按块编辑时显示中文标签）。 */
    enum class MarkdownEditBlockKind
    {
        PARAGRAPH,
        HEADING,
        LIST,
        QUOTE,
        CODE,
        TABLE,
        HORIZONTAL_RULE,
        FOOTNOTE
    };

    /** @brief 源码中的一个可编辑 Markdown 块（字节范围不含末尾换行）。 */
    struct MarkdownEditBlock
    {
        bool valid = false;
        MarkdownEditBlockKind kind = MarkdownEditBlockKind::PARAGRAPH;
        std::size_t start = std::string::npos;
        std::size_t end = std::string::npos;
    };

    /**
     * @brief 查找包含指定字节偏移的可编辑 Markdown 块（段落 / 标题 / 列表项 / 引用 / 代码 / 表格等）。
     * @param markdown UTF-8 Markdown 源码。
     * @param offset 源码字节偏移（通常来自预览行的 sourceStart）。
     * @details 返回块的首行行首到末行行尾（不含行尾换行符），替换该区间即可保留块间空行。
     */
    MarkdownEditBlock findEditableMarkdownBlockAt(const std::string& markdown, std::size_t offset);

    /** @brief 可直接行内编辑的普通文本源行：整行范围、隐藏的块级前缀与可编辑正文范围。 */
    struct MarkdownEditableLine
    {
        bool valid = false;
        MarkdownEditBlockKind kind = MarkdownEditBlockKind::PARAGRAPH;
        std::size_t lineStart = std::string::npos;      /**< 行首字节偏移。 */
        std::size_t lineEnd = std::string::npos;        /**< 行尾字节偏移（不含换行符）。 */
        std::size_t contentStart = std::string::npos;   /**< 去掉块级前缀后的正文起始偏移。 */
        std::string prefix;                             /**< 标题 / 列表 / 引用 / 任务 / 脚注的块级前缀。 */
    };

    /**
     * @brief 定位指定偏移所在的普通文本源行，供预览内联直接编辑使用。
     * @details 仅匹配单行普通文本（含标题 / 列表项 / 引用 / 脚注定义 / 段落行），
     *          不返回空白行、分隔线、代码块、表格或 Setext 下划线行。
     */
    MarkdownEditableLine findEditableMarkdownLineAt(const std::string& markdown, std::size_t offset);

    /** @brief 可精确局部编辑的行内片段类型（源码范围含标记符）。 */
    enum class MarkdownInlineEditKind
    {
        PLAIN,
        EMPHASIS,
        STRONG,
        STRIKETHROUGH,
        CODE,
        LINK,
        IMAGE,
        HIGHLIGHT,
        TEXT_COLOR,
        FOOTNOTE_REF,
        QUOTE
    };

    /** @brief 点击处对应的最小行内可编辑片段。 */
    struct MarkdownInlineEditSpan
    {
        bool valid = false;
        MarkdownInlineEditKind kind = MarkdownInlineEditKind::PLAIN;
        std::size_t start = std::string::npos;          /**< 含标记符的起始字节偏移。 */
        std::size_t end = std::string::npos;            /**< 含标记符的结束字节偏移（开区间）。 */
        std::size_t contentStart = std::string::npos;   /**< 去掉标记符后的内容起始偏移。 */
        std::size_t contentEnd = std::string::npos;     /**< 去掉标记符后的内容结束偏移。 */
    };

    /**
     * @brief 定位点击处所在的 Markdown 行内片段（普通文本 / 高亮 / 链接 / 粗体 / 斜体 / 行内代码 / 文字颜色）。
     * @param markdown UTF-8 Markdown 源码。
     * @param offset 点击处内容在源码中的字节偏移（来自预览 Run 的 sourceStart/sourceEnd 映射）。
     * @details 仅扫描 offset 所在的源行并排除标题 / 列表 / 引用等块级前缀；
     *          嵌套样式返回包含 offset 的最内层片段，源码范围包含全部标记符，便于只把该区域切换为源码。
     */
    MarkdownInlineEditSpan findMarkdownInlineEditSpanAt(const std::string& markdown, std::size_t offset);

    /** 输入到行尾的标记是否完整闭合，避免把尚未写完的双星号当成斜体。 */
    bool endsWithCompletedMarkdownSpan(const std::string& line);

    /** @brief 用命中的字形判定语法归属，普通文本只编辑当前视觉行中连续的原文。 */
    MarkdownInlineEditSpan resolveMarkdownInlineEdit(const std::string& markdown,
        std::size_t sourceStart, std::size_t sourceEnd, const std::wstring& rendered,
        std::size_t glyph, std::size_t caret, std::size_t& caretByte);

    /**
     * @brief 把预览 Run 的渲染文本边界映射回 Markdown 源码偏移。
     * @return 长度 = rendered.size() + 1，第 i 项为渲染文本第 i 个宽字符边界的源码字节偏移。
     * @details 自动跳过源码中的 Markdown 标记符 / 反斜杠转义 / 软换行与引用前缀，
     *          用于合并了多个源码片段的 Run 精确定位点击位置。
     */
    std::vector<std::size_t> mapRenderedTextToSource(const std::string& markdown,
        std::size_t sourceStart, std::size_t sourceEnd, const std::wstring& rendered);

    /** @brief 空行 / 行首继续退格时，把当前行合并到上一行末尾所需的源码编辑范围。 */
    struct MarkdownPreviousLineJoin
    {
        bool valid = false;
        std::size_t from = std::string::npos;   /**< 上一行行尾（含分隔换行符）起始偏移。 */
        std::size_t to = std::string::npos;     /**< 当前行行尾偏移（不含换行符）。 */
        std::size_t caret = std::string::npos;  /**< 合并后光标偏移：上一行原末尾。 */
    };

    /**
     * @brief 规划「当前行内容清空后继续退格，光标移到上一行末尾」的源码合并范围。
     * @details spanStart 必须落在当前行正文起点（去掉块级前缀），spanEnd 之后到行尾只能是空白；
     *          返回范围包含当前行整行及其前置换行符（以及块级前缀），删除后上一行与后续内容自然衔接。
     */
    MarkdownPreviousLineJoin findMarkdownPreviousLineJoin(const std::string& markdown,
        std::size_t spanStart, std::size_t spanEnd);

    /** @brief 用新源码重建原 Mermaid 块，保留缩进、换行符以及块后换行。 */
    std::string rebuildMermaidBlock(const std::string& markdown,
        const MarkdownMermaidRange& range, const std::string& source);
}
