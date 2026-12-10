#pragma once

#include <cstdint>

#include "ZufyUIWidgets.h"

namespace easypad
{
    /** @brief 当前主题解析出的界面颜色，供自绘控件与对话框共享。 */
    struct UiPalette
    {
        ZufyUI::Color accent;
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
        bool dark = false;
        uint32_t accentValue = 0x287A3D;
        uint32_t surfaceValue = 0xF5F8F3;
        uint32_t backgroundValue = 0xFDFFFC;
        uint32_t warningValue = 0xB07C2C;
    };

    void SetUiPalette(const UiPalette& palette);
    const UiPalette& GetUiPalette();

    /** @brief 0xRRGGBB 转 ZufyUI 颜色。 */
    ZufyUI::Color UiColor(uint32_t rgb, float alpha = 1.0f);
    /** @brief 在 0xRRGGBB 空间内线性混合。 */
    uint32_t MixThemeColor(uint32_t from, uint32_t to, float amount);
}
