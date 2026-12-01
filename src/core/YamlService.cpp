#include "YamlService.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <sstream>
#include <utility>
#include <vector>

#include <yaml-cpp/yaml.h>

#include "TextUtils.h"

namespace notepad
{
    namespace
    {
        constexpr std::size_t INDENT_UNIT = 2;

        std::vector<std::string> splitLines(const std::string& text)
        {
            std::vector<std::string> lines;
            std::string current;
            for (char ch : text)
            {
                if (ch == '\n')
                {
                    lines.push_back(current);
                    current.clear();
                }
                else if (ch != '\r')
                {
                    current.push_back(ch);
                }
            }
            lines.push_back(current);
            return lines;
        }

        std::size_t leadingSpaces(const std::string& line)
        {
            std::size_t count = 0;
            while (count < line.size() && line[count] == ' ')
            {
                ++count;
            }
            return count;
        }

        bool isBlank(const std::string& line)
        {
            return line.find_first_not_of(" \t\r") == std::string::npos;
        }

        bool isCommentOnly(const std::string& line)
        {
            const std::size_t first = line.find_first_not_of(" \t");
            return first != std::string::npos && line[first] == '#';
        }

        std::string trimTrailingSpaces(const std::string& value)
        {
            const std::size_t end = value.find_last_not_of(" \t");
            if (end == std::string::npos)
            {
                return {};
            }
            return value.substr(0, end + 1);
        }

        std::string stripCommentForBlockHeader(const std::string& line)
        {
            for (std::size_t i = 0; i < line.size(); ++i)
            {
                if (line[i] == '#' && (i == 0 || line[i - 1] == ' ' || line[i - 1] == '\t'))
                {
                    return line.substr(0, i);
                }
            }
            return line;
        }

        bool isBlockScalarHeader(const std::string& line)
        {
            std::string content = trimTrailingSpaces(stripCommentForBlockHeader(line));
            if (content.empty())
            {
                return false;
            }

            const std::size_t marker = content.find_last_of("|>");
            if (marker == std::string::npos)
            {
                return false;
            }
            if (marker > 0 && content[marker - 1] != ' ' && content[marker - 1] != ':' && content[marker - 1] != '-')
            {
                return false;
            }

            for (std::size_t i = marker + 1; i < content.size(); ++i)
            {
                const char ch = content[i];
                if (!(ch == '+' || ch == '-' || (ch >= '1' && ch <= '9')))
                {
                    return false;
                }
            }
            return true;
        }

        TextIssue makeIssueAtBytes(const std::string& text, std::size_t from, std::size_t to,
            std::string message, IssueSeverity severity)
        {
            TextIssue issue;
            issue.from = std::min(from, text.size());
            issue.to = std::min(std::max(to, issue.from), text.size());
            issue.start = text::positionAt(text, issue.from);
            issue.end = text::positionAt(text, issue.to);
            issue.message = std::move(message);
            issue.severity = severity;
            return issue;
        }

        TextIssue makeIssueAtPosition(const std::string& text, TextPosition position,
            std::string message, IssueSeverity severity)
        {
            const std::size_t offset = text::offsetAt(text, position);
            std::size_t length = 1;
            if (offset < text.size())
            {
                length = text::utf8CodePointLength(static_cast<unsigned char>(text[offset]));
            }
            return makeIssueAtBytes(text, offset, offset + length, std::move(message), severity);
        }

        std::string translateYamlError(const std::string& message)
        {
            struct Mapping
            {
                const char* keyword;
                const char* translation;
            };
            static const Mapping mappings[] = {
                { "end of map not found", "映射未正确结束，请检查缩进层级" },
                { "end of sequence not found", "序列未正确结束，请检查缩进层级" },
                { "found character that cannot start any token", "存在无法开始新节点的字符，通常是缩进错误或使用了 Tab" },
                { "invalid map key", "映射键格式无效" },
                { "illegal map value", "映射值格式无效" },
                { "map keys are not unique", "存在重复的映射键" },
                { "bad conversion", "值类型转换失败" },
                { "invalid scalar", "标量格式无效" },
                { "unexpected end of input", "输入意外结束，可能存在未闭合的结构" },
                { "unknown escape character", "转义字符无效" }
            };

            for (const Mapping& mapping : mappings)
            {
                if (message.find(mapping.keyword) != std::string::npos)
                {
                    return mapping.translation;
                }
            }
            return message;
        }

        void scanLeadingTabs(const std::string& text, const std::vector<std::string>& lines,
            std::optional<TextIssue>& firstError)
        {
            bool inBlockScalar = false;
            std::size_t blockHeaderIndent = 0;
            std::size_t lineOffset = 0;

            for (const std::string& line : lines)
            {
                if (inBlockScalar)
                {
                    if (isBlank(line))
                    {
                        lineOffset += line.size() + 1;
                        continue;
                    }
                    const std::size_t indent = leadingSpaces(line);
                    if (indent > blockHeaderIndent)
                    {
                        lineOffset += line.size() + 1;
                        continue;
                    }
                    inBlockScalar = false;
                }

                if (!isBlank(line))
                {
                    std::size_t i = 0;
                    while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
                    {
                        if (line[i] == '\t')
                        {
                            if (!firstError.has_value())
                            {
                                const std::size_t offset = lineOffset + i;
                                firstError = makeIssueAtBytes(text, offset, offset + 1,
                                    "YAML 缩进不能使用 Tab，请改用空格", IssueSeverity::ERROR_LEVEL);
                            }
                            break;
                        }
                        ++i;
                    }

                    if (isBlockScalarHeader(line))
                    {
                        inBlockScalar = true;
                        blockHeaderIndent = leadingSpaces(line);
                    }
                }

                lineOffset += line.size() + 1;
            }
        }

        void scanIndentWidths(const std::vector<std::string>& lines, std::optional<TextIssue>& warning,
            const std::string& text)
        {
            bool inBlockScalar = false;
            std::size_t blockHeaderIndent = 0;
            std::size_t lineOffset = 0;

            for (const std::string& line : lines)
            {
                if (inBlockScalar)
                {
                    if (isBlank(line))
                    {
                        lineOffset += line.size() + 1;
                        continue;
                    }
                    const std::size_t indent = leadingSpaces(line);
                    if (indent > blockHeaderIndent)
                    {
                        lineOffset += line.size() + 1;
                        continue;
                    }
                    inBlockScalar = false;
                }

                if (!isBlank(line) && !isCommentOnly(line))
                {
                    const std::size_t indent = leadingSpaces(line);
                    if (indent > 0 && indent % INDENT_UNIT != 0 && !warning.has_value())
                    {
                        warning = makeIssueAtBytes(text, lineOffset, lineOffset + indent,
                            "缩进宽度为 " + std::to_string(indent) + " 个空格，建议统一为 2 空格缩进",
                            IssueSeverity::WARNING_LEVEL);
                    }

                    if (isBlockScalarHeader(line))
                    {
                        inBlockScalar = true;
                        blockHeaderIndent = leadingSpaces(line);
                    }
                }

                lineOffset += line.size() + 1;
            }
        }

        bool parseYamlAll(const std::string& text, TextIssue* issue)
        {
            try
            {
                const std::vector<YAML::Node> documents = YAML::LoadAll(text);
                (void)documents;
                return true;
            }
            catch (const YAML::Exception& error)
            {
                if (issue == nullptr)
                {
                    return false;
                }

                const int line = error.mark.is_null() ? 0 : error.mark.line + 1;
                const int column = error.mark.is_null() ? 1 : error.mark.column + 1;
                *issue = makeIssueAtPosition(text, { line, column },
                    "YAML 语法错误：" + translateYamlError(error.msg), IssueSeverity::ERROR_LEVEL);
                return false;
            }
        }

        std::string reindent(const std::string& text)
        {
            const std::vector<std::string> lines = splitLines(text::normalizeToLf(text));
            std::vector<std::string> output;
            output.reserve(lines.size());

            std::vector<std::size_t> indentStack = { 0 };
            bool inBlockScalar = false;
            std::size_t blockHeaderIndent = 0;

            for (const std::string& line : lines)
            {
                if (inBlockScalar)
                {
                    if (isBlank(line))
                    {
                        output.emplace_back();
                        continue;
                    }
                    const std::size_t indent = leadingSpaces(line);
                    if (indent > blockHeaderIndent)
                    {
                        output.push_back(trimTrailingSpaces(line));
                        continue;
                    }
                    inBlockScalar = false;
                }

                if (isBlank(line))
                {
                    output.emplace_back();
                    continue;
                }

                if (isCommentOnly(line))
                {
                    output.push_back(trimTrailingSpaces(line));
                    continue;
                }

                const std::size_t indent = leadingSpaces(line);
                while (indentStack.size() > 1 && indent < indentStack.back())
                {
                    indentStack.pop_back();
                }
                if (indent > indentStack.back())
                {
                    indentStack.push_back(indent);
                }

                const std::size_t depth = indentStack.size() - 1;
                const std::string content = trimTrailingSpaces(line.substr(indent));
                output.push_back(std::string(depth * INDENT_UNIT, ' ') + content);

                if (isBlockScalarHeader(line))
                {
                    inBlockScalar = true;
                    blockHeaderIndent = indent;
                }
            }

            while (!output.empty() && output.back().empty())
            {
                output.pop_back();
            }

            std::string result;
            for (std::size_t i = 0; i < output.size(); ++i)
            {
                result += output[i];
                result.push_back('\n');
            }
            return result;
        }
    }

    ValidationResult validateYaml(const std::string& text)
    {
        ValidationResult result;

        const std::vector<std::string> lines = splitLines(text);

        std::optional<TextIssue> tabError;
        scanLeadingTabs(text, lines, tabError);
        if (tabError.has_value())
        {
            result.issues.push_back(*tabError);
            return result;
        }

        TextIssue parseIssue;
        if (!parseYamlAll(text, &parseIssue))
        {
            result.issues.push_back(parseIssue);
            return result;
        }

        std::optional<TextIssue> indentWarning;
        scanIndentWidths(lines, indentWarning, text);
        if (indentWarning.has_value())
        {
            result.issues.push_back(*indentWarning);
        }

        return result;
    }

    FormatResult formatYaml(const std::string& text)
    {
        FormatResult result;
        result.text = text;

        const ValidationResult validation = validateYaml(text);
        if (validation.hasErrors())
        {
            result.ok = false;
            result.issues = validation.issues;
            return result;
        }

        const EolStyle eol = text::detectEol(text);
        std::string formatted = reindent(text);
        formatted = text::convertEol(formatted, eol);

        TextIssue internalIssue;
        if (!parseYamlAll(formatted, &internalIssue))
        {
            result.ok = false;
            result.issues.push_back(makeIssueAtBytes(text, 0, 0,
                "格式化结果未通过 YAML 校验，已保留原文。", IssueSeverity::ERROR_LEVEL));
            return result;
        }

        result.ok = true;
        result.text = std::move(formatted);
        result.issues = validation.issues;
        return result;
    }
}
