#pragma once

#include <string>
#include <vector>

namespace easypad
{
    /** @brief Mermaid 流程图方向。 */
    enum class MermaidDirection
    {
        TD,   /**< 自上而下（TB 等效）。 */
        LR,   /**< 自左向右。 */
        RL,   /**< 自右向左。 */
        BT    /**< 自下而上。 */
    };

    /** @brief 流程图节点形状。 */
    enum class MermaidNodeShape
    {
        RECT,
        ROUND,
        STADIUM,
        DIAMOND,
        CIRCLE
    };

    /** @brief 流程图连线样式。 */
    enum class MermaidEdgeStyle
    {
        SOLID,
        DASHED,
        THICK
    };

    struct MermaidNode
    {
        std::string id;
        std::wstring label;
        MermaidNodeShape shape = MermaidNodeShape::RECT;
        double value = 0; // 饼图权重或任务天数
        double start = 0; // 任务开始日期（距 Unix 纪元天数）
    };

    struct MermaidEdge
    {
        int from = 0;
        int to = 0;
        std::wstring label;
        MermaidEdgeStyle style = MermaidEdgeStyle::SOLID;
        bool directed = true;
    };

    /** @brief Mermaid 子图（subgraph）：分组标题与包含的节点索引。 */
    struct MermaidSubgraph
    {
        std::string id;
        std::wstring title;
        int parent = -1;
        std::vector<int> nodes;
    };

    enum class MermaidChartKind { Flow, Class, State, Mindmap, Entity, Pie, Gantt };

    struct MermaidFlowchart
    {
        MermaidDirection direction = MermaidDirection::TD;
        std::vector<MermaidNode> nodes;
        std::vector<MermaidEdge> edges;
        std::vector<MermaidSubgraph> subgraphs;
        MermaidChartKind kind = MermaidChartKind::Flow;
        std::wstring title;
    };

    /**
     * @brief 解析 Mermaid flowchart / graph 文本。
     * @details 支持 TD/TB/LR/RL/BT 方向、矩形 / 圆角 / 体育场 / 菱形 / 圆形节点、
     *          实线 / 虚线 / 粗线连线（可带标签）、节点链式连线与 subgraph 分组；
     *          style/classDef/click 等纯样式指令忽略，不影响图结构解析。
     * @return 至少解析出一个节点时返回 true。
     */
    bool parseMermaidFlowchart(const std::string& source, MermaidFlowchart& out);

    // 除时序图外的原生图表共用预览、打印和编辑卡片的布局入口。
    bool parseMermaidChart(const std::string& source, MermaidFlowchart& out);

    struct MermaidLayoutNode
    {
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
    };

    struct MermaidLayoutEdge
    {
        float x1 = 0.0f;
        float y1 = 0.0f;
        float x2 = 0.0f;
        float y2 = 0.0f;
        float control1X = 0.0f;
        float control1Y = 0.0f;
        float control2X = 0.0f;
        float control2Y = 0.0f;
        float labelX = 0.0f;
        float labelY = 0.0f;
    };

    /** @brief 子图分组框在布局坐标系中的矩形与标题。 */
    struct MermaidLayoutSubgraph
    {
        int index = 0;
        std::wstring title;
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
    };

    struct MermaidLayout
    {
        float width = 0.0f;
        float height = 0.0f;
        std::vector<MermaidLayoutNode> nodes;
        std::vector<MermaidLayoutEdge> edges;
        std::vector<MermaidLayoutSubgraph> subgraphs;
    };

    /**
     * @brief 按可用宽度对流程图做简单分层布局，坐标为相对图左上角的 DIP。
     * @param maxWidth 可用最大宽度（至少 80）。
     * @param fontSize 节点标签字号，用于估算节点尺寸。
     */
    MermaidLayout layoutMermaidFlowchart(const MermaidFlowchart& chart, float maxWidth,
        float fontSize = 16.0f);
}
