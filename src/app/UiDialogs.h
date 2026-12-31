#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ZufyUIWidgets.h"
#include "ZufyUIWindowTool.h"
#include "UiTheme.h"
#include "core/MarkdownInsertService.h"
#include "core/PrintLayout.h"
#include "core/SyntaxHighlight.h"
#include "core/ThemeConfig.h"

namespace easypad
{
    /** @brief 主题中心中的一款主题预览。 */
    struct ThemeCenterItem
    {
        std::wstring name;
        bool dark = false;
        UiPalette palette;
    };

    /** @brief 主题中心中的柔色强调色选项；顺序按视觉舒适度排列。 */
    struct ThemeCenterSoftAccent
    {
        SoftAccentSlot slot = SoftAccentSlot::SAGE;
        std::wstring name;
        std::wstring scenario;
        bool enabled = true;
        uint32_t fill = 0;
        uint32_t textOnLight = 0;
        uint32_t textOnDark = 0;
    };

    struct ThemeCenterHost
    {
        std::vector<ThemeCenterItem> items;
        std::vector<ThemeCenterSoftAccent> softAccents;
        int selected = 0;
        bool followSystem = false;
        uint32_t accent = 0;
        std::function<void(int)> onPreview;
        std::function<void(bool)> onFollowSystem;
        std::function<void(uint32_t)> onAccent;
        std::function<void(int, bool)> onSoftAccentToggle;
        std::function<void(int, uint32_t)> onSoftAccentColor;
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
        bool operator==(const SearchOptions&) const = default;
        bool matchCase = false;
        bool wholeWord = false;   /**< 全字匹配：不命中更长的单词组合。 */
        bool newlineMode = false;
        bool useRegex = false;    /**< 正则表达式模式（ECMAScript）。 */
        bool global = false;      /**< 在全部已打开文件中搜索。 */
    };

    /** @brief 一次查找跳转的结果。 */
    struct SearchHit
    {
        int current = 0;
        int total = 0;
        std::wstring location;   /**< 命中的文件名称，用于状态提示。 */
    };

    /** @brief 查找/替换对话框的宿主回调，两个选项卡共用后端能力。 */
    struct FindReplaceHost
    {
        std::wstring initialQuery;
        std::wstring initialReplacement;
        SearchOptions initialOptions;
        std::function<SearchHit(const std::wstring&, const SearchOptions&, bool advance)> search;
        /** @brief 全局查找：把结果写入主界面底部结果面板，返回命中数量。 */
        std::function<int(const std::wstring& query, const SearchOptions& options)> showGlobalResults;
        /** @brief 关键字变化时静默刷新已显示的全局结果面板（面板隐藏时忽略）。 */
        std::function<void(const std::wstring& query, const SearchOptions& options)> refreshGlobalResults;
        std::function<int(const std::wstring& query, const std::wstring& replacement,
            const SearchOptions& options)> replaceCurrent;
        std::function<int(const std::wstring& query, const std::wstring& replacement,
            const SearchOptions& options)> replaceAll;
    };

    /** @brief 主窗口切换文件或从结果列表定位后，同步已打开的查找窗口。 */
    bool RefreshFindDialog();

    /** @brief 关于 EasyPad 对话框。 */
    void ShowAboutDialog(ZufyUI::Window& owner,
        const std::vector<ThemeLicenseEntry>& licenses);

    /** @brief 快捷键说明对话框（分类标签 + 键帽）。 */
    void ShowShortcutsDialog(ZufyUI::Window& owner);

    /**
     * @brief 选项卡式查找/替换对话框。
     * @param startOnReplace true 时默认激活「替换」选项卡（Ctrl+H 入口）。
     */
    void ShowFindReplaceDialog(ZufyUI::Window& owner, FindReplaceHost host,
        bool startOnReplace = false);

    /** @brief 主题预览中心。 */
    void ShowThemeCenterDialog(ZufyUI::Window& owner, ThemeCenterHost host);

    /** @brief 第三方主题开源许可列表。 */
    void ShowThemeLicensesDialog(ZufyUI::Window& owner,
        const std::vector<ThemeLicenseEntry>& entries);

    /** @brief 标签页重命名对话框；返回空字符串表示取消。 */
    std::wstring ShowRenameTabDialog(ZufyUI::Window& owner, const std::wstring& currentName);

    /** @brief 标签页颜色选择对话框；返回 0xFFRRGGBB，0 表示取消。 */
    uint32_t ShowTabColorDialog(ZufyUI::Window& owner, uint32_t currentColor);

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

    /** @brief 数学公式 / Mermaid 编辑器支持的 Markdown 对象类型。 */
    enum class MarkdownObjectKind
    {
        MATH_INLINE,
        MATH_DISPLAY,
        MERMAID
    };

    /** @brief 公式 / Mermaid 实时编辑器宿主回调，source 为 UTF-8 源码。 */
    struct MarkdownObjectEditorHost
    {
        MarkdownObjectKind kind = MarkdownObjectKind::MATH_DISPLAY;
        std::wstring title;
        std::string source;
        bool inserting = true;
        std::function<void(const std::string& source)> onApply;
    };

    /**
     * @brief 统一的对象编辑对话框：源码编辑、实时预览、语法校验与错误提示。
     */
    void ShowMarkdownObjectEditorDialog(ZufyUI::Window& owner, MarkdownObjectEditorHost host);

    /** @brief 打印设置对话框的输入与输出。 */
    struct PrintSettingsHost
    {
        PrintPageSettings settings;      /**< 输入初始设置（推荐默认），输出用户修改后的设置。 */
        std::wstring documentTitle;      /**< 文档名，用作页眉留空时的占位提示。 */
        bool hasSelection = false;       /**< 编辑器当前是否存在选区。 */
        bool selectionOnly = false;      /**< 输出：是否仅打印选区。 */
        bool accepted = false;           /**< 输出：是否点击确定。 */
    };

    /**
     * @brief 打印设置对话框：打印范围（整篇 / 选区）、纸张、边距、页眉页脚与页码。
     */
    void ShowPrintSettingsDialog(ZufyUI::Window& owner, PrintSettingsHost& host);

    /** @brief 代码高亮设置对话框的输入与输出。 */
    struct CodeHighlightDialogState
    {
        syntax::SyntaxHighlightSettings settings;
        ThemeSyntaxColors themeColors;
        std::string selectedLanguage = "cpp";
    };

    /**
     * @brief 代码高亮设置：语言词表、语法配色与代码字体；确定时写回 state 并返回 true。
     */
    bool ShowCodeHighlightSettingsDialog(ZufyUI::Window& owner, CodeHighlightDialogState& state);

    /** @brief 退出确认对话框中的未保存文件条目。 */
    struct UnsavedFileEntry
    {
        std::wstring name;   /**< 文件名（含后缀名）。 */
        std::wstring path;   /**< 完整路径；未保存过的新文档为空。 */
    };

    /** @brief 退出确认对话框，逐项列出未保存文件的文件名（含后缀名）与完整路径，选择是否保存修改。 */
    ExitChoice ShowExitDialog(ZufyUI::Window& owner, const std::vector<UnsavedFileEntry>& unsavedFiles);

    /** @brief 批量关闭标签确认对话框，逐项列出会被关闭的未保存文件，选择是否保存修改。 */
    ExitChoice ShowCloseTabsDialog(ZufyUI::Window& owner, const std::vector<UnsavedFileEntry>& unsavedFiles);

    /** @brief 命令面板条目（来源：ExtensionRegistry::Commands()）。 */
    struct CommandPaletteEntry
    {
        std::string id;
        std::wstring title;
        std::wstring category;
        std::wstring shortcut;
    };

    /**
     * @brief 命令面板：支持按标题/分类/命令 id 过滤，点击或 Enter 执行首项，Esc 取消。
     * @details 对话框关闭后通过 onExecute 回调返回选中的命令 id。
     */
    void ShowCommandPaletteDialog(ZufyUI::Window& owner,
        const std::vector<CommandPaletteEntry>& entries,
        const std::function<void(const std::string&)>& onExecute,
        const std::wstring& title = L"命令面板", const std::wstring& hint = L"搜索命令、分类或命令 ID");
}
