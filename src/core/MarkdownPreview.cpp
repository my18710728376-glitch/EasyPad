#include "MarkdownPreview.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <md4c.h>

#include "MathFormula.h"
#include "MarkdownObjectRanges.h"
#include "TextUtils.h"

namespace easypad
{
    namespace
    {
        enum class InlineKind
        {
            STRONG,
            EMPHASIS,
            CODE,
            LINK,
            STRIKETHROUGH,
            MATH
        };

        /** @brief 当前打开的链接目标（支持 MD_SPAN_A 的属性保存）。 */
        struct LinkContext
        {
            std::wstring url;
            std::wstring title;
        };

        /** @brief 代码块的语法家族，用于选择注释/字符串规则与关键字表。 */
        enum class CodeFamily
        {
            NONE,
            C_LIKE,
            CSHARP,
            JAVA,
            JAVASCRIPT,
            GO,
            RUST,
            PYTHON,
            SQL,
            BASH,
            JSON,
            YAML,
            HTML,
            CSS
        };

        enum class CodeTokenKind
        {
            NORMAL,
            KEYWORD,
            STRING,
            COMMENT,
            NUMBER,
            PROPERTY
        };

        struct CodeToken
        {
            std::wstring text;
            CodeTokenKind kind = CodeTokenKind::NORMAL;
        };

        /** @brief 表格单元格：保留内联内容、对齐方式与合并跨度。 */
        struct TableCell
        {
            std::vector<PreviewRun> runs;
            MD_ALIGN align = MD_ALIGN_DEFAULT;
            int hspan = 1;
            int vspan = 1;
        };

        struct TableRow
        {
            std::vector<TableCell> cells;
            bool header = false;
        };

        /** @brief 表格排版精度：1 格 = 1 个半角字符宽，内部以 1/5 格为单位。 */
        constexpr int kTableCellUnits = 5;
        /** @brief 单元格左右各 2 格内边距，换算成内部单位。 */
        constexpr int kTableCellPad = 2 * kTableCellUnits;

        /**
         * @brief 表格文本占用的排版宽度（单位 1/5 格；CJK/全角约 1.8 格，其余 1 格）。
         * @details 等宽字体下 1 格就是 1 个半角字符宽，用 1/5 格描述 CJK 才不会让
         *          中文行的格宽与英文行相差半个字符，从而保证各行网格线基本重合。
         */
        std::size_t displayWidth(const std::wstring& text)
        {
            std::size_t width = 0;
            for (wchar_t ch : text)
            {
                if (ch == L'\t')
                {
                    width += 4 * kTableCellUnits;
                    continue;
                }
                const std::uint32_t code = static_cast<std::uint32_t>(ch);
                const bool wide = (code >= 0x1100 && code <= 0x115F)
                    || (code >= 0x2E80 && code <= 0xA4CF)
                    || (code >= 0xAC00 && code <= 0xD7A3)
                    || (code >= 0xF900 && code <= 0xFAFF)
                    || (code >= 0xFE30 && code <= 0xFE4F)
                    || (code >= 0xFF00 && code <= 0xFF60)
                    || (code >= 0xFFE0 && code <= 0xFFE6);
                // 中文/全角按 2 格计算：与等宽字体中实际占位一致，
                // 否则每行中文数量不同会累积零点几格的误差，导致列边界逐行错开。
                width += wide ? 2 * kTableCellUnits : kTableCellUnits;
            }
            return width;
        }

        std::string asciiLower(std::string value)
        {
            for (char& ch : value)
            {
                if (ch >= 'A' && ch <= 'Z')
                {
                    ch = static_cast<char>(ch - 'A' + 'a');
                }
            }
            return value;
        }

        char asciiLowerChar(char ch)
        {
            return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
        }

        /** @brief 大小写不敏感地查找 ASCII 标签名，并要求其后不是字母，避免误命中 <detailsX>。 */
        std::size_t findAsciiTag(const std::string& text, std::string_view tag, std::size_t from)
        {
            for (std::size_t pos = from; pos + tag.size() <= text.size(); ++pos)
            {
                if (asciiLowerChar(text[pos]) != tag[0])
                {
                    continue;
                }
                bool match = true;
                for (std::size_t i = 1; i < tag.size(); ++i)
                {
                    if (asciiLowerChar(text[pos + i]) != tag[i])
                    {
                        match = false;
                        break;
                    }
                }
                if (!match)
                {
                    continue;
                }
                const char after = pos + tag.size() < text.size() ? text[pos + tag.size()] : '\0';
                const bool boundary = after == '\0' || after == '>' || after == ' '
                    || after == '\t' || after == '\r' || after == '\n';
                if (boundary)
                {
                    return pos;
                }
            }
            return std::string::npos;
        }

        /** @brief 查找当前标签的 '>'；找不到返回输入末尾。 */
        std::size_t tagEndAfter(const std::string& text, std::size_t tagBegin)
        {
            const std::size_t gt = text.find('>', tagBegin);
            return gt == std::string::npos ? text.size() : gt + 1;
        }

        struct DetailsBlock
        {
            std::size_t openOffset = std::string::npos;
            std::size_t summaryEnd = std::string::npos;
            std::size_t closeTagStart = std::string::npos;
        };

        struct DetailsScan
        {
            std::vector<DetailsBlock> blocks;
            /** @brief 每个 <summary> 标签所属的 <details> 标签字节偏移（按出现顺序）。 */
            std::vector<std::size_t> summaryToDetails;
        };

        DetailsScan scanDetailsTags(const std::string& markdown)
        {
            DetailsScan scan;
            std::vector<DetailsBlock> stack;
            std::size_t pos = 0;
            while (pos < markdown.size())
            {
                const std::size_t open = findAsciiTag(markdown, "<details", pos);
                const std::size_t close = findAsciiTag(markdown, "</details", pos);
                const std::size_t summary = findAsciiTag(markdown, "<summary", pos);
                const std::size_t summaryClose = findAsciiTag(markdown, "</summary", pos);
                const std::size_t at = std::min({ open, close, summary, summaryClose });
                if (at == std::string::npos)
                {
                    break;
                }
                if (at == open)
                {
                    DetailsBlock block;
                    block.openOffset = open;
                    block.summaryEnd = tagEndAfter(markdown, open);
                    stack.push_back(block);
                    pos = block.summaryEnd;
                }
                else if (at == summary)
                {
                    scan.summaryToDetails.push_back(
                        stack.empty() ? std::string::npos : stack.back().openOffset);
                    pos = tagEndAfter(markdown, at);
                }
                else if (at == summaryClose)
                {
                    if (!stack.empty())
                    {
                        stack.back().summaryEnd = tagEndAfter(markdown, at);
                    }
                    pos = tagEndAfter(markdown, at);
                }
                else
                {
                    if (!stack.empty())
                    {
                        DetailsBlock block = stack.back();
                        block.closeTagStart = at;
                        scan.blocks.push_back(block);
                        stack.pop_back();
                    }
                    pos = tagEndAfter(markdown, at);
                }
            }
            while (!stack.empty())
            {
                DetailsBlock block = stack.back();
                block.closeTagStart = markdown.size();
                scan.blocks.push_back(block);
                stack.pop_back();
            }
            return scan;
        }

        CodeFamily familyFromLanguage(const std::string& language)
        {
            std::string lang = asciiLower(language);
            // 围栏信息串可能附带标题/属性（如 ```cpp title="x"），只取首个标识符
            const std::size_t separator = lang.find_first_of(" \t{,");
            if (separator != std::string::npos)
            {
                lang.resize(separator);
            }
            if (lang == "c" || lang == "cpp" || lang == "c++" || lang == "cc" || lang == "h"
                || lang == "hpp" || lang == "objective-c" || lang == "objc")
            {
                return CodeFamily::C_LIKE;
            }
            if (lang == "csharp" || lang == "cs" || lang == "c#")
            {
                return CodeFamily::CSHARP;
            }
            if (lang == "java" || lang == "kotlin" || lang == "kt")
            {
                return CodeFamily::JAVA;
            }
            if (lang == "javascript" || lang == "js" || lang == "typescript" || lang == "ts"
                || lang == "jsx" || lang == "tsx")
            {
                return CodeFamily::JAVASCRIPT;
            }
            if (lang == "go" || lang == "golang")
            {
                return CodeFamily::GO;
            }
            if (lang == "rust" || lang == "rs")
            {
                return CodeFamily::RUST;
            }
            if (lang == "python" || lang == "py")
            {
                return CodeFamily::PYTHON;
            }
            if (lang == "sql" || lang == "mysql" || lang == "postgresql" || lang == "sqlite")
            {
                return CodeFamily::SQL;
            }
            if (lang == "bash" || lang == "sh" || lang == "shell" || lang == "powershell"
                || lang == "ps1")
            {
                return CodeFamily::BASH;
            }
            if (lang == "json" || lang == "json5")
            {
                return CodeFamily::JSON;
            }
            if (lang == "yaml" || lang == "yml")
            {
                return CodeFamily::YAML;
            }
            if (lang == "html" || lang == "xml" || lang == "svg" || lang == "vue")
            {
                return CodeFamily::HTML;
            }
            if (lang == "css" || lang == "scss" || lang == "less")
            {
                return CodeFamily::CSS;
            }
            return CodeFamily::NONE;
        }

        const std::unordered_set<std::wstring>& keywordSet(CodeFamily family)
        {
            static const std::unordered_set<std::wstring> cLike = {
                L"alignas", L"alignof", L"auto", L"bool", L"break", L"case", L"catch", L"char",
                L"class", L"const", L"constexpr", L"const_cast", L"continue", L"decltype",
                L"default", L"delete", L"do", L"double", L"dynamic_cast", L"else", L"enum",
                L"explicit", L"extern", L"false", L"float", L"for", L"friend", L"goto", L"if",
                L"inline", L"int", L"long", L"mutable", L"namespace", L"new", L"noexcept",
                L"nullptr", L"operator", L"override", L"private", L"protected", L"public",
                L"register", L"reinterpret_cast", L"return", L"short", L"signed", L"sizeof",
                L"static", L"static_assert", L"static_cast", L"struct", L"switch", L"template",
                L"this", L"throw", L"true", L"try", L"typedef", L"typeid", L"typename", L"union",
                L"unsigned", L"using", L"virtual", L"void", L"volatile", L"wchar_t", L"while"
            };
            static const std::unordered_set<std::wstring> csharp = {
                L"abstract", L"as", L"async", L"await", L"base", L"bool", L"break", L"byte",
                L"case", L"catch", L"char", L"class", L"const", L"continue", L"decimal",
                L"default", L"delegate", L"do", L"double", L"else", L"enum", L"event",
                L"explicit", L"extern", L"false", L"finally", L"fixed", L"float", L"for",
                L"foreach", L"goto", L"if", L"implicit", L"in", L"int", L"interface", L"internal",
                L"is", L"lock", L"long", L"namespace", L"new", L"null", L"object", L"operator",
                L"out", L"override", L"params", L"private", L"protected", L"public", L"readonly",
                L"ref", L"return", L"sbyte", L"sealed", L"short", L"sizeof", L"stackalloc",
                L"static", L"string", L"struct", L"switch", L"this", L"throw", L"true", L"try",
                L"typeof", L"uint", L"ulong", L"unchecked", L"unsafe", L"ushort", L"using",
                L"var", L"virtual", L"void", L"volatile", L"while"
            };
            static const std::unordered_set<std::wstring> java = {
                L"abstract", L"assert", L"boolean", L"break", L"byte", L"case", L"catch",
                L"char", L"class", L"const", L"continue", L"default", L"do", L"double", L"else",
                L"enum", L"extends", L"final", L"finally", L"float", L"for", L"goto", L"if",
                L"implements", L"import", L"instanceof", L"int", L"interface", L"long", L"native",
                L"new", L"null", L"package", L"private", L"protected", L"public", L"record",
                L"return", L"short", L"static", L"strictfp", L"super", L"switch", L"synchronized",
                L"this", L"throw", L"throws", L"transient", L"true", L"false", L"try", L"var",
                L"void", L"volatile", L"while"
            };
            static const std::unordered_set<std::wstring> javascript = {
                L"async", L"await", L"break", L"case", L"catch", L"class", L"const", L"continue",
                L"debugger", L"declare", L"default", L"delete", L"do", L"else", L"enum",
                L"export", L"extends", L"false", L"finally", L"for", L"function", L"if",
                L"implements", L"import", L"in", L"instanceof", L"interface", L"let", L"new",
                L"null", L"of", L"private", L"protected", L"public", L"readonly", L"return",
                L"static", L"super", L"switch", L"this", L"throw", L"true", L"try", L"type",
                L"typeof", L"undefined", L"var", L"void", L"while", L"with", L"yield"
            };
            static const std::unordered_set<std::wstring> go = {
                L"break", L"case", L"chan", L"const", L"continue", L"default", L"defer", L"else",
                L"fallthrough", L"false", L"for", L"func", L"go", L"goto", L"if", L"import",
                L"interface", L"map", L"nil", L"package", L"range", L"return", L"select",
                L"struct", L"switch", L"true", L"type", L"var"
            };
            static const std::unordered_set<std::wstring> rust = {
                L"as", L"async", L"await", L"break", L"const", L"continue", L"crate", L"dyn",
                L"else", L"enum", L"extern", L"false", L"fn", L"for", L"if", L"impl", L"in",
                L"let", L"loop", L"match", L"mod", L"move", L"mut", L"pub", L"ref", L"return",
                L"self", L"Self", L"static", L"struct", L"super", L"trait", L"true", L"type",
                L"unsafe", L"use", L"where", L"while"
            };
            static const std::unordered_set<std::wstring> python = {
                L"False", L"None", L"True", L"and", L"as", L"assert", L"async", L"await",
                L"break", L"case", L"class", L"continue", L"def", L"del", L"elif", L"else",
                L"except", L"finally", L"for", L"from", L"global", L"if", L"import", L"in",
                L"is", L"lambda", L"match", L"nonlocal", L"not", L"or", L"pass", L"raise",
                L"return", L"self", L"try", L"while", L"with", L"yield"
            };
            static const std::unordered_set<std::wstring> sql = {
                L"all", L"alter", L"and", L"as", L"asc", L"by", L"case", L"create", L"delete",
                L"desc", L"distinct", L"drop", L"else", L"end", L"from", L"group", L"having",
                L"in", L"index", L"inner", L"insert", L"into", L"join", L"key", L"left", L"like",
                L"limit", L"not", L"null", L"offset", L"on", L"or", L"order", L"outer",
                L"primary", L"references", L"right", L"select", L"set", L"table", L"then",
                L"union", L"unique", L"update", L"values", L"when", L"where"
            };
            static const std::unordered_set<std::wstring> bash = {
                L"break", L"case", L"cd", L"continue", L"declare", L"do", L"done", L"echo",
                L"elif", L"else", L"esac", L"exit", L"export", L"false", L"fi", L"for",
                L"function", L"if", L"in", L"local", L"readonly", L"return", L"select",
                L"then", L"true", L"until", L"while"
            };
            static const std::unordered_set<std::wstring> json = {
                L"true", L"false", L"null"
            };
            static const std::unordered_set<std::wstring> yaml = {
                L"true", L"false", L"null", L"yes", L"no", L"on", L"off", L"~"
            };
            static const std::unordered_set<std::wstring> empty;

            switch (family)
            {
            case CodeFamily::C_LIKE:
                return cLike;
            case CodeFamily::CSHARP:
                return csharp;
            case CodeFamily::JAVA:
                return java;
            case CodeFamily::JAVASCRIPT:
                return javascript;
            case CodeFamily::GO:
                return go;
            case CodeFamily::RUST:
                return rust;
            case CodeFamily::PYTHON:
                return python;
            case CodeFamily::SQL:
                return sql;
            case CodeFamily::BASH:
                return bash;
            case CodeFamily::JSON:
                return json;
            case CodeFamily::YAML:
                return yaml;
            default:
                return empty;
            }
        }

        bool isIdentifierStart(wchar_t ch)
        {
            return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || ch == L'_' || ch == L'$';
        }

        bool isIdentifierPart(wchar_t ch)
        {
            return isIdentifierStart(ch) || (ch >= L'0' && ch <= L'9');
        }

        bool supportsCComments(CodeFamily family)
        {
            return family == CodeFamily::C_LIKE || family == CodeFamily::CSHARP
                || family == CodeFamily::JAVA || family == CodeFamily::JAVASCRIPT
                || family == CodeFamily::GO || family == CodeFamily::RUST
                || family == CodeFamily::CSS;
        }

        /** @brief 行级词法扫描：识别注释、字符串、数字与关键字。 */
        std::vector<CodeToken> highlightCodeLine(const std::wstring& line, CodeFamily family,
            bool& inBlockComment)
        {
            std::vector<CodeToken> tokens;
            auto push = [&tokens](const std::wstring& text, CodeTokenKind kind)
            {
                if (text.empty())
                {
                    return;
                }
                if (!tokens.empty() && tokens.back().kind == kind)
                {
                    tokens.back().text += text;
                }
                else
                {
                    tokens.push_back({ text, kind });
                }
            };

            const bool cComments = supportsCComments(family);
            const bool hashComments = family == CodeFamily::PYTHON || family == CodeFamily::BASH
                || family == CodeFamily::YAML;
            const bool dashComments = family == CodeFamily::SQL;
            const bool htmlComments = family == CodeFamily::HTML;
            const bool jsonFamily = family == CodeFamily::JSON;

            const std::unordered_set<std::wstring>& keywords = keywordSet(family);
            std::size_t index = 0;
            while (index < line.size())
            {
                if (inBlockComment)
                {
                    const std::wstring endToken = htmlComments ? L"-->" : L"*/";
                    const std::size_t end = line.find(endToken, index);
                    if (end == std::wstring::npos)
                    {
                        push(line.substr(index), CodeTokenKind::COMMENT);
                        index = line.size();
                    }
                    else
                    {
                        push(line.substr(index, end + endToken.size() - index),
                            CodeTokenKind::COMMENT);
                        index = end + endToken.size();
                        inBlockComment = false;
                    }
                    continue;
                }

                if ((cComments && line.compare(index, 2, L"/*") == 0)
                    || (htmlComments && line.compare(index, 4, L"<!--") == 0))
                {
                    const std::wstring endToken = htmlComments ? L"-->" : L"*/";
                    const std::size_t startTokenSize = htmlComments ? 4 : 2;
                    const std::size_t end = line.find(endToken, index + startTokenSize);
                    if (end == std::wstring::npos)
                    {
                        push(line.substr(index), CodeTokenKind::COMMENT);
                        inBlockComment = true;
                        index = line.size();
                    }
                    else
                    {
                        push(line.substr(index, end + endToken.size() - index),
                            CodeTokenKind::COMMENT);
                        index = end + endToken.size();
                    }
                    continue;
                }

                if ((cComments && line.compare(index, 2, L"//") == 0)
                    || (dashComments && line.compare(index, 2, L"--") == 0)
                    || (hashComments && line[index] == L'#'))
                {
                    push(line.substr(index), CodeTokenKind::COMMENT);
                    break;
                }

                const wchar_t ch = line[index];
                const bool quote = (!jsonFamily && (ch == L'"' || ch == L'\''
                    || (ch == L'`' && family == CodeFamily::JAVASCRIPT)))
                    || (jsonFamily && ch == L'"');
                if (quote)
                {
                    std::size_t end = index + 1;
                    while (end < line.size())
                    {
                        if (line[end] == L'\\' && end + 1 < line.size())
                        {
                            end += 2;
                            continue;
                        }
                        if (line[end] == ch)
                        {
                            ++end;
                            break;
                        }
                        ++end;
                    }
                    // JSON/YAML 中以冒号结尾的字符串是键名，用属性色区分
                    CodeTokenKind stringKind = CodeTokenKind::STRING;
                    if (jsonFamily || family == CodeFamily::YAML)
                    {
                        std::size_t probe = end;
                        while (probe < line.size()
                            && (line[probe] == L' ' || line[probe] == L'\t'))
                        {
                            ++probe;
                        }
                        if (probe < line.size() && line[probe] == L':')
                        {
                            stringKind = CodeTokenKind::PROPERTY;
                        }
                    }
                    push(line.substr(index, end - index), stringKind);
                    index = end;
                    continue;
                }

                if (ch >= L'0' && ch <= L'9' && (index == 0 || !isIdentifierPart(line[index - 1])))
                {
                    std::size_t end = index + 1;
                    while (end < line.size()
                        && (isIdentifierPart(line[end]) || line[end] == L'.' || line[end] == L'\''))
                    {
                        ++end;
                    }
                    push(line.substr(index, end - index), CodeTokenKind::NUMBER);
                    index = end;
                    continue;
                }

                if (isIdentifierStart(ch))
                {
                    std::size_t end = index + 1;
                    while (end < line.size() && isIdentifierPart(line[end]))
                    {
                        ++end;
                    }
                    const std::wstring word = line.substr(index, end - index);
                    CodeTokenKind wordKind = keywords.find(word) != keywords.end()
                        ? CodeTokenKind::KEYWORD
                        : CodeTokenKind::NORMAL;
                    // YAML/CSS 的 `键:` 与 HTML 的 `属性=` 视作属性名，使用独立配色
                    if (wordKind == CodeTokenKind::NORMAL
                        && (family == CodeFamily::YAML || family == CodeFamily::CSS
                            || family == CodeFamily::HTML))
                    {
                        std::size_t probe = end;
                        while (probe < line.size()
                            && (line[probe] == L' ' || line[probe] == L'\t'))
                        {
                            ++probe;
                        }
                        if (probe < line.size())
                        {
                            const wchar_t next = line[probe];
                            const bool pairColon = next == L':'
                                && !(probe + 1 < line.size() && line[probe + 1] == L':');
                            const bool pairAssign = next == L'=' && family == CodeFamily::HTML;
                            if (pairColon || pairAssign)
                            {
                                wordKind = CodeTokenKind::PROPERTY;
                            }
                        }
                    }
                    push(word, wordKind);
                    index = end;
                    continue;
                }

                push(std::wstring(1, ch), CodeTokenKind::NORMAL);
                ++index;
            }
            return tokens;
        }


        struct ListContext
        {
            bool ordered = false;
            bool tight = true;
            int nextNumber = 1;
        };

        PreviewInlineStyle markerStyle()
        {
            PreviewInlineStyle style;
            style.marker = true;
            return style;
        }

        std::wstring spaces(std::size_t count)
        {
            return std::wstring(count, L' ');
        }

        std::wstring wideSpaces(std::size_t count)
        {
            return std::wstring(count, L'\u3000');
        }

        std::string decodeHtmlEntity(const std::string& entity)
        {
            if (entity == "&amp;")
            {
                return "&";
            }
            if (entity == "&lt;")
            {
                return "<";
            }
            if (entity == "&gt;")
            {
                return ">";
            }
            if (entity == "&quot;")
            {
                return "\"";
            }
            if (entity == "&#39;" || entity == "&apos;")
            {
                return "'";
            }
            if (entity == "&nbsp;")
            {
                return " ";
            }

            if (entity.size() > 3 && entity[0] == '&' && entity[1] == '#')
            {
                std::uint32_t codePoint = 0;
                try
                {
                    if (entity[2] == 'x' || entity[2] == 'X')
                    {
                        codePoint = static_cast<std::uint32_t>(std::stoul(entity.substr(3, entity.size() - 4), nullptr, 16));
                    }
                    else
                    {
                        codePoint = static_cast<std::uint32_t>(std::stoul(entity.substr(2, entity.size() - 3), nullptr, 10));
                    }
                }
                catch (const std::exception&)
                {
                    return entity;
                }

                if (codePoint <= 0x10FFFF)
                {
                    std::wstring wide;
                    if constexpr (sizeof(wchar_t) == 2)
                    {
                        if (codePoint <= 0xFFFF)
                        {
                            wide.push_back(static_cast<wchar_t>(codePoint));
                        }
                        else
                        {
                            const std::uint32_t value = codePoint - 0x10000;
                            wide.push_back(static_cast<wchar_t>(0xD800 + (value >> 10)));
                            wide.push_back(static_cast<wchar_t>(0xDC00 + (value & 0x3FF)));
                        }
                    }
                    else
                    {
                        wide.push_back(static_cast<wchar_t>(codePoint));
                    }
                    return text::wideToUtf8(wide);
                }
            }

            return entity;
        }

        /** @brief 源文档中的一行（保留字节范围，用于把预览表格映射回源码）。 */
        struct SourceLineSpan
        {
            std::size_t begin = 0;
            std::size_t contentEnd = 0;
            bool crlf = false;
        };

        /** @brief 源码扫描得到的表格位置与表头（用于与预览表格配对）。 */
        struct MarkdownTableSource
        {
            std::size_t start = std::string::npos;
            std::size_t end = std::string::npos;
            std::vector<std::wstring> headerCells;
        };

        /** @brief 把 md4c 属性（URL / 标题）按子串类型解码为 UTF-8 字符串。 */
        std::string attributeToString(const MD_ATTRIBUTE& attribute)
        {
            if (attribute.text == nullptr || attribute.size == 0)
            {
                return {};
            }
            if (attribute.substr_types == nullptr || attribute.substr_offsets == nullptr)
            {
                return std::string(attribute.text, attribute.size);
            }
            std::string out;
            for (std::size_t i = 0;; ++i)
            {
                const MD_OFFSET start = attribute.substr_offsets[i];
                if (start >= attribute.size)
                {
                    break;
                }
                const MD_OFFSET end = attribute.substr_offsets[i + 1];
                const MD_TEXTTYPE type = attribute.substr_types[i];
                if (type == MD_TEXT_ENTITY)
                {
                    out += decodeHtmlEntity(
                        std::string(attribute.text + start, static_cast<std::size_t>(end - start)));
                }
                else if (type == MD_TEXT_NULLCHAR)
                {
                    continue;
                }
                else
                {
                    out.append(attribute.text + start, static_cast<std::size_t>(end - start));
                }
            }
            return out;
        }

        std::string_view trimView(std::string_view value)
        {
            while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
            {
                value.remove_prefix(1);
            }
            while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
            {
                value.remove_suffix(1);
            }
            return value;
        }

        std::vector<SourceLineSpan> splitSourceLines(const std::string& text)
        {
            std::vector<SourceLineSpan> lines;
            std::size_t begin = 0;
            while (begin <= text.size())
            {
                std::size_t end = text.find('\n', begin);
                if (end == std::string::npos)
                {
                    end = text.size();
                }
                SourceLineSpan line;
                line.begin = begin;
                line.contentEnd = end;
                if (line.contentEnd > line.begin && text[line.contentEnd - 1] == '\r')
                {
                    --line.contentEnd;
                    line.crlf = true;
                }
                lines.push_back(line);
                if (end == text.size())
                {
                    break;
                }
                begin = end + 1;
            }
            return lines;
        }

        /** @brief 判断一行是否含未转义的竖线（表格候选行）。 */
        bool hasUnescapedPipe(std::string_view line)
        {
            for (std::size_t index = 0; index < line.size(); ++index)
            {
                if (line[index] == '\\' && index + 1 < line.size())
                {
                    ++index;
                    continue;
                }
                if (line[index] == '|')
                {
                    return true;
                }
            }
            return false;
        }

        /** @brief 去掉最多 3 个前导空格；返回是否为引用块内的表格（暂不支持源码追加）。 */
        bool hasQuotePrefix(std::string_view line)
        {
            std::size_t index = 0;
            while (index < line.size() && index < 3 && line[index] == ' ')
            {
                ++index;
            }
            return index < line.size() && line[index] == '>';
        }

        /** @brief 按未转义竖线切分表格行，并去掉首尾的空占位单元。 */
        std::vector<std::string> splitTableSourceCells(std::string_view line)
        {
            std::vector<std::string> cells;
            std::string current;
            bool escaped = false;
            for (char ch : line)
            {
                if (escaped)
                {
                    current.push_back(ch);
                    escaped = false;
                    continue;
                }
                if (ch == '\\')
                {
                    current.push_back(ch);
                    escaped = true;
                    continue;
                }
                if (ch == '|')
                {
                    cells.push_back(current);
                    current.clear();
                    continue;
                }
                current.push_back(ch);
            }
            cells.push_back(current);

            if (!cells.empty() && trimView(cells.front()).empty())
            {
                cells.erase(cells.begin());
            }
            if (!cells.empty() && trimView(cells.back()).empty())
            {
                cells.pop_back();
            }
            return cells;
        }

        bool isTableDelimiterCell(std::string_view cell)
        {
            cell = trimView(cell);
            if (cell.empty())
            {
                return false;
            }
            if (cell.front() == ':')
            {
                cell.remove_prefix(1);
            }
            if (!cell.empty() && cell.back() == ':')
            {
                cell.remove_suffix(1);
            }
            if (cell.empty())
            {
                return false;
            }
            return std::all_of(cell.begin(), cell.end(), [](char ch) { return ch == '-'; });
        }

        /** @brief 表头归一化：去空白与常见行内标记，便于与预览文本配对。 */
        std::wstring normalizeHeaderCell(const std::string& cell)
        {
            const std::wstring wide = text::utf8ToWide(std::string(trimView(cell)));
            std::wstring normalized;
            normalized.reserve(wide.size());
            bool lastSpace = false;
            for (wchar_t ch : wide)
            {
                if (ch == L'*' || ch == L'_' || ch == L'`' || ch == L'~' || ch == L'\\')
                {
                    continue;
                }
                if (ch == L' ' || ch == L'\t')
                {
                    if (!lastSpace && !normalized.empty())
                    {
                        normalized.push_back(L' ');
                    }
                    lastSpace = true;
                    continue;
                }
                normalized.push_back(ch);
                lastSpace = false;
            }
            while (!normalized.empty() && normalized.back() == L' ')
            {
                normalized.pop_back();
            }
            return normalized;
        }

        /** @brief 预览表头文本的归一化（预览 Run 已去掉行内标记，只需压缩空白）。 */
        std::wstring normalizePreviewHeader(std::wstring value)
        {
            std::wstring normalized;
            normalized.reserve(value.size());
            bool lastSpace = false;
            for (wchar_t ch : value)
            {
                if (ch == L' ' || ch == L'\t')
                {
                    if (!lastSpace && !normalized.empty())
                    {
                        normalized.push_back(L' ');
                    }
                    lastSpace = true;
                    continue;
                }
                normalized.push_back(ch);
                lastSpace = false;
            }
            while (!normalized.empty() && normalized.back() == L' ')
            {
                normalized.pop_back();
            }
            return normalized;
        }

        /** @brief 扫描源文档中的顶层 Markdown 表格（跳过代码块与引用块）。 */
        std::vector<MarkdownTableSource> scanMarkdownTableSources(const std::string& markdown)
        {
            const std::vector<SourceLineSpan> lines = splitSourceLines(markdown);
            std::vector<bool> inFence(lines.size(), false);
            bool fence = false;
            char fenceChar = '`';
            std::size_t fenceLength = 0;
            for (std::size_t index = 0; index < lines.size(); ++index)
            {
                const std::string_view line(markdown.data() + lines[index].begin,
                    lines[index].contentEnd - lines[index].begin);
                const std::string_view trimmed = trimView(line);
                std::size_t runLength = 0;
                const char ch = trimmed.empty() ? '\0' : trimmed.front();
                if (ch == '`' || ch == '~')
                {
                    while (runLength < trimmed.size() && trimmed[runLength] == ch)
                    {
                        ++runLength;
                    }
                }
                if (runLength >= 3)
                {
                    if (!fence)
                    {
                        fence = true;
                        fenceChar = ch;
                        fenceLength = runLength;
                    }
                    else if (ch == fenceChar && runLength >= fenceLength)
                    {
                        fence = false;
                    }
                }
                inFence[index] = fence;
            }

            std::vector<MarkdownTableSource> tables;
            for (std::size_t index = 0; index + 1 < lines.size(); ++index)
            {
                if (inFence[index] || inFence[index + 1])
                {
                    continue;
                }
                const std::string_view headerLine(markdown.data() + lines[index].begin,
                    lines[index].contentEnd - lines[index].begin);
                if (hasQuotePrefix(headerLine) || !hasUnescapedPipe(headerLine))
                {
                    continue;
                }
                const std::string_view delimiterLine(markdown.data() + lines[index + 1].begin,
                    lines[index + 1].contentEnd - lines[index + 1].begin);
                if (hasQuotePrefix(delimiterLine))
                {
                    continue;
                }
                const std::vector<std::string> headerCells = splitTableSourceCells(headerLine);
                const std::vector<std::string> delimiterCells = splitTableSourceCells(delimiterLine);
                if (headerCells.empty() || headerCells.size() != delimiterCells.size())
                {
                    continue;
                }
                if (!std::all_of(delimiterCells.begin(), delimiterCells.end(),
                    [](const std::string& cell) { return isTableDelimiterCell(cell); }))
                {
                    continue;
                }

                std::size_t lastLine = index + 1;
                for (std::size_t row = index + 2; row < lines.size(); ++row)
                {
                    if (inFence[row])
                    {
                        break;
                    }
                    const std::string_view rowLine(markdown.data() + lines[row].begin,
                        lines[row].contentEnd - lines[row].begin);
                    if (!hasUnescapedPipe(rowLine))
                    {
                        break;
                    }
                    lastLine = row;
                }

                MarkdownTableSource table;
                table.start = lines[index].begin;
                table.end = lines[lastLine].contentEnd + (lines[lastLine].crlf ? 1 : 0);
                table.headerCells.reserve(headerCells.size());
                for (const std::string& cell : headerCells)
                {
                    table.headerCells.push_back(normalizeHeaderCell(cell));
                }
                tables.push_back(std::move(table));
                index = lastLine;
            }
            return tables;
        }

        PreviewTableAlignment previewAlignment(MD_ALIGN align)
        {
            switch (align)
            {
            case MD_ALIGN_LEFT:
                return PreviewTableAlignment::LEFT;
            case MD_ALIGN_CENTER:
                return PreviewTableAlignment::CENTER;
            case MD_ALIGN_RIGHT:
                return PreviewTableAlignment::RIGHT;
            case MD_ALIGN_DEFAULT:
            default:
                return PreviewTableAlignment::DEFAULT;
            }
        }

        // ---------- 行内扩展：==高亮== 与 <span style="color:..."> ----------
        // md4c 原生不支持这两种写法（且启用 NOHTML 后 <span> 只作为普通文本输出），
        // 因此在行/单元格落盘前对 run 序列统一做一次转换。

        bool IsInlineTextRun(const PreviewRun& run)
        {
            if (!run.mathSource.empty())
            {
                return false;
            }
            const PreviewInlineStyle& s = run.style;
            return !(s.code || s.math || s.marker || s.taskCheckbox || s.codeLabel
                || s.codeKeyword || s.codeString || s.codeComment || s.codeNumber
                || s.codeProperty);
        }

        bool CanMergePreviewRun(const PreviewRun& existing, const PreviewRun& candidate)
        {
            return existing.style == candidate.style && !existing.style.footnoteRef
                && existing.mathSource.empty() && candidate.mathSource.empty()
                && existing.linkUrl == candidate.linkUrl
                && existing.linkTitle == candidate.linkTitle;
        }

        /** @brief 合并同风格 Run 时把源码范围扩展为包络区间，保留合并前覆盖的全部源位置。 */
        void MergePreviewRunSource(PreviewRun& target, const PreviewRun& candidate)
        {
            if (candidate.sourceStart == std::string::npos
                || candidate.sourceEnd == std::string::npos)
            {
                return;
            }
            if (target.sourceStart == std::string::npos || target.sourceEnd == std::string::npos)
            {
                target.sourceStart = candidate.sourceStart;
                target.sourceEnd = candidate.sourceEnd;
                return;
            }
            target.sourceStart = std::min(target.sourceStart, candidate.sourceStart);
            target.sourceEnd = std::max(target.sourceEnd, candidate.sourceEnd);
        }

        // 同一个 Run 可能包含转义或软换行。拆分样式时按原始字符边界定位，并复用映射。
        struct RunSourceMap
        {
            const std::string* markdown;
            const PreviewRun* current = nullptr;
            std::vector<std::size_t> boundaries;

            std::size_t at(const PreviewRun& run, std::size_t index)
            {
                if (!markdown || run.sourceStart >= run.sourceEnd || run.sourceEnd > markdown->size())
                    return std::string::npos;
                if (current != &run)
                {
                    current = &run;
                    boundaries = mapRenderedTextToSource(*markdown, run.sourceStart,
                        run.sourceEnd, run.text);
                }
                return boundaries[index];
            }

            PreviewRun slice(const PreviewRun& run, std::size_t from, std::size_t count)
            {
                PreviewRun piece = run;
                if (from || count != run.text.size())
                {
                    piece.text = run.text.substr(from, count);
                    piece.sourceStart = at(run, from);
                    piece.sourceEnd = at(run, from + count);
                }
                return piece;
            }
        };

        bool IsInlineSpace(wchar_t ch)
        {
            return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n'
                || ch == 0x00A0 || ch == 0x3000;
        }

        int HexDigit(wchar_t ch)
        {
            if (ch >= L'0' && ch <= L'9') return ch - L'0';
            if (ch >= L'a' && ch <= L'f') return ch - L'a' + 10;
            if (ch >= L'A' && ch <= L'F') return ch - L'A' + 10;
            return -1;
        }

        std::wstring AsciiLowerWide(std::wstring value)
        {
            for (wchar_t& ch : value)
            {
                if (ch >= L'A' && ch <= L'Z')
                {
                    ch = static_cast<wchar_t>(ch - L'A' + L'a');
                }
            }
            return value;
        }

        /** @brief 解析 CSS 颜色值（#RGB / #RRGGBB / 常见命名色），无效返回 0。 */
        uint32_t ParseCssColor(const std::wstring& raw)
        {
            std::size_t begin = 0;
            while (begin < raw.size() && IsInlineSpace(raw[begin])) ++begin;
            std::size_t end = raw.size();
            while (end > begin && IsInlineSpace(raw[end - 1])) --end;
            const std::wstring value = AsciiLowerWide(raw.substr(begin, end - begin));
            if (value.empty())
            {
                return 0;
            }
            if (value[0] == L'#')
            {
                if (value.size() == 4)
                {
                    const int r = HexDigit(value[1]);
                    const int g = HexDigit(value[2]);
                    const int b = HexDigit(value[3]);
                    if (r < 0 || g < 0 || b < 0) return 0;
                    return (static_cast<uint32_t>(r * 17) << 16)
                        | (static_cast<uint32_t>(g * 17) << 8)
                        | static_cast<uint32_t>(b * 17);
                }
                if (value.size() == 7)
                {
                    uint32_t rgb = 0;
                    for (std::size_t i = 1; i < 7; ++i)
                    {
                        const int digit = HexDigit(value[i]);
                        if (digit < 0) return 0;
                        rgb = (rgb << 4) | static_cast<uint32_t>(digit);
                    }
                    return rgb;
                }
                return 0;
            }
            static const std::pair<const wchar_t*, uint32_t> kNamed[] = {
                { L"black", 0x000000 }, { L"white", 0xFFFFFF }, { L"red", 0xFF0000 },
                { L"green", 0x008000 }, { L"blue", 0x0000FF }, { L"yellow", 0xFFFF00 },
                { L"orange", 0xFFA500 }, { L"purple", 0x800080 }, { L"gray", 0x808080 },
                { L"grey", 0x808080 }, { L"pink", 0xFFC0CB }, { L"brown", 0xA52A2A },
                { L"cyan", 0x00FFFF }, { L"aqua", 0x00FFFF }, { L"magenta", 0xFF00FF },
                { L"teal", 0x008080 }, { L"navy", 0x000080 }, { L"olive", 0x808000 },
                { L"maroon", 0x800000 }, { L"lime", 0x00FF00 }, { L"silver", 0xC0C0C0 },
                { L"gold", 0xFFD700 }, { L"indigo", 0x4B0082 }, { L"violet", 0xEE82EE },
                { L"coral", 0xFF7F50 }, { L"tomato", 0xFF6347 }, { L"crimson", 0xDC143C },
                { L"salmon", 0xFA8072 }, { L"skyblue", 0x87CEEB },
            };
            for (const auto& entry : kNamed)
            {
                if (value == entry.first)
                {
                    return entry.second;
                }
            }
            return 0;
        }

        /** @brief 从 <span ...> 的属性文本里取 style="color:..." 的颜色值。 */
        uint32_t ParseSpanColor(const std::wstring& attrs)
        {
            std::size_t pos = 0;
            while (pos < attrs.size())
            {
                while (pos < attrs.size() && IsInlineSpace(attrs[pos])) ++pos;
                if (pos >= attrs.size()) break;
                const std::size_t nameBegin = pos;
                while (pos < attrs.size() && attrs[pos] != L'=' && !IsInlineSpace(attrs[pos])) ++pos;
                const std::wstring name = AsciiLowerWide(attrs.substr(nameBegin, pos - nameBegin));
                while (pos < attrs.size() && IsInlineSpace(attrs[pos])) ++pos;
                if (pos >= attrs.size() || attrs[pos] != L'=')
                {
                    if (pos == nameBegin) ++pos;   // 无属性名时防死循环
                    continue;
                }
                ++pos;
                while (pos < attrs.size() && IsInlineSpace(attrs[pos])) ++pos;
                if (pos >= attrs.size()) break;
                std::wstring value;
                if (attrs[pos] == L'"' || attrs[pos] == L'\'')
                {
                    const wchar_t quote = attrs[pos++];
                    const std::size_t close = attrs.find(quote, pos);
                    if (close == std::wstring::npos) break;
                    value = attrs.substr(pos, close - pos);
                    pos = close + 1;
                }
                else
                {
                    const std::size_t begin = pos;
                    while (pos < attrs.size() && !IsInlineSpace(attrs[pos])) ++pos;
                    value = attrs.substr(begin, pos - begin);
                }
                if (name != L"style") continue;
                std::size_t declStart = 0;
                while (declStart < value.size())
                {
                    std::size_t declEnd = value.find(L';', declStart);
                    if (declEnd == std::wstring::npos) declEnd = value.size();
                    const std::wstring decl = value.substr(declStart, declEnd - declStart);
                    const std::size_t colon = decl.find(L':');
                    if (colon != std::wstring::npos)
                    {
                        std::wstring prop = decl.substr(0, colon);
                        std::size_t b = 0;
                        while (b < prop.size() && IsInlineSpace(prop[b])) ++b;
                        std::size_t e = prop.size();
                        while (e > b && IsInlineSpace(prop[e - 1])) --e;
                        prop = AsciiLowerWide(prop.substr(b, e - b));
                        if (prop == L"color")
                        {
                            const uint32_t rgb = ParseCssColor(decl.substr(colon + 1));
                            if (rgb != 0)
                            {
                                return rgb;
                            }
                        }
                    }
                    declStart = declEnd + 1;
                }
            }
            return 0;
        }

        /** @brief 解析 <span style="color:..."> / </span>：标签从文本中剥离并给范围内 run 写入 textColor。 */
        void ApplySpanColors(std::vector<PreviewRun>& runs, const std::string* markdown)
        {
            RunSourceMap sourceMap{ markdown };
            std::vector<PreviewRun> output;
            output.reserve(runs.size());
            std::vector<uint32_t> colors{ 0 };   // 栈顶为当前覆盖色，0 表示无
            auto emit = [&output, &colors, &sourceMap](const PreviewRun& source, std::size_t from,
                std::size_t count)
            {
                if (count == 0) return;
                PreviewRun candidate = sourceMap.slice(source, from, count);
                candidate.style.textColor = colors.back();
                if (!output.empty() && CanMergePreviewRun(output.back(), candidate))
                {
                    output.back().text += candidate.text;
                    MergePreviewRunSource(output.back(), candidate);
                }
                else
                {
                    output.push_back(std::move(candidate));
                }
            };

            for (const PreviewRun& run : runs)
            {
                if (!IsInlineTextRun(run))
                {
                    output.push_back(run);
                    continue;
                }
                const std::wstring& text = run.text;
                std::size_t start = 0;
                std::size_t i = 0;
                while (i < text.size())
                {
                    if (text[i] != L'<')
                    {
                        ++i;
                        continue;
                    }
                    if (i + 1 < text.size() && text[i + 1] == L'/')
                    {
                        std::size_t j = i + 2;
                        std::wstring name;
                        while (j < text.size() && ((text[j] >= L'a' && text[j] <= L'z')
                            || (text[j] >= L'A' && text[j] <= L'Z')))
                        {
                            name += text[j++];
                        }
                        while (j < text.size() && IsInlineSpace(text[j])) ++j;
                        if (AsciiLowerWide(name) == L"span" && j < text.size() && text[j] == L'>')
                        {
                            emit(run, start, i - start);
                            if (colors.size() > 1) colors.pop_back();
                            i = j + 1;
                            start = i;
                            continue;
                        }
                        ++i;
                        continue;
                    }
                    std::size_t j = i + 1;
                    std::wstring name;
                    while (j < text.size() && ((text[j] >= L'a' && text[j] <= L'z')
                        || (text[j] >= L'A' && text[j] <= L'Z')))
                    {
                        name += text[j++];
                    }
                    if (AsciiLowerWide(name) != L"span")
                    {
                        ++i;
                        continue;
                    }
                    if (j < text.size() && text[j] == '>')
                    {
                        emit(run, start, i - start);
                        colors.push_back(0);
                        i = j + 1;
                        start = i;
                        continue;
                    }
                    if (j < text.size() && IsInlineSpace(text[j]))
                    {
                        const std::size_t close = text.find(L'>', j);
                        if (close != std::wstring::npos)
                        {
                            emit(run, start, i - start);
                            colors.push_back(ParseSpanColor(text.substr(j, close - j)));
                            i = close + 1;
                            start = i;
                            continue;
                        }
                    }
                    ++i;
                }
                emit(run, start, text.size() - start);
            }
            runs = std::move(output);
        }

        /** @brief 把 ==文字== 转为 highlight 标记（可嵌套其他行内样式）；未闭合的 == 还原为普通文本。 */
        void ApplyHighlightMarks(std::vector<PreviewRun>& runs, const std::string* markdown)
        {
            RunSourceMap sourceMap{ markdown };
            auto nextCharFrom = [&runs](std::size_t runIndex, std::size_t index) -> wchar_t
            {
                for (std::size_t r = runIndex; r < runs.size(); ++r)
                {
                    const std::wstring& t = runs[r].text;
                    const std::size_t pos = (r == runIndex) ? index : 0;
                    if (pos < t.size()) return t[pos];
                }
                return 0;
            };
            auto prevCharBefore = [&runs](std::size_t runIndex, std::size_t index) -> wchar_t
            {
                for (std::size_t r = runIndex + 1; r-- > 0;)
                {
                    const std::wstring& t = runs[r].text;
                    const std::size_t pos = (r == runIndex) ? index : t.size();
                    if (pos > 0 && pos <= t.size()) return t[pos - 1];
                }
                return 0;
            };

            std::vector<PreviewRun> output;
            output.reserve(runs.size());
            bool open = false;
            std::size_t openOutIndex = 0;
            PreviewRun openRun;
            std::size_t openSourceStart = std::string::npos;
            auto emit = [&output, &sourceMap](const PreviewRun& source, std::size_t from,
                std::size_t count, bool highlight)
            {
                if (count == 0) return;
                PreviewRun candidate = sourceMap.slice(source, from, count);
                candidate.style.highlight = highlight;
                if (!output.empty() && CanMergePreviewRun(output.back(), candidate))
                {
                    output.back().text += candidate.text;
                    MergePreviewRunSource(output.back(), candidate);
                }
                else
                {
                    output.push_back(std::move(candidate));
                }
            };

            for (std::size_t ri = 0; ri < runs.size(); ++ri)
            {
                const PreviewRun& run = runs[ri];
                if (!IsInlineTextRun(run))
                {
                    output.push_back(run);
                    continue;
                }
                const std::wstring& text = run.text;
                std::size_t segmentStart = 0;
                std::size_t i = 0;
                while (i < text.size())
                {
                    if (text[i] != L'=' || i + 1 >= text.size() || text[i + 1] != L'=')
                    {
                        ++i;
                        continue;
                    }
                    const wchar_t prevCh = (i > 0) ? text[i - 1] : prevCharBefore(ri, i);
                    const wchar_t nextCh = (i + 2 < text.size()) ? text[i + 2] : nextCharFrom(ri, i + 2);
                    if (prevCh == L'=' || nextCh == L'=')
                    {
                        ++i;   // 三个及以上连续的 = 不是定界符
                        continue;
                    }
                    if (!open)
                    {
                        if (nextCh == 0 || IsInlineSpace(nextCh))
                        {
                            i += 2;   // 后面无内容或空白：按普通文本
                            continue;
                        }
                        emit(run, segmentStart, i - segmentStart, false);
                        openOutIndex = output.size();
                        openRun = run;
                        openSourceStart = sourceMap.at(run, i);
                        open = true;
                        i += 2;
                        segmentStart = i;
                        continue;
                    }
                    if (prevCh == 0 || IsInlineSpace(prevCh))
                    {
                        i += 2;   // 高亮内部前面是空白的 == 不闭合
                        continue;
                    }
                    emit(run, segmentStart, i - segmentStart, true);
                    open = false;
                    i += 2;
                    segmentStart = i;
                }
                emit(run, segmentStart, text.size() - segmentStart, open);
            }

            if (open)
            {
                // 未闭合：恢复字面 "==" 并清除该段 highlight
                std::vector<PreviewRun> fixed;
                fixed.reserve(output.size() + 1);
                auto pushMerged = [&fixed](PreviewRun candidate)
                {
                    if (!fixed.empty() && CanMergePreviewRun(fixed.back(), candidate))
                    {
                        fixed.back().text += candidate.text;
                        MergePreviewRunSource(fixed.back(), candidate);
                    }
                    else
                    {
                        fixed.push_back(std::move(candidate));
                    }
                };
                for (std::size_t k = 0; k < openOutIndex && k < output.size(); ++k)
                {
                    pushMerged(std::move(output[k]));
                }
                PreviewRun literalRun = openRun;
                literalRun.text = L"==";
                literalRun.style.highlight = false;
                literalRun.mathSource.clear();
                if (openSourceStart != std::string::npos)
                {
                    literalRun.sourceStart = openSourceStart;
                    literalRun.sourceEnd = openSourceStart + 2;
                }
                else
                {
                    literalRun.sourceStart = std::string::npos;
                    literalRun.sourceEnd = std::string::npos;
                }
                pushMerged(std::move(literalRun));
                for (std::size_t k = openOutIndex; k < output.size(); ++k)
                {
                    PreviewRun restored = std::move(output[k]);
                    restored.style.highlight = false;
                    pushMerged(std::move(restored));
                }
                output = std::move(fixed);
            }
            runs = std::move(output);
        }

        void ApplyInlineExtensions(std::vector<PreviewRun>& runs, const std::string* markdown)
        {
            ApplySpanColors(runs, markdown);
            ApplyHighlightMarks(runs, markdown);
        }

        /**
         * @brief 解析 <details>/<summary>/</details>：剥离标签，summary 行转为折叠块标题行。
         * @details md4c 启用 NOHTML 后这些标签会作为普通文本输出，导致预览里出现裸标签；
         *          这里把纯标签行转为空行丢弃，summary 行标记为 DETAILS_SUMMARY 并加折叠前缀。
         * @return 是否生成了 DETAILS_SUMMARY 行。
         */
        bool ApplyDetailsTags(PreviewLine& line, bool collapsed)
        {
            bool hasCandidate = false;
            for (const PreviewRun& run : line.runs)
            {
                if (IsInlineTextRun(run) && run.text.find(L'<') != std::wstring::npos)
                {
                    hasCandidate = true;
                    break;
                }
            }
            if (!hasCandidate)
            {
                return false;
            }
            bool hasDetailsTag = false;
            bool hasSummaryTag = false;
            std::vector<PreviewRun> output;
            output.reserve(line.runs.size());
            for (PreviewRun& run : line.runs)
            {
                if (!IsInlineTextRun(run))
                {
                    output.push_back(std::move(run));
                    continue;
                }
                const std::wstring& text = run.text;
                std::wstring remaining;
                remaining.reserve(text.size());
                std::size_t i = 0;
                bool strippedTag = false;
                while (i < text.size())
                {
                    if (text[i] != L'<')
                    {
                        remaining += text[i++];
                        continue;
                    }
                    std::size_t j = i + 1;
                    const bool closing = j < text.size() && text[j] == L'/';
                    if (closing)
                    {
                        ++j;
                    }
                    std::wstring name;
                    while (j < text.size() && ((text[j] >= L'a' && text[j] <= L'z')
                        || (text[j] >= L'A' && text[j] <= L'Z')))
                    {
                        name += text[j++];
                    }
                    const std::wstring lower = AsciiLowerWide(name);
                    if (lower != L"details" && lower != L"summary")
                    {
                        remaining += text[i++];
                        continue;
                    }
                    std::size_t close = j;
                    if (!closing && close < text.size() && text[close] != L'>'
                        && !IsInlineSpace(text[close]))
                    {
                        remaining += text[i++];
                        continue;
                    }
                    while (close < text.size() && text[close] != L'>')
                    {
                        ++close;
                    }
                    if (close >= text.size())
                    {
                        remaining += text[i++];
                        continue;
                    }
                    hasDetailsTag = hasDetailsTag || lower == L"details";
                    hasSummaryTag = hasSummaryTag || lower == L"summary";
                    strippedTag = true;
                    i = close + 1;
                    // 标签位于行首或空白之后时吞掉紧随的一个空白，避免残留行首空格。
                    if (i < text.size() && IsInlineSpace(text[i])
                        && ((output.empty() && remaining.empty())
                            || (!remaining.empty() && IsInlineSpace(remaining.back()))))
                    {
                        ++i;
                    }
                }
                if (!remaining.empty())
                {
                    run.text = std::move(remaining);
                    if (strippedTag)
                    {
                        // 剥离 HTML 标签后文本与源偏移不再一一对应，走整行回退编辑。
                        run.sourceStart = std::string::npos;
                        run.sourceEnd = std::string::npos;
                    }
                    output.push_back(std::move(run));
                }
            }
            if (!hasDetailsTag && !hasSummaryTag)
            {
                // 没有命中 details/summary 标签：原样写回（上面已把 run 移入 output）。
                line.runs = std::move(output);
                return false;
            }
            if (hasSummaryTag)
            {
                while (!output.empty() && IsInlineTextRun(output.front()))
                {
                    const std::size_t begin = output.front().text.find_first_not_of(L" \t");
                    if (begin == std::wstring::npos)
                    {
                        output.erase(output.begin());
                        continue;
                    }
                    output.front().text.erase(0, begin);
                    break;
                }
                if (output.empty())
                {
                    line.runs.clear();
                    line.style = PreviewLineStyle::BLANK;
                    return false;
                }
                PreviewRun marker;
                // 与 HTML <details> 一致：折叠时右向箭头 ▸，展开时下向箭头 ▾
                marker.text = collapsed ? L"\u25B8 " : L"\u25BE ";
                marker.style.marker = true;
                output.insert(output.begin(), std::move(marker));
                line.style = PreviewLineStyle::DETAILS_SUMMARY;
                line.runs = std::move(output);
                return true;
            }
            if (output.empty())
            {
                line.runs.clear();
                line.style = PreviewLineStyle::BLANK;
                return false;
            }
            line.runs = std::move(output);
            return false;
        }

        class PreviewBuilder
        {
        public:
            explicit PreviewBuilder(const MarkdownRenderOptions& options) : options_(options) {}

            /** @brief 分块解析时的脚注上下文：全局标签映射与首次引用顺序表。 */
            struct FootnoteContext
            {
                std::unordered_map<std::wstring, int>* labelIds = nullptr;
                std::vector<std::pair<std::wstring, int>>* order = nullptr;
            };

            /** @brief 启用分块脚注上下文：脚注定义块不再就地输出，引用编号按全局标签分配。 */
            void setFootnoteContext(const FootnoteContext& ctx)
            {
                footnoteContext_ = ctx;
                hasFootnoteContext_ = true;
            }

            PreviewDocument build(const std::string& markdown, bool trimTrailingBlank = true,
                bool allowLeadingBlank = false, int firstBlockId = 1, int firstQuoteId = 1)
            {
                allowLeadingBlank_ = allowLeadingBlank;
                nextBlockId_ = firstBlockId;
                nextQuoteId_ = firstQuoteId;
                markdown_ = &markdown;
                mathRanges_ = scanMathRanges(markdown);
                mermaidRanges_ = scanMermaidBlocks(markdown);
                const DetailsScan detailsScan = scanDetailsTags(markdown);
                summaryDetailsOffsets_ = detailsScan.summaryToDetails;
                collapsedSet_ = std::unordered_set<std::size_t>(
                    options_.collapsedDetails.begin(), options_.collapsedDetails.end());
                collapsedRanges_.clear();
                collapsedCloseOffsets_.clear();
                for (const DetailsBlock& block : detailsScan.blocks)
                {
                    if (collapsedSet_.count(block.openOffset) > 0
                        && block.summaryEnd < block.closeTagStart)
                    {
                        collapsedRanges_.push_back({ block.summaryEnd, block.closeTagStart });
                        collapsedCloseOffsets_.insert(block.closeTagStart);
                    }
                }
                inCollapsedContent_ = false;
                justClosedCollapsed_ = false;
                inFootnoteDef_ = false;
                nextSummaryOffset_ = 0;
                pendingDetailsOffsets_.clear();
                nextMathRange_ = 0;
                nextMermaidRange_ = 0;
                MD_PARSER parser{};
                // 任务列表（MD_DIALECT_GITHUB 内置）、数学公式、图片与 Mermaid 均始终启用。
                parser.flags = MD_DIALECT_GITHUB | MD_FLAG_NOHTML | MD_FLAG_LATEXMATHSPANS;
                // 所见即所得模式与 parseMarkdownTableAt 使用相同的表尾判定。
                if (options_.preserveLineBreaks) parser.flags |= MD_FLAG_TABLE_ROW_PIPE;
                parser.enter_block = &PreviewBuilder::enterBlockCallback;
                parser.leave_block = &PreviewBuilder::leaveBlockCallback;
                parser.enter_span = &PreviewBuilder::enterSpanCallback;
                parser.leave_span = &PreviewBuilder::leaveSpanCallback;
                parser.text = &PreviewBuilder::textCallback;

                md_parse(markdown.c_str(), static_cast<MD_SIZE>(markdown.size()), &parser, this);

                flushLine();
                if (trimTrailingBlank)
                {
                    while (!document_.lines.empty() && document_.lines.back().runs.empty()
                        && document_.lines.back().style == PreviewLineStyle::BLANK)
                    {
                        document_.lines.pop_back();
                    }
                }
                assignTableSources(markdown);
                return std::move(document_);
            }

            int nextBlockIdValue() const { return nextBlockId_; }
            int nextQuoteIdValue() const { return nextQuoteId_; }

            /** @brief 把预览表格与源码位置配对：按表头文本顺序匹配，跳过代码块/引用块。 */
            void assignTableSources(const std::string& markdown)
            {
                const std::vector<MarkdownTableSource> sources = scanMarkdownTableSources(markdown);
                if (sources.empty())
                {
                    return;
                }

                std::size_t nextSource = 0;
                for (PreviewTableGrid& table : document_.tables)
                {
                    if (table.columnCount <= 0
                        || table.cells.size() < static_cast<std::size_t>(table.columnCount))
                    {
                        continue;
                    }
                    std::vector<std::wstring> header;
                    header.reserve(static_cast<std::size_t>(table.columnCount));
                    for (int column = 0; column < table.columnCount; ++column)
                    {
                        std::wstring text;
                        for (const PreviewRun& run : table.cells[static_cast<std::size_t>(column)].runs)
                        {
                            text += run.text;
                        }
                        header.push_back(normalizePreviewHeader(std::move(text)));
                    }

                    for (std::size_t index = nextSource; index < sources.size(); ++index)
                    {
                        if (sources[index].headerCells != header)
                        {
                            continue;
                        }
                        table.sourceStart = sources[index].start;
                        table.sourceEnd = sources[index].end;
                        nextSource = index + 1;
                        break;
                    }
                }
            }

            int enterBlock(MD_BLOCKTYPE type, void* detail)
            {
                if (hasFootnoteContext_)
                {
                    // 分块模式：脚注定义正文与文末汇总区统一由全局流程输出，这里整块跳过。
                    if (type == MD_BLOCK_FOOTNOTE_DEF_SECTION)
                    {
                        return 0;
                    }
                    if (type == MD_BLOCK_FOOTNOTE_DEF)
                    {
                        inFootnoteDef_ = true;
                        return 0;
                    }
                    if (inFootnoteDef_)
                    {
                        return 0;
                    }
                }
                switch (type)
                {
                case MD_BLOCK_QUOTE:
                    flushLine();
                    if (quoteDepth_ == 0)
                    {
                        // 顶层引用块与前方相邻内容之间始终保留空行间隔，避免紧贴正文或标题。
                        addBlankLine();
                        currentQuoteId_ = nextQuoteId_++;
                    }
                    else
                    {
                        // 嵌套引用与上一级引用内容之间保留一个空行，避免二级引用线紧贴上一级文字。
                        addBlankLine();
                    }
                    ++quoteDepth_;
                    break;
                case MD_BLOCK_UL:
                {
                    flushLine();
                    ListContext context;
                    context.ordered = false;
                    context.tight = true;
                    if (detail != nullptr)
                    {
                        const auto* listDetail = static_cast<const MD_BLOCK_UL_DETAIL*>(detail);
                        context.tight = listDetail->is_tight != 0;
                    }
                    lists_.push_back(context);
                    break;
                }
                case MD_BLOCK_OL:
                {
                    flushLine();
                    ListContext context;
                    context.ordered = true;
                    context.tight = true;
                    context.nextNumber = 1;
                    if (detail != nullptr)
                    {
                        const auto* listDetail = static_cast<const MD_BLOCK_OL_DETAIL*>(detail);
                        context.tight = listDetail->is_tight != 0;
                        context.nextNumber = static_cast<int>(listDetail->start);
                    }
                    lists_.push_back(context);
                    break;
                }
                case MD_BLOCK_LI:
                {
                    flushLine();
                    pendingListPrefix_ = buildListPrefix(detail);
                    break;
                }
                case MD_BLOCK_H:
                {
                    if (detail == nullptr)
                    {
                        startLine(PreviewLineStyle::PARAGRAPH, takePendingPrefix());
                        break;
                    }
                    const auto* heading = static_cast<const MD_BLOCK_H_DETAIL*>(detail);
                    startLine(headingStyle(heading->level), takePendingPrefix());
                    continuationPrefix_ = listTextIndent();
                    break;
                }
                case MD_BLOCK_P:
                {
                    const std::wstring prefix = takePendingPrefix();
                    const std::wstring actualPrefix = prefix.empty() ? listTextIndent() : prefix;
                    const PreviewLineStyle style = quoteDepth_ > 0
                        ? PreviewLineStyle::QUOTE
                        : (lists_.empty() ? PreviewLineStyle::PARAGRAPH : PreviewLineStyle::LIST_ITEM);
                    startLine(style, actualPrefix);
                    continuationPrefix_ = listTextIndent();
                    break;
                }
                case MD_BLOCK_CODE:
                {
                    flushLine();
                    addBlankLine();
                    codePending_.clear();
                    continuationPrefix_.clear();
                    codeLanguage_.clear();
                    pendingSourceStart_ = std::string::npos;
                    pendingSourceEnd_ = std::string::npos;
                    if (detail != nullptr)
                    {
                        const auto* codeDetail = static_cast<const MD_BLOCK_CODE_DETAIL*>(detail);
                        if (codeDetail->lang.text != nullptr && codeDetail->lang.size > 0)
                        {
                            codeLanguage_.assign(codeDetail->lang.text, codeDetail->lang.size);
                        }
                    }
                    // Mermaid 代码块：收集源码交给预览控件绘制流程图。
                    if (asciiLower(codeLanguage_) == "mermaid")
                    {
                        mermaidBlock_ = true;
                        mermaidSource_.clear();
                        inCode_ = false;
                        currentBlockId_ = -1;
                        break;
                    }
                    inCode_ = true;
                    codeFamily_ = familyFromLanguage(codeLanguage_);
                    codeInBlockComment_ = false;
                    currentBlockId_ = nextBlockId_++;
                    // 代码块左上角的语言标识行，让读者一眼看出语言类型
                    if (!codeLanguage_.empty())
                    {
                        std::wstring label = text::utf8ToWide(codeLanguage_);
                        const std::size_t separator = label.find_first_of(L" \t{,");
                        if (separator != std::wstring::npos)
                        {
                            label.resize(separator);
                        }
                        startLine(PreviewLineStyle::CODE, {});
                        PreviewInlineStyle labelStyle;
                        labelStyle.code = true;
                        labelStyle.codeLabel = true;
                        appendRun(label, labelStyle);
                        flushLine();
                    }
                    break;
                }
                case MD_BLOCK_HR:
                {
                    startLine(PreviewLineStyle::HORIZONTAL_RULE, takePendingPrefix());
                    PreviewInlineStyle style;
                    style.marker = true;
                    appendRun(L"\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500", style);
                    flushLine();
                    addBlankLine();
                    break;
                }
                case MD_BLOCK_TABLE:
                    flushLine();
                    addBlankLine();
                    inTable_ = true;
                    tableRows_.clear();
                    currentCells_.clear();
                    break;
                case MD_BLOCK_THEAD:
                    tableHeader_ = true;
                    break;
                case MD_BLOCK_TBODY:
                    tableHeader_ = false;
                    break;
                case MD_BLOCK_TR:
                    currentCells_.clear();
                    break;
                case MD_BLOCK_TH:
                case MD_BLOCK_TD:
                {
                    TableCell cell;
                    if (detail != nullptr)
                    {
                        const auto* cellDetail = static_cast<const MD_BLOCK_TD_DETAIL*>(detail);
                        cell.align = cellDetail->align;
                    }
                    currentCells_.push_back(std::move(cell));
                    break;
                }
                case MD_BLOCK_FOOTNOTE_DEF_SECTION:
                {
                    flushLine();
                    addBlankLine();
                    startLine(PreviewLineStyle::HORIZONTAL_RULE, {});
                    PreviewInlineStyle style;
                    style.marker = true;
                    appendRun(L"\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500", style);
                    flushLine();
                    addBlankLine();
                    break;
                }
                case MD_BLOCK_FOOTNOTE_DEF:
                {
                    flushLine();
                    int footnoteId = 1;
                    if (detail != nullptr)
                    {
                        const auto* definition = static_cast<const MD_BLOCK_FOOTNOTE_DEF_DETAIL*>(detail);
                        if (definition->id != 0)
                        {
                            footnoteId = static_cast<int>(definition->id);
                        }
                    }
                    // md4c 脚注定义正文直接以内联文本回调输出，不包裹 MD_BLOCK_P，
                    // 因此在进入定义时立即建立脚注行并写入编号前缀。
                    startLine(PreviewLineStyle::FOOTNOTE, {});
                    PreviewInlineStyle labelStyle;
                    labelStyle.footnoteRef = true;
                    appendRun(L"[" + std::to_wstring(footnoteId) + L"] ", labelStyle);
                    continuationPrefix_ = spaces(4);
                    break;
                }
                case MD_BLOCK_DOC:
                case MD_BLOCK_HTML:
                default:
                    break;
                }
                return 0;
            }

            /** @brief 分块模式下按全局首次引用顺序分配脚注编号（标签相同即同一脚注）。 */
            int globalFootnoteId(const std::wstring& label)
            {
                if (footnoteContext_.labelIds == nullptr || footnoteContext_.order == nullptr)
                {
                    return 1;
                }
                const auto found = footnoteContext_.labelIds->find(label);
                if (found != footnoteContext_.labelIds->end())
                {
                    return found->second;
                }
                const int id = static_cast<int>(footnoteContext_.labelIds->size()) + 1;
                footnoteContext_.labelIds->emplace(label, id);
                footnoteContext_.order->emplace_back(label, id);
                return id;
            }

            int leaveBlock(MD_BLOCKTYPE type, void* detail)
            {
                (void)detail;
                if (hasFootnoteContext_)
                {
                    if (type == MD_BLOCK_FOOTNOTE_DEF)
                    {
                        inFootnoteDef_ = false;
                        return 0;
                    }
                    if (type == MD_BLOCK_FOOTNOTE_DEF_SECTION || inFootnoteDef_)
                    {
                        return 0;
                    }
                }
                switch (type)
                {
                case MD_BLOCK_QUOTE:
                    flushLine();
                    if (quoteDepth_ > 0)
                    {
                        --quoteDepth_;
                    }
                    if (quoteDepth_ == 0)
                    {
                        currentQuoteId_ = -1;
                        addBlankLine();
                    }
                    else
                    {
                        // 嵌套引用结束时同样留出空行，与下一段上一级引用内容保持清晰间隔。
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_UL:
                case MD_BLOCK_OL:
                    flushLine();
                    if (!lists_.empty())
                    {
                        lists_.pop_back();
                    }
                    if (lists_.empty() && quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_LI:
                    flushLine();
                    pendingListPrefix_.clear();
                    pendingTaskCheckbox_ = false;
                    pendingTaskChecked_ = false;
                    if (!lists_.empty() && !lists_.back().tight)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_H:
                    // 标题后不再追加空行：标题自身行盒已含上下留白，紧邻正文可避免间距过大，
                    // 与主流 Markdown 渲染工具标题后的默认间距保持一致。
                    flushLine();
                    break;
                case MD_BLOCK_P:
                    flushLine();
                    if (lists_.empty() && quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_CODE:
                    if (mermaidBlock_)
                    {
                        flushLine();
                        mermaidBlock_ = false;
                        const int lineIndex = static_cast<int>(document_.lines.size());
                        PreviewLine placeholder;
                        placeholder.style = PreviewLineStyle::MERMAID;
                        placeholder.quoteId = currentQuoteId_;
                        placeholder.quoteDepth = quoteDepth_;
                        placeholder.runs.push_back({ L" ", PreviewInlineStyle{} });
                        document_.lines.push_back(std::move(placeholder));
                        PreviewMermaidBlock block;
                        block.line = lineIndex;
                        block.source = mermaidSource_;
                        if (nextMermaidRange_ < mermaidRanges_.size())
                        {
                            const MarkdownMermaidRange& range = mermaidRanges_[nextMermaidRange_++];
                            block.sourceStart = range.start;
                            block.sourceEnd = range.end;
                            block.contentStart = range.contentStart;
                            block.contentEnd = range.contentEnd;
                        }
                        document_.mermaid.push_back(std::move(block));
                        mermaidSource_.clear();
                        addBlankLine();
                        break;
                    }
                    if (!codePending_.empty())
                    {
                        emitCodeLine(codePending_);
                        codePending_.clear();
                    }
                    flushLine();
                    currentBlockId_ = -1;
                    inCode_ = false;
                    pendingSourceStart_ = std::string::npos;
                    pendingSourceEnd_ = std::string::npos;
                    if (lists_.empty() && quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_TABLE:
                    renderTableGrid();
                    inTable_ = false;
                    if (quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_TR:
                    if (!currentCells_.empty())
                    {
                        for (TableCell& cell : currentCells_)
                        {
                            finalizeTableCell(cell);
                        }
                        tableRows_.push_back({ std::move(currentCells_), tableHeader_ });
                        currentCells_.clear();
                    }
                    break;
                case MD_BLOCK_FOOTNOTE_DEF:
                    flushLine();
                    if (lists_.empty() && quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_FOOTNOTE_DEF_SECTION:
                    flushLine();
                    addBlankLine();
                    break;
                case MD_BLOCK_DOC:
                    flushLine();
                    break;
                default:
                    break;
                }
                return 0;
            }

            int enterSpan(MD_SPANTYPE type, void* detail)
            {
                (void)detail;
                if (hasFootnoteContext_ && inFootnoteDef_)
                {
                    // 脚注定义正文不输出；但其中的脚注引用仍需登记，保证编号顺序与整篇解析一致。
                    if (type == MD_SPAN_FOOTNOTE_REF && detail != nullptr)
                    {
                        const auto* refDetail = static_cast<const MD_SPAN_FOOTNOTE_REF_DETAIL*>(detail);
                        globalFootnoteId(normalizeFootnoteLabel(
                            text::utf8ToWide(attributeToString(refDetail->label))));
                    }
                    return 0;
                }
                switch (type)
                {
                case MD_SPAN_STRONG:
                    inlineStack_.push_back(InlineKind::STRONG);
                    break;
                case MD_SPAN_EM:
                    inlineStack_.push_back(InlineKind::EMPHASIS);
                    break;
                case MD_SPAN_CODE:
                    inlineStack_.push_back(InlineKind::CODE);
                    break;
                case MD_SPAN_A:
                {
                    inlineStack_.push_back(InlineKind::LINK);
                    LinkContext link;
                    if (detail != nullptr)
                    {
                        const auto* linkDetail = static_cast<const MD_SPAN_A_DETAIL*>(detail);
                        link.url = text::utf8ToWide(attributeToString(linkDetail->href));
                        link.title = text::utf8ToWide(attributeToString(linkDetail->title));
                    }
                    linkStack_.push_back(std::move(link));
                    break;
                }
                case MD_SPAN_DEL:
                    inlineStack_.push_back(InlineKind::STRIKETHROUGH);
                    break;
                case MD_SPAN_FOOTNOTE_REF:
                {
                    if (detail != nullptr)
                    {
                        const auto* refDetail = static_cast<const MD_SPAN_FOOTNOTE_REF_DETAIL*>(detail);
                        unsigned int id = refDetail->id != 0 ? refDetail->id : 1;
                        if (hasFootnoteContext_)
                        {
                            // 分块模式下 md4c 的块内编号只在本块有效，改用全局标签编号。
                            id = static_cast<unsigned int>(globalFootnoteId(normalizeFootnoteLabel(
                                text::utf8ToWide(attributeToString(refDetail->label)))));
                        }
                        PreviewInlineStyle style = inlineStyle();
                        style.footnoteRef = true;
                        // md4c 的引用标签通常直接指向输入缓冲区，编号与标签不一定同长。
                        const auto& label = refDetail->label;
                        std::size_t start = std::string::npos, end = std::string::npos;
                        if (markdown_ && label.text && markdown_->size() >= 3
                            && label.text >= markdown_->data() + 2
                            && label.text < markdown_->data() + markdown_->size())
                        {
                            const auto pos = static_cast<std::size_t>(label.text - markdown_->data());
                            if (pos + label.size < markdown_->size()
                                && markdown_->compare(pos - 2, 2, "[^") == 0
                                && (*markdown_)[pos + label.size] == ']')
                            {
                                start = pos - 2;
                                end = pos + label.size + 1;
                                noteSourceRange(markdown_->data() + start, static_cast<MD_SIZE>(end - start));
                            }
                        }
                        appendText(L"[" + std::to_wstring(id) + L"]", style, start, end);
                    }
                    break;
                }
                case MD_SPAN_IMG:
                    flushLine();
                    inImage_ = true;
                    pendingImageAlt_.clear();
                    pendingImageSrc_.clear();
                    pendingImageTitle_.clear();
                    if (detail != nullptr)
                    {
                        const auto* imageDetail = static_cast<const MD_SPAN_IMG_DETAIL*>(detail);
                        pendingImageSrc_ = attributeToString(imageDetail->src);
                        pendingImageTitle_ = attributeToString(imageDetail->title);
                    }
                    break;
                case MD_SPAN_LATEXMATH:
                    if (mathDepth_ == 0)
                    {
                        mathSource_.clear();
                    }
                    ++mathDepth_;
                    inlineStack_.push_back(InlineKind::MATH);
                    break;
                case MD_SPAN_LATEXMATH_DISPLAY:
                    flushLine();
                    startLine(PreviewLineStyle::MATH_DISPLAY, {});
                    if (mathDepth_ == 0)
                    {
                        mathSource_.clear();
                    }
                    ++mathDepth_;
                    displayMath_ = true;
                    inlineStack_.push_back(InlineKind::MATH);
                    break;
                default:
                    break;
                }
                return 0;
            }

            int leaveSpan(MD_SPANTYPE type, void* detail)
            {
                (void)detail;
                if (hasFootnoteContext_ && inFootnoteDef_)
                {
                    return 0;
                }
                switch (type)
                {
                case MD_SPAN_STRONG:
                case MD_SPAN_EM:
                case MD_SPAN_CODE:
                case MD_SPAN_DEL:
                    if (!inlineStack_.empty())
                    {
                        inlineStack_.pop_back();
                    }
                    break;
                case MD_SPAN_A:
                    if (!inlineStack_.empty())
                    {
                        inlineStack_.pop_back();
                    }
                    if (!linkStack_.empty())
                    {
                        linkStack_.pop_back();
                    }
                    break;
                case MD_SPAN_IMG:
                    if (inImage_)
                    {
                        inImage_ = false;
                        // 图片作为独立块插入：当前行（若有残留）先结束。
                        flushLine();
                        const int lineIndex = static_cast<int>(document_.lines.size());
                        PreviewLine placeholder;
                        placeholder.style = PreviewLineStyle::IMAGE;
                        placeholder.quoteId = currentQuoteId_;
                        placeholder.quoteDepth = quoteDepth_;
                        placeholder.runs.push_back({ L" ", PreviewInlineStyle{} });
                        document_.lines.push_back(std::move(placeholder));
                        document_.images.push_back({ lineIndex, pendingImageSrc_,
                            pendingImageTitle_, pendingImageAlt_ });
                        pendingImageSrc_.clear();
                        pendingImageTitle_.clear();
                        pendingImageAlt_.clear();
                        addBlankLine();
                    }
                    break;
                case MD_SPAN_LATEXMATH:
                case MD_SPAN_LATEXMATH_DISPLAY:
                    if (mathDepth_ > 0)
                    {
                        if (!inlineStack_.empty())
                        {
                            inlineStack_.pop_back();
                        }
                        --mathDepth_;
                        if (mathDepth_ == 0)
                        {
                            const bool isDisplayMath = type == MD_SPAN_LATEXMATH_DISPLAY
                                || displayMath_;
                            const std::wstring rawLatex = text::utf8ToWide(mathSource_);
                            const std::wstring rendered = renderLatexFormula(mathSource_);
                            mathSource_.clear();
                            PreviewInlineStyle style = inlineStyle();
                            style.math = true;
                            PreviewRun mathRun;
                            mathRun.text = rendered;
                            mathRun.style = style;
                            mathRun.mathSource = rawLatex;
                            mathRun.mathDisplay = isDisplayMath;
                            while (nextMathRange_ < mathRanges_.size()
                                && mathRanges_[nextMathRange_].display != isDisplayMath)
                            {
                                ++nextMathRange_;
                            }
                            if (nextMathRange_ < mathRanges_.size())
                            {
                                const MarkdownMathRange& range = mathRanges_[nextMathRange_++];
                                mathRun.mathSourceStart = range.start;
                                mathRun.mathSourceEnd = range.end;
                                mathRun.mathContentStart = range.contentStart;
                                mathRun.mathContentEnd = range.contentEnd;
                                mathRun.mathMultiline = range.multiline;
                            }
                            if (!linkStack_.empty())
                            {
                                mathRun.linkUrl = linkStack_.back().url;
                                mathRun.linkTitle = linkStack_.back().title;
                            }
                            if (isDisplayMath)
                            {
                                ensureLine();
                                current_.runs.push_back(std::move(mathRun));
                                flushLine();
                                addBlankLine();
                                displayMath_ = false;
                            }
                            else if (!rendered.empty() || !rawLatex.empty())
                            {
                                if (inTable_ && !currentCells_.empty())
                                {
                                    currentCells_.back().runs.push_back(std::move(mathRun));
                                }
                                else
                                {
                                    ensureLine();
                                    current_.runs.push_back(std::move(mathRun));
                                }
                            }
                        }
                    }
                    break;
                default:
                    break;
                }
                return 0;
            }

            int onText(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size)
            {
                if (text == nullptr || size == 0)
                {
                    return 0;
                }
                noteSourceRange(text, size);
                std::size_t textSourceStart = std::string::npos;
                std::size_t textSourceEnd = std::string::npos;
                if (markdown_ != nullptr && text >= markdown_->data()
                    && text < markdown_->data() + markdown_->size())
                {
                    textSourceStart = static_cast<std::size_t>(text - markdown_->data());
                    textSourceEnd = std::min(markdown_->size(),
                        textSourceStart + static_cast<std::size_t>(size));
                }

                if (hasFootnoteContext_ && inFootnoteDef_)
                {
                    // 分块模式下脚注定义正文不输出到当前分块（引用关系在 enterSpan 中登记）。
                    return 0;
                }
                const std::string raw(text, size);
                if (mermaidBlock_)
                {
                    if (type == MD_TEXT_CODE || type == MD_TEXT_NORMAL)
                    {
                        mermaidSource_ += raw;
                    }
                    return 0;
                }
                if (inImage_)
                {
                    switch (type)
                    {
                    case MD_TEXT_NULLCHAR:
                        return 0;
                    case MD_TEXT_HTML:
                        return 0;
                    case MD_TEXT_BR:
                    case MD_TEXT_SOFTBR:
                        pendingImageAlt_ += L' ';
                        return 0;
                    case MD_TEXT_ENTITY:
                        pendingImageAlt_ += text::utf8ToWide(decodeHtmlEntity(raw));
                        return 0;
                    default:
                        pendingImageAlt_ += text::utf8ToWide(raw);
                        return 0;
                    }
                }
                // md4c 的回调指针直接指向输入缓冲区，据此判断文本是否位于折叠块内部；
                // 折叠内容连同其中的空行一并跳过，避免折叠后与下一段之间留下大片空白。
                if (markdown_ != nullptr && text >= markdown_->data()
                    && text <= markdown_->data() + markdown_->size())
                {
                    const std::size_t offset = static_cast<std::size_t>(text - markdown_->data());
                    inCollapsedContent_ = false;
                    for (const auto& range : collapsedRanges_)
                    {
                        if (offset >= range.first && offset < range.second)
                        {
                            inCollapsedContent_ = true;
                            break;
                        }
                    }
                    if (inCollapsedContent_)
                    {
                        return 0;
                    }
                    justClosedCollapsed_ = false;
                    for (std::size_t closeOffset : collapsedCloseOffsets_)
                    {
                        if (closeOffset >= offset && closeOffset < offset + raw.size())
                        {
                            justClosedCollapsed_ = true;
                            break;
                        }
                    }
                }
                // md4c 的 NOHTML 模式可能把纯 HTML 片段按 MD_TEXT_HTML 或 MD_TEXT_NORMAL 送出；
                // 按出现顺序把 <summary> 与源码中的 <details> 偏移配对，供点击折叠使用。
                if (type == MD_TEXT_HTML || type == MD_TEXT_NORMAL)
                {
                    std::size_t search = 0;
                    while (true)
                    {
                        const std::size_t at = findAsciiTag(raw, "<summary", search);
                        if (at == std::string::npos)
                        {
                            break;
                        }
                        const std::size_t offset = nextSummaryOffset_ < summaryDetailsOffsets_.size()
                            ? summaryDetailsOffsets_[nextSummaryOffset_++] : std::string::npos;
                        pendingDetailsOffsets_.push_back(offset);
                        search = at + 8;
                    }
                }
                switch (type)
                {
                case MD_TEXT_NULLCHAR:
                    return 0;
                case MD_TEXT_HTML:
                    return 0;
                case MD_TEXT_BR:
                    if (inTable_)
                    {
                        appendTableText(L" ", inlineStyle());
                    }
                    else if (!inCode_)
                    {
                        const PreviewLineStyle style = currentStyle_;
                        flushLine();
                        startLine(style, continuationPrefix_);
                    }
                    return 0;
                case MD_TEXT_SOFTBR:
                    if (inTable_)
                    {
                        appendTableText(L" ", inlineStyle());
                    }
                    else if (!inCode_)
                    {
                        if (options_.preserveLineBreaks || isBoldOnlyCurrentLine())
                        {
                            // 编辑视图保留软换行，阅读视图只对独立的粗体标题断行。
                            const PreviewLineStyle style = currentStyle_;
                            flushLine();
                            startLine(style, continuationPrefix_);
                        }
                        else
                        {
                            // 软换行由渲染时的单个空格承载，源范围映射到对应换行符，
                            // 这样前后同风格 Run 仍可合并，同时点击偏移能落到正确的源行。
                            std::size_t breakStart = std::string::npos;
                            std::size_t breakEnd = std::string::npos;
                            for (auto it = current_.runs.rbegin();
                                it != current_.runs.rend(); ++it)
                            {
                                if (it->sourceEnd != std::string::npos)
                                {
                                    const std::size_t at = it->sourceEnd;
                                    if (markdown_ != nullptr && at < markdown_->size())
                                    {
                                        const std::string& source = *markdown_;
                                        std::size_t probe = at;
                                        if (source[probe] == '\r'
                                            && probe + 1 < source.size()
                                            && source[probe + 1] == '\n')
                                        {
                                            probe += 2;
                                        }
                                        else if (source[probe] == '\r' || source[probe] == '\n')
                                        {
                                            ++probe;
                                        }
                                        // 续行可能带引用前缀 / 列表缩进：把前缀一并计入软换行的
                                        // 源范围，使前后正文的 Run 源范围保持连续并可合并。
                                        while (probe < source.size())
                                        {
                                            std::size_t scan = probe;
                                            while (scan < source.size()
                                                && (source[scan] == ' ' || source[scan] == '\t'))
                                            {
                                                ++scan;
                                            }
                                            if (scan < source.size() && source[scan] == '>')
                                            {
                                                ++scan;
                                                if (scan < source.size()
                                                    && (source[scan] == ' ' || source[scan] == '\t'))
                                                {
                                                    ++scan;
                                                }
                                                probe = scan;
                                                continue;
                                            }
                                            probe = scan;
                                            break;
                                        }
                                        breakStart = at;
                                        breakEnd = probe;
                                    }
                                    break;
                                }
                            }
                            appendText(L" ", inlineStyle(), breakStart, breakEnd);
                        }
                    }
                    return 0;
                case MD_TEXT_CODE:
                    if (inCode_)
                    {
                        appendCodeBlock(raw);
                    }
                    else
                    {
                        PreviewInlineStyle style = inlineStyle();
                        style.code = true;
                        appendText(text::utf8ToWide(raw), style, textSourceStart, textSourceEnd);
                    }
                    return 0;
                case MD_TEXT_ENTITY:
                    appendNormalText(text::utf8ToWide(decodeHtmlEntity(raw)),
                        textSourceStart, textSourceEnd);
                    return 0;
                case MD_TEXT_LATEXMATH:
                    if (mathDepth_ > 0)
                    {
                        mathSource_ += raw;
                        return 0;
                    }
                    appendNormalText(text::utf8ToWide(raw), textSourceStart, textSourceEnd);
                    return 0;
                case MD_TEXT_NORMAL:
                default:
                    appendNormalText(text::utf8ToWide(raw), textSourceStart, textSourceEnd);
                    return 0;
                }
            }

        private:
            /** @brief 记录指向输入缓冲区的文本范围：当前行直接累计，代码行先寄存到换行输出时。 */
            void noteSourceRange(const MD_CHAR* text, MD_SIZE size)
            {
                if (markdown_ == nullptr || text == nullptr || size == 0)
                {
                    return;
                }
                const MD_CHAR* begin = markdown_->data();
                if (text < begin || text >= begin + markdown_->size())
                {
                    return;
                }
                const std::size_t start = static_cast<std::size_t>(text - begin);
                const std::size_t end = std::min(markdown_->size(), start + static_cast<std::size_t>(size));
                if (hasCurrent_)
                {
                    if (current_.sourceStart == std::string::npos || start < current_.sourceStart)
                    {
                        current_.sourceStart = start;
                    }
                    if (current_.sourceEnd == std::string::npos || end > current_.sourceEnd)
                    {
                        current_.sourceEnd = end;
                    }
                }
                else if (inCode_ || (!inTable_ && !mermaidBlock_))
                {
                    // 紧凑列表项 / 懒建立行：文本先于 startLine 到达，暂存为待建行的源范围。
                    if (pendingSourceStart_ == std::string::npos || start < pendingSourceStart_)
                    {
                        pendingSourceStart_ = start;
                    }
                    if (pendingSourceEnd_ == std::string::npos || end > pendingSourceEnd_)
                    {
                        pendingSourceEnd_ = end;
                    }
                }
            }

            static int enterBlockCallback(MD_BLOCKTYPE type, void* detail, void* userData)
            {
                return static_cast<PreviewBuilder*>(userData)->enterBlock(type, detail);
            }

            static int leaveBlockCallback(MD_BLOCKTYPE type, void* detail, void* userData)
            {
                return static_cast<PreviewBuilder*>(userData)->leaveBlock(type, detail);
            }

            static int enterSpanCallback(MD_SPANTYPE type, void* detail, void* userData)
            {
                return static_cast<PreviewBuilder*>(userData)->enterSpan(type, detail);
            }

            static int leaveSpanCallback(MD_SPANTYPE type, void* detail, void* userData)
            {
                return static_cast<PreviewBuilder*>(userData)->leaveSpan(type, detail);
            }

            static int textCallback(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* userData)
            {
                return static_cast<PreviewBuilder*>(userData)->onText(type, text, size);
            }

            PreviewLineStyle headingStyle(unsigned level) const
            {
                switch (level)
                {
                case 1:
                    return PreviewLineStyle::HEADING_1;
                case 2:
                    return PreviewLineStyle::HEADING_2;
                case 3:
                    return PreviewLineStyle::HEADING_3;
                case 4:
                    return PreviewLineStyle::HEADING_4;
                case 5:
                    return PreviewLineStyle::HEADING_5;
                case 6:
                default:
                    return PreviewLineStyle::HEADING_6;
                }
            }

            std::wstring quotePrefix() const
            {
                // 一级引用与嵌套引用共用同一主题样式（背景带与左侧引用线由界面统一绘制）；
                // 6 个空格作为引用块内的左侧内边距（与界面 14 DIP 外留白配合，使文字左右留白对称），
                // 每深入一层增加 5 个空格缩进，为嵌套引用自身的左侧引用线留出位置。
                return spaces(quoteDepth_ <= 1
                    ? 6 : 6 + static_cast<std::size_t>(quoteDepth_ - 1) * 5);
            }

            std::wstring listTextIndent() const
            {
                if (lists_.empty())
                {
                    return {};
                }
                // 每层缩进 2 个全角空格（等同 2 个中文字符宽度），续行再多 1 个以对齐标记后的正文。
                return wideSpaces((lists_.size() - 1) * 2 + 1);
            }

            std::wstring takePendingPrefix()
            {
                std::wstring prefix = std::move(pendingListPrefix_);
                pendingListPrefix_.clear();
                return prefix;
            }

            std::wstring buildListPrefix(void* detail)
            {
                if (lists_.empty())
                {
                    return {};
                }

                ListContext& list = lists_.back();
                // 每层缩进 2 个全角空格（等同 2 个中文字符宽度）。
                std::wstring prefix = wideSpaces((lists_.size() - 1) * 2);
                if (list.ordered)
                {
                    prefix += std::to_wstring(list.nextNumber++);
                    prefix += L". ";
                }
                else
                {
                    static constexpr const wchar_t* markers[] = {
                        L"\u2022 ", L"\u25E6 ", L"\u25AA "
                    };
                    prefix += markers[(lists_.size() - 1) % 3];
                }

                if (detail != nullptr)
                {
                    const auto* itemDetail = static_cast<const MD_BLOCK_LI_DETAIL*>(detail);
                    if (itemDetail->is_task != 0)
                    {
                        pendingTaskCheckbox_ = true;
                        pendingTaskChecked_ = itemDetail->task_mark == 'x' || itemDetail->task_mark == 'X';
                        pendingTaskOffset_ = static_cast<std::size_t>(itemDetail->task_mark_offset);
                    }
                }

                return prefix;
            }

            PreviewInlineStyle inlineStyle() const
            {
                PreviewInlineStyle style;
                for (InlineKind kind : inlineStack_)
                {
                    switch (kind)
                    {
                    case InlineKind::STRONG:
                        style.strong = true;
                        break;
                    case InlineKind::EMPHASIS:
                        style.emphasis = true;
                        break;
                    case InlineKind::CODE:
                        style.code = true;
                        break;
                    case InlineKind::LINK:
                        style.link = true;
                        break;
                    case InlineKind::STRIKETHROUGH:
                        style.strikethrough = true;
                        break;
                    case InlineKind::MATH:
                        style.math = true;
                        break;
                    }
                }
                return style;
            }

            void startLine(PreviewLineStyle style, const std::wstring& prefix)
            {
                flushLine();
                current_ = PreviewLine{};
                current_.style = style;
                current_.blockId = currentBlockId_;
                current_.quoteId = currentQuoteId_;
                current_.quoteDepth = quoteDepth_;
                // 代码块文本在 onText 阶段缓冲、换行时才 emitCodeLine：把先前记录的行源范围移交到新行。
                current_.sourceStart = pendingSourceStart_;
                current_.sourceEnd = pendingSourceEnd_;
                pendingSourceStart_ = std::string::npos;
                pendingSourceEnd_ = std::string::npos;
                currentStyle_ = style;
                hasCurrent_ = true;

                if (quoteDepth_ > 0)
                {
                    appendRun(quotePrefix(), markerStyle());
                }
                // 任务项以复选框代替列表圆点/编号，仅保留层级缩进。
                const std::wstring linePrefix = pendingTaskCheckbox_ ? listTextIndent() : prefix;
                if (!linePrefix.empty())
                {
                    appendRun(linePrefix, markerStyle());
                }
                if (pendingTaskCheckbox_)
                {
                    PreviewInlineStyle checkStyle;
                    checkStyle.taskCheckbox = true;
                    checkStyle.taskChecked = pendingTaskChecked_;
                    // 复选框由界面按固定尺寸矢量叠绘，占位符统一为六个空格（16px 方框 + 与正文的清晰间隔），
                    // 避免勾选前后因 ☑/☐ 字体回退度量不同导致整行字号或行高变大。
                    appendRun(spaces(6), checkStyle);
                    current_.taskMarkerOffset = pendingTaskOffset_;
                    pendingTaskCheckbox_ = false;
                    pendingTaskChecked_ = false;
                    pendingTaskOffset_ = std::string::npos;
                }
            }

            void flushLine()
            {
                if (!hasCurrent_)
                {
                    return;
                }

                if (current_.style != PreviewLineStyle::CODE)
                {
                    ApplyInlineExtensions(current_.runs, markdown_);
                    const std::size_t detailsOffset = pendingDetailsOffsets_.empty()
                        ? std::string::npos : pendingDetailsOffsets_.front();
                    const bool collapsed = detailsOffset != std::string::npos
                        && collapsedSet_.count(detailsOffset) > 0;
                    const bool summaryFound = ApplyDetailsTags(current_, collapsed);
                    if (summaryFound)
                    {
                        current_.detailsOffset = detailsOffset;
                        if (collapsed)
                        {
                            // 折叠标题后紧随的空行一并抑制，避免标题与下一段之间出现多余空行。
                            justClosedCollapsed_ = true;
                        }
                        if (!pendingDetailsOffsets_.empty())
                        {
                            pendingDetailsOffsets_.pop_front();
                        }
                    }
                }
                trimCurrentLine();
                bool checkedTaskLine = false;
                for (const PreviewRun& run : current_.runs)
                {
                    if (run.style.taskCheckbox && run.style.taskChecked)
                    {
                        checkedTaskLine = true;
                        break;
                    }
                }
                if (checkedTaskLine)
                {
                    // 已完成任务的正文统一加删除线，复选框与列表缩进标记本身保持不变。
                    for (PreviewRun& run : current_.runs)
                    {
                        if (!run.style.taskCheckbox && !run.style.marker)
                        {
                            run.style.strikethrough = true;
                        }
                    }
                }
                bool collapsedMarkerOnly = inCollapsedContent_;
                if (collapsedMarkerOnly)
                {
                    for (const PreviewRun& run : current_.runs)
                    {
                        if (!run.style.marker
                            && run.text.find_first_not_of(L" \t\u3000") != std::wstring::npos)
                        {
                            collapsedMarkerOnly = false;
                            break;
                        }
                    }
                }
                if (!collapsedMarkerOnly
                    && (!current_.runs.empty() || current_.style == PreviewLineStyle::CODE))
                {
                    document_.lines.push_back(std::move(current_));
                }
                current_ = PreviewLine{};
                hasCurrent_ = false;
            }

            void trimCurrentLine()
            {
                if (current_.style == PreviewLineStyle::CODE)
                {
                    return;
                }

                while (!current_.runs.empty())
                {
                    PreviewRun& last = current_.runs.back();
                    if (last.style.marker)
                    {
                        break;
                    }
                    const std::size_t end = last.text.find_last_not_of(L" \t");
                    if (end == std::wstring::npos)
                    {
                        current_.runs.pop_back();
                        continue;
                    }
                    if (end + 1 < last.text.size())
                    {
                        RunSourceMap sourceMap{ markdown_ };
                        last.sourceEnd = sourceMap.at(last, end + 1);
                        last.text.resize(end + 1);
                    }
                    break;
                }
            }

            void addBlankLine()
            {
                flushLine();
                if (inCollapsedContent_)
                {
                    return;
                }
                if (justClosedCollapsed_)
                {
                    // 折叠块结束后不再补空行，标题与下一段仅隔一行行距；
                    // 标志在下次文本回调时自动清除。
                    return;
                }
                if (document_.lines.empty() && !allowLeadingBlank_)
                {
                    return;
                }
                if (document_.lines.empty()
                    || document_.lines.back().style != PreviewLineStyle::BLANK)
                {
                    PreviewLine blank;
                    blank.style = PreviewLineStyle::BLANK;
                    blank.quoteId = currentQuoteId_;
                    blank.quoteDepth = quoteDepth_;
                    document_.lines.push_back(std::move(blank));
                }
            }

            void appendRun(std::wstring text, const PreviewInlineStyle& style,
                const std::wstring& linkUrl = {}, const std::wstring& linkTitle = {},
                std::size_t sourceStart = std::string::npos,
                std::size_t sourceEnd = std::string::npos)
            {
                if (text.empty())
                {
                    return;
                }
                PreviewRun candidate;
                candidate.text = std::move(text);
                candidate.style = style;
                candidate.linkUrl = linkUrl;
                candidate.linkTitle = linkTitle;
                candidate.sourceStart = sourceStart;
                candidate.sourceEnd = sourceEnd;
                if (!current_.runs.empty() && CanMergePreviewRun(current_.runs.back(), candidate))
                {
                    current_.runs.back().text += candidate.text;
                    MergePreviewRunSource(current_.runs.back(), candidate);
                }
                else
                {
                    current_.runs.push_back(std::move(candidate));
                }
            }

            /** @brief 当前行除前缀与空白外是否只含粗体文本（用作独立标题行）。 */
            bool isBoldOnlyCurrentLine() const
            {
                if (!hasCurrent_ || current_.runs.empty())
                {
                    return false;
                }
                bool hasContent = false;
                for (const PreviewRun& run : current_.runs)
                {
                    if (run.style.marker
                        || run.text.find_first_not_of(L" \t\u3000") == std::wstring::npos)
                    {
                        continue;
                    }
                    if (!run.style.strong)
                    {
                        return false;
                    }
                    hasContent = true;
                }
                return hasContent;
            }

            void ensureLine()
            {
                if (hasCurrent_)
                {
                    return;
                }

                const PreviewLineStyle style = quoteDepth_ > 0
                    ? PreviewLineStyle::QUOTE
                    : (lists_.empty() ? PreviewLineStyle::PARAGRAPH : PreviewLineStyle::LIST_ITEM);
                std::wstring prefix = takePendingPrefix();
                if (prefix.empty())
                {
                    prefix = listTextIndent();
                }
                startLine(style, prefix);
                continuationPrefix_ = listTextIndent();
            }

            void appendText(std::wstring text, const PreviewInlineStyle& style,
                std::size_t sourceStart = std::string::npos,
                std::size_t sourceEnd = std::string::npos)
            {
                if (inTable_)
                {
                    appendTableText(std::move(text), style);
                    return;
                }
                ensureLine();
                if (!linkStack_.empty())
                {
                    appendRun(std::move(text), style, linkStack_.back().url,
                        linkStack_.back().title, sourceStart, sourceEnd);
                }
                else
                {
                    appendRun(std::move(text), style, {}, {}, sourceStart, sourceEnd);
                }
            }

            void appendNormalText(std::wstring text,
                std::size_t sourceStart = std::string::npos,
                std::size_t sourceEnd = std::string::npos)
            {
                appendText(std::move(text), inlineStyle(), sourceStart, sourceEnd);
            }

            void appendTableText(std::wstring text, const PreviewInlineStyle& style)
            {
                if (!inTable_ || currentCells_.empty() || text.empty())
                {
                    return;
                }
                std::vector<PreviewRun>& runs = currentCells_.back().runs;
                PreviewRun candidate;
                candidate.text = std::move(text);
                candidate.style = style;
                if (!linkStack_.empty())
                {
                    candidate.linkUrl = linkStack_.back().url;
                    candidate.linkTitle = linkStack_.back().title;
                }
                if (!runs.empty() && CanMergePreviewRun(runs.back(), candidate))
                {
                    runs.back().text += candidate.text;
                }
                else
                {
                    runs.push_back(std::move(candidate));
                }
            }

            void appendCodeBlock(const std::string& raw)
            {
                // md4c 会把缩进、行内容与换行符拆成多次 MD_TEXT_CODE 回调：
                // 先累积当前行，遇到换行再整行高亮输出，避免把单独的 "\n" 变成空行。
                for (const char ch : raw)
                {
                    if (ch == '\n')
                    {
                        emitCodeLine(codePending_);
                        codePending_.clear();
                    }
                    else if (ch != '\r')
                    {
                        codePending_.push_back(ch);
                    }
                }
            }

            void emitCodeLine(const std::string& rawLine)
            {
                const std::wstring wide = text::utf8ToWide(rawLine);
                startLine(PreviewLineStyle::CODE, {});
                PreviewInlineStyle codeStyle;
                codeStyle.code = true;
                appendRun(L"  ", codeStyle);
                for (const CodeToken& token : highlightCodeLine(wide, codeFamily_,
                    codeInBlockComment_))
                {
                    PreviewInlineStyle tokenStyle;
                    tokenStyle.code = true;
                    switch (token.kind)
                    {
                    case CodeTokenKind::KEYWORD:
                        tokenStyle.codeKeyword = true;
                        break;
                    case CodeTokenKind::STRING:
                        tokenStyle.codeString = true;
                        break;
                    case CodeTokenKind::COMMENT:
                        tokenStyle.codeComment = true;
                        break;
                    case CodeTokenKind::NUMBER:
                        tokenStyle.codeNumber = true;
                        break;
                    case CodeTokenKind::PROPERTY:
                        tokenStyle.codeProperty = true;
                        break;
                    case CodeTokenKind::NORMAL:
                    default:
                        break;
                    }
                    appendRun(token.text, tokenStyle);
                }
                flushLine();
            }

            /** @brief 把收集到的表格单元格按显示宽度渲染为带横纵分割线的网格。 */
            /** @brief 剥离单元格末尾的隐形合并标记，换算跨行/跨列数。 */
            void finalizeTableCell(TableCell& cell)
            {
                ApplyInlineExtensions(cell.runs, nullptr);
                int horizontal = 0;
                int vertical = 0;
                bool stopped = false;
                for (auto it = cell.runs.rbegin(); it != cell.runs.rend() && !stopped; ++it)
                {
                    for (auto ch = it->text.rbegin(); ch != it->text.rend(); ++ch)
                    {
                        if (*ch == L'\u2063')
                        {
                            ++horizontal;
                        }
                        else if (*ch == L'\u2062')
                        {
                            ++vertical;
                        }
                        else
                        {
                            stopped = true;
                            break;
                        }
                    }
                }

                int remaining = horizontal + vertical;
                for (auto it = cell.runs.rbegin(); it != cell.runs.rend() && remaining > 0; ++it)
                {
                    while (!it->text.empty() && remaining > 0)
                    {
                        const wchar_t ch = it->text.back();
                        if (ch == L'\u2063' || ch == L'\u2062')
                        {
                            it->text.pop_back();
                            --remaining;
                        }
                        else
                        {
                            break;
                        }
                    }
                    if (!it->text.empty())
                    {
                        break;
                    }
                }
                cell.hspan = 1 + horizontal;
                cell.vspan = 1 + vertical;
            }

            /** @brief 把收集到的表格单元格渲染为文本行，并输出矢量网格描述。 */
            void renderTableGrid()
            {
                if (tableRows_.empty())
                {
                    return;
                }

                const int rowCount = static_cast<int>(tableRows_.size());
                int columns = 0;
                for (const TableRow& row : tableRows_)
                {
                    // 源表格每行列数即网格列数（合并单元格的占位单元格同样计入）
                    columns = std::max(columns, static_cast<int>(row.cells.size()));
                }
                if (columns == 0)
                {
                    tableRows_.clear();
                    return;
                }

                struct Anchor
                {
                    int row = 0;
                    int column = 0;
                    int hspan = 1;
                    int vspan = 1;
                    const TableCell* cell = nullptr;
                };

                std::vector<Anchor> anchors;
                std::vector<std::vector<int>> owner(static_cast<std::size_t>(rowCount),
                    std::vector<int>(static_cast<std::size_t>(columns), -1));

                for (int r = 0; r < rowCount; ++r)
                {
                    const TableRow& row = tableRows_[static_cast<std::size_t>(r)];
                    std::size_t cellIndex = 0;
                    int column = 0;
                    while (column < columns)
                    {
                        if (owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(column)] >= 0)
                        {
                            // 被上方纵向合并覆盖的占位单元格
                            if (cellIndex < row.cells.size())
                            {
                                ++cellIndex;
                            }
                            ++column;
                            continue;
                        }

                        Anchor anchor;
                        anchor.row = r;
                        anchor.column = column;
                        if (cellIndex < row.cells.size())
                        {
                            anchor.cell = &row.cells[cellIndex];
                            anchor.hspan = std::clamp(anchor.cell->hspan, 1, columns - column);
                            anchor.vspan = std::clamp(anchor.cell->vspan, 1, rowCount - r);
                            cellIndex += static_cast<std::size_t>(anchor.hspan);
                        }

                        const int id = static_cast<int>(anchors.size());
                        anchors.push_back(anchor);
                        for (int rr = r; rr < r + anchor.vspan; ++rr)
                        {
                            for (int cc = column; cc < column + anchor.hspan; ++cc)
                            {
                                owner[static_cast<std::size_t>(rr)][static_cast<std::size_t>(cc)] = id;
                            }
                        }
                        column += anchor.hspan;
                    }
                }

                // 列宽以 1/5 格为单位，最小 3 格，保证空格子也有可见宽度
                std::vector<int> widths(static_cast<std::size_t>(columns), 3 * kTableCellUnits);
                auto contentWidth = [](const TableCell* cell)
                {
                    int width = 0;
                    if (cell != nullptr)
                    {
                        for (const PreviewRun& run : cell->runs)
                        {
                            // displayWidth 已以 1/kTableCellUnits 格为单位返回
                            width += static_cast<int>(displayWidth(run.text));
                        }
                    }
                    return width;
                };

                for (const Anchor& anchor : anchors)
                {
                    if (anchor.hspan == 1)
                    {
                        widths[static_cast<std::size_t>(anchor.column)] = std::max(
                            widths[static_cast<std::size_t>(anchor.column)],
                            contentWidth(anchor.cell));
                    }
                }

                // 合并单元格横跨的列宽之和：相邻列之间无分隔字符，直接累加即可
                auto spanWidth = [&widths](int column, int hspan)
                {
                    int total = 0;
                    for (int k = column; k < column + hspan; ++k)
                    {
                        // 每个单元格左右各保留 2 格内边距
                        total += widths[static_cast<std::size_t>(k)] + 2 * kTableCellPad;
                    }
                    return total;
                };

                for (int pass = 0; pass < 6; ++pass)
                {
                    bool changed = false;
                    for (const Anchor& anchor : anchors)
                    {
                        if (anchor.hspan <= 1)
                        {
                            continue;
                        }
                        const int needed = contentWidth(anchor.cell);
                        // 可用内容宽度 = 合并单元格宽度扣除左右各 2 格的内边距
                        const int available = spanWidth(anchor.column, anchor.hspan)
                            - 2 * kTableCellPad;
                        if (needed <= available)
                        {
                            continue;
                        }
                        const int deficit = needed - available;
                        const int share = deficit / anchor.hspan;
                        for (int k = 0; k < anchor.hspan; ++k)
                        {
                            widths[static_cast<std::size_t>(anchor.column + k)] += share;
                        }
                        widths[static_cast<std::size_t>(anchor.column + anchor.hspan - 1)] +=
                            deficit - share * anchor.hspan;
                        changed = true;
                    }
                    if (!changed)
                    {
                        break;
                    }
                }

                // 归一化列宽：把每列补成整格（kTableCellUnits 的倍数）后再补内边距，
                // 保证同一列在任意行都占用完全相同的格数，避免小数残差逐列累积导致错位。
                for (int c = 0; c < columns; ++c)
                {
                    const int cellUnits = widths[static_cast<std::size_t>(c)] + 2 * kTableCellPad;
                    const int rounded = ((cellUnits + kTableCellUnits - 1) / kTableCellUnits)
                        * kTableCellUnits;
                    widths[static_cast<std::size_t>(c)] = rounded - 2 * kTableCellPad;
                }

                // 列边界（等宽单元的兜底估算）：单元格 = "  " + 内容 + "  "
                const int prefixChars = quoteDepth_ > 0 ? static_cast<int>(quotePrefix().size()) : 0;
                std::vector<int> columnCells(static_cast<std::size_t>(columns) + 1, 0);
                for (int c = 0; c < columns; ++c)
                {
                    columnCells[static_cast<std::size_t>(c) + 1] = columnCells[static_cast<std::size_t>(c)]
                        + (widths[static_cast<std::size_t>(c)] + 2 * kTableCellPad) / kTableCellUnits;
                }

                // 边框可见性：合并单元格内部不画线，其余位置保证线段连续贯通。
                std::vector<unsigned char> horizontal(
                    static_cast<std::size_t>(rowCount + 1) * static_cast<std::size_t>(columns), 1);
                for (int r = 1; r < rowCount; ++r)
                {
                    for (int c = 0; c < columns; ++c)
                    {
                        horizontal[static_cast<std::size_t>(r) * columns + c] =
                            owner[static_cast<std::size_t>(r - 1)][static_cast<std::size_t>(c)]
                                != owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] ? 1 : 0;
                    }
                }
                std::vector<unsigned char> vertical(static_cast<std::size_t>(rowCount)
                    * static_cast<std::size_t>(columns + 1), 1);
                for (int r = 0; r < rowCount; ++r)
                {
                    for (int j = 1; j < columns; ++j)
                    {
                        vertical[static_cast<std::size_t>(r) * (columns + 1) + j] =
                            owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(j - 1)]
                                != owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(j)] ? 1 : 0;
                    }
                }

                const int firstLine = static_cast<int>(document_.lines.size());
                int headerRows = 0;
                while (headerRows < rowCount && tableRows_[static_cast<std::size_t>(headerRows)].header)
                {
                    ++headerRows;
                }

                // 逐行记录每列边界的字符索引：各行按格数用空格补齐，字符数却各不相同，
                // 界面必须按本行的索引定位线条，单元格内容才不会串到相邻列。
                std::vector<int> rowCellChars;
                rowCellChars.reserve(static_cast<std::size_t>(rowCount)
                    * static_cast<std::size_t>(columns + 1));

                auto appendRow = [&](int r)
                {
                    const TableRow& row = tableRows_[static_cast<std::size_t>(r)];
                    PreviewLine line;
                    line.style = row.header ? PreviewLineStyle::TABLE_HEADER : PreviewLineStyle::TABLE;
                    line.quoteId = currentQuoteId_;
                    line.quoteDepth = quoteDepth_;
                    if (quoteDepth_ > 0)
                    {
                        line.runs.push_back({ quotePrefix(), markerStyle() });
                    }

                    const PreviewInlineStyle padStyle;
                    int charCursor = 0;
                    rowCellChars.push_back(charCursor);

                    for (int column = 0; column < columns;)
                    {
                        const int id = owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(column)];
                        int hspan = 1;
                        if (id < 0)
                        {
                            // 被纵向合并覆盖的占位单元格：只补空格
                            const int emptyCells = widths[static_cast<std::size_t>(column)]
                                / kTableCellUnits;
                            line.runs.push_back({ spaces(2), padStyle });
                            line.runs.push_back({ spaces(static_cast<std::size_t>(emptyCells)),
                                padStyle });
                            line.runs.push_back({ spaces(2), padStyle });
                            charCursor += emptyCells + 4;
                            ++column;
                        }
                        else
                        {
                            const Anchor& anchor = anchors[static_cast<std::size_t>(id)];
                            hspan = anchor.hspan;
                            const int interior = spanWidth(column, hspan) - 2 * kTableCellPad;
                            if (anchor.row != r)
                            {
                                // 纵向合并的延续行：内容区留白
                                const int blank = (interior + 2 * kTableCellPad) / kTableCellUnits;
                                line.runs.push_back({ spaces(static_cast<std::size_t>(blank)),
                                    padStyle });
                                charCursor += blank;
                            }
                            else
                            {
                                std::vector<PreviewRun> content;
                                int used = 0;
                                int contentChars = 0;
                                if (anchor.cell != nullptr)
                                {
                                    for (const PreviewRun& run : anchor.cell->runs)
                                    {
                                        if (run.text.empty())
                                        {
                                            continue;
                                        }
                                        used += static_cast<int>(displayWidth(run.text));
                                        contentChars += static_cast<int>(run.text.size());
                                        content.push_back(run);
                                    }
                                }

                                // 默认左对齐（与标准 Markdown 一致）：同一列各行文字起点严格一致
                                const int padCells = std::max(0, interior - used) / kTableCellUnits;
                                const MD_ALIGN align = anchor.cell != nullptr
                                    ? anchor.cell->align
                                    : MD_ALIGN_DEFAULT;
                                int leftPad = 0;
                                int rightPad = padCells;
                                if (align == MD_ALIGN_CENTER)
                                {
                                    leftPad = padCells / 2;
                                    rightPad = padCells - leftPad;
                                }
                                else if (align == MD_ALIGN_RIGHT)
                                {
                                    leftPad = padCells;
                                    rightPad = 0;
                                }

                                line.runs.push_back({ spaces(2), padStyle });
                                if (leftPad > 0)
                                {
                                    line.runs.push_back({ spaces(static_cast<std::size_t>(leftPad)),
                                        padStyle });
                                }
                                for (PreviewRun& run : content)
                                {
                                    line.runs.push_back(std::move(run));
                                }
                                if (rightPad > 0)
                                {
                                    line.runs.push_back({ spaces(static_cast<std::size_t>(rightPad)),
                                        padStyle });
                                }
                                line.runs.push_back({ spaces(2), padStyle });
                                charCursor += 2 + leftPad + contentChars + rightPad + 2;
                            }
                            column += hspan;
                        }

                        for (int k = 0; k < hspan; ++k)
                        {
                            rowCellChars.push_back(charCursor);
                        }
                    }

                    document_.lines.push_back(std::move(line));
                };

                for (int r = 0; r < rowCount; ++r)
                {
                    appendRow(r);
                }

                PreviewTableGrid grid;
                grid.firstLine = firstLine;
                grid.rowCount = rowCount;
                grid.headerRows = headerRows;
                grid.columnCount = columns;
                grid.prefixChars = prefixChars;
                grid.columnCells = std::move(columnCells);
                grid.rowCellChars = std::move(rowCellChars);
                grid.horizontal = std::move(horizontal);
                grid.vertical = std::move(vertical);

                // 结构化单元格：界面据此按 forest 主题重绘表格，并计算追加按钮位置。
                grid.cells.assign(static_cast<std::size_t>(rowCount)
                    * static_cast<std::size_t>(columns), PreviewTableCell{});
                for (int r = 0; r < rowCount; ++r)
                {
                    for (int c = 0; c < columns; ++c)
                    {
                        PreviewTableCell& cell = grid.cells[static_cast<std::size_t>(r)
                            * static_cast<std::size_t>(columns) + static_cast<std::size_t>(c)];
                        const int id = owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)];
                        if (id < 0)
                        {
                            cell.covered = true;
                            continue;
                        }
                        const Anchor& anchor = anchors[static_cast<std::size_t>(id)];
                        cell.alignment = previewAlignment(anchor.cell != nullptr
                            ? anchor.cell->align
                            : MD_ALIGN_DEFAULT);
                        cell.hspan = anchor.hspan;
                        cell.vspan = anchor.vspan;
                        cell.covered = anchor.row != r || anchor.column != c;
                        if (!cell.covered && anchor.cell != nullptr)
                        {
                            cell.runs = anchor.cell->runs;
                        }
                    }
                }
                document_.tables.push_back(std::move(grid));

                tableRows_.clear();
                tableHeader_ = false;
            }

            PreviewDocument document_;
            PreviewLine current_;
            PreviewLineStyle currentStyle_ = PreviewLineStyle::PARAGRAPH;
            MarkdownRenderOptions options_;
            bool hasCurrent_ = false;
            /** @brief 代码块中尚未换行输出的源文本范围。 */
            std::size_t pendingSourceStart_ = std::string::npos;
            std::size_t pendingSourceEnd_ = std::string::npos;
            bool allowLeadingBlank_ = false;
            bool inCode_ = false;
            bool inTable_ = false;
            bool tableHeader_ = false;
            bool pendingTaskCheckbox_ = false;
            bool pendingTaskChecked_ = false;
            std::size_t pendingTaskOffset_ = std::string::npos;
            std::string codeLanguage_;
            std::string codePending_;
            CodeFamily codeFamily_ = CodeFamily::NONE;
            bool codeInBlockComment_ = false;
            int nextBlockId_ = 1;
            int currentBlockId_ = -1;
            int nextQuoteId_ = 1;
            int currentQuoteId_ = -1;
            int quoteDepth_ = 0;
            std::vector<std::size_t> summaryDetailsOffsets_;
            std::size_t nextSummaryOffset_ = 0;
            std::unordered_set<std::size_t> collapsedSet_;
            std::vector<std::pair<std::size_t, std::size_t>> collapsedRanges_;
            std::unordered_set<std::size_t> collapsedCloseOffsets_;
            std::deque<std::size_t> pendingDetailsOffsets_;
            const std::string* markdown_ = nullptr;
            bool inCollapsedContent_ = false;
            bool justClosedCollapsed_ = false;
            int mathDepth_ = 0;
            bool displayMath_ = false;
            std::string mathSource_;
            std::vector<MarkdownMathRange> mathRanges_;
            std::size_t nextMathRange_ = 0;
            std::vector<MarkdownMermaidRange> mermaidRanges_;
            std::size_t nextMermaidRange_ = 0;
            bool inImage_ = false;
            std::string pendingImageSrc_;
            std::string pendingImageTitle_;
            std::wstring pendingImageAlt_;
            bool mermaidBlock_ = false;
            std::string mermaidSource_;
            std::wstring pendingListPrefix_;
            std::wstring continuationPrefix_;
            std::vector<TableCell> currentCells_;
            std::vector<TableRow> tableRows_;
            std::vector<ListContext> lists_;
            std::vector<InlineKind> inlineStack_;
            std::vector<LinkContext> linkStack_;
            bool hasFootnoteContext_ = false;
            FootnoteContext footnoteContext_;
            bool inFootnoteDef_ = false;
            std::string footnoteRefsBuffer_;
        };
    }

    namespace
    {
        // md4c 不为段落间的空行发出回调。按真实行首恢复空行，并复用相邻的排版间隔。
        // 用零长度源码范围标记可编辑的空段落，区别于解析器生成的装饰性 BLANK。
        void restoreEditableLines(PreviewDocument& doc, const std::string& source, bool lastChunk)
        {
            std::vector<PreviewLine> lines;
            lines.reserve(doc.lines.size());
            std::vector<int> indices(doc.lines.size());
            std::size_t scanned = 0;
            auto restoreBefore = [&](std::size_t end, bool includeEnd)
            {
                if (end < scanned || end > source.size()) return;
                std::vector<std::size_t> starts;
                if (includeEnd) starts.push_back(end);
                while (end > scanned && source[end - 1] == '\n')
                {
                    std::size_t pos = end - 1;
                    if (pos > 0 && source[pos - 1] == '\r') --pos;
                    while (pos > scanned && (source[pos - 1] == ' ' || source[pos - 1] == '\t')) --pos;
                    if (pos && source[pos - 1] != '\n') break;
                    starts.push_back(pos);
                    end = pos;
                }
                if (starts.empty()) return;
                if (!lines.empty() && lines.back().style == PreviewLineStyle::BLANK
                    && lines.back().runs.empty()) lines.pop_back();
                for (auto it = starts.rbegin(); it != starts.rend(); ++it)
                {
                    PreviewLine blank;
                    blank.sourceStart = blank.sourceEnd = *it;
                    lines.push_back(std::move(blank));
                }
            };

            for (std::size_t i = 0; i < doc.lines.size(); ++i)
            {
                auto& line = doc.lines[i];
                if (line.sourceStart != std::string::npos && line.sourceStart < source.size()
                    && line.sourceStart >= scanned)
                {
                    const auto prev = line.sourceStart ? source.rfind('\n', line.sourceStart - 1)
                                                       : std::string::npos;
                    const auto start = prev == std::string::npos ? 0 : prev + 1;
                    // 围栏内的空行已有专门的代码行，不能重复插入。
                    if (line.style != PreviewLineStyle::CODE) restoreBefore(start, false);
                    scanned = line.sourceStart + 1;
                }
                indices[i] = static_cast<int>(lines.size());
                lines.push_back(std::move(line));
            }
            if (source.empty() || source.back() == '\n')
                restoreBefore(source.size(), lastChunk);
            // 末尾没有换行符的表格也提供可落笔的位置，方向键本身不修改文档。
            if (lastChunk && !source.empty() && source.back() != '\n' && !doc.tables.empty()
                && doc.tables.back().sourceEnd == source.size())
            {
                PreviewLine blank;
                blank.sourceStart = blank.sourceEnd = source.size();
                lines.push_back(std::move(blank));
            }
            doc.lines = std::move(lines);
            for (auto& table : doc.tables) table.firstLine = indices.at(table.firstLine);
            for (auto& image : doc.images) image.line = indices.at(image.line);
            for (auto& block : doc.mermaid) block.line = indices.at(block.line);
        }
    }

    PreviewDocument buildMarkdownPreview(const std::string& utf8Markdown,
        const MarkdownRenderOptions& options)
    {
        PreviewBuilder builder(options);
        auto doc = builder.build(utf8Markdown);
        if (options.preserveLineBreaks) restoreEditableLines(doc, utf8Markdown, true);
        return doc;
    }

    namespace
    {
        /** @brief 按行拆分源码（保留行首尾字节位置，去掉行尾 '\r'）。 */
        struct FootnoteLineSpan
        {
            std::size_t start = 0;
            std::size_t end = 0;
            std::size_t next = 0;
        };

        std::vector<FootnoteLineSpan> splitFootnoteLines(const std::string& text)
        {
            std::vector<FootnoteLineSpan> lines;
            std::size_t pos = 0;
            while (pos < text.size())
            {
                FootnoteLineSpan line;
                line.start = pos;
                const std::size_t nl = text.find('\n', pos);
                line.end = nl == std::string::npos ? text.size() : nl;
                line.next = nl == std::string::npos ? text.size() : nl + 1;
                lines.push_back(line);
                if (nl == std::string::npos)
                {
                    break;
                }
                pos = nl + 1;
            }
            return lines;
        }

        std::string_view footnoteLineView(const std::string& text, const FootnoteLineSpan& line)
        {
            std::size_t len = line.end - line.start;
            if (len > 0 && text[line.start + len - 1] == '\r')
            {
                --len;
            }
            return std::string_view(text.data() + line.start, len);
        }

        /** @brief 逐字符读取 UTF-8 代码点（不校验合法性，用于脚注标签归一化）。 */
        std::size_t decodeUtf8CodePoint(std::string_view s, std::size_t i, char32_t& out)
        {
            const unsigned char c0 = static_cast<unsigned char>(s[i]);
            if (c0 < 0x80)
            {
                out = c0;
                return 1;
            }
            std::size_t len = 1;
            char32_t value = 0;
            if ((c0 & 0xE0) == 0xC0)
            {
                len = 2;
                value = c0 & 0x1F;
            }
            else if ((c0 & 0xF0) == 0xE0)
            {
                len = 3;
                value = c0 & 0x0F;
            }
            else if ((c0 & 0xF8) == 0xF0)
            {
                len = 4;
                value = c0 & 0x07;
            }
            else
            {
                out = c0;
                return 1;
            }
            if (i + len > s.size())
            {
                out = c0;
                return 1;
            }
            for (std::size_t k = 1; k < len; ++k)
            {
                const unsigned char ck = static_cast<unsigned char>(s[i + k]);
                if ((ck & 0xC0) != 0x80)
                {
                    out = c0;
                    return 1;
                }
                value = (value << 6) | (ck & 0x3F);
            }
            out = value;
            return len;
        }

        bool isFootnoteLabelSpace(char32_t c)
        {
            return c == U' ' || c == U'\t' || c == U'\n' || c == U'\r' || c == U'\f'
                || c == 0x00A0 || c == 0x3000;
        }

        /** @brief 解析脚注标签（去掉外层方括号，支持 [^label] 形式），返回标签原始文本。 */
        bool parseFootnoteLabelAt(std::string_view line, std::size_t bracketPos,
            std::size_t& labelEnd)
        {
            if (bracketPos + 2 >= line.size() || line[bracketPos] != '['
                || line[bracketPos + 1] != '^')
            {
                return false;
            }
            const std::size_t begin = bracketPos + 2;
            std::size_t i = begin;
            while (i < line.size())
            {
                if (line[i] == ']' && i > begin)
                {
                    labelEnd = i;
                    return true;
                }
                if (line[i] == '[')
                {
                    return false;
                }
                ++i;
            }
            return false;
        }

        /** @brief 去除行首缩进（最多 maxSpaces 个空格，tab 按 4 空格计），返回去掉的字符数与列宽。 */
        std::size_t stripLeadingIndent(std::string_view line, std::size_t maxSpaces,
            std::size_t& outColumns)
        {
            std::size_t i = 0;
            std::size_t columns = 0;
            while (i < line.size())
            {
                const char ch = line[i];
                std::size_t width = 0;
                if (ch == ' ')
                {
                    width = 1;
                }
                else if (ch == '\t')
                {
                    width = 4 - (columns % 4);
                }
                else
                {
                    break;
                }
                if (columns + width > maxSpaces)
                {
                    break;
                }
                columns += width;
                ++i;
            }
            outColumns = columns;
            return i;
        }
    }

    std::wstring normalizeFootnoteLabel(const std::wstring& label)
    {
        std::wstring result;
        bool pendingSpace = false;
        for (const wchar_t wc : label)
        {
            if (wc == L' ' || wc == L'\t' || wc == L'\n' || wc == L'\r' || wc == L'\f'
                || wc == 0x00A0 || wc == 0x3000)
            {
                if (!result.empty())
                {
                    pendingSpace = true;
                }
                continue;
            }
            if (pendingSpace)
            {
                result += L' ';
                pendingSpace = false;
            }
            wchar_t lowered = wc;
            if (lowered >= L'A' && lowered <= L'Z')
            {
                lowered = static_cast<wchar_t>(lowered - L'A' + L'a');
            }
            result += lowered;
        }
        return result;
    }

    std::vector<MarkdownFootnoteSpan> scanMarkdownFootnoteDefinitions(
        const std::string& utf8Markdown, std::vector<MarkdownFootnoteDef>& defs)
    {
        std::vector<MarkdownFootnoteSpan> spans;
        defs.clear();
        const std::vector<FootnoteLineSpan> lines = splitFootnoteLines(utf8Markdown);
        bool inFence = false;
        char fenceChar = 0;
        std::size_t fenceLen = 0;

        const auto matchFence = [](std::string_view lv, char& outChar, std::size_t& outLen,
            std::string_view& outRest) -> bool
        {
            std::size_t i = 0;
            while (i < lv.size() && (lv[i] == ' ' || lv[i] == '\t'))
            {
                ++i;
            }
            if (i >= lv.size() || (lv[i] != '`' && lv[i] != '~'))
            {
                return false;
            }
            const char ch = lv[i];
            std::size_t j = i;
            while (j < lv.size() && lv[j] == ch)
            {
                ++j;
            }
            if (j - i < 3)
            {
                return false;
            }
            outChar = ch;
            outLen = j - i;
            outRest = lv.substr(j);
            return true;
        };

        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            const std::string_view lv = footnoteLineView(utf8Markdown, lines[i]);
            char ch = 0;
            std::size_t runLen = 0;
            std::string_view rest;
            if (matchFence(lv, ch, runLen, rest))
            {
                if (!inFence)
                {
                    if (!(ch == '`' && rest.find('`') != std::string_view::npos))
                    {
                        inFence = true;
                        fenceChar = ch;
                        fenceLen = runLen;
                    }
                }
                else if (ch == fenceChar && runLen >= fenceLen)
                {
                    bool onlySpaces = true;
                    for (const char c : rest)
                    {
                        if (c != ' ' && c != '\t' && c != '\r')
                        {
                            onlySpaces = false;
                            break;
                        }
                    }
                    if (onlySpaces)
                    {
                        inFence = false;
                    }
                }
                continue;
            }
            if (inFence)
            {
                continue;
            }

            std::size_t columns = 0;
            const std::size_t indentChars = stripLeadingIndent(lv, 3, columns);
            std::size_t labelEnd = 0;
            if (indentChars >= lv.size() || lv[indentChars] != '['
                || !parseFootnoteLabelAt(lv, indentChars, labelEnd))
            {
                continue;
            }
            // parseFootnoteLabelAt 返回 ']' 的位置，标签文本位于 [^ 与 ] 之间。
            // 标签后必须紧跟 ':'（md4c 的脚注定义语法）。
            if (labelEnd + 1 >= lv.size() || lv[labelEnd + 1] != ':')
            {
                continue;
            }
            const std::string labelRaw(lv.substr(indentChars + 2,
                labelEnd - indentChars - 2));
            const std::wstring label = normalizeFootnoteLabel(text::utf8ToWide(labelRaw));
            if (label.empty())
            {
                continue;
            }
            std::size_t bodyOffset = labelEnd + 2;
            while (bodyOffset < lv.size() && (lv[bodyOffset] == ' ' || lv[bodyOffset] == '\t'))
            {
                ++bodyOffset;
            }

            MarkdownFootnoteSpan span;
            span.start = lines[i].start;
            span.bodyStart = lines[i].start + bodyOffset;
            std::string body(lv.substr(bodyOffset));
            std::size_t last = i;
            for (std::size_t j = i + 1; j < lines.size(); ++j)
            {
                const std::string_view next = footnoteLineView(utf8Markdown, lines[j]);
                std::size_t nextCols = 0;
                const std::size_t nextIndent = stripLeadingIndent(next, 4, nextCols);
                bool blank = true;
                for (const char c : next)
                {
                    if (c != ' ' && c != '\t' && c != '\r')
                    {
                        blank = false;
                        break;
                    }
                }
                if (blank)
                {
                    // 空行：后面若仍是缩进续行则归入定义，否则定义在此结束。
                    std::size_t k = j + 1;
                    while (k < lines.size())
                    {
                        const std::string_view peek = footnoteLineView(utf8Markdown, lines[k]);
                        bool peekBlank = true;
                        for (const char c : peek)
                        {
                            if (c != ' ' && c != '\t' && c != '\r')
                            {
                                peekBlank = false;
                                break;
                            }
                        }
                        if (!peekBlank)
                        {
                            break;
                        }
                        ++k;
                    }
                    if (k < lines.size())
                    {
                        const std::string_view peek = footnoteLineView(utf8Markdown, lines[k]);
                        std::size_t peekCols = 0;
                        stripLeadingIndent(peek, 4, peekCols);
                        if (peekCols >= 4)
                        {
                            body += '\n';
                            last = j;
                            continue;
                        }
                    }
                    break;
                }
                if (nextCols >= 4)
                {
                    body += '\n';
                    body += next.substr(nextIndent);
                    last = j;
                    continue;
                }
                // 非缩进且不是新块起始的续行（GitHub 风格脚注允许未缩进续行）。
                const std::string_view trimmed = next.substr(nextIndent);
                const bool startsNewBlock = trimmed.empty()
                    || trimmed[0] == '#' || trimmed[0] == '>' || trimmed[0] == '`'
                    || trimmed[0] == '~' || trimmed[0] == '<'
                    || (trimmed.size() >= 2 && (trimmed[0] == '-' || trimmed[0] == '*'
                        || trimmed[0] == '+') && (trimmed[1] == ' ' || trimmed[1] == '\t'))
                    || (trimmed[0] >= '0' && trimmed[0] <= '9');
                if (startsNewBlock)
                {
                    break;
                }
                body += '\n';
                body += trimmed;
                last = j;
            }
            span.end = lines[last].next;
            spans.push_back(span);
            MarkdownFootnoteDef def;
            def.label = label;
            def.body = std::move(body);
            defs.push_back(std::move(def));
            i = last;
        }
        return spans;
    }

    PreviewDocument buildMarkdownFootnoteSection(
        const MarkdownFootnoteState& state, const MarkdownRenderOptions& options)
    {
        std::unordered_map<std::wstring, std::size_t> defIndex;
        defIndex.reserve(state.defs.size());
        for (std::size_t i = 0; i < state.defs.size(); ++i)
        {
            defIndex.emplace(state.defs[i].label, i);
        }
        std::vector<std::string> bodies;
        bodies.reserve(state.order.size());
        for (const auto& entry : state.order)
        {
            const auto found = defIndex.find(entry.first);
            if (found != defIndex.end())
            {
                bodies.push_back(state.defs[found->second].body);
            }
        }
        return buildMarkdownFootnoteSection(bodies, options);
    }

    PreviewDocument buildMarkdownFootnoteSection(
        const std::vector<std::string>& orderedBodies,
        const MarkdownRenderOptions& options)
    {
        PreviewDocument section;
        if (orderedBodies.empty())
        {
            return section;
        }
        // 先用占位定义收集全部脚注正文行（编号顺序即传入顺序），再拼上分隔线。
        std::string combined;
        for (std::size_t i = 0; i < orderedBodies.size(); ++i)
        {
            combined += "[^f" + std::to_string(i + 1) + "]: ";
            combined += orderedBodies[i];
            combined += "\n\n";
        }
        // 引用全部脚注，确保 md4c 输出所有定义。
        std::string refs;
        for (std::size_t i = 0; i < orderedBodies.size(); ++i)
        {
            refs += "[^f" + std::to_string(i + 1) + "]";
        }
        combined = refs + "\n\n" + combined;
        PreviewBuilder builder(options);
        PreviewDocument parsed = builder.build(combined, false);
        // 丢弃引用段落，保留脚注汇总区（分隔线 + 脚注行）。
        std::size_t firstFootnote = parsed.lines.size();
        for (std::size_t i = 0; i < parsed.lines.size(); ++i)
        {
            if (parsed.lines[i].style == PreviewLineStyle::HORIZONTAL_RULE)
            {
                firstFootnote = i;
                break;
            }
        }
        if (firstFootnote < parsed.lines.size())
        {
            // 去掉分隔线前残留的空行。
            while (firstFootnote > 0 && parsed.lines[firstFootnote - 1].style == PreviewLineStyle::BLANK)
            {
                --firstFootnote;
            }
            if (firstFootnote > 0)
            {
                const int shift = -static_cast<int>(firstFootnote);
                const auto adjust = [shift](int& lineIndex)
                {
                    lineIndex = std::max(0, lineIndex + shift);
                };
                for (PreviewTableGrid& table : parsed.tables)
                {
                    adjust(table.firstLine);
                }
                for (PreviewImageBlock& image : parsed.images)
                {
                    adjust(image.line);
                }
                for (PreviewMermaidBlock& block : parsed.mermaid)
                {
                    adjust(block.line);
                }
                parsed.lines.erase(parsed.lines.begin(),
                    parsed.lines.begin() + static_cast<std::ptrdiff_t>(firstFootnote));
            }
        }
        return parsed;
    }

    std::vector<MarkdownPreviewChunkRange> planMarkdownPreviewChunks(
        const std::string& utf8Markdown, std::size_t targetChunkBytes)
    {
        const std::size_t size = utf8Markdown.size();
        const std::size_t npos = std::string::npos;
        std::vector<MarkdownPreviewChunkRange> ranges;
        if (size == 0)
        {
            return ranges;
        }

        struct LineSpan
        {
            std::size_t start = 0;
            std::size_t end = 0;   // 不含换行符（含可能的 '\r'）
        };
        std::vector<LineSpan> lines;
        for (std::size_t lineStart = 0; lineStart < size;)
        {
            const std::size_t nl = utf8Markdown.find('\n', lineStart);
            const std::size_t end = nl == std::string::npos ? size : nl;
            lines.push_back({ lineStart, end });
            if (nl == std::string::npos)
            {
                break;
            }
            lineStart = nl + 1;
        }
        const auto lineView = [&utf8Markdown](const LineSpan& span) -> std::string_view
        {
            std::size_t len = span.end - span.start;
            if (len > 0 && utf8Markdown[span.start + len - 1] == '\r')
            {
                --len;
            }
            return std::string_view(utf8Markdown.data() + span.start, len);
        };

        // 围栏代码块区间（取保守超集：漏切只会减少分块数，不会把代码块拦腰切开）。
        const auto matchFenceLine = [](std::string_view lv, char& outChar,
            std::size_t& outLen, std::string_view& outRest) -> bool
        {
            std::size_t i = 0;
            for (;;)
            {
                while (i < lv.size() && (lv[i] == ' ' || lv[i] == '\t'))
                {
                    ++i;
                }
                if (i < lv.size() && lv[i] == '>')
                {
                    ++i;
                    continue;
                }
                break;
            }
            if (i >= lv.size() || (lv[i] != '`' && lv[i] != '~'))
            {
                return false;
            }
            const char ch = lv[i];
            std::size_t j = i;
            while (j < lv.size() && lv[j] == ch)
            {
                ++j;
            }
            if (j - i < 3)
            {
                return false;
            }
            outChar = ch;
            outLen = j - i;
            outRest = lv.substr(j);
            return true;
        };
        const auto onlySpaces = [](std::string_view s)
        {
            for (const char ch : s)
            {
                if (ch != ' ' && ch != '\t' && ch != '\r')
                {
                    return false;
                }
            }
            return true;
        };

        const auto isListMarkerLine = [](std::string_view lv)
        {
            if (lv.empty())
            {
                return false;
            }
            const char c0 = lv[0];
            if (c0 == '-' || c0 == '*' || c0 == '+')
            {
                if (lv.size() == 1 || lv[1] == ' ' || lv[1] == '\t')
                {
                    return true;
                }
            }
            if (c0 >= '0' && c0 <= '9')
            {
                std::size_t d = 0;
                while (d < lv.size() && lv[d] >= '0' && lv[d] <= '9')
                {
                    ++d;
                }
                if (d < lv.size() && (lv[d] == '.' || lv[d] == ')')
                    && (d + 1 == lv.size() || lv[d + 1] == ' ' || lv[d + 1] == '\t'))
                {
                    return true;
                }
            }
            return false;
        };
        std::vector<std::pair<std::size_t, std::size_t>> intervals;
        bool inFence = false;
        char fenceChar = 0;
        std::size_t fenceLen = 0;
        std::size_t fenceStart = 0;
        for (const LineSpan& span : lines)
        {
            char ch = 0;
            std::size_t runLen = 0;
            std::string_view rest;
            if (!matchFenceLine(lineView(span), ch, runLen, rest))
            {
                continue;
            }
            if (!inFence)
            {
                if (ch == '`' && rest.find('`') != std::string_view::npos)
                {
                    continue;   // 反引号围栏信息串含反引号时不构成开围栏
                }
                inFence = true;
                fenceChar = ch;
                fenceLen = runLen;
                fenceStart = span.start;
            }
            else if (ch == fenceChar && runLen >= fenceLen && onlySpaces(rest))
            {
                const std::size_t fenceEnd = span.end < size ? span.end + 1 : size;
                intervals.push_back({ fenceStart, fenceEnd });
                inFence = false;
            }
        }
        if (inFence)
        {
            intervals.push_back({ fenceStart, size });
        }

        for (const MarkdownMathRange& range : scanMathRanges(utf8Markdown))
        {
            intervals.push_back({ range.start, range.end });
        }
        for (const DetailsBlock& block : scanDetailsTags(utf8Markdown).blocks)
        {
            const std::size_t closeEnd = block.closeTagStart == std::string::npos
                || block.closeTagStart >= size
                ? size : tagEndAfter(utf8Markdown, block.closeTagStart);
            if (block.openOffset < closeEnd)
            {
                intervals.push_back({ block.openOffset, closeEnd });
            }
        }

        // 列表区间：整块列表作为不可切分区间，避免把紧列表 / 嵌套列表拦腰切开
        // （独立解析后半段会被当成新的顶层列表，缩进层级与有序编号都会改变）。
        {
            bool inList = false;
            std::size_t listStart = 0;
            const auto isIndentedLine = [](std::string_view lv)
            {
                return !lv.empty() && (lv[0] == ' ' || lv[0] == '\t');
            };
            for (std::size_t i = 0; i < lines.size(); ++i)
            {
                const std::string_view lv = lineView(lines[i]);
                if (!inList)
                {
                    if (!isIndentedLine(lv) && isListMarkerLine(lv))
                    {
                        inList = true;
                        listStart = lines[i].start;
                    }
                    continue;
                }
                if (!lv.empty())
                {
                    continue;
                }
                // 空行之后若不是缩进行、也不是列表项，则列表在此结束。
                std::size_t next = i + 1;
                while (next < lines.size() && lineView(lines[next]).empty())
                {
                    ++next;
                }
                if (next >= lines.size())
                {
                    intervals.push_back({ listStart, size });
                    inList = false;
                    break;
                }
                const std::string_view nextView = lineView(lines[next]);
                if (!isIndentedLine(nextView) && !isListMarkerLine(nextView))
                {
                    if (lines[i].start > listStart)
                    {
                        intervals.push_back({ listStart, lines[i].start });
                    }
                    inList = false;
                }
            }
            if (inList && listStart < size)
            {
                intervals.push_back({ listStart, size });
            }
        }

        // 脚注定义行必须整体留在同一个分块中：跨块的续行会被误当成普通段落。
        {
            std::vector<MarkdownFootnoteDef> footnoteDefs;
            for (const MarkdownFootnoteSpan& span : scanMarkdownFootnoteDefinitions(utf8Markdown, footnoteDefs))
            {
                if (span.end > span.start)
                {
                    intervals.push_back({ span.start, span.end });
                }
            }
        }

        std::sort(intervals.begin(), intervals.end());
        std::vector<std::pair<std::size_t, std::size_t>> forbidden;
        for (const auto& iv : intervals)
        {
            if (iv.second <= iv.first)
            {
                continue;
            }
            if (!forbidden.empty() && forbidden.back().second < iv.first)
            {
                forbidden.push_back(iv);
            }
            else if (forbidden.empty())
            {
                forbidden.push_back(iv);
            }
            else if (iv.second > forbidden.back().second)
            {
                forbidden.back().second = iv.second;
            }
        }
        const auto isForbidden = [&forbidden](std::size_t pos)
        {
            auto it = std::upper_bound(forbidden.begin(), forbidden.end(), pos,
                [](std::size_t value, const std::pair<std::size_t, std::size_t>& iv)
                {
                    return value < iv.first;
                });
            if (it == forbidden.begin())
            {
                return false;
            }
            --it;
            return it->first < pos && pos < it->second;
        };

        const auto isCleanBoundaryLine = [&](std::size_t index)
        {
            const std::string_view lv = lineView(lines[index]);
            if (lv.empty() || lv[0] == ' ' || lv[0] == '\t')
            {
                return false;
            }
            return !isListMarkerLine(lv);
        };

        std::vector<std::size_t> nextNonBlank(lines.size(), npos);
        for (std::size_t i = lines.size(); i-- > 0;)
        {
            nextNonBlank[i] = lineView(lines[i]).empty()
                ? (i + 1 < nextNonBlank.size() ? nextNonBlank[i + 1] : npos)
                : i;
        }

        std::vector<std::size_t> cleanPositions;
        std::vector<std::size_t> relaxedPositions;
        std::size_t prevNonBlank = npos;
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            if (!lineView(lines[i]).empty())
            {
                prevNonBlank = i;
                continue;
            }
            const std::size_t pos = lines[i].start;
            if (pos == 0 || pos >= size || isForbidden(pos)
                || nextNonBlank[i] == npos)
            {
                continue;
            }
            relaxedPositions.push_back(pos);
            if (prevNonBlank != npos && isCleanBoundaryLine(prevNonBlank)
                && isCleanBoundaryLine(nextNonBlank[i]))
            {
                cleanPositions.push_back(pos);
            }
        }

        const std::size_t target = std::max<std::size_t>(targetChunkBytes, 64);
        std::size_t cursor = 0;
        while (cursor < size)
        {
            // 尾部剩余不多时直接并入最后一块，避免产生只有几行的碎尾块。
            if (size - cursor <= target + target / 2)
            {
                ranges.push_back({ cursor, size });
                cursor = size;
                break;
            }
            const std::size_t ideal = std::min(cursor + target, size);
            const std::size_t minCut = cursor + target / 2;
            const auto bestInWindow = [&](const std::vector<std::size_t>& positions,
                std::size_t lower, std::size_t upper) -> std::size_t
            {
                std::size_t best = npos;
                std::size_t bestDist = 0;
                auto it = std::lower_bound(positions.begin(), positions.end(), lower);
                for (; it != positions.end() && *it < upper; ++it)
                {
                    const std::size_t p = *it;
                    const std::size_t dist = p > ideal ? p - ideal : ideal - p;
                    if (best == npos || dist < bestDist)
                    {
                        best = p;
                        bestDist = dist;
                    }
                }
                return best;
            };
            std::size_t cut = bestInWindow(cleanPositions, minCut,
                std::min(size, cursor + target * 3));
            if (cut == npos)
            {
                cut = bestInWindow(relaxedPositions, minCut,
                    std::min(size, cursor + target * 8));
            }
            if (cut == npos || cut <= cursor)
            {
                cut = size;
            }
            ranges.push_back({ cursor, cut });
            cursor = cut;
        }
        return ranges;
    }

    MarkdownPreviewChunkModel buildMarkdownPreviewChunk(const std::string& utf8Markdown,
        std::size_t startByte, std::size_t endByte,
        const MarkdownRenderOptions& options, int firstBlockId, int firstQuoteId,
        MarkdownFootnoteState* footnotes)
    {
        const std::size_t size = utf8Markdown.size();
        startByte = std::min(startByte, size);
        endByte = std::min(std::max(endByte, startByte), size);

        MarkdownRenderOptions localOptions = options;
        localOptions.collapsedDetails.clear();
        for (const std::size_t offset : options.collapsedDetails)
        {
            if (offset >= startByte && offset < endByte)
            {
                localOptions.collapsedDetails.push_back(offset - startByte);
            }
        }

        std::string slice = utf8Markdown.substr(startByte, endByte - startByte);

        // 分块模式下脚注定义可能落在其它分块里，md4c 解析本块时就无法解析这些引用。
        // 这里为本块引用到、但定义不在本块内的脚注补一条同标签的占位定义，
        // 让引用能被识别为脚注（定义块本身会被抑制，正文由文末汇总区统一渲染）。
        std::string parseText;
        const std::string* parseInput = &slice;
        if (footnotes != nullptr && !footnotes->defs.empty())
        {
            std::unordered_set<std::wstring> definedHere;
            std::vector<MarkdownFootnoteDef> localDefs;
            for (const MarkdownFootnoteSpan& span : scanMarkdownFootnoteDefinitions(slice, localDefs))
            {
                (void)span;
            }
            for (const MarkdownFootnoteDef& def : localDefs)
            {
                definedHere.insert(def.label);
            }
            std::unordered_set<std::wstring> knownLabels;
            for (const MarkdownFootnoteDef& def : footnotes->defs)
            {
                knownLabels.insert(def.label);
            }
            std::unordered_set<std::wstring> needed;
            for (std::size_t pos = slice.find("[^"); pos != std::string::npos;
                pos = slice.find("[^", pos + 2))
            {
                const std::size_t close = slice.find(']', pos + 2);
                if (close == std::string::npos || close == pos + 2)
                {
                    continue;
                }
                const std::string_view raw(slice.data() + pos + 2, close - pos - 2);
                if (raw.find('[') != std::string_view::npos)
                {
                    continue;
                }
                const std::wstring label = normalizeFootnoteLabel(text::utf8ToWide(std::string(raw)));
                if (knownLabels.count(label) && !definedHere.count(label))
                {
                    needed.insert(label);
                }
            }
            if (!needed.empty())
            {
                parseText = slice;
                if (!parseText.empty() && parseText.back() != '\n')
                {
                    parseText += '\n';
                }
                parseText += '\n';
                for (const std::wstring& label : needed)
                {
                    parseText += "[^" + text::wideToUtf8(label) + "]: x\n\n";
                }
                parseInput = &parseText;
            }
        }

        PreviewBuilder builder(localOptions);
        if (footnotes != nullptr)
        {
            PreviewBuilder::FootnoteContext ctx;
            ctx.labelIds = &footnotes->labelIds;
            ctx.order = &footnotes->order;
            builder.setFootnoteContext(ctx);
        }
        PreviewDocument doc = builder.build(*parseInput, false, startByte > 0,
            firstBlockId, firstQuoteId);
        if (options.preserveLineBreaks) restoreEditableLines(doc, slice, endByte == size);

        if (startByte > 0)
        {
            const auto shift = [startByte](std::size_t& value)
            {
                if (value != std::string::npos)
                {
                    value += startByte;
                }
            };
            for (PreviewLine& line : doc.lines)
            {
                shift(line.sourceStart);
                shift(line.sourceEnd);
                shift(line.taskMarkerOffset);
                shift(line.detailsOffset);
                for (PreviewRun& run : line.runs)
                {
                    shift(run.sourceStart);
                    shift(run.sourceEnd);
                    shift(run.mathSourceStart);
                    shift(run.mathSourceEnd);
                    shift(run.mathContentStart);
                    shift(run.mathContentEnd);
                }
            }
            for (PreviewTableGrid& table : doc.tables)
            {
                shift(table.sourceStart);
                shift(table.sourceEnd);
            }
            for (PreviewMermaidBlock& block : doc.mermaid)
            {
                shift(block.sourceStart);
                shift(block.sourceEnd);
                shift(block.contentStart);
                shift(block.contentEnd);
            }
        }

        MarkdownPreviewChunkModel result;
        result.document = std::move(doc);
        result.nextBlockId = builder.nextBlockIdValue();
        result.nextQuoteId = builder.nextQuoteIdValue();
        return result;
    }

    void trimPreviewDocumentBlanks(PreviewDocument& doc, bool trimLeading, bool trimTrailing)
    {
        const auto isEmptyBlank = [](const PreviewLine& line)
        {
            return line.style == PreviewLineStyle::BLANK && line.runs.empty();
        };
        std::size_t leading = 0;
        if (trimLeading)
        {
            while (leading < doc.lines.size() && isEmptyBlank(doc.lines[leading]))
            {
                ++leading;
            }
        }
        std::size_t end = doc.lines.size();
        if (trimTrailing)
        {
            while (end > leading && isEmptyBlank(doc.lines[end - 1]))
            {
                --end;
            }
        }
        if (leading > 0 || end < doc.lines.size())
        {
            const std::size_t count = end - leading;
            if (leading > 0 && count > 0)
            {
                std::move(doc.lines.begin() + static_cast<std::ptrdiff_t>(leading),
                    doc.lines.begin() + static_cast<std::ptrdiff_t>(end), doc.lines.begin());
            }
            doc.lines.resize(count);
        }
        if (leading > 0)
        {
            const int shift = -static_cast<int>(leading);
            const auto adjust = [shift](int& lineIndex)
            {
                lineIndex = std::max(0, lineIndex + shift);
            };
            for (PreviewTableGrid& table : doc.tables)
            {
                adjust(table.firstLine);
            }
            for (PreviewImageBlock& image : doc.images)
            {
                adjust(image.line);
            }
            for (PreviewMermaidBlock& block : doc.mermaid)
            {
                adjust(block.line);
            }
        }
    }

    void appendPreviewDocumentChunk(PreviewDocument& target, PreviewDocument&& chunk,
        bool isLastChunk)
    {
        const auto isEmptyBlank = [](const PreviewLine& line)
        {
            return line.style == PreviewLineStyle::BLANK && line.runs.empty();
        };
        const bool targetEmpty = target.lines.empty();
        const bool targetEndsWithBlank = !targetEmpty && isEmptyBlank(target.lines.back());
        trimPreviewDocumentBlanks(chunk, targetEmpty || targetEndsWithBlank, isLastChunk);

        const int lineOffset = static_cast<int>(target.lines.size());
        for (PreviewTableGrid& table : chunk.tables)
        {
            table.firstLine += lineOffset;
        }
        for (PreviewImageBlock& image : chunk.images)
        {
            image.line += lineOffset;
        }
        for (PreviewMermaidBlock& block : chunk.mermaid)
        {
            block.line += lineOffset;
        }

        target.lines.insert(target.lines.end(),
            std::make_move_iterator(chunk.lines.begin()),
            std::make_move_iterator(chunk.lines.end()));
        target.tables.insert(target.tables.end(),
            std::make_move_iterator(chunk.tables.begin()),
            std::make_move_iterator(chunk.tables.end()));
        target.images.insert(target.images.end(),
            std::make_move_iterator(chunk.images.begin()),
            std::make_move_iterator(chunk.images.end()));
        target.mermaid.insert(target.mermaid.end(),
            std::make_move_iterator(chunk.mermaid.begin()),
            std::make_move_iterator(chunk.mermaid.end()));
    }

    bool toggleTaskMarkerAt(std::string& utf8Markdown, std::size_t markerOffset)
    {
        if (markerOffset >= utf8Markdown.size())
        {
            return false;
        }
        char& mark = utf8Markdown[markerOffset];
        if (mark == ' ')
        {
            mark = 'x';
            return true;
        }
        if (mark == 'x' || mark == 'X')
        {
            mark = ' ';
            return true;
        }
        return false;
    }

    std::vector<MarkdownHeading> extractMarkdownHeadings(const std::string& utf8Markdown)
    {
        std::vector<MarkdownHeading> headings;
        bool inFence = false;
        char fenceChar = 0;
        int lineIndex = 0;
        std::size_t lineStart = 0;

        while (lineStart <= utf8Markdown.size())
        {
            std::size_t lineEnd = utf8Markdown.find('\n', lineStart);
            if (lineEnd == std::string::npos)
            {
                lineEnd = utf8Markdown.size();
            }
            std::string_view line(utf8Markdown.data() + lineStart, lineEnd - lineStart);
            if (!line.empty() && line.back() == '\r')
            {
                line.remove_suffix(1);
            }

            std::size_t cursor = 0;
            int indent = 0;
            while (cursor < line.size() && line[cursor] == ' ' && indent < 4)
            {
                ++cursor;
                ++indent;
            }

            // 围栏代码块：行首最多 3 个空格后连续 3 个相同反引号或波浪线
            if (indent < 4 && cursor + 2 < line.size()
                && (line[cursor] == '`' || line[cursor] == '~')
                && line[cursor + 1] == line[cursor] && line[cursor + 2] == line[cursor])
            {
                if (!inFence)
                {
                    inFence = true;
                    fenceChar = line[cursor];
                }
                else if (line[cursor] == fenceChar)
                {
                    inFence = false;
                }
                ++lineIndex;
                lineStart = lineEnd + 1;
                continue;
            }

            // ATX 标题：# 到 ######，且 # 后必须是空白
            if (!inFence && indent < 4)
            {
                int level = 0;
                while (cursor + level < line.size() && line[cursor + level] == '#' && level < 7)
                {
                    ++level;
                }
                if (level >= 1 && level <= 6 && cursor + level < line.size()
                    && (line[cursor + level] == ' ' || line[cursor + level] == '\t'))
                {
                    std::size_t textStart = cursor + level;
                    while (textStart < line.size()
                        && (line[textStart] == ' ' || line[textStart] == '\t'))
                    {
                        ++textStart;
                    }
                    std::size_t textEnd = line.size();
                    while (textEnd > textStart
                        && (line[textEnd - 1] == ' ' || line[textEnd - 1] == '\t'))
                    {
                        --textEnd;
                    }
                    // 去掉收尾的 #（CommonMark 要求 # 前有空白）
                    std::size_t hashEnd = textEnd;
                    while (hashEnd > textStart && line[hashEnd - 1] == '#')
                    {
                        --hashEnd;
                    }
                    if (hashEnd < textEnd
                        && (hashEnd == textStart || line[hashEnd - 1] == ' '
                            || line[hashEnd - 1] == '\t'))
                    {
                        textEnd = hashEnd;
                        while (textEnd > textStart
                            && (line[textEnd - 1] == ' ' || line[textEnd - 1] == '\t'))
                        {
                            --textEnd;
                        }
                    }
                    if (textEnd > textStart)
                    {
                        MarkdownHeading heading;
                        heading.level = level;
                        heading.text = text::utf8ToWide(std::string(line.substr(
                            textStart, textEnd - textStart)));
                        heading.line = lineIndex;
                        headings.push_back(std::move(heading));
                    }
                }
            }

            ++lineIndex;
            lineStart = lineEnd + 1;
        }

        return headings;
    }
}
