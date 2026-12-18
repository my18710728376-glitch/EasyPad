#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace easypad
{
    /** @brief 编辑器支持的文档语言。 */
    enum class TextLanguage
    {
        PLAIN_TEXT,
        MARKDOWN,
        JSON,
        YAML,
        CPP,
        PYTHON,
        JAVA,
        JAVASCRIPT,
        C,
        CSHARP,
        TYPESCRIPT,
        RUBY,
        PERL,
        PHP,
        GO,
        RUST,
        SWIFT,
        KOTLIN,
        OBJECTIVE_C,
        PASCAL_LANG,
        D,
        VB,
        VBSCRIPT,
        ASP,
        JSP,
        HTML,
        CSS,
        SCSS,
        XML,
        JSON5,
        BATCH,
        POWERSHELL,
        SHELL,
        AUTOIT,
        NSIS,
        INI,
        PROPERTIES,
        MAKEFILE,
        CMAKE,
        SQL,
        MSSQL
    };

    /** @brief 文档保存时使用的编码。 */
    enum class TextEncoding
    {
        UTF8,
        UTF8_BOM,
        UTF16_LE,
        UTF16_BE
    };

    /** @brief 文档换行符风格。 */
    enum class EolStyle
    {
        LF,
        CRLF
    };

    /** @brief 校验问题的严重级别。 */
    enum class IssueSeverity
    {
        ERROR_LEVEL,
        WARNING_LEVEL
    };

    /** @brief 以 1 为起点的行列位置。 */
    struct TextPosition
    {
        int line = 1;
        int column = 1;
    };

    /**
     * @brief 一条文本校验问题。
     * @note from/to 为 UTF-8 字节偏移，[from, to) 为高亮范围，可直接用于 Scintilla。
     */
    struct TextIssue
    {
        std::size_t from = 0;
        std::size_t to = 0;
        TextPosition start;
        TextPosition end;
        std::string message;
        IssueSeverity severity = IssueSeverity::ERROR_LEVEL;
    };

    /** @brief 校验结果。 */
    struct ValidationResult
    {
        std::vector<TextIssue> issues;

        /** @brief 是否存在错误级别的问题。 */
        bool hasErrors() const
        {
            for (const TextIssue& issue : issues)
            {
                if (issue.severity == IssueSeverity::ERROR_LEVEL)
                {
                    return true;
                }
            }
            return false;
        }
    };

    /** @brief 格式化结果。失败时 text 保持原内容不变。 */
    struct FormatResult
    {
        bool ok = false;
        std::string text;
        std::vector<TextIssue> issues;
    };
}
