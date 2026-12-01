#pragma once

#include <string>
#include <vector>

namespace notepad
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
        std::vector<PreviewRun> runs;
    };

    /** @brief 完整的 Markdown 预览文档。 */
    struct PreviewDocument
    {
        std::vector<PreviewLine> lines;
    };

    /**
     * @brief 使用 md4c 把 Markdown 解析为带样式的预览行。
     * @param utf8Markdown UTF-8 编码的 Markdown 文本。
     * @details 支持标题、段落、强调、行内代码、链接、列表、任务列表、引用、
     *          代码块、表格与分隔线；不输出原始 HTML，避免预览注入。
     */
    PreviewDocument buildMarkdownPreview(const std::string& utf8Markdown);
}
