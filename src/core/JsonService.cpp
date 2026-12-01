#include "JsonService.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include <nlohmann/json.hpp>

#include "TextUtils.h"

namespace notepad
{
    namespace
    {
        using OrderedJson = nlohmann::ordered_json;

        std::pair<std::size_t, std::size_t> highlightRange(const std::string& text, std::size_t offset)
        {
            if (text.empty())
            {
                return { 0, 0 };
            }

            std::size_t from = std::min(offset, text.size());
            if (from == text.size())
            {
                from = text.size() - 1;
                while (from > 0 && (static_cast<unsigned char>(text[from]) & 0xC0) == 0x80)
                {
                    --from;
                }
            }

            const auto lead = static_cast<unsigned char>(text[from]);
            std::size_t length = text::utf8CodePointLength(lead);
            const std::size_t to = std::min(text.size(), from + std::max<std::size_t>(1, length));
            return { from, to };
        }

        TextIssue makeJsonIssue(const std::string& text, std::size_t offset, std::string message)
        {
            const auto range = highlightRange(text, offset);
            TextIssue issue;
            issue.from = range.first;
            issue.to = range.second;
            issue.start = text::positionAt(text, issue.from);
            issue.end = text::positionAt(text, issue.to);
            issue.message = std::move(message);
            issue.severity = IssueSeverity::ERROR_LEVEL;
            return issue;
        }

        bool extractJsonErrorPosition(const std::string& what, TextPosition& position)
        {
            const std::string lineMarker = "parse error at line ";
            const std::size_t lineStart = what.find(lineMarker);
            if (lineStart == std::string::npos)
            {
                return false;
            }

            const char* cursor = what.c_str() + lineStart + lineMarker.size();
            char* end = nullptr;
            const long line = std::strtol(cursor, &end, 10);
            if (end == cursor)
            {
                return false;
            }

            const std::string columnMarker = "column ";
            const std::size_t columnStart = what.find(columnMarker, static_cast<std::size_t>(end - what.c_str()));
            if (columnStart == std::string::npos)
            {
                return false;
            }

            cursor = what.c_str() + columnStart + columnMarker.size();
            const long column = std::strtol(cursor, &end, 10);
            if (end == cursor || line <= 0 || column <= 0)
            {
                return false;
            }

            position.line = static_cast<int>(line);
            position.column = static_cast<int>(column);
            return true;
        }

        TextIssue makeJsonIssueAtPosition(const std::string& text, const nlohmann::json::parse_error& error,
            std::string message)
        {
            TextPosition position;
            if (!extractJsonErrorPosition(error.what(), position))
            {
                return makeJsonIssue(text, error.byte, std::move(message));
            }

            const std::size_t offset = text::offsetAt(text, position);
            const auto range = highlightRange(text, offset);
            TextIssue issue;
            issue.from = range.first;
            issue.to = range.second;
            issue.start = position;
            issue.end = text::positionAt(text, issue.to);
            issue.message = std::move(message);
            issue.severity = IssueSeverity::ERROR_LEVEL;
            return issue;
        }

        std::string buildJsonErrorMessage(const nlohmann::json::parse_error& error)
        {
            std::string detail = error.what();

            // 去掉 nlohmann 的异常编号与位置前缀，界面会单独展示行列。
            const std::string positionMarker = "parse error at line ";
            const std::size_t position = detail.find(positionMarker);
            if (position != std::string::npos)
            {
                const std::size_t reasonStart = detail.find(": ", position);
                if (reasonStart != std::string::npos)
                {
                    detail = detail.substr(reasonStart + 2);
                }
            }
            else
            {
                const std::size_t bracket = detail.find("] ");
                if (bracket != std::string::npos)
                {
                    detail = detail.substr(bracket + 2);
                }
            }
            return "JSON 语法错误：" + detail;
        }
    }

    ValidationResult validateJson(const std::string& text)
    {
        ValidationResult result;

        try
        {
            const OrderedJson parsed = OrderedJson::parse(text);
            (void)parsed;
        }
        catch (const nlohmann::json::parse_error& error)
        {
            result.issues.push_back(makeJsonIssueAtPosition(text, error, buildJsonErrorMessage(error)));
        }
        catch (const std::exception& error)
        {
            result.issues.push_back(makeJsonIssue(text, 0, std::string("JSON 解析失败：") + error.what()));
        }

        return result;
    }

    FormatResult formatJson(const std::string& text)
    {
        FormatResult result;
        result.text = text;

        try
        {
            const OrderedJson parsed = OrderedJson::parse(text);
            std::string formatted = parsed.dump(2, ' ', false);
            formatted = text::normalizeToLf(formatted);
            if (formatted.empty() || formatted.back() != '\n')
            {
                formatted.push_back('\n');
            }
            formatted = text::convertEol(formatted, text::detectEol(text));

            result.ok = true;
            result.text = std::move(formatted);
            return result;
        }
        catch (const nlohmann::json::parse_error& error)
        {
            result.issues.push_back(makeJsonIssueAtPosition(text, error, buildJsonErrorMessage(error)));
        }
        catch (const std::exception& error)
        {
            result.issues.push_back(makeJsonIssue(text, 0, std::string("JSON 解析失败：") + error.what()));
        }

        result.ok = false;
        return result;
    }
}
