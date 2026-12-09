#pragma once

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
    }
}
