#pragma once

#include <string>

#include "TextTypes.h"

namespace notepad
{
    /**
     * @brief 校验 YAML 文本（语法、Tab 缩进、缩进规范），返回精确行列位置。
     */
    ValidationResult validateYaml(const std::string& text);

    /**
     * @brief 规范化 YAML 缩进（2 空格），保留注释、块标量与内容语义。
     * @details 先校验再格式化；格式化结果会再次经过解析校验，失败时回退原文。
     */
    FormatResult formatYaml(const std::string& text);
}
