#pragma once

#include <algorithm>

namespace easypad
{
    /** @brief 大纲展开/折叠按钮三态（常态 / 悬浮 / 按下）的视觉参数。 */
    struct OutlineToggleVisual
    {
        float fillAlpha = 0.0f;     /**< 圆角底色不透明度。 */
        float accentMix = 0.0f;     /**< 底色强调色占比：0 为中性灰，1 为强调色（激活态）。 */
        float strokeWidth = 1.6f;   /**< 箭头线宽（保持恒定，不做悬浮加粗）。 */
        float textBlend = 0.0f;     /**< 前景向强调色过渡的比例（激活态）。 */
    };

    /**
     * @brief 计算展开/折叠按钮与侧边栏功能按钮的视觉参数（纯函数，便于单元测试校验三态区分度）。
     * @details 参考 VS Code：悬浮 / 按下只叠加一层柔和中性的圆角底色，不描边、不缩放、不改变线宽；
     *          激活态保留淡强调色底以便与当前章节 / 当前面板对应。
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
        const float baseAlpha = 0.14f * current;
        const float hoverAlpha = 0.09f + 0.08f * current;
        const float pressAlpha = 0.16f + 0.10f * current;
        float fill = baseAlpha + (hoverAlpha - baseAlpha) * hover;
        fill += (pressAlpha - fill) * press;
        visual.fillAlpha = fill;
        visual.accentMix = current;
        visual.strokeWidth = 1.6f;
        visual.textBlend = current;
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
