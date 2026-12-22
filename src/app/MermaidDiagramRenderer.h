#pragma once

#include <cstdint>

#include <d2d1.h>

#include "core/MermaidFlowchart.h"
#include "core/MermaidSequence.h"

namespace easypad
{
    /** @brief Mermaid 图表绘制配色（0xAARRGGBB）；预览取当前主题，打印取固定纸张配色。 */
    struct MermaidDiagramPalette
    {
        uint32_t surface = 0xFFFFFFFF;
        uint32_t text = 0xFF303831;
        uint32_t accent = 0xFF287A3D;
        uint32_t border = 0xFFD2DED4;
    };

    /** @brief 从当前应用主题生成 Mermaid 图表配色。 */
    MermaidDiagramPalette AppThemeMermaidPalette();

    /** @brief 在指定坐标绘制 Mermaid 流程图（连线、箭头、节点与标签）。 */
    void DrawMermaidFlowchartDiagram(ID2D1RenderTarget* renderTarget,
        const MermaidFlowchart& chart, const MermaidLayout& layout,
        float originX, float originY, const MermaidDiagramPalette& palette);

    /** @brief 在指定坐标绘制 Mermaid 时序图（参与者框、生命线、消息箭头与标签）。 */
    void DrawMermaidSequenceDiagram(ID2D1RenderTarget* renderTarget,
        const MermaidSequence& sequence, const MermaidSequenceLayout& layout,
        float originX, float originY, const MermaidDiagramPalette& palette);
}
