#include "DiffService.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace easypad
{
    namespace
    {
        /** @brief 行级 Myers 差异允许的最大编辑距离，超出后退化为整块替换。 */
        constexpr int kMaxLineEditDistance = 1000;
        /** @brief 行内字符级 Myers 差异允许的最大编辑距离。 */
        constexpr int kMaxInlineEditDistance = 256;
        /** @brief 变更块内做行配对对齐的最大单元格数，超出后退化为按位置配对。 */
        constexpr int kMaxAlignCells = 120000;
        /** @brief 对齐时允许跳过一个未配对行的代价。 */
        constexpr double kAlignGapCost = 0.5;
        /** @brief 相似度对配对代价的最大折扣，保证完全不同的行也略优于删除 + 新增。 */
        constexpr double kAlignMatchDiscount = 0.85;

        enum class OpKind
        {
            EQUAL,
            DELETE_ITEM,
            INSERT_ITEM
        };

        /**
         * @brief 通用 Myers 最短编辑脚本算法。
         * @param maxDistance 最大编辑距离；超出时返回 false，避免极端输入造成内存暴涨。
         * @param ops 成功时按正序写入编辑操作。
         * @return 是否在 maxDistance 内找到完整编辑路径。
         */
        template <typename T, typename Equal>
        bool myersDiff(const std::vector<T>& left, const std::vector<T>& right,
            int maxDistance, Equal equal, std::vector<OpKind>& ops)
        {
            ops.clear();
            const int leftSize = static_cast<int>(left.size());
            const int rightSize = static_cast<int>(right.size());
            if (leftSize == 0 || rightSize == 0)
            {
                for (int i = 0; i < leftSize; ++i)
                {
                    ops.push_back(OpKind::DELETE_ITEM);
                }
                for (int i = 0; i < rightSize; ++i)
                {
                    ops.push_back(OpKind::INSERT_ITEM);
                }
                return true;
            }

            const int limit = std::min(leftSize + rightSize, std::max(0, maxDistance));
            const int offset = limit + 1;
            std::vector<int> farthest(static_cast<std::size_t>(2 * limit + 3), 0);
            std::vector<std::vector<int>> trace;
            trace.reserve(static_cast<std::size_t>(limit) + 1);

            int foundDistance = -1;
            for (int distance = 0; distance <= limit && foundDistance < 0; ++distance)
            {
                for (int diagonal = -distance; diagonal <= distance; diagonal += 2)
                {
                    int x = 0;
                    if (diagonal == -distance
                        || (diagonal != distance
                            && farthest[offset + diagonal - 1] < farthest[offset + diagonal + 1]))
                    {
                        x = farthest[offset + diagonal + 1];
                    }
                    else
                    {
                        x = farthest[offset + diagonal - 1] + 1;
                    }
                    int y = x - diagonal;
                    while (x < leftSize && y < rightSize && equal(left[x], right[y]))
                    {
                        ++x;
                        ++y;
                    }
                    farthest[offset + diagonal] = x;
                    if (x >= leftSize && y >= rightSize)
                    {
                        foundDistance = distance;
                        break;
                    }
                }

                std::vector<int> snapshot(static_cast<std::size_t>(2 * distance + 1), 0);
                for (int diagonal = -distance; diagonal <= distance; ++diagonal)
                {
                    snapshot[static_cast<std::size_t>(diagonal + distance)] =
                        farthest[offset + diagonal];
                }
                trace.push_back(std::move(snapshot));
            }

            if (foundDistance < 0)
            {
                return false;
            }

            std::vector<OpKind> reversed;
            int x = leftSize;
            int y = rightSize;
            for (int distance = foundDistance; distance > 0; --distance)
            {
                const std::vector<int>& previous = trace[static_cast<std::size_t>(distance - 1)];
                const int previousOffset = distance - 1;
                const int diagonal = x - y;
                const auto valueAt = [&previous, previousOffset](int key)
                {
                    return previous[static_cast<std::size_t>(key + previousOffset)];
                };

                int previousDiagonal = 0;
                if (diagonal == -distance
                    || (diagonal != distance
                        && valueAt(diagonal - 1) < valueAt(diagonal + 1)))
                {
                    previousDiagonal = diagonal + 1;
                }
                else
                {
                    previousDiagonal = diagonal - 1;
                }
                const int previousX = valueAt(previousDiagonal);
                const int previousY = previousX - previousDiagonal;

                while (x > previousX && y > previousY)
                {
                    reversed.push_back(OpKind::EQUAL);
                    --x;
                    --y;
                }
                if (x == previousX)
                {
                    reversed.push_back(OpKind::INSERT_ITEM);
                    --y;
                }
                else
                {
                    reversed.push_back(OpKind::DELETE_ITEM);
                    --x;
                }
            }
            while (x > 0 && y > 0)
            {
                reversed.push_back(OpKind::EQUAL);
                --x;
                --y;
            }
            while (x > 0)
            {
                reversed.push_back(OpKind::DELETE_ITEM);
                --x;
            }
            while (y > 0)
            {
                reversed.push_back(OpKind::INSERT_ITEM);
                --y;
            }

            ops.assign(reversed.rbegin(), reversed.rend());
            return true;
        }

        struct LineDiffOps
        {
            int prefix = 0;
            std::vector<OpKind> middle;
            bool truncated = false;
        };

        /** @brief 先去公共前后缀，再对中间部分执行 Myers 行级差异。 */
        LineDiffOps diffLineSequences(const std::vector<std::string>& left,
            const std::vector<std::string>& right)
        {
            LineDiffOps result;
            const int leftSize = static_cast<int>(left.size());
            const int rightSize = static_cast<int>(right.size());

            while (result.prefix < leftSize && result.prefix < rightSize
                && left[static_cast<std::size_t>(result.prefix)]
                    == right[static_cast<std::size_t>(result.prefix)])
            {
                ++result.prefix;
            }

            int suffix = 0;
            while (suffix < leftSize - result.prefix && suffix < rightSize - result.prefix
                && left[static_cast<std::size_t>(leftSize - 1 - suffix)]
                    == right[static_cast<std::size_t>(rightSize - 1 - suffix)])
            {
                ++suffix;
            }

            const int leftMiddle = leftSize - result.prefix - suffix;
            const int rightMiddle = rightSize - result.prefix - suffix;
            if (leftMiddle == 0 && rightMiddle == 0)
            {
                return result;
            }

            std::vector<const std::string*> leftItems;
            std::vector<const std::string*> rightItems;
            leftItems.reserve(static_cast<std::size_t>(std::max(0, leftMiddle)));
            rightItems.reserve(static_cast<std::size_t>(std::max(0, rightMiddle)));
            for (int i = 0; i < leftMiddle; ++i)
            {
                leftItems.push_back(&left[static_cast<std::size_t>(result.prefix + i)]);
            }
            for (int i = 0; i < rightMiddle; ++i)
            {
                rightItems.push_back(&right[static_cast<std::size_t>(result.prefix + i)]);
            }

            const auto equal = [](const std::string* leftLine, const std::string* rightLine)
            {
                return *leftLine == *rightLine;
            };
            result.truncated = !myersDiff(leftItems, rightItems,
                kMaxLineEditDistance, equal, result.middle);
            if (result.truncated)
            {
                result.middle.clear();
                for (int i = 0; i < leftMiddle; ++i)
                {
                    result.middle.push_back(OpKind::DELETE_ITEM);
                }
                for (int i = 0; i < rightMiddle; ++i)
                {
                    result.middle.push_back(OpKind::INSERT_ITEM);
                }
            }
            return result;
        }

        struct CodePoint
        {
            std::uint32_t value = 0xFFFD;
            std::size_t byteOffset = 0;
            std::size_t byteLength = 1;
        };

        /** @brief 解码 UTF-8 为码点序列；非法字节按单字节 U+FFFD 处理，保证区间可映射。 */
        std::vector<CodePoint> decodeUtf8(const std::string& text)
        {
            std::vector<CodePoint> codePoints;
            codePoints.reserve(text.size());
            const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
            const std::size_t size = text.size();
            std::size_t index = 0;
            while (index < size)
            {
                const unsigned char lead = bytes[index];
                std::uint32_t value = 0xFFFD;
                std::size_t length = 1;
                if (lead < 0x80)
                {
                    value = lead;
                }
                else if ((lead & 0xE0) == 0xC0 && index + 1 < size
                    && (bytes[index + 1] & 0xC0) == 0x80)
                {
                    value = (static_cast<std::uint32_t>(lead & 0x1F) << 6)
                        | static_cast<std::uint32_t>(bytes[index + 1] & 0x3F);
                    length = 2;
                }
                else if ((lead & 0xF0) == 0xE0 && index + 2 < size
                    && (bytes[index + 1] & 0xC0) == 0x80
                    && (bytes[index + 2] & 0xC0) == 0x80)
                {
                    value = (static_cast<std::uint32_t>(lead & 0x0F) << 12)
                        | (static_cast<std::uint32_t>(bytes[index + 1] & 0x3F) << 6)
                        | static_cast<std::uint32_t>(bytes[index + 2] & 0x3F);
                    length = 3;
                }
                else if ((lead & 0xF8) == 0xF0 && index + 3 < size
                    && (bytes[index + 1] & 0xC0) == 0x80
                    && (bytes[index + 2] & 0xC0) == 0x80
                    && (bytes[index + 3] & 0xC0) == 0x80)
                {
                    value = (static_cast<std::uint32_t>(lead & 0x07) << 18)
                        | (static_cast<std::uint32_t>(bytes[index + 1] & 0x3F) << 12)
                        | (static_cast<std::uint32_t>(bytes[index + 2] & 0x3F) << 6)
                        | static_cast<std::uint32_t>(bytes[index + 3] & 0x3F);
                    length = 4;
                }
                codePoints.push_back({ value, index, length });
                index += length;
            }
            return codePoints;
        }

        /** @brief 把码点区间转换为行内字节区间，并合并首尾相接的区间。 */
        std::vector<DiffRange> toByteRanges(const std::vector<CodePoint>& codePoints,
            const std::vector<std::pair<int, int>>& ranges, std::size_t lineByteLength)
        {
            std::vector<DiffRange> result;
            const int count = static_cast<int>(codePoints.size());
            for (const auto& range : ranges)
            {
                if (range.first >= range.second)
                {
                    continue;
                }
                const std::size_t start = range.first < count
                    ? codePoints[static_cast<std::size_t>(range.first)].byteOffset
                    : lineByteLength;
                const std::size_t end = range.second < count
                    ? codePoints[static_cast<std::size_t>(range.second)].byteOffset
                    : lineByteLength;
                if (end <= start)
                {
                    continue;
                }
                if (!result.empty() && result.back().start + result.back().length == start)
                {
                    result.back().length += end - start;
                }
                else
                {
                    DiffRange diffRange;
                    diffRange.start = start;
                    diffRange.length = end - start;
                    result.push_back(diffRange);
                }
            }
            return result;
        }

        /** @brief 计算一对修改行的字符级差异（按 Unicode 码点比较）。 */
        void computeInlineRanges(const std::string& leftLine, const std::string& rightLine,
            std::vector<DiffRange>& leftRanges, std::vector<DiffRange>& rightRanges)
        {
            leftRanges.clear();
            rightRanges.clear();
            if (leftLine == rightLine)
            {
                return;
            }

            const std::vector<CodePoint> leftCodePoints = decodeUtf8(leftLine);
            const std::vector<CodePoint> rightCodePoints = decodeUtf8(rightLine);
            const int leftSize = static_cast<int>(leftCodePoints.size());
            const int rightSize = static_cast<int>(rightCodePoints.size());

            int prefix = 0;
            while (prefix < leftSize && prefix < rightSize
                && leftCodePoints[static_cast<std::size_t>(prefix)].value
                    == rightCodePoints[static_cast<std::size_t>(prefix)].value)
            {
                ++prefix;
            }
            int suffix = 0;
            while (suffix < leftSize - prefix && suffix < rightSize - prefix
                && leftCodePoints[static_cast<std::size_t>(leftSize - 1 - suffix)].value
                    == rightCodePoints[static_cast<std::size_t>(rightSize - 1 - suffix)].value)
            {
                ++suffix;
            }

            std::vector<std::uint32_t> leftMiddle;
            std::vector<std::uint32_t> rightMiddle;
            for (int i = prefix; i < leftSize - suffix; ++i)
            {
                leftMiddle.push_back(leftCodePoints[static_cast<std::size_t>(i)].value);
            }
            for (int i = prefix; i < rightSize - suffix; ++i)
            {
                rightMiddle.push_back(rightCodePoints[static_cast<std::size_t>(i)].value);
            }

            std::vector<std::pair<int, int>> leftCodePointRanges;
            std::vector<std::pair<int, int>> rightCodePointRanges;
            std::vector<OpKind> ops;
            const auto equal = [](std::uint32_t leftValue, std::uint32_t rightValue)
            {
                return leftValue == rightValue;
            };
            const bool complete = myersDiff(leftMiddle, rightMiddle,
                kMaxInlineEditDistance, equal, ops);
            if (!complete)
            {
                if (!leftMiddle.empty())
                {
                    leftCodePointRanges.emplace_back(prefix, prefix + static_cast<int>(leftMiddle.size()));
                }
                if (!rightMiddle.empty())
                {
                    rightCodePointRanges.emplace_back(prefix, prefix + static_cast<int>(rightMiddle.size()));
                }
            }
            else
            {
                int leftIndex = prefix;
                int rightIndex = prefix;
                bool inLeftRun = false;
                bool inRightRun = false;
                int leftRunStart = 0;
                int rightRunStart = 0;
                for (const OpKind op : ops)
                {
                    if (op == OpKind::EQUAL)
                    {
                        if (inLeftRun)
                        {
                            leftCodePointRanges.emplace_back(leftRunStart, leftIndex);
                            inLeftRun = false;
                        }
                        if (inRightRun)
                        {
                            rightCodePointRanges.emplace_back(rightRunStart, rightIndex);
                            inRightRun = false;
                        }
                        ++leftIndex;
                        ++rightIndex;
                    }
                    else if (op == OpKind::DELETE_ITEM)
                    {
                        if (!inLeftRun)
                        {
                            leftRunStart = leftIndex;
                            inLeftRun = true;
                        }
                        ++leftIndex;
                    }
                    else
                    {
                        if (!inRightRun)
                        {
                            rightRunStart = rightIndex;
                            inRightRun = true;
                        }
                        ++rightIndex;
                    }
                }
                if (inLeftRun)
                {
                    leftCodePointRanges.emplace_back(leftRunStart, leftIndex);
                }
                if (inRightRun)
                {
                    rightCodePointRanges.emplace_back(rightRunStart, rightIndex);
                }
            }

            leftRanges = toByteRanges(leftCodePoints, leftCodePointRanges, leftLine.size());
            rightRanges = toByteRanges(rightCodePoints, rightCodePointRanges, rightLine.size());
        }

        enum class AlignKind
        {
            MATCH,
            DELETE_LEFT,
            INSERT_RIGHT
        };

        struct AlignOp
        {
            AlignKind kind = AlignKind::MATCH;
            int left = 0;    /**< MATCH / DELETE_LEFT 时指向左侧行；INSERT_RIGHT 时为插入点。 */
            int right = 0;   /**< MATCH / INSERT_RIGHT 时指向右侧行；DELETE_LEFT 时为插入点。 */
        };

        unsigned char LowerAscii(unsigned char value)
        {
            if (value >= 'A' && value <= 'Z')
            {
                return static_cast<unsigned char>(value - 'A' + 'a');
            }
            return value;
        }

        /**
         * @brief 估算两行内容的相似度（0~1）。
         * @details 以公共前后缀占较长行的比例衡量；ASCII 不区分大小写，
         *          不同语言的 UTF-8 字节仍可参与前后缀比较。
         */
        double lineSimilarity(const std::string& leftLine, const std::string& rightLine)
        {
            if (leftLine.empty() && rightLine.empty())
            {
                return 1.0;
            }
            const std::size_t maxLength = std::max(leftLine.size(), rightLine.size());
            std::size_t prefix = 0;
            while (prefix < leftLine.size() && prefix < rightLine.size()
                && LowerAscii(static_cast<unsigned char>(leftLine[prefix]))
                    == LowerAscii(static_cast<unsigned char>(rightLine[prefix])))
            {
                ++prefix;
            }
            std::size_t suffix = 0;
            while (suffix < leftLine.size() - prefix && suffix < rightLine.size() - prefix
                && LowerAscii(static_cast<unsigned char>(
                    leftLine[leftLine.size() - 1 - suffix]))
                    == LowerAscii(static_cast<unsigned char>(
                        rightLine[rightLine.size() - 1 - suffix])))
            {
                ++suffix;
            }
            const std::size_t limit = std::min(leftLine.size(), rightLine.size());
            if (prefix + suffix > limit)
            {
                suffix = limit - prefix;
            }
            return static_cast<double>(prefix + suffix) / static_cast<double>(maxLength);
        }

        /**
         * @brief 在变更块内对左右行做相似度对齐。
         * @details 相似行优先配对为「修改」，配不上的行分别成为「删除」或「新增」；
         *          代价相同时优先保留文档开头的配对，把多出的行归到块尾。
         */
        std::vector<AlignOp> alignChangedLines(const std::vector<std::string>& leftLines,
            int leftStart, int leftCount, const std::vector<std::string>& rightLines,
            int rightStart, int rightCount)
        {
            const int leftSize = leftCount;
            const int rightSize = rightCount;
            const double epsilon = 1e-9;
            std::vector<std::vector<double>> cost(
                static_cast<std::size_t>(leftSize + 1),
                std::vector<double>(static_cast<std::size_t>(rightSize + 1), 0.0));
            std::vector<std::vector<unsigned char>> choice(
                static_cast<std::size_t>(leftSize + 1),
                std::vector<unsigned char>(static_cast<std::size_t>(rightSize + 1), 0));

            for (int i = 1; i <= leftSize; ++i)
            {
                cost[static_cast<std::size_t>(i)][0] = i * kAlignGapCost;
                choice[static_cast<std::size_t>(i)][0] = 1;
            }
            for (int j = 1; j <= rightSize; ++j)
            {
                cost[0][static_cast<std::size_t>(j)] = j * kAlignGapCost;
                choice[0][static_cast<std::size_t>(j)] = 2;
            }

            for (int i = 1; i <= leftSize; ++i)
            {
                for (int j = 1; j <= rightSize; ++j)
                {
                    const double similarity = lineSimilarity(
                        leftLines[static_cast<std::size_t>(leftStart + i - 1)],
                        rightLines[static_cast<std::size_t>(rightStart + j - 1)]);
                    const double diagonal =
                        cost[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(j - 1)]
                        + (1.0 - kAlignMatchDiscount * similarity);
                    const double up =
                        cost[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(j)]
                        + kAlignGapCost;
                    const double leftward =
                        cost[static_cast<std::size_t>(i)][static_cast<std::size_t>(j - 1)]
                        + kAlignGapCost;
                    const double best = std::min(diagonal, std::min(up, leftward));

                    unsigned char pick = 0;
                    if (std::abs(diagonal - best) <= epsilon && i == j)
                    {
                        pick = 0;
                    }
                    else if (i > j && std::abs(up - best) <= epsilon)
                    {
                        pick = 1;
                    }
                    else if (j > i && std::abs(leftward - best) <= epsilon)
                    {
                        pick = 2;
                    }
                    else if (std::abs(diagonal - best) <= epsilon)
                    {
                        pick = 0;
                    }
                    else if (std::abs(up - best) <= epsilon)
                    {
                        pick = 1;
                    }
                    else
                    {
                        pick = 2;
                    }
                    cost[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = best;
                    choice[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = pick;
                }
            }

            std::vector<AlignOp> reversed;
            reversed.reserve(static_cast<std::size_t>(leftSize + rightSize));
            int i = leftSize;
            int j = rightSize;
            while (i > 0 || j > 0)
            {
                const unsigned char pick = choice[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
                AlignOp op;
                if (i > 0 && j > 0 && pick == 0)
                {
                    op.kind = AlignKind::MATCH;
                    op.left = leftStart + i - 1;
                    op.right = rightStart + j - 1;
                    --i;
                    --j;
                }
                else if (i > 0 && (j == 0 || pick == 1))
                {
                    op.kind = AlignKind::DELETE_LEFT;
                    op.left = leftStart + i - 1;
                    op.right = rightStart + j;
                    --i;
                }
                else
                {
                    op.kind = AlignKind::INSERT_RIGHT;
                    op.left = leftStart + i;
                    op.right = rightStart + j - 1;
                    --j;
                }
                reversed.push_back(op);
            }

            std::vector<AlignOp> ops(reversed.rbegin(), reversed.rend());
            return ops;
        }

        /** @brief 把对齐结果按连续的修改 / 删除 / 新增拆分为多个差异点。 */
        void appendAlignedHunks(std::vector<DiffHunk>& hunks, const std::vector<AlignOp>& ops,
            const std::vector<std::string>& leftLines,
            const std::vector<std::string>& rightLines)
        {
            std::size_t index = 0;
            while (index < ops.size())
            {
                const AlignKind kind = ops[index].kind;
                std::size_t end = index + 1;
                while (end < ops.size() && ops[end].kind == kind)
                {
                    ++end;
                }

                DiffHunk hunk;
                hunk.leftStartLine = ops[index].left;
                hunk.rightStartLine = ops[index].right;
                if (kind == AlignKind::MATCH)
                {
                    hunk.kind = DiffChangeKind::MODIFIED;
                    hunk.leftLineCount = static_cast<int>(end - index);
                    hunk.rightLineCount = static_cast<int>(end - index);
                    for (std::size_t i = index; i < end; ++i)
                    {
                        DiffLinePair pair;
                        pair.kind = DiffChangeKind::MODIFIED;
                        pair.leftLine = ops[i].left;
                        pair.rightLine = ops[i].right;
                        computeInlineRanges(
                            leftLines[static_cast<std::size_t>(pair.leftLine)],
                            rightLines[static_cast<std::size_t>(pair.rightLine)],
                            pair.leftRanges, pair.rightRanges);
                        hunk.lines.push_back(std::move(pair));
                    }
                }
                else if (kind == AlignKind::DELETE_LEFT)
                {
                    hunk.kind = DiffChangeKind::REMOVED;
                    hunk.leftLineCount = static_cast<int>(end - index);
                    hunk.rightLineCount = 0;
                    for (std::size_t i = index; i < end; ++i)
                    {
                        DiffLinePair pair;
                        pair.kind = DiffChangeKind::REMOVED;
                        pair.leftLine = ops[i].left;
                        pair.rightLine = -1;
                        hunk.lines.push_back(std::move(pair));
                    }
                }
                else
                {
                    hunk.kind = DiffChangeKind::ADDED;
                    hunk.leftLineCount = 0;
                    hunk.rightLineCount = static_cast<int>(end - index);
                    for (std::size_t i = index; i < end; ++i)
                    {
                        DiffLinePair pair;
                        pair.kind = DiffChangeKind::ADDED;
                        pair.leftLine = -1;
                        pair.rightLine = ops[i].right;
                        hunk.lines.push_back(std::move(pair));
                    }
                }
                hunks.push_back(std::move(hunk));
                index = end;
            }
        }

        DiffHunk buildHunk(DiffChangeKind kind, int leftStart, int leftCount,
            int rightStart, int rightCount, const std::vector<std::string>& leftLines,
            const std::vector<std::string>& rightLines, bool computeInline)
        {
            DiffHunk hunk;
            hunk.kind = kind;
            hunk.leftStartLine = leftStart;
            hunk.leftLineCount = leftCount;
            hunk.rightStartLine = rightStart;
            hunk.rightLineCount = rightCount;

            const int paired = std::min(leftCount, rightCount);
            for (int i = 0; i < paired; ++i)
            {
                DiffLinePair pair;
                pair.leftLine = leftStart + i;
                pair.rightLine = rightStart + i;
                pair.kind = DiffChangeKind::MODIFIED;
                if (computeInline)
                {
                    computeInlineRanges(
                        leftLines[static_cast<std::size_t>(pair.leftLine)],
                        rightLines[static_cast<std::size_t>(pair.rightLine)],
                        pair.leftRanges, pair.rightRanges);
                }
                hunk.lines.push_back(std::move(pair));
            }
            for (int i = paired; i < leftCount; ++i)
            {
                DiffLinePair pair;
                pair.leftLine = leftStart + i;
                pair.rightLine = -1;
                pair.kind = DiffChangeKind::REMOVED;
                hunk.lines.push_back(std::move(pair));
            }
            for (int i = paired; i < rightCount; ++i)
            {
                DiffLinePair pair;
                pair.leftLine = -1;
                pair.rightLine = rightStart + i;
                pair.kind = DiffChangeKind::ADDED;
                hunk.lines.push_back(std::move(pair));
            }
            return hunk;
        }
    }

    std::vector<std::string> splitLines(const std::string& utf8Text)
    {
        std::vector<std::string> lines;
        std::size_t start = 0;
        while (start < utf8Text.size())
        {
            const std::size_t newline = utf8Text.find('\n', start);
            const std::size_t end = newline == std::string::npos ? utf8Text.size() : newline;
            std::string line = utf8Text.substr(start, end - start);
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            lines.push_back(std::move(line));
            if (newline == std::string::npos)
            {
                break;
            }
            start = newline + 1;
        }
        return lines;
    }

    DiffResult computeDiff(const std::string& leftUtf8, const std::string& rightUtf8)
    {
        DiffResult result;
        const std::vector<std::string> leftLines = splitLines(leftUtf8);
        const std::vector<std::string> rightLines = splitLines(rightUtf8);
        result.leftLineCount = static_cast<int>(leftLines.size());
        result.rightLineCount = static_cast<int>(rightLines.size());

        const LineDiffOps lineOps = diffLineSequences(leftLines, rightLines);
        int leftIndex = lineOps.prefix;
        int rightIndex = lineOps.prefix;
        std::size_t opIndex = 0;
        while (opIndex < lineOps.middle.size())
        {
            if (lineOps.middle[opIndex] == OpKind::EQUAL)
            {
                ++leftIndex;
                ++rightIndex;
                ++opIndex;
                continue;
            }

            const int leftStart = leftIndex;
            const int rightStart = rightIndex;
            int leftCount = 0;
            int rightCount = 0;
            while (opIndex < lineOps.middle.size() && lineOps.middle[opIndex] != OpKind::EQUAL)
            {
                if (lineOps.middle[opIndex] == OpKind::DELETE_ITEM)
                {
                    ++leftIndex;
                    ++leftCount;
                }
                else
                {
                    ++rightIndex;
                    ++rightCount;
                }
                ++opIndex;
            }

            DiffChangeKind kind = DiffChangeKind::MODIFIED;
            if (rightCount == 0)
            {
                kind = DiffChangeKind::REMOVED;
            }
            else if (leftCount == 0)
            {
                kind = DiffChangeKind::ADDED;
            }

            const bool canAlign = !lineOps.truncated && leftCount > 0 && rightCount > 0
                && static_cast<long long>(leftCount) * rightCount <= kMaxAlignCells;
            if (canAlign)
            {
                const std::vector<AlignOp> aligned = alignChangedLines(leftLines, leftStart,
                    leftCount, rightLines, rightStart, rightCount);
                appendAlignedHunks(result.hunks, aligned, leftLines, rightLines);
            }
            else
            {
                DiffHunk hunk = buildHunk(kind, leftStart, leftCount, rightStart, rightCount,
                    leftLines, rightLines, !lineOps.truncated);
                result.hunks.push_back(std::move(hunk));
            }
        }

        for (const DiffHunk& hunk : result.hunks)
        {
            switch (hunk.kind)
            {
            case DiffChangeKind::ADDED:
                ++result.addedHunks;
                break;
            case DiffChangeKind::REMOVED:
                ++result.removedHunks;
                break;
            case DiffChangeKind::MODIFIED:
            default:
                ++result.modifiedHunks;
                break;
            }
        }
        result.identical = result.hunks.empty();
        return result;
    }
}
