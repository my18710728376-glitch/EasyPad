#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "core/MarkdownPreview.h"
#include "core/SyntaxHighlight.h"
#include "core/ThemeConfig.h"

namespace easypad
{
    /** @brief 柔色强调色的最终取值：填充色 + 明暗背景文字色。 */
    struct SoftAccentResolved
    {
        uint32_t fill = 0;
        uint32_t textOnLight = 0;
        uint32_t textOnDark = 0;
        bool enabled = true;
        uint32_t overrideFill = 0;   /**< 非 0 表示用户自定义过填充色。 */
    };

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

        /** @brief 柔色强调色的当前取值（主题默认或用户自定义）。 */
        SoftAccentResolved SoftAccent(SoftAccentRole role) const;
        void SetSoftAccentEnabled(SoftAccentRole role, bool enabled, bool save);
        /** @brief 设置柔色填充色；rgb 为 0 时恢复主题默认。 */
        void SetSoftAccentFill(SoftAccentRole role, uint32_t rgb, bool save);

        /** @brief 编辑器自动换行偏好（全局设置，随 settings.json 持久化）。 */
        bool WordWrap() const { return highlightSettings_.wrapMode != 0; }
        void SetWordWrap(bool on, bool save);
        /** @brief 自动换行模式：0 不换行 / 1 视口换行 / 2 参考列宽换行。 */
        int WrapMode() const { return highlightSettings_.wrapMode; }
        void SetWrapMode(int mode, bool save);

        /** @brief 代码高亮用户偏好：自定义规则、语法色覆盖与代码字体。 */
        const syntax::SyntaxHighlightSettings& HighlightSettings() const
        {
            return highlightSettings_;
        }
        void SetHighlightSettings(const syntax::SyntaxHighlightSettings& settings, bool save);

        /** @brief Markdown 扩展渲染开关（任务列表 / 数学公式 / 图片 / Mermaid）。 */
        const MarkdownRenderOptions& MarkdownOptions() const { return markdownOptions_; }
        void SetMarkdownOptions(const MarkdownRenderOptions& options, bool save);

        /** @brief 应用强调色覆盖后的最终配置。 */
        ThemeConfig Resolved() const;

        bool Import(const std::wstring& path, std::string& importedId, std::string& error);
        bool Export(const std::wstring& path, std::string& error) const;
        void Persist() const { SaveSettings(); }

        static bool SystemPrefersDark();
        std::string SystemDefaultId() const;
        std::filesystem::path UserDirectory() const { return userDir_; }

    private:
        struct SoftAccentSetting
        {
            bool enabled = true;
            uint32_t fill = 0;   /**< 0 表示跟随主题默认填充色。 */
        };

        static const char* SoftAccentKey(SoftAccentRole role);
        void RebuildCatalog();
        void LoadSettings();
        void SaveSettings() const;

        std::vector<ThemeConfig> themes_;
        std::string activeId_;
        bool followSystem_ = false;
        bool hasAccent_ = false;
        uint32_t accent_ = 0;
        SoftAccentSetting softAccents_[static_cast<int>(SoftAccentRole::COUNT)];
        syntax::SyntaxHighlightSettings highlightSettings_;
        MarkdownRenderOptions markdownOptions_;
        std::filesystem::path userDir_;
        std::filesystem::path settingsPath_;
    };
}
