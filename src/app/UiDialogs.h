#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ZufyUIWidgets.h"
#include "ZufyUIWindowTool.h"
#include "UiTheme.h"
#include "core/MarkdownInsertService.h"

namespace easypad
{
    /** @brief 主题中心中的一款主题预览。 */
    struct ThemeCenterItem
    {
        std::wstring name;
        bool dark = false;
        UiPalette palette;
    };

    struct ThemeCenterHost
    {
        std::vector<ThemeCenterItem> items;
        int selected = 0;
        bool followSystem = false;
        uint32_t accent = 0;
        std::function<void(int)> onPreview;
        std::function<void(bool)> onFollowSystem;
        std::function<void(uint32_t)> onAccent;
        std::function<void()> onImport;
        std::function<void()> onExport;
        std::function<void()> onCommit;
        std::function<void()> onCancel;
    };

    struct ThemeLicenseEntry
    {
        std::wstring name;
        std::wstring author;
        std::wstring license;
        std::wstring url;
    };

    /** @brief 退出确认对话框的三种选择。 */
    enum class ExitChoice
    {
        CANCEL,
        DISCARD,
        SAVE
    };

    /** @brief 查找/替换选项。 */
    struct SearchOptions
    {
        bool matchCase = false;
        bool newlineMode = false;
        bool global = false;   /**< 在所有打开的标签中搜索。 */
    };

    /** @brief 查找替换对话框的宿主回调，由 App 提供具体实现。 */
    struct SearchHost
    {
        std::function<int(const std::wstring& query, const SearchOptions& options)> findNext;
        std::function<int(const std::wstring& query, const SearchOptions& options)> countAll;
        std::function<int(const std::wstring& query, const std::wstring& replacement,
            const SearchOptions& options)> replaceCurrent;
        std::function<int(const std::wstring& query, const std::wstring& replacement,
            const SearchOptions& options)> replaceAll;
    };

    /** @brief 关于 EasyPad 对话框。 */
    void ShowAboutDialog(ZufyUI::Window& owner,
        const std::vector<ThemeLicenseEntry>& licenses);

    /** @brief 快捷键说明对话框（分类标签 + 键帽）。 */
    void ShowShortcutsDialog(ZufyUI::Window& owner);

    /** @brief 查找与替换对话框。 */
    void ShowFindReplaceDialog(ZufyUI::Window& owner, SearchHost host);

    /** @brief 主题预览中心。 */
    void ShowThemeCenterDialog(ZufyUI::Window& owner, ThemeCenterHost host);

    /** @brief 第三方主题开源许可列表。 */
    void ShowThemeLicensesDialog(ZufyUI::Window& owner,
        const std::vector<ThemeLicenseEntry>& entries);

    /** @brief 标签页重命名对话框；返回空字符串表示取消。 */
    std::wstring ShowRenameTabDialog(ZufyUI::Window& owner, const std::wstring& currentName);

    /** @brief 格式化失败对话框，展示错误行列与详细信息。 */
    void ShowFormatErrorDialog(ZufyUI::Window& owner, int line, int column,
        const std::wstring& message, const std::wstring& languageName);

    /** @brief 插入表格对话框的宿主回调。 */
    struct TableInsertHost
    {
        int rows = 3;
        int columns = 3;
        /** @param preset 0 = 默认，1 = 居中，2 = 右对齐。 */
        std::function<void(int rows, int columns, int preset)> onInsert;
    };

    /**
     * @brief 可视化表格插入对话框：行数、列数、预设样式与实时预览。
     */
    void ShowInsertTableDialog(ZufyUI::Window& owner, TableInsertHost host);

    /** @brief 插入代码块对话框的宿主回调。 */
    struct CodeBlockInsertHost
    {
        std::function<void(const std::string& fence, CodeIndentStyle style)> onInsert;
    };

    /**
     * @brief 代码块插入对话框：语言、缩进风格。
     */
    void ShowInsertCodeBlockDialog(ZufyUI::Window& owner, CodeBlockInsertHost host);

    /** @brief 退出确认对话框，选择是否保存未保存的修改。 */
    ExitChoice ShowExitDialog(ZufyUI::Window& owner);
}
