#include "MarkdownAssets.h"

#include <algorithm>

namespace easypad
{
    namespace
    {
        char AsciiLower(char ch)
        {
            return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
        }

        bool IsAsciiSpace(char ch)
        {
            return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f' || ch == '\v';
        }

        bool EqualsIgnoreCase(const std::string& text, std::size_t offset, const char* literal)
        {
            std::size_t i = 0;
            for (; literal[i] != '\0'; ++i)
            {
                if (offset + i >= text.size() || AsciiLower(text[offset + i]) != literal[i])
                {
                    return false;
                }
            }
            return true;
        }

        bool HasPrefixIgnoreCase(const std::string& text, const char* prefix)
        {
            return EqualsIgnoreCase(text, 0, prefix);
        }

        /** @brief 在 HTML <img ...> 标签内解析 src 属性，返回属性值在 text 中的区间。 */
        bool ParseHtmlImageTag(const std::string& text, std::size_t tagStart, std::size_t tagEnd,
            MarkdownImageRef& ref)
        {
            std::size_t i = tagStart;
            bool found = false;
            while (i < tagEnd)
            {
                while (i < tagEnd && (IsAsciiSpace(text[i]) || text[i] == '/')) ++i;
                if (i >= tagEnd) break;
                const std::size_t nameBegin = i;
                while (i < tagEnd && !IsAsciiSpace(text[i]) && text[i] != '=' && text[i] != '/') ++i;
                const std::size_t nameEnd = i;
                while (i < tagEnd && IsAsciiSpace(text[i])) ++i;
                std::string value;
                std::size_t valueBegin = std::string::npos;
                std::size_t valueEnd = std::string::npos;
                if (i < tagEnd && text[i] == '=')
                {
                    ++i;
                    while (i < tagEnd && IsAsciiSpace(text[i])) ++i;
                    if (i < tagEnd && (text[i] == '"' || text[i] == '\''))
                    {
                        const char quote = text[i++];
                        valueBegin = i;
                        while (i < tagEnd && text[i] != quote) ++i;
                        valueEnd = i;
                        if (i < tagEnd) ++i;
                    }
                    else
                    {
                        valueBegin = i;
                        while (i < tagEnd && !IsAsciiSpace(text[i]) && text[i] != '/') ++i;
                        valueEnd = i;
                    }
                }
                if (valueBegin != std::string::npos && valueEnd > valueBegin
                    && nameEnd - nameBegin == 3)
                {
                    const std::string name = {
                        AsciiLower(text[nameBegin]), AsciiLower(text[nameBegin + 1]),
                        AsciiLower(text[nameBegin + 2])
                    };
                    if (name == "src" && !found)
                    {
                        ref.start = valueBegin;
                        ref.end = valueEnd;
                        ref.source = text.substr(valueBegin, valueEnd - valueBegin);
                        ref.html = true;
                        ref.angle = false;
                        found = true;
                        break;
                    }
                }
            }
            return found;
        }

        /** @brief 解析从 pos 开始的 Markdown 内联图片 ![alt](dest "title")。 */
        bool ParseMarkdownImage(const std::string& text, std::size_t bangIndex,
            MarkdownImageRef& ref, std::size_t& syntaxEnd)
        {
            const std::size_t n = text.size();
            std::size_t i = bangIndex + 2;   // 跳过 "!["
            int depth = 0;
            bool closedAlt = false;
            while (i < n)
            {
                const char ch = text[i];
                if (ch == '\\' && i + 1 < n)
                {
                    i += 2;
                    continue;
                }
                if (ch == '[')
                {
                    ++depth;
                }
                else if (ch == ']')
                {
                    if (depth == 0)
                    {
                        closedAlt = true;
                        break;
                    }
                    --depth;
                }
                ++i;
            }
            if (!closedAlt) return false;
            ++i;   // 跳过 ']'
            if (i >= n || text[i] != '(') return false;
            ++i;
            while (i < n && (text[i] == ' ' || text[i] == '\t')) ++i;
            if (i >= n) return false;

            ref.html = false;
            if (text[i] == '<')
            {
                const std::size_t close = text.find('>', i + 1);
                if (close == std::string::npos) return false;
                if (text.find('\n', i + 1) != std::string::npos
                    && text.find('\n', i + 1) < close)
                {
                    return false;
                }
                ref.start = i;
                ref.end = close + 1;
                ref.source = text.substr(i + 1, close - i - 1);
                ref.angle = true;
                i = close + 1;
            }
            else
            {
                const std::size_t destBegin = i;
                int parenDepth = 0;
                while (i < n)
                {
                    const char ch = text[i];
                    if (ch == '\\' && i + 1 < n)
                    {
                        i += 2;
                        continue;
                    }
                    if (IsAsciiSpace(ch))
                    {
                        break;
                    }
                    if (ch == '(')
                    {
                        ++parenDepth;
                    }
                    else if (ch == ')')
                    {
                        if (parenDepth == 0) break;
                        --parenDepth;
                    }
                    ++i;
                }
                const std::size_t destEnd = i;
                if (destEnd == destBegin) return false;
                ref.start = destBegin;
                ref.end = destEnd;
                ref.source = text.substr(destBegin, destEnd - destBegin);
                ref.angle = false;
            }

            // 校验可选的标题与右括号，避免把普通的 "![a](b" 误判为图片
            while (i < n && (text[i] == ' ' || text[i] == '\t')) ++i;
            if (i < n && (text[i] == '"' || text[i] == '\'' || text[i] == '('))
            {
                const char quote = text[i] == '(' ? ')' : text[i];
                ++i;
                while (i < n && text[i] != quote)
                {
                    if (text[i] == '\\' && i + 1 < n) ++i;
                    ++i;
                }
                if (i >= n) return false;
                ++i;
                while (i < n && (text[i] == ' ' || text[i] == '\t')) ++i;
            }
            if (i >= n || text[i] != ')') return false;
            syntaxEnd = i + 1;
            return true;
        }
    }

    std::vector<MarkdownImageRef> FindImageReferences(const std::string& text)
    {
        std::vector<MarkdownImageRef> refs;
        const std::size_t n = text.size();
        std::size_t i = 0;
        while (i < n)
        {
            if (text[i] == '!' && i + 1 < n && text[i + 1] == '['
                && (i == 0 || text[i - 1] != '\\'))
            {
                MarkdownImageRef ref;
                std::size_t syntaxEnd = 0;
                if (ParseMarkdownImage(text, i, ref, syntaxEnd) && !ref.source.empty())
                {
                    refs.push_back(std::move(ref));
                    i = syntaxEnd;
                    continue;
                }
            }
            if (text[i] == '<' && i + 3 < n && EqualsIgnoreCase(text, i + 1, "img")
                && (i + 4 >= n || IsAsciiSpace(text[i + 4])))
            {
                std::size_t j = i + 4;
                char quote = '\0';
                while (j < n)
                {
                    if (quote != '\0')
                    {
                        if (text[j] == quote) quote = '\0';
                    }
                    else if (text[j] == '"' || text[j] == '\'')
                    {
                        quote = text[j];
                    }
                    else if (text[j] == '>')
                    {
                        break;
                    }
                    ++j;
                }
                if (j < n)
                {
                    MarkdownImageRef ref;
                    if (ParseHtmlImageTag(text, i + 4, j, ref) && !ref.source.empty())
                    {
                        refs.push_back(std::move(ref));
                    }
                    i = j + 1;
                    continue;
                }
            }
            ++i;
        }
        return refs;
    }

    bool IsRemoteImageSource(const std::string& source)
    {
        return HasPrefixIgnoreCase(source, "http://") || HasPrefixIgnoreCase(source, "https://");
    }

    bool IsDataImageSource(const std::string& source)
    {
        return HasPrefixIgnoreCase(source, "data:");
    }

    std::string FormatMarkdownImageDestination(const std::string& path)
    {
        const bool needsWrap = std::any_of(path.begin(), path.end(), [](char ch)
        {
            return IsAsciiSpace(ch) || ch == '(' || ch == ')' || ch == '<' || ch == '>';
        });
        if (!needsWrap)
        {
            return path;
        }
        return "<" + path + ">";
    }

    std::string ReplaceImageReferences(const std::string& text,
        const std::vector<MarkdownImageRef>& refs,
        const std::vector<std::string>& replacements)
    {
        std::string output;
        output.reserve(text.size() + 64);
        std::size_t cursor = 0;
        const std::size_t count = std::min(refs.size(), replacements.size());
        for (std::size_t i = 0; i < count; ++i)
        {
            const MarkdownImageRef& ref = refs[i];
            if (ref.start < cursor || ref.end < ref.start || ref.end > text.size())
            {
                continue;
            }
            output.append(text, cursor, ref.start - cursor);
            output.append(replacements[i]);
            cursor = ref.end;
        }
        output.append(text, cursor, text.size() - cursor);
        return output;
    }
}
