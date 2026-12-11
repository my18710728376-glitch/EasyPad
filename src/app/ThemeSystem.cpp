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
        wordWrap_ = false;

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
            if (root.contains("wordWrap") && root["wordWrap"].is_boolean())
            {
                wordWrap_ = root["wordWrap"].get<bool>();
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
            root["wordWrap"] = wordWrap_;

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

    void ThemeSystem::SetWordWrap(bool on, bool save)
    {
        wordWrap_ = on;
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
        // 跟随系统时：深色用深色主题，浅色回落到默认的 forest。
        const std::string preferred = SystemPrefersDark() ? "tokyo-night" : kDefaultThemeId;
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
