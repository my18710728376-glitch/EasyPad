#include "MarkdownPreview.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <md4c.h>

#include "MathFormula.h"
#include "MarkdownObjectRanges.h"
#include "TextUtils.h"

#include "MarkdownPreviewText.h"

namespace easypad
{
    void trimPreviewDocumentBlanks(PreviewDocument& doc, bool trimLeading, bool trimTrailing)
    {
        const auto isEmptyBlank = [](const PreviewLine& line)
        {
            return line.style == PreviewLineStyle::BLANK && line.runs.empty();
        };
        std::size_t leading = 0;
        if (trimLeading)
        {
            while (leading < doc.lines.size() && isEmptyBlank(doc.lines[leading]))
            {
                ++leading;
            }
        }
        std::size_t end = doc.lines.size();
        if (trimTrailing)
        {
            while (end > leading && isEmptyBlank(doc.lines[end - 1]))
            {
                --end;
            }
        }
        if (leading > 0 || end < doc.lines.size())
        {
            const std::size_t count = end - leading;
            if (leading > 0 && count > 0)
            {
                std::move(doc.lines.begin() + static_cast<std::ptrdiff_t>(leading),
                    doc.lines.begin() + static_cast<std::ptrdiff_t>(end), doc.lines.begin());
            }
            doc.lines.resize(count);
        }
        if (leading > 0)
        {
            const int shift = -static_cast<int>(leading);
            const auto adjust = [shift](int& lineIndex)
            {
                lineIndex = std::max(0, lineIndex + shift);
            };
            for (PreviewTableGrid& table : doc.tables)
            {
                adjust(table.firstLine);
            }
            for (PreviewImageBlock& image : doc.images)
            {
                adjust(image.line);
            }
            for (PreviewMermaidBlock& block : doc.mermaid)
            {
                adjust(block.line);
            }
        }
    }

    void appendPreviewDocumentChunk(PreviewDocument& target, PreviewDocument&& chunk,
        bool isLastChunk)
    {
        const auto isEmptyBlank = [](const PreviewLine& line)
        {
            return line.style == PreviewLineStyle::BLANK && line.runs.empty();
        };
        const bool targetEmpty = target.lines.empty();
        const bool targetEndsWithBlank = !targetEmpty && isEmptyBlank(target.lines.back());
        trimPreviewDocumentBlanks(chunk, targetEmpty || targetEndsWithBlank, isLastChunk);

        const int lineOffset = static_cast<int>(target.lines.size());
        for (PreviewTableGrid& table : chunk.tables)
        {
            table.firstLine += lineOffset;
        }
        for (PreviewImageBlock& image : chunk.images)
        {
            image.line += lineOffset;
        }
        for (PreviewMermaidBlock& block : chunk.mermaid)
        {
            block.line += lineOffset;
        }

        target.lines.insert(target.lines.end(),
            std::make_move_iterator(chunk.lines.begin()),
            std::make_move_iterator(chunk.lines.end()));
        target.tables.insert(target.tables.end(),
            std::make_move_iterator(chunk.tables.begin()),
            std::make_move_iterator(chunk.tables.end()));
        target.images.insert(target.images.end(),
            std::make_move_iterator(chunk.images.begin()),
            std::make_move_iterator(chunk.images.end()));
        target.mermaid.insert(target.mermaid.end(),
            std::make_move_iterator(chunk.mermaid.begin()),
            std::make_move_iterator(chunk.mermaid.end()));
    }

    bool toggleTaskMarkerAt(std::string& utf8Markdown, std::size_t markerOffset)
    {
        if (markerOffset >= utf8Markdown.size())
        {
            return false;
        }
        char& mark = utf8Markdown[markerOffset];
        if (mark == ' ')
        {
            mark = 'x';
            return true;
        }
        if (mark == 'x' || mark == 'X')
        {
            mark = ' ';
            return true;
        }
        return false;
    }

    std::vector<MarkdownHeading> extractMarkdownHeadings(const std::string& utf8Markdown)
    {
        std::vector<MarkdownHeading> headings;
        bool inFence = false;
        char fenceChar = 0;
        int lineIndex = 0;
        std::size_t lineStart = 0;

        while (lineStart <= utf8Markdown.size())
        {
            std::size_t lineEnd = utf8Markdown.find('\n', lineStart);
            if (lineEnd == std::string::npos)
            {
                lineEnd = utf8Markdown.size();
            }
            std::string_view line(utf8Markdown.data() + lineStart, lineEnd - lineStart);
            if (!line.empty() && line.back() == '\r')
            {
                line.remove_suffix(1);
            }

            std::size_t cursor = 0;
            int indent = 0;
            while (cursor < line.size() && line[cursor] == ' ' && indent < 4)
            {
                ++cursor;
                ++indent;
            }

            // 围栏代码块：行首最多 3 个空格后连续 3 个相同反引号或波浪线
            if (indent < 4 && cursor + 2 < line.size()
                && (line[cursor] == '`' || line[cursor] == '~')
                && line[cursor + 1] == line[cursor] && line[cursor + 2] == line[cursor])
            {
                if (!inFence)
                {
                    inFence = true;
                    fenceChar = line[cursor];
                }
                else if (line[cursor] == fenceChar)
                {
                    inFence = false;
                }
                ++lineIndex;
                lineStart = lineEnd + 1;
                continue;
            }

            // ATX 标题：# 到 ######，且 # 后必须是空白
            if (!inFence && indent < 4)
            {
                int level = 0;
                while (cursor + level < line.size() && line[cursor + level] == '#' && level < 7)
                {
                    ++level;
                }
                if (level >= 1 && level <= 6 && cursor + level < line.size()
                    && (line[cursor + level] == ' ' || line[cursor + level] == '\t'))
                {
                    std::size_t textStart = cursor + level;
                    while (textStart < line.size()
                        && (line[textStart] == ' ' || line[textStart] == '\t'))
                    {
                        ++textStart;
                    }
                    std::size_t textEnd = line.size();
                    while (textEnd > textStart
                        && (line[textEnd - 1] == ' ' || line[textEnd - 1] == '\t'))
                    {
                        --textEnd;
                    }
                    // 去掉收尾的 #（CommonMark 要求 # 前有空白）
                    std::size_t hashEnd = textEnd;
                    while (hashEnd > textStart && line[hashEnd - 1] == '#')
                    {
                        --hashEnd;
                    }
                    if (hashEnd < textEnd
                        && (hashEnd == textStart || line[hashEnd - 1] == ' '
                            || line[hashEnd - 1] == '\t'))
                    {
                        textEnd = hashEnd;
                        while (textEnd > textStart
                            && (line[textEnd - 1] == ' ' || line[textEnd - 1] == '\t'))
                        {
                            --textEnd;
                        }
                    }
                    if (textEnd > textStart)
                    {
                        MarkdownHeading heading;
                        heading.level = level;
                        heading.text = text::utf8ToWide(std::string(line.substr(
                            textStart, textEnd - textStart)));
                        heading.line = lineIndex;
                        headings.push_back(std::move(heading));
                    }
                }
            }

            ++lineIndex;
            lineStart = lineEnd + 1;
        }

        return headings;
    }
}
