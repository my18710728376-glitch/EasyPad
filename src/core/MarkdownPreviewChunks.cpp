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
    std::vector<MarkdownPreviewChunkRange> planMarkdownPreviewChunks(
        const std::string& utf8Markdown, std::size_t targetChunkBytes)
    {
        const std::size_t size = utf8Markdown.size();
        const std::size_t npos = std::string::npos;
        std::vector<MarkdownPreviewChunkRange> ranges;
        if (size == 0)
        {
            return ranges;
        }

        struct LineSpan
        {
            std::size_t start = 0;
            std::size_t end = 0;   // 不含换行符（含可能的 '\r'）
        };
        std::vector<LineSpan> lines;
        for (std::size_t lineStart = 0; lineStart < size;)
        {
            const std::size_t nl = utf8Markdown.find('\n', lineStart);
            const std::size_t end = nl == std::string::npos ? size : nl;
            lines.push_back({ lineStart, end });
            if (nl == std::string::npos)
            {
                break;
            }
            lineStart = nl + 1;
        }
        const auto lineView = [&utf8Markdown](const LineSpan& span) -> std::string_view
        {
            std::size_t len = span.end - span.start;
            if (len > 0 && utf8Markdown[span.start + len - 1] == '\r')
            {
                --len;
            }
            return std::string_view(utf8Markdown.data() + span.start, len);
        };

        // 围栏代码块区间（取保守超集：漏切只会减少分块数，不会把代码块拦腰切开）。
        const auto matchFenceLine = [](std::string_view lv, char& outChar,
            std::size_t& outLen, std::string_view& outRest) -> bool
        {
            std::size_t i = 0;
            for (;;)
            {
                while (i < lv.size() && (lv[i] == ' ' || lv[i] == '\t'))
                {
                    ++i;
                }
                if (i < lv.size() && lv[i] == '>')
                {
                    ++i;
                    continue;
                }
                break;
            }
            if (i >= lv.size() || (lv[i] != '`' && lv[i] != '~'))
            {
                return false;
            }
            const char ch = lv[i];
            std::size_t j = i;
            while (j < lv.size() && lv[j] == ch)
            {
                ++j;
            }
            if (j - i < 3)
            {
                return false;
            }
            outChar = ch;
            outLen = j - i;
            outRest = lv.substr(j);
            return true;
        };
        const auto onlySpaces = [](std::string_view s)
        {
            for (const char ch : s)
            {
                if (ch != ' ' && ch != '\t' && ch != '\r')
                {
                    return false;
                }
            }
            return true;
        };

        const auto isListMarkerLine = [](std::string_view lv)
        {
            if (lv.empty())
            {
                return false;
            }
            const char c0 = lv[0];
            if (c0 == '-' || c0 == '*' || c0 == '+')
            {
                if (lv.size() == 1 || lv[1] == ' ' || lv[1] == '\t')
                {
                    return true;
                }
            }
            if (c0 >= '0' && c0 <= '9')
            {
                std::size_t d = 0;
                while (d < lv.size() && lv[d] >= '0' && lv[d] <= '9')
                {
                    ++d;
                }
                if (d < lv.size() && (lv[d] == '.' || lv[d] == ')')
                    && (d + 1 == lv.size() || lv[d + 1] == ' ' || lv[d + 1] == '\t'))
                {
                    return true;
                }
            }
            return false;
        };
        std::vector<std::pair<std::size_t, std::size_t>> intervals;
        bool inFence = false;
        char fenceChar = 0;
        std::size_t fenceLen = 0;
        std::size_t fenceStart = 0;
        for (const LineSpan& span : lines)
        {
            char ch = 0;
            std::size_t runLen = 0;
            std::string_view rest;
            if (!matchFenceLine(lineView(span), ch, runLen, rest))
            {
                continue;
            }
            if (!inFence)
            {
                if (ch == '`' && rest.find('`') != std::string_view::npos)
                {
                    continue;   // 反引号围栏信息串含反引号时不构成开围栏
                }
                inFence = true;
                fenceChar = ch;
                fenceLen = runLen;
                fenceStart = span.start;
            }
            else if (ch == fenceChar && runLen >= fenceLen && onlySpaces(rest))
            {
                const std::size_t fenceEnd = span.end < size ? span.end + 1 : size;
                intervals.push_back({ fenceStart, fenceEnd });
                inFence = false;
            }
        }
        if (inFence)
        {
            intervals.push_back({ fenceStart, size });
        }

        for (const MarkdownMathRange& range : scanMathRanges(utf8Markdown))
        {
            intervals.push_back({ range.start, range.end });
        }
        for (const DetailsBlock& block : scanDetailsTags(utf8Markdown).blocks)
        {
            const std::size_t closeEnd = block.closeTagStart == std::string::npos
                || block.closeTagStart >= size
                ? size : tagEndAfter(utf8Markdown, block.closeTagStart);
            if (block.openOffset < closeEnd)
            {
                intervals.push_back({ block.openOffset, closeEnd });
            }
        }

        // 列表区间：整块列表作为不可切分区间，避免把紧列表 / 嵌套列表拦腰切开
        // （独立解析后半段会被当成新的顶层列表，缩进层级与有序编号都会改变）。
        {
            bool inList = false;
            std::size_t listStart = 0;
            const auto isIndentedLine = [](std::string_view lv)
            {
                return !lv.empty() && (lv[0] == ' ' || lv[0] == '\t');
            };
            for (std::size_t i = 0; i < lines.size(); ++i)
            {
                const std::string_view lv = lineView(lines[i]);
                if (!inList)
                {
                    if (!isIndentedLine(lv) && isListMarkerLine(lv))
                    {
                        inList = true;
                        listStart = lines[i].start;
                    }
                    continue;
                }
                if (!lv.empty())
                {
                    continue;
                }
                // 空行之后若不是缩进行、也不是列表项，则列表在此结束。
                std::size_t next = i + 1;
                while (next < lines.size() && lineView(lines[next]).empty())
                {
                    ++next;
                }
                if (next >= lines.size())
                {
                    intervals.push_back({ listStart, size });
                    inList = false;
                    break;
                }
                const std::string_view nextView = lineView(lines[next]);
                if (!isIndentedLine(nextView) && !isListMarkerLine(nextView))
                {
                    if (lines[i].start > listStart)
                    {
                        intervals.push_back({ listStart, lines[i].start });
                    }
                    inList = false;
                }
            }
            if (inList && listStart < size)
            {
                intervals.push_back({ listStart, size });
            }
        }

        // 脚注定义行必须整体留在同一个分块中：跨块的续行会被误当成普通段落。
        {
            std::vector<MarkdownFootnoteDef> footnoteDefs;
            for (const MarkdownFootnoteSpan& span : scanMarkdownFootnoteDefinitions(utf8Markdown, footnoteDefs))
            {
                if (span.end > span.start)
                {
                    intervals.push_back({ span.start, span.end });
                }
            }
        }

        std::sort(intervals.begin(), intervals.end());
        std::vector<std::pair<std::size_t, std::size_t>> forbidden;
        for (const auto& iv : intervals)
        {
            if (iv.second <= iv.first)
            {
                continue;
            }
            if (!forbidden.empty() && forbidden.back().second < iv.first)
            {
                forbidden.push_back(iv);
            }
            else if (forbidden.empty())
            {
                forbidden.push_back(iv);
            }
            else if (iv.second > forbidden.back().second)
            {
                forbidden.back().second = iv.second;
            }
        }
        const auto isForbidden = [&forbidden](std::size_t pos)
        {
            auto it = std::upper_bound(forbidden.begin(), forbidden.end(), pos,
                [](std::size_t value, const std::pair<std::size_t, std::size_t>& iv)
                {
                    return value < iv.first;
                });
            if (it == forbidden.begin())
            {
                return false;
            }
            --it;
            return it->first < pos && pos < it->second;
        };

        const auto isCleanBoundaryLine = [&](std::size_t index)
        {
            const std::string_view lv = lineView(lines[index]);
            if (lv.empty() || lv[0] == ' ' || lv[0] == '\t')
            {
                return false;
            }
            return !isListMarkerLine(lv);
        };

        std::vector<std::size_t> nextNonBlank(lines.size(), npos);
        for (std::size_t i = lines.size(); i-- > 0;)
        {
            nextNonBlank[i] = lineView(lines[i]).empty()
                ? (i + 1 < nextNonBlank.size() ? nextNonBlank[i + 1] : npos)
                : i;
        }

        std::vector<std::size_t> cleanPositions;
        std::vector<std::size_t> relaxedPositions;
        std::size_t prevNonBlank = npos;
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            if (!lineView(lines[i]).empty())
            {
                prevNonBlank = i;
                continue;
            }
            const std::size_t pos = lines[i].start;
            if (pos == 0 || pos >= size || isForbidden(pos)
                || nextNonBlank[i] == npos)
            {
                continue;
            }
            relaxedPositions.push_back(pos);
            if (prevNonBlank != npos && isCleanBoundaryLine(prevNonBlank)
                && isCleanBoundaryLine(nextNonBlank[i]))
            {
                cleanPositions.push_back(pos);
            }
        }

        const std::size_t target = std::max<std::size_t>(targetChunkBytes, 64);
        std::size_t cursor = 0;
        while (cursor < size)
        {
            // 尾部剩余不多时直接并入最后一块，避免产生只有几行的碎尾块。
            if (size - cursor <= target + target / 2)
            {
                ranges.push_back({ cursor, size });
                cursor = size;
                break;
            }
            const std::size_t ideal = std::min(cursor + target, size);
            const std::size_t minCut = cursor + target / 2;
            const auto bestInWindow = [&](const std::vector<std::size_t>& positions,
                std::size_t lower, std::size_t upper) -> std::size_t
            {
                std::size_t best = npos;
                std::size_t bestDist = 0;
                auto it = std::lower_bound(positions.begin(), positions.end(), lower);
                for (; it != positions.end() && *it < upper; ++it)
                {
                    const std::size_t p = *it;
                    const std::size_t dist = p > ideal ? p - ideal : ideal - p;
                    if (best == npos || dist < bestDist)
                    {
                        best = p;
                        bestDist = dist;
                    }
                }
                return best;
            };
            std::size_t cut = bestInWindow(cleanPositions, minCut,
                std::min(size, cursor + target * 3));
            if (cut == npos)
            {
                cut = bestInWindow(relaxedPositions, minCut,
                    std::min(size, cursor + target * 8));
            }
            if (cut == npos || cut <= cursor)
            {
                cut = size;
            }
            ranges.push_back({ cursor, cut });
            cursor = cut;
        }
        return ranges;
    }
}
