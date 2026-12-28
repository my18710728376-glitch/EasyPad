#pragma once

#include <cstdint>

#include "ZufyUIWidgets.h"

namespace easypad
{
    /** @brief 柔色强调色槽位；顺序与 ThemeConfig 保持一致，按视觉舒适度排列。 */
    enum class SoftAccentSlot
    {
        SAGE = 0,
        BLUE,
        SAND,
        ROSE,
        COUNT
    };

    /** @brief 柔色强调色在界面中使用的配色。 */
    struct UiSoftAccent
    {
        ZufyUI::Color fill;
        ZufyUI::Color text;        /**< 作为标签 / 按钮填充时的文字色。 */
        ZufyUI::Color pageText;    /**< 作为页面背景上的文字色（随明暗模式切换）。 */
        uint32_t fillValue = 0;
        uint32_t textValue = 0;
        uint32_t pageTextValue = 0;
        bool enabled = true;
    };

    /** @brief 当前主题解析出的界面颜色，供自绘控件与对话框共享。 */
    struct UiPalette
    {
        ZufyUI::Color accent;
        ZufyUI::Color onAccent;
        ZufyUI::Color accentText;
        ZufyUI::Color selected;
        ZufyUI::Color accentHover;
        ZufyUI::Color accentPressed;
        ZufyUI::Color text;
        ZufyUI::Color textSecondary;
        ZufyUI::Color textDisabled;
        ZufyUI::Color surface;
        ZufyUI::Color surfaceAlt;
        ZufyUI::Color background;
        ZufyUI::Color border;
        ZufyUI::Color divider;
        ZufyUI::Color danger;
        ZufyUI::Color warning;
        ZufyUI::Color success;
        ZufyUI::Color shadow;
        UiSoftAccent soft[static_cast<int>(SoftAccentSlot::COUNT)];
        bool dark = false;
        uint32_t accentValue = 0x287A3D;
        uint32_t surfaceValue = 0xF5F8F3;
        uint32_t backgroundValue = 0xFDFFFC;
        uint32_t warningValue = 0xB07C2C;
    };

    // Windows 的「动画效果」偏好，仅在交互开始时查询。
    bool UiMotionEnabled();
    void StyleDisabledButton(ZufyUI::Button& button);
    void SetUiPalette(const UiPalette& palette);
    const UiPalette& GetUiPalette();

    /** @brief 0xRRGGBB 转 ZufyUI 颜色。 */
    ZufyUI::Color UiColor(uint32_t rgb, float alpha = 1.0f);
    /** @brief 在 0xRRGGBB 空间内线性混合。 */
    uint32_t MixThemeColor(uint32_t from, uint32_t to, float amount);
}
