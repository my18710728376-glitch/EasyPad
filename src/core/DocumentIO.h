#pragma once

#include <filesystem>
#include <string>

#include "TextTypes.h"

namespace easypad
{
    /** @brief 从磁盘读取并解码后的文本。text 统一为 UTF-8 + LF。 */
    struct DecodedText
    {
        std::string text;
        TextEncoding encoding = TextEncoding::UTF8;
        EolStyle eol = EolStyle::LF;
    };

    /**
     * @brief 读取文本文件，自动识别 UTF-8/UTF-16 BOM 与换行符。
     * @param path 文件路径。
     * @param result 成功时写入解码结果。
     * @param error 失败时写入错误说明。
     */
    bool loadTextFile(const std::filesystem::path& path, DecodedText& result, std::string& error);

    /**
     * @brief 按指定编码与换行风格保存 UTF-8 + LF 文本。
     */
    bool saveTextFile(const std::filesystem::path& path, const std::string& utf8LfText,
        TextEncoding encoding, EolStyle eol, std::string& error);

    /** @brief 编码的显示名称。 */
    const char* encodingDisplayName(TextEncoding encoding);
}
