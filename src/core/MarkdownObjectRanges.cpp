#include "MarkdownObjectRanges.h"

#include <algorithm>
#include <cctype>

#include "TextUtils.h"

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
            // 已闭合代码块的 end 指向关闭围栏下一行的起点；该位置属于后续内容，
            // 若用 <= 判断会把相邻图表或紧接图表下方的新行误判为上一个代码块。
            const bool inside = caret >= block.start
                && (caret < block.end || (!block.closed && caret <= block.end));
            if (inside)
            {
                out = block;
                return true;
            }
            if (caret < block.start)
            {
                break;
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
        // 三级及更深层级的列表项同样带有 4 空格以上缩进，需先确认它是否隶属于上文的列表项，
        // 避免被误判为缩进代码块而无法进入行内实时编辑。
        bool indentedCode = leadingIndent(viewAt(lineIndex)) >= 4;
        if (indentedCode)
        {
            const ListMarkerInfo marker = parseListMarkerInfo(viewAt(lineIndex));
            if (marker.valid)
            {
                for (std::size_t probe = lineIndex; probe > 0;)
                {
                    --probe;
                    const std::string_view previous = viewAt(probe);
                    if (isBlankView(previous))
                    {
                        continue;
                    }
                    const ListMarkerInfo parent = parseListMarkerInfo(previous);
                    if (parent.valid)
                    {
                        if (parent.indent < marker.indent
                            && marker.indent >= parent.contentIndent
                            && marker.indent < parent.contentIndent + 4)
                        {
                            indentedCode = false;
                            break;
                        }
                        continue;
                    }
                    if (leadingIndent(previous) == 0 || isBlockStarter(probe))
                    {
                        break;
                    }
                }
            }
        }
        if (indentedCode)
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

    bool isMarkdownMarkerOnlyLine(std::string_view line)
    {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
        {
            line.remove_suffix(1);
        }
        if (line.empty() || isBlankView(line) || isThematicBreakLine(line))
        {
            return false;
        }
        std::size_t pos = 0;
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t'))
        {
            ++pos;
        }
        if (pos >= line.size())
        {
            return false;
        }
        const std::string_view body = line.substr(pos);
        // 引用标记：可多层 `>`，每层后可跟空白。
        {
            std::size_t at = 0;
            bool any = false;
            while (at < body.size() && body[at] == '>')
            {
                any = true;
                ++at;
                while (at < body.size() && (body[at] == ' ' || body[at] == '\t'))
                {
                    ++at;
                }
            }
            if (any && at == body.size())
            {
                return true;
            }
        }
        // 标题标记：1-6 个 `#`，后可跟空白。
        {
            std::size_t hashes = 0;
            while (hashes < body.size() && body[hashes] == '#')
            {
                ++hashes;
            }
            if (hashes >= 1 && hashes <= 6)
            {
                std::size_t at = hashes;
                while (at < body.size() && (body[at] == ' ' || body[at] == '\t'))
                {
                    ++at;
                }
                if (at == body.size())
                {
                    return true;
                }
            }
        }
        // 无序 / 任务列表标记：`-`、`*`、`+` 后可无空白或仅空白，或跟 `[ ]` / `[x]`。
        if (body[0] == '-' || body[0] == '*' || body[0] == '+')
        {
            std::size_t at = 1;
            if (at == body.size())
            {
                return true;
            }
            if (body[at] != ' ' && body[at] != '\t')
            {
                return false;
            }
            while (at < body.size() && (body[at] == ' ' || body[at] == '\t'))
            {
                ++at;
            }
            if (at == body.size())
            {
                return true;
            }
            if (at + 2 < body.size() && body[at] == '['
                && (body[at + 1] == ' ' || body[at + 1] == 'x' || body[at + 1] == 'X')
                && body[at + 2] == ']')
            {
                std::size_t end = at + 3;
                while (end < body.size() && (body[end] == ' ' || body[end] == '\t'))
                {
                    ++end;
                }
                if (end == body.size())
                {
                    return true;
                }
            }
            return false;
        }
        // 有序列表标记：最多 9 位数字 + `.` / `)`，后可跟空白。
        if (body[0] >= '0' && body[0] <= '9')
        {
            std::size_t at = 0;
            while (at < body.size() && body[at] >= '0' && body[at] <= '9' && at < 9)
            {
                ++at;
            }
            if (at < body.size() && (body[at] == '.' || body[at] == ')'))
            {
                ++at;
                while (at < body.size() && (body[at] == ' ' || body[at] == '\t'))
                {
                    ++at;
                }
                if (at == body.size())
                {
                    return true;
                }
            }
        }
        return false;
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
        if (isBlankView(view)
            || (isSetextUnderline(view) && !parseListMarkerInfo(view).valid
                && !isMarkdownMarkerOnlyLine(view)))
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

    namespace
    {
        struct InlineSpanInfo
        {
            MarkdownInlineEditKind kind = MarkdownInlineEditKind::PLAIN;
            std::size_t start = 0;
            std::size_t end = 0;
            std::size_t contentStart = 0;
            std::size_t contentEnd = 0;
        };

        bool IsAsciiSpaceByte(char ch)
        {
            return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
        }

        bool IsAsciiAlnumByte(char ch)
        {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z')
                || (ch >= 'A' && ch <= 'Z') || static_cast<unsigned char>(ch) >= 0x80;
        }

        bool IsAsciiPunctByte(char ch)
        {
            return ch != 0 && !IsAsciiSpaceByte(ch) && !IsAsciiAlnumByte(ch);
        }

        bool IsEscapedBefore(const std::string& text, std::size_t pos, std::size_t base)
        {
            std::size_t backslashes = 0;
            while (pos > base && text[pos - 1] == '\\')
            {
                ++backslashes;
                --pos;
            }
            return (backslashes % 2) == 1;
        }

        bool EqualsIgnoreCaseAscii(const std::string& text, std::size_t pos, std::size_t end,
            const char* word)
        {
            std::size_t i = 0;
            for (; word[i] != '\0'; ++i)
            {
                if (pos + i >= end)
                {
                    return false;
                }
                char ch = text[pos + i];
                if (ch >= 'A' && ch <= 'Z')
                {
                    ch = static_cast<char>(ch - 'A' + 'a');
                }
                if (ch != word[i])
                {
                    return false;
                }
            }
            return true;
        }

        /** @brief 解析 <span ...> 开标签，返回 '>' 之后的位置；非 span 标签返回 0。 */
        std::size_t MatchSpanOpenTag(const std::string& text, std::size_t pos, std::size_t end)
        {
            if (pos + 5 > end || text[pos] != '<' || !EqualsIgnoreCaseAscii(text, pos + 1, end, "span"))
            {
                return 0;
            }
            std::size_t i = pos + 5;
            if (i >= end || (text[i] != '>' && !IsAsciiSpaceByte(text[i])))
            {
                return 0;
            }
            while (i < end && text[i] != '>')
            {
                if (text[i] == '<')
                {
                    return 0;
                }
                ++i;
            }
            return i < end ? i + 1 : 0;
        }

        /** @brief 解析 </span> 闭标签，返回 '>' 之后的位置；不匹配返回 0。 */
        std::size_t MatchSpanCloseTag(const std::string& text, std::size_t pos, std::size_t end)
        {
            if (pos + 6 > end || text[pos] != '<' || text[pos + 1] != '/'
                || !EqualsIgnoreCaseAscii(text, pos + 2, end, "span"))
            {
                return 0;
            }
            std::size_t i = pos + 6;
            while (i < end && IsAsciiSpaceByte(text[i]))
            {
                ++i;
            }
            return (i < end && text[i] == '>') ? i + 1 : 0;
        }

        /** @brief 解析 <http://...> / <mailto:...> / <user@example.com> 自动链接。 */
        std::size_t MatchAutolink(const std::string& text, std::size_t pos, std::size_t end)
        {
            if (text[pos] != '<')
            {
                return 0;
            }
            std::size_t close = pos + 1;
            while (close < end && text[close] != '>' && !IsAsciiSpaceByte(text[close]))
            {
                if (text[close] == '<')
                {
                    return 0;
                }
                ++close;
            }
            if (close >= end || text[close] != '>')
            {
                return 0;
            }
            const std::string_view inner(text.data() + pos + 1, close - pos - 1);
            const bool hasScheme = inner.find("://") != std::string_view::npos
                || inner.rfind("mailto:", 0) == 0;
            const bool looksEmail = inner.find('@') != std::string_view::npos
                && inner.find(':') == std::string_view::npos
                && inner.find('@') > 0 && inner.find('@') + 1 < inner.size();
            return (hasScheme || looksEmail) ? close + 1 : 0;
        }

        std::size_t FindMatchingBracket(const std::string& text, std::size_t openPos,
            std::size_t end)
        {
            std::size_t depth = 0;
            for (std::size_t i = openPos + 1; i < end; ++i)
            {
                if (text[i] == '\\' && i + 1 < end)
                {
                    ++i;
                    continue;
                }
                if (text[i] == '[')
                {
                    ++depth;
                }
                else if (text[i] == ']')
                {
                    if (depth == 0)
                    {
                        return i;
                    }
                    --depth;
                }
            }
            return std::string::npos;
        }

        std::size_t FindMatchingParen(const std::string& text, std::size_t openPos,
            std::size_t end)
        {
            std::size_t depth = 0;
            for (std::size_t i = openPos + 1; i < end; ++i)
            {
                if (text[i] == '\\' && i + 1 < end)
                {
                    ++i;
                    continue;
                }
                if (text[i] == '(')
                {
                    ++depth;
                }
                else if (text[i] == ')')
                {
                    if (depth == 0)
                    {
                        return i;
                    }
                    --depth;
                }
            }
            return std::string::npos;
        }

        /** @brief 扫描单行内联构造（链接 / 行内代码 / span / 高亮 / 强调 / 删除线），返回含标记符的范围。 */
        std::vector<InlineSpanInfo> ScanInlineSpans(const std::string& text,
            std::size_t base, std::size_t end)
        {
            std::vector<InlineSpanInfo> spans;
            if (base >= end || end > text.size())
            {
                return spans;
            }
            const std::size_t length = end - base;
            std::vector<unsigned char> noMarkup(length, 0);
            const auto blocked = [&noMarkup, base](std::size_t pos)
            {
                return noMarkup[pos - base] != 0;
            };
            const auto block = [&noMarkup, base, end](std::size_t from, std::size_t to)
            {
                from = std::max(from, base);
                to = std::min(to, end);
                for (std::size_t k = from; k < to; ++k)
                {
                    noMarkup[k - base] = 1;
                }
            };
            struct SpanTagOpen
            {
                std::size_t tagStart = 0;
                std::size_t contentStart = 0;
            };
            std::vector<SpanTagOpen> spanStack;

            // 第一遍：反斜杠转义、行内代码、自动链接、span 标签、链接与图片。
            std::size_t i = base;
            while (i < end)
            {
                const char ch = text[i];
                if (ch == '\\' && i + 1 < end)
                {
                    block(i, i + 2);
                    i += 2;
                    continue;
                }
                if (ch == '`')
                {
                    std::size_t run = 0;
                    while (i + run < end && text[i + run] == '`')
                    {
                        ++run;
                    }
                    std::size_t search = i + run;
                    std::size_t close = std::string::npos;
                    while (search < end)
                    {
                        if (text[search] != '`')
                        {
                            ++search;
                            continue;
                        }
                        std::size_t closeRun = 0;
                        while (search + closeRun < end && text[search + closeRun] == '`')
                        {
                            ++closeRun;
                        }
                        if (closeRun == run)
                        {
                            close = search;
                            break;
                        }
                        search += closeRun;
                    }
                    if (close != std::string::npos)
                    {
                        spans.push_back({ MarkdownInlineEditKind::CODE, i, close + run,
                            i + run, close });
                        block(i, close + run);
                        i = close + run;
                    }
                    else
                    {
                        i += run;
                    }
                    continue;
                }
                if (ch == '<')
                {
                    if (const std::size_t tagEnd = MatchSpanOpenTag(text, i, end); tagEnd != 0)
                    {
                        spanStack.push_back({ i, tagEnd });
                        block(i, tagEnd);
                        i = tagEnd;
                        continue;
                    }
                    if (const std::size_t closeEnd = MatchSpanCloseTag(text, i, end); closeEnd != 0)
                    {
                        if (!spanStack.empty())
                        {
                            const SpanTagOpen open = spanStack.back();
                            spanStack.pop_back();
                            spans.push_back({ MarkdownInlineEditKind::TEXT_COLOR,
                                open.tagStart, closeEnd, open.contentStart, i });
                        }
                        block(i, closeEnd);
                        i = closeEnd;
                        continue;
                    }
                    if (const std::size_t autoEnd = MatchAutolink(text, i, end); autoEnd != 0)
                    {
                        spans.push_back({ MarkdownInlineEditKind::LINK, i, autoEnd, i + 1,
                            autoEnd - 1 });
                        block(i, autoEnd);
                        i = autoEnd;
                        continue;
                    }
                    ++i;
                    continue;
                }
                const bool image = ch == '!' && i + 1 < end && text[i + 1] == '[';
                if (ch == '[' || image)
                {
                    const std::size_t labelStart = i + (image ? 2 : 1);
                    const std::size_t closeBracket = FindMatchingBracket(text, labelStart - 1, end);
                    if (closeBracket != std::string::npos && closeBracket > labelStart)
                    {
                        if (!image && text[labelStart] == '^' && closeBracket > labelStart + 1)
                        {
                            spans.push_back({ MarkdownInlineEditKind::FOOTNOTE_REF, i,
                                closeBracket + 1, labelStart + 1, closeBracket });
                            block(i, closeBracket + 1);
                            i = closeBracket + 1;
                            continue;
                        }
                        std::size_t spanEnd = std::string::npos;
                        std::size_t suffixStart = closeBracket + 1;
                        if (suffixStart < end && text[suffixStart] == '(')
                        {
                            const std::size_t closeParen = FindMatchingParen(text, suffixStart, end);
                            if (closeParen != std::string::npos)
                            {
                                spanEnd = closeParen + 1;
                            }
                        }
                        else if (suffixStart < end && text[suffixStart] == '[')
                        {
                            const std::size_t refClose = text.find(']', suffixStart + 1);
                            if (refClose != std::string::npos && refClose < end)
                            {
                                spanEnd = refClose + 1;
                            }
                        }
                        if (spanEnd != std::string::npos)
                        {
                            const MarkdownInlineEditKind kind = image
                                ? MarkdownInlineEditKind::IMAGE : MarkdownInlineEditKind::LINK;
                            spans.push_back({ kind, i, spanEnd, labelStart, closeBracket });
                            block(i, labelStart);
                            block(closeBracket, spanEnd);
                            if (image)
                            {
                                block(labelStart, closeBracket);
                                i = spanEnd;
                            }
                            else
                            {
                                i = labelStart;   // 链接文字内部仍允许强调 / 高亮等嵌套片段
                            }
                            continue;
                        }
                    }
                    ++i;
                    continue;
                }
                ++i;
            }

            // 第二遍：高亮 ==...== 与强调 / 粗体 / 删除线分隔符配对。
            struct DelimiterEntry
            {
                char ch = 0;
                std::size_t pos = 0;
                std::size_t count = 0;
                bool canOpen = false;
                bool matched = false;
            };
            std::vector<DelimiterEntry> stack;
            i = base;
            while (i < end)
            {
                const char ch = text[i];
                if ((ch != '*' && ch != '_' && ch != '~' && ch != '=') || blocked(i))
                {
                    ++i;
                    continue;
                }
                if (IsEscapedBefore(text, i, base))
                {
                    ++i;
                    continue;
                }
                if (ch == '=')
                {
                    if (i + 1 >= end || text[i + 1] != '='
                        || (i > base && text[i - 1] == '=')
                        || (i + 2 < end && text[i + 2] == '='))
                    {
                        ++i;
                        continue;
                    }
                    const char prev = i > base ? text[i - 1] : 0;
                    const char next = i + 2 < end ? text[i + 2] : 0;
                    const bool canOpen = next != 0 && !IsAsciiSpaceByte(next);
                    const bool canClose = prev != 0 && !IsAsciiSpaceByte(prev);
                    bool paired = false;
                    if (canClose)
                    {
                        for (std::size_t k = stack.size(); k-- > 0;)
                        {
                            DelimiterEntry& open = stack[k];
                            if (open.matched || !open.canOpen || open.ch != '=')
                            {
                                continue;
                            }
                            open.matched = true;
                            spans.push_back({ MarkdownInlineEditKind::HIGHLIGHT, open.pos,
                                i + 2, open.pos + 2, i });
                            paired = true;
                            break;
                        }
                    }
                    if (!paired && canOpen)
                    {
                        stack.push_back({ '=', i, 2, true, false });
                    }
                    i += 2;
                    continue;
                }

                std::size_t run = 0;
                while (i + run < end && text[i + run] == ch && !blocked(i + run))
                {
                    ++run;
                }
                if (run == 0)
                {
                    ++i;
                    continue;
                }
                const char prev = i > base ? text[i - 1] : 0;
                const char next = i + run < end ? text[i + run] : 0;
                const bool nextSpace = next == 0 || IsAsciiSpaceByte(next);
                const bool prevSpace = prev == 0 || IsAsciiSpaceByte(prev);
                const bool nextPunct = IsAsciiPunctByte(next);
                const bool prevPunct = IsAsciiPunctByte(prev);
                bool canOpen = !nextSpace && (!nextPunct || prevSpace || prevPunct);
                bool canClose = !prevSpace && (!prevPunct || nextSpace || nextPunct);
                if (ch == '_' && IsAsciiAlnumByte(prev) && IsAsciiAlnumByte(next))
                {
                    canOpen = false;
                    canClose = false;
                }
                bool paired = false;
                if (canClose)
                {
                    for (std::size_t k = stack.size(); k-- > 0;)
                    {
                        DelimiterEntry& open = stack[k];
                        if (open.matched || !open.canOpen || open.ch != ch)
                        {
                            continue;
                        }
                        std::size_t use = std::min(open.count, run);
                        if (ch == '~')
                        {
                            use = std::min<std::size_t>(use, 2);
                        }
                        else if (use > 2)
                        {
                            use = (open.count == run) ? run : 2;
                        }
                        if (use == 0)
                        {
                            continue;
                        }
                        MarkdownInlineEditKind kind = MarkdownInlineEditKind::EMPHASIS;
                        if (ch == '~')
                        {
                            kind = MarkdownInlineEditKind::STRIKETHROUGH;
                        }
                        else if (use >= 2)
                        {
                            kind = MarkdownInlineEditKind::STRONG;
                        }
                        open.matched = true;
                        spans.push_back({ kind, open.pos + (open.count - use),
                            i + use, open.pos + open.count, i });
                        paired = true;
                        break;
                    }
                }
                if (!paired && canOpen)
                {
                    stack.push_back({ ch, i, run, true, false });
                }
                i += run;
            }
            return spans;
        }
    }

    bool endsWithCompletedMarkdownSpan(const std::string& line)
    {
        if (line.empty()) return false;
        const auto span = findMarkdownInlineEditSpanAt(line, line.size() - 1);
        if (!span.valid || span.kind == MarkdownInlineEditKind::PLAIN || span.end != line.size())
            return false;
        const char marker = line.back();
        if ((marker == '*' || marker == '_' || marker == '~' || marker == '`')
            && span.start > 0 && line[span.start - 1] == marker) return false;
        return true;
    }

    MarkdownInlineEditSpan findMarkdownInlineEditSpanAt(const std::string& markdown,
        std::size_t offset)
    {
        MarkdownInlineEditSpan result;
        if (markdown.empty() || offset >= markdown.size())
        {
            return result;
        }
        std::size_t lineStart = offset;
        while (lineStart > 0 && markdown[lineStart - 1] != '\n' && markdown[lineStart - 1] != '\r')
        {
            --lineStart;
        }
        std::size_t lineEnd = offset;
        while (lineEnd < markdown.size() && markdown[lineEnd] != '\n' && markdown[lineEnd] != '\r')
        {
            ++lineEnd;
        }
        const MarkdownEditableLine line = findEditableMarkdownLineAt(markdown, offset);
        if (!line.valid || line.contentStart < lineStart || line.contentStart > lineEnd
            || offset < line.contentStart || offset >= lineEnd)
        {
            return result;
        }
        const std::vector<InlineSpanInfo> spans = ScanInlineSpans(markdown,
            line.contentStart, lineEnd);
        const InlineSpanInfo* best = nullptr;
        for (const InlineSpanInfo& span : spans)
        {
            if (offset < span.start || offset >= span.end)
            {
                continue;
            }
            if (best == nullptr || (span.end - span.start) < (best->end - best->start)
                || ((span.end - span.start) == (best->end - best->start)
                    && span.start > best->start))
            {
                best = &span;
            }
        }
        if (best != nullptr)
        {
            result.valid = true;
            result.kind = best->kind;
            result.start = best->start;
            result.end = best->end;
            result.contentStart = best->contentStart;
            result.contentEnd = best->contentEnd;
            return result;
        }
        std::size_t plainStart = line.contentStart;
        std::size_t plainEnd = lineEnd;
        for (const InlineSpanInfo& span : spans)
        {
            if (span.end <= offset)
            {
                plainStart = std::max(plainStart, span.end);
            }
            else if (span.start > offset)
            {
                plainEnd = std::min(plainEnd, span.start);
            }
        }
        if (plainStart >= plainEnd)
        {
            return result;
        }
        // 普通文本片段去掉与相邻标记之间的分隔空白，避免整段替换时吞掉排版空格；
        // 点击位置本身落在空白上时仍保留完整区间，保证空白处也能点击定位。
        std::size_t trimmedStart = plainStart;
        std::size_t trimmedEnd = plainEnd;
        while (trimmedStart < trimmedEnd
            && (markdown[trimmedStart] == ' ' || markdown[trimmedStart] == '\t'))
        {
            ++trimmedStart;
        }
        while (trimmedEnd > trimmedStart
            && (markdown[trimmedEnd - 1] == ' ' || markdown[trimmedEnd - 1] == '\t'))
        {
            --trimmedEnd;
        }
        if (trimmedStart < trimmedEnd && offset >= trimmedStart && offset < trimmedEnd)
        {
            plainStart = trimmedStart;
            plainEnd = trimmedEnd;
        }
        result.valid = true;
        result.kind = MarkdownInlineEditKind::PLAIN;
        result.start = plainStart;
        result.end = plainEnd;
        result.contentStart = plainStart;
        result.contentEnd = plainEnd;
        return result;
    }

    std::vector<std::size_t> mapRenderedTextToSource(const std::string& markdown,
        std::size_t sourceStart, std::size_t sourceEnd, const std::wstring& rendered)
    {
        sourceStart = std::min(sourceStart, markdown.size());
        sourceEnd = std::min(std::max(sourceEnd, sourceStart), markdown.size());
        std::vector<std::size_t> boundaries(rendered.size() + 1, sourceStart);
        // 普通长段落直接按 UTF-8 的字符边界前进，避免为每个字单独转码。
        const auto utf8 = text::wideToUtf8(rendered);
        if (sourceEnd - sourceStart == utf8.size() && markdown.compare(sourceStart, utf8.size(), utf8) == 0)
        {
            std::size_t byte = sourceStart;
            for (std::size_t i = 0; i < rendered.size(); ++i)
            {
                const wchar_t ch = rendered[i];
                if (ch < 0xdc00 || ch > 0xdfff)
                    byte += ch < 0x80 ? 1 : ch < 0x800 ? 2 : ch <= 0xdbff && ch >= 0xd800 ? 4 : 3;
                boundaries[i + 1] = byte;
            }
            return boundaries;
        }
        std::size_t sourcePos = sourceStart;
        std::size_t renderPos = 0;
        while (renderPos < rendered.size())
        {
            if (sourcePos >= sourceEnd)
            {
                for (std::size_t k = renderPos; k <= rendered.size(); ++k)
                {
                    boundaries[k] = sourceEnd;
                }
                return boundaries;
            }
            std::size_t charLength = 1;
            const unsigned char lead = static_cast<unsigned char>(markdown[sourcePos]);
            if ((lead & 0xE0) == 0xC0)
            {
                charLength = 2;
            }
            else if ((lead & 0xF0) == 0xE0)
            {
                charLength = 3;
            }
            else if ((lead & 0xF8) == 0xF0)
            {
                charLength = 4;
            }
            charLength = std::min(charLength, sourceEnd - sourcePos);
            const std::wstring sourceChar = text::utf8ToWide(
                markdown.substr(sourcePos, charLength));
            // 软换行渲染为单个空格：直接把该空格映射到源码换行符，随后继续对齐下一行内容。
            if (rendered[renderPos] == L' '
                && (markdown[sourcePos] == '\n' || markdown[sourcePos] == '\r'))
            {
                std::size_t afterBreak = sourcePos + charLength;
                if (markdown[sourcePos] == '\r' && afterBreak < sourceEnd
                    && markdown[afterBreak] == '\n')
                {
                    ++afterBreak;
                }
                boundaries[renderPos] = sourcePos;
                boundaries[renderPos + 1] = afterBreak;
                ++renderPos;
                sourcePos = afterBreak;
                continue;
            }
            if (!sourceChar.empty()
                && renderPos + sourceChar.size() <= rendered.size()
                && rendered.compare(renderPos, sourceChar.size(), sourceChar) == 0)
            {
                boundaries[renderPos] = sourcePos;
                for (std::size_t k = 1; k <= sourceChar.size(); ++k)
                {
                    boundaries[renderPos + k] = sourcePos + charLength;
                }
                renderPos += sourceChar.size();
                sourcePos += charLength;
            }
            else
            {
                // 跳过源码中的语法标记 / 反斜杠 / 软换行与块前缀，边界随之前移到下一个候选字符。
                sourcePos += charLength;
                boundaries[renderPos] = sourcePos;
            }
        }
        return boundaries;
    }

    MarkdownInlineEditSpan resolveMarkdownInlineEdit(const std::string& markdown,
        std::size_t sourceStart, std::size_t sourceEnd, const std::wstring& rendered,
        std::size_t glyph, std::size_t caret, std::size_t& caretByte)
    {
        caretByte = std::string::npos;
        if (sourceStart >= sourceEnd || sourceEnd > markdown.size() || glyph >= rendered.size())
        {
            return {};
        }
        const auto map = mapRenderedTextToSource(markdown, sourceStart, sourceEnd, rendered);
        const std::size_t offset = map[glyph];
        if (offset >= sourceEnd || markdown[offset] == '\r' || markdown[offset] == '\n')
        {
            return {};
        }
        MarkdownInlineEditSpan span = findMarkdownInlineEditSpanAt(markdown, offset);
        if (!span.valid)
        {
            return {};
        }
        if (span.kind == MarkdownInlineEditKind::PLAIN)
        {
            // 合并 Run 可能跨软换行、转义或隐藏语法。只让连续可见文字进入输入框。
            span.start = std::max(span.start, sourceStart);
            span.end = std::min(span.end, sourceEnd);
            std::size_t first = glyph, last = glyph;
            while (first > 0 && map[first - 1] >= span.start) --first;
            while (last < rendered.size() && map[last] < span.end) ++last;
            const auto visible = text::wideToUtf8(rendered.substr(first, last - first));
            if (markdown.compare(span.start, span.end - span.start, visible) != 0)
            {
                // 转义反斜杠等不可见字节不随普通文字展开，也不在提交时丢失。
                std::size_t at = glyph;
                while (at > first && map[at] == map[at - 1]) --at;
                first = at;
                while (first > 0 && map[first - 1] >= span.start
                    && map[first] - map[first - 1] == text::wideToUtf8(rendered.substr(first - 1, 1)).size())
                    --first;
                span.start = map[first];
                span.end = span.start;
                for (std::size_t k = first; k < last && map[k] == span.end; )
                {
                    const std::size_t count = rendered[k] >= 0xd800 && rendered[k] <= 0xdbff ? 2 : 1;
                    const auto bytes = text::wideToUtf8(rendered.substr(k, count));
                    if (markdown.compare(span.end, bytes.size(), bytes) != 0) break;
                    span.end += bytes.size();
                    k += count;
                }
                if (span.end <= offset) return {};
            }
            span.contentStart = span.start;
            span.contentEnd = span.end;
            // 仅引用起始正文带出 > 前缀。内部高亮、链接及后续折行独立编辑。
            const auto line = findEditableMarkdownLineAt(markdown, offset);
            if (line.valid && line.kind == MarkdownEditBlockKind::QUOTE
                && span.start == line.contentStart && line.lineStart < span.start)
            {
                span.kind = MarkdownInlineEditKind::QUOTE;
                span.start = line.lineStart;
            }
        }
        caretByte = std::clamp(map[std::min(caret, rendered.size())], span.start, span.end);
        return span;
    }

    MarkdownPreviousLineJoin findMarkdownPreviousLineJoin(const std::string& markdown,
        std::size_t spanStart, std::size_t spanEnd)
    {
        MarkdownPreviousLineJoin join;
        if (markdown.empty() || spanStart >= markdown.size() || spanEnd < spanStart
            || spanEnd > markdown.size())
        {
            return join;
        }
        const MarkdownEditableLine line = findEditableMarkdownLineAt(markdown, spanStart);
        if (!line.valid || spanStart != line.contentStart || spanEnd > line.lineEnd)
        {
            return join;
        }
        // 片段结束到行尾只允许空白：行内还有粗体 / 链接等未清空内容时不能整行合并。
        for (std::size_t i = spanEnd; i < line.lineEnd; ++i)
        {
            if (markdown[i] != ' ' && markdown[i] != '\t')
            {
                return join;
            }
        }
        if (line.lineStart == 0)
        {
            return join;
        }
        std::size_t from = line.lineStart;
        if (markdown[from - 1] == '\n')
        {
            --from;
            if (from > 0 && markdown[from - 1] == '\r')
            {
                --from;
            }
        }
        else if (markdown[from - 1] == '\r')
        {
            --from;
        }
        else
        {
            return join;
        }
        join.valid = true;
        join.from = from;
        join.to = line.lineEnd;
        join.caret = from;
        return join;
    }
}
