#pragma once

#include <string>

namespace easypad
{
    /** @brief Markdown 导出为独立 HTML 的选项。 */
    struct HtmlExportOptions
    {
        std::string title;           /**< 文档标题；为空时取首个一级标题或 "EasyPad 文档"。 */
        bool dark = false;           /**< 是否使用深色主题配色。 */
        bool includeFooter = true;   /**< 是否在页尾附加生成说明。 */
    };

    /**
     * @brief 把 Markdown 文本转换为自包含的单文件 HTML。
     * @details 复用 MarkdownPreview 的解析模型，导出标题、段落、内联样式、列表、引用、代码块、
     *          表格（含合并单元格）、分割线、图片、脚注以及公式/Mermaid 源码块；
     *          所有文本均做 HTML 转义，不引入外部脚本或网络资源。
     */
    std::string exportMarkdownToHtml(const std::string& markdown,
        const HtmlExportOptions& options = {});
}
