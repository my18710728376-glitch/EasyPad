#pragma once

#include "ZufyUI.h"

namespace easypad
{
    /**
     * @brief 表格视觉参数。
     * @details 取自 Velora 的 forest 主题（theme/presets.rs）与表格尺寸定义
     *          （table_cell_padding_x/y、table_cell_min_height、append_button_*），
     *          保证颜色、字号、行高、内边距与参考实现一致。
     */
    struct PreviewTableStyle
    {
        ZufyUI::Color border = ZufyUI::Color::FromArgb(255, 0xDD, 0xE7, 0xD8);
        ZufyUI::Color headerBackground = ZufyUI::Color::FromArgb(255, 0xF5, 0xF8, 0xF3);
        ZufyUI::Color bodyBackground = ZufyUI::Color::FromArgb(255, 0xFD, 0xFF, 0xFC);
        ZufyUI::Color zebraBackground = ZufyUI::Color::FromArgb(255, 0xF3, 0xF8, 0xF1);
        ZufyUI::Color headerText = ZufyUI::Color::FromArgb(255, 0x28, 0x7A, 0x3D);
        ZufyUI::Color bodyText = ZufyUI::Color::FromArgb(255, 0x30, 0x38, 0x31);
        ZufyUI::Color codeText = ZufyUI::Color::FromArgb(255, 0x4A, 0x63, 0x52);
        ZufyUI::Color mutedText = ZufyUI::Color::FromArgb(255, 0x5E, 0x6B, 0x62);
        ZufyUI::Color appendBackground = ZufyUI::Color::FromArgb(255, 0xF5, 0xF8, 0xF3);
        ZufyUI::Color appendHoverBackground = ZufyUI::Color::FromArgb(255, 0xE8, 0xF0, 0xE3);
        ZufyUI::Color appendText = ZufyUI::Color::FromArgb(255, 0x30, 0x38, 0x31);

        float textSize = 17.0f;          // typography.text_size（forest 未覆盖）
        float codeSize = 15.0f;          // typography.code_size
        float cellPaddingX = 10.0f;      // table_cell_padding_x
        float cellPaddingY = 7.0f;       // forest 覆盖后的 table_cell_padding_y
        float minRowHeight = 42.0f;      // table_cell_min_height
        float cornerRadius = 10.0f;      // TABLE_CORNER_RADIUS
        float tableWidthRatio = 0.95f;   // VISUAL_BLOCK_WIDTH_RATIO
        float lineWidth = 1.0f;
        float appendButtonExtent = 16.0f;
        float appendButtonInset = 8.0f;
        float appendActivationBand = 18.0f;
    };
}
