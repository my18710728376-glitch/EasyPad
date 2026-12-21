#include "ThemeSystem.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <windows.h>
#include <nlohmann/json.hpp>

#include "BuiltinThemes.h"

namespace easypad
{
    namespace
    {
        std::filesystem::path AppDataDirectory()
        {
            wchar_t* value = nullptr;
            std::size_t length = 0;
            if (_wdupenv_s(&value, &length, L"APPDATA") == 0 && value != nullptr)
            {
                const std::filesystem::path directory = std::filesystem::path(value) / L"EasyPad";
                std::free(value);
                return directory;
            }
            std::free(value);
            return std::filesystem::temp_directory_path() / L"EasyPad";
        }

        std::string ReadAll(const std::filesystem::path& path)
        {
            std::ifstream stream(path, std::ios::binary);
            std::ostringstream content;
            content << stream.rdbuf();
            return content.str();
        }

        std::string SanitizeId(const std::string& id)
        {
            std::string result;
            for (char ch : id)
            {
                const bool safe = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                    || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.';
                result.push_back(safe ? ch : '-');
            }
            return result.empty() ? "theme" : result;
        }
    }

    const char* ThemeSystem::SoftAccentKey(SoftAccentRole role)
    {
        switch (role)
        {
        case SoftAccentRole::SAGE: return "sage";
        case SoftAccentRole::BLUE: return "blue";
        case SoftAccentRole::SAND: return "sand";
        case SoftAccentRole::ROSE: return "rose";
        default: return "sage";
        }
    }

    void ThemeSystem::Load()
    {
        userDir_ = AppDataDirectory();
        settingsPath_ = userDir_ / L"settings.json";
        std::error_code error;
        std::filesystem::create_directories(userDir_ / L"themes", error);

        RebuildCatalog();
        LoadSettings();

        if (followSystem_)
        {
            activeId_ = SystemDefaultId();
        }
        if (IndexOf(activeId_) < 0)
        {
            activeId_ = themes_.empty() ? "" : themes_.front().id;
        }
    }

    void ThemeSystem::RebuildCatalog()
    {
        themes_.clear();
        for (const std::string& json : BuiltinThemeJson())
        {
            ThemeConfig config;
            std::string error;
            if (ParseThemeConfig(json, config, error))
            {
                themes_.push_back(config);
            }
        }

        std::error_code error;
        const std::filesystem::path themeDir = userDir_ / L"themes";
        if (std::filesystem::exists(themeDir, error))
        {
            for (const auto& entry : std::filesystem::directory_iterator(themeDir, error))
            {
                if (!entry.is_regular_file() || entry.path().extension() != L".json")
                {
                    continue;
                }
                ThemeConfig config;
                std::string parseError;
                if (!ParseThemeConfig(ReadAll(entry.path()), config, parseError))
                {
                    continue;
                }
                const auto existing = std::find_if(themes_.begin(), themes_.end(),
                    [&config](const ThemeConfig& item) { return item.id == config.id; });
                if (existing != themes_.end())
                {
                    *existing = config;
                }
                else
                {
                    themes_.push_back(config);
                }
            }
        }
    }

    void ThemeSystem::LoadSettings()
    {
        activeId_ = kDefaultThemeId;
        followSystem_ = false;
        hasAccent_ = false;
        accent_ = 0;
        for (SoftAccentSetting& setting : softAccents_)
        {
            setting = SoftAccentSetting{};
        }
        highlightSettings_ = syntax::SyntaxHighlightSettings{};
        markdownOptions_ = MarkdownRenderOptions{};

        std::error_code error;
        if (!std::filesystem::exists(settingsPath_, error))
        {
            return;
        }
        try
        {
            const nlohmann::json root = nlohmann::json::parse(ReadAll(settingsPath_));
            if (root.contains("theme") && root["theme"].is_string())
            {
                activeId_ = root["theme"].get<std::string>();
            }
            if (root.contains("followSystem") && root["followSystem"].is_boolean())
            {
                followSystem_ = root["followSystem"].get<bool>();
            }
            if (root.contains("accent") && root["accent"].is_string()
                && !root["accent"].get<std::string>().empty())
            {
                accent_ = ParseThemeColor(root["accent"].get<std::string>(), 0);
                hasAccent_ = accent_ != 0;
            }
            if (root.contains("softAccents") && root["softAccents"].is_object())
            {
                const nlohmann::json& accents = root["softAccents"];
                for (int i = 0; i < static_cast<int>(SoftAccentRole::COUNT); ++i)
                {
                    const char* key = SoftAccentKey(static_cast<SoftAccentRole>(i));
                    if (!accents.contains(key) || !accents[key].is_object())
                    {
                        continue;
                    }
                    const nlohmann::json& entry = accents[key];
                    if (entry.contains("enabled") && entry["enabled"].is_boolean())
                    {
                        softAccents_[i].enabled = entry["enabled"].get<bool>();
                    }
                    if (entry.contains("fill") && entry["fill"].is_string())
                    {
                        softAccents_[i].fill = ParseThemeColor(entry["fill"].get<std::string>(), 0);
                    }
                }
            }
            if (root.contains("wordWrap") && root["wordWrap"].is_boolean())
            {
                highlightSettings_.wrapMode = root["wordWrap"].get<bool>() ? 1 : 0;
            }
            if (root.contains("wrapMode") && root["wrapMode"].is_number_integer())
            {
                highlightSettings_.wrapMode = std::clamp(root["wrapMode"].get<int>(), 0, 2);
            }
            if (root.contains("markdown") && root["markdown"].is_object())
            {
                const nlohmann::json& markdown = root["markdown"];
                const auto readFlag = [&markdown](const char* key, bool fallback)
                {
                    return markdown.contains(key) && markdown[key].is_boolean()
                        ? markdown[key].get<bool>() : fallback;
                };
                markdownOptions_.taskLists = readFlag("taskLists", markdownOptions_.taskLists);
                markdownOptions_.math = readFlag("math", markdownOptions_.math);
                markdownOptions_.images = readFlag("images", markdownOptions_.images);
                markdownOptions_.mermaid = readFlag("mermaid", markdownOptions_.mermaid);
            }
            if (root.contains("customRules") && root["customRules"].is_object())
            {
                const nlohmann::json& rules = root["customRules"];
                for (const TextLanguage language : syntax::CodeLanguages())
                {
                    const std::string id = syntax::LanguageId(language);
                    if (!rules.contains(id) || !rules[id].is_object())
                    {
                        continue;
                    }
                    const nlohmann::json& entry = rules[id];
                    syntax::SyntaxRuleOverrides overrides;
                    const auto readWords = [&entry](const char* key,
                        std::vector<std::string>& out)
                    {
                        if (!entry.contains(key) || !entry[key].is_array())
                        {
                            return;
                        }
                        for (const nlohmann::json& item : entry[key])
                        {
                            if (item.is_string() && !item.get<std::string>().empty())
                            {
                                out.push_back(item.get<std::string>());
                            }
                        }
                    };
                    readWords("keywords", overrides.keywords);
                    readWords("types", overrides.types);
                    readWords("controlFlow", overrides.controlFlow);
                    if (!overrides.keywords.empty() || !overrides.types.empty()
                        || !overrides.controlFlow.empty())
                    {
                        highlightSettings_.rules[id] = overrides;
                    }
                }
            }
            if (root.contains("syntaxColors") && root["syntaxColors"].is_object())
            {
                const nlohmann::json& colors = root["syntaxColors"];
                const auto readColor = [&colors](const char* key) -> uint32_t
                {
                    if (!colors.contains(key) || !colors[key].is_string())
                    {
                        return 0;
                    }
                    return ParseThemeColor(colors[key].get<std::string>(), 0);
                };
                highlightSettings_.colors.keyword = readColor("keyword");
                highlightSettings_.colors.type = readColor("type");
                highlightSettings_.colors.control = readColor("control");
                highlightSettings_.colors.comment = readColor("comment");
                highlightSettings_.colors.string = readColor("string");
                highlightSettings_.colors.number = readColor("number");
            }
            if (root.contains("codeFont") && root["codeFont"].is_string())
            {
                highlightSettings_.codeFont = root["codeFont"].get<std::string>();
            }
            if (root.contains("codeFontSize") && root["codeFontSize"].is_number_integer())
            {
                highlightSettings_.codeFontSize =
                    syntax::ClampCodeFontSize(root["codeFontSize"].get<int>());
            }
            // 代码排版参数（与主题颜色分开存储）：字段缺失或非法时保持默认值。
            if (root.contains("lineNumberFontSize") && root["lineNumberFontSize"].is_number_integer())
            {
                highlightSettings_.lineNumberFontSize =
                    std::clamp(root["lineNumberFontSize"].get<int>(), 9, 32);
            }
            if (root.contains("lineHeightRatio") && root["lineHeightRatio"].is_number())
            {
                float ratio = std::clamp(root["lineHeightRatio"].get<float>(), 1.0f, 2.5f);
                // 旧版本默认值 1.57 迁移为更紧凑的新默认 1.35；显式选择的其他值保持不变。
                if (std::abs(ratio - 1.57f) < 0.001f)
                {
                    ratio = 1.35f;
                }
                highlightSettings_.lineHeightRatio = ratio;
            }
            const auto readBool = [&root](const char* key, bool& out)
            {
                if (root.contains(key) && root[key].is_boolean())
                {
                    out = root[key].get<bool>();
                }
            };
            readBool("showLineNumbers", highlightSettings_.showLineNumbers);
            readBool("indentGuides", highlightSettings_.indentGuides);
            readBool("highlightCurrentLine", highlightSettings_.highlightCurrentLine);
            readBool("insertSpaces", highlightSettings_.insertSpaces);
            readBool("showRuler", highlightSettings_.showRuler);
            if (root.contains("tabSize") && root["tabSize"].is_number_integer())
            {
                highlightSettings_.tabSize = std::clamp(root["tabSize"].get<int>(), 0, 8);
            }
            if (root.contains("rulerColumn") && root["rulerColumn"].is_number_integer())
            {
                highlightSettings_.rulerColumn = std::clamp(root["rulerColumn"].get<int>(), 20, 300);
            }
            if (root.contains("paddingLeft") && root["paddingLeft"].is_number_integer())
            {
                highlightSettings_.paddingLeft = std::clamp(root["paddingLeft"].get<int>(), 0, 48);
            }
            if (root.contains("paddingRight") && root["paddingRight"].is_number_integer())
            {
                highlightSettings_.paddingRight = std::clamp(root["paddingRight"].get<int>(), 0, 48);
            }
        }
        catch (const std::exception&)
        {
            // 配置损坏时回退到默认主题，避免阻止启动
        }
    }

    void ThemeSystem::SaveSettings() const
    {
        try
        {
            std::error_code error;
            std::filesystem::create_directories(userDir_, error);
            nlohmann::ordered_json root;
            root["theme"] = activeId_;
            root["followSystem"] = followSystem_;
            root["accent"] = hasAccent_ ? FormatThemeColor(accent_) : "";
            nlohmann::ordered_json accents = nlohmann::ordered_json::object();
            for (int i = 0; i < static_cast<int>(SoftAccentRole::COUNT); ++i)
            {
                nlohmann::ordered_json entry;
                entry["enabled"] = softAccents_[i].enabled;
                entry["fill"] = softAccents_[i].fill != 0 ? FormatThemeColor(softAccents_[i].fill) : "";
                accents[SoftAccentKey(static_cast<SoftAccentRole>(i))] = entry;
            }
            root["softAccents"] = accents;
            root["wordWrap"] = highlightSettings_.wrapMode != 0;
            root["wrapMode"] = highlightSettings_.wrapMode;
            nlohmann::ordered_json markdown;
            markdown["taskLists"] = markdownOptions_.taskLists;
            markdown["math"] = markdownOptions_.math;
            markdown["images"] = markdownOptions_.images;
            markdown["mermaid"] = markdownOptions_.mermaid;
            root["markdown"] = markdown;
            nlohmann::ordered_json customRules = nlohmann::ordered_json::object();
            for (const TextLanguage language : syntax::CodeLanguages())
            {
                const std::string id = syntax::LanguageId(language);
                const auto found = highlightSettings_.rules.find(id);
                if (found == highlightSettings_.rules.end())
                {
                    continue;
                }
                nlohmann::ordered_json entry;
                entry["keywords"] = found->second.keywords;
                entry["types"] = found->second.types;
                entry["controlFlow"] = found->second.controlFlow;
                customRules[id] = entry;
            }
            root["customRules"] = customRules;
            nlohmann::ordered_json colors;
            const auto colorText = [](uint32_t rgb)
            {
                return rgb != 0 ? FormatThemeColor(rgb) : std::string();
            };
            colors["keyword"] = colorText(highlightSettings_.colors.keyword);
            colors["type"] = colorText(highlightSettings_.colors.type);
            colors["control"] = colorText(highlightSettings_.colors.control);
            colors["comment"] = colorText(highlightSettings_.colors.comment);
            colors["string"] = colorText(highlightSettings_.colors.string);
            colors["number"] = colorText(highlightSettings_.colors.number);
            root["syntaxColors"] = colors;
            root["codeFont"] = highlightSettings_.codeFont;
            root["codeFontSize"] = highlightSettings_.codeFontSize;
            root["lineNumberFontSize"] = highlightSettings_.lineNumberFontSize;
            root["lineHeightRatio"] = highlightSettings_.lineHeightRatio;
            root["showLineNumbers"] = highlightSettings_.showLineNumbers;
            root["indentGuides"] = highlightSettings_.indentGuides;
            root["highlightCurrentLine"] = highlightSettings_.highlightCurrentLine;
            root["insertSpaces"] = highlightSettings_.insertSpaces;
            root["showRuler"] = highlightSettings_.showRuler;
            root["tabSize"] = highlightSettings_.tabSize;
            root["rulerColumn"] = highlightSettings_.rulerColumn;
            root["paddingLeft"] = highlightSettings_.paddingLeft;
            root["paddingRight"] = highlightSettings_.paddingRight;

            // 先写临时文件再整体替换：写入失败或进程中断时不会截断已有配置。
            const std::string content = root.dump(2);
            const std::filesystem::path tempPath = settingsPath_.wstring() + L".tmp";
            {
                std::ofstream stream(tempPath, std::ios::binary | std::ios::trunc);
                if (!stream)
                {
                    return;
                }
                stream.write(content.data(), static_cast<std::streamsize>(content.size()));
                stream.flush();
                if (!stream.good())
                {
                    stream.close();
                    std::filesystem::remove(tempPath, error);
                    return;
                }
            }

            std::filesystem::rename(tempPath, settingsPath_, error);
            if (error)
            {
                // 某些文件系统不支持覆盖式重命名，退回复制并清理临时文件。
                std::error_code copyError;
                std::filesystem::copy_file(tempPath, settingsPath_,
                    std::filesystem::copy_options::overwrite_existing, copyError);
                std::filesystem::remove(tempPath, error);
            }
        }
        catch (const std::exception&)
        {
            // 磁盘不可写或序列化异常时保留上一次成功写入的配置，避免设置丢失。
        }
    }

    int ThemeSystem::IndexOf(const std::string& id) const
    {
        for (int i = 0; i < static_cast<int>(themes_.size()); ++i)
        {
            if (themes_[i].id == id)
            {
                return i;
            }
        }
        return -1;
    }

    const ThemeConfig& ThemeSystem::Active() const
    {
        const int index = IndexOf(activeId_);
        static const ThemeConfig fallback;
        return index >= 0 ? themes_[index] : fallback;
    }

    bool ThemeSystem::SetActiveId(const std::string& id, bool save)
    {
        if (IndexOf(id) < 0)
        {
            return false;
        }
        activeId_ = id;
        if (save)
        {
            SaveSettings();
        }
        return true;
    }

    void ThemeSystem::SetFollowSystem(bool follow, bool save)
    {
        followSystem_ = follow;
        if (follow)
        {
            activeId_ = SystemDefaultId();
        }
        if (save)
        {
            SaveSettings();
        }
    }

    void ThemeSystem::SetAccentOverride(uint32_t rgb, bool save)
    {
        hasAccent_ = true;
        accent_ = rgb & 0x00FFFFFFu;
        if (save)
        {
            SaveSettings();
        }
    }

    void ThemeSystem::ClearAccentOverride(bool save)
    {
        hasAccent_ = false;
        accent_ = 0;
        if (save)
        {
            SaveSettings();
        }
    }

    SoftAccentResolved ThemeSystem::SoftAccent(SoftAccentRole role) const
    {
        const ThemeConfig& theme = Active();
        SoftAccentResolved result;
        switch (role)
        {
        case SoftAccentRole::SAGE:
            result.fill = theme.softSage;
            result.textOnLight = theme.softSageTextOnLight;
            result.textOnDark = theme.softSageTextOnDark;
            break;
        case SoftAccentRole::BLUE:
            result.fill = theme.softBlue;
            result.textOnLight = theme.softBlueTextOnLight;
            result.textOnDark = theme.softBlueTextOnDark;
            break;
        case SoftAccentRole::SAND:
            result.fill = theme.softSand;
            result.textOnLight = theme.softSandTextOnLight;
            result.textOnDark = theme.softSandTextOnDark;
            break;
        case SoftAccentRole::ROSE:
            result.fill = theme.softRose;
            result.textOnLight = theme.softRoseTextOnLight;
            result.textOnDark = theme.softRoseTextOnDark;
            break;
        default:
            break;
        }
        const SoftAccentSetting& setting = softAccents_[static_cast<int>(role)];
        result.enabled = setting.enabled;
        result.overrideFill = setting.fill;
        if (setting.fill != 0)
        {
            result.fill = setting.fill;
            result.textOnLight = DeriveSoftAccentText(setting.fill, false);
            result.textOnDark = DeriveSoftAccentText(setting.fill, true);
        }
        return result;
    }

    void ThemeSystem::SetSoftAccentEnabled(SoftAccentRole role, bool enabled, bool save)
    {
        softAccents_[static_cast<int>(role)].enabled = enabled;
        if (save)
        {
            SaveSettings();
        }
    }

    void ThemeSystem::SetSoftAccentFill(SoftAccentRole role, uint32_t rgb, bool save)
    {
        softAccents_[static_cast<int>(role)].fill = rgb & 0x00FFFFFFu;
        if (save)
        {
            SaveSettings();
        }
    }

    void ThemeSystem::SetWordWrap(bool on, bool save)
    {
        highlightSettings_.wrapMode = on ? 1 : 0;
        if (save)
        {
            SaveSettings();
        }
    }

    void ThemeSystem::SetWrapMode(int mode, bool save)
    {
        highlightSettings_.wrapMode = std::clamp(mode, 0, 2);
        if (save)
        {
            SaveSettings();
        }
    }

    void ThemeSystem::SetMarkdownOptions(const MarkdownRenderOptions& options, bool save)
    {
        markdownOptions_ = options;
        if (save)
        {
            SaveSettings();
        }
    }

    void ThemeSystem::SetHighlightSettings(const syntax::SyntaxHighlightSettings& settings,
        bool save)
    {
        highlightSettings_ = settings;
        highlightSettings_.codeFontSize = syntax::ClampCodeFontSize(settings.codeFontSize);
        highlightSettings_.lineNumberFontSize =
            std::clamp(settings.lineNumberFontSize, 9, 32);
        highlightSettings_.lineHeightRatio =
            std::clamp(settings.lineHeightRatio > 0.0f ? settings.lineHeightRatio : 1.35f,
                1.0f, 2.5f);
        highlightSettings_.tabSize = std::clamp(settings.tabSize, 0, 8);
        highlightSettings_.wrapMode = std::clamp(settings.wrapMode, 0, 2);
        highlightSettings_.rulerColumn = std::clamp(settings.rulerColumn, 20, 300);
        highlightSettings_.paddingLeft = std::clamp(settings.paddingLeft, 0, 48);
        highlightSettings_.paddingRight = std::clamp(settings.paddingRight, 0, 48);
        if (save)
        {
            SaveSettings();
        }
    }

    ThemeConfig ThemeSystem::Resolved() const
    {
        ThemeConfig config = Active();
        if (hasAccent_)
        {
            config.accent = accent_;
            config.caret = accent_;
            config.syntax.link = accent_;
            config.syntax.heading = accent_;
        }

        const auto applySoft = [&config](const SoftAccentSetting& setting,
            uint32_t& fill, uint32_t& textOnLight, uint32_t& textOnDark, bool& enabled)
        {
            if (setting.fill != 0)
            {
                fill = setting.fill;
                textOnLight = DeriveSoftAccentText(fill, false);
                textOnDark = DeriveSoftAccentText(fill, true);
            }
            enabled = setting.enabled;
        };
        applySoft(softAccents_[static_cast<int>(SoftAccentRole::SAGE)],
            config.softSage, config.softSageTextOnLight, config.softSageTextOnDark,
            config.softSageEnabled);
        applySoft(softAccents_[static_cast<int>(SoftAccentRole::BLUE)],
            config.softBlue, config.softBlueTextOnLight, config.softBlueTextOnDark,
            config.softBlueEnabled);
        applySoft(softAccents_[static_cast<int>(SoftAccentRole::SAND)],
            config.softSand, config.softSandTextOnLight, config.softSandTextOnDark,
            config.softSandEnabled);
        applySoft(softAccents_[static_cast<int>(SoftAccentRole::ROSE)],
            config.softRose, config.softRoseTextOnLight, config.softRoseTextOnDark,
            config.softRoseEnabled);

        const syntax::SyntaxColorOverrides& colors = highlightSettings_.colors;
        if (colors.keyword != 0)
        {
            config.syntax.keyword = colors.keyword;
        }
        if (colors.type != 0)
        {
            config.syntax.type = colors.type;
        }
        if (colors.control != 0)
        {
            config.syntax.control = colors.control;
        }
        if (colors.comment != 0)
        {
            config.syntax.comment = colors.comment;
        }
        if (colors.string != 0)
        {
            config.syntax.string = colors.string;
        }
        if (colors.number != 0)
        {
            config.syntax.number = colors.number;
        }
        return config;
    }

    bool ThemeSystem::Import(const std::wstring& path, std::string& importedId, std::string& error)
    {
        error.clear();
        importedId.clear();
        ThemeConfig config;
        if (!ParseThemeConfig(ReadAll(path), config, error))
        {
            return false;
        }
        std::error_code fsError;
        std::filesystem::create_directories(userDir_ / L"themes", fsError);
        const std::filesystem::path target =
            userDir_ / L"themes" / (SanitizeId(config.id) + ".json");
        std::filesystem::copy_file(path, target,
            std::filesystem::copy_options::overwrite_existing, fsError);
        if (fsError)
        {
            error = fsError.message();
            return false;
        }
        RebuildCatalog();
        importedId = config.id;
        return IndexOf(config.id) >= 0;
    }

    bool ThemeSystem::Export(const std::wstring& path, std::string& error) const
    {
        error.clear();
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        if (!stream)
        {
            error = "无法写入目标文件";
            return false;
        }
        stream << SerializeThemeConfig(Resolved());
        if (!stream)
        {
            error = "写入主题文件失败";
            return false;
        }
        return true;
    }

    bool ThemeSystem::SystemPrefersDark()
    {
        DWORD light = 1;
        DWORD size = sizeof(light);
        const LONG status = RegGetValueW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
        return status == ERROR_SUCCESS && light == 0;
    }

    std::string ThemeSystem::SystemDefaultId() const
    {
        // 跟随系统时：深色用 Midnight，浅色用 Paper。
        const std::string preferred = SystemPrefersDark() ? "midnight" : "paper";
        if (IndexOf(preferred) >= 0)
        {
            return preferred;
        }
        for (const ThemeConfig& theme : themes_)
        {
            if (theme.dark == SystemPrefersDark())
            {
                return theme.id;
            }
        }
        return themes_.empty() ? "" : themes_.front().id;
    }
}
