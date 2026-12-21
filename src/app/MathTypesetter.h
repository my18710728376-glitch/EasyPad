#pragma once

#include <string>
#include <vector>

#include "ZufyUI.h"

namespace easypad
{
    /** @brief 数学排版输出的一条绘制指令（坐标相对公式左端与基线）。 */
    struct MathDrawOp
    {
        enum class Kind
        {
            TEXT,
            LINE
        };

        Kind kind = Kind::TEXT;
        std::wstring text;
        ZufyUI::FontSpec font;
        float x = 0.0f;
        float y = 0.0f;       /**< TEXT：基线位置；LINE：起点。 */
        float x2 = 0.0f;
        float y2 = 0.0f;
        float thickness = 1.0f;
    };

    /** @brief 排版后的公式：宽高（相对基线）与绘制指令。 */
    struct MathTypeset
    {
        float width = 0.0f;
        float ascent = 0.0f;
        float descent = 0.0f;
        std::vector<MathDrawOp> ops;

        bool valid() const { return width > 0.0f || !ops.empty(); }
    };

    /** @brief 把 LaTeX 数学公式排版为可绘制的盒模型（支持上下标 / 分式 / 根号 / 大运算符上下限）。 */
    MathTypeset typesetLatexMath(const std::wstring& latex, float baseFontSize);

    /** @brief 在指定位置绘制排版后的公式（originX 为左边界，baselineY 为基线）。 */
    void DrawMathTypeset(ID2D1RenderTarget* renderTarget, const MathTypeset& formula,
        float originX, float baselineY, const ZufyUI::Color& color);
}
