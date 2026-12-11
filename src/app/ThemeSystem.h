#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "core/ThemeConfig.h"

namespace easypad
{
    /** @brief 主题仓库：加载内置 / 用户主题，持久化选择与强调色。 */
    class ThemeSystem
    {
    public:
        void Load();

        const std::vector<ThemeConfig>& Themes() const { return themes_; }
        int IndexOf(const std::string& id) const;
        const ThemeConfig& Active() const;
        std::string ActiveId() const { return activeId_; }
        bool SetActiveId(const std::string& id, bool save);

        bool FollowSystem() const { return followSystem_; }
        void SetFollowSystem(bool follow, bool save);

        bool HasAccentOverride() const { return hasAccent_; }
        uint32_t AccentOverride() const { return accent_; }
        void SetAccentOverride(uint32_t rgb, bool save);
        void ClearAccentOverride(bool save);

        /** @brief 编辑器自动换行偏好（全局设置，随 settings.json 持久化）。 */
        bool WordWrap() const { return wordWrap_; }
        void SetWordWrap(bool on, bool save);

        /** @brief 应用强调色覆盖后的最终配置。 */
        ThemeConfig Resolved() const;

        bool Import(const std::wstring& path, std::string& importedId, std::string& error);
        bool Export(const std::wstring& path, std::string& error) const;
        void Persist() const { SaveSettings(); }

        static bool SystemPrefersDark();
        std::string SystemDefaultId() const;
        std::filesystem::path UserDirectory() const { return userDir_; }

    private:
        void RebuildCatalog();
        void LoadSettings();
        void SaveSettings() const;

        std::vector<ThemeConfig> themes_;
        std::string activeId_;
        bool followSystem_ = false;
        bool hasAccent_ = false;
        uint32_t accent_ = 0;
        bool wordWrap_ = false;
        std::filesystem::path userDir_;
        std::filesystem::path settingsPath_;
    };
}
