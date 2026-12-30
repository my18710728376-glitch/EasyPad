// 内部实现片段：由 MarkdownPreview.cpp 在 namespace easypad 的匿名命名空间内按序包含。
// 不要单独编译此文件。
        /** @brief 源文档中的一行（保留字节范围，用于把预览表格映射回源码）。 */
        struct SourceLineSpan
        {
            std::size_t begin = 0;
            std::size_t contentEnd = 0;
            bool crlf = false;
        };

        /** @brief 源码扫描得到的表格位置与表头（用于与预览表格配对）。 */
        struct MarkdownTableSource
        {
            std::size_t start = std::string::npos;
            std::size_t end = std::string::npos;
            std::vector<std::wstring> headerCells;
        };

        /** @brief 把 md4c 属性（URL / 标题）按子串类型解码为 UTF-8 字符串。 */
        std::string attributeToString(const MD_ATTRIBUTE& attribute)
        {
            if (attribute.text == nullptr || attribute.size == 0)
            {
                return {};
            }
            if (attribute.substr_types == nullptr || attribute.substr_offsets == nullptr)
            {
                return std::string(attribute.text, attribute.size);
            }
            std::string out;
            for (std::size_t i = 0;; ++i)
            {
                const MD_OFFSET start = attribute.substr_offsets[i];
                if (start >= attribute.size)
                {
                    break;
                }
                const MD_OFFSET end = attribute.substr_offsets[i + 1];
                const MD_TEXTTYPE type = attribute.substr_types[i];
                if (type == MD_TEXT_ENTITY)
                {
                    out += decodeHtmlEntity(
                        std::string(attribute.text + start, static_cast<std::size_t>(end - start)));
                }
                else if (type == MD_TEXT_NULLCHAR)
                {
                    continue;
                }
                else
                {
                    out.append(attribute.text + start, static_cast<std::size_t>(end - start));
                }
            }
            return out;
        }

        std::string_view trimView(std::string_view value)
        {
            while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
            {
                value.remove_prefix(1);
            }
            while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
            {
                value.remove_suffix(1);
            }
            return value;
        }

        std::vector<SourceLineSpan> splitSourceLines(const std::string& text)
        {
            std::vector<SourceLineSpan> lines;
            std::size_t begin = 0;
            while (begin <= text.size())
            {
                std::size_t end = text.find('\n', begin);
                if (end == std::string::npos)
                {
                    end = text.size();
                }
                SourceLineSpan line;
                line.begin = begin;
                line.contentEnd = end;
                if (line.contentEnd > line.begin && text[line.contentEnd - 1] == '\r')
                {
                    --line.contentEnd;
                    line.crlf = true;
                }
                lines.push_back(line);
                if (end == text.size())
                {
                    break;
                }
                begin = end + 1;
            }
            return lines;
        }

        /** @brief 判断一行是否含未转义的竖线（表格候选行）。 */
        bool hasUnescapedPipe(std::string_view line)
        {
            for (std::size_t index = 0; index < line.size(); ++index)
            {
                if (line[index] == '\\' && index + 1 < line.size())
                {
                    ++index;
                    continue;
                }
                if (line[index] == '|')
                {
                    return true;
                }
            }
            return false;
        }

        /** @brief 去掉最多 3 个前导空格；返回是否为引用块内的表格（暂不支持源码追加）。 */
        bool hasQuotePrefix(std::string_view line)
        {
            std::size_t index = 0;
            while (index < line.size() && index < 3 && line[index] == ' ')
            {
                ++index;
            }
            return index < line.size() && line[index] == '>';
        }

        /** @brief 按未转义竖线切分表格行，并去掉首尾的空占位单元。 */
        std::vector<std::string> splitTableSourceCells(std::string_view line)
        {
            std::vector<std::string> cells;
            std::string current;
            bool escaped = false;
            for (char ch : line)
            {
                if (escaped)
                {
                    current.push_back(ch);
                    escaped = false;
                    continue;
                }
                if (ch == '\\')
                {
                    current.push_back(ch);
                    escaped = true;
                    continue;
                }
                if (ch == '|')
                {
                    cells.push_back(current);
                    current.clear();
                    continue;
                }
                current.push_back(ch);
            }
            cells.push_back(current);

            if (!cells.empty() && trimView(cells.front()).empty())
            {
                cells.erase(cells.begin());
            }
            if (!cells.empty() && trimView(cells.back()).empty())
            {
                cells.pop_back();
            }
            return cells;
        }

        bool isTableDelimiterCell(std::string_view cell)
        {
            cell = trimView(cell);
            if (cell.empty())
            {
                return false;
            }
            if (cell.front() == ':')
            {
                cell.remove_prefix(1);
            }
            if (!cell.empty() && cell.back() == ':')
            {
                cell.remove_suffix(1);
            }
            if (cell.empty())
            {
                return false;
            }
            return std::all_of(cell.begin(), cell.end(), [](char ch) { return ch == '-'; });
        }

        /** @brief 表头归一化：去空白与常见行内标记，便于与预览文本配对。 */
        std::wstring normalizeHeaderCell(const std::string& cell)
        {
            const std::wstring wide = text::utf8ToWide(std::string(trimView(cell)));
            std::wstring normalized;
            normalized.reserve(wide.size());
            bool lastSpace = false;
            for (wchar_t ch : wide)
            {
                if (ch == L'*' || ch == L'_' || ch == L'`' || ch == L'~' || ch == L'\\')
                {
                    continue;
                }
                if (ch == L' ' || ch == L'\t')
                {
                    if (!lastSpace && !normalized.empty())
                    {
                        normalized.push_back(L' ');
                    }
                    lastSpace = true;
                    continue;
                }
                normalized.push_back(ch);
                lastSpace = false;
            }
            while (!normalized.empty() && normalized.back() == L' ')
            {
                normalized.pop_back();
            }
            return normalized;
        }

        /** @brief 预览表头文本的归一化（预览 Run 已去掉行内标记，只需压缩空白）。 */
        std::wstring normalizePreviewHeader(std::wstring value)
        {
            std::wstring normalized;
            normalized.reserve(value.size());
            bool lastSpace = false;
            for (wchar_t ch : value)
            {
                if (ch == L' ' || ch == L'\t')
                {
                    if (!lastSpace && !normalized.empty())
                    {
                        normalized.push_back(L' ');
                    }
                    lastSpace = true;
                    continue;
                }
                normalized.push_back(ch);
                lastSpace = false;
            }
            while (!normalized.empty() && normalized.back() == L' ')
            {
                normalized.pop_back();
            }
            return normalized;
        }

        /** @brief 扫描源文档中的顶层 Markdown 表格（跳过代码块与引用块）。 */
        std::vector<MarkdownTableSource> scanMarkdownTableSources(const std::string& markdown)
        {
            const std::vector<SourceLineSpan> lines = splitSourceLines(markdown);
            std::vector<bool> inFence(lines.size(), false);
            bool fence = false;
            char fenceChar = '`';
            std::size_t fenceLength = 0;
            for (std::size_t index = 0; index < lines.size(); ++index)
            {
                const std::string_view line(markdown.data() + lines[index].begin,
                    lines[index].contentEnd - lines[index].begin);
                const std::string_view trimmed = trimView(line);
                std::size_t runLength = 0;
                const char ch = trimmed.empty() ? '\0' : trimmed.front();
                if (ch == '`' || ch == '~')
                {
                    while (runLength < trimmed.size() && trimmed[runLength] == ch)
                    {
                        ++runLength;
                    }
                }
                if (runLength >= 3)
                {
                    if (!fence)
                    {
                        fence = true;
                        fenceChar = ch;
                        fenceLength = runLength;
                    }
                    else if (ch == fenceChar && runLength >= fenceLength)
                    {
                        fence = false;
                    }
                }
                inFence[index] = fence;
            }

            std::vector<MarkdownTableSource> tables;
            for (std::size_t index = 0; index + 1 < lines.size(); ++index)
            {
                if (inFence[index] || inFence[index + 1])
                {
                    continue;
                }
                const std::string_view headerLine(markdown.data() + lines[index].begin,
                    lines[index].contentEnd - lines[index].begin);
                if (hasQuotePrefix(headerLine) || !hasUnescapedPipe(headerLine))
                {
                    continue;
                }
                const std::string_view delimiterLine(markdown.data() + lines[index + 1].begin,
                    lines[index + 1].contentEnd - lines[index + 1].begin);
                if (hasQuotePrefix(delimiterLine))
                {
                    continue;
                }
                const std::vector<std::string> headerCells = splitTableSourceCells(headerLine);
                const std::vector<std::string> delimiterCells = splitTableSourceCells(delimiterLine);
                if (headerCells.empty() || headerCells.size() != delimiterCells.size())
                {
                    continue;
                }
                if (!std::all_of(delimiterCells.begin(), delimiterCells.end(),
                    [](const std::string& cell) { return isTableDelimiterCell(cell); }))
                {
                    continue;
                }

                std::size_t lastLine = index + 1;
                for (std::size_t row = index + 2; row < lines.size(); ++row)
                {
                    if (inFence[row])
                    {
                        break;
                    }
                    const std::string_view rowLine(markdown.data() + lines[row].begin,
                        lines[row].contentEnd - lines[row].begin);
                    if (!hasUnescapedPipe(rowLine))
                    {
                        break;
                    }
                    lastLine = row;
                }

                MarkdownTableSource table;
                table.start = lines[index].begin;
                table.end = lines[lastLine].contentEnd + (lines[lastLine].crlf ? 1 : 0);
                table.headerCells.reserve(headerCells.size());
                for (const std::string& cell : headerCells)
                {
                    table.headerCells.push_back(normalizeHeaderCell(cell));
                }
                tables.push_back(std::move(table));
                index = lastLine;
            }
            return tables;
        }

        PreviewTableAlignment previewAlignment(MD_ALIGN align)
        {
            switch (align)
            {
            case MD_ALIGN_LEFT:
                return PreviewTableAlignment::LEFT;
            case MD_ALIGN_CENTER:
                return PreviewTableAlignment::CENTER;
            case MD_ALIGN_RIGHT:
                return PreviewTableAlignment::RIGHT;
            case MD_ALIGN_DEFAULT:
            default:
                return PreviewTableAlignment::DEFAULT;
            }
        }

        // ---------- 行内扩展：==高亮== 与 <span style="color:..."> ----------
        // md4c 原生不支持这两种写法（且启用 NOHTML 后 <span> 只作为普通文本输出），
        // 因此在行/单元格落盘前对 run 序列统一做一次转换。

