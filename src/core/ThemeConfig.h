#pragma once

#include <cstdint>
#include <string>

namespace easypad
{
    /** @brief 语法高亮配色，值为 0xRRGGBB。 */
    struct ThemeSyntaxColors
    {
        uint32_t comment = 0x6E7781;
        uint32_t keyword = 0x0E9C93;
        uint32_t property = 0x2F7FD1;
        uint32_t string = 0x12A594;
        uint32_t number = 0xE08A00;
        uint32_t op = 0x5C7488;
        uint32_t error = 0xE5484D;
        uint32_t link = 0x18BDB3;
        uint32_t heading = 0x0FA79D;
        uint32_t code = 0x5B7C99;
        uint32_t marker = 0x9AB2C2;
        uint32_t whitespace = 0xC7DBE5;
    };

    /** @brief 一套完整主题的 JSON 可序列化配置。 */
    struct ThemeConfig
    {
        std::string id;
        std::string name;
        bool dark = false;
        std::string author = "EasyPad Team";
        std::string license = "MIT";
        std::string url;

        uint32_t accent = 0x18BDB3;
        uint32_t background = 0xF5FAFC;
        uint32_t surface = 0xFFFFFF;
        uint32_t surfaceAlt = 0xE8F5FA;
        uint32_t text = 0x263B50;
        uint32_t textSecondary = 0x5F7A8C;
        uint32_t border = 0xDCEBF2;
        uint32_t divider = 0xE8F2F6;
        uint32_t selection = 0xBCEDE8;
        uint32_t success = 0x22C55E;
        uint32_t warning = 0xE8A33D;
        uint32_t danger = 0xE5574F;
        uint32_t info = 0x3AA0FF;
        uint32_t shadow = 0x2B4A5E;

        uint32_t editorBackground = 0xFFFFFF;
        uint32_t editorText = 0x263B50;
        uint32_t gutterBackground = 0xF7FBFC;
        uint32_t gutterForeground = 0x9AB2C2;
        uint32_t caret = 0x18BDB3;
        uint32_t currentLine = 0xEAF8F9;

        ThemeSyntaxColors syntax;
    };

    /** @brief 解析主题 JSON；失败时返回 false 并写入错误说明。 */
    bool ParseThemeConfig(const std::string& json, ThemeConfig& out, std::string& error);

    /** @brief 序列化主题配置为带缩进的 JSON 文本。 */
    std::string SerializeThemeConfig(const ThemeConfig& config);

    /** @brief 在 #RRGGBB 与整数之间转换，供主题导入/导出使用。 */
    uint32_t ParseThemeColor(const std::string& text, uint32_t fallback);
    std::string FormatThemeColor(uint32_t rgb);
}
