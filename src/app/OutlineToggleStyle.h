#pragma once

#include <algorithm>

namespace easypad
{
    /** @brief 大纲展开/折叠按钮三态（常态 / 悬浮 / 按下）的视觉参数。 */
    struct OutlineToggleVisual
    {
        float fillAlpha = 0.0f;     /**< 强调色底纹不透明度。 */
        float borderAlpha = 0.0f;   /**< 强调色描边不透明度。 */
        float scale = 1.0f;         /**< 整体缩放比例（轻微缩放反馈）。 */
        float strokeWidth = 1.6f;   /**< 箭头线宽。 */
        float textBlend = 0.0f;     /**< 前景向强调色过渡的比例（含激活态）。 */
    };

    /**
     * @brief 计算展开/折叠按钮与侧边栏功能按钮的视觉参数（纯函数，便于单元测试校验三态区分度）。
     * @param hover 悬浮进度 0..1。
     * @param press 按下进度 0..1。
     * @param current 激活进度 0..1（当前章节 / 当前激活面板；支持过渡动画）。
     */
    inline OutlineToggleVisual ComputeOutlineToggleVisual(float hover, float press, float current)
    {
        // 括号写法避开 Windows min/max 宏（本头文件可能先于 #undef 被包含）。
        hover = (std::clamp)(hover, 0.0f, 1.0f);
        press = (std::clamp)(press, 0.0f, 1.0f);
        current = (std::clamp)(current, 0.0f, 1.0f);
        OutlineToggleVisual visual;
        // 底色：常态透明（激活态淡强调色）→ 悬浮强调色淡染 → 按下更深。
        const float baseAlpha = 0.14f * current;
        const float hoverAlpha = 0.18f + 0.06f * current;
        float fill = baseAlpha + (hoverAlpha - baseAlpha) * hover;
        fill += (0.34f - fill) * press;
        visual.fillAlpha = fill;
        // 描边：悬浮时出现细强调色描边，按下更清晰。
        visual.borderAlpha = (std::min)(0.85f, 0.42f * hover + 0.28f * press);
        // 轻微缩放：悬浮放大 8%，按下回落到约 1.02。
        visual.scale = 1.0f + 0.08f * hover - 0.06f * press;
        visual.strokeWidth = 1.6f + 0.5f * hover;
        visual.textBlend = (std::min)(1.0f, current + hover + press);
        return visual;
    }

    /** @brief 展开/折叠按钮交互时序（秒）：意图延迟低于 100ms 上限。 */
    namespace OutlineToggleTiming
    {
        inline constexpr float kHoverDelay = 0.04f;
        inline constexpr float kHoverDuration = 0.12f;
        inline constexpr float kPressDuration = 0.06f;
        inline constexpr float kReleaseDuration = 0.10f;
        inline constexpr float kArrowDuration = 0.14f;
    }
}
