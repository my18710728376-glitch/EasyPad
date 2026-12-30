// 内部实现片段：由 MarkdownPreview.cpp 在 namespace easypad 的匿名命名空间内按序包含。
// 不要单独编译此文件。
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


