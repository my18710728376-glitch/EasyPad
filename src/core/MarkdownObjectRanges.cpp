#include "MarkdownObjectRanges.h"

#include <algorithm>
#include <cctype>

namespace easypad
{
    namespace
    {
        struct SourceLine
        {
            std::size_t begin = 0;
            std::size_t contentEnd = 0;
            std::size_t next = 0;
            bool crlf = false;
        };

        struct FenceInfo
        {
            bool valid = false;
            char ch = 0;
            std::size_t len = 0;
            std::size_t indent = 0;
            std::string info;
        };

        std::vector<SourceLine> splitSourceLines(const std::string& text)
        {
            std::vector<SourceLine> lines;
            std::size_t pos = 0;
            while (pos < text.size())
            {
                const std::size_t newline = text.find('\n', pos);
                const std::size_t lineEnd = newline == std::string::npos ? text.size() : newline;
                SourceLine line;
                line.begin = pos;
                line.contentEnd = lineEnd;
                if (line.contentEnd > line.begin && text[line.contentEnd - 1] == '\r')
                {
                    --line.contentEnd;
                    line.crlf = true;
                }
                line.next = newline == std::string::npos ? text.size() : newline + 1;
                lines.push_back(line);
                if (newline == std::string::npos)
                {
                    break;
                }
                pos = newline + 1;
            }
            if (lines.empty())
            {
                lines.push_back({});
            }
            return lines;
        }

        FenceInfo parseFence(const std::string& text, const SourceLine& line)
        {
            FenceInfo info;
            std::size_t pos = line.begin;
            while (pos < line.contentEnd && text[pos] == ' ' && pos - line.begin < 3)
            {
                ++pos;
            }
            if (pos + 2 >= line.contentEnd || (text[pos] != '`' && text[pos] != '~'))
            {
                return info;
            }
            const char ch = text[pos];
            std::size_t run = 0;
            while (pos + run < line.contentEnd && text[pos + run] == ch)
            {
                ++run;
            }
            if (run < 3)
            {
                return info;
            }
            std::size_t infoPos = pos + run;
            while (infoPos < line.contentEnd
                && (text[infoPos] == ' ' || text[infoPos] == '\t'))
            {
                ++infoPos;
            }
            info.valid = true;
            info.ch = ch;
            info.len = run;
            info.indent = pos - line.begin;
            info.info = text.substr(infoPos, line.contentEnd - infoPos);
            return info;
        }

        bool isFenceClose(const FenceInfo& fence, const FenceInfo& open)
        {
            return fence.valid && fence.ch == open.ch && fence.len >= open.len
                && fence.info.empty();
        }

        int findFenceEnd(const std::string& text, const std::vector<SourceLine>& lines,
            std::size_t openLine, const FenceInfo& open)
        {
            for (std::size_t i = openLine + 1; i < lines.size(); ++i)
            {
                if (isFenceClose(parseFence(text, lines[i]), open))
                {
                    return static_cast<int>(i);
                }
            }
            return -1;
        }

        bool isMermaidFence(const FenceInfo& fence)
        {
            std::size_t end = 0;
            while (end < fence.info.size() && fence.info[end] != ' '
                && fence.info[end] != '\t')
            {
                ++end;
            }
            std::string word = fence.info.substr(0, end);
            for (char& ch : word)
            {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            return word == "mermaid";
        }

        std::string trimTrailingNewlines(std::string value)
        {
            while (!value.empty() && (value.back() == '\n' || value.back() == '\r'))
            {
                value.pop_back();
            }
            return value;
        }

        bool isAsciiSpace(char ch)
        {
            return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
        }

        std::size_t findDisplayMathClose(const std::string& text, std::size_t from)
        {
            std::size_t pos = from;
            while (pos + 1 < text.size())
            {
                if (text[pos] == '\\')
                {
                    pos += 2;
                    continue;
                }
                if (text[pos] == '$' && text[pos + 1] == '$')
                {
                    return pos;
                }
                ++pos;
            }
            return std::string::npos;
        }

        std::size_t skipInlineCode(const std::string& text, std::size_t pos,
            std::size_t lineEnd)
        {
            std::size_t run = 0;
            while (pos + run < lineEnd && text[pos + run] == '`')
            {
                ++run;
            }
            std::size_t search = pos + run;
            while (search < lineEnd)
            {
                if (text[search] != '`')
                {
                    ++search;
                    continue;
                }
                std::size_t closeRun = 0;
                while (search + closeRun < lineEnd && text[search + closeRun] == '`')
                {
                    ++closeRun;
                }
                if (closeRun == run)
                {
                    return search + closeRun;
                }
                search += closeRun;
            }
            return pos + run;
        }
    }

    std::vector<MarkdownMermaidRange> scanMermaidBlocks(const std::string& markdown)
    {
        std::vector<MarkdownMermaidRange> blocks;
        const std::vector<SourceLine> lines = splitSourceLines(markdown);
        std::size_t i = 0;
        while (i < lines.size())
        {
            const FenceInfo open = parseFence(markdown, lines[i]);
            if (!open.valid)
            {
                ++i;
                continue;
            }
            const int endLine = findFenceEnd(markdown, lines, i, open);
            if (isMermaidFence(open))
            {
                MarkdownMermaidRange block;
                block.start = lines[i].begin;
                block.contentStart = lines[i].next;
                block.closed = endLine >= 0;
                block.end = endLine >= 0
                    ? lines[static_cast<std::size_t>(endLine)].next
                    : markdown.size();
                block.contentEnd = endLine >= 0
                    ? lines[static_cast<std::size_t>(endLine)].begin
                    : markdown.size();
                if (block.contentEnd < block.contentStart)
                {
                    block.contentEnd = block.contentStart;
                }
                block.source = trimTrailingNewlines(markdown.substr(block.contentStart,
                    block.contentEnd - block.contentStart));
                block.indent = markdown.substr(lines[i].begin, open.indent);
                block.eol = lines[i].crlf ? "\r\n" : "\n";
                blocks.push_back(std::move(block));
            }
            i = endLine >= 0 ? static_cast<std::size_t>(endLine) + 1 : lines.size();
        }
        return blocks;
    }

    std::vector<MarkdownMathRange> scanMathRanges(const std::string& markdown)
    {
        std::vector<MarkdownMathRange> ranges;
        if (markdown.empty())
        {
            return ranges;
        }
        const std::vector<SourceLine> lines = splitSourceLines(markdown);
        std::vector<bool> inFence(lines.size(), false);
        for (std::size_t i = 0; i < lines.size();)
        {
            const FenceInfo open = parseFence(markdown, lines[i]);
            if (!open.valid)
            {
                ++i;
                continue;
            }
            inFence[i] = true;
            const int endLine = findFenceEnd(markdown, lines, i, open);
            if (endLine >= 0)
            {
                for (int j = static_cast<int>(i) + 1; j <= endLine; ++j)
                {
                    inFence[static_cast<std::size_t>(j)] = true;
                }
                i = static_cast<std::size_t>(endLine) + 1;
            }
            else
            {
                for (std::size_t j = i + 1; j < lines.size(); ++j)
                {
                    inFence[j] = true;
                }
                break;
            }
        }

        std::size_t lineIndex = 0;
        std::size_t resumePos = 0;
        while (lineIndex < lines.size())
        {
            if (inFence[lineIndex])
            {
                ++lineIndex;
                resumePos = 0;
                continue;
            }
            const SourceLine& line = lines[lineIndex];
            std::size_t pos = std::max(line.begin, resumePos);
            resumePos = 0;
            bool jumped = false;
            while (pos < line.contentEnd)
            {
                const char ch = markdown[pos];
                if (ch == '\\')
                {
                    pos += 2;
                    continue;
                }
                if (ch == '`')
                {
                    pos = skipInlineCode(markdown, pos, line.contentEnd);
                    continue;
                }
                if (ch == '$' && pos + 1 < line.contentEnd && markdown[pos + 1] == '$')
                {
                    const std::size_t close = findDisplayMathClose(markdown, pos + 2);
                    if (close == std::string::npos)
                    {
                        pos += 2;
                        continue;
                    }
                    std::size_t closeLine = lineIndex;
                    while (closeLine + 1 < lines.size()
                        && lines[closeLine + 1].begin <= close)
                    {
                        ++closeLine;
                    }
                    MarkdownMathRange range;
                    range.start = pos;
                    range.end = close + 2;
                    range.contentStart = pos + 2;
                    range.contentEnd = close;
                    range.display = true;
                    range.multiline = closeLine != lineIndex;
                    range.line = static_cast<int>(lineIndex) + 1;
                    ranges.push_back(range);
                    if (closeLine != lineIndex)
                    {
                        lineIndex = closeLine;
                        resumePos = close + 2;
                        jumped = true;
                        break;
                    }
                    pos = close + 2;
                    continue;
                }
                if (ch == '$' && pos + 1 < line.contentEnd
                    && markdown[pos + 1] != ' ' && markdown[pos + 1] != '\t')
                {
                    std::size_t close = pos + 1;
                    bool found = false;
                    while (close < line.contentEnd)
                    {
                        if (markdown[close] == '\\')
                        {
                            close += 2;
                            continue;
                        }
                        if (markdown[close] == '$')
                        {
                            if (close + 1 < line.contentEnd && markdown[close + 1] == '$')
                            {
                                close += 2;
                                continue;
                            }
                            if (close > pos + 1 && markdown[close - 1] != ' '
                                && markdown[close - 1] != '\t')
                            {
                                found = true;
                            }
                            break;
                        }
                        ++close;
                    }
                    if (found)
                    {
                        MarkdownMathRange range;
                        range.start = pos;
                        range.end = close + 1;
                        range.contentStart = pos + 1;
                        range.contentEnd = close;
                        range.line = static_cast<int>(lineIndex) + 1;
                        ranges.push_back(range);
                        pos = close + 1;
                        continue;
                    }
                }
                ++pos;
            }
            if (!jumped)
            {
                ++lineIndex;
            }
        }
        return ranges;
    }

    bool findMermaidBlockAt(const std::string& markdown, std::size_t caret,
        MarkdownMermaidRange& out)
    {
        for (const MarkdownMermaidRange& block : scanMermaidBlocks(markdown))
        {
            if (caret >= block.start && caret <= block.end)
            {
                out = block;
                return true;
            }
        }
        return false;
    }

    bool findMathRangeAt(const std::string& markdown, std::size_t caret,
        MarkdownMathRange& out)
    {
        for (const MarkdownMathRange& range : scanMathRanges(markdown))
        {
            if (caret >= range.start && caret <= range.end)
            {
                out = range;
                return true;
            }
        }
        return false;
    }

    std::string trimMarkdownObjectSource(const std::string& source)
    {
        std::size_t first = 0;
        while (first < source.size() && isAsciiSpace(source[first]))
        {
            ++first;
        }
        std::size_t last = source.size();
        while (last > first && isAsciiSpace(source[last - 1]))
        {
            --last;
        }
        return source.substr(first, last - first);
    }

    std::string formatMathSource(const std::string& source, bool display, bool multiline,
        const std::string& eol)
    {
        const std::string body = trimMarkdownObjectSource(source);
        if (body.empty())
        {
            return {};
        }
        if (!display)
        {
            return "$" + body + "$";
        }
        if (multiline)
        {
            return "$$" + eol + body + eol + "$$";
        }
        return "$$" + body + "$$";
    }

    std::string buildMermaidBlock(const std::string& source, const std::string& eol,
        const std::string& indent)
    {
        const std::string body = trimMarkdownObjectSource(source);
        std::string block = indent + "```mermaid" + eol;
        if (!body.empty())
        {
            block += body + eol;
        }
        block += indent + "```";
        return block;
    }

    std::string rebuildMermaidBlock(const std::string& markdown,
        const MarkdownMermaidRange& range, const std::string& source)
    {
        std::string block = buildMermaidBlock(source, range.eol, range.indent);
        if (range.end > range.start && range.end <= markdown.size()
            && markdown[range.end - 1] == '\n')
        {
            block += range.eol;
        }
        return block;
    }

    namespace
    {
        std::string_view sourceLineView(const std::string& markdown, const SourceLine& line)
        {
            return std::string_view(markdown).substr(line.begin, line.contentEnd - line.begin);
        }

        std::string_view trimViews(std::string_view text)
        {
            std::size_t first = 0;
            while (first < text.size() && (text[first] == ' ' || text[first] == '\t'))
            {
                ++first;
            }
            std::size_t last = text.size();
            while (last > first && (text[last - 1] == ' ' || text[last - 1] == '\t'))
            {
                --last;
            }
            return text.substr(first, last - first);
        }

        bool isBlankView(std::string_view text)
        {
            for (const char ch : text)
            {
                if (ch != ' ' && ch != '\t')
                {
                    return false;
                }
            }
            return true;
        }

        int leadingIndent(std::string_view text)
        {
            int width = 0;
            for (const char ch : text)
            {
                if (ch == ' ')
                {
                    ++width;
                }
                else if (ch == '\t')
                {
                    width += 4 - (width % 4);
                }
                else
                {
                    break;
                }
            }
            return width;
        }

        bool isAtxHeadingLine(std::string_view text)
        {
            std::size_t pos = 0;
            while (pos < text.size() && text[pos] == ' ' && pos < 3)
            {
                ++pos;
            }
            std::size_t hashes = 0;
            while (pos + hashes < text.size() && text[pos + hashes] == '#')
            {
                ++hashes;
            }
            if (hashes < 1 || hashes > 6)
            {
                return false;
            }
            return pos + hashes == text.size() || text[pos + hashes] == ' '
                || text[pos + hashes] == '\t';
        }

        bool isSetextUnderline(std::string_view text)
        {
            std::size_t pos = 0;
            while (pos < text.size() && text[pos] == ' ' && pos < 3)
            {
                ++pos;
            }
            if (pos >= text.size() || (text[pos] != '=' && text[pos] != '-'))
            {
                return false;
            }
            const char marker = text[pos];
            std::size_t count = 0;
            while (pos < text.size() && text[pos] == marker)
            {
                ++pos;
                ++count;
            }
            while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t'))
            {
                ++pos;
            }
            return count >= 1 && pos == text.size();
        }

        bool isThematicBreakLine(std::string_view text)
        {
            std::size_t pos = 0;
            while (pos < text.size() && text[pos] == ' ' && pos < 3)
            {
                ++pos;
            }
            if (pos < text.size() && text[pos] == ' ')
            {
                return false;
            }
            char marker = 0;
            int count = 0;
            for (; pos < text.size(); ++pos)
            {
                const char ch = text[pos];
                if (ch == ' ' || ch == '\t')
                {
                    continue;
                }
                if (ch != '*' && ch != '-' && ch != '_')
                {
                    return false;
                }
                if (marker == 0)
                {
                    marker = ch;
                }
                else if (ch != marker)
                {
                    return false;
                }
                ++count;
            }
            return count >= 3;
        }

        bool isQuoteLineView(std::string_view text)
        {
            std::size_t pos = 0;
            while (pos < text.size() && text[pos] == ' ' && pos < 3)
            {
                ++pos;
            }
            return pos < text.size() && text[pos] == '>';
        }

        struct ListMarkerInfo
        {
            bool valid = false;
            int indent = 0;
            int contentIndent = 0;
            std::size_t contentPos = 0;
        };

        ListMarkerInfo parseListMarkerInfo(std::string_view text)
        {
            ListMarkerInfo info;
            std::size_t pos = 0;
            int indent = 0;
            while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t'))
            {
                indent += text[pos] == ' ' ? 1 : 4;
                ++pos;
            }
            if (pos >= text.size())
            {
                return info;
            }
            std::size_t markerEnd = pos;
            const char ch = text[pos];
            if (ch == '-' || ch == '+' || ch == '*')
            {
                // 整行仅由同一符号与空白组成时是分割线，不是列表项。
                bool uniform = true;
                int markerCount = 0;
                for (std::size_t i = pos; i < text.size(); ++i)
                {
                    if (text[i] == ch)
                    {
                        ++markerCount;
                    }
                    else if (text[i] != ' ' && text[i] != '\t')
                    {
                        uniform = false;
                        break;
                    }
                }
                if (uniform && markerCount >= 3)
                {
                    return info;
                }
                markerEnd = pos + 1;
            }
            else if (ch >= '0' && ch <= '9')
            {
                std::size_t digits = pos;
                while (digits < text.size() && text[digits] >= '0' && text[digits] <= '9'
                    && digits - pos < 9)
                {
                    ++digits;
                }
                if (digits >= text.size() || (text[digits] != '.' && text[digits] != ')'))
                {
                    return info;
                }
                markerEnd = digits + 1;
            }
            else
            {
                return info;
            }
            if (markerEnd >= text.size()
                || (text[markerEnd] != ' ' && text[markerEnd] != '\t'))
            {
                return info;
            }
            std::size_t content = markerEnd;
            while (content < text.size() && (text[content] == ' ' || text[content] == '\t'))
            {
                ++content;
            }
            info.valid = true;
            info.indent = indent;
            info.contentIndent = indent + static_cast<int>(content - pos);
            info.contentPos = content;
            return info;
        }

        bool isTableDelimiterView(std::string_view text)
        {
            if (text.find('|') == std::string_view::npos)
            {
                return false;
            }
            const std::string_view trimmed = trimViews(text);
            bool anyCell = false;
            std::size_t pos = 0;
            while (pos <= trimmed.size())
            {
                const std::size_t pipe = trimmed.find('|', pos);
                const std::string_view cell = trimViews(pipe == std::string_view::npos
                    ? trimmed.substr(pos) : trimmed.substr(pos, pipe - pos));
                if (!cell.empty())
                {
                    std::size_t i = 0;
                    if (cell[i] == ':')
                    {
                        ++i;
                    }
                    std::size_t dashes = 0;
                    while (i < cell.size() && cell[i] == '-')
                    {
                        ++i;
                        ++dashes;
                    }
                    if (i < cell.size() && cell[i] == ':')
                    {
                        ++i;
                    }
                    if (dashes == 0 || i != cell.size())
                    {
                        return false;
                    }
                    anyCell = true;
                }
                else if (pos != 0 && pipe == std::string_view::npos)
                {
                    break;
                }
                if (pipe == std::string_view::npos)
                {
                    break;
                }
                pos = pipe + 1;
            }
            return anyCell;
        }

        bool hasTablePipe(std::string_view text)
        {
            return text.find('|') != std::string_view::npos && !isBlankView(text);
        }

        bool isFootnoteDefinitionLine(std::string_view text)
        {
            std::size_t pos = 0;
            while (pos < text.size() && text[pos] == ' ' && pos < 3)
            {
                ++pos;
            }
            if (pos + 2 >= text.size() || text[pos] != '[' || text[pos + 1] != '^')
            {
                return false;
            }
            const std::size_t close = text.find(']', pos + 2);
            return close != std::string_view::npos && close + 1 < text.size()
                && text[close + 1] == ':';
        }
    }

    MarkdownEditBlock findEditableMarkdownBlockAt(const std::string& markdown,
        std::size_t offset)
    {
        MarkdownEditBlock result;
        if (markdown.empty() || offset >= markdown.size())
        {
            return result;
        }
        const std::vector<SourceLine> lines = splitSourceLines(markdown);
        if (lines.empty())
        {
            return result;
        }
        std::size_t lineIndex = 0;
        {
            std::size_t lo = 0;
            std::size_t hi = lines.size();
            while (lo < hi)
            {
                const std::size_t mid = (lo + hi) / 2;
                if (lines[mid].begin <= offset)
                {
                    lo = mid + 1;
                }
                else
                {
                    hi = mid;
                }
            }
            lineIndex = lo == 0 ? 0 : lo - 1;
            if (lineIndex >= lines.size())
            {
                lineIndex = lines.size() - 1;
            }
        }
        const auto viewAt = [&markdown, &lines](std::size_t index)
        {
            return sourceLineView(markdown, lines[index]);
        };
        const auto isBlockStarter = [&](std::size_t index)
        {
            const std::string_view view = viewAt(index);
            return parseFence(markdown, lines[index]).valid || isAtxHeadingLine(view)
                || isQuoteLineView(view) || isThematicBreakLine(view)
                || parseListMarkerInfo(view).valid || isTableDelimiterView(view);
        };

        // 围栏代码块（含普通代码块与 Mermaid 图表）。
        for (std::size_t i = 0; i < lines.size();)
        {
            const FenceInfo open = parseFence(markdown, lines[i]);
            if (!open.valid)
            {
                ++i;
                continue;
            }
            const int endLine = findFenceEnd(markdown, lines, i, open);
            if (lineIndex >= i && (endLine < 0
                || lineIndex <= static_cast<std::size_t>(endLine)))
            {
                result.valid = true;
                result.kind = MarkdownEditBlockKind::CODE;
                result.start = lines[i].begin;
                result.end = endLine >= 0
                    ? lines[static_cast<std::size_t>(endLine)].contentEnd
                    : lines.back().contentEnd;
                return result;
            }
            i = endLine >= 0 ? static_cast<std::size_t>(endLine) + 1 : lines.size();
        }

        // 引用块：连续的 `>` 行连同其惰性续行作为一个引用块编辑。
        {
            std::size_t first = lineIndex;
            bool inQuote = isQuoteLineView(viewAt(first));
            if (!inQuote)
            {
                std::size_t probe = first;
                while (probe > 0 && !isBlankView(viewAt(probe - 1))
                    && !isBlockStarter(probe - 1))
                {
                    --probe;
                    if (isQuoteLineView(viewAt(probe)))
                    {
                        first = probe;
                        inQuote = true;
                        break;
                    }
                }
            }
            if (inQuote)
            {
                while (first > 0 && isQuoteLineView(viewAt(first - 1)))
                {
                    --first;
                }
                std::size_t last = std::max(first, lineIndex);
                while (last + 1 < lines.size())
                {
                    const std::string_view next = viewAt(last + 1);
                    if (isBlankView(next))
                    {
                        break;
                    }
                    if (isQuoteLineView(next))
                    {
                        ++last;
                        continue;
                    }
                    if (isBlockStarter(last + 1))
                    {
                        break;
                    }
                    ++last;
                }
                result.valid = true;
                result.kind = MarkdownEditBlockKind::QUOTE;
                result.start = lines[first].begin;
                result.end = lines[last].contentEnd;
                return result;
            }
        }

        // GFM 表格：定位分隔行后向前后扩展表头与数据行。
        {
            std::size_t delimiter = std::string::npos;
            if (lineIndex + 1 < lines.size() && isTableDelimiterView(viewAt(lineIndex + 1))
                && hasTablePipe(viewAt(lineIndex)))
            {
                delimiter = lineIndex + 1;
            }
            else
            {
                std::size_t probe = lineIndex;
                while (true)
                {
                    if (isTableDelimiterView(viewAt(probe)))
                    {
                        delimiter = probe;
                        break;
                    }
                    if (!hasTablePipe(viewAt(probe)) || probe == 0)
                    {
                        break;
                    }
                    --probe;
                }
            }
            if (delimiter != std::string::npos && delimiter > 0
                && !isBlankView(viewAt(delimiter - 1)))
            {
                std::size_t last = delimiter;
                while (last + 1 < lines.size() && hasTablePipe(viewAt(last + 1))
                    && !isBlockStarter(last + 1))
                {
                    ++last;
                }
                if (lineIndex >= delimiter - 1 && lineIndex <= last)
                {
                    result.valid = true;
                    result.kind = MarkdownEditBlockKind::TABLE;
                    result.start = lines[delimiter - 1].begin;
                    result.end = lines[last].contentEnd;
                    return result;
                }
            }
        }

        // 缩进代码块（4 空格 / Tab 开头）。
        if (leadingIndent(viewAt(lineIndex)) >= 4)
        {
            std::size_t first = lineIndex;
            while (first > 0 && !isBlankView(viewAt(first - 1))
                && leadingIndent(viewAt(first - 1)) >= 4)
            {
                --first;
            }
            std::size_t last = lineIndex;
            while (last + 1 < lines.size()
                && (isBlankView(viewAt(last + 1)) || leadingIndent(viewAt(last + 1)) >= 4))
            {
                ++last;
            }
            while (last > first && isBlankView(viewAt(last)))
            {
                --last;
            }
            if (leadingIndent(viewAt(first)) >= 4)
            {
                result.valid = true;
                result.kind = MarkdownEditBlockKind::CODE;
                result.start = lines[first].begin;
                result.end = lines[last].contentEnd;
                return result;
            }
        }

        // Setext 标题：两行（正文 + ===/--- 下划线）。
        if (isSetextUnderline(viewAt(lineIndex)) && lineIndex > 0
            && !isBlankView(viewAt(lineIndex - 1)) && !isBlockStarter(lineIndex - 1))
        {
            result.valid = true;
            result.kind = MarkdownEditBlockKind::HEADING;
            result.start = lines[lineIndex - 1].begin;
            result.end = lines[lineIndex].contentEnd;
            return result;
        }
        if (lineIndex + 1 < lines.size() && !isBlankView(viewAt(lineIndex))
            && !isBlockStarter(lineIndex) && isSetextUnderline(viewAt(lineIndex + 1)))
        {
            result.valid = true;
            result.kind = MarkdownEditBlockKind::HEADING;
            result.start = lines[lineIndex].begin;
            result.end = lines[lineIndex + 1].contentEnd;
            return result;
        }

        // 分隔线（出现在段落行之后时为 Setext 标题，已在上面优先处理）。
        if (isThematicBreakLine(viewAt(lineIndex)))
        {
            result.valid = true;
            result.kind = MarkdownEditBlockKind::HORIZONTAL_RULE;
            result.start = lines[lineIndex].begin;
            result.end = lines[lineIndex].contentEnd;
            return result;
        }

        // 列表项：编辑当前项（含其缩进的续行与嵌套子项）。
        {
            std::size_t itemStart = std::string::npos;
            if (parseListMarkerInfo(viewAt(lineIndex)).valid)
            {
                itemStart = lineIndex;
            }
            else
            {
                std::size_t probe = lineIndex;
                while (probe > 0)
                {
                    --probe;
                    const std::string_view previous = viewAt(probe);
                    if (isBlankView(previous))
                    {
                        break;
                    }
                    if (parseListMarkerInfo(previous).valid)
                    {
                        itemStart = probe;
                        break;
                    }
                    if (isBlockStarter(probe))
                    {
                        break;
                    }
                }
            }
            if (itemStart != std::string::npos)
            {
                const ListMarkerInfo marker = parseListMarkerInfo(viewAt(itemStart));
                std::size_t last = itemStart;
                for (std::size_t k = itemStart + 1; k < lines.size(); ++k)
                {
                    const std::string_view current = viewAt(k);
                    if (isBlankView(current))
                    {
                        std::size_t next = k + 1;
                        while (next < lines.size() && isBlankView(viewAt(next)))
                        {
                            ++next;
                        }
                        if (next < lines.size() && marker.contentIndent > 0
                            && leadingIndent(viewAt(next)) >= marker.contentIndent)
                        {
                            k = next - 1;
                            continue;
                        }
                        break;
                    }
                    const ListMarkerInfo nextMarker = parseListMarkerInfo(current);
                    if (nextMarker.valid && nextMarker.indent <= marker.indent)
                    {
                        break;
                    }
                    if (nextMarker.valid && nextMarker.indent > marker.indent)
                    {
                        last = k;
                        continue;
                    }
                    const int indentation = leadingIndent(current);
                    if (indentation >= marker.contentIndent || indentation > marker.indent)
                    {
                        last = k;
                        continue;
                    }
                    if (isBlockStarter(k))
                    {
                        break;
                    }
                    last = k;   // 列表项的惰性续行
                }
                result.valid = true;
                result.kind = MarkdownEditBlockKind::LIST;
                result.start = lines[itemStart].begin;
                result.end = lines[last].contentEnd;
                return result;
            }
        }

        // ATX 标题：单行。
        if (isAtxHeadingLine(viewAt(lineIndex)))
        {
            result.valid = true;
            result.kind = MarkdownEditBlockKind::HEADING;
            result.start = lines[lineIndex].begin;
            result.end = lines[lineIndex].contentEnd;
            return result;
        }

        // 段落（含脚注定义）与连续行合并。
        std::size_t first = lineIndex;
        while (first > 0)
        {
            const std::string_view previous = viewAt(first - 1);
            if (isBlankView(previous) || isBlockStarter(first - 1)
                || isTableDelimiterView(previous) || isSetextUnderline(previous))
            {
                break;
            }
            --first;
        }
        std::size_t last = lineIndex;
        while (last + 1 < lines.size())
        {
            const std::string_view next = viewAt(last + 1);
            if (isBlankView(next) || isBlockStarter(last + 1)
                || isTableDelimiterView(next) || isSetextUnderline(next))
            {
                break;
            }
            ++last;
        }
        result.valid = true;
        result.kind = isFootnoteDefinitionLine(viewAt(first))
            ? MarkdownEditBlockKind::FOOTNOTE : MarkdownEditBlockKind::PARAGRAPH;
        result.start = lines[first].begin;
        result.end = lines[last].contentEnd;
        return result;
    }

    MarkdownEditableLine findEditableMarkdownLineAt(const std::string& markdown,
        std::size_t offset)
    {
        MarkdownEditableLine result;
        if (markdown.empty() || offset >= markdown.size())
        {
            return result;
        }
        const MarkdownEditBlock block = findEditableMarkdownBlockAt(markdown, offset);
        if (!block.valid || block.kind == MarkdownEditBlockKind::CODE
            || block.kind == MarkdownEditBlockKind::TABLE
            || block.kind == MarkdownEditBlockKind::HORIZONTAL_RULE)
        {
            return result;
        }
        const std::vector<SourceLine> lines = splitSourceLines(markdown);
        if (lines.empty())
        {
            return result;
        }
        std::size_t lineIndex = 0;
        {
            std::size_t lo = 0;
            std::size_t hi = lines.size();
            while (lo < hi)
            {
                const std::size_t mid = (lo + hi) / 2;
                if (lines[mid].begin <= offset)
                {
                    lo = mid + 1;
                }
                else
                {
                    hi = mid;
                }
            }
            lineIndex = lo == 0 ? 0 : lo - 1;
            if (lineIndex >= lines.size())
            {
                lineIndex = lines.size() - 1;
            }
        }
        const SourceLine& line = lines[lineIndex];
        const std::string_view view = sourceLineView(markdown, line);
        if (isBlankView(view) || isSetextUnderline(view))
        {
            return result;
        }

        std::size_t prefixLen = 0;
        // 块级前缀只负责定位正文起点，编辑时保持在行首并在提交时原样拼回。
        if (isQuoteLineView(view))
        {
            result.kind = MarkdownEditBlockKind::QUOTE;
            while (prefixLen < view.size())
            {
                std::size_t afterSpaces = prefixLen;
                std::size_t spaces = 0;
                while (afterSpaces < view.size() && view[afterSpaces] == ' ' && spaces < 3)
                {
                    ++afterSpaces;
                    ++spaces;
                }
                if (afterSpaces >= view.size() || view[afterSpaces] != '>')
                {
                    break;
                }
                prefixLen = afterSpaces + 1;
                if (prefixLen < view.size()
                    && (view[prefixLen] == ' ' || view[prefixLen] == '\t'))
                {
                    ++prefixLen;
                }
            }
        }
        else if (const ListMarkerInfo marker = parseListMarkerInfo(view); marker.valid)
        {
            result.kind = MarkdownEditBlockKind::LIST;
            prefixLen = marker.contentPos;
            if (prefixLen + 2 < view.size() && view[prefixLen] == '['
                && (view[prefixLen + 1] == ' ' || view[prefixLen + 1] == 'x'
                    || view[prefixLen + 1] == 'X')
                && view[prefixLen + 2] == ']'
                && (prefixLen + 3 == view.size() || view[prefixLen + 3] == ' '
                    || view[prefixLen + 3] == '\t'))
            {
                prefixLen += 3;
                while (prefixLen < view.size()
                    && (view[prefixLen] == ' ' || view[prefixLen] == '\t'))
                {
                    ++prefixLen;
                }
            }
        }
        else if (isFootnoteDefinitionLine(view))
        {
            result.kind = MarkdownEditBlockKind::FOOTNOTE;
            const std::size_t close = view.find(']');
            prefixLen = close == std::string_view::npos ? 0 : close + 2;
            while (prefixLen < view.size()
                && (view[prefixLen] == ' ' || view[prefixLen] == '\t'))
            {
                ++prefixLen;
            }
        }
        else if (isAtxHeadingLine(view))
        {
            result.kind = MarkdownEditBlockKind::HEADING;
            std::size_t spaces = 0;
            while (prefixLen < view.size() && view[prefixLen] == ' ' && spaces < 3)
            {
                ++prefixLen;
                ++spaces;
            }
            while (prefixLen < view.size() && view[prefixLen] == '#')
            {
                ++prefixLen;
            }
            while (prefixLen < view.size()
                && (view[prefixLen] == ' ' || view[prefixLen] == '\t'))
            {
                ++prefixLen;
            }
        }
        else
        {
            result.kind = block.kind;
            while (prefixLen < view.size()
                && (view[prefixLen] == ' ' || view[prefixLen] == '\t'))
            {
                ++prefixLen;
            }
        }
        if (prefixLen > view.size())
        {
            prefixLen = view.size();
        }
        result.valid = true;
        result.lineStart = line.begin;
        result.lineEnd = line.contentEnd;
        result.contentStart = line.begin + prefixLen;
        result.prefix.assign(view.substr(0, prefixLen));
        return result;
    }
}
