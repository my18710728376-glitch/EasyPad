#include "core/ScrollSync.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <limits>

namespace easypad
{
    namespace scrollSync
    {
        float clampRatio(float ratio)
        {
            if (!std::isfinite(ratio))
            {
                return 0.0f;
            }
            return std::max(0.0f, std::min(1.0f, ratio));
        }

        float ratioFromOffset(float offset, float range)
        {
            if (!std::isfinite(offset) || !std::isfinite(range) || range <= 0.0f)
            {
                return 0.0f;
            }
            return clampRatio(offset / range);
        }

        float advanceRatio(float ratio, float notches, float step, float range)
        {
            if (!std::isfinite(notches) || !std::isfinite(step) || !std::isfinite(range)
                || step <= 0.0f || range <= 0.0f)
            {
                return clampRatio(ratio);
            }
            return clampRatio(ratio - notches * step / range);
        }

        float offsetFromRatio(float ratio, float range)
        {
            if (!std::isfinite(range) || range <= 0.0f)
            {
                return 0.0f;
            }
            return clampRatio(ratio) * range;
        }

        namespace
        {
            bool isInvisibleAnchorChar(wchar_t ch)
            {
                switch (ch)
                {
                case L' ':
                case L'\t':
                case L'\r':
                case L'\n':
                case L'\v':
                case L'\f':
                case L'\u00A0':   // NBSP：行内公式与块级公式占位
                case L'\u200B':   // 零宽空格
                case L'\u3000':   // 全角空格
                case L'\uFEFF':   // BOM / 零宽不换行空格
                    return true;
                default:
                    return std::iswspace(static_cast<std::wint_t>(ch)) != 0;
                }
            }
        }

        bool hasVisibleAnchorText(const std::wstring& text)
        {
            for (wchar_t ch : text)
            {
                if (!isInvisibleAnchorChar(ch))
                {
                    return true;
                }
            }
            return false;
        }

        int findAnchorLine(const std::vector<std::wstring>& plainLines, int topLine)
        {
            const int count = static_cast<int>(plainLines.size());
            if (count <= 0 || topLine < 0 || topLine >= count)
            {
                return -1;
            }
            if (hasVisibleAnchorText(plainLines[static_cast<std::size_t>(topLine)]))
            {
                return topLine;
            }
            // 顶行为空白 / 公式占位行时优先向上找：点击公式插入卡片只影响其下方，
            // 上方可见行的位置保持不变，可精确还原原始滚动偏移。
            for (int i = topLine - 1; i >= 0; --i)
            {
                if (hasVisibleAnchorText(plainLines[static_cast<std::size_t>(i)]))
                {
                    return i;
                }
            }
            for (int i = topLine + 1; i < count; ++i)
            {
                if (hasVisibleAnchorText(plainLines[static_cast<std::size_t>(i)]))
                {
                    return i;
                }
            }
            return -1;
        }

        int findNearestAnchorMatch(const std::vector<std::wstring>& plainLines,
            int anchorLine, const std::wstring& topText, int searchRadius)
        {
            const int count = static_cast<int>(plainLines.size());
            if (count <= 0 || !hasVisibleAnchorText(topText))
            {
                return -1;
            }
            const auto consider = [&](int index, int& best, int& bestDistance)
            {
                if (plainLines[static_cast<std::size_t>(index)] != topText)
                {
                    return;
                }
                const int distance = std::abs(index - anchorLine);
                // 距离相同时优先下方行：内容新增（如插入内联公式卡片）通常使后续行下移。
                if (distance < bestDistance
                    || (distance == bestDistance && best >= 0 && index > best))
                {
                    best = index;
                    bestDistance = distance;
                }
            };
            const int radius = std::max(0, searchRadius);
            int best = -1;
            int bestDistance = std::numeric_limits<int>::max();
            const int nearStart = std::max(0, anchorLine - radius);
            const int nearEnd = std::min(count - 1, anchorLine + radius);
            for (int i = nearStart; i <= nearEnd; ++i)
            {
                consider(i, best, bestDistance);
            }
            if (best >= 0)
            {
                return best;
            }
            for (int i = 0; i < count; ++i)
            {
                consider(i, best, bestDistance);
            }
            return best;
        }
    }
}
