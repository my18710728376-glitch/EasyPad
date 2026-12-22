#include "ThemeConfig.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <nlohmann/json.hpp>

namespace easypad
{
    namespace
    {
        using Json = nlohmann::ordered_json;

        uint32_t MixColor(uint32_t from, uint32_t to, float amount)
        {
            const float t = std::max(0.0f, std::min(1.0f, amount));
            auto mix = [t](int a, int b)
            {
                return static_cast<uint32_t>(std::lround(a + (b - a) * t));
            };
            const uint32_t red = mix((from >> 16) & 0xFF, (to >> 16) & 0xFF);
            const uint32_t green = mix((from >> 8) & 0xFF, (to >> 8) & 0xFF);
            const uint32_t blue = mix(from & 0xFF, to & 0xFF);
            return (red << 16) | (green << 8) | blue;
        }

        double LinearChannel(uint32_t channel)
        {
            const double value = channel / 255.0;
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        }

        double RelativeLuminance(uint32_t rgb)
        {
            return 0.2126 * LinearChannel((rgb >> 16) & 0xFF)
                + 0.7152 * LinearChannel((rgb >> 8) & 0xFF)
                + 0.0722 * LinearChannel(rgb & 0xFF);
        }

        double ContrastRatio(uint32_t first, uint32_t second)
        {
            const double a = RelativeLuminance(first);
            const double b = RelativeLuminance(second);
            return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
        }

        uint32_t ColorOf(const Json& object, const char* key, uint32_t fallback)
        {
            const auto it = object.find(key);
            if (it == object.end())
            {
                return fallback;
            }
            if (it->is_number_unsigned() || it->is_number_integer())
            {
                return static_cast<uint32_t>(it->get<long long>()) & 0x00FFFFFFu;
            }
            if (it->is_string())
            {
                return ParseThemeColor(it->get<std::string>(), fallback);
            }
            return fallback;
        }

        std::string StringOf(const Json& object, const char* key, const std::string& fallback)
        {
            const auto it = object.find(key);
            if (it == object.end() || !it->is_string())
            {
                return fallback;
            }
            return it->get<std::string>();
        }
    }

    uint32_t ParseThemeColor(const std::string& text, uint32_t fallback)
    {
        std::string value = text;
        if (!value.empty() && value.front() == '#')
        {
            value.erase(value.begin());
        }
        if (value.size() == 3)
        {
            value = { value[0], value[0], value[1], value[1], value[2], value[2] };
        }
        if (value.size() != 6)
        {
            return fallback;
        }
        uint32_t result = 0;
        for (char ch : value)
        {
            int digit = -1;
            if (ch >= '0' && ch <= '9')
            {
                digit = ch - '0';
            }
            else if (ch >= 'a' && ch <= 'f')
            {
                digit = ch - 'a' + 10;
            }
            else if (ch >= 'A' && ch <= 'F')
            {
                digit = ch - 'A' + 10;
            }
            if (digit < 0)
            {
                return fallback;
            }
            result = (result << 4) | static_cast<uint32_t>(digit);
        }
        return result;
    }

    std::string FormatThemeColor(uint32_t rgb)
    {
        char buffer[8] = {};
        std::snprintf(buffer, sizeof(buffer), "#%06X", rgb & 0x00FFFFFFu);
        return buffer;
    }

    uint32_t DeriveSoftAccentText(uint32_t fill, bool darkBackground)
    {
        // 以固定背景基准推导，保证同一柔色在明暗模式下都有可读文字色。
        const uint32_t backdrop = darkBackground ? 0x202522u : 0xF8F8F8u;
        const uint32_t target = darkBackground ? 0xFFFFFFu : 0x000000u;
        for (int step = 0; step <= 20; ++step)
        {
            const uint32_t candidate = MixColor(fill, target, static_cast<float>(step) / 20.0f);
            if (ContrastRatio(candidate, backdrop) >= 4.5)
            {
                return candidate;
            }
        }
        return target;
    }

    uint32_t DeriveSoftAccentFillText(uint32_t fill, uint32_t preferred)
    {
        // 主题预设文字色与填充本身对比达标时优先保留，维持原有柔和观感。
        if (ContrastRatio(preferred, fill) >= 4.5)
        {
            return preferred;
        }
        // 中间亮度填充向白 / 向黑可能只有一侧能达标，两侧都尝试，优先加深。
        const uint32_t targets[] = { 0x000000u, 0xFFFFFFu };
        for (uint32_t target : targets)
        {
            for (int step = 0; step <= 20; ++step)
            {
                const uint32_t candidate = MixColor(fill, target,
                    static_cast<float>(step) / 20.0f);
                if (ContrastRatio(candidate, fill) >= 4.5)
                {
                    return candidate;
                }
            }
        }
        return RelativeLuminance(fill) > 0.4 ? 0x000000u : 0xFFFFFFu;
    }

    uint32_t EnsureReadableContrast(uint32_t foreground, uint32_t background, double minRatio)
    {
        if (ContrastRatio(foreground, background) >= minRatio)
        {
            return foreground;
        }
        // 深背景优先变亮、浅背景优先变暗；不达标再尝试另一方向。
        const bool darkBackground = RelativeLuminance(background) <= 0.4;
        const uint32_t targets[2] = {
            darkBackground ? 0xFFFFFFu : 0x000000u,
            darkBackground ? 0x000000u : 0xFFFFFFu,
        };
        for (uint32_t target : targets)
        {
            for (int step = 1; step <= 20; ++step)
            {
                const uint32_t candidate = MixColor(foreground, target,
                    static_cast<float>(step) / 20.0f);
                if (ContrastRatio(candidate, background) >= minRatio)
                {
                    return candidate;
                }
            }
        }
        return RelativeLuminance(background) > 0.4 ? 0x000000u : 0xFFFFFFu;
    }

    bool ParseThemeConfig(const std::string& json, ThemeConfig& out, std::string& error)
    {
        error.clear();
        Json root;
        try
        {
            root = Json::parse(json);
        }
        catch (const std::exception& exception)
        {
            error = exception.what();
            return false;
        }
        if (!root.is_object())
        {
            error = "主题 JSON 根节点必须是对象";
            return false;
        }

        ThemeConfig config;
        config.id = StringOf(root, "id", "");
        config.name = StringOf(root, "name", "");
        if (config.id.empty() || config.name.empty())
        {
            error = "主题缺少 id 或 name";
            return false;
        }

        const std::string type = StringOf(root, "type", "");
        if (root.contains("dark") && root["dark"].is_boolean())
        {
            config.dark = root["dark"].get<bool>();
        }
        else
        {
            config.dark = type == "dark";
        }
        config.author = StringOf(root, "author", config.author);
        config.license = StringOf(root, "license", config.license);
        config.url = StringOf(root, "url", config.url);

        config.accent = ColorOf(root, "accent", config.accent);
        config.background = ColorOf(root, "background", config.background);
        config.surface = ColorOf(root, "surface", config.surface);
        config.surfaceAlt = ColorOf(root, "surfaceAlt", config.surfaceAlt);
        config.text = ColorOf(root, "text", config.text);
        config.textSecondary = ColorOf(root, "textSecondary", config.textSecondary);
        config.border = ColorOf(root, "border", config.border);
        config.divider = ColorOf(root, "divider", config.divider);
        config.selection = ColorOf(root, "selection", config.selection);
        config.success = ColorOf(root, "success", config.success);
        config.warning = ColorOf(root, "warning", config.warning);
        config.danger = ColorOf(root, "danger", config.danger);
        config.info = ColorOf(root, "info", config.info);
        config.shadow = ColorOf(root, "shadow", config.shadow);

        config.softSage = ColorOf(root, "softSage", config.softSage);
        config.softSageTextOnLight = ColorOf(root, "softSageTextOnLight", config.softSageTextOnLight);
        config.softSageTextOnDark = ColorOf(root, "softSageTextOnDark", config.softSageTextOnDark);
        config.softBlue = ColorOf(root, "softBlue", config.softBlue);
        config.softBlueTextOnLight = ColorOf(root, "softBlueTextOnLight", config.softBlueTextOnLight);
        config.softBlueTextOnDark = ColorOf(root, "softBlueTextOnDark", config.softBlueTextOnDark);
        config.softRose = ColorOf(root, "softRose", config.softRose);
        config.softRoseTextOnLight = ColorOf(root, "softRoseTextOnLight", config.softRoseTextOnLight);
        config.softRoseTextOnDark = ColorOf(root, "softRoseTextOnDark", config.softRoseTextOnDark);
        config.softSand = ColorOf(root, "softSand", config.softSand);
        config.softSandTextOnLight = ColorOf(root, "softSandTextOnLight", config.softSandTextOnLight);
        config.softSandTextOnDark = ColorOf(root, "softSandTextOnDark", config.softSandTextOnDark);

        config.editorBackground = ColorOf(root, "editorBackground", config.editorBackground);
        config.editorText = ColorOf(root, "editorText", config.editorText);
        config.gutterBackground = ColorOf(root, "gutterBackground", config.gutterBackground);
        config.gutterForeground = ColorOf(root, "gutterForeground", config.gutterForeground);
        config.caret = ColorOf(root, "caret", config.caret);
        config.currentLine = ColorOf(root, "currentLine", config.currentLine);
        // 代码展示语义色：旧主题缺少字段时按现有配色推导，不因缺字段退回错误颜色。
        config.gutterActive = root.contains("gutterActive")
            ? ColorOf(root, "gutterActive", config.editorText) : config.editorText;
        config.indentGuide = root.contains("indentGuide")
            ? ColorOf(root, "indentGuide", config.indentGuide)
            : MixColor(config.gutterForeground, config.editorBackground, 0.35f);
        config.ruler = root.contains("ruler") ? ColorOf(root, "ruler", config.border) : config.border;
        config.codeBorder = root.contains("codeBorder")
            ? ColorOf(root, "codeBorder", config.border) : config.border;
        config.scrollbar = root.contains("scrollbar")
            ? ColorOf(root, "scrollbar", config.scrollbar)
            : MixColor(config.gutterForeground, config.editorBackground, 0.45f);

        if (root.contains("syntax") && root["syntax"].is_object())
        {
            const Json& syntax = root["syntax"];
            config.syntax.comment = ColorOf(syntax, "comment", config.syntax.comment);
            config.syntax.keyword = ColorOf(syntax, "keyword", config.syntax.keyword);
            config.syntax.property = ColorOf(syntax, "property", config.syntax.property);
            config.syntax.string = ColorOf(syntax, "string", config.syntax.string);
            config.syntax.number = ColorOf(syntax, "number", config.syntax.number);
            config.syntax.op = ColorOf(syntax, "operator", config.syntax.op);
            config.syntax.error = ColorOf(syntax, "error", config.syntax.error);
            config.syntax.link = ColorOf(syntax, "link", config.syntax.link);
            config.syntax.heading = ColorOf(syntax, "heading", config.syntax.heading);
            config.syntax.code = ColorOf(syntax, "code", config.syntax.code);
            config.syntax.marker = ColorOf(syntax, "marker", config.syntax.marker);
            config.syntax.whitespace = ColorOf(syntax, "whitespace", config.syntax.whitespace);
            // 旧主题没有独立类型 / 控制流色：分别回退到属性色与关键字色，保持主题兼容。
            config.syntax.type = syntax.contains("type")
                ? ColorOf(syntax, "type", config.syntax.property) : config.syntax.property;
            config.syntax.control = syntax.contains("control")
                ? ColorOf(syntax, "control", config.syntax.keyword) : config.syntax.keyword;
            config.syntax.function = syntax.contains("function")
                ? ColorOf(syntax, "function", config.syntax.control) : config.syntax.control;
            config.syntax.variable = syntax.contains("variable")
                ? ColorOf(syntax, "variable", config.editorText) : config.editorText;
            config.syntax.macro = syntax.contains("macro")
                ? ColorOf(syntax, "macro", config.syntax.property) : config.syntax.property;
            config.syntax.builtin = syntax.contains("builtin")
                ? ColorOf(syntax, "builtin", config.syntax.type) : config.syntax.type;
            config.syntax.constant = syntax.contains("constant")
                ? ColorOf(syntax, "constant", config.syntax.number) : config.syntax.number;
            config.syntax.punctuation = syntax.contains("punctuation")
                ? ColorOf(syntax, "punctuation", config.syntax.op) : config.syntax.op;
        }

        out = config;
        return true;
    }

    std::string SerializeThemeConfig(const ThemeConfig& config)
    {
        Json root;
        root["id"] = config.id;
        root["name"] = config.name;
        root["type"] = config.dark ? "dark" : "light";
        root["author"] = config.author;
        root["license"] = config.license;
        root["url"] = config.url;

        root["accent"] = FormatThemeColor(config.accent);
        root["background"] = FormatThemeColor(config.background);
        root["surface"] = FormatThemeColor(config.surface);
        root["surfaceAlt"] = FormatThemeColor(config.surfaceAlt);
        root["text"] = FormatThemeColor(config.text);
        root["textSecondary"] = FormatThemeColor(config.textSecondary);
        root["border"] = FormatThemeColor(config.border);
        root["divider"] = FormatThemeColor(config.divider);
        root["selection"] = FormatThemeColor(config.selection);
        root["success"] = FormatThemeColor(config.success);
        root["warning"] = FormatThemeColor(config.warning);
        root["danger"] = FormatThemeColor(config.danger);
        root["info"] = FormatThemeColor(config.info);
        root["shadow"] = FormatThemeColor(config.shadow);

        root["softSage"] = FormatThemeColor(config.softSage);
        root["softSageTextOnLight"] = FormatThemeColor(config.softSageTextOnLight);
        root["softSageTextOnDark"] = FormatThemeColor(config.softSageTextOnDark);
        root["softBlue"] = FormatThemeColor(config.softBlue);
        root["softBlueTextOnLight"] = FormatThemeColor(config.softBlueTextOnLight);
        root["softBlueTextOnDark"] = FormatThemeColor(config.softBlueTextOnDark);
        root["softRose"] = FormatThemeColor(config.softRose);
        root["softRoseTextOnLight"] = FormatThemeColor(config.softRoseTextOnLight);
        root["softRoseTextOnDark"] = FormatThemeColor(config.softRoseTextOnDark);
        root["softSand"] = FormatThemeColor(config.softSand);
        root["softSandTextOnLight"] = FormatThemeColor(config.softSandTextOnLight);
        root["softSandTextOnDark"] = FormatThemeColor(config.softSandTextOnDark);

        root["editorBackground"] = FormatThemeColor(config.editorBackground);
        root["editorText"] = FormatThemeColor(config.editorText);
        root["gutterBackground"] = FormatThemeColor(config.gutterBackground);
        root["gutterForeground"] = FormatThemeColor(config.gutterForeground);
        root["gutterActive"] = FormatThemeColor(config.gutterActive);
        root["caret"] = FormatThemeColor(config.caret);
        root["currentLine"] = FormatThemeColor(config.currentLine);
        root["indentGuide"] = FormatThemeColor(config.indentGuide);
        root["ruler"] = FormatThemeColor(config.ruler);
        root["codeBorder"] = FormatThemeColor(config.codeBorder);
        root["scrollbar"] = FormatThemeColor(config.scrollbar);

        Json syntax;
        syntax["comment"] = FormatThemeColor(config.syntax.comment);
        syntax["keyword"] = FormatThemeColor(config.syntax.keyword);
        syntax["type"] = FormatThemeColor(config.syntax.type);
        syntax["control"] = FormatThemeColor(config.syntax.control);
        syntax["property"] = FormatThemeColor(config.syntax.property);
        syntax["string"] = FormatThemeColor(config.syntax.string);
        syntax["number"] = FormatThemeColor(config.syntax.number);
        syntax["operator"] = FormatThemeColor(config.syntax.op);
        syntax["error"] = FormatThemeColor(config.syntax.error);
        syntax["link"] = FormatThemeColor(config.syntax.link);
        syntax["heading"] = FormatThemeColor(config.syntax.heading);
        syntax["code"] = FormatThemeColor(config.syntax.code);
        syntax["marker"] = FormatThemeColor(config.syntax.marker);
        syntax["whitespace"] = FormatThemeColor(config.syntax.whitespace);
        syntax["function"] = FormatThemeColor(config.syntax.function);
        syntax["variable"] = FormatThemeColor(config.syntax.variable);
        syntax["macro"] = FormatThemeColor(config.syntax.macro);
        syntax["builtin"] = FormatThemeColor(config.syntax.builtin);
        syntax["constant"] = FormatThemeColor(config.syntax.constant);
        syntax["punctuation"] = FormatThemeColor(config.syntax.punctuation);
        root["syntax"] = syntax;

        return root.dump(2);
    }
}
