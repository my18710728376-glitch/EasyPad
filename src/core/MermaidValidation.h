#pragma once

#include <string>

namespace easypad
{
    /** @brief Mermaid 源码语法检查结果。 */
    struct MermaidValidationResult
    {
        bool valid = false;
        bool flowchart = false;
        bool sequence = false;
        std::wstring message;
    };

    /** @brief 检查 Mermaid 图表声明、括号配对与解析结果，返回可读错误信息。 */
    MermaidValidationResult validateMermaidSource(const std::string& source);
}
