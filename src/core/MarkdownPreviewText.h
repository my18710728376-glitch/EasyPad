#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace easypad
{
    namespace
    {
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
    }
}
