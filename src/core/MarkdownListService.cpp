#include "MarkdownListService.h"

#include <algorithm>
#include <cctype>

namespace easypad
{
    namespace
    {
        constexpr std::size_t INDENT_SPACES = 2;

        struct ParsedListLine
        {
            bool isList = false;
            MarkdownListKind kind = MarkdownListKind::BULLET;
            std::string indent;
            std::string content;
            std::size_t indentLength = 0;
            std::size_t markerEnd = 0;
            char bulletChar = '-';
            char orderedDelimiter = '.';
            int orderedNumber = 0;
            bool checked = false;
        };

        bool isBlank(const std::string& line)
        {
            return line.find_first_not_of(" \t") == std::string::npos;
        }

        std::size_t indentWidth(const std::string& indent)
        {
            std::size_t width = 0;
            for (char ch : indent)
            {
                width += (ch == '\t') ? INDENT_SPACES : 1;
            }
            return width;
        }

        std::size_t lineStartAt(const std::string& text, std::size_t position)
        {
            const std::size_t clamped = std::min(position, text.size());
            if (clamped == 0)
            {
                return 0;
            }
            const std::size_t newline = text.rfind('\n', clamped - 1);
            return newline == std::string::npos ? 0 : newline + 1;
        }

        std::size_t lineEndAt(const std::string& text, std::size_t position)
        {
            const std::size_t clamped = std::min(position, text.size());
            const std::size_t newline = text.find('\n', clamped);
            return newline == std::string::npos ? text.size() : newline;
        }

        ParsedListLine parseListLine(const std::string& line)
        {
            ParsedListLine parsed;
            std::size_t index = 0;
            while (index < line.size() && (line[index] == ' ' || line[index] == '\t'))
            {
                ++index;
            }

            parsed.indent = line.substr(0, index);
            parsed.indentLength = index;

            if (index >= line.size())
            {
                return parsed;
            }

            const std::size_t markerStart = index;

            auto consumeSpaces = [&line](std::size_t& at)
            {
                const std::size_t before = at;
                while (at < line.size() && (line[at] == ' ' || line[at] == '\t'))
                {
                    ++at;
                }
                return at > before;
            };

            // 任务列表：- [ ] / - [x] / * [X]
            if ((line[index] == '-' || line[index] == '*' || line[index] == '+')
                && index + 1 < line.size() && (line[index + 1] == ' ' || line[index + 1] == '\t'))
            {
                const char bullet = line[index];
                std::size_t at = index + 1;
                consumeSpaces(at);
                if (at + 2 < line.size() && line[at] == '[' && line[at + 2] == ']')
                {
                    const char mark = line[at + 1];
                    if (mark == ' ' || mark == 'x' || mark == 'X')
                    {
                        at += 3;
                        consumeSpaces(at);
                        parsed.isList = true;
                        parsed.kind = MarkdownListKind::TASK;
                        parsed.bulletChar = bullet;
                        parsed.checked = (mark == 'x' || mark == 'X');
                        parsed.markerEnd = at;
                        parsed.content = line.substr(at);
                        return parsed;
                    }
                }
            }

            // 无序列表：- / * / +
            if (line[index] == '-' || line[index] == '*' || line[index] == '+')
            {
                std::size_t at = index + 1;
                if (at == line.size() || line[at] == ' ' || line[at] == '\t')
                {
                    consumeSpaces(at);
                    parsed.isList = true;
                    parsed.kind = MarkdownListKind::BULLET;
                    parsed.bulletChar = line[index];
                    parsed.markerEnd = at;
                    parsed.content = line.substr(at);
                    return parsed;
                }
            }

            // 有序列表：1. / 1) / 12.
            if (std::isdigit(static_cast<unsigned char>(line[index])))
            {
                std::size_t at = index;
                while (at < line.size() && std::isdigit(static_cast<unsigned char>(line[at])) && at - index < 9)
                {
                    ++at;
                }
                if (at < line.size() && (line[at] == '.' || line[at] == ')'))
                {
                    const char delimiter = line[at];
                    const int number = std::stoi(line.substr(index, at - index));
                    ++at;
                    if (at == line.size() || line[at] == ' ' || line[at] == '\t')
                    {
                        consumeSpaces(at);
                        parsed.isList = true;
                        parsed.kind = MarkdownListKind::ORDERED;
                        parsed.orderedDelimiter = delimiter;
                        parsed.orderedNumber = number;
                        parsed.markerEnd = at;
                        parsed.content = line.substr(at);
                        return parsed;
                    }
                }
            }

            (void)markerStart;
            return parsed;
        }

        struct LineRange
        {
            std::size_t start = 0;
            std::size_t end = 0;
        };

        std::vector<LineRange> selectedLineRanges(const std::string& text,
            std::size_t selectionStart, std::size_t selectionEnd)
        {
            std::size_t start = std::min(selectionStart, selectionEnd);
            std::size_t end = std::max(selectionStart, selectionEnd);
            start = std::min(start, text.size());
            end = std::min(end, text.size());

            if (end > start && end <= text.size() && end > 0 && text[end - 1] == '\n')
            {
                --end;
            }

            const std::size_t blockStart = lineStartAt(text, start);
            const std::size_t blockEnd = lineEndAt(text, end);

            std::vector<LineRange> ranges;
            std::size_t cursor = blockStart;
            while (cursor <= blockEnd && cursor <= text.size())
            {
                const std::size_t lineEnd = lineEndAt(text, cursor);
                ranges.push_back({ cursor, lineEnd });
                if (lineEnd >= text.size() || lineEnd >= blockEnd)
                {
                    break;
                }
                cursor = lineEnd + 1;
            }
            return ranges;
        }

        std::string orderedMarker(int number, char delimiter)
        {
            return std::to_string(number) + delimiter + " ";
        }

        std::string buildPrefix(MarkdownListKind kind, int number, char delimiter, bool checked)
        {
            switch (kind)
            {
            case MarkdownListKind::ORDERED:
                return orderedMarker(number, delimiter);
            case MarkdownListKind::TASK:
                return checked ? "- [x] " : "- [ ] ";
            case MarkdownListKind::BULLET:
            default:
                return "- ";
            }
        }

        int nextOrderedNumber(std::vector<int>& counters, std::size_t depth)
        {
            if (counters.size() <= depth)
            {
                counters.resize(depth + 1, 0);
            }
            else if (counters.size() > depth + 1)
            {
                counters.resize(depth + 1);
            }
            return ++counters[depth];
        }

        /** @brief 被删除文本是否含完整的有序列表项行，并返回首个编号。 */
        bool findDeletedOrderedItem(const std::string& newText, std::size_t deletionPosition,
            const std::string& deletedText, int& firstNumber)
        {
            firstNumber = 0;
            if (deletedText.empty())
            {
                return false;
            }
            const std::size_t position = std::min(deletionPosition, newText.size());
            const bool startsAtLineStart = position == 0 || newText[position - 1] == '\n';

            std::vector<std::string> lines;
            std::size_t start = 0;
            while (start <= deletedText.size())
            {
                const std::size_t newline = deletedText.find('\n', start);
                if (newline == std::string::npos)
                {
                    lines.push_back(deletedText.substr(start));
                    break;
                }
                lines.push_back(deletedText.substr(start, newline - start));
                start = newline + 1;
            }

            bool found = false;
            for (std::size_t i = 0; i < lines.size(); ++i)
            {
                const bool startsLine = (i > 0) || startsAtLineStart;
                const bool hasLineBreak = (i + 1 < lines.size());
                if (!startsLine || !hasLineBreak)
                {
                    continue;
                }
                std::string line = lines[i];
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back();
                }
                const ParsedListLine parsed = parseListLine(line);
                if (parsed.isList && parsed.kind == MarkdownListKind::ORDERED)
                {
                    if (!found)
                    {
                        firstNumber = parsed.orderedNumber;
                        found = true;
                    }
                }
            }
            return found;
        }
    }

    ListEditResult toggleList(const std::string& text, std::size_t selectionStart,
        std::size_t selectionEnd, MarkdownListKind kind)
    {
        ListEditResult result;
        const std::vector<LineRange> ranges = selectedLineRanges(text, selectionStart, selectionEnd);

        struct LineInfo
        {
            LineRange range;
            ParsedListLine parsed;
            bool blank = false;
        };

        std::vector<LineInfo> lines;
        lines.reserve(ranges.size());
        bool allMatch = true;
        bool hasContent = false;

        for (const LineRange& range : ranges)
        {
            const std::string line = text.substr(range.start, range.end - range.start);
            LineInfo info;
            info.range = range;
            info.parsed = parseListLine(line);
            info.blank = isBlank(line);
            if (!info.blank)
            {
                hasContent = true;
                if (!info.parsed.isList || info.parsed.kind != kind)
                {
                    allMatch = false;
                }
            }
            lines.push_back(info);
        }

        if (!hasContent)
        {
            return result;
        }

        const bool removeMarkers = allMatch;
        std::vector<int> orderedCounters;

        for (const LineInfo& info : lines)
        {
            if (info.blank)
            {
                continue;
            }

            const ParsedListLine& parsed = info.parsed;
            const std::size_t changeFrom = info.range.start + parsed.indentLength;

            if (removeMarkers)
            {
                if (parsed.isList)
                {
                    result.changes.push_back({ changeFrom, info.range.start + parsed.markerEnd, {} });
                }
                continue;
            }

            std::string prefix;
            if (kind == MarkdownListKind::ORDERED)
            {
                const std::size_t depth = indentWidth(parsed.indent) / INDENT_SPACES;
                const int number = nextOrderedNumber(orderedCounters, depth);
                const char delimiter = parsed.isList && parsed.kind == MarkdownListKind::ORDERED
                    ? parsed.orderedDelimiter
                    : '.';
                prefix = buildPrefix(kind, number, delimiter, false);
            }
            else if (kind == MarkdownListKind::TASK)
            {
                const bool checked = parsed.isList && parsed.kind == MarkdownListKind::TASK && parsed.checked;
                prefix = buildPrefix(kind, 0, '.', checked);
            }
            else
            {
                prefix = buildPrefix(kind, 0, '.', false);
            }

            const std::size_t changeTo = parsed.isList
                ? info.range.start + parsed.markerEnd
                : changeFrom;
            result.changes.push_back({ changeFrom, changeTo, prefix });
        }

        return result;
    }

    ListEditResult indentLines(const std::string& text, std::size_t selectionStart,
        std::size_t selectionEnd, bool increase)
    {
        ListEditResult result;
        const std::vector<LineRange> ranges = selectedLineRanges(text, selectionStart, selectionEnd);

        for (const LineRange& range : ranges)
        {
            const std::string line = text.substr(range.start, range.end - range.start);
            if (isBlank(line))
            {
                continue;
            }

            if (increase)
            {
                result.changes.push_back({ range.start, range.start, std::string(INDENT_SPACES, ' ') });
            }
            else
            {
                std::size_t removable = 0;
                if (!line.empty() && line[0] == '\t')
                {
                    removable = 1;
                }
                else
                {
                    while (removable < line.size() && removable < INDENT_SPACES && line[removable] == ' ')
                    {
                        ++removable;
                    }
                }

                if (removable > 0)
                {
                    result.changes.push_back({ range.start, range.start + removable, {} });
                }
            }
        }

        return result;
    }

    ListEnterResult continueListOnEnter(const std::string& text, std::size_t caret)
    {
        ListEnterResult result;
        const std::size_t position = std::min(caret, text.size());
        const std::size_t lineStart = lineStartAt(text, position);
        const std::size_t lineEnd = lineEndAt(text, position);
        const std::string line = text.substr(lineStart, lineEnd - lineStart);
        const ParsedListLine parsed = parseListLine(line);

        if (!parsed.isList)
        {
            return result;
        }

        const std::size_t markerEndAbsolute = lineStart + parsed.markerEnd;
        if (position < markerEndAbsolute)
        {
            return result;
        }

        const std::string afterMarker = text.substr(markerEndAbsolute, position - markerEndAbsolute);
        const bool onlySpacesAfterCaret = text.substr(position, lineEnd - position)
            .find_first_not_of(" \t") == std::string::npos;
        const bool emptyItem = afterMarker.find_first_not_of(" \t") == std::string::npos
            && onlySpacesAfterCaret;

        if (emptyItem)
        {
            result.handled = true;
            result.replaceFrom = lineStart + parsed.indentLength;
            result.replaceTo = position;
            result.insert = "\n" + parsed.indent;
            return result;
        }

        std::string prefix;
        switch (parsed.kind)
        {
        case MarkdownListKind::ORDERED:
            prefix = orderedMarker(parsed.orderedNumber + 1, parsed.orderedDelimiter);
            break;
        case MarkdownListKind::TASK:
            prefix = "- [ ] ";
            break;
        case MarkdownListKind::BULLET:
        default:
            prefix = std::string(1, parsed.bulletChar) + " ";
            break;
        }

        result.handled = true;
        result.replaceFrom = position;
        result.replaceTo = position;
        result.insert = "\n" + parsed.indent + prefix;
        return result;
    }

    ListEditResult renumberOrderedListAfterDelete(const std::string& text,
        std::size_t deletionPosition, const std::string& deletedText)
    {
        ListEditResult result;
        int firstDeletedNumber = 0;
        if (!findDeletedOrderedItem(text, deletionPosition, deletedText, firstDeletedNumber))
        {
            return result;
        }

        const std::size_t position = std::min(deletionPosition, text.size());

        auto isOrderedLine = [&text](std::size_t lineStart, std::size_t lineEnd)
        {
            std::string line = text.substr(lineStart, lineEnd - lineStart);
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            const ParsedListLine parsed = parseListLine(line);
            return parsed.isList && parsed.kind == MarkdownListKind::ORDERED;
        };

        // 删除点所在行可能已与上一行合并，优先取当前行，其次上一行作为列表块锚点。
        std::size_t anchorStart = lineStartAt(text, position);
        std::size_t anchorEnd = lineEndAt(text, anchorStart);
        if (!isOrderedLine(anchorStart, anchorEnd))
        {
            if (anchorStart == 0)
            {
                return result;
            }
            anchorEnd = anchorStart - 1;
            anchorStart = lineStartAt(text, anchorEnd);
            if (!isOrderedLine(anchorStart, anchorEnd))
            {
                return result;
            }
        }

        // 向上下扩展连续的有序列表项行，得到受影响的列表块。
        std::size_t blockStart = anchorStart;
        while (blockStart > 0)
        {
            const std::size_t prevEnd = blockStart - 1;
            const std::size_t prevStart = lineStartAt(text, prevEnd);
            if (!isOrderedLine(prevStart, prevEnd))
            {
                break;
            }
            blockStart = prevStart;
        }

        std::size_t blockEnd = lineEndAt(text, anchorStart);
        while (blockEnd < text.size())
        {
            const std::size_t nextStart = blockEnd + 1;
            if (nextStart > text.size())
            {
                break;
            }
            const std::size_t nextEnd = lineEndAt(text, nextStart);
            if (!isOrderedLine(nextStart, nextEnd))
            {
                break;
            }
            blockEnd = nextEnd;
        }

        // 顶层起始编号：块首被删时沿用被删首项编号，否则沿用块首现有编号。
        int baseNumber = 1;
        if (deletionPosition <= blockStart && firstDeletedNumber > 0)
        {
            baseNumber = firstDeletedNumber;
        }
        else
        {
            std::string firstLine = text.substr(blockStart, lineEndAt(text, blockStart) - blockStart);
            if (!firstLine.empty() && firstLine.back() == '\r')
            {
                firstLine.pop_back();
            }
            const ParsedListLine parsed = parseListLine(firstLine);
            if (parsed.isList && parsed.kind == MarkdownListKind::ORDERED)
            {
                baseNumber = parsed.orderedNumber;
            }
        }
        if (baseNumber <= 0)
        {
            baseNumber = 1;
        }

        std::vector<int> counters;
        std::size_t cursor = blockStart;
        while (true)
        {
            const std::size_t end = lineEndAt(text, cursor);
            std::string line = text.substr(cursor, end - cursor);
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            const ParsedListLine parsed = parseListLine(line);
            if (parsed.isList && parsed.kind == MarkdownListKind::ORDERED)
            {
                const std::size_t depth = indentWidth(parsed.indent) / INDENT_SPACES;
                if (counters.size() <= depth)
                {
                    counters.resize(depth + 1, 0);
                }
                else if (counters.size() > depth + 1)
                {
                    counters.resize(depth + 1);
                }
                if (depth == 0 && counters[0] == 0)
                {
                    counters[0] = baseNumber - 1;
                }
                const int number = ++counters[depth];
                const std::string prefix = orderedMarker(number, parsed.orderedDelimiter);
                const std::size_t from = cursor + parsed.indentLength;
                const std::size_t to = cursor + parsed.markerEnd;
                if (from <= to && to <= text.size()
                    && text.compare(from, to - from, prefix) != 0)
                {
                    result.changes.push_back({ from, to, prefix });
                }
            }
            if (end >= blockEnd)
            {
                break;
            }
            cursor = end + 1;
        }
        return result;
    }

    std::string applyTextChanges(const std::string& text, const std::vector<TextChange>& changes)
    {
        std::vector<TextChange> ordered = changes;
        std::sort(ordered.begin(), ordered.end(), [](const TextChange& left, const TextChange& right)
        {
            return left.from > right.from;
        });

        std::string result = text;
        for (const TextChange& change : ordered)
        {
            if (change.from > change.to || change.to > result.size())
            {
                continue;
            }
            result.replace(change.from, change.to - change.from, change.insert);
        }
        return result;
    }
}
