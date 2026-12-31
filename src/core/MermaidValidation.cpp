#include "MermaidValidation.h"

#include <cctype>
#include <utility>
#include <vector>

#include "MermaidFlowchart.h"
#include "MermaidSequence.h"

namespace easypad
{
    namespace
    {
        std::string trimText(const std::string& value)
        {
            std::size_t first = 0;
            while (first < value.size()
                && (value[first] == ' ' || value[first] == '\t' || value[first] == '\r'))
            {
                ++first;
            }
            std::size_t last = value.size();
            while (last > first
                && (value[last - 1] == ' ' || value[last - 1] == '\t' || value[last - 1] == '\r'))
            {
                --last;
            }
            return value.substr(first, last - first);
        }

        char lowerAscii(char ch)
        {
            return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }

        bool startsWithWord(const std::string& text, const char* word)
        {
            const std::size_t length = std::char_traits<char>::length(word);
            if (text.size() < length)
            {
                return false;
            }
            for (std::size_t i = 0; i < length; ++i)
            {
                if (lowerAscii(text[i]) != word[i])
                {
                    return false;
                }
            }
            return text.size() == length || text[length] == ' ' || text[length] == '\t'
                || text[length] == '\r';
        }

        void blankLineRange(std::string& text, std::size_t start, std::size_t end)
        {
            for (std::size_t i = start; i < end && i < text.size(); ++i)
            {
                if (text[i] != '\n' && text[i] != '\r')
                {
                    text[i] = ' ';
                }
            }
        }

        /** @brief 将 YAML front-matter 与 %% 注释行替换为空格，保持行号与原字符偏移不变。 */
        std::string sanitizeMermaidForValidation(const std::string& source)
        {
            std::string cleaned = source;
            std::vector<std::pair<std::size_t, std::size_t>> lines;
            std::size_t pos = 0;
            while (pos <= source.size())
            {
                const std::size_t newline = source.find('\n', pos);
                const std::size_t end = newline == std::string::npos ? source.size() : newline;
                lines.push_back({ pos, end });
                if (newline == std::string::npos)
                {
                    break;
                }
                pos = newline + 1;
            }
            auto trimmedLine = [&source](std::size_t start, std::size_t end)
            {
                return trimText(source.substr(start, end - start));
            };
            std::size_t firstContent = lines.size();
            for (std::size_t i = 0; i < lines.size(); ++i)
            {
                if (!trimmedLine(lines[i].first, lines[i].second).empty())
                {
                    firstContent = i;
                    break;
                }
            }
            std::size_t commentStart = 0;
            if (firstContent < lines.size() && trimmedLine(lines[firstContent].first, lines[firstContent].second) == "---")
            {
                blankLineRange(cleaned, lines[firstContent].first, lines[firstContent].second);
                for (std::size_t i = firstContent + 1; i < lines.size(); ++i)
                {
                    const std::string lineText = trimmedLine(lines[i].first, lines[i].second);
                    blankLineRange(cleaned, lines[i].first, lines[i].second);
                    if (lineText == "---" || lineText == "...")
                    {
                        commentStart = i + 1;
                        break;
                    }
                    commentStart = i + 1;
                }
            }
            for (std::size_t i = commentStart; i < lines.size(); ++i)
            {
                const std::string lineText = trimmedLine(lines[i].first, lines[i].second);
                if (lineText.rfind("%%", 0) == 0)
                {
                    blankLineRange(cleaned, lines[i].first, lines[i].second);
                }
            }
            return cleaned;
        }

        bool validateBrackets(const std::string& source, std::wstring& message)
        {
            std::vector<std::pair<char, int>> stack;
            bool inQuote = false;
            int quoteLine = 1;
            int line = 1;
            for (std::size_t i = 0; i < source.size(); ++i)
            {
                const char ch = source[i];
                if (ch == '\n')
                {
                    ++line;
                    continue;
                }
                if (ch == '\\' && i + 1 < source.size() && source[i + 1] != '\n')
                {
                    // 跳过转义字符，避免 \" 或 \[ 被误当作定界符。
                    ++i;
                    continue;
                }
                if (ch == '"')
                {
                    if (!inQuote)
                    {
                        quoteLine = line;
                    }
                    inQuote = !inQuote;
                    continue;
                }
                if (inQuote)
                {
                    continue;
                }
                if (ch == '[' || ch == '(' || ch == '{')
                {
                    stack.push_back({ ch, line });
                    continue;
                }
                if (ch != ']' && ch != ')' && ch != '}')
                {
                    continue;
                }
                const char open = ch == ']' ? '[' : (ch == ')' ? '(' : '{');
                if (stack.empty() || stack.back().first != open)
                {
                    message = L"第 " + std::to_wstring(line) + L" 行：括号配对错误，出现多余的 "
                        + std::wstring(1, static_cast<wchar_t>(ch)) + L"。";
                    return false;
                }
                stack.pop_back();
            }
            if (inQuote)
            {
                message = L"第 " + std::to_wstring(quoteLine) + L" 行：引号未闭合。";
                return false;
            }
            if (!stack.empty())
            {
                message = L"第 " + std::to_wstring(stack.back().second) + L" 行：括号 "
                    + std::wstring(1, static_cast<wchar_t>(stack.back().first)) + L" 未闭合。";
                return false;
            }
            return true;
        }
    }

    MermaidValidationResult validateMermaidSource(const std::string& source)
    {
        MermaidValidationResult result;
        const std::string cleaned = sanitizeMermaidForValidation(source);
        std::size_t pos = 0;
        int lineNumber = 0;
        std::string firstLine;
        while (pos <= cleaned.size())
        {
            const std::size_t newline = cleaned.find('\n', pos);
            const std::string line = trimText(cleaned.substr(pos,
                newline == std::string::npos ? std::string::npos : newline - pos));
            ++lineNumber;
            if (!line.empty() && line.rfind("%%", 0) != 0)
            {
                firstLine = line;
                break;
            }
            if (newline == std::string::npos)
            {
                break;
            }
            pos = newline + 1;
        }
        if (firstLine.empty())
        {
            result.message = L"图表内容为空，请填写 Mermaid 源码。";
            return result;
        }
        if (startsWithWord(firstLine, "flowchart") || startsWithWord(firstLine, "graph"))
        {
            result.flowchart = true;
        }
        else if (startsWithWord(firstLine, "sequencediagram"))
        {
            result.sequence = true;
        }
        else
        {
            MermaidFlowchart chart;
            if (parseMermaidChart(cleaned, chart))
            {
                // ER 关系中的花括号表示基数，不能按流程图检查括号配对。
                result.flowchart = true;
                result.valid = true;
                return result;
            }
            result.message = L"第 " + std::to_wstring(lineNumber)
                + L" 行：缺少图表声明、类型不支持或图表数据格式有误。";
            return result;
        }

        if (!validateBrackets(cleaned, result.message))
        {
            return result;
        }

        if (result.flowchart)
        {
            MermaidFlowchart chart;
            if (!parseMermaidFlowchart(cleaned, chart) || chart.nodes.empty())
            {
                result.message = L"未找到有效节点或连线，请检查节点括号与箭头语法"
                    L"（例如 A[开始] --> B{判断}）。";
                return result;
            }
        }
        else
        {
            MermaidSequence sequence;
            if (!parseMermaidSequence(cleaned, sequence) || sequence.participants.empty())
            {
                result.message = L"未找到有效参与者或消息，请检查 participant 声明与消息箭头"
                    L"（例如 participant U as 用户 / U->>E: 消息）。";
                return result;
            }
        }
        result.valid = true;
        return result;
    }
}
