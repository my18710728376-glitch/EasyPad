#include "MarkdownInsertService.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string_view>
#include <utility>

namespace easypad
{
    namespace
    {
        /** @brief 一行文本在源文件中的范围；内容不含 \r\n。 */
        struct LineSpan
        {
            std::size_t begin = 0;
            std::size_t contentEnd = 0;
            bool hasCarriageReturn = false;
            std::size_t next = 0;
        };

        std::vector<LineSpan> splitLines(const std::string& text)
        {
            std::vector<LineSpan> lines;
            std::size_t begin = 0;
            while (true)
            {
                const std::size_t newline = text.find('\n', begin);
                LineSpan line;
                line.begin = begin;
                line.contentEnd = newline == std::string::npos ? text.size() : newline;
                if (line.contentEnd > begin && text[line.contentEnd - 1] == '\r')
                {
                    --line.contentEnd;
                    line.hasCarriageReturn = true;
                }
                line.next = newline == std::string::npos ? text.size() + 1 : newline + 1;
                lines.push_back(line);
                if (newline == std::string::npos)
                {
                    break;
                }
                begin = newline + 1;
            }
            return lines;
        }

        std::string trim(const std::string& value)
        {
            std::size_t begin = 0;
            std::size_t end = value.size();
            while (begin < end && (value[begin] == ' ' || value[begin] == '\t'))
            {
                ++begin;
            }
            while (end > begin && (value[end - 1] == ' ' || value[end - 1] == '\t'))
            {
                --end;
            }
            return value.substr(begin, end - begin);
        }

        bool hasUnescapedPipe(const std::string& line)
        {
            for (std::size_t i = 0; i < line.size(); ++i)
            {
                if (line[i] == '\\')
                {
                    ++i;
                    continue;
                }
                if (line[i] == '|')
                {
                    return true;
                }
            }
            return false;
        }

        /** @brief 按未转义的 | 拆分单元格，并去掉首尾空单元。 */
        std::vector<std::string> splitCells(const std::string& line)
        {
            std::vector<std::string> cells;
            std::string current;
            for (std::size_t i = 0; i < line.size(); ++i)
            {
                const char ch = line[i];
                if (ch == '\\' && i + 1 < line.size() && line[i + 1] == '|')
                {
                    current += '|';
                    ++i;
                    continue;
                }
                if (ch == '|')
                {
                    cells.push_back(trim(current));
                    current.clear();
                    continue;
                }
                current += ch;
            }
            cells.push_back(trim(current));

            if (!cells.empty() && cells.front().empty())
            {
                cells.erase(cells.begin());
            }
            if (!cells.empty() && cells.back().empty())
            {
                cells.pop_back();
            }
            return cells;
        }

        /** @brief 解析分隔行单元格（:--- / :---: / ---:）。 */
        bool parseDelimiterCell(const std::string& raw, TableAlignment& alignment)
        {
            const std::string cell = trim(raw);
            if (cell.empty())
            {
                return false;
            }

            std::size_t index = 0;
            const bool leftColon = cell[index] == ':';
            if (leftColon)
            {
                ++index;
            }
            const std::size_t dashesBegin = index;
            while (index < cell.size() && cell[index] == '-')
            {
                ++index;
            }
            if (index == dashesBegin)
            {
                return false;
            }
            const bool rightColon = index < cell.size() && cell[index] == ':';
            if (rightColon)
            {
                ++index;
            }
            if (index != cell.size())
            {
                return false;
            }

            if (leftColon && rightColon)
            {
                alignment = TableAlignment::CENTER;
            }
            else if (leftColon)
            {
                alignment = TableAlignment::LEFT;
            }
            else if (rightColon)
            {
                alignment = TableAlignment::RIGHT;
            }
            else
            {
                alignment = TableAlignment::DEFAULT;
            }
            return true;
        }

        /** @brief 隐形合并标记：U+2063（横向）、U+2062（纵向）。 */
        const std::string& hMarkerUtf8()
        {
            static const std::string marker = "\xE2\x81\xA3";
            return marker;
        }

        const std::string& vMarkerUtf8()
        {
            static const std::string marker = "\xE2\x81\xA2";
            return marker;
        }

        /** @brief 估算 UTF-8 文本的显示宽度（CJK 按 2 列计；合并标记按 0 列计）。 */
        int displayWidth(const std::string& text)
        {
            int width = 0;
            for (std::size_t i = 0; i < text.size();)
            {
                const unsigned char byte = static_cast<unsigned char>(text[i]);
                std::uint32_t codePoint = byte;
                std::size_t length = 1;
                if ((byte & 0xE0) == 0xC0)
                {
                    codePoint = byte & 0x1F;
                    length = 2;
                }
                else if ((byte & 0xF0) == 0xE0)
                {
                    codePoint = byte & 0x0F;
                    length = 3;
                }
                else if ((byte & 0xF8) == 0xF0)
                {
                    codePoint = byte & 0x07;
                    length = 4;
                }
                if (i + length > text.size())
                {
                    length = 1;
                    codePoint = byte;
                }
                for (std::size_t k = 1; k < length; ++k)
                {
                    codePoint = (codePoint << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
                }
                if (codePoint == 0x2062 || codePoint == 0x2063)
                {
                    i += length;
                    continue;
                }
                width += codePoint >= 0x1100 ? 2 : 1;
                i += length;
            }
            return width;
        }

        std::string alignmentCell(TableAlignment alignment, int width)
        {
            const int w = std::max(width, 3);
            switch (alignment)
            {
            case TableAlignment::LEFT:
                return ":" + std::string(static_cast<std::size_t>(w - 1), '-');
            case TableAlignment::CENTER:
                return ":" + std::string(static_cast<std::size_t>(w - 2), '-') + ":";
            case TableAlignment::RIGHT:
                return std::string(static_cast<std::size_t>(w - 1), '-') + ":";
            case TableAlignment::DEFAULT:
            default:
                return std::string(static_cast<std::size_t>(w), '-');
            }
        }

        std::vector<std::string> splitCodeLines(const std::string& code)
        {
            std::vector<std::string> lines;
            std::size_t begin = 0;
            while (begin <= code.size())
            {
                const std::size_t newline = code.find('\n', begin);
                if (newline == std::string::npos)
                {
                    lines.push_back(code.substr(begin));
                    break;
                }
                lines.push_back(code.substr(begin, newline - begin));
                begin = newline + 1;
                if (begin == code.size())
                {
                    break;
                }
            }
            return lines;
        }

        /** @brief 单元格内容与其隐含的跨行/跨列数。 */
        struct CellSpanInfo
        {
            std::string text;
            int hspan = 1;
            int vspan = 1;
        };

        /** @brief 剥离单元格末尾的隐形合并标记，并换算跨行/跨列数。 */
        CellSpanInfo parseCellSpan(const std::string& raw)
        {
            CellSpanInfo info;
            info.text = raw;
            bool consumed = true;
            while (consumed)
            {
                consumed = false;
                if (info.text.size() >= hMarkerUtf8().size()
                    && info.text.compare(info.text.size() - hMarkerUtf8().size(),
                        hMarkerUtf8().size(), hMarkerUtf8()) == 0)
                {
                    info.text.resize(info.text.size() - hMarkerUtf8().size());
                    ++info.hspan;
                    consumed = true;
                }
                else if (info.text.size() >= vMarkerUtf8().size()
                    && info.text.compare(info.text.size() - vMarkerUtf8().size(),
                        vMarkerUtf8().size(), vMarkerUtf8()) == 0)
                {
                    info.text.resize(info.text.size() - vMarkerUtf8().size());
                    ++info.vspan;
                    consumed = true;
                }
            }
            return info;
        }

        /** @brief 按合并信息重建单元格覆盖标记（被覆盖槽位内容清空）。 */
        void rebuildCoverage(TableGrid& grid)
        {
            const int rows = static_cast<int>(grid.cells.size());
            for (std::vector<TableGridCell>& row : grid.cells)
            {
                for (TableGridCell& cell : row)
                {
                    cell.covered = false;
                }
            }
            for (int r = 0; r < rows; ++r)
            {
                for (int c = 0; c < grid.columns; ++c)
                {
                    TableGridCell& cell = grid.cells[r][c];
                    if (cell.covered)
                    {
                        continue;
                    }
                    cell.hspan = std::clamp(cell.hspan, 1, grid.columns - c);
                    cell.vspan = std::clamp(cell.vspan, 1, rows - r);
                    for (int rr = r; rr < r + cell.vspan; ++rr)
                    {
                        for (int cc = c; cc < c + cell.hspan; ++cc)
                        {
                            if (rr == r && cc == c)
                            {
                                continue;
                            }
                            TableGridCell& slot = grid.cells[rr][cc];
                            slot.text.clear();
                            slot.hspan = 1;
                            slot.vspan = 1;
                            slot.covered = true;
                        }
                    }
                }
            }
        }

        /** @brief 查找覆盖指定槽位的锚点单元格。 */
        bool findAnchorAt(const TableGrid& grid, int row, int column,
            int& anchorRow, int& anchorColumn)
        {
            const int rows = static_cast<int>(grid.cells.size());
            for (int r = 0; r <= row && r < rows; ++r)
            {
                for (int c = 0; c <= column && c < grid.columns; ++c)
                {
                    const TableGridCell& cell = grid.cells[r][c];
                    if (cell.covered)
                    {
                        continue;
                    }
                    if (row < r + cell.vspan && column < c + cell.hspan)
                    {
                        anchorRow = r;
                        anchorColumn = c;
                        return true;
                    }
                }
            }
            return false;
        }
    }

    const std::vector<CodeLanguageOption>& codeLanguageOptions()
    {
        static const std::vector<CodeLanguageOption> options = {
            { L"纯文本", "plain" },
            { L"C", "c" },
            { L"C++", "cpp" },
            { L"C#", "csharp" },
            { L"Java", "java" },
            { L"Python", "python" },
            { L"JavaScript", "javascript" },
            { L"TypeScript", "typescript" },
            { L"Go", "go" },
            { L"Rust", "rust" },
            { L"SQL", "sql" },
            { L"JSON", "json" },
            { L"YAML", "yaml" },
            { L"HTML", "html" },
            { L"CSS", "css" },
            { L"Bash", "bash" },
            { L"Markdown", "markdown" }
        };
        return options;
    }

    const std::vector<DiagramTemplate>& diagramTemplates()
    {
        static const std::vector<DiagramTemplate> templates = {
            { L"流程图", R"Mermaid(```mermaid
flowchart TD
    A[开始] --> B{是否通过}
    B -->|是| C[结束]
    B -->|否| D[调整参数]
    subgraph Core [核心处理]
        D --> A
    end
```)Mermaid" },
            { L"时序图", R"Mermaid(```mermaid
sequenceDiagram
    participant U as 用户
    participant E as 编辑器
    U->>E: 输入内容
    E-->>U: 实时预览
```)Mermaid" },
            { L"甘特图", R"Mermaid(```mermaid
gantt
    title 项目计划
    dateFormat YYYY-MM-DD
    section 需求
    需求分析 :done, a1, 2026-01-01, 3d
    方案设计 :active, a2, after a1, 4d
    section 开发
    功能开发 :b1, after a2, 8d
    测试验收 :b2, after b1, 4d
```)Mermaid" },
            { L"类图", R"Mermaid(```mermaid
classDiagram
    class Animal {
        +String name
        +eat()
    }
    class Dog {
        +bark()
    }
    Animal <|-- Dog
```)Mermaid" },
            { L"状态图", R"Mermaid(```mermaid
stateDiagram-v2
    [*] --> Pending
    Pending --> Processing: 开始
    Processing --> Done: 完成
    Processing --> Cancelled: 取消
    Done --> [*]
    Cancelled --> [*]
```)Mermaid" },
            { L"饼图", R"Mermaid(```mermaid
pie
    title 占比分布
    "前端" : 45
    "后端" : 35
    "测试" : 20
```)Mermaid" },
            { L"思维导图", R"Mermaid(```mermaid
mindmap
  root((主题))
    分支一
      子项 A
      子项 B
    分支二
      子项 C
```)Mermaid" },
            { L"实体关系图", R"Mermaid(```mermaid
erDiagram
    CUSTOMER ||--o{ ORDER : 下单
    ORDER ||--|{ ORDER_ITEM : 包含
    CUSTOMER {
        string id
        string name
    }
    ORDER {
        string id
        string created_at
    }
```)Mermaid" }
        };
        return templates;
    }

    std::string formatMarkdownTable(const std::vector<std::vector<std::string>>& rows,
        const std::vector<TableAlignment>& alignments, const std::string& eol)
    {
        const std::size_t columnCount = std::max<std::size_t>({ 1, alignments.size(),
            [&rows]()
            {
                std::size_t count = 0;
                for (const std::vector<std::string>& row : rows)
                {
                    count = std::max(count, row.size());
                }
                return count;
            }() });

        std::vector<int> widths(columnCount, 3);
        for (const std::vector<std::string>& row : rows)
        {
            for (std::size_t column = 0; column < columnCount && column < row.size(); ++column)
            {
                widths[column] = std::max(widths[column], displayWidth(row[column]));
            }
        }

        auto buildRow = [columnCount, &widths](const std::vector<std::string>& row,
            const std::vector<std::string>* separatorCells)
        {
            std::string line = "|";
            for (std::size_t column = 0; column < columnCount; ++column)
            {
                const std::string cell = column < row.size() ? row[column] : std::string();
                if (separatorCells != nullptr && column < separatorCells->size())
                {
                    line += " " + (*separatorCells)[column] + " |";
                    continue;
                }
                const int pad = std::max(0, widths[column] - displayWidth(cell));
                line += " " + cell + std::string(static_cast<std::size_t>(pad), ' ') + " |";
            }
            return line;
        };

        std::vector<std::string> separatorCells;
        separatorCells.reserve(columnCount);
        for (std::size_t column = 0; column < columnCount; ++column)
        {
            const TableAlignment alignment = column < alignments.size()
                ? alignments[column]
                : TableAlignment::DEFAULT;
            separatorCells.push_back(alignmentCell(alignment, widths[column]));
        }

        const std::vector<std::string> emptyRow(columnCount);
        std::string result;
        result += buildRow(rows.empty() ? emptyRow : rows.front(), nullptr);
        result += eol;
        result += buildRow(emptyRow, &separatorCells);
        for (std::size_t index = 1; index < rows.size(); ++index)
        {
            result += eol;
            result += buildRow(rows[index], nullptr);
        }
        return result;
    }

    std::string buildMarkdownTable(const TableSpec& spec, const std::string& eol)
    {
        const int columns = std::clamp(spec.columns, 1, 12);
        const int rows = std::clamp(spec.rows, 2, 20);

        std::vector<std::vector<std::string>> data;
        data.reserve(static_cast<std::size_t>(rows));
        std::vector<std::string> header;
        header.reserve(static_cast<std::size_t>(columns));
        for (int column = 0; column < columns; ++column)
        {
            header.push_back("列 " + std::to_string(column + 1));
        }
        data.push_back(std::move(header));
        for (int row = 1; row < rows; ++row)
        {
            data.emplace_back(static_cast<std::size_t>(columns), std::string());
        }

        return formatMarkdownTable(data, std::vector<TableAlignment>(
            static_cast<std::size_t>(columns), spec.alignment), eol);
    }

    namespace
    {
        std::string TrimDelimitedCell(const std::string& value)
        {
            std::size_t first = 0;
            std::size_t last = value.size();
            while (first < last && (value[first] == ' ' || value[first] == '\t'))
            {
                ++first;
            }
            while (last > first && (value[last - 1] == ' ' || value[last - 1] == '\t'))
            {
                --last;
            }
            return value.substr(first, last - first);
        }

        void ReplaceAllInCell(std::string& text, const std::string& from, const std::string& to)
        {
            if (from.empty())
            {
                return;
            }
            std::size_t pos = 0;
            while ((pos = text.find(from, pos)) != std::string::npos)
            {
                text.replace(pos, from.size(), to);
                pos += to.size();
            }
        }

        std::vector<std::vector<std::string>> ParseDelimitedRows(const std::string& text,
            char delimiter)
        {
            std::vector<std::vector<std::string>> rows;
            std::vector<std::string> row;
            std::string cell;
            bool inQuotes = false;
            for (std::size_t i = 0; i < text.size(); ++i)
            {
                const char ch = text[i];
                if (inQuotes)
                {
                    if (ch == '"')
                    {
                        if (i + 1 < text.size() && text[i + 1] == '"')
                        {
                            cell.push_back('"');
                            ++i;
                        }
                        else
                        {
                            inQuotes = false;
                        }
                    }
                    else
                    {
                        cell.push_back(ch);
                    }
                    continue;
                }
                if (ch == '"' && cell.empty())
                {
                    inQuotes = true;
                    continue;
                }
                if (ch == delimiter)
                {
                    row.push_back(TrimDelimitedCell(cell));
                    cell.clear();
                    continue;
                }
                if (ch == '\r' || ch == '\n')
                {
                    if (ch == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
                    {
                        ++i;
                    }
                    row.push_back(TrimDelimitedCell(cell));
                    cell.clear();
                    const bool emptyLine = row.size() == 1 && row.front().empty();
                    if (!emptyLine)
                    {
                        rows.push_back(row);
                    }
                    row.clear();
                    continue;
                }
                cell.push_back(ch);
            }
            if (!cell.empty() || !row.empty())
            {
                row.push_back(TrimDelimitedCell(cell));
                const bool emptyLine = row.size() == 1 && row.front().empty();
                if (!emptyLine)
                {
                    rows.push_back(row);
                }
            }
            std::size_t maxColumns = 0;
            for (const std::vector<std::string>& item : rows)
            {
                maxColumns = std::max(maxColumns, item.size());
            }
            for (std::vector<std::string>& item : rows)
            {
                item.resize(maxColumns);
            }
            return rows;
        }
    }

    std::string parseDelimitedToMarkdownTable(const std::string& text, const std::string& eol)
    {
        if (text.find_first_not_of(" \t\r\n") == std::string::npos)
        {
            return {};
        }
        const char delimiter = text.find('\t') != std::string::npos ? '\t' : ',';
        std::vector<std::vector<std::string>> rows = ParseDelimitedRows(text, delimiter);
        if (rows.empty())
        {
            return {};
        }
        for (std::vector<std::string>& row : rows)
        {
            for (std::string& cell : row)
            {
                ReplaceAllInCell(cell, "\u2063", "");
                ReplaceAllInCell(cell, "\u2062", "");
                ReplaceAllInCell(cell, "\r\n", " ");
                ReplaceAllInCell(cell, "\n", " ");
                ReplaceAllInCell(cell, "\r", " ");
                ReplaceAllInCell(cell, "|", "\\|");
            }
        }
        const std::vector<TableAlignment> alignments(rows.front().size(), TableAlignment::DEFAULT);
        return formatMarkdownTable(rows, alignments, eol);
    }

    std::string formatTableAsDelimited(const std::vector<std::vector<std::string>>& rows,
        char delimiter, const std::string& eol)
    {
        if (rows.empty())
        {
            return {};
        }
        std::size_t columnCount = 0;
        for (const std::vector<std::string>& row : rows)
        {
            columnCount = std::max(columnCount, row.size());
        }
        if (columnCount == 0)
        {
            return {};
        }
        std::string result;
        for (std::size_t r = 0; r < rows.size(); ++r)
        {
            for (std::size_t c = 0; c < columnCount; ++c)
            {
                if (c > 0)
                {
                    result.push_back(delimiter);
                }
                std::string cell = c < rows[r].size() ? rows[r][c] : std::string();
                ReplaceAllInCell(cell, "\u2063", "");
                ReplaceAllInCell(cell, "\u2062", "");
                ReplaceAllInCell(cell, "\r\n", " ");
                ReplaceAllInCell(cell, "\n", " ");
                ReplaceAllInCell(cell, "\r", " ");
                const bool needQuote = cell.find(delimiter) != std::string::npos
                    || cell.find('"') != std::string::npos;
                if (needQuote)
                {
                    std::string escaped = "\"";
                    for (const char ch : cell)
                    {
                        if (ch == '"')
                        {
                            escaped += "\"\"";
                        }
                        else
                        {
                            escaped.push_back(ch);
                        }
                    }
                    escaped.push_back('"');
                    result += escaped;
                }
                else
                {
                    result += cell;
                }
            }
            if (r + 1 < rows.size())
            {
                result += eol;
            }
        }
        return result;
    }

    bool parseMarkdownTableAt(const std::string& text, std::size_t caret, ParsedTable& table)
    {
        table = ParsedTable{};
        if (text.empty())
        {
            return false;
        }

        const std::vector<LineSpan> lines = splitLines(text);
        std::size_t caretLine = 0;
        for (std::size_t index = 0; index < lines.size(); ++index)
        {
            if (lines[index].begin <= caret)
            {
                caretLine = index;
            }
            else
            {
                break;
            }
        }

        std::size_t top = caretLine;
        while (top > 0 && hasUnescapedPipe(text.substr(lines[top - 1].begin,
            lines[top - 1].contentEnd - lines[top - 1].begin)))
        {
            --top;
        }
        std::size_t bottom = caretLine;
        while (bottom + 1 < lines.size() && hasUnescapedPipe(text.substr(lines[bottom + 1].begin,
            lines[bottom + 1].contentEnd - lines[bottom + 1].begin)))
        {
            ++bottom;
        }
        if (bottom <= top)
        {
            return false;
        }

        const std::string delimiterLine = text.substr(lines[top + 1].begin,
            lines[top + 1].contentEnd - lines[top + 1].begin);
        const std::vector<std::string> delimiterCells = splitCells(delimiterLine);
        if (delimiterCells.empty())
        {
            return false;
        }

        std::vector<TableAlignment> alignments;
        alignments.reserve(delimiterCells.size());
        for (const std::string& cell : delimiterCells)
        {
            TableAlignment alignment = TableAlignment::DEFAULT;
            if (!parseDelimiterCell(cell, alignment))
            {
                return false;
            }
            alignments.push_back(alignment);
        }

        const std::size_t columnCount = alignments.size();
        for (std::size_t line = top; line <= bottom; ++line)
        {
            if (line == top + 1)
            {
                continue;
            }
            const std::string content = text.substr(lines[line].begin,
                lines[line].contentEnd - lines[line].begin);
            std::vector<std::string> cells = splitCells(content);
            cells.resize(columnCount);
            table.rows.push_back(std::move(cells));
        }
        if (table.rows.empty())
        {
            return false;
        }

        table.found = true;
        table.start = lines[top].begin;
        table.end = lines[bottom].contentEnd + (lines[bottom].hasCarriageReturn ? 1 : 0);
        table.eol = lines[bottom].hasCarriageReturn ? "\r\n" : "\n";
        table.alignments = std::move(alignments);

        if (caretLine >= top + 2)
        {
            table.caretRow = static_cast<int>(caretLine - top - 1);
        }
        else
        {
            table.caretRow = 0;
        }
        table.caretRow = std::clamp(table.caretRow, 0,
            static_cast<int>(table.rows.size()) - 1);

        int pipeCount = 0;
        const std::size_t lineEnd = std::min(caret, lines[caretLine].contentEnd);
        for (std::size_t index = lines[caretLine].begin; index < lineEnd; ++index)
        {
            if (text[index] == '\\')
            {
                ++index;
                continue;
            }
            if (text[index] == '|')
            {
                ++pipeCount;
            }
        }
        table.caretColumn = std::clamp(pipeCount - 1, 0, static_cast<int>(columnCount) - 1);
        return true;
    }

    const std::string& horizontalSpanMarker()
    {
        return hMarkerUtf8();
    }

    const std::string& verticalSpanMarker()
    {
        return vMarkerUtf8();
    }

    bool parseMarkdownTableForSelection(const std::string& text, std::size_t selectionStart,
        std::size_t selectionEnd, ParsedTable& table)
    {
        if (selectionEnd < selectionStart)
        {
            std::swap(selectionStart, selectionEnd);
        }
        if (!parseMarkdownTableAt(text, selectionStart, table)
            && !parseMarkdownTableAt(text, selectionEnd, table))
        {
            return false;
        }

        table.selectionFirstRow = table.caretRow;
        table.selectionLastRow = table.caretRow;
        table.selectionFirstColumn = table.caretColumn;
        table.selectionLastColumn = table.caretColumn;
        table.hasSelection = false;
        if (selectionEnd <= selectionStart || table.rows.empty())
        {
            return true;
        }

        const std::vector<LineSpan> lines = splitLines(text);
        int topLine = 0;
        for (std::size_t index = 0; index < lines.size(); ++index)
        {
            if (lines[index].begin == table.start)
            {
                topLine = static_cast<int>(index);
                break;
            }
        }

        const int rowCount = static_cast<int>(table.rows.size());
        const int columnCount = static_cast<int>(table.alignments.size());
        auto locate = [&](std::size_t offset, int& row, int& column)
        {
            int lineIndex = 0;
            for (std::size_t index = 0; index < lines.size(); ++index)
            {
                if (lines[index].begin <= offset)
                {
                    lineIndex = static_cast<int>(index);
                }
                else
                {
                    break;
                }
            }
            row = std::clamp(lineIndex - topLine - 1, 0, rowCount - 1);

            const LineSpan& line = lines[static_cast<std::size_t>(lineIndex)];
            int pipeCount = 0;
            const std::size_t end = std::min(offset, line.contentEnd);
            for (std::size_t index = line.begin; index < end; ++index)
            {
                if (text[index] == '\\')
                {
                    ++index;
                    continue;
                }
                if (text[index] == '|')
                {
                    ++pipeCount;
                }
            }
            column = std::clamp(pipeCount - 1, 0, columnCount - 1);
        };

        int startRow = 0;
        int startColumn = 0;
        int endRow = 0;
        int endColumn = 0;
        locate(selectionStart, startRow, startColumn);
        locate(selectionEnd - 1, endRow, endColumn);
        table.selectionFirstRow = std::min(startRow, endRow);
        table.selectionLastRow = std::max(startRow, endRow);
        table.selectionFirstColumn = std::min(startColumn, endColumn);
        table.selectionLastColumn = std::max(startColumn, endColumn);
        table.hasSelection = table.selectionFirstRow != table.selectionLastRow
            || table.selectionFirstColumn != table.selectionLastColumn;
        return true;
    }

    TableGrid buildTableGrid(const ParsedTable& table)
    {
        TableGrid grid;
        grid.columns = std::max<int>(1, static_cast<int>(table.alignments.size()));
        for (const std::vector<std::string>& row : table.rows)
        {
            grid.columns = std::max(grid.columns, static_cast<int>(row.size()));
        }

        const int rowCount = static_cast<int>(table.rows.size());
        grid.cells.assign(static_cast<std::size_t>(rowCount),
            std::vector<TableGridCell>(static_cast<std::size_t>(grid.columns)));
        for (int r = 0; r < rowCount; ++r)
        {
            const std::vector<std::string>& rawRow = table.rows[static_cast<std::size_t>(r)];
            for (int c = 0; c < grid.columns; ++c)
            {
                if (grid.cells[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)].covered)
                {
                    continue;
                }
                const std::string raw = c < static_cast<int>(rawRow.size())
                    ? rawRow[static_cast<std::size_t>(c)]
                    : std::string();
                const CellSpanInfo info = parseCellSpan(raw);

                TableGridCell cell;
                cell.text = info.text;
                cell.hspan = std::clamp(info.hspan, 1, grid.columns - c);
                cell.vspan = std::clamp(info.vspan, 1, rowCount - r);
                grid.cells[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] = cell;
                for (int rr = r; rr < r + cell.vspan; ++rr)
                {
                    for (int cc = c; cc < c + cell.hspan; ++cc)
                    {
                        if (rr == r && cc == c)
                        {
                            continue;
                        }
                        TableGridCell& slot =
                            grid.cells[static_cast<std::size_t>(rr)][static_cast<std::size_t>(cc)];
                        slot.text.clear();
                        slot.hspan = 1;
                        slot.vspan = 1;
                        slot.covered = true;
                    }
                }
            }
        }

        grid.alignments = table.alignments;
        grid.alignments.resize(static_cast<std::size_t>(grid.columns), TableAlignment::DEFAULT);
        return grid;
    }

    std::string serializeTableGrid(const TableGrid& grid, const std::string& eol)
    {
        const std::size_t rowCount = grid.cells.size();
        std::vector<std::vector<std::string>> rows(rowCount,
            std::vector<std::string>(static_cast<std::size_t>(grid.columns)));
        for (std::size_t r = 0; r < rowCount; ++r)
        {
            for (int c = 0; c < grid.columns; ++c)
            {
                const TableGridCell& cell = grid.cells[r][static_cast<std::size_t>(c)];
                if (cell.covered)
                {
                    continue;
                }
                std::string text = cell.text;
                for (int i = 1; i < cell.hspan; ++i)
                {
                    text += hMarkerUtf8();
                }
                for (int i = 1; i < cell.vspan; ++i)
                {
                    text += vMarkerUtf8();
                }
                rows[r][static_cast<std::size_t>(c)] = std::move(text);
            }
        }
        return formatMarkdownTable(rows, grid.alignments, eol);
    }

    void insertTableGridRow(TableGrid& grid, int index)
    {
        const int rowCount = static_cast<int>(grid.cells.size());
        index = std::clamp(index, 0, rowCount);
        for (int r = 0; r < rowCount; ++r)
        {
            for (int c = 0; c < grid.columns; ++c)
            {
                TableGridCell& cell = grid.cells[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)];
                if (cell.covered)
                {
                    continue;
                }
                if (r < index && r + cell.vspan > index)
                {
                    ++cell.vspan;
                }
            }
        }
        grid.cells.insert(grid.cells.begin() + index,
            std::vector<TableGridCell>(static_cast<std::size_t>(grid.columns)));
        rebuildCoverage(grid);
    }

    void insertTableGridColumn(TableGrid& grid, int index)
    {
        index = std::clamp(index, 0, grid.columns);
        for (std::vector<TableGridCell>& row : grid.cells)
        {
            for (int c = 0; c < grid.columns; ++c)
            {
                TableGridCell& cell = row[static_cast<std::size_t>(c)];
                if (cell.covered)
                {
                    continue;
                }
                if (c < index && c + cell.hspan > index)
                {
                    ++cell.hspan;
                }
            }
            row.insert(row.begin() + index, TableGridCell{});
        }
        if (!grid.alignments.empty() || grid.columns > 0)
        {
            const int alignmentIndex = std::min<int>(index,
                static_cast<int>(grid.alignments.size()));
            grid.alignments.insert(grid.alignments.begin() + alignmentIndex,
                TableAlignment::DEFAULT);
        }
        ++grid.columns;
        rebuildCoverage(grid);
    }

    bool eraseTableGridRows(TableGrid& grid, int firstRow, int lastRow)
    {
        const int rowCount = static_cast<int>(grid.cells.size());
        firstRow = std::max(1, firstRow);
        lastRow = std::min(lastRow, rowCount - 1);
        if (firstRow > lastRow)
        {
            return false;
        }

        for (int r = 0; r < firstRow; ++r)
        {
            for (int c = 0; c < grid.columns; ++c)
            {
                TableGridCell& cell = grid.cells[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)];
                if (cell.covered)
                {
                    continue;
                }
                const int end = r + cell.vspan - 1;
                if (end >= firstRow)
                {
                    const int overlap = std::min(end, lastRow) - firstRow + 1;
                    cell.vspan = std::max(1, cell.vspan - overlap);
                }
            }
        }

        grid.cells.erase(grid.cells.begin() + firstRow, grid.cells.begin() + lastRow + 1);
        rebuildCoverage(grid);
        return true;
    }

    bool eraseTableGridColumns(TableGrid& grid, int firstColumn, int lastColumn)
    {
        if (grid.columns <= 0)
        {
            return false;
        }
        firstColumn = std::clamp(firstColumn, 0, grid.columns - 1);
        lastColumn = std::clamp(lastColumn, 0, grid.columns - 1);
        if (firstColumn > lastColumn)
        {
            return false;
        }
        if (lastColumn - firstColumn + 1 >= grid.columns)
        {
            return false;
        }

        std::vector<int> mapping(static_cast<std::size_t>(grid.columns), -1);
        int nextColumn = 0;
        for (int c = 0; c < grid.columns; ++c)
        {
            if (c < firstColumn || c > lastColumn)
            {
                mapping[static_cast<std::size_t>(c)] = nextColumn++;
            }
        }
        const int newColumns = nextColumn;

        for (std::vector<TableGridCell>& row : grid.cells)
        {
            std::vector<TableGridCell> slots(static_cast<std::size_t>(newColumns));
            for (int c = 0; c < grid.columns; ++c)
            {
                const int mapped = mapping[static_cast<std::size_t>(c)];
                if (mapped < 0)
                {
                    continue;
                }
                const TableGridCell& cell = row[static_cast<std::size_t>(c)];
                if (cell.covered)
                {
                    continue;
                }
                std::vector<int> kept;
                for (int k = c; k < c + cell.hspan && k < grid.columns; ++k)
                {
                    const int keptIndex = mapping[static_cast<std::size_t>(k)];
                    if (keptIndex >= 0)
                    {
                        kept.push_back(keptIndex);
                    }
                }
                if (kept.empty())
                {
                    continue;
                }
                TableGridCell moved = cell;
                moved.hspan = static_cast<int>(kept.size());
                moved.covered = false;
                slots[static_cast<std::size_t>(kept.front())] = std::move(moved);
            }
            row = std::move(slots);
        }

        grid.columns = newColumns;
        if (!grid.alignments.empty())
        {
            grid.alignments.erase(grid.alignments.begin() + firstColumn,
                grid.alignments.begin() + lastColumn + 1);
            grid.alignments.resize(static_cast<std::size_t>(newColumns), TableAlignment::DEFAULT);
        }
        rebuildCoverage(grid);
        return true;
    }

    bool eraseTableGridSelection(TableGrid& grid, int firstRow, int lastRow,
        int firstColumn, int lastColumn)
    {
        const int rowCount = static_cast<int>(grid.cells.size());
        // 行选择只对数据行生效；列选择要求网格至少有一列。
        const bool wantsRows = firstRow <= lastRow && lastRow >= 1 && firstRow < rowCount;
        const bool wantsColumns = firstColumn >= 0 && lastColumn >= firstColumn
            && grid.columns > 0;
        if (!wantsRows && !wantsColumns)
        {
            return false;
        }
        if (wantsColumns)
        {
            const int clampedFirst = std::clamp(firstColumn, 0, grid.columns - 1);
            const int clampedLast = std::clamp(lastColumn, 0, grid.columns - 1);
            if (clampedLast - clampedFirst + 1 >= grid.columns)
            {
                return false;   // 表格至少保留一列，整次删除拒绝
            }
        }

        bool changed = false;
        if (wantsRows)
        {
            changed = eraseTableGridRows(grid, firstRow, lastRow) || changed;
        }
        if (wantsColumns)
        {
            changed = eraseTableGridColumns(grid, firstColumn, lastColumn) || changed;
        }
        return changed;
    }

    bool mergeTableGridCells(TableGrid& grid, int firstRow, int firstColumn,
        int lastRow, int lastColumn)
    {
        const int rowCount = static_cast<int>(grid.cells.size());
        if (rowCount <= 0 || grid.columns <= 0)
        {
            return false;
        }
        if (firstRow > lastRow)
        {
            std::swap(firstRow, lastRow);
        }
        if (firstColumn > lastColumn)
        {
            std::swap(firstColumn, lastColumn);
        }
        firstRow = std::clamp(firstRow, 0, rowCount - 1);
        lastRow = std::clamp(lastRow, 0, rowCount - 1);
        firstColumn = std::clamp(firstColumn, 0, grid.columns - 1);
        lastColumn = std::clamp(lastColumn, 0, grid.columns - 1);

        // 扩展选区，保证不会切断已有的合并单元格
        for (int pass = 0; pass < 8; ++pass)
        {
            bool expanded = false;
            for (int r = firstRow; r <= lastRow; ++r)
            {
                for (int c = firstColumn; c <= lastColumn; ++c)
                {
                    int anchorRow = 0;
                    int anchorColumn = 0;
                    if (!findAnchorAt(grid, r, c, anchorRow, anchorColumn))
                    {
                        continue;
                    }
                    const TableGridCell& anchor =
                        grid.cells[static_cast<std::size_t>(anchorRow)][static_cast<std::size_t>(anchorColumn)];
                    const int endRow = anchorRow + anchor.vspan - 1;
                    const int endColumn = anchorColumn + anchor.hspan - 1;
                    if (anchorRow < firstRow)
                    {
                        firstRow = anchorRow;
                        expanded = true;
                    }
                    if (anchorColumn < firstColumn)
                    {
                        firstColumn = anchorColumn;
                        expanded = true;
                    }
                    if (endRow > lastRow)
                    {
                        lastRow = endRow;
                        expanded = true;
                    }
                    if (endColumn > lastColumn)
                    {
                        lastColumn = endColumn;
                        expanded = true;
                    }
                }
            }
            if (!expanded)
            {
                break;
            }
        }

        const int hspan = lastColumn - firstColumn + 1;
        const int vspan = lastRow - firstRow + 1;
        if (hspan <= 1 && vspan <= 1)
        {
            return false;
        }

        TableGridCell merged;
        merged.text = grid.cells[static_cast<std::size_t>(firstRow)][static_cast<std::size_t>(firstColumn)].text;
        merged.hspan = hspan;
        merged.vspan = vspan;
        for (int r = firstRow; r <= lastRow; ++r)
        {
            for (int c = firstColumn; c <= lastColumn; ++c)
            {
                grid.cells[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] = TableGridCell{};
            }
        }
        grid.cells[static_cast<std::size_t>(firstRow)][static_cast<std::size_t>(firstColumn)] =
            std::move(merged);
        rebuildCoverage(grid);
        return true;
    }

    bool splitTableGridCell(TableGrid& grid, int row, int column)
    {
        int anchorRow = 0;
        int anchorColumn = 0;
        if (!findAnchorAt(grid, row, column, anchorRow, anchorColumn))
        {
            return false;
        }
        TableGridCell& cell =
            grid.cells[static_cast<std::size_t>(anchorRow)][static_cast<std::size_t>(anchorColumn)];
        if (cell.hspan <= 1 && cell.vspan <= 1)
        {
            return false;
        }
        cell.hspan = 1;
        cell.vspan = 1;
        rebuildCoverage(grid);
        return true;
    }

    std::string normalizeCodeIndent(const std::string& code, CodeIndentStyle style)
    {
        if (code.empty() || style == CodeIndentStyle::KEEP)
        {
            return code;
        }

        const std::vector<std::string> lines = splitCodeLines(code);
        std::string result;
        for (std::size_t index = 0; index < lines.size(); ++index)
        {
            const std::string& raw = lines[index];
            std::size_t indentEnd = 0;
            int columns = 0;
            while (indentEnd < raw.size() && (raw[indentEnd] == ' ' || raw[indentEnd] == '\t'))
            {
                columns += raw[indentEnd] == '\t' ? 4 : 1;
                ++indentEnd;
            }

            const int level = columns == 0 ? 0 : (columns + 3) / 4;
            std::string indent;
            switch (style)
            {
            case CodeIndentStyle::SPACES_2:
                indent.assign(static_cast<std::size_t>(level) * 2, ' ');
                break;
            case CodeIndentStyle::SPACES_4:
                indent.assign(static_cast<std::size_t>(level) * 4, ' ');
                break;
            case CodeIndentStyle::TAB:
                indent.assign(static_cast<std::size_t>(level), '\t');
                break;
            case CodeIndentStyle::KEEP:
            default:
                break;
            }

            result += indent;
            result += raw.substr(indentEnd);
            if (index + 1 < lines.size())
            {
                result += '\n';
            }
        }
        return result;
    }

    std::string buildFencedCodeBlock(const std::string& language, const std::string& code,
        CodeIndentStyle style, const std::string& baseIndent)
    {
        const std::string normalized = normalizeCodeIndent(code, style);

        std::string cleanLanguage;
        for (unsigned char ch : language)
        {
            if (std::isspace(ch) || ch == '`' || ch == '~')
            {
                continue;
            }
            cleanLanguage.push_back(static_cast<char>(ch));
        }

        std::size_t maxRun = 0;
        std::size_t run = 0;
        for (char ch : normalized)
        {
            if (ch == '`')
            {
                ++run;
                maxRun = std::max(maxRun, run);
            }
            else
            {
                run = 0;
            }
        }
        const std::size_t fenceLength = std::max<std::size_t>(3, maxRun + 1);
        const std::string ticks(fenceLength, '`');
        const std::string fence = cleanLanguage.empty() ? ticks : ticks + cleanLanguage;

        std::string result = baseIndent + fence + "\n";
        if (normalized.empty())
        {
            result += "\n";
        }
        else
        {
            std::vector<std::string> lines = splitCodeLines(normalized);
            while (!lines.empty() && lines.back().empty())
            {
                lines.pop_back();
            }
            for (const std::string& line : lines)
            {
                if (line.empty())
                {
                    result += "\n";
                }
                else
                {
                    result += baseIndent + line + "\n";
                }
            }
        }
        result += baseIndent + ticks;
        return result;
    }

    TableEditPermission evaluateTableEditPermission(const TableEditContext& context)
    {
        if (!context.markdownDocument)
        {
            return TableEditPermission::UNSUPPORTED_DOCUMENT;
        }
        if (context.documentLocked)
        {
            return TableEditPermission::DOCUMENT_IS_LOCKED;
        }
        if (context.hasFilePath)
        {
            if (context.fileReadOnly)
            {
                return TableEditPermission::FILE_IS_READ_ONLY;
            }
            if (!context.fileWritable)
            {
                return TableEditPermission::FILE_IS_NOT_WRITABLE;
            }
        }
        return TableEditPermission::PERMITTED;
    }

    std::string normalizeTableCellText(const std::string& raw)
    {
        std::string singleLine;
        singleLine.reserve(raw.size());
        for (std::size_t i = 0; i < raw.size(); ++i)
        {
            const char ch = raw[i];
            if (ch == '\r')
            {
                if (i + 1 < raw.size() && raw[i + 1] == '\n')
                {
                    ++i;
                }
                if (!singleLine.empty() && singleLine.back() != ' ')
                {
                    singleLine.push_back(' ');
                }
            }
            else if (ch == '\n' || ch == '\t')
            {
                if (!singleLine.empty() && singleLine.back() != ' ')
                {
                    singleLine.push_back(' ');
                }
            }
            else
            {
                singleLine.push_back(ch);
            }
        }
        const std::string trimmed = trim(singleLine);
        std::string escaped;
        escaped.reserve(trimmed.size() + 4);
        for (std::size_t i = 0; i < trimmed.size(); ++i)
        {
            if (trimmed[i] == '|')
            {
                std::size_t backslashes = 0;
                for (std::size_t j = i; j > 0 && trimmed[j - 1] == '\\'; --j)
                {
                    ++backslashes;
                }
                if ((backslashes % 2) == 0)
                {
                    escaped.push_back('\\');
                }
            }
            escaped.push_back(trimmed[i]);
        }
        return escaped;
    }

    bool updateTableGridCell(TableGrid& grid, int row, int column, const std::string& raw,
        std::string* normalizedOut)
    {
        if (row < 0 || row >= static_cast<int>(grid.cells.size()) || column < 0
            || column >= grid.columns)
        {
            return false;
        }
        TableGridCell& cell = grid.cells[static_cast<std::size_t>(row)]
            [static_cast<std::size_t>(column)];
        if (cell.covered)
        {
            return false;
        }
        const std::string normalized = normalizeTableCellText(raw);
        cell.text = normalized;
        if (normalizedOut != nullptr)
        {
            *normalizedOut = normalized;
        }
        return true;
    }
}
