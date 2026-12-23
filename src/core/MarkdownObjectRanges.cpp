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
}
