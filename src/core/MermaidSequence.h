#pragma once

#include <string>
#include <vector>

namespace easypad
{
    /** @brief Mermaid 时序图消息线型。 */
    enum class MermaidMessageStyle
    {
        SOLID,
        DASHED
    };

    struct MermaidParticipant
    {
        std::string id;
        std::wstring label;
    };

    struct MermaidMessage
    {
        int from = 0;
        int to = 0;
        std::wstring label;
        MermaidMessageStyle style = MermaidMessageStyle::SOLID;
        bool arrow = true;
    };

    struct MermaidSequence
    {
        std::vector<MermaidParticipant> participants;
        std::vector<MermaidMessage> messages;
    };

    /**
     * @brief 解析 Mermaid sequenceDiagram 文本。
     * @details 支持 participant / actor 声明、消息箭头 `->>`、`-->>`、`->`、`-->`
     *          与消息标签；note / loop / alt 等控制块内的消息同样解析。
     */
    bool parseMermaidSequence(const std::string& source, MermaidSequence& out);

    struct MermaidSequenceLayout
    {
        float width = 0.0f;
        float height = 0.0f;
        float boxHeight = 32.0f;
        float bottomBoxY = 0.0f;
        float fontSize = 16.0f;
        std::vector<float> centerX;
        std::vector<float> boxWidth;
        std::vector<float> messageY;
    };

    /** @brief 按可用宽度布局时序图（参与者等距列、消息按行递增）。 */
    MermaidSequenceLayout layoutMermaidSequence(const MermaidSequence& sequence, float maxWidth,
        float fontSize = 16.0f);
}
