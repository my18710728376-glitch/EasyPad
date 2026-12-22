#pragma once

#include <cstdint>
#include <string>

namespace easypad
{
    /** @brief 柔色强调色槽位；顺序按视觉舒适度排列（绿 → 蓝 → 暖沙 → 玫瑰）。 */
    enum class SoftAccentRole
    {
        SAGE = 0,
        BLUE,
        SAND,
        ROSE,
        COUNT
    };

    /** @brief 语法高亮配色，值为 0xRRGGBB；缺省值与 forest 主题一致。 */
    struct ThemeSyntaxColors
    {
        uint32_t comment = 0x64776B;
        uint32_t keyword = 0x1D4ED8;
        uint32_t type = 0x0F766E;
        uint32_t control = 0x7C3AED;
        uint32_t property = 0x3D5A80;
        uint32_t string = 0xB45309;
        uint32_t number = 0xBE185D;
        uint32_t op = 0x52606D;
        uint32_t error = 0xB42318;
        uint32_t link = 0x287A3D;
        uint32_t heading = 0x287A3D;
        uint32_t code = 0x4A6352;
        uint32_t marker = 0x9AA89C;
        uint32_t whitespace = 0xD8E3D4;
        // 完整语法 Token 角色；旧主题缺少这些字段时按既有配色回退推导。
        uint32_t function = 0x7C3AED;
        uint32_t variable = 0x303831;
        uint32_t macro = 0x3D5A80;
        uint32_t builtin = 0x0F766E;
        uint32_t constant = 0xBE185D;
        uint32_t punctuation = 0x52606D;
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

        uint32_t accent = 0x287A3D;
        uint32_t background = 0xFDFFFC;
        uint32_t surface = 0xF5F8F3;
        uint32_t surfaceAlt = 0xE8F0E3;
        uint32_t text = 0x303831;
        uint32_t textSecondary = 0x56635A;
        uint32_t border = 0xDDE7D8;
        uint32_t divider = 0xE8F0E3;
        uint32_t selection = 0xDCECD6;
        uint32_t success = 0x2E7D4F;
        uint32_t warning = 0xB07C2C;
        uint32_t danger = 0xB0463C;
        uint32_t info = 0x3A7CA5;
        uint32_t shadow = 0x1E2A20;

        uint32_t softSage = 0xDCE7DF;
        uint32_t softSageTextOnLight = 0x41594B;
        uint32_t softSageTextOnDark = 0xDEEAE1;
        uint32_t softBlue = 0xDCE6EC;
        uint32_t softBlueTextOnLight = 0x405B6A;
        uint32_t softBlueTextOnDark = 0xDFEAF0;
        uint32_t softRose = 0xEBDDDD;
        uint32_t softRoseTextOnLight = 0x704C50;
        uint32_t softRoseTextOnDark = 0xF0E0E0;
        uint32_t softSand = 0xEAE3D4;
        uint32_t softSandTextOnLight = 0x66583E;
        uint32_t softSandTextOnDark = 0xEFE6D6;

        // 柔色强调色是否启用：属于用户偏好，由 settings.json 注入，不写入主题 JSON。
        bool softSageEnabled = true;
        bool softBlueEnabled = true;
        bool softSandEnabled = true;
        bool softRoseEnabled = true;

        uint32_t editorBackground = 0xFDFFFC;
        uint32_t editorText = 0x303831;
        uint32_t gutterBackground = 0xF5F8F3;
        uint32_t gutterForeground = 0x5F7266;
        uint32_t gutterActive = 0x303831;
        uint32_t caret = 0x287A3D;
        uint32_t currentLine = 0xEFF5EA;
        // 代码展示语义色：旧主题缺少时分别按 gutter/边框/背景推导。
        uint32_t indentGuide = 0x96A39B;
        uint32_t ruler = 0xDDE7D8;
        uint32_t codeBorder = 0xDDE7D8;
        uint32_t scrollbar = 0xA6B1AA;

        ThemeSyntaxColors syntax;
    };

    /** @brief 解析主题 JSON；失败时返回 false 并写入错误说明。 */
    bool ParseThemeConfig(const std::string& json, ThemeConfig& out, std::string& error);

    /** @brief 序列化主题配置为带缩进的 JSON 文本。 */
    std::string SerializeThemeConfig(const ThemeConfig& config);

    /** @brief 在 #RRGGBB 与整数之间转换，供主题导入/导出使用。 */
    uint32_t ParseThemeColor(const std::string& text, uint32_t fallback);
    std::string FormatThemeColor(uint32_t rgb);

    /**
     * @brief 由柔色填充色推导可读文字色。
     * @param fill 0xRRGGBB 填充色。
     * @param darkBackground true 时按深色背景（#202522）推导，否则按浅色背景（#F8F8F8）。
     * @return 满足 WCAG AA 普通文字对比度（4.5:1）的文字色。
     */
    uint32_t DeriveSoftAccentText(uint32_t fill, bool darkBackground);

    /**
     * @brief 柔色作为填充背景时的文字色。
     * @param fill 0xRRGGBB 填充色。
     * @param preferred 主题给定的浅背景文字色；与填充对比达标时直接复用。
     * @return 与填充本身对比达到 WCAG AA（4.5:1）的文字色。
     */
    uint32_t DeriveSoftAccentFillText(uint32_t fill, uint32_t preferred);

    /**
     * @brief 将自定义前景色调整到相对背景达到 WCAG AA 对比度；已达标时原样返回。
     * @param foreground 用户指定的 0xRRGGBB 前景色。
     * @param background 0xRRGGBB 背景色（预览底色）。
     * @param minRatio 最低对比度，默认 4.5:1。
     * @return 调整后的 0xRRGGBB 前景色（向黑或向白混合，选择先达标者）。
     */
    uint32_t EnsureReadableContrast(uint32_t foreground, uint32_t background,
        double minRatio = 4.5);
}
