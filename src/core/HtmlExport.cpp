#include "HtmlExport.h"

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "MarkdownPreview.h"
#include "TextUtils.h"

namespace easypad
{
    namespace
    {
        std::string EscapeHtml(const std::string& text)
        {
            std::string out;
            out.reserve(text.size() + 16);
            for (const char ch : text)
            {
                switch (ch)
                {
                case '&': out += "&amp;"; break;
                case '<': out += "&lt;"; break;
                case '>': out += "&gt;"; break;
                case '"': out += "&quot;"; break;
                case '\'': out += "&#39;"; break;
                default: out.push_back(ch); break;
                }
            }
            return out;
        }

        std::string EscapeWideHtml(const std::wstring& text)
        {
            return EscapeHtml(text::wideToUtf8(text));
        }

        bool IsSafeLinkUrl(const std::wstring& url)
        {
            std::string lower = text::wideToUtf8(url);
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch)
            {
                return static_cast<char>(std::tolower(ch));
            });
            while (!lower.empty() && (lower.front() == ' ' || lower.front() == '\t'))
            {
                lower.erase(lower.begin());
            }
            const auto allowed = [&lower](const char* prefix)
            {
                return lower.rfind(prefix, 0) == 0;
            };
            if (lower.empty())
            {
                return false;
            }
            if (allowed("http://") || allowed("https://") || allowed("mailto:") || allowed("#")
                || allowed("./") || allowed("../") || allowed("file://"))
            {
                return true;
            }
            // 相对路径（不包含冒号协议）允许导出为本地链接。
            return lower.find(':') == std::string::npos;
        }

        std::string RenderRuns(const std::vector<PreviewRun>& runs)
        {
            std::string out;
            for (const PreviewRun& run : runs)
            {
                if (run.style.codeLabel)
                {
                    continue;
                }
                if (run.style.math && !run.mathSource.empty())
                {
                    out += "<span class=\"math\">" + EscapeWideHtml(run.mathSource) + "</span>";
                    continue;
                }
                std::string piece = EscapeWideHtml(run.text);
                if (piece.empty())
                {
                    continue;
                }
                if (run.style.code)
                {
                    piece = "<code>" + piece + "</code>";
                }
                if (run.style.strong)
                {
                    piece = "<strong>" + piece + "</strong>";
                }
                if (run.style.emphasis)
                {
                    piece = "<em>" + piece + "</em>";
                }
                if (run.style.strikethrough)
                {
                    piece = "<del>" + piece + "</del>";
                }
                if (run.style.highlight)
                {
                    piece = "<mark>" + piece + "</mark>";
                }
                if (run.style.textColor != 0)
                {
                    char color[16];
                    std::snprintf(color, sizeof(color), "#%06X", run.style.textColor & 0xFFFFFF);
                    piece = "<span style=\"color:" + std::string(color) + "\">" + piece + "</span>";
                }
                if (run.style.link && !run.linkUrl.empty() && IsSafeLinkUrl(run.linkUrl))
                {
                    std::string href = EscapeWideHtml(run.linkUrl);
                    if (!run.linkTitle.empty())
                    {
                        piece = "<a href=\"" + href + "\" title=\"" + EscapeWideHtml(run.linkTitle)
                            + "\">" + piece + "</a>";
                    }
                    else
                    {
                        piece = "<a href=\"" + href + "\">" + piece + "</a>";
                    }
                }
                if (run.style.footnoteRef)
                {
                    piece = "<sup class=\"footnote-ref\">" + piece + "</sup>";
                }
                out += piece;
            }
            return out;
        }

        std::string DefaultCss(bool dark)
        {
            const char* bg = dark ? "#1b1e23" : "#ffffff";
            const char* fg = dark ? "#e6e8ec" : "#24292f";
            const char* muted = dark ? "#9aa3ad" : "#6b7280";
            const char* border = dark ? "#39414b" : "#d8dee4";
            const char* codeBg = dark ? "#262b33" : "#f6f8fa";
            const char* accent = dark ? "#7ab8ff" : "#2563eb";
            std::ostringstream css;
            css << "html{color-scheme:" << (dark ? "dark" : "light") << ";}"
                << "*{box-sizing:border-box;}"
                << "body{margin:0;padding:40px 20px;background:" << bg << ";color:" << fg
                << ";font-family:\"Segoe UI\",\"Microsoft YaHei\",\"PingFang SC\",sans-serif;"
                << "line-height:1.72;font-size:16px;}"
                << "main{max-width:880px;margin:0 auto;}"
                << "h1,h2,h3,h4,h5,h6{line-height:1.3;margin:1.5em 0 .6em;}"
                << "h1{font-size:2em;border-bottom:1px solid " << border << ";padding-bottom:.3em;}"
                << "h2{font-size:1.55em;border-bottom:1px solid " << border << ";padding-bottom:.25em;}"
                << "h3{font-size:1.3em;}h4{font-size:1.12em;}h5{font-size:1em;}h6{font-size:.9em;color:"
                << muted << ";}"
                << "p{margin:.8em 0;}a{color:" << accent << ";text-decoration:none;}"
                << "a:hover{text-decoration:underline;}"
                << "code{font-family:Consolas,\"Cascadia Code\",monospace;background:" << codeBg
                << ";padding:.15em .35em;border-radius:4px;font-size:.92em;}"
                << "pre{background:" << codeBg << ";border:1px solid " << border
                << ";border-radius:8px;padding:14px 16px;overflow:auto;line-height:1.5;}"
                << "pre code{background:transparent;padding:0;}"
                << "blockquote{margin:1em 0;padding:.2em 1em;border-left:4px solid " << accent
                << ";background:" << codeBg << ";border-radius:0 6px 6px 0;}"
                << "hr{border:0;border-top:1px solid " << border << ";margin:1.8em 0;}"
                << "table{border-collapse:collapse;margin:1em 0;width:100%;font-size:.96em;}"
                << "th,td{border:1px solid " << border << ";padding:7px 10px;vertical-align:top;}"
                << "th{background:" << codeBg << ";font-weight:600;}"
                << ".list-item{margin:.25em 0;}"
                << ".quote-line{margin:.25em 0;}"
                << ".math{font-family:Consolas,\"Cambria Math\",monospace;color:" << accent << ";}"
                << ".math-block{background:" << codeBg << ";border:1px solid " << border
                << ";border-radius:8px;padding:12px 14px;margin:1em 0;overflow:auto;"
                << "font-family:Consolas,\"Cambria Math\",monospace;color:" << accent << ";white-space:pre-wrap;}"
                << ".mermaid-source{background:" << codeBg << ";border:1px solid " << border
                << ";border-radius:8px;padding:12px 14px;overflow:auto;font-size:.9em;}"
                << "figure{margin:1.2em 0;text-align:center;}img{max-width:100%;height:auto;border-radius:8px;}"
                << "figcaption{color:" << muted << ";font-size:.88em;margin-top:.4em;}"
                << ".footnote{color:" << muted << ";font-size:.92em;}"
                << "footer{margin-top:2.5em;padding-top:1em;border-top:1px solid " << border
                << ";color:" << muted << ";font-size:.85em;}";
            return css.str();
        }

        void AppendTableHtml(std::string& html, const PreviewTableGrid& grid)
        {
            if (grid.rowCount <= 0 || grid.columnCount <= 0
                || grid.cells.size() < static_cast<std::size_t>(grid.rowCount * grid.columnCount))
            {
                return;
            }
            const int headerRows = std::max(0, std::min(grid.headerRows, grid.rowCount));
            const auto appendRow = [&html, &grid, headerRows](int row)
            {
                const bool header = row < headerRows;
                html += "<tr>";
                for (int column = 0; column < grid.columnCount; ++column)
                {
                    const PreviewTableCell& cell =
                        grid.cells[static_cast<std::size_t>(row * grid.columnCount + column)];
                    if (cell.covered)
                    {
                        continue;
                    }
                    html += header ? "<th" : "<td";
                    if (cell.hspan > 1)
                    {
                        html += " colspan=\"" + std::to_string(cell.hspan) + "\"";
                    }
                    if (cell.vspan > 1)
                    {
                        html += " rowspan=\"" + std::to_string(cell.vspan) + "\"";
                    }
                    const char* align = nullptr;
                    switch (cell.alignment)
                    {
                    case PreviewTableAlignment::LEFT: align = "left"; break;
                    case PreviewTableAlignment::CENTER: align = "center"; break;
                    case PreviewTableAlignment::RIGHT: align = "right"; break;
                    default: break;
                    }
                    if (align != nullptr)
                    {
                        html += " style=\"text-align:" + std::string(align) + "\"";
                    }
                    html += ">";
                    html += RenderRuns(cell.runs);
                    html += header ? "</th>" : "</td>";
                }
                html += "</tr>\n";
            };
            html += "<table>\n";
            if (headerRows > 0)
            {
                html += "<thead>\n";
                for (int row = 0; row < headerRows; ++row)
                {
                    appendRow(row);
                }
                html += "</thead>\n";
            }
            if (headerRows < grid.rowCount)
            {
                html += "<tbody>\n";
                for (int row = headerRows; row < grid.rowCount; ++row)
                {
                    appendRow(row);
                }
                html += "</tbody>\n";
            }
            html += "</table>\n";
        }

        std::string HeadingTag(PreviewLineStyle style)
        {
            switch (style)
            {
            case PreviewLineStyle::HEADING_1: return "h1";
            case PreviewLineStyle::HEADING_2: return "h2";
            case PreviewLineStyle::HEADING_3: return "h3";
            case PreviewLineStyle::HEADING_4: return "h4";
            case PreviewLineStyle::HEADING_5: return "h5";
            case PreviewLineStyle::HEADING_6: return "h6";
            default: return {};
            }
        }
    }

    std::string exportMarkdownToHtml(const std::string& markdown, const HtmlExportOptions& options)
    {
        const PreviewDocument document = buildMarkdownPreview(markdown);
        std::string title = options.title;
        if (title.empty())
        {
            for (const PreviewLine& line : document.lines)
            {
                if (line.style == PreviewLineStyle::HEADING_1)
                {
                    for (const PreviewRun& run : line.runs)
                    {
                        title += text::wideToUtf8(run.text);
                    }
                    if (!title.empty())
                    {
                        break;
                    }
                }
            }
        }
        if (title.empty())
        {
            title = "EasyPad 文档";
        }

        std::string html;
        html += "<!DOCTYPE html>\n<html lang=\"zh-CN\">\n<head>\n<meta charset=\"utf-8\">\n";
        html += "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n";
        html += "<title>" + EscapeHtml(title) + "</title>\n";
        html += "<style>\n" + DefaultCss(options.dark) + "\n</style>\n</head>\n<body>\n<main>\n";

        // 行索引 → 表格 / 图片 / Mermaid 块查找表
        const auto imageAtLine = [&document](int line) -> const PreviewImageBlock*
        {
            for (const PreviewImageBlock& block : document.images)
            {
                if (block.line == line)
                {
                    return &block;
                }
            }
            return nullptr;
        };
        const auto mermaidAtLine = [&document](int line) -> const PreviewMermaidBlock*
        {
            for (const PreviewMermaidBlock& block : document.mermaid)
            {
                if (block.line == line)
                {
                    return &block;
                }
            }
            return nullptr;
        };

        int lineIndex = 0;
        const int lineCount = static_cast<int>(document.lines.size());
        while (lineIndex < lineCount)
        {
            // 表格块（占多行）
            const PreviewTableGrid* table = nullptr;
            for (const PreviewTableGrid& grid : document.tables)
            {
                if (grid.firstLine == lineIndex)
                {
                    table = &grid;
                    break;
                }
            }
            if (table != nullptr)
            {
                AppendTableHtml(html, *table);
                lineIndex += std::max(1, table->rowCount);
                continue;
            }

            const PreviewLine& line = document.lines[static_cast<std::size_t>(lineIndex)];
            if (line.style == PreviewLineStyle::BLANK)
            {
                ++lineIndex;
                continue;
            }
            if (line.style == PreviewLineStyle::HORIZONTAL_RULE)
            {
                html += "<hr>\n";
                ++lineIndex;
                continue;
            }
            if (line.style == PreviewLineStyle::MATH_DISPLAY)
            {
                std::string latex;
                for (const PreviewRun& run : line.runs)
                {
                    if (!run.mathSource.empty())
                    {
                        latex = text::wideToUtf8(run.mathSource);
                        break;
                    }
                    latex += text::wideToUtf8(run.text);
                }
                html += "<div class=\"math-block\">" + EscapeHtml(latex) + "</div>\n";
                ++lineIndex;
                continue;
            }
            if (const PreviewImageBlock* image = imageAtLine(lineIndex))
            {
                html += "<figure><img src=\"" + EscapeHtml(image->source) + "\" alt=\""
                    + EscapeWideHtml(image->alt) + "\"";
                if (!image->title.empty())
                {
                    html += " title=\"" + EscapeHtml(image->title) + "\"";
                }
                html += ">";
                if (!image->title.empty())
                {
                    html += "<figcaption>" + EscapeHtml(image->title) + "</figcaption>";
                }
                html += "</figure>\n";
                ++lineIndex;
                continue;
            }
            if (const PreviewMermaidBlock* mermaid = mermaidAtLine(lineIndex))
            {
                html += "<pre class=\"mermaid-source\"><code>"
                    + EscapeHtml(mermaid->source) + "</code></pre>\n";
                ++lineIndex;
                continue;
            }

            const std::string heading = HeadingTag(line.style);
            if (!heading.empty())
            {
                html += "<" + heading + ">" + RenderRuns(line.runs) + "</" + heading + ">\n";
                ++lineIndex;
                continue;
            }
            if (line.style == PreviewLineStyle::CODE)
            {
                const int blockId = line.blockId;
                std::string code;
                while (lineIndex < lineCount
                    && document.lines[static_cast<std::size_t>(lineIndex)].style
                        == PreviewLineStyle::CODE
                    && document.lines[static_cast<std::size_t>(lineIndex)].blockId == blockId)
                {
                    if (!code.empty())
                    {
                        code += "\n";
                    }
                    for (const PreviewRun& run : document.lines[static_cast<std::size_t>(lineIndex)].runs)
                    {
                        if (!run.style.codeLabel)
                        {
                            code += EscapeWideHtml(run.text);
                        }
                    }
                    ++lineIndex;
                }
                html += "<pre><code>" + code + "</code></pre>\n";
                continue;
            }
            if (line.style == PreviewLineStyle::PARAGRAPH)
            {
                std::string paragraph;
                while (lineIndex < lineCount
                    && document.lines[static_cast<std::size_t>(lineIndex)].style
                        == PreviewLineStyle::PARAGRAPH)
                {
                    if (!paragraph.empty())
                    {
                        paragraph += "\n";
                    }
                    paragraph += RenderRuns(document.lines[static_cast<std::size_t>(lineIndex)].runs);
                    ++lineIndex;
                }
                html += "<p>" + paragraph + "</p>\n";
                continue;
            }
            if (line.style == PreviewLineStyle::LIST_ITEM)
            {
                const int indent = std::max(0, line.indent);
                html += "<div class=\"list-item\" style=\"margin-left:" + std::to_string(indent * 1.6)
                    + "em\">" + RenderRuns(line.runs) + "</div>\n";
                ++lineIndex;
                continue;
            }
            if (line.style == PreviewLineStyle::QUOTE)
            {
                const int depth = std::max(1, line.quoteDepth);
                std::string content = RenderRuns(line.runs);
                const std::size_t firstVisible = content.find_first_not_of(" \t\r\n");
                if (firstVisible != std::string::npos)
                {
                    content.erase(0, firstVisible);
                }
                else
                {
                    content.clear();
                }
                while (!content.empty() && (content.back() == ' ' || content.back() == '\r'
                    || content.back() == '\n'))
                {
                    content.pop_back();
                }
                for (int i = 0; i < depth; ++i)
                {
                    html += "<blockquote>";
                }
                html += content;
                for (int i = 0; i < depth; ++i)
                {
                    html += "</blockquote>";
                }
                html += "\n";
                ++lineIndex;
                continue;
            }
            if (line.style == PreviewLineStyle::FOOTNOTE)
            {
                html += "<p class=\"footnote\">" + RenderRuns(line.runs) + "</p>\n";
                ++lineIndex;
                continue;
            }
            if (line.style == PreviewLineStyle::DETAILS_SUMMARY)
            {
                html += "<details open><summary>" + RenderRuns(line.runs) + "</summary></details>\n";
                ++lineIndex;
                continue;
            }
            // TABLE / MERMAID 占位行等：输出纯文本段落兜底
            html += "<p>" + RenderRuns(line.runs) + "</p>\n";
            ++lineIndex;
        }

        if (options.includeFooter)
        {
            html += "<footer>由 EasyPad 导出</footer>\n";
        }
        html += "</main>\n</body>\n</html>\n";
        return html;
    }
}
