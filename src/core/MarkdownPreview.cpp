#include "MarkdownPreview.h"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <utility>

#include <md4c.h>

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
            STRIKETHROUGH
        };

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

        class PreviewBuilder
        {
        public:
            PreviewDocument build(const std::string& markdown)
            {
                MD_PARSER parser{};
                parser.flags = MD_DIALECT_GITHUB | MD_FLAG_NOHTML;
                parser.enter_block = &PreviewBuilder::enterBlockCallback;
                parser.leave_block = &PreviewBuilder::leaveBlockCallback;
                parser.enter_span = &PreviewBuilder::enterSpanCallback;
                parser.leave_span = &PreviewBuilder::leaveSpanCallback;
                parser.text = &PreviewBuilder::textCallback;

                md_parse(markdown.c_str(), static_cast<MD_SIZE>(markdown.size()), &parser, this);

                flushLine();
                while (!document_.lines.empty() && document_.lines.back().runs.empty()
                    && document_.lines.back().style == PreviewLineStyle::BLANK)
                {
                    document_.lines.pop_back();
                }
                return std::move(document_);
            }

            int enterBlock(MD_BLOCKTYPE type, void* detail)
            {
                switch (type)
                {
                case MD_BLOCK_QUOTE:
                    flushLine();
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
                    flushLine();
                    addBlankLine();
                    inCode_ = true;
                    continuationPrefix_.clear();
                    break;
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
                    break;
                case MD_BLOCK_THEAD:
                    tableHeader_ = true;
                    break;
                case MD_BLOCK_TBODY:
                    tableHeader_ = false;
                    break;
                case MD_BLOCK_TR:
                    rowRuns_.clear();
                    cellCount_ = 0;
                    break;
                case MD_BLOCK_TH:
                case MD_BLOCK_TD:
                {
                    if (cellCount_ > 0)
                    {
                        PreviewInlineStyle style;
                        style.marker = true;
                        appendRowRun(L" \u2502 ", style);
                    }
                    ++cellCount_;
                    break;
                }
                case MD_BLOCK_DOC:
                case MD_BLOCK_HTML:
                default:
                    break;
                }
                return 0;
            }

            int leaveBlock(MD_BLOCKTYPE type, void* detail)
            {
                (void)detail;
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
                    if (!lists_.empty() && !lists_.back().tight)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_H:
                case MD_BLOCK_P:
                    flushLine();
                    if (lists_.empty() && quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_CODE:
                    flushLine();
                    inCode_ = false;
                    if (lists_.empty() && quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_TABLE:
                    pushTableRow();
                    inTable_ = false;
                    if (quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_TR:
                    pushTableRow();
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
                    inlineStack_.push_back(InlineKind::LINK);
                    break;
                case MD_SPAN_DEL:
                    inlineStack_.push_back(InlineKind::STRIKETHROUGH);
                    break;
                default:
                    break;
                }
                return 0;
            }

            int leaveSpan(MD_SPANTYPE type, void* detail)
            {
                (void)detail;
                switch (type)
                {
                case MD_SPAN_STRONG:
                case MD_SPAN_EM:
                case MD_SPAN_CODE:
                case MD_SPAN_A:
                case MD_SPAN_DEL:
                    if (!inlineStack_.empty())
                    {
                        inlineStack_.pop_back();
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

                const std::string raw(text, size);
                switch (type)
                {
                case MD_TEXT_NULLCHAR:
                    return 0;
                case MD_TEXT_HTML:
                    return 0;
                case MD_TEXT_BR:
                    if (inTable_)
                    {
                        appendTableText(L" ");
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
                        appendTableText(L" ");
                    }
                    else if (!inCode_)
                    {
                        appendText(L" ", inlineStyle());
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
                        appendText(text::utf8ToWide(raw), style);
                    }
                    return 0;
                case MD_TEXT_ENTITY:
                    appendNormalText(text::utf8ToWide(decodeHtmlEntity(raw)));
                    return 0;
                case MD_TEXT_LATEXMATH:
                case MD_TEXT_NORMAL:
                default:
                    appendNormalText(text::utf8ToWide(raw));
                    return 0;
                }
            }

        private:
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
                std::wstring result;
                for (int i = 0; i < quoteDepth_; ++i)
                {
                    result += L"\u258E ";
                }
                return result;
            }

            std::wstring listTextIndent() const
            {
                if (lists_.empty())
                {
                    return {};
                }
                return spaces((lists_.size() - 1) * 2 + 2);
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
                std::wstring prefix = spaces((lists_.size() - 1) * 2);
                if (list.ordered)
                {
                    prefix += std::to_wstring(list.nextNumber++);
                    prefix += L". ";
                }
                else
                {
                    prefix += L"\u2022 ";
                }

                if (detail != nullptr)
                {
                    const auto* itemDetail = static_cast<const MD_BLOCK_LI_DETAIL*>(detail);
                    if (itemDetail->is_task != 0)
                    {
                        const bool checked = itemDetail->task_mark == 'x' || itemDetail->task_mark == 'X';
                        prefix += checked ? L"\u2611 " : L"\u2610 ";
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
                    }
                }
                return style;
            }

            void startLine(PreviewLineStyle style, const std::wstring& prefix)
            {
                flushLine();
                current_ = PreviewLine{};
                current_.style = style;
                currentStyle_ = style;
                hasCurrent_ = true;

                if (quoteDepth_ > 0)
                {
                    appendRun(quotePrefix(), markerStyle());
                }
                if (!prefix.empty())
                {
                    appendRun(prefix, markerStyle());
                }
            }

            void flushLine()
            {
                if (!hasCurrent_)
                {
                    return;
                }

                trimCurrentLine();
                if (!current_.runs.empty() || current_.style == PreviewLineStyle::CODE)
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
                    last.text.resize(end + 1);
                    break;
                }
            }

            void addBlankLine()
            {
                flushLine();
                if (document_.lines.empty())
                {
                    return;
                }
                if (document_.lines.back().style != PreviewLineStyle::BLANK)
                {
                    PreviewLine blank;
                    blank.style = PreviewLineStyle::BLANK;
                    document_.lines.push_back(std::move(blank));
                }
            }

            void appendRun(std::wstring text, const PreviewInlineStyle& style)
            {
                if (text.empty())
                {
                    return;
                }
                if (!current_.runs.empty() && current_.runs.back().style == style)
                {
                    current_.runs.back().text += text;
                }
                else
                {
                    current_.runs.push_back({ std::move(text), style });
                }
            }

            void appendRowRun(std::wstring text, const PreviewInlineStyle& style)
            {
                if (text.empty())
                {
                    return;
                }
                if (!rowRuns_.empty() && rowRuns_.back().style == style)
                {
                    rowRuns_.back().text += text;
                }
                else
                {
                    rowRuns_.push_back({ std::move(text), style });
                }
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

            void appendText(std::wstring text, const PreviewInlineStyle& style)
            {
                if (inTable_)
                {
                    appendTableText(std::move(text));
                    return;
                }
                ensureLine();
                appendRun(std::move(text), style);
            }

            void appendNormalText(std::wstring text)
            {
                appendText(std::move(text), inlineStyle());
            }

            void appendTableText(std::wstring text)
            {
                if (!inTable_)
                {
                    return;
                }
                appendRowRun(std::move(text), inlineStyle());
            }

            void appendCodeBlock(const std::string& raw)
            {
                const std::wstring wide = text::utf8ToWide(raw);
                std::size_t start = 0;
                bool hadAny = false;

                while (start <= wide.size())
                {
                    const std::size_t newline = wide.find(L'\n', start);
                    const std::wstring segment = newline == std::wstring::npos
                        ? wide.substr(start)
                        : wide.substr(start, newline - start);

                    startLine(PreviewLineStyle::CODE, {});
                    PreviewInlineStyle codeStyle;
                    codeStyle.code = true;
                    appendRun(L"  " + segment, codeStyle);
                    flushLine();
                    hadAny = true;

                    if (newline == std::wstring::npos)
                    {
                        break;
                    }
                    start = newline + 1;
                    if (start >= wide.size())
                    {
                        break;
                    }
                }

                if (!hadAny && raw.empty())
                {
                    startLine(PreviewLineStyle::CODE, {});
                    flushLine();
                }
            }

            void pushTableRow()
            {
                if (rowRuns_.empty())
                {
                    return;
                }

                PreviewLine line;
                line.style = tableHeader_ ? PreviewLineStyle::TABLE_HEADER : PreviewLineStyle::TABLE;
                if (quoteDepth_ > 0)
                {
                    line.runs.push_back({ quotePrefix(), markerStyle() });
                }
                for (PreviewRun& run : rowRuns_)
                {
                    line.runs.push_back(std::move(run));
                }
                document_.lines.push_back(std::move(line));
                rowRuns_.clear();
                cellCount_ = 0;
            }

            PreviewDocument document_;
            PreviewLine current_;
            PreviewLineStyle currentStyle_ = PreviewLineStyle::PARAGRAPH;
            bool hasCurrent_ = false;
            bool inCode_ = false;
            bool inTable_ = false;
            bool tableHeader_ = false;
            int quoteDepth_ = 0;
            int cellCount_ = 0;
            std::wstring pendingListPrefix_;
            std::wstring continuationPrefix_;
            std::vector<PreviewRun> rowRuns_;
            std::vector<ListContext> lists_;
            std::vector<InlineKind> inlineStack_;
        };
    }

    PreviewDocument buildMarkdownPreview(const std::string& utf8Markdown)
    {
        PreviewBuilder builder;
        return builder.build(utf8Markdown);
    }
}
