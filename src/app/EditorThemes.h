#pragma once

#include <vector>

namespace easypad
{
    /** @brief 内置编辑器主题标识。 */
    enum class EditorThemeId
    {
        LIGHT = 0,
        DARK,
        SOLARIZED_LIGHT,
        SOLARIZED_DARK,
        ONE_DARK,
        MONOKAI
    };

    /** @brief Scintilla 语法高亮与编辑区配色。 */
    struct EditorPalette
    {
        bool isDark = false;
        int background = 0;
        int foreground = 0;
        int gutterBackground = 0;
        int gutterForeground = 0;
        int caret = 0;
        int currentLine = 0;
        int selection = 0;
        int comment = 0;
        int keyword = 0;
        int type = 0;
        int control = 0;
        int property = 0;
        int string = 0;
        int number = 0;
        int op = 0;
        int error = 0;
        int link = 0;
        int heading = 0;
        int code = 0;
        int marker = 0;
        int whitespace = 0;
        // 主题 Token 扩展：代码语义色与完整语法角色；0 表示旧主题未提供，由使用处回退。
        int gutterActive = 0;
        int indentGuide = 0;
        int ruler = 0;
        int codeBorder = 0;
        int scrollbar = 0;
        int function = 0;
        int variable = 0;
        int macro = 0;
        int builtin = 0;
        int constant = 0;
        int punctuation = 0;
        int warning = 0;
        int success = 0;
        int info = 0;
    };

    /** @brief 获取指定主题的编辑器配色。 */
    const EditorPalette& GetEditorPalette(EditorThemeId id);

    /** @brief 获取主题显示名称（用于菜单）。 */
    const wchar_t* GetEditorThemeName(EditorThemeId id);

    /** @brief 获取全部内置主题（按菜单展示顺序）。 */
    const std::vector<EditorThemeId>& GetEditorThemeIds();
}
