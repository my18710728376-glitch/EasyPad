#include "FunctionListService.h"

#include <algorithm>
#include <cctype>
#include <set>

namespace easypad
{
    namespace
    {
        enum class Family
        {
            NONE,
            PYTHON,
            RUBY,
            GO,
            RUST,
            JS,
            KOTLIN_SWIFT,
            BRACE
        };

        Family FamilyOf(TextLanguage language)
        {
            switch (language)
            {
            case TextLanguage::PYTHON:
                return Family::PYTHON;
            case TextLanguage::RUBY:
                return Family::RUBY;
            case TextLanguage::GO:
                return Family::GO;
            case TextLanguage::RUST:
                return Family::RUST;
            case TextLanguage::JAVASCRIPT:
            case TextLanguage::TYPESCRIPT:
                return Family::JS;
            case TextLanguage::KOTLIN:
            case TextLanguage::SWIFT:
                return Family::KOTLIN_SWIFT;
            case TextLanguage::C:
            case TextLanguage::CPP:
            case TextLanguage::OBJECTIVE_C:
            case TextLanguage::JAVA:
            case TextLanguage::CSHARP:
            case TextLanguage::D:
            case TextLanguage::PHP:
                return Family::BRACE;
            default:
                return Family::NONE;
            }
        }

        bool IsSpace(char ch)
        {
            return std::isspace(static_cast<unsigned char>(ch)) != 0;
        }

        bool IsIdentStart(char ch)
        {
            return std::isalpha(static_cast<unsigned char>(ch)) != 0 || ch == '_' || ch == '$';
        }

        bool IsIdentChar(char ch)
        {
            return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_' || ch == '$';
        }

        /** @brief Python 标识符允许 Unicode 字符：按 UTF-8 字节近似判断（>=0x80 视为标识符字符）。 */
        bool IsPyIdentStart(unsigned char ch)
        {
            return std::isalpha(ch) != 0 || ch == '_' || ch >= 0x80;
        }

        bool IsPyIdentChar(unsigned char ch)
        {
            return std::isalnum(ch) != 0 || ch == '_' || ch >= 0x80;
        }

        std::string Trim(const std::string& text)
        {
            std::size_t begin = 0;
            std::size_t end = text.size();
            while (begin < end && IsSpace(text[begin]))
            {
                ++begin;
            }
            while (end > begin && IsSpace(text[end - 1]))
            {
                --end;
            }
            return text.substr(begin, end - begin);
        }

        /** @brief 去掉字符串字面量与行注释，仅保留结构字符供模式匹配。 */
        std::string StripStringsAndComments(const std::string& line, bool hashComment)
        {
            std::string out;
            out.reserve(line.size());
            bool inSingle = false;
            bool inDouble = false;
            for (std::size_t i = 0; i < line.size(); ++i)
            {
                const char ch = line[i];
                if (inSingle)
                {
                    if (ch == '\\' && i + 1 < line.size())
                    {
                        ++i;
                    }
                    else if (ch == '\'')
                    {
                        inSingle = false;
                    }
                    out.push_back(' ');
                    continue;
                }
                if (inDouble)
                {
                    if (ch == '\\' && i + 1 < line.size())
                    {
                        ++i;
                    }
                    else if (ch == '"')
                    {
                        inDouble = false;
                    }
                    out.push_back(' ');
                    continue;
                }
                if (ch == '\'')
                {
                    inSingle = true;
                    out.push_back(' ');
                    continue;
                }
                if (ch == '"')
                {
                    inDouble = true;
                    out.push_back(' ');
                    continue;
                }
                if (ch == '/' && i + 1 < line.size() && line[i + 1] == '/')
                {
                    break;
                }
                if (hashComment && ch == '#')
                {
                    break;
                }
                out.push_back(ch);
            }
            return out;
        }

        std::string StripLeadingModifiers(const std::string& text,
            const std::vector<const char*>& modifiers)
        {
            std::string result = text;
            bool changed = true;
            while (changed && !result.empty())
            {
                changed = false;
                for (const char* modifier : modifiers)
                {
                    const std::size_t len = std::char_traits<char>::length(modifier);
                    if (result.size() > len && result.compare(0, len, modifier) == 0
                        && IsSpace(result[len]))
                    {
                        result = Trim(result.substr(len));
                        changed = true;
                        break;
                    }
                }
            }
            return result;
        }

        const std::set<std::string>& NonFunctionWords()
        {
            static const std::set<std::string> words = {
                // 控制流关键字
                "if", "else", "for", "while", "do", "switch", "case", "default", "catch", "try",
                "finally", "return", "throw", "new", "delete", "sizeof", "alignof", "typeof",
                "decltype", "using", "namespace", "lock", "synchronized", "assert",
                "static_assert", "noexcept", "await", "yield", "match", "when", "super", "this",
                "function",
                // 类型 / 声明噪声
                "void", "int", "char", "short", "long", "float", "double", "unsigned", "signed",
                "bool", "auto", "const", "static", "inline", "virtual", "explicit", "extern",
                "class", "struct", "enum", "union", "interface", "trait", "impl", "record",
                "typedef", "template", "typename", "import", "package", "module", "include",
                "define", "pragma", "export", "abstract", "final", "override", "public",
                "private", "protected", "internal", "friend", "operator", "var", "let", "def",
                "func", "fn", "fun", "pub"
            };
            return words;
        }

        const std::set<std::string>& TypeNoiseWords()
        {
            static const std::set<std::string> words = {
                "class", "struct", "enum", "union", "namespace", "interface", "trait", "impl",
                "protocol", "extension", "typedef", "template", "import", "package", "module",
                "use", "include", "define", "pragma", "export", "using", "record"
            };
            return words;
        }

        /** @brief 返回 '(' 前紧邻的标识符；startOut 输出标识符起始下标。 */
        std::string IdentifierBefore(const std::string& text, std::size_t openParen,
            std::size_t* startOut)
        {
            std::size_t end = openParen;
            while (end > 0 && IsSpace(text[end - 1]))
            {
                --end;
            }
            std::size_t begin = end;
            while (begin > 0 && IsIdentChar(text[begin - 1]))
            {
                --begin;
            }
            if (begin == end || !IsIdentStart(text[begin]))
            {
                return {};
            }
            if (startOut != nullptr)
            {
                *startOut = begin;
            }
            return text.substr(begin, end - begin);
        }

        // ======================= Python 专用解析 =======================

        /** @brief 扫描一行 Python 代码，维护跨行三引号字符串（docstring）状态。 */
        void ScanPythonTripleState(const std::string& line, bool& tripleSingle,
            bool& tripleDouble)
        {
            std::size_t i = 0;
            const std::size_t n = line.size();
            while (i < n)
            {
                if (tripleDouble)
                {
                    if (line[i] == '\\' && i + 1 < n)
                    {
                        i += 2;
                        continue;
                    }
                    if (i + 2 < n && line[i] == '"' && line[i + 1] == '"' && line[i + 2] == '"')
                    {
                        tripleDouble = false;
                        i += 3;
                        continue;
                    }
                    ++i;
                    continue;
                }
                if (tripleSingle)
                {
                    if (line[i] == '\\' && i + 1 < n)
                    {
                        i += 2;
                        continue;
                    }
                    if (i + 2 < n && line[i] == '\'' && line[i + 1] == '\''
                        && line[i + 2] == '\'')
                    {
                        tripleSingle = false;
                        i += 3;
                        continue;
                    }
                    ++i;
                    continue;
                }
                const char ch = line[i];
                if (ch == '#')
                {
                    break;
                }
                if (ch == '"' || ch == '\'')
                {
                    if (i + 2 < n && line[i + 1] == ch && line[i + 2] == ch)
                    {
                        if (ch == '"')
                        {
                            tripleDouble = true;
                        }
                        else
                        {
                            tripleSingle = true;
                        }
                        i += 3;
                        continue;
                    }
                    ++i;
                    while (i < n)
                    {
                        if (line[i] == '\\' && i + 1 < n)
                        {
                            i += 2;
                            continue;
                        }
                        if (line[i] == ch)
                        {
                            ++i;
                            break;
                        }
                        ++i;
                    }
                    continue;
                }
                ++i;
            }
        }

        /** @brief Python 源码游标：支持跨行、跳过注释、字符串原样读取。 */
        struct PyCursor
        {
            const std::vector<std::string>* lines = nullptr;
            std::size_t lineIndex = 0;
            std::size_t col = 0;

            bool AtEnd() const
            {
                return lines == nullptr || lineIndex >= lines->size();
            }
            bool AtLineEnd() const
            {
                return AtEnd() || col >= (*lines)[lineIndex].size();
            }
            char Peek() const
            {
                return AtLineEnd() ? '\0' : (*lines)[lineIndex][col];
            }
            void Next()
            {
                if (AtEnd())
                {
                    return;
                }
                if (col < (*lines)[lineIndex].size())
                {
                    ++col;
                    return;
                }
                ++lineIndex;
                col = 0;
            }
            void SkipSpacesAndComments()
            {
                while (!AtEnd())
                {
                    if (AtLineEnd())
                    {
                        Next();
                        continue;
                    }
                    const char ch = Peek();
                    if (ch == ' ' || ch == '\t' || ch == '\r')
                    {
                        Next();
                        continue;
                    }
                    if (ch == '#')
                    {
                        col = (*lines)[lineIndex].size();
                        continue;
                    }
                    if (ch == '\\' && col + 1 >= (*lines)[lineIndex].size())
                    {
                        Next();   // 显式续行符
                        continue;
                    }
                    break;
                }
            }
        };

        /** @brief 读取 Python 字符串字面量（含三引号），原样追加到 out；未闭合返回 false。 */
        bool ConsumePythonString(PyCursor& cur, std::string& out)
        {
            if (cur.AtEnd() || cur.AtLineEnd())
            {
                return false;
            }
            const char quote = cur.Peek();
            if (quote != '"' && quote != '\'')
            {
                return false;
            }
            bool triple = false;
            const std::string& currentLine = (*cur.lines)[cur.lineIndex];
            if (cur.col + 2 < currentLine.size() && currentLine[cur.col + 1] == quote
                && currentLine[cur.col + 2] == quote)
            {
                triple = true;
            }
            const int openCount = triple ? 3 : 1;
            for (int k = 0; k < openCount; ++k)
            {
                out.push_back(cur.Peek());
                cur.Next();
            }
            while (!cur.AtEnd())
            {
                if (cur.AtLineEnd())
                {
                    if (!triple)
                    {
                        return false;
                    }
                    out.push_back('\n');
                    cur.Next();
                    continue;
                }
                const char ch = cur.Peek();
                if (ch == '\\')
                {
                    out.push_back(ch);
                    cur.Next();
                    if (!cur.AtEnd() && !cur.AtLineEnd())
                    {
                        out.push_back(cur.Peek());
                        cur.Next();
                    }
                    continue;
                }
                if (triple)
                {
                    const std::string& line = (*cur.lines)[cur.lineIndex];
                    if (ch == quote && cur.col + 2 < line.size() && line[cur.col + 1] == quote
                        && line[cur.col + 2] == quote)
                    {
                        out.push_back(quote);
                        out.push_back(quote);
                        out.push_back(quote);
                        cur.Next();
                        cur.Next();
                        cur.Next();
                        return true;
                    }
                }
                else if (ch == quote)
                {
                    out.push_back(ch);
                    cur.Next();
                    return true;
                }
                out.push_back(ch);
                cur.Next();
            }
            return false;
        }

        /** @brief 从 text[pos]（引号位置）跳过字符串字面量，返回结束后的位置。 */
        std::size_t SkipQuoted(const std::string& text, std::size_t pos)
        {
            const char quote = text[pos];
            const bool triple = pos + 2 < text.size() && text[pos + 1] == quote
                && text[pos + 2] == quote;
            std::size_t i = pos + (triple ? 3 : 1);
            while (i < text.size())
            {
                const char ch = text[i];
                if (ch == '\\')
                {
                    i += 2;
                    continue;
                }
                if (triple)
                {
                    if (ch == quote && i + 2 < text.size() && text[i + 1] == quote
                        && text[i + 2] == quote)
                    {
                        return i + 3;
                    }
                }
                else if (ch == quote)
                {
                    return i + 1;
                }
                ++i;
            }
            return text.size();
        }

        /** @brief 按顶层分隔符切分（忽略括号与字符串内部的逗号）。 */
        std::vector<std::string> SplitTopLevel(const std::string& text, char separator)
        {
            std::vector<std::string> parts;
            std::string current;
            int depth = 0;
            for (std::size_t i = 0; i < text.size();)
            {
                const char ch = text[i];
                if (ch == '\'' || ch == '"')
                {
                    const std::size_t end = SkipQuoted(text, i);
                    current.append(text, i, end - i);
                    i = end;
                    continue;
                }
                if (ch == '#')
                {
                    while (i < text.size() && text[i] != '\n')
                    {
                        ++i;
                    }
                    continue;
                }
                if (ch == '(' || ch == '[' || ch == '{')
                {
                    ++depth;
                }
                else if (ch == ')' || ch == ']' || ch == '}')
                {
                    --depth;
                }
                if (ch == separator && depth == 0)
                {
                    parts.push_back(current);
                    current.clear();
                    ++i;
                    continue;
                }
                current.push_back(ch);
                ++i;
            }
            parts.push_back(current);
            return parts;
        }

        /** @brief 查找顶层目标字符（忽略括号与字符串内部；'=' 排除比较/复合赋值运算符）。 */
        std::size_t FindTopLevel(const std::string& text, char target)
        {
            int depth = 0;
            for (std::size_t i = 0; i < text.size();)
            {
                const char ch = text[i];
                if (ch == '\'' || ch == '"')
                {
                    i = SkipQuoted(text, i);
                    continue;
                }
                if (ch == '(' || ch == '[' || ch == '{')
                {
                    ++depth;
                }
                else if (ch == ')' || ch == ']' || ch == '}')
                {
                    --depth;
                }
                else if (ch == target && depth == 0)
                {
                    if (target == '=')
                    {
                        const char prev = i > 0 ? text[i - 1] : '\0';
                        const char next = i + 1 < text.size() ? text[i + 1] : '\0';
                        if (next == '=' || prev == '=' || prev == '!' || prev == '<'
                            || prev == '>' || prev == ':')
                        {
                            ++i;
                            continue;
                        }
                    }
                    return i;
                }
                ++i;
            }
            return std::string::npos;
        }

        /** @brief 归一化空白：把换行/连续空白压成单个空格，字符串字面量内容保持原样。 */
        std::string NormalizeSpaces(const std::string& text)
        {
            std::string out;
            bool lastSpace = false;
            for (std::size_t i = 0; i < text.size();)
            {
                const char ch = text[i];
                if (ch == '\'' || ch == '"')
                {
                    const std::size_t end = SkipQuoted(text, i);
                    out.append(text, i, end - i);
                    i = end;
                    lastSpace = false;
                    continue;
                }
                if (IsSpace(ch))
                {
                    if (!out.empty() && !lastSpace)
                    {
                        out.push_back(' ');
                        lastSpace = true;
                    }
                    ++i;
                    continue;
                }
                out.push_back(ch);
                lastSpace = false;
                ++i;
            }
            while (!out.empty() && out.back() == ' ')
            {
                out.pop_back();
            }
            return out;
        }

        /** @brief 计算 Python 行缩进列（空格计 1，Tab 对齐到下一个 4 的倍数）。 */
        int PythonIndentWidth(const std::string& line)
        {
            int width = 0;
            for (const char ch : line)
            {
                if (ch == ' ')
                {
                    ++width;
                }
                else if (ch == '\t')
                {
                    width = ((width / 4) + 1) * 4;
                }
                else if (ch == '\f')
                {
                    width = 0;
                }
                else
                {
                    break;
                }
            }
            return width;
        }

        /** @brief 更新 Python 括号深度 / 三引号状态，并检测行尾显式续行符。 */
        void UpdatePythonBracketState(const std::string& line, int& depth, bool& tripleSingle,
            bool& tripleDouble, bool& continued)
        {
            continued = false;
            std::size_t i = 0;
            const std::size_t n = line.size();
            bool inSingle = false;
            bool inDouble = false;
            bool sawComment = false;
            char lastSignificant = '\0';
            while (i < n)
            {
                if (tripleDouble)
                {
                    if (line[i] == '\\' && i + 1 < n)
                    {
                        i += 2;
                        continue;
                    }
                    if (i + 2 < n && line[i] == '"' && line[i + 1] == '"' && line[i + 2] == '"')
                    {
                        tripleDouble = false;
                        i += 3;
                        continue;
                    }
                    ++i;
                    continue;
                }
                if (tripleSingle)
                {
                    if (line[i] == '\\' && i + 1 < n)
                    {
                        i += 2;
                        continue;
                    }
                    if (i + 2 < n && line[i] == '\'' && line[i + 1] == '\''
                        && line[i + 2] == '\'')
                    {
                        tripleSingle = false;
                        i += 3;
                        continue;
                    }
                    ++i;
                    continue;
                }
                const char ch = line[i];
                if (inSingle)
                {
                    if (ch == '\\' && i + 1 < n)
                    {
                        i += 2;
                        continue;
                    }
                    if (ch == '\'')
                    {
                        inSingle = false;
                    }
                    ++i;
                    continue;
                }
                if (inDouble)
                {
                    if (ch == '\\' && i + 1 < n)
                    {
                        i += 2;
                        continue;
                    }
                    if (ch == '"')
                    {
                        inDouble = false;
                    }
                    ++i;
                    continue;
                }
                if (ch == '#')
                {
                    sawComment = true;
                    break;
                }
                if (ch == '"' || ch == '\'')
                {
                    if (i + 2 < n && line[i + 1] == ch && line[i + 2] == ch)
                    {
                        if (ch == '"')
                        {
                            tripleDouble = true;
                        }
                        else
                        {
                            tripleSingle = true;
                        }
                        i += 3;
                        continue;
                    }
                    if (ch == '"')
                    {
                        inDouble = true;
                    }
                    else
                    {
                        inSingle = true;
                    }
                    lastSignificant = ch;
                    ++i;
                    continue;
                }
                if (ch == '(' || ch == '[' || ch == '{')
                {
                    ++depth;
                    lastSignificant = ch;
                    ++i;
                    continue;
                }
                if (ch == ')' || ch == ']' || ch == '}')
                {
                    --depth;
                    lastSignificant = ch;
                    ++i;
                    continue;
                }
                if (!IsSpace(ch))
                {
                    lastSignificant = ch;
                }
                ++i;
            }
            continued = !tripleSingle && !tripleDouble && !inSingle && !inDouble
                && !sawComment && lastSignificant == '\\';
        }

        /** @brief 解析 Python class 头（支持多行基类列表、PEP 695 泛型、Unicode 名称）。 */
        bool TryParsePythonClass(const std::vector<std::string>& lines, std::size_t startLine,
            FunctionEntry& entry)
        {
            const std::string& firstLine = lines[startLine];
            std::size_t q = 0;
            while (q < firstLine.size() && (firstLine[q] == ' ' || firstLine[q] == '\t'))
            {
                ++q;
            }
            if (firstLine.compare(q, 5, "class") != 0)
            {
                return false;
            }
            if (q + 5 >= firstLine.size() || !IsSpace(firstLine[q + 5]))
            {
                return false;
            }
            std::size_t pos = q + 5;
            while (pos < firstLine.size() && IsSpace(firstLine[pos]))
            {
                ++pos;
            }
            const std::size_t nameStart = pos;
            while (pos < firstLine.size()
                && IsPyIdentChar(static_cast<unsigned char>(firstLine[pos])))
            {
                ++pos;
            }
            if (pos == nameStart
                || !IsPyIdentStart(static_cast<unsigned char>(firstLine[nameStart])))
            {
                return false;
            }
            const std::string name = firstLine.substr(nameStart, pos - nameStart);

            PyCursor cur{ &lines, startLine, pos };
            cur.SkipSpacesAndComments();
            // PEP 695 泛型参数：[T]
            if (cur.Peek() == '[')
            {
                int bracket = 0;
                while (!cur.AtEnd())
                {
                    if (cur.AtLineEnd())
                    {
                        cur.Next();
                        continue;
                    }
                    const char ch = cur.Peek();
                    if (ch == '#')
                    {
                        cur.col = (*cur.lines)[cur.lineIndex].size();
                        continue;
                    }
                    if (ch == '\'' || ch == '"')
                    {
                        std::string literal;
                        if (!ConsumePythonString(cur, literal))
                        {
                            return false;
                        }
                        continue;
                    }
                    if (ch == '[')
                    {
                        ++bracket;
                    }
                    else if (ch == ']')
                    {
                        --bracket;
                        cur.Next();
                        if (bracket == 0)
                        {
                            break;
                        }
                        continue;
                    }
                    cur.Next();
                }
                if (bracket != 0)
                {
                    return false;
                }
                cur.SkipSpacesAndComments();
            }
            // 可选基类列表：(Base1, Base2)
            if (cur.Peek() == '(')
            {
                cur.Next();
                int depth = 1;
                while (!cur.AtEnd() && depth > 0)
                {
                    if (cur.AtLineEnd())
                    {
                        cur.Next();
                        continue;
                    }
                    const char ch = cur.Peek();
                    if (ch == '#')
                    {
                        cur.col = (*cur.lines)[cur.lineIndex].size();
                        continue;
                    }
                    if (ch == '\'' || ch == '"')
                    {
                        std::string literal;
                        if (!ConsumePythonString(cur, literal))
                        {
                            return false;
                        }
                        continue;
                    }
                    if (ch == '(' || ch == '[' || ch == '{')
                    {
                        ++depth;
                    }
                    else if (ch == ')' || ch == ']' || ch == '}')
                    {
                        --depth;
                        if (depth == 0 && ch == ')')
                        {
                            cur.Next();
                            break;
                        }
                        if (depth < 0)
                        {
                            return false;
                        }
                    }
                    cur.Next();
                }
                if (depth != 0)
                {
                    return false;
                }
                cur.SkipSpacesAndComments();
            }
            if (cur.Peek() != ':')
            {
                return false;
            }
            cur.Next();
            const std::size_t endLine = std::min(cur.lineIndex, lines.size() - 1);

            std::string definition;
            for (std::size_t li = startLine; li <= endLine; ++li)
            {
                std::string part = lines[li];
                if (li == startLine)
                {
                    std::size_t firstNonSpace = 0;
                    while (firstNonSpace < part.size()
                        && (part[firstNonSpace] == ' ' || part[firstNonSpace] == '\t'))
                    {
                        ++firstNonSpace;
                    }
                    part = part.substr(firstNonSpace);
                }
                while (!part.empty() && IsSpace(part.back()))
                {
                    part.pop_back();
                }
                if (li > startLine)
                {
                    definition.push_back('\n');
                }
                definition += part;
            }
            entry.name = name;
            entry.signature = std::move(definition);
            entry.kind = FunctionKind::CLASS;
            entry.structured = false;
            entry.line = static_cast<int>(startLine);
            entry.endLine = static_cast<int>(endLine);
            entry.bodyEndLine = entry.endLine;
            return true;
        }

        /** @brief 解析一个 def / async def 函数头（支持多行签名、PEP 695 泛型、Unicode 名称）。 */
        bool TryParsePythonFunction(const std::vector<std::string>& lines,
            std::size_t startLine, FunctionEntry& entry)
        {
            const std::string& firstLine = lines[startLine];
            std::size_t q = 0;
            while (q < firstLine.size() && (firstLine[q] == ' ' || firstLine[q] == '\t'))
            {
                ++q;
            }
            const auto matchKeyword = [&firstLine](std::size_t pos, const char* word) -> std::size_t
            {
                const std::size_t len = std::char_traits<char>::length(word);
                if (firstLine.compare(pos, len, word) != 0)
                {
                    return 0;
                }
                if (pos + len < firstLine.size()
                    && IsPyIdentChar(static_cast<unsigned char>(firstLine[pos + len])))
                {
                    return 0;
                }
                return pos + len;
            };
            const std::size_t afterAsync = matchKeyword(q, "async");
            if (afterAsync > 0)
            {
                std::size_t next = afterAsync;
                while (next < firstLine.size() && IsSpace(firstLine[next]))
                {
                    ++next;
                }
                if (next == afterAsync)
                {
                    return false;
                }
                q = next;
            }
            const std::size_t afterDef = matchKeyword(q, "def");
            if (afterDef == 0 || afterDef >= firstLine.size() || !IsSpace(firstLine[afterDef]))
            {
                return false;
            }
            std::size_t pos = afterDef;
            while (pos < firstLine.size() && IsSpace(firstLine[pos]))
            {
                ++pos;
            }
            const std::size_t nameStart = pos;
            while (pos < firstLine.size()
                && IsPyIdentChar(static_cast<unsigned char>(firstLine[pos])))
            {
                ++pos;
            }
            if (pos == nameStart
                || !IsPyIdentStart(static_cast<unsigned char>(firstLine[nameStart])))
            {
                return false;
            }
            const std::string name = firstLine.substr(nameStart, pos - nameStart);

            PyCursor cur{ &lines, startLine, pos };
            cur.SkipSpacesAndComments();
            // PEP 695 泛型参数：[T, U]
            if (cur.Peek() == '[')
            {
                int bracket = 0;
                while (!cur.AtEnd())
                {
                    if (cur.AtLineEnd())
                    {
                        cur.Next();
                        continue;
                    }
                    const char ch = cur.Peek();
                    if (ch == '#')
                    {
                        cur.col = (*cur.lines)[cur.lineIndex].size();
                        continue;
                    }
                    if (ch == '\'' || ch == '"')
                    {
                        std::string literal;
                        if (!ConsumePythonString(cur, literal))
                        {
                            return false;
                        }
                        continue;
                    }
                    if (ch == '[')
                    {
                        ++bracket;
                    }
                    else if (ch == ']')
                    {
                        --bracket;
                        cur.Next();
                        if (bracket == 0)
                        {
                            break;
                        }
                        continue;
                    }
                    cur.Next();
                }
                if (bracket != 0)
                {
                    return false;
                }
                cur.SkipSpacesAndComments();
            }
            if (cur.Peek() != '(')
            {
                return false;
            }
            cur.Next();   // 进入参数列表

            // 收集完整参数文本（去掉注释，保留字符串与嵌套括号）。
            std::string paramsText;
            int depth = 1;
            while (!cur.AtEnd() && depth > 0)
            {
                if (cur.AtLineEnd())
                {
                    paramsText.push_back(' ');
                    cur.Next();
                    continue;
                }
                const char ch = cur.Peek();
                if (ch == '#')
                {
                    cur.col = (*cur.lines)[cur.lineIndex].size();
                    continue;
                }
                if (ch == '\'' || ch == '"')
                {
                    std::string literal;
                    if (!ConsumePythonString(cur, literal))
                    {
                        return false;
                    }
                    paramsText += literal;
                    continue;
                }
                if (ch == '(' || ch == '[' || ch == '{')
                {
                    ++depth;
                    paramsText.push_back(ch);
                    cur.Next();
                    continue;
                }
                if (ch == ')' || ch == ']' || ch == '}')
                {
                    --depth;
                    if (depth == 0 && ch == ')')
                    {
                        cur.Next();
                        break;
                    }
                    if (depth < 0)
                    {
                        return false;
                    }
                    paramsText.push_back(ch);
                    cur.Next();
                    continue;
                }
                paramsText.push_back(ch);
                cur.Next();
            }
            if (depth != 0)
            {
                return false;
            }

            // 返回值类型标注与函数头结束冒号。
            std::string returnType;
            bool hasReturnType = false;
            cur.SkipSpacesAndComments();
            const bool arrow = cur.Peek() == '-' && !cur.AtLineEnd()
                && cur.col + 1 < (*cur.lines)[cur.lineIndex].size()
                && (*cur.lines)[cur.lineIndex][cur.col + 1] == '>';
            if (arrow)
            {
                cur.Next();
                cur.Next();
                hasReturnType = true;
                std::string retText;
                int bracketDepth = 0;
                bool done = false;
                while (!cur.AtEnd() && !done)
                {
                    if (cur.AtLineEnd())
                    {
                        retText.push_back(' ');
                        cur.Next();
                        continue;
                    }
                    const char ch = cur.Peek();
                    if (ch == '#')
                    {
                        cur.col = (*cur.lines)[cur.lineIndex].size();
                        continue;
                    }
                    if (ch == '\'' || ch == '"')
                    {
                        std::string literal;
                        if (!ConsumePythonString(cur, literal))
                        {
                            return false;
                        }
                        retText += literal;
                        continue;
                    }
                    if (ch == '(' || ch == '[' || ch == '{')
                    {
                        ++bracketDepth;
                        retText.push_back(ch);
                        cur.Next();
                        continue;
                    }
                    if (ch == ')' || ch == ']' || ch == '}')
                    {
                        --bracketDepth;
                        retText.push_back(ch);
                        cur.Next();
                        continue;
                    }
                    if (ch == ':' && bracketDepth == 0)
                    {
                        cur.Next();
                        done = true;
                        break;
                    }
                    retText.push_back(ch);
                    cur.Next();
                }
                if (!done)
                {
                    return false;
                }
                returnType = NormalizeSpaces(retText);
            }
            else
            {
                if (cur.Peek() != ':')
                {
                    return false;
                }
                cur.Next();
            }

            const std::size_t endLine = std::min(cur.lineIndex, lines.size() - 1);

            // 完整定义内容：保留从 def 起至函数头结束的全部源码行（不截断、不省略）。
            std::string definition;
            for (std::size_t li = startLine; li <= endLine; ++li)
            {
                std::string part = lines[li];
                if (li == startLine)
                {
                    std::size_t firstNonSpace = 0;
                    while (firstNonSpace < part.size()
                        && (part[firstNonSpace] == ' ' || part[firstNonSpace] == '\t'))
                    {
                        ++firstNonSpace;
                    }
                    part = part.substr(firstNonSpace);
                }
                while (!part.empty() && IsSpace(part.back()))
                {
                    part.pop_back();
                }
                if (li > startLine)
                {
                    definition.push_back('\n');
                }
                definition += part;
            }

            // 结构化参数：名称（含 * / ** 前缀与 / 、* 标记）、类型标注、默认值。
            std::vector<FunctionParameter> parameters;
            for (const std::string& rawPart : SplitTopLevel(paramsText, ','))
            {
                const std::string part = Trim(rawPart);
                if (part.empty())
                {
                    continue;
                }
                FunctionParameter param;
                const std::size_t eq = FindTopLevel(part, '=');
                std::string head = part;
                if (eq != std::string::npos)
                {
                    param.hasDefault = true;
                    param.defaultValue = Trim(part.substr(eq + 1));
                    head = Trim(part.substr(0, eq));
                }
                const std::size_t colon = FindTopLevel(head, ':');
                if (colon != std::string::npos)
                {
                    param.hasAnnotation = true;
                    param.annotation = NormalizeSpaces(head.substr(colon + 1));
                    head = Trim(head.substr(0, colon));
                }
                param.name = head;
                if (param.name.empty())
                {
                    continue;
                }
                parameters.push_back(std::move(param));
            }

            entry.name = name;
            entry.signature = std::move(definition);
            entry.parameters = std::move(parameters);
            entry.returnType = std::move(returnType);
            entry.hasReturnType = hasReturnType;
            entry.line = static_cast<int>(startLine);
            entry.endLine = static_cast<int>(endLine);
            entry.bodyEndLine = static_cast<int>(endLine);
            entry.kind = FunctionKind::FUNCTION;
            entry.structured = true;
            return true;
        }

        std::vector<FunctionEntry> ExtractPythonFunctions(const std::vector<std::string>& lines)
        {
            std::vector<FunctionEntry> result;
            bool tripleSingle = false;
            bool tripleDouble = false;
            struct Scope
            {
                int indent = 0;
                int entryIndex = -1;
            };
            std::vector<Scope> stack;

            for (std::size_t i = 0; i < lines.size(); ++i)
            {
                if (tripleSingle || tripleDouble)
                {
                    // 处于三引号字符串 / docstring 内：跳过示例代码，避免误识别。
                    ScanPythonTripleState(lines[i], tripleSingle, tripleDouble);
                    continue;
                }
                const std::string trimmed = Trim(lines[i]);
                if (trimmed.empty())
                {
                    continue;
                }
                FunctionEntry entry;
                bool parsed = TryParsePythonFunction(lines, i, entry);
                if (!parsed)
                {
                    parsed = TryParsePythonClass(lines, i, entry);
                }
                if (parsed)
                {
                    const std::size_t endLine = static_cast<std::size_t>(entry.endLine);
                    const int indent = PythonIndentWidth(lines[i]);
                    while (!stack.empty() && stack.back().indent >= indent)
                    {
                        stack.pop_back();
                    }
                    entry.indent = indent;
                    entry.depth = static_cast<int>(stack.size());
                    entry.parent = stack.empty() ? -1 : stack.back().entryIndex;
                    if (entry.kind != FunctionKind::CLASS)
                    {
                        const bool insideClass = entry.parent >= 0
                            && result[static_cast<std::size_t>(entry.parent)].kind
                                == FunctionKind::CLASS;
                        entry.kind = insideClass ? FunctionKind::METHOD : FunctionKind::FUNCTION;
                    }
                    const int newIndex = static_cast<int>(result.size());
                    if (entry.parent >= 0)
                    {
                        ++result[static_cast<std::size_t>(entry.parent)].childCount;
                    }
                    result.push_back(std::move(entry));
                    stack.push_back({ indent, newIndex });
                    for (std::size_t k = i; k <= endLine && k < lines.size(); ++k)
                    {
                        ScanPythonTripleState(lines[k], tripleSingle, tripleDouble);
                    }
                    i = endLine;
                    continue;
                }
                ScanPythonTripleState(lines[i], tripleSingle, tripleDouble);
            }

            // 第二遍：按缩进 / 括号深度 / 三引号状态计算每个符号体的结束行，供当前符号高亮使用。
            std::vector<int> bodyEnd(result.size(), 0);
            std::vector<Scope> open;
            std::size_t nextSymbol = 0;
            bool ts = false;
            bool td = false;
            int bracketDepth = 0;
            bool prevContinued = false;
            const auto trimEnd = [&lines](int end, int minEnd)
            {
                while (end > minEnd && Trim(lines[static_cast<std::size_t>(end)]).empty())
                {
                    --end;
                }
                return end;
            };
            for (std::size_t i = 0; i < lines.size(); ++i)
            {
                const bool inTripleAtStart = ts || td;
                const bool topLevel = !inTripleAtStart && bracketDepth == 0 && !prevContinued;
                if (topLevel)
                {
                    const std::string trimmed = Trim(lines[i]);
                    if (!trimmed.empty())
                    {
                        const int indent = PythonIndentWidth(lines[i]);
                        while (!open.empty() && open.back().indent >= indent)
                        {
                            const int idx = open.back().entryIndex;
                            bodyEnd[static_cast<std::size_t>(idx)] =
                                trimEnd(static_cast<int>(i) - 1,
                                    result[static_cast<std::size_t>(idx)].endLine);
                            open.pop_back();
                        }
                    }
                }
                while (nextSymbol < result.size()
                    && result[nextSymbol].line == static_cast<int>(i))
                {
                    open.push_back({ result[nextSymbol].indent, static_cast<int>(nextSymbol) });
                    ++nextSymbol;
                }
                UpdatePythonBracketState(lines[i], bracketDepth, ts, td, prevContinued);
            }
            while (!open.empty())
            {
                const int idx = open.back().entryIndex;
                bodyEnd[static_cast<std::size_t>(idx)] =
                    trimEnd(static_cast<int>(lines.size()) - 1,
                        result[static_cast<std::size_t>(idx)].endLine);
                open.pop_back();
            }
            for (std::size_t s = 0; s < result.size(); ++s)
            {
                int end = bodyEnd[s];
                if (end < result[s].endLine)
                {
                    end = result[s].endLine;
                }
                if (end < result[s].line)
                {
                    end = result[s].line;
                }
                result[s].bodyEndLine = end;
            }
            return result;
        }

        // ======================= 其他语言解析 =======================

        bool ParseRubyFunction(const std::string& trimmed, std::string& name)
        {
            const std::string s = Trim(StripStringsAndComments(trimmed, true));
            if (s.compare(0, 4, "def ") != 0 && s.compare(0, 4, "def\t") != 0)
            {
                return false;
            }
            std::size_t pos = 4;
            while (pos < s.size() && IsSpace(s[pos]))
            {
                ++pos;
            }
            if (s.compare(pos, 5, "self.") == 0)
            {
                pos += 5;
            }
            const std::size_t start = pos;
            while (pos < s.size()
                && (IsIdentChar(s[pos]) || s[pos] == '?' || s[pos] == '!' || s[pos] == '='))
            {
                ++pos;
            }
            if (pos == start || !IsIdentStart(s[start]))
            {
                return false;
            }
            name = s.substr(start, pos - start);
            return true;
        }

        bool ParseGoFunction(const std::string& trimmed, std::string& name)
        {
            const std::string s = Trim(StripStringsAndComments(trimmed, false));
            if (s.compare(0, 4, "func") != 0)
            {
                return false;
            }
            if (s.size() > 4 && !IsSpace(s[4]) && s[4] != '(')
            {
                return false;
            }
            std::size_t pos = 4;
            while (pos < s.size() && IsSpace(s[pos]))
            {
                ++pos;
            }
            if (pos < s.size() && s[pos] == '(')
            {
                // 跳过方法接收者：(s *Server)
                int depth = 0;
                while (pos < s.size())
                {
                    if (s[pos] == '(')
                    {
                        ++depth;
                    }
                    else if (s[pos] == ')')
                    {
                        --depth;
                        if (depth == 0)
                        {
                            ++pos;
                            break;
                        }
                    }
                    ++pos;
                }
                while (pos < s.size() && IsSpace(s[pos]))
                {
                    ++pos;
                }
            }
            const std::size_t start = pos;
            while (pos < s.size() && IsIdentChar(s[pos]))
            {
                ++pos;
            }
            if (pos == start || !IsIdentStart(s[start]) || pos >= s.size() || s[pos] != '(')
            {
                return false;
            }
            name = s.substr(start, pos - start);
            return true;
        }

        bool ParseRustFunction(const std::string& trimmed, std::string& name)
        {
            std::string body = Trim(StripStringsAndComments(trimmed, false));
            if (body.compare(0, 4, "pub(") == 0)
            {
                const std::size_t close = body.find(')');
                if (close == std::string::npos)
                {
                    return false;
                }
                body = Trim(body.substr(close + 1));
            }
            body = StripLeadingModifiers(body,
                { "pub", "async", "unsafe", "const", "extern", "default" });
            if (body.compare(0, 2, "fn") != 0 || (body.size() > 2 && !IsSpace(body[2])))
            {
                return false;
            }
            std::size_t pos = 2;
            while (pos < body.size() && IsSpace(body[pos]))
            {
                ++pos;
            }
            const std::size_t start = pos;
            while (pos < body.size() && IsIdentChar(body[pos]))
            {
                ++pos;
            }
            if (pos == start || !IsIdentStart(body[start]))
            {
                return false;
            }
            if (pos < body.size() && body[pos] != '(' && body[pos] != '<')
            {
                return false;
            }
            name = body.substr(start, pos - start);
            return true;
        }

        bool ParseJsFunction(const std::string& trimmed, std::string& name)
        {
            const std::string s = Trim(StripStringsAndComments(trimmed, false));
            if (s.empty())
            {
                return false;
            }
            const std::string body = StripLeadingModifiers(s,
                { "export", "default", "async", "declare", "abstract", "public", "private",
                  "protected", "static", "readonly", "get", "set" });
            // 1) function 声明
            if (body.compare(0, 8, "function") == 0
                && (body.size() == 8 || IsSpace(body[8]) || body[8] == '*'))
            {
                std::size_t pos = 8;
                while (pos < body.size() && (IsSpace(body[pos]) || body[pos] == '*'))
                {
                    ++pos;
                }
                const std::size_t start = pos;
                while (pos < body.size() && IsIdentChar(body[pos]))
                {
                    ++pos;
                }
                if (pos > start && IsIdentStart(body[start]) && pos < body.size()
                    && body[pos] == '(')
                {
                    name = body.substr(start, pos - start);
                    return true;
                }
            }
            // 2) const / let / var 箭头函数或函数表达式：const add = (a, b) => ...
            const std::size_t eq = s.find('=');
            if (eq != std::string::npos && eq + 1 < s.size() && s[eq + 1] != '='
                && (eq == 0
                    || (s[eq - 1] != '=' && s[eq - 1] != '>' && s[eq - 1] != '!'
                        && s[eq - 1] != '<')))
            {
                const std::string lhs = Trim(s.substr(0, eq));
                const std::string rhs = Trim(s.substr(eq + 1));
                if (rhs.find("=>") != std::string::npos || rhs.compare(0, 8, "function") == 0)
                {
                    std::size_t ws = lhs.size();
                    while (ws > 0 && IsIdentChar(lhs[ws - 1]))
                    {
                        --ws;
                    }
                    if (ws < lhs.size() && IsIdentStart(lhs[ws]))
                    {
                        const std::string keyword = Trim(lhs.substr(0, ws));
                        if (keyword == "const" || keyword == "let" || keyword == "var")
                        {
                            name = lhs.substr(ws);
                            return true;
                        }
                    }
                }
            }
            // 3) 类方法简写：name(args) {  / name(args): RetType {
            const std::size_t open = body.find('(');
            if (open == std::string::npos)
            {
                return false;
            }
            std::size_t start = 0;
            const std::string candidate = IdentifierBefore(body, open, &start);
            if (candidate.empty() || NonFunctionWords().count(candidate) > 0)
            {
                return false;
            }
            if (!Trim(body.substr(0, start)).empty())
            {
                return false;
            }
            const std::size_t close = body.rfind(')');
            if (close == std::string::npos || close < open)
            {
                return false;
            }
            const std::string after = Trim(body.substr(close + 1));
            if (after.find('{') != std::string::npos && after.find(';') == std::string::npos)
            {
                name = candidate;
                return true;
            }
            return false;
        }

        bool ParseKotlinSwiftFunction(const std::string& trimmed, std::string& name)
        {
            const std::string s = Trim(StripStringsAndComments(trimmed, false));
            const std::string body = StripLeadingModifiers(s,
                { "public", "private", "protected", "internal", "override", "open", "final",
                  "suspend", "inline", "operator", "infix", "tailrec", "static", "mutating",
                  "nonmutating", "convenience", "required", "fileprivate", "class", "data",
                  "sealed", "abstract", "external" });
            bool isKotlin = false;
            bool isSwift = false;
            if (body.compare(0, 3, "fun") == 0 && body.size() > 3 && IsSpace(body[3]))
            {
                isKotlin = true;
            }
            else if (body.compare(0, 4, "func") == 0 && body.size() > 4 && IsSpace(body[4]))
            {
                isSwift = true;
            }
            else
            {
                return false;
            }
            std::size_t pos = isKotlin ? 3 : 4;
            while (pos < body.size() && IsSpace(body[pos]))
            {
                ++pos;
            }
            if (isKotlin && pos < body.size() && body[pos] == '<')
            {
                // 跳过泛型参数 <T>
                int depth = 0;
                while (pos < body.size())
                {
                    if (body[pos] == '<')
                    {
                        ++depth;
                    }
                    else if (body[pos] == '>')
                    {
                        --depth;
                        if (depth == 0)
                        {
                            ++pos;
                            break;
                        }
                    }
                    ++pos;
                }
                while (pos < body.size() && IsSpace(body[pos]))
                {
                    ++pos;
                }
            }
            const std::size_t start = pos;
            while (pos < body.size() && IsIdentChar(body[pos]))
            {
                ++pos;
            }
            if (pos == start || !IsIdentStart(body[start]))
            {
                return false;
            }
            if (pos >= body.size() || (body[pos] != '(' && body[pos] != '<'))
            {
                return false;
            }
            const std::string candidate = body.substr(start, pos - start);
            if (candidate == "init" || candidate == "deinit")
            {
                return false;
            }
            name = candidate;
            return true;
        }

        bool ParseBraceFunction(const std::string& trimmed, const std::string& nextNonEmpty,
            std::string& name)
        {
            if (trimmed[0] == '#' || trimmed[0] == '@' || trimmed[0] == '[' || trimmed[0] == '}'
                || trimmed[0] == '{' || trimmed[0] == ';' || trimmed[0] == ')')
            {
                return false;
            }
            std::string stripped = Trim(StripStringsAndComments(trimmed, false));
            if (stripped.empty())
            {
                return false;
            }
            // 去掉前置 template <...> 前缀，便于识别模板函数。
            if (stripped.compare(0, 8, "template") == 0
                && (stripped.size() == 8 || IsSpace(stripped[8]) || stripped[8] == '<'))
            {
                const std::size_t open = stripped.find('<');
                if (open == std::string::npos)
                {
                    return false;
                }
                int depth = 0;
                std::size_t pos = open;
                while (pos < stripped.size())
                {
                    if (stripped[pos] == '<')
                    {
                        ++depth;
                    }
                    else if (stripped[pos] == '>')
                    {
                        --depth;
                        if (depth == 0)
                        {
                            ++pos;
                            break;
                        }
                    }
                    ++pos;
                }
                stripped = Trim(stripped.substr(pos));
                if (stripped.empty())
                {
                    return false;
                }
            }
            // 行首关键字过滤（class/struct/namespace 等声明不是函数）。
            {
                std::size_t pos = 0;
                while (pos < stripped.size() && IsIdentChar(stripped[pos]))
                {
                    ++pos;
                }
                const std::string firstWord = stripped.substr(0, pos);
                if (TypeNoiseWords().count(firstWord) > 0)
                {
                    return false;
                }
            }

            const std::string body = StripLeadingModifiers(stripped,
                { "public", "private", "protected", "internal", "static", "final", "abstract",
                  "virtual", "inline", "explicit", "constexpr", "consteval", "friend", "extern",
                  "override", "synchronized", "native", "transient", "volatile", "async", "unsafe",
                  "partial", "sealed", "readonly", "mutable", "register", "thread_local", "export" });
            if (body.empty())
            {
                return false;
            }
            const std::size_t open = body.find('(');
            if (open == std::string::npos)
            {
                return false;
            }
            std::size_t start = 0;
            std::string candidate = IdentifierBefore(body, open, &start);
            if (candidate.empty() || NonFunctionWords().count(candidate) > 0)
            {
                return false;
            }
            const std::size_t close = body.rfind(')');
            if (close == std::string::npos || close < open)
            {
                return false;
            }
            const std::string after = Trim(body.substr(close + 1));
            bool definition = false;
            if (after.find('{') != std::string::npos && after.find(';') == std::string::npos)
            {
                definition = true;
            }
            else if (after.find("=>") != std::string::npos && after.find(';') != std::string::npos)
            {
                definition = true;   // C# 表达式体方法
            }
            else if (after.find(';') == std::string::npos)
            {
                // 多行签名：下一非空行以 '{' 开头。
                definition = !nextNonEmpty.empty() && nextNonEmpty[0] == '{';
            }
            if (!definition)
            {
                return false;
            }
            if (start > 0 && body[start - 1] == '~')
            {
                candidate = "~" + candidate;
            }
            name = candidate;
            return true;
        }
    }

    std::vector<FunctionEntry> ExtractFunctions(const std::string& text, TextLanguage language)
    {
        std::vector<FunctionEntry> result;
        const Family family = FamilyOf(language);
        if (family == Family::NONE || text.empty())
        {
            return result;
        }

        // 拆行（行号保持 0 基）。
        std::vector<std::string> lines;
        {
            std::size_t begin = 0;
            while (begin <= text.size())
            {
                const std::size_t newline = text.find('\n', begin);
                std::string line = text.substr(begin,
                    newline == std::string::npos ? std::string::npos : newline - begin);
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back();
                }
                lines.push_back(std::move(line));
                if (newline == std::string::npos)
                {
                    break;
                }
                begin = newline + 1;
            }
        }

        if (family == Family::PYTHON)
        {
            return ExtractPythonFunctions(lines);
        }

        const auto nextNonEmpty = [&lines](std::size_t from) -> std::string
        {
            for (std::size_t i = from; i < lines.size(); ++i)
            {
                const std::string trimmed = Trim(lines[i]);
                if (!trimmed.empty())
                {
                    return trimmed;
                }
            }
            return {};
        };

        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            const std::string trimmed = Trim(lines[i]);
            if (trimmed.empty())
            {
                continue;
            }

            std::string parseLine = trimmed;
            std::size_t lastLine = i;
            std::string nextLine = nextNonEmpty(i + 1);
            if (family == Family::BRACE && parseLine.find('(') != std::string::npos
                && parseLine.find(')') == std::string::npos)
            {
                // 多行函数签名：向后拼接若干行，直到出现 ')'（限制行数与长度避免误吞大段代码）。
                std::string joined = parseLine;
                for (std::size_t j = i + 1; j < lines.size() && j <= i + 8 && joined.size() < 600;
                     ++j)
                {
                    const std::string part = Trim(lines[j]);
                    if (!part.empty())
                    {
                        joined += " " + part;
                        lastLine = j;
                    }
                    if (joined.find(')') != std::string::npos)
                    {
                        break;
                    }
                }
                if (joined.find(')') != std::string::npos)
                {
                    parseLine = joined;
                    nextLine = nextNonEmpty(lastLine + 1);
                }
            }

            std::string name;
            switch (family)
            {
            case Family::RUBY:
                ParseRubyFunction(trimmed, name);
                break;
            case Family::GO:
                ParseGoFunction(trimmed, name);
                break;
            case Family::RUST:
                ParseRustFunction(trimmed, name);
                break;
            case Family::JS:
                ParseJsFunction(trimmed, name);
                break;
            case Family::KOTLIN_SWIFT:
                ParseKotlinSwiftFunction(trimmed, name);
                break;
            case Family::BRACE:
                ParseBraceFunction(parseLine, nextLine, name);
                break;
            default:
                break;
            }
            if (name.empty())
            {
                continue;
            }

            FunctionEntry entry;
            entry.name = std::move(name);
            // 完整定义内容：保留整行（多行签名保留拼接后的完整内容），不截断。
            entry.signature = Trim(parseLine);
            entry.kind = FunctionKind::FUNCTION;
            entry.line = static_cast<int>(i);
            entry.endLine = static_cast<int>(lastLine);
            entry.bodyEndLine = static_cast<int>(lastLine);
            result.push_back(std::move(entry));
        }
        return result;
    }
}
