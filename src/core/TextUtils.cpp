#include "TextUtils.h"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <regex>
#include <sstream>

#include "SyntaxHighlight.h"

namespace easypad::text
{
    namespace
    {
        struct CodePoint
        {
            std::uint32_t value = 0xFFFD;
            std::size_t length = 1;
        };

        /** @brief 解码一个 UTF-8 码点；非法序列返回 U+FFFD 并只前进 1 字节。 */
        CodePoint decodeUtf8(const std::string& text, std::size_t offset)
        {
            if (offset >= text.size())
            {
                return {};
            }

            const auto lead = static_cast<std::uint8_t>(text[offset]);
            if (lead < 0x80)
            {
                return { lead, 1 };
            }

            std::size_t length = 0;
            std::uint32_t value = 0;
            if ((lead & 0xE0) == 0xC0)
            {
                length = 2;
                value = lead & 0x1F;
            }
            else if ((lead & 0xF0) == 0xE0)
            {
                length = 3;
                value = lead & 0x0F;
            }
            else if ((lead & 0xF8) == 0xF0)
            {
                length = 4;
                value = lead & 0x07;
            }
            else
            {
                return {};
            }

            if (offset + length > text.size())
            {
                return {};
            }

            for (std::size_t i = 1; i < length; ++i)
            {
                const auto next = static_cast<std::uint8_t>(text[offset + i]);
                if ((next & 0xC0) != 0x80)
                {
                    return {};
                }
                value = (value << 6) | (next & 0x3F);
            }

            const bool overlong = (length == 2 && value < 0x80)
                || (length == 3 && value < 0x800)
                || (length == 4 && value < 0x10000);
            if (overlong || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF))
            {
                return {};
            }

            return { value, length };
        }

        void appendUtf8(std::string& output, std::uint32_t codePoint)
        {
            if (codePoint <= 0x7F)
            {
                output.push_back(static_cast<char>(codePoint));
            }
            else if (codePoint <= 0x7FF)
            {
                output.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
                output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
            }
            else if (codePoint <= 0xFFFF)
            {
                output.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
                output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
                output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
            }
            else
            {
                output.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
                output.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
                output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
                output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
            }
        }

        bool isCjkCodePoint(std::uint32_t codePoint)
        {
            return (codePoint >= 0x3400 && codePoint <= 0x4DBF)
                || (codePoint >= 0x4E00 && codePoint <= 0x9FFF)
                || (codePoint >= 0xF900 && codePoint <= 0xFAFF)
                || (codePoint >= 0x3040 && codePoint <= 0x30FF)
                || (codePoint >= 0xAC00 && codePoint <= 0xD7AF);
        }

        std::string toLowerAscii(std::string value)
        {
            std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch)
            {
                return static_cast<char>(std::tolower(ch));
            });
            return value;
        }

        /** @brief 判断码点是否属于单词字符：字母、数字、下划线与 CJK 文字。 */
        bool isWordCodePoint(std::uint32_t codePoint)
        {
            if (codePoint < 0x80)
            {
                const auto ch = static_cast<unsigned char>(codePoint);
                return std::isalnum(ch) != 0 || ch == '_';
            }
            if (isCjkCodePoint(codePoint))
            {
                return true;
            }
            // 中文/西文标点、空白与常见符号作为词边界分隔符，其余非 ASCII 字母视为单词字符。
            const bool separator =
                (codePoint >= 0x00A0 && codePoint <= 0x00BF)
                || (codePoint >= 0x2000 && codePoint <= 0x206F)
                || (codePoint >= 0x2190 && codePoint <= 0x2BFF)
                || (codePoint >= 0x3000 && codePoint <= 0x303F)
                || (codePoint >= 0xFF00 && codePoint <= 0xFF20)
                || (codePoint >= 0xFF3B && codePoint <= 0xFF40)
                || (codePoint >= 0xFF5B && codePoint <= 0xFF65)
                || (codePoint >= 0x1F000 && codePoint <= 0x1FAFF);
            return !separator;
        }

        /** @brief 返回 offset 前一个码点的起始字节偏移。 */
        std::size_t previousCodePointStart(const std::string& text, std::size_t offset)
        {
            if (offset == 0 || offset > text.size())
            {
                return 0;
            }
            std::size_t index = offset - 1;
            std::size_t steps = 0;
            while (index > 0
                && (static_cast<unsigned char>(text[index]) & 0xC0) == 0x80
                && steps < 3)
            {
                --index;
                ++steps;
            }
            return index;
        }
    }

    std::size_t utf8CodePointLength(std::uint8_t leadByte)
    {
        if (leadByte < 0x80)
        {
            return 1;
        }
        if ((leadByte & 0xE0) == 0xC0)
        {
            return 2;
        }
        if ((leadByte & 0xF0) == 0xE0)
        {
            return 3;
        }
        if ((leadByte & 0xF8) == 0xF0)
        {
            return 4;
        }
        return 1;
    }

    TextPosition positionAt(const std::string& utf8Text, std::size_t offset)
    {
        return PositionCursor{}.advance(utf8Text, offset);
    }

    TextPosition PositionCursor::advance(const std::string& utf8Text, std::size_t offset)
    {
        const std::size_t end = std::min(offset, utf8Text.size());
        if (end < index) *this = {};
        while (index < end)
        {
            if (utf8Text[index] == '\n')
            {
                ++position.line;
                position.column = 1;
                ++index;
                continue;
            }

            const CodePoint codePoint = decodeUtf8(utf8Text, index);
            index += codePoint.length;
            ++position.column;
        }

        return position;
    }

    std::size_t offsetAt(const std::string& utf8Text, TextPosition position)
    {
        const int targetLine = std::max(1, position.line);
        const int targetColumn = std::max(1, position.column);

        std::size_t lineStart = 0;
        int currentLine = 1;
        while (currentLine < targetLine && lineStart < utf8Text.size())
        {
            const std::size_t newline = utf8Text.find('\n', lineStart);
            if (newline == std::string::npos)
            {
                lineStart = utf8Text.size();
                break;
            }
            lineStart = newline + 1;
            ++currentLine;
        }

        std::size_t index = lineStart;
        int currentColumn = 1;
        while (currentColumn < targetColumn && index < utf8Text.size())
        {
            if (utf8Text[index] == '\n')
            {
                break;
            }
            const CodePoint codePoint = decodeUtf8(utf8Text, index);
            index += codePoint.length;
            ++currentColumn;
        }

        return std::min(index, utf8Text.size());
    }

    EolStyle detectEol(const std::string& text)
    {
        const std::size_t newline = text.find('\n');
        if (newline != std::string::npos)
        {
            if (newline > 0 && text[newline - 1] == '\r')
            {
                return EolStyle::CRLF;
            }
            return EolStyle::LF;
        }
        if (text.find('\r') != std::string::npos)
        {
            return EolStyle::CRLF;
        }
        return EolStyle::LF;
    }

    std::string normalizeToLf(const std::string& text)
    {
        std::string result;
        result.reserve(text.size());
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] == '\r')
            {
                if (i + 1 < text.size() && text[i + 1] == '\n')
                {
                    ++i;
                }
                result.push_back('\n');
            }
            else
            {
                result.push_back(text[i]);
            }
        }
        return result;
    }

    bool sameTextIgnoringEol(const std::string& a, const std::string& b)
    {
        if (&a == &b) return true;
        // 流式把 CRLF / CR / LF 统一视为 \n 后逐字符比较，避免为整篇文档分配规范化副本。
        auto next = [](const std::string& text, std::size_t& pos) -> int
        {
            if (pos >= text.size())
            {
                return -1;
            }
            const char ch = text[pos++];
            if (ch == '\r')
            {
                if (pos < text.size() && text[pos] == '\n')
                {
                    ++pos;
                }
                return '\n';
            }
            return static_cast<unsigned char>(ch);
        };
        std::size_t i = 0;
        std::size_t j = 0;
        while (true)
        {
            const int left = next(a, i);
            const int right = next(b, j);
            if (left != right)
            {
                return false;
            }
            if (left == -1)
            {
                return true;
            }
        }
    }

    std::string convertEol(const std::string& text, EolStyle eol)
    {
        const std::string normalized = normalizeToLf(text);
        if (eol == EolStyle::LF)
        {
            return normalized;
        }

        std::string result;
        result.reserve(normalized.size() + normalized.size() / 8);
        for (char ch : normalized)
        {
            if (ch == '\n')
            {
                result.push_back('\r');
            }
            result.push_back(ch);
        }
        return result;
    }

    bool isProbablyBinary(const std::string& text)
    {
        const std::size_t limit = std::min<std::size_t>(text.size(), 4096);
        for (std::size_t i = 0; i < limit; ++i)
        {
            if (text[i] == '\0')
            {
                return true;
            }
        }
        return false;
    }

    std::wstring utf8ToWide(const std::string& utf8Text)
    {
        std::wstring result;
        result.reserve(utf8Text.size());

        std::size_t index = 0;
        while (index < utf8Text.size())
        {
            const CodePoint codePoint = decodeUtf8(utf8Text, index);
            index += codePoint.length;

            if constexpr (sizeof(wchar_t) == 2)
            {
                if (codePoint.value <= 0xFFFF)
                {
                    result.push_back(static_cast<wchar_t>(codePoint.value));
                }
                else
                {
                    const std::uint32_t value = codePoint.value - 0x10000;
                    result.push_back(static_cast<wchar_t>(0xD800 + (value >> 10)));
                    result.push_back(static_cast<wchar_t>(0xDC00 + (value & 0x3FF)));
                }
            }
            else
            {
                result.push_back(static_cast<wchar_t>(codePoint.value));
            }
        }

        return result;
    }

    std::string wideToUtf8(const std::wstring& wideText)
    {
        std::string result;
        result.reserve(wideText.size());

        std::size_t index = 0;
        while (index < wideText.size())
        {
            std::uint32_t value = static_cast<std::uint32_t>(wideText[index]);
            ++index;

            if constexpr (sizeof(wchar_t) == 2)
            {
                if (value >= 0xD800 && value <= 0xDBFF && index < wideText.size())
                {
                    const std::uint32_t low = static_cast<std::uint32_t>(wideText[index]);
                    if (low >= 0xDC00 && low <= 0xDFFF)
                    {
                        value = 0x10000 + ((value - 0xD800) << 10) + (low - 0xDC00);
                        ++index;
                    }
                    else
                    {
                        value = 0xFFFD;
                    }
                }
                else if (value >= 0xD800 && value <= 0xDFFF)
                {
                    value = 0xFFFD;
                }
            }

            appendUtf8(result, value);
        }

        return result;
    }

    std::string utf16ToUtf8(const std::string& bytes, bool littleEndian)
    {
        std::size_t offset = 0;
        if (bytes.size() >= 2)
        {
            const auto first = static_cast<std::uint8_t>(bytes[0]);
            const auto second = static_cast<std::uint8_t>(bytes[1]);
            if ((first == 0xFF && second == 0xFE) || (first == 0xFE && second == 0xFF))
            {
                offset = 2;
            }
        }

        std::string result;
        result.reserve(bytes.size());

        auto readUnit = [&bytes, littleEndian](std::size_t at, std::uint16_t& unit) -> bool
        {
            if (at + 1 >= bytes.size())
            {
                return false;
            }
            const auto first = static_cast<std::uint8_t>(bytes[at]);
            const auto second = static_cast<std::uint8_t>(bytes[at + 1]);
            unit = littleEndian
                ? static_cast<std::uint16_t>(first | (second << 8))
                : static_cast<std::uint16_t>((first << 8) | second);
            return true;
        };

        while (offset + 1 < bytes.size())
        {
            std::uint16_t unit = 0;
            readUnit(offset, unit);
            offset += 2;

            std::uint32_t value = unit;
            if (unit >= 0xD800 && unit <= 0xDBFF && offset + 1 < bytes.size())
            {
                std::uint16_t low = 0;
                readUnit(offset, low);
                if (low >= 0xDC00 && low <= 0xDFFF)
                {
                    value = 0x10000 + ((static_cast<std::uint32_t>(unit) - 0xD800) << 10)
                        + (static_cast<std::uint32_t>(low) - 0xDC00);
                    offset += 2;
                }
                else
                {
                    value = 0xFFFD;
                }
            }
            else if (unit >= 0xD800 && unit <= 0xDFFF)
            {
                value = 0xFFFD;
            }

            appendUtf8(result, value);
        }

        return result;
    }

    std::string utf8ToUtf16(const std::string& utf8Text, bool littleEndian, bool withBom)
    {
        std::string result;
        result.reserve(utf8Text.size() * 2 + 2);

        auto appendUnit = [&result, littleEndian](std::uint16_t unit)
        {
            const auto first = static_cast<std::uint8_t>(unit & 0xFF);
            const auto second = static_cast<std::uint8_t>((unit >> 8) & 0xFF);
            if (littleEndian)
            {
                result.push_back(static_cast<char>(first));
                result.push_back(static_cast<char>(second));
            }
            else
            {
                result.push_back(static_cast<char>(second));
                result.push_back(static_cast<char>(first));
            }
        };

        if (withBom)
        {
            appendUnit(0xFEFF);
        }

        std::size_t index = 0;
        while (index < utf8Text.size())
        {
            const CodePoint codePoint = decodeUtf8(utf8Text, index);
            index += codePoint.length;

            if (codePoint.value <= 0xFFFF)
            {
                appendUnit(static_cast<std::uint16_t>(codePoint.value));
            }
            else
            {
                const std::uint32_t value = codePoint.value - 0x10000;
                appendUnit(static_cast<std::uint16_t>(0xD800 + (value >> 10)));
                appendUnit(static_cast<std::uint16_t>(0xDC00 + (value & 0x3FF)));
            }
        }

        return result;
    }

    TextLanguage detectLanguageFromName(const std::string& fileName)
    {
        const std::string lower = toLowerAscii(fileName);
        const std::size_t separator = lower.find_last_of("/\\");
        const std::string base = separator == std::string::npos
            ? lower : lower.substr(separator + 1);

        for (const syntax::LanguageDefinition& definition : syntax::Languages())
        {
            for (const char* name : definition.fileNames)
            {
                if (base == name)
                {
                    return definition.language;
                }
            }
        }

        const std::size_t dot = base.find_last_of('.');
        if (dot == std::string::npos)
        {
            return TextLanguage::PLAIN_TEXT;
        }
        const std::string extension = base.substr(dot);
        for (const syntax::LanguageDefinition& definition : syntax::Languages())
        {
            for (const char* candidate : definition.extensions)
            {
                if (extension == candidate)
                {
                    return definition.language;
                }
            }
        }
        return TextLanguage::PLAIN_TEXT;
    }

    const char* languageDisplayName(TextLanguage language)
    {
        const syntax::LanguageDefinition* definition = syntax::FindLanguage(language);
        return definition != nullptr ? definition->displayName : "纯文本";
    }

    const char* languageExtension(TextLanguage language)
    {
        const syntax::LanguageDefinition* definition = syntax::FindLanguage(language);
        return definition != nullptr ? definition->defaultExtension : ".txt";
    }

    std::string formatByteSize(std::uintmax_t bytes)
    {
        static const char* units[] = { "B", "KB", "MB", "GB" };
        double value = static_cast<double>(bytes);
        int unitIndex = 0;
        while (value >= 1024.0 && unitIndex < 3)
        {
            value /= 1024.0;
            ++unitIndex;
        }

        std::ostringstream stream;
        if (unitIndex == 0)
        {
            stream << bytes << ' ' << units[unitIndex];
        }
        else
        {
            stream << std::fixed << std::setprecision(1) << value << ' ' << units[unitIndex];
        }
        return stream.str();
    }

    std::size_t countWords(const std::string& utf8Text)
    {
        std::size_t words = 0;
        bool inLatinWord = false;
        std::size_t index = 0;

        while (index < utf8Text.size())
        {
            const CodePoint codePoint = decodeUtf8(utf8Text, index);
            index += codePoint.length;

            if (isCjkCodePoint(codePoint.value))
            {
                ++words;
                inLatinWord = false;
                continue;
            }

            if (codePoint.value <= 0x7F)
            {
                const auto ch = static_cast<unsigned char>(codePoint.value);
                if (std::isalnum(ch))
                {
                    if (!inLatinWord)
                    {
                        ++words;
                        inLatinWord = true;
                    }
                }
                else
                {
                    inLatinWord = false;
                }
            }
            else
            {
                inLatinWord = false;
            }
        }

        return words;
    }

    bool isWholeWordMatch(const std::string& utf8Text, std::size_t start, std::size_t end)
    {
        if (start >= end || end > utf8Text.size())
        {
            return false;
        }

        if (start > 0)
        {
            const std::size_t previousStart = previousCodePointStart(utf8Text, start);
            if (isWordCodePoint(decodeUtf8(utf8Text, previousStart).value)
                && isWordCodePoint(decodeUtf8(utf8Text, start).value))
            {
                return false;
            }
        }

        if (end < utf8Text.size())
        {
            const std::size_t lastStart = previousCodePointStart(utf8Text, end);
            if (isWordCodePoint(decodeUtf8(utf8Text, lastStart).value)
                && isWordCodePoint(decodeUtf8(utf8Text, end).value))
            {
                return false;
            }
        }
        return true;
    }

    bool isValidRegex(const std::string& pattern, std::string* error)
    {
        try
        {
            std::regex compiled(pattern, std::regex::ECMAScript);
            (void)compiled;
            return true;
        }
        catch (const std::regex_error& exception)
        {
            if (error != nullptr)
            {
                *error = exception.what();
            }
            return false;
        }
    }

    std::vector<std::pair<std::size_t, std::size_t>> findAllMatches(
        const std::string& utf8Text, const std::string& query, bool matchCase, bool wholeWord,
        bool useRegex, std::size_t maxMatches)
    {
        std::vector<std::pair<std::size_t, std::size_t>> matches;
        if (query.empty() || maxMatches == 0)
        {
            return matches;
        }
        if (useRegex)
        {
            try
            {
                const auto flags = std::regex::ECMAScript
                    | (matchCase ? std::regex::flag_type{} : std::regex::icase);
                std::regex compiled(query, flags);
                for (std::sregex_iterator it(utf8Text.begin(), utf8Text.end(), compiled), end;
                    it != end; ++it)
                {
                    const std::size_t start = static_cast<std::size_t>(it->position());
                    const std::size_t length = static_cast<std::size_t>(it->length());
                    if (length == 0)
                    {
                        continue;   // 跳过零宽匹配，避免替换/高亮死循环
                    }
                    const std::size_t finish = start + length;
                    if (!wholeWord || isWholeWordMatch(utf8Text, start, finish))
                    {
                        matches.emplace_back(start, finish);
                        if (matches.size() == maxMatches) break;
                    }
                }
            }
            catch (const std::regex_error&)
            {
                matches.clear();
            }
            return matches;
        }
        if (query.size() > utf8Text.size())
        {
            return matches;
        }

        const std::string folded = matchCase ? std::string{} : toLowerAscii(utf8Text);
        const std::string& haystack = matchCase ? utf8Text : folded;
        const std::string needle = matchCase ? query : toLowerAscii(query);
        std::size_t position = 0;
        while ((position = haystack.find(needle, position)) != std::string::npos)
        {
            const std::size_t end = position + needle.size();
            if (!wholeWord || isWholeWordMatch(utf8Text, position, end))
            {
                matches.emplace_back(position, end);
                if (matches.size() == maxMatches) break;
                position = end;
            }
            else
            {
                ++position;
            }
        }
        return matches;
    }

    SearchPosition locateMatch(const std::vector<MatchRanges>& files, int active,
        std::size_t start, std::size_t end, bool advance)
    {
        SearchPosition result;
        if (active < 0 || active >= static_cast<int>(files.size())) return result;
        int prefix = 0;
        for (int i = 0; i < static_cast<int>(files.size()); ++i)
        {
            if (i == active) prefix = result.total;
            result.total += static_cast<int>(files[i].size());
        }
        if (!result.total) return result;

        const auto& local = files[active];
        // 输入过程中不因其他文件有匹配而切换标签。
        if (!advance && local.empty()) return result;
        const auto it = std::lower_bound(local.begin(), local.end(),
            advance ? end : start, [](const auto& range, std::size_t at) { return range.first < at; });
        int ordinal = prefix + static_cast<int>(it - local.begin());
        if (!advance && it == local.end()) ordinal = prefix;
        if (ordinal == result.total) ordinal = 0;
        result.current = ordinal + 1;
        for (int i = 0; i < static_cast<int>(files.size()); ++i)
        {
            if (ordinal < static_cast<int>(files[i].size()))
            {
                result.document = i;
                result.index = ordinal;
                break;
            }
            ordinal -= static_cast<int>(files[i].size());
        }
        return result;
    }

    std::string replaceAllMatches(const std::string& utf8Text, const std::string& query,
        const std::string& replacement, bool matchCase, bool wholeWord, bool useRegex,
        std::size_t* replaced)
    {
        if (replaced) *replaced = 0;
        const auto matches = findAllMatches(utf8Text, query, matchCase, wholeWord, useRegex);
        if (matches.empty())
        {
            return utf8Text;
        }

        if (replaced) *replaced = matches.size();
        std::string result;
        if (useRegex)
        {
            try
            {
                const auto flags = std::regex::ECMAScript
                    | (matchCase ? std::regex::flag_type{} : std::regex::icase);
                std::regex compiled(query, flags);
                result = utf8Text;
                for (std::size_t index = matches.size(); index-- > 0;)
                {
                    const std::size_t start = matches[index].first;
                    const std::size_t length = matches[index].second - start;
                    const std::string matched = result.substr(start, length);
                    const std::string expanded = std::regex_replace(matched, compiled,
                        replacement, std::regex_constants::format_first_only);
                    result.replace(start, length, expanded);
                }
            }
            catch (const std::regex_error&)
            {
                return utf8Text;
            }
            return result;
        }
        result.reserve(utf8Text.size());
        std::size_t cursor = 0;
        for (const auto& [start, end] : matches)
        {
            result.append(utf8Text, cursor, start - cursor);
            result += replacement;
            cursor = end;
        }
        result.append(utf8Text, cursor);
        return result;
    }
}
