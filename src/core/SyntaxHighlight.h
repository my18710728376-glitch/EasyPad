#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "TextTypes.h"

namespace easypad::syntax
{
    /** @brief 用户对某门语言追加的自定义词表；与内置词表合并后使用。 */
    struct SyntaxRuleOverrides
    {
        std::vector<std::string> keywords;
        std::vector<std::string> types;
        std::vector<std::string> controlFlow;
    };

    /** @brief 语法配色覆盖；0 表示跟随当前主题。 */
    struct SyntaxColorOverrides
    {
        uint32_t keyword = 0;
        uint32_t type = 0;
        uint32_t control = 0;
        uint32_t comment = 0;
        uint32_t string = 0;
        uint32_t number = 0;
    };

    /** @brief 自动换行模式：不换行 / 视口换行 / 参考列宽换行。 */
    enum class WrapMode
    {
        NONE = 0,
        VIEWPORT = 1,
        BOUNDED = 2
    };

    /** @brief 持久化到 settings.json 的代码高亮与代码展示用户偏好。 */
    struct SyntaxHighlightSettings
    {
        std::map<std::string, SyntaxRuleOverrides> rules;
        SyntaxColorOverrides colors;
        std::string codeFont;
        int codeFontSize = 14;
        // 以下为代码排版参数（Editor Configuration）：只影响展示，与颜色主题互不影响。
        int lineNumberFontSize = 12;      /**< 行号字号（px），0 表示按正文字号自动推导。 */
        float lineHeightRatio = 1.35f;    /**< 行高 / 字号 比例（默认紧凑），0 表示使用字体自然行高。 */
        bool showLineNumbers = true;
        bool indentGuides = true;
        bool highlightCurrentLine = true;
        int tabSize = 0;                  /**< Tab 显示宽度；0 表示跟随语言默认规则。 */
        bool insertSpaces = true;         /**< 按 Tab 插入空格；Go 等语言仍按 gofmt 使用 Tab。 */
        int wrapMode = static_cast<int>(WrapMode::NONE);
        int preferredLineWidth = 100;     /**< 列宽换行使用的参考列宽（列数）。 */
        int rulerColumn = 100;            /**< 参考列线所在列。 */
        bool showRuler = false;
        int paddingLeft = 8;
        int paddingRight = 16;
    };

    /** @brief 最终交给词法器的三组关键字。 */
    struct SyntaxRuleSet
    {
        std::vector<std::string> keywords;
        std::vector<std::string> types;
        std::vector<std::string> controlFlow;
    };

    /** @brief 一门语言的文件名识别、显示信息与 Lexilla 词法器。 */
    struct LanguageDefinition
    {
        TextLanguage language;
        const char* id;
        const char* displayName;
        const char* defaultExtension;
        const char* lexer;
        std::vector<const char*> extensions;
        std::vector<const char*> fileNames;
    };

    const std::vector<LanguageDefinition>& Languages();
    const LanguageDefinition* FindLanguage(TextLanguage language);
    bool IsCodeLanguage(TextLanguage language);
    std::vector<TextLanguage> CodeLanguages();
    const char* LanguageId(TextLanguage language);
    std::optional<TextLanguage> ParseLanguageId(const std::string& id);

    SyntaxRuleSet BuiltinRules(TextLanguage language);
    SyntaxRuleSet MergeRules(TextLanguage language, const SyntaxRuleOverrides& overrides);

    /** @brief 把用户输入按空白、逗号、分号拆分为去重后的关键字列表。 */
    std::vector<std::string> SplitKeywordInput(const std::string& text);
    std::string JoinKeywordList(const std::vector<std::string>& words);
    std::string JoinWordList(const std::vector<std::string>& words);
    int ClampCodeFontSize(int size);
    /** @brief 该语言默认缩进是否使用 Tab（Go 遵循 gofmt）。 */
    bool UseTabs(TextLanguage language);
    /** @brief 每级缩进宽度：JS/TS/JSON/HTML/CSS 等 2，其余代码 4，纯文本 2。 */
    int IndentWidth(TextLanguage language);
}
