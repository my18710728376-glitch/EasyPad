#pragma once

#include <string>

#include "TextTypes.h"

namespace notepad
{
    /**
     * @brief 校验 JSON 文本，返回带精确行列与字节范围的问题列表。
     * @param text UTF-8 文本。
     */
    ValidationResult validateJson(const std::string& text);

    /**
     * @brief 使用 2 空格缩进格式化 JSON，并保留键顺序与原始换行风格。
     * @param text UTF-8 文本。
     * @details 格式化失败时返回 ok=false，并附带解析错误信息。
     */
    FormatResult formatJson(const std::string& text);
}
