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

        bool validateBrackets(const std::string& source, std::wstring& message)
        {
            std::vector<std::pair<char, int>> stack;
            bool inQuote = false;
            int quoteLine = 1;
            int line = 1;
            for (const char ch : source)
            {
                if (ch == '\n')
                {
                    ++line;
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
        std::size_t pos = 0;
        int lineNumber = 0;
        std::string firstLine;
        while (pos <= source.size())
        {
            const std::size_t newline = source.find('\n', pos);
            const std::string line = trimText(source.substr(pos,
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
            result.message = L"图表内容为空，请填写流程图或时序图源码。";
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
            result.message = L"第 " + std::to_wstring(lineNumber)
                + L" 行：缺少图表声明，请以 flowchart、graph 或 sequenceDiagram 开头。";
            return result;
        }

        if (!validateBrackets(source, result.message))
        {
            return result;
        }

        if (result.flowchart)
        {
            MermaidFlowchart chart;
            if (!parseMermaidFlowchart(source, chart) || chart.nodes.empty())
            {
                result.message = L"未找到有效节点或连线，请检查节点括号与箭头语法"
                    L"（例如 A[开始] --> B{判断}）。";
                return result;
            }
        }
        else
        {
            MermaidSequence sequence;
            if (!parseMermaidSequence(source, sequence) || sequence.participants.empty())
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
