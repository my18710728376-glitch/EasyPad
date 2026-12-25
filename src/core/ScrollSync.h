#pragma once

#include <string>
#include <vector>

namespace easypad
{
    /**
     * @brief 分屏滚动同步的归一化进度换算。
     * @details 左侧编辑区按行滚动、右侧预览区按像素滚动，可滚动范围不同，
     *          无法直接对齐绝对偏移；统一折算到 0..1 的共享进度后再映射回
     *          各自范围，保证滚动位置、速度与顶部/底部边界一致。
     */
    namespace scrollSync
    {
        /** @brief 把进度限制在 [0, 1]；NaN / 无穷大按 0 处理。 */
        float clampRatio(float ratio);

        /** @brief 由偏移量与可滚动范围求进度；范围 <= 0 时返回 0。 */
        float ratioFromOffset(float offset, float range);

        /**
         * @brief 按滚轮格数推进进度（notches 为正表示向下滚动）。
         * @param ratio 当前进度。
         * @param notches 滚轮格数，可为小数（高精度触控板）。
         * @param step 每格滚动的单位数（行或像素）。
         * @param range 当前侧的可滚动范围；<= 0 时进度保持不变。
         * @return 限制在 [0, 1] 的新进度。
         */
        float advanceRatio(float ratio, float notches, float step, float range);

        /** @brief 把进度映射为偏移量；范围 <= 0 时返回 0。 */
        float offsetFromRatio(float ratio, float range);

        /**
         * @brief 文本是否包含可见字符，可作为预览滚动锚点。
         * @details 空白行、块级公式占位行与内联卡片占位行只包含空格 / NBSP，
         *          这类文本在整篇文档中大量重复，不能用于恢复滚动位置。
         */
        bool hasVisibleAnchorText(const std::wstring& text);

        /**
         * @brief 为视口顶行选取稳定的可见文本锚点行。
         * @details 顶行为空白或嵌入块占位行时优先向上寻找最近可见行（上方行
         *          不会因点击公式插入卡片而改变位置），否则向下寻找；全不可见返回 -1。
         */
        int findAnchorLine(const std::vector<std::wstring>& plainLines, int topLine);

        /**
         * @brief 在新预览行中寻找锚点文本的最近匹配行。
         * @details 忽略不可见文本锚点；优先原索引与附近行，并选择距离最近者，
         *          避免重复文本（如多个公式占位行 / 重复段落）把页面拉回文档顶部。
         */
        int findNearestAnchorMatch(const std::vector<std::wstring>& plainLines,
            int anchorLine, const std::wstring& topText, int searchRadius = 32);
    }
}
