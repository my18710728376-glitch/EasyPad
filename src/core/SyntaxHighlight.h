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

    /** @brief 持久化到 settings.json 的代码高亮用户偏好。 */
    struct SyntaxHighlightSettings
    {
        std::map<std::string, SyntaxRuleOverrides> rules;
        SyntaxColorOverrides colors;
        std::string codeFont;
        int codeFontSize = 12;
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
    /** @brief 每级缩进使用的空格数：代码 4，JSON / YAML / Markdown / 纯文本 2。 */
    int IndentWidth(TextLanguage language);
}
