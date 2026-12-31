#include "MarkdownPreview.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <deque>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <md4c.h>

#include "MathFormula.h"
#include "MarkdownObjectRanges.h"
#include "TextUtils.h"

#include "MarkdownPreviewText.h"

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
            STRIKETHROUGH,
            MATH
        };

        /** @brief 当前打开的链接目标（支持 MD_SPAN_A 的属性保存）。 */
        struct LinkContext
        {
            std::wstring url;
            std::wstring title;
        };

        /** @brief 代码块的语法家族，用于选择注释/字符串规则与关键字表。 */
#include "MarkdownPreviewCode.h"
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

        std::wstring wideSpaces(std::size_t count)
        {
            return std::wstring(count, L'\u3000');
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

#include "MarkdownPreviewTable.h"
#include "MarkdownPreviewInline.h"
        class PreviewBuilder
        {
        public:
            explicit PreviewBuilder(const MarkdownRenderOptions& options) : options_(options) {}

            /** @brief 分块解析时的脚注上下文：全局标签映射与首次引用顺序表。 */
            struct FootnoteContext
            {
                std::unordered_map<std::wstring, int>* labelIds = nullptr;
                std::vector<std::pair<std::wstring, int>>* order = nullptr;
            };

            /** @brief 启用分块脚注上下文：脚注定义块不再就地输出，引用编号按全局标签分配。 */
            void setFootnoteContext(const FootnoteContext& ctx)
            {
                footnoteContext_ = ctx;
                hasFootnoteContext_ = true;
            }

            PreviewDocument build(const std::string& markdown, bool trimTrailingBlank = true,
                bool allowLeadingBlank = false, int firstBlockId = 1, int firstQuoteId = 1)
            {
                allowLeadingBlank_ = allowLeadingBlank;
                nextBlockId_ = firstBlockId;
                nextQuoteId_ = firstQuoteId;
                markdown_ = &markdown;
                mathRanges_ = scanMathRanges(markdown);
                mermaidRanges_ = scanMermaidBlocks(markdown);
                const DetailsScan detailsScan = scanDetailsTags(markdown);
                summaryDetailsOffsets_ = detailsScan.summaryToDetails;
                collapsedSet_ = std::unordered_set<std::size_t>(
                    options_.collapsedDetails.begin(), options_.collapsedDetails.end());
                collapsedRanges_.clear();
                collapsedCloseOffsets_.clear();
                for (const DetailsBlock& block : detailsScan.blocks)
                {
                    if (collapsedSet_.count(block.openOffset) > 0
                        && block.summaryEnd < block.closeTagStart)
                    {
                        collapsedRanges_.push_back({ block.summaryEnd, block.closeTagStart });
                        collapsedCloseOffsets_.insert(block.closeTagStart);
                    }
                }
                inCollapsedContent_ = false;
                justClosedCollapsed_ = false;
                inFootnoteDef_ = false;
                nextSummaryOffset_ = 0;
                pendingDetailsOffsets_.clear();
                nextMathRange_ = 0;
                nextMermaidRange_ = 0;
                MD_PARSER parser{};
                // 任务列表（MD_DIALECT_GITHUB 内置）、数学公式、图片与 Mermaid 均始终启用。
                parser.flags = MD_DIALECT_GITHUB | MD_FLAG_NOHTML | MD_FLAG_LATEXMATHSPANS;
                // 所见即所得模式与 parseMarkdownTableAt 使用相同的表尾判定。
                if (options_.preserveLineBreaks) parser.flags |= MD_FLAG_TABLE_ROW_PIPE;
                parser.enter_block = &PreviewBuilder::enterBlockCallback;
                parser.leave_block = &PreviewBuilder::leaveBlockCallback;
                parser.enter_span = &PreviewBuilder::enterSpanCallback;
                parser.leave_span = &PreviewBuilder::leaveSpanCallback;
                parser.text = &PreviewBuilder::textCallback;

                md_parse(markdown.c_str(), static_cast<MD_SIZE>(markdown.size()), &parser, this);

                flushLine();
                if (trimTrailingBlank)
                {
                    while (!document_.lines.empty() && document_.lines.back().runs.empty()
                        && document_.lines.back().style == PreviewLineStyle::BLANK)
                    {
                        document_.lines.pop_back();
                    }
                }
                assignTableSources(markdown);
                return std::move(document_);
            }

            int nextBlockIdValue() const { return nextBlockId_; }
            int nextQuoteIdValue() const { return nextQuoteId_; }

            /** @brief 把预览表格与源码位置配对：按表头文本顺序匹配，跳过代码块/引用块。 */
            void assignTableSources(const std::string& markdown)
            {
                const std::vector<MarkdownTableSource> sources = scanMarkdownTableSources(markdown);
                if (sources.empty())
                {
                    return;
                }

                std::size_t nextSource = 0;
                for (PreviewTableGrid& table : document_.tables)
                {
                    if (table.columnCount <= 0
                        || table.cells.size() < static_cast<std::size_t>(table.columnCount))
                    {
                        continue;
                    }
                    std::vector<std::wstring> header;
                    header.reserve(static_cast<std::size_t>(table.columnCount));
                    for (int column = 0; column < table.columnCount; ++column)
                    {
                        std::wstring text;
                        for (const PreviewRun& run : table.cells[static_cast<std::size_t>(column)].runs)
                        {
                            text += run.text;
                        }
                        header.push_back(normalizePreviewHeader(std::move(text)));
                    }

                    for (std::size_t index = nextSource; index < sources.size(); ++index)
                    {
                        if (sources[index].headerCells != header)
                        {
                            continue;
                        }
                        table.sourceStart = sources[index].start;
                        table.sourceEnd = sources[index].end;
                        nextSource = index + 1;
                        break;
                    }
                }
            }

            int enterBlock(MD_BLOCKTYPE type, void* detail)
            {
                if (hasFootnoteContext_)
                {
                    // 分块模式：脚注定义正文与文末汇总区统一由全局流程输出，这里整块跳过。
                    if (type == MD_BLOCK_FOOTNOTE_DEF_SECTION)
                    {
                        return 0;
                    }
                    if (type == MD_BLOCK_FOOTNOTE_DEF)
                    {
                        inFootnoteDef_ = true;
                        return 0;
                    }
                    if (inFootnoteDef_)
                    {
                        return 0;
                    }
                }
                switch (type)
                {
                case MD_BLOCK_QUOTE:
                    flushLine();
                    if (quoteDepth_ == 0)
                    {
                        // 顶层引用块与前方相邻内容之间始终保留空行间隔，避免紧贴正文或标题。
                        addBlankLine();
                        currentQuoteId_ = nextQuoteId_++;
                    }
                    else
                    {
                        // 嵌套引用与上一级引用内容之间保留一个空行，避免二级引用线紧贴上一级文字。
                        addBlankLine();
                    }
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
                {
                    flushLine();
                    addBlankLine();
                    codePending_.clear();
                    continuationPrefix_.clear();
                    codeLanguage_.clear();
                    pendingSourceStart_ = std::string::npos;
                    pendingSourceEnd_ = std::string::npos;
                    if (detail != nullptr)
                    {
                        const auto* codeDetail = static_cast<const MD_BLOCK_CODE_DETAIL*>(detail);
                        if (codeDetail->lang.text != nullptr && codeDetail->lang.size > 0)
                        {
                            codeLanguage_.assign(codeDetail->lang.text, codeDetail->lang.size);
                        }
                    }
                    // Mermaid 代码块：收集源码交给预览控件绘制流程图。
                    if (asciiLower(codeLanguage_) == "mermaid")
                    {
                        mermaidBlock_ = true;
                        mermaidSource_.clear();
                        inCode_ = false;
                        currentBlockId_ = -1;
                        break;
                    }
                    inCode_ = true;
                    codeFamily_ = familyFromLanguage(codeLanguage_);
                    codeInBlockComment_ = false;
                    currentBlockId_ = nextBlockId_++;
                    // 代码块左上角的语言标识行，让读者一眼看出语言类型
                    if (!codeLanguage_.empty())
                    {
                        std::wstring label = text::utf8ToWide(codeLanguage_);
                        const std::size_t separator = label.find_first_of(L" \t{,");
                        if (separator != std::wstring::npos)
                        {
                            label.resize(separator);
                        }
                        startLine(PreviewLineStyle::CODE, {});
                        PreviewInlineStyle labelStyle;
                        labelStyle.code = true;
                        labelStyle.codeLabel = true;
                        appendRun(label, labelStyle);
                        flushLine();
                    }
                    break;
                }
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
                    tableRows_.clear();
                    currentCells_.clear();
                    break;
                case MD_BLOCK_THEAD:
                    tableHeader_ = true;
                    break;
                case MD_BLOCK_TBODY:
                    tableHeader_ = false;
                    break;
                case MD_BLOCK_TR:
                    currentCells_.clear();
                    break;
                case MD_BLOCK_TH:
                case MD_BLOCK_TD:
                {
                    TableCell cell;
                    if (detail != nullptr)
                    {
                        const auto* cellDetail = static_cast<const MD_BLOCK_TD_DETAIL*>(detail);
                        cell.align = cellDetail->align;
                    }
                    currentCells_.push_back(std::move(cell));
                    break;
                }
                case MD_BLOCK_FOOTNOTE_DEF_SECTION:
                {
                    flushLine();
                    addBlankLine();
                    startLine(PreviewLineStyle::HORIZONTAL_RULE, {});
                    PreviewInlineStyle style;
                    style.marker = true;
                    appendRun(L"\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500", style);
                    flushLine();
                    addBlankLine();
                    break;
                }
                case MD_BLOCK_FOOTNOTE_DEF:
                {
                    flushLine();
                    int footnoteId = 1;
                    if (detail != nullptr)
                    {
                        const auto* definition = static_cast<const MD_BLOCK_FOOTNOTE_DEF_DETAIL*>(detail);
                        if (definition->id != 0)
                        {
                            footnoteId = static_cast<int>(definition->id);
                        }
                    }
                    // md4c 脚注定义正文直接以内联文本回调输出，不包裹 MD_BLOCK_P，
                    // 因此在进入定义时立即建立脚注行并写入编号前缀。
                    startLine(PreviewLineStyle::FOOTNOTE, {});
                    PreviewInlineStyle labelStyle;
                    labelStyle.footnoteRef = true;
                    appendRun(L"[" + std::to_wstring(footnoteId) + L"] ", labelStyle);
                    continuationPrefix_ = spaces(4);
                    break;
                }
                case MD_BLOCK_DOC:
                case MD_BLOCK_HTML:
                default:
                    break;
                }
                return 0;
            }

            /** @brief 分块模式下按全局首次引用顺序分配脚注编号（标签相同即同一脚注）。 */
            int globalFootnoteId(const std::wstring& label)
            {
                if (footnoteContext_.labelIds == nullptr || footnoteContext_.order == nullptr)
                {
                    return 1;
                }
                const auto found = footnoteContext_.labelIds->find(label);
                if (found != footnoteContext_.labelIds->end())
                {
                    return found->second;
                }
                const int id = static_cast<int>(footnoteContext_.labelIds->size()) + 1;
                footnoteContext_.labelIds->emplace(label, id);
                footnoteContext_.order->emplace_back(label, id);
                return id;
            }

            int leaveBlock(MD_BLOCKTYPE type, void* detail)
            {
                (void)detail;
                if (hasFootnoteContext_)
                {
                    if (type == MD_BLOCK_FOOTNOTE_DEF)
                    {
                        inFootnoteDef_ = false;
                        return 0;
                    }
                    if (type == MD_BLOCK_FOOTNOTE_DEF_SECTION || inFootnoteDef_)
                    {
                        return 0;
                    }
                }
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
                        currentQuoteId_ = -1;
                        addBlankLine();
                    }
                    else
                    {
                        // 嵌套引用结束时同样留出空行，与下一段上一级引用内容保持清晰间隔。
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
                    pendingTaskCheckbox_ = false;
                    pendingTaskChecked_ = false;
                    if (!lists_.empty() && !lists_.back().tight)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_H:
                    // 标题后不再追加空行：标题自身行盒已含上下留白，紧邻正文可避免间距过大，
                    // 与主流 Markdown 渲染工具标题后的默认间距保持一致。
                    flushLine();
                    break;
                case MD_BLOCK_P:
                    flushLine();
                    if (lists_.empty() && quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_CODE:
                    if (mermaidBlock_)
                    {
                        flushLine();
                        mermaidBlock_ = false;
                        const int lineIndex = static_cast<int>(document_.lines.size());
                        PreviewLine placeholder;
                        placeholder.style = PreviewLineStyle::MERMAID;
                        placeholder.quoteId = currentQuoteId_;
                        placeholder.quoteDepth = quoteDepth_;
                        placeholder.runs.push_back({ L" ", PreviewInlineStyle{} });
                        document_.lines.push_back(std::move(placeholder));
                        PreviewMermaidBlock block;
                        block.line = lineIndex;
                        block.source = mermaidSource_;
                        if (nextMermaidRange_ < mermaidRanges_.size())
                        {
                            const MarkdownMermaidRange& range = mermaidRanges_[nextMermaidRange_++];
                            block.sourceStart = range.start;
                            block.sourceEnd = range.end;
                            block.contentStart = range.contentStart;
                            block.contentEnd = range.contentEnd;
                        }
                        document_.mermaid.push_back(std::move(block));
                        mermaidSource_.clear();
                        addBlankLine();
                        break;
                    }
                    if (!codePending_.empty())
                    {
                        emitCodeLine(codePending_);
                        codePending_.clear();
                    }
                    flushLine();
                    currentBlockId_ = -1;
                    inCode_ = false;
                    pendingSourceStart_ = std::string::npos;
                    pendingSourceEnd_ = std::string::npos;
                    if (lists_.empty() && quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_TABLE:
                    renderTableGrid();
                    inTable_ = false;
                    if (quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_TR:
                    if (!currentCells_.empty())
                    {
                        for (TableCell& cell : currentCells_)
                        {
                            finalizeTableCell(cell);
                        }
                        tableRows_.push_back({ std::move(currentCells_), tableHeader_ });
                        currentCells_.clear();
                    }
                    break;
                case MD_BLOCK_FOOTNOTE_DEF:
                    flushLine();
                    if (lists_.empty() && quoteDepth_ == 0)
                    {
                        addBlankLine();
                    }
                    break;
                case MD_BLOCK_FOOTNOTE_DEF_SECTION:
                    flushLine();
                    addBlankLine();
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
                if (hasFootnoteContext_ && inFootnoteDef_)
                {
                    // 脚注定义正文不输出；但其中的脚注引用仍需登记，保证编号顺序与整篇解析一致。
                    if (type == MD_SPAN_FOOTNOTE_REF && detail != nullptr)
                    {
                        const auto* refDetail = static_cast<const MD_SPAN_FOOTNOTE_REF_DETAIL*>(detail);
                        globalFootnoteId(normalizeFootnoteLabel(
                            text::utf8ToWide(attributeToString(refDetail->label))));
                    }
                    return 0;
                }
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
                {
                    inlineStack_.push_back(InlineKind::LINK);
                    LinkContext link;
                    if (detail != nullptr)
                    {
                        const auto* linkDetail = static_cast<const MD_SPAN_A_DETAIL*>(detail);
                        link.url = text::utf8ToWide(attributeToString(linkDetail->href));
                        link.title = text::utf8ToWide(attributeToString(linkDetail->title));
                    }
                    linkStack_.push_back(std::move(link));
                    break;
                }
                case MD_SPAN_DEL:
                    inlineStack_.push_back(InlineKind::STRIKETHROUGH);
                    break;
                case MD_SPAN_FOOTNOTE_REF:
                {
                    if (detail != nullptr)
                    {
                        const auto* refDetail = static_cast<const MD_SPAN_FOOTNOTE_REF_DETAIL*>(detail);
                        unsigned int id = refDetail->id != 0 ? refDetail->id : 1;
                        if (hasFootnoteContext_)
                        {
                            // 分块模式下 md4c 的块内编号只在本块有效，改用全局标签编号。
                            id = static_cast<unsigned int>(globalFootnoteId(normalizeFootnoteLabel(
                                text::utf8ToWide(attributeToString(refDetail->label)))));
                        }
                        PreviewInlineStyle style = inlineStyle();
                        style.footnoteRef = true;
                        // md4c 的引用标签通常直接指向输入缓冲区，编号与标签不一定同长。
                        const auto& label = refDetail->label;
                        std::size_t start = std::string::npos, end = std::string::npos;
                        if (markdown_ && label.text && markdown_->size() >= 3
                            && label.text >= markdown_->data() + 2
                            && label.text < markdown_->data() + markdown_->size())
                        {
                            const auto pos = static_cast<std::size_t>(label.text - markdown_->data());
                            if (pos + label.size < markdown_->size()
                                && markdown_->compare(pos - 2, 2, "[^") == 0
                                && (*markdown_)[pos + label.size] == ']')
                            {
                                start = pos - 2;
                                end = pos + label.size + 1;
                                noteSourceRange(markdown_->data() + start, static_cast<MD_SIZE>(end - start));
                            }
                        }
                        appendText(L"[" + std::to_wstring(id) + L"]", style, start, end);
                    }
                    break;
                }
                case MD_SPAN_IMG:
                    flushLine();
                    inImage_ = true;
                    pendingImageAlt_.clear();
                    pendingImageSrc_.clear();
                    pendingImageTitle_.clear();
                    if (detail != nullptr)
                    {
                        const auto* imageDetail = static_cast<const MD_SPAN_IMG_DETAIL*>(detail);
                        pendingImageSrc_ = attributeToString(imageDetail->src);
                        pendingImageTitle_ = attributeToString(imageDetail->title);
                    }
                    break;
                case MD_SPAN_LATEXMATH:
                    if (mathDepth_ == 0)
                    {
                        mathSource_.clear();
                    }
                    ++mathDepth_;
                    inlineStack_.push_back(InlineKind::MATH);
                    break;
                case MD_SPAN_LATEXMATH_DISPLAY:
                    flushLine();
                    startLine(PreviewLineStyle::MATH_DISPLAY, {});
                    if (mathDepth_ == 0)
                    {
                        mathSource_.clear();
                    }
                    ++mathDepth_;
                    displayMath_ = true;
                    inlineStack_.push_back(InlineKind::MATH);
                    break;
                default:
                    break;
                }
                return 0;
            }

            int leaveSpan(MD_SPANTYPE type, void* detail)
            {
                (void)detail;
                if (hasFootnoteContext_ && inFootnoteDef_)
                {
                    return 0;
                }
                switch (type)
                {
                case MD_SPAN_STRONG:
                case MD_SPAN_EM:
                case MD_SPAN_CODE:
                case MD_SPAN_DEL:
                    if (!inlineStack_.empty())
                    {
                        inlineStack_.pop_back();
                    }
                    break;
                case MD_SPAN_A:
                    if (!inlineStack_.empty())
                    {
                        inlineStack_.pop_back();
                    }
                    if (!linkStack_.empty())
                    {
                        linkStack_.pop_back();
                    }
                    break;
                case MD_SPAN_IMG:
                    if (inImage_)
                    {
                        inImage_ = false;
                        // 图片作为独立块插入：当前行（若有残留）先结束。
                        flushLine();
                        const int lineIndex = static_cast<int>(document_.lines.size());
                        PreviewLine placeholder;
                        placeholder.style = PreviewLineStyle::IMAGE;
                        if (const auto* image = static_cast<const MD_SPAN_IMG_DETAIL*>(detail))
                        {
                            placeholder.sourceStart = image->source_begin;
                            placeholder.sourceEnd = image->source_end;
                        }
                        placeholder.quoteId = currentQuoteId_;
                        placeholder.quoteDepth = quoteDepth_;
                        placeholder.runs.push_back({ L" ", PreviewInlineStyle{} });
                        document_.lines.push_back(std::move(placeholder));
                        document_.images.push_back({ lineIndex, pendingImageSrc_,
                            pendingImageTitle_, pendingImageAlt_ });
                        pendingImageSrc_.clear();
                        pendingImageTitle_.clear();
                        pendingImageAlt_.clear();
                        addBlankLine();
                    }
                    break;
                case MD_SPAN_LATEXMATH:
                case MD_SPAN_LATEXMATH_DISPLAY:
                    if (mathDepth_ > 0)
                    {
                        if (!inlineStack_.empty())
                        {
                            inlineStack_.pop_back();
                        }
                        --mathDepth_;
                        if (mathDepth_ == 0)
                        {
                            const bool isDisplayMath = type == MD_SPAN_LATEXMATH_DISPLAY
                                || displayMath_;
                            const std::wstring rawLatex = text::utf8ToWide(mathSource_);
                            const std::wstring rendered = renderLatexFormula(mathSource_);
                            mathSource_.clear();
                            PreviewInlineStyle style = inlineStyle();
                            style.math = true;
                            PreviewRun mathRun;
                            mathRun.text = rendered;
                            mathRun.style = style;
                            mathRun.mathSource = rawLatex;
                            mathRun.mathDisplay = isDisplayMath;
                            while (nextMathRange_ < mathRanges_.size()
                                && mathRanges_[nextMathRange_].display != isDisplayMath)
                            {
                                ++nextMathRange_;
                            }
                            if (nextMathRange_ < mathRanges_.size())
                            {
                                const MarkdownMathRange& range = mathRanges_[nextMathRange_++];
                                mathRun.mathSourceStart = range.start;
                                mathRun.mathSourceEnd = range.end;
                                mathRun.mathContentStart = range.contentStart;
                                mathRun.mathContentEnd = range.contentEnd;
                                mathRun.mathMultiline = range.multiline;
                            }
                            if (!linkStack_.empty())
                            {
                                mathRun.linkUrl = linkStack_.back().url;
                                mathRun.linkTitle = linkStack_.back().title;
                            }
                            if (isDisplayMath)
                            {
                                ensureLine();
                                current_.runs.push_back(std::move(mathRun));
                                flushLine();
                                addBlankLine();
                                displayMath_ = false;
                            }
                            else if (!rendered.empty() || !rawLatex.empty())
                            {
                                if (inTable_ && !currentCells_.empty())
                                {
                                    currentCells_.back().runs.push_back(std::move(mathRun));
                                }
                                else
                                {
                                    ensureLine();
                                    current_.runs.push_back(std::move(mathRun));
                                }
                            }
                        }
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
                noteSourceRange(text, size);
                std::size_t textSourceStart = std::string::npos;
                std::size_t textSourceEnd = std::string::npos;
                if (markdown_ != nullptr && text >= markdown_->data()
                    && text < markdown_->data() + markdown_->size())
                {
                    textSourceStart = static_cast<std::size_t>(text - markdown_->data());
                    textSourceEnd = std::min(markdown_->size(),
                        textSourceStart + static_cast<std::size_t>(size));
                }

                if (hasFootnoteContext_ && inFootnoteDef_)
                {
                    // 分块模式下脚注定义正文不输出到当前分块（引用关系在 enterSpan 中登记）。
                    return 0;
                }
                const std::string raw(text, size);
                if (mermaidBlock_)
                {
                    if (type == MD_TEXT_CODE || type == MD_TEXT_NORMAL)
                    {
                        mermaidSource_ += raw;
                    }
                    return 0;
                }
                if (inImage_)
                {
                    switch (type)
                    {
                    case MD_TEXT_NULLCHAR:
                        return 0;
                    case MD_TEXT_HTML:
                        return 0;
                    case MD_TEXT_BR:
                    case MD_TEXT_SOFTBR:
                        pendingImageAlt_ += L' ';
                        return 0;
                    case MD_TEXT_ENTITY:
                        pendingImageAlt_ += text::utf8ToWide(decodeHtmlEntity(raw));
                        return 0;
                    default:
                        pendingImageAlt_ += text::utf8ToWide(raw);
                        return 0;
                    }
                }
                // md4c 的回调指针直接指向输入缓冲区，据此判断文本是否位于折叠块内部；
                // 折叠内容连同其中的空行一并跳过，避免折叠后与下一段之间留下大片空白。
                if (markdown_ != nullptr && text >= markdown_->data()
                    && text <= markdown_->data() + markdown_->size())
                {
                    const std::size_t offset = static_cast<std::size_t>(text - markdown_->data());
                    inCollapsedContent_ = false;
                    for (const auto& range : collapsedRanges_)
                    {
                        if (offset >= range.first && offset < range.second)
                        {
                            inCollapsedContent_ = true;
                            break;
                        }
                    }
                    if (inCollapsedContent_)
                    {
                        return 0;
                    }
                    justClosedCollapsed_ = false;
                    for (std::size_t closeOffset : collapsedCloseOffsets_)
                    {
                        if (closeOffset >= offset && closeOffset < offset + raw.size())
                        {
                            justClosedCollapsed_ = true;
                            break;
                        }
                    }
                }
                // md4c 的 NOHTML 模式可能把纯 HTML 片段按 MD_TEXT_HTML 或 MD_TEXT_NORMAL 送出；
                // 按出现顺序把 <summary> 与源码中的 <details> 偏移配对，供点击折叠使用。
                if (type == MD_TEXT_HTML || type == MD_TEXT_NORMAL)
                {
                    std::size_t search = 0;
                    while (true)
                    {
                        const std::size_t at = findAsciiTag(raw, "<summary", search);
                        if (at == std::string::npos)
                        {
                            break;
                        }
                        const std::size_t offset = nextSummaryOffset_ < summaryDetailsOffsets_.size()
                            ? summaryDetailsOffsets_[nextSummaryOffset_++] : std::string::npos;
                        pendingDetailsOffsets_.push_back(offset);
                        search = at + 8;
                    }
                }
                switch (type)
                {
                case MD_TEXT_NULLCHAR:
                    return 0;
                case MD_TEXT_HTML:
                    return 0;
                case MD_TEXT_BR:
                    if (inTable_)
                    {
                        appendTableText(L" ", inlineStyle());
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
                        appendTableText(L" ", inlineStyle());
                    }
                    else if (!inCode_)
                    {
                        if (options_.preserveLineBreaks || isBoldOnlyCurrentLine())
                        {
                            // 编辑视图保留软换行，阅读视图只对独立的粗体标题断行。
                            const PreviewLineStyle style = currentStyle_;
                            flushLine();
                            startLine(style, continuationPrefix_);
                        }
                        else
                        {
                            // 软换行由渲染时的单个空格承载，源范围映射到对应换行符，
                            // 这样前后同风格 Run 仍可合并，同时点击偏移能落到正确的源行。
                            std::size_t breakStart = std::string::npos;
                            std::size_t breakEnd = std::string::npos;
                            for (auto it = current_.runs.rbegin();
                                it != current_.runs.rend(); ++it)
                            {
                                if (it->sourceEnd != std::string::npos)
                                {
                                    const std::size_t at = it->sourceEnd;
                                    if (markdown_ != nullptr && at < markdown_->size())
                                    {
                                        const std::string& source = *markdown_;
                                        std::size_t probe = at;
                                        if (source[probe] == '\r'
                                            && probe + 1 < source.size()
                                            && source[probe + 1] == '\n')
                                        {
                                            probe += 2;
                                        }
                                        else if (source[probe] == '\r' || source[probe] == '\n')
                                        {
                                            ++probe;
                                        }
                                        // 续行可能带引用前缀 / 列表缩进：把前缀一并计入软换行的
                                        // 源范围，使前后正文的 Run 源范围保持连续并可合并。
                                        while (probe < source.size())
                                        {
                                            std::size_t scan = probe;
                                            while (scan < source.size()
                                                && (source[scan] == ' ' || source[scan] == '\t'))
                                            {
                                                ++scan;
                                            }
                                            if (scan < source.size() && source[scan] == '>')
                                            {
                                                ++scan;
                                                if (scan < source.size()
                                                    && (source[scan] == ' ' || source[scan] == '\t'))
                                                {
                                                    ++scan;
                                                }
                                                probe = scan;
                                                continue;
                                            }
                                            probe = scan;
                                            break;
                                        }
                                        breakStart = at;
                                        breakEnd = probe;
                                    }
                                    break;
                                }
                            }
                            appendText(L" ", inlineStyle(), breakStart, breakEnd);
                        }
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
                        appendText(text::utf8ToWide(raw), style, textSourceStart, textSourceEnd);
                    }
                    return 0;
                case MD_TEXT_ENTITY:
                    appendNormalText(text::utf8ToWide(decodeHtmlEntity(raw)),
                        textSourceStart, textSourceEnd);
                    return 0;
                case MD_TEXT_LATEXMATH:
                    if (mathDepth_ > 0)
                    {
                        mathSource_ += raw;
                        return 0;
                    }
                    appendNormalText(text::utf8ToWide(raw), textSourceStart, textSourceEnd);
                    return 0;
                case MD_TEXT_NORMAL:
                default:
                    appendNormalText(text::utf8ToWide(raw), textSourceStart, textSourceEnd);
                    return 0;
                }
            }

        private:
            /** @brief 记录指向输入缓冲区的文本范围：当前行直接累计，代码行先寄存到换行输出时。 */
            void noteSourceRange(const MD_CHAR* text, MD_SIZE size)
            {
                if (markdown_ == nullptr || text == nullptr || size == 0)
                {
                    return;
                }
                const MD_CHAR* begin = markdown_->data();
                if (text < begin || text >= begin + markdown_->size())
                {
                    return;
                }
                const std::size_t start = static_cast<std::size_t>(text - begin);
                const std::size_t end = std::min(markdown_->size(), start + static_cast<std::size_t>(size));
                if (hasCurrent_)
                {
                    if (current_.sourceStart == std::string::npos || start < current_.sourceStart)
                    {
                        current_.sourceStart = start;
                    }
                    if (current_.sourceEnd == std::string::npos || end > current_.sourceEnd)
                    {
                        current_.sourceEnd = end;
                    }
                }
                else if (inCode_ || (!inTable_ && !mermaidBlock_))
                {
                    // 紧凑列表项 / 懒建立行：文本先于 startLine 到达，暂存为待建行的源范围。
                    if (pendingSourceStart_ == std::string::npos || start < pendingSourceStart_)
                    {
                        pendingSourceStart_ = start;
                    }
                    if (pendingSourceEnd_ == std::string::npos || end > pendingSourceEnd_)
                    {
                        pendingSourceEnd_ = end;
                    }
                }
            }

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
                // 一级引用与嵌套引用共用同一主题样式（背景带与左侧引用线由界面统一绘制）；
                // 6 个空格作为引用块内的左侧内边距（与界面 14 DIP 外留白配合，使文字左右留白对称），
                // 每深入一层增加 5 个空格缩进，为嵌套引用自身的左侧引用线留出位置。
                return spaces(quoteDepth_ <= 1
                    ? 6 : 6 + static_cast<std::size_t>(quoteDepth_ - 1) * 5);
            }

            std::wstring listTextIndent() const
            {
                if (lists_.empty())
                {
                    return {};
                }
                // 每层缩进 2 个全角空格（等同 2 个中文字符宽度），续行再多 1 个以对齐标记后的正文。
                return wideSpaces((lists_.size() - 1) * 2 + 1);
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
                // 每层缩进 2 个全角空格（等同 2 个中文字符宽度）。
                std::wstring prefix = wideSpaces((lists_.size() - 1) * 2);
                if (list.ordered)
                {
                    prefix += std::to_wstring(list.nextNumber++);
                    prefix += L". ";
                }
                else
                {
                    static constexpr const wchar_t* markers[] = {
                        L"\u2022 ", L"\u25E6 ", L"\u25AA "
                    };
                    prefix += markers[(lists_.size() - 1) % 3];
                }

                if (detail != nullptr)
                {
                    const auto* itemDetail = static_cast<const MD_BLOCK_LI_DETAIL*>(detail);
                    if (itemDetail->is_task != 0)
                    {
                        pendingTaskCheckbox_ = true;
                        pendingTaskChecked_ = itemDetail->task_mark == 'x' || itemDetail->task_mark == 'X';
                        pendingTaskOffset_ = static_cast<std::size_t>(itemDetail->task_mark_offset);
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
                    case InlineKind::MATH:
                        style.math = true;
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
                current_.blockId = currentBlockId_;
                current_.quoteId = currentQuoteId_;
                current_.quoteDepth = quoteDepth_;
                // 代码块文本在 onText 阶段缓冲、换行时才 emitCodeLine：把先前记录的行源范围移交到新行。
                current_.sourceStart = pendingSourceStart_;
                current_.sourceEnd = pendingSourceEnd_;
                pendingSourceStart_ = std::string::npos;
                pendingSourceEnd_ = std::string::npos;
                currentStyle_ = style;
                hasCurrent_ = true;

                if (quoteDepth_ > 0)
                {
                    appendRun(quotePrefix(), markerStyle());
                }
                // 任务项以复选框代替列表圆点/编号，仅保留层级缩进。
                const std::wstring linePrefix = pendingTaskCheckbox_ ? listTextIndent() : prefix;
                if (!linePrefix.empty())
                {
                    appendRun(linePrefix, markerStyle());
                }
                if (pendingTaskCheckbox_)
                {
                    PreviewInlineStyle checkStyle;
                    checkStyle.taskCheckbox = true;
                    checkStyle.taskChecked = pendingTaskChecked_;
                    // 复选框由界面按固定尺寸矢量叠绘，占位符统一为六个空格（16px 方框 + 与正文的清晰间隔），
                    // 避免勾选前后因 ☑/☐ 字体回退度量不同导致整行字号或行高变大。
                    appendRun(spaces(6), checkStyle);
                    current_.taskMarkerOffset = pendingTaskOffset_;
                    pendingTaskCheckbox_ = false;
                    pendingTaskChecked_ = false;
                    pendingTaskOffset_ = std::string::npos;
                }
            }

            void flushLine()
            {
                if (!hasCurrent_)
                {
                    return;
                }

                if (current_.style != PreviewLineStyle::CODE)
                {
                    ApplyInlineExtensions(current_.runs, markdown_);
                    const std::size_t detailsOffset = pendingDetailsOffsets_.empty()
                        ? std::string::npos : pendingDetailsOffsets_.front();
                    const bool collapsed = detailsOffset != std::string::npos
                        && collapsedSet_.count(detailsOffset) > 0;
                    const bool summaryFound = ApplyDetailsTags(current_, collapsed);
                    if (summaryFound)
                    {
                        current_.detailsOffset = detailsOffset;
                        if (collapsed)
                        {
                            // 折叠标题后紧随的空行一并抑制，避免标题与下一段之间出现多余空行。
                            justClosedCollapsed_ = true;
                        }
                        if (!pendingDetailsOffsets_.empty())
                        {
                            pendingDetailsOffsets_.pop_front();
                        }
                    }
                }
                trimCurrentLine();
                bool checkedTaskLine = false;
                for (const PreviewRun& run : current_.runs)
                {
                    if (run.style.taskCheckbox && run.style.taskChecked)
                    {
                        checkedTaskLine = true;
                        break;
                    }
                }
                if (checkedTaskLine)
                {
                    // 已完成任务的正文统一加删除线，复选框与列表缩进标记本身保持不变。
                    for (PreviewRun& run : current_.runs)
                    {
                        if (!run.style.taskCheckbox && !run.style.marker)
                        {
                            run.style.strikethrough = true;
                        }
                    }
                }
                bool collapsedMarkerOnly = inCollapsedContent_;
                if (collapsedMarkerOnly)
                {
                    for (const PreviewRun& run : current_.runs)
                    {
                        if (!run.style.marker
                            && run.text.find_first_not_of(L" \t\u3000") != std::wstring::npos)
                        {
                            collapsedMarkerOnly = false;
                            break;
                        }
                    }
                }
                if (!collapsedMarkerOnly
                    && (!current_.runs.empty() || current_.style == PreviewLineStyle::CODE))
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
                    if (end + 1 < last.text.size())
                    {
                        RunSourceMap sourceMap{ markdown_ };
                        last.sourceEnd = sourceMap.at(last, end + 1);
                        last.text.resize(end + 1);
                    }
                    break;
                }
            }

            void addBlankLine()
            {
                flushLine();
                if (inCollapsedContent_)
                {
                    return;
                }
                if (justClosedCollapsed_)
                {
                    // 折叠块结束后不再补空行，标题与下一段仅隔一行行距；
                    // 标志在下次文本回调时自动清除。
                    return;
                }
                if (document_.lines.empty() && !allowLeadingBlank_)
                {
                    return;
                }
                if (document_.lines.empty()
                    || document_.lines.back().style != PreviewLineStyle::BLANK)
                {
                    PreviewLine blank;
                    blank.style = PreviewLineStyle::BLANK;
                    blank.quoteId = currentQuoteId_;
                    blank.quoteDepth = quoteDepth_;
                    document_.lines.push_back(std::move(blank));
                }
            }

            void appendRun(std::wstring text, const PreviewInlineStyle& style,
                const std::wstring& linkUrl = {}, const std::wstring& linkTitle = {},
                std::size_t sourceStart = std::string::npos,
                std::size_t sourceEnd = std::string::npos)
            {
                if (text.empty())
                {
                    return;
                }
                PreviewRun candidate;
                candidate.text = std::move(text);
                candidate.style = style;
                candidate.linkUrl = linkUrl;
                candidate.linkTitle = linkTitle;
                candidate.sourceStart = sourceStart;
                candidate.sourceEnd = sourceEnd;
                if (!current_.runs.empty() && CanMergePreviewRun(current_.runs.back(), candidate))
                {
                    current_.runs.back().text += candidate.text;
                    MergePreviewRunSource(current_.runs.back(), candidate);
                }
                else
                {
                    current_.runs.push_back(std::move(candidate));
                }
            }

            /** @brief 当前行除前缀与空白外是否只含粗体文本（用作独立标题行）。 */
            bool isBoldOnlyCurrentLine() const
            {
                if (!hasCurrent_ || current_.runs.empty())
                {
                    return false;
                }
                bool hasContent = false;
                for (const PreviewRun& run : current_.runs)
                {
                    if (run.style.marker
                        || run.text.find_first_not_of(L" \t\u3000") == std::wstring::npos)
                    {
                        continue;
                    }
                    if (!run.style.strong)
                    {
                        return false;
                    }
                    hasContent = true;
                }
                return hasContent;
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

            void appendText(std::wstring text, const PreviewInlineStyle& style,
                std::size_t sourceStart = std::string::npos,
                std::size_t sourceEnd = std::string::npos)
            {
                if (inTable_)
                {
                    appendTableText(std::move(text), style);
                    return;
                }
                ensureLine();
                if (!linkStack_.empty())
                {
                    appendRun(std::move(text), style, linkStack_.back().url,
                        linkStack_.back().title, sourceStart, sourceEnd);
                }
                else
                {
                    appendRun(std::move(text), style, {}, {}, sourceStart, sourceEnd);
                }
            }

            void appendNormalText(std::wstring text,
                std::size_t sourceStart = std::string::npos,
                std::size_t sourceEnd = std::string::npos)
            {
                appendText(std::move(text), inlineStyle(), sourceStart, sourceEnd);
            }

            void appendTableText(std::wstring text, const PreviewInlineStyle& style)
            {
                if (!inTable_ || currentCells_.empty() || text.empty())
                {
                    return;
                }
                std::vector<PreviewRun>& runs = currentCells_.back().runs;
                PreviewRun candidate;
                candidate.text = std::move(text);
                candidate.style = style;
                if (!linkStack_.empty())
                {
                    candidate.linkUrl = linkStack_.back().url;
                    candidate.linkTitle = linkStack_.back().title;
                }
                if (!runs.empty() && CanMergePreviewRun(runs.back(), candidate))
                {
                    runs.back().text += candidate.text;
                }
                else
                {
                    runs.push_back(std::move(candidate));
                }
            }

            void appendCodeBlock(const std::string& raw)
            {
                // md4c 会把缩进、行内容与换行符拆成多次 MD_TEXT_CODE 回调：
                // 先累积当前行，遇到换行再整行高亮输出，避免把单独的 "\n" 变成空行。
                for (const char ch : raw)
                {
                    if (ch == '\n')
                    {
                        emitCodeLine(codePending_);
                        codePending_.clear();
                    }
                    else if (ch != '\r')
                    {
                        codePending_.push_back(ch);
                    }
                }
            }

            void emitCodeLine(const std::string& rawLine)
            {
                const std::wstring wide = text::utf8ToWide(rawLine);
                startLine(PreviewLineStyle::CODE, {});
                PreviewInlineStyle codeStyle;
                codeStyle.code = true;
                appendRun(L"  ", codeStyle);
                for (const CodeToken& token : highlightCodeLine(wide, codeFamily_,
                    codeInBlockComment_))
                {
                    PreviewInlineStyle tokenStyle;
                    tokenStyle.code = true;
                    switch (token.kind)
                    {
                    case CodeTokenKind::KEYWORD:
                        tokenStyle.codeKeyword = true;
                        break;
                    case CodeTokenKind::STRING:
                        tokenStyle.codeString = true;
                        break;
                    case CodeTokenKind::COMMENT:
                        tokenStyle.codeComment = true;
                        break;
                    case CodeTokenKind::NUMBER:
                        tokenStyle.codeNumber = true;
                        break;
                    case CodeTokenKind::PROPERTY:
                        tokenStyle.codeProperty = true;
                        break;
                    case CodeTokenKind::NORMAL:
                    default:
                        break;
                    }
                    appendRun(token.text, tokenStyle);
                }
                flushLine();
            }

            /** @brief 把收集到的表格单元格按显示宽度渲染为带横纵分割线的网格。 */
            /** @brief 剥离单元格末尾的隐形合并标记，换算跨行/跨列数。 */
            void finalizeTableCell(TableCell& cell)
            {
                ApplyInlineExtensions(cell.runs, nullptr);
                int horizontal = 0;
                int vertical = 0;
                bool stopped = false;
                for (auto it = cell.runs.rbegin(); it != cell.runs.rend() && !stopped; ++it)
                {
                    for (auto ch = it->text.rbegin(); ch != it->text.rend(); ++ch)
                    {
                        if (*ch == L'\u2063')
                        {
                            ++horizontal;
                        }
                        else if (*ch == L'\u2062')
                        {
                            ++vertical;
                        }
                        else
                        {
                            stopped = true;
                            break;
                        }
                    }
                }

                int remaining = horizontal + vertical;
                for (auto it = cell.runs.rbegin(); it != cell.runs.rend() && remaining > 0; ++it)
                {
                    while (!it->text.empty() && remaining > 0)
                    {
                        const wchar_t ch = it->text.back();
                        if (ch == L'\u2063' || ch == L'\u2062')
                        {
                            it->text.pop_back();
                            --remaining;
                        }
                        else
                        {
                            break;
                        }
                    }
                    if (!it->text.empty())
                    {
                        break;
                    }
                }
                cell.hspan = 1 + horizontal;
                cell.vspan = 1 + vertical;
            }

            /** @brief 把收集到的表格单元格渲染为文本行，并输出矢量网格描述。 */
            void renderTableGrid()
            {
                if (tableRows_.empty())
                {
                    return;
                }

                const int rowCount = static_cast<int>(tableRows_.size());
                int columns = 0;
                for (const TableRow& row : tableRows_)
                {
                    // 源表格每行列数即网格列数（合并单元格的占位单元格同样计入）
                    columns = std::max(columns, static_cast<int>(row.cells.size()));
                }
                if (columns == 0)
                {
                    tableRows_.clear();
                    return;
                }

                struct Anchor
                {
                    int row = 0;
                    int column = 0;
                    int hspan = 1;
                    int vspan = 1;
                    const TableCell* cell = nullptr;
                };

                std::vector<Anchor> anchors;
                std::vector<std::vector<int>> owner(static_cast<std::size_t>(rowCount),
                    std::vector<int>(static_cast<std::size_t>(columns), -1));

                for (int r = 0; r < rowCount; ++r)
                {
                    const TableRow& row = tableRows_[static_cast<std::size_t>(r)];
                    std::size_t cellIndex = 0;
                    int column = 0;
                    while (column < columns)
                    {
                        if (owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(column)] >= 0)
                        {
                            // 被上方纵向合并覆盖的占位单元格
                            if (cellIndex < row.cells.size())
                            {
                                ++cellIndex;
                            }
                            ++column;
                            continue;
                        }

                        Anchor anchor;
                        anchor.row = r;
                        anchor.column = column;
                        if (cellIndex < row.cells.size())
                        {
                            anchor.cell = &row.cells[cellIndex];
                            anchor.hspan = std::clamp(anchor.cell->hspan, 1, columns - column);
                            anchor.vspan = std::clamp(anchor.cell->vspan, 1, rowCount - r);
                            cellIndex += static_cast<std::size_t>(anchor.hspan);
                        }

                        const int id = static_cast<int>(anchors.size());
                        anchors.push_back(anchor);
                        for (int rr = r; rr < r + anchor.vspan; ++rr)
                        {
                            for (int cc = column; cc < column + anchor.hspan; ++cc)
                            {
                                owner[static_cast<std::size_t>(rr)][static_cast<std::size_t>(cc)] = id;
                            }
                        }
                        column += anchor.hspan;
                    }
                }

                // 列宽以 1/5 格为单位，最小 3 格，保证空格子也有可见宽度
                std::vector<int> widths(static_cast<std::size_t>(columns), 3 * kTableCellUnits);
                auto contentWidth = [](const TableCell* cell)
                {
                    int width = 0;
                    if (cell != nullptr)
                    {
                        for (const PreviewRun& run : cell->runs)
                        {
                            // displayWidth 已以 1/kTableCellUnits 格为单位返回
                            width += static_cast<int>(displayWidth(run.text));
                        }
                    }
                    return width;
                };

                for (const Anchor& anchor : anchors)
                {
                    if (anchor.hspan == 1)
                    {
                        widths[static_cast<std::size_t>(anchor.column)] = std::max(
                            widths[static_cast<std::size_t>(anchor.column)],
                            contentWidth(anchor.cell));
                    }
                }

                // 合并单元格横跨的列宽之和：相邻列之间无分隔字符，直接累加即可
                auto spanWidth = [&widths](int column, int hspan)
                {
                    int total = 0;
                    for (int k = column; k < column + hspan; ++k)
                    {
                        // 每个单元格左右各保留 2 格内边距
                        total += widths[static_cast<std::size_t>(k)] + 2 * kTableCellPad;
                    }
                    return total;
                };

                for (int pass = 0; pass < 6; ++pass)
                {
                    bool changed = false;
                    for (const Anchor& anchor : anchors)
                    {
                        if (anchor.hspan <= 1)
                        {
                            continue;
                        }
                        const int needed = contentWidth(anchor.cell);
                        // 可用内容宽度 = 合并单元格宽度扣除左右各 2 格的内边距
                        const int available = spanWidth(anchor.column, anchor.hspan)
                            - 2 * kTableCellPad;
                        if (needed <= available)
                        {
                            continue;
                        }
                        const int deficit = needed - available;
                        const int share = deficit / anchor.hspan;
                        for (int k = 0; k < anchor.hspan; ++k)
                        {
                            widths[static_cast<std::size_t>(anchor.column + k)] += share;
                        }
                        widths[static_cast<std::size_t>(anchor.column + anchor.hspan - 1)] +=
                            deficit - share * anchor.hspan;
                        changed = true;
                    }
                    if (!changed)
                    {
                        break;
                    }
                }

                // 归一化列宽：把每列补成整格（kTableCellUnits 的倍数）后再补内边距，
                // 保证同一列在任意行都占用完全相同的格数，避免小数残差逐列累积导致错位。
                for (int c = 0; c < columns; ++c)
                {
                    const int cellUnits = widths[static_cast<std::size_t>(c)] + 2 * kTableCellPad;
                    const int rounded = ((cellUnits + kTableCellUnits - 1) / kTableCellUnits)
                        * kTableCellUnits;
                    widths[static_cast<std::size_t>(c)] = rounded - 2 * kTableCellPad;
                }

                // 列边界（等宽单元的兜底估算）：单元格 = "  " + 内容 + "  "
                const int prefixChars = quoteDepth_ > 0 ? static_cast<int>(quotePrefix().size()) : 0;
                std::vector<int> columnCells(static_cast<std::size_t>(columns) + 1, 0);
                for (int c = 0; c < columns; ++c)
                {
                    columnCells[static_cast<std::size_t>(c) + 1] = columnCells[static_cast<std::size_t>(c)]
                        + (widths[static_cast<std::size_t>(c)] + 2 * kTableCellPad) / kTableCellUnits;
                }

                // 边框可见性：合并单元格内部不画线，其余位置保证线段连续贯通。
                std::vector<unsigned char> horizontal(
                    static_cast<std::size_t>(rowCount + 1) * static_cast<std::size_t>(columns), 1);
                for (int r = 1; r < rowCount; ++r)
                {
                    for (int c = 0; c < columns; ++c)
                    {
                        horizontal[static_cast<std::size_t>(r) * columns + c] =
                            owner[static_cast<std::size_t>(r - 1)][static_cast<std::size_t>(c)]
                                != owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] ? 1 : 0;
                    }
                }
                std::vector<unsigned char> vertical(static_cast<std::size_t>(rowCount)
                    * static_cast<std::size_t>(columns + 1), 1);
                for (int r = 0; r < rowCount; ++r)
                {
                    for (int j = 1; j < columns; ++j)
                    {
                        vertical[static_cast<std::size_t>(r) * (columns + 1) + j] =
                            owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(j - 1)]
                                != owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(j)] ? 1 : 0;
                    }
                }

                const int firstLine = static_cast<int>(document_.lines.size());
                int headerRows = 0;
                while (headerRows < rowCount && tableRows_[static_cast<std::size_t>(headerRows)].header)
                {
                    ++headerRows;
                }

                // 逐行记录每列边界的字符索引：各行按格数用空格补齐，字符数却各不相同，
                // 界面必须按本行的索引定位线条，单元格内容才不会串到相邻列。
                std::vector<int> rowCellChars;
                rowCellChars.reserve(static_cast<std::size_t>(rowCount)
                    * static_cast<std::size_t>(columns + 1));

                auto appendRow = [&](int r)
                {
                    const TableRow& row = tableRows_[static_cast<std::size_t>(r)];
                    PreviewLine line;
                    line.style = row.header ? PreviewLineStyle::TABLE_HEADER : PreviewLineStyle::TABLE;
                    line.quoteId = currentQuoteId_;
                    line.quoteDepth = quoteDepth_;
                    if (quoteDepth_ > 0)
                    {
                        line.runs.push_back({ quotePrefix(), markerStyle() });
                    }

                    const PreviewInlineStyle padStyle;
                    int charCursor = 0;
                    rowCellChars.push_back(charCursor);

                    for (int column = 0; column < columns;)
                    {
                        const int id = owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(column)];
                        int hspan = 1;
                        if (id < 0)
                        {
                            // 被纵向合并覆盖的占位单元格：只补空格
                            const int emptyCells = widths[static_cast<std::size_t>(column)]
                                / kTableCellUnits;
                            line.runs.push_back({ spaces(2), padStyle });
                            line.runs.push_back({ spaces(static_cast<std::size_t>(emptyCells)),
                                padStyle });
                            line.runs.push_back({ spaces(2), padStyle });
                            charCursor += emptyCells + 4;
                            ++column;
                        }
                        else
                        {
                            const Anchor& anchor = anchors[static_cast<std::size_t>(id)];
                            hspan = anchor.hspan;
                            const int interior = spanWidth(column, hspan) - 2 * kTableCellPad;
                            if (anchor.row != r)
                            {
                                // 纵向合并的延续行：内容区留白
                                const int blank = (interior + 2 * kTableCellPad) / kTableCellUnits;
                                line.runs.push_back({ spaces(static_cast<std::size_t>(blank)),
                                    padStyle });
                                charCursor += blank;
                            }
                            else
                            {
                                std::vector<PreviewRun> content;
                                int used = 0;
                                int contentChars = 0;
                                if (anchor.cell != nullptr)
                                {
                                    for (const PreviewRun& run : anchor.cell->runs)
                                    {
                                        if (run.text.empty())
                                        {
                                            continue;
                                        }
                                        used += static_cast<int>(displayWidth(run.text));
                                        contentChars += static_cast<int>(run.text.size());
                                        content.push_back(run);
                                    }
                                }

                                // 默认左对齐（与标准 Markdown 一致）：同一列各行文字起点严格一致
                                const int padCells = std::max(0, interior - used) / kTableCellUnits;
                                const MD_ALIGN align = anchor.cell != nullptr
                                    ? anchor.cell->align
                                    : MD_ALIGN_DEFAULT;
                                int leftPad = 0;
                                int rightPad = padCells;
                                if (align == MD_ALIGN_CENTER)
                                {
                                    leftPad = padCells / 2;
                                    rightPad = padCells - leftPad;
                                }
                                else if (align == MD_ALIGN_RIGHT)
                                {
                                    leftPad = padCells;
                                    rightPad = 0;
                                }

                                line.runs.push_back({ spaces(2), padStyle });
                                if (leftPad > 0)
                                {
                                    line.runs.push_back({ spaces(static_cast<std::size_t>(leftPad)),
                                        padStyle });
                                }
                                for (PreviewRun& run : content)
                                {
                                    line.runs.push_back(std::move(run));
                                }
                                if (rightPad > 0)
                                {
                                    line.runs.push_back({ spaces(static_cast<std::size_t>(rightPad)),
                                        padStyle });
                                }
                                line.runs.push_back({ spaces(2), padStyle });
                                charCursor += 2 + leftPad + contentChars + rightPad + 2;
                            }
                            column += hspan;
                        }

                        for (int k = 0; k < hspan; ++k)
                        {
                            rowCellChars.push_back(charCursor);
                        }
                    }

                    document_.lines.push_back(std::move(line));
                };

                for (int r = 0; r < rowCount; ++r)
                {
                    appendRow(r);
                }

                PreviewTableGrid grid;
                grid.firstLine = firstLine;
                grid.rowCount = rowCount;
                grid.headerRows = headerRows;
                grid.columnCount = columns;
                grid.prefixChars = prefixChars;
                grid.columnCells = std::move(columnCells);
                grid.rowCellChars = std::move(rowCellChars);
                grid.horizontal = std::move(horizontal);
                grid.vertical = std::move(vertical);

                // 结构化单元格：界面据此按 forest 主题重绘表格，并计算追加按钮位置。
                grid.cells.assign(static_cast<std::size_t>(rowCount)
                    * static_cast<std::size_t>(columns), PreviewTableCell{});
                for (int r = 0; r < rowCount; ++r)
                {
                    for (int c = 0; c < columns; ++c)
                    {
                        PreviewTableCell& cell = grid.cells[static_cast<std::size_t>(r)
                            * static_cast<std::size_t>(columns) + static_cast<std::size_t>(c)];
                        const int id = owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)];
                        if (id < 0)
                        {
                            cell.covered = true;
                            continue;
                        }
                        const Anchor& anchor = anchors[static_cast<std::size_t>(id)];
                        cell.alignment = previewAlignment(anchor.cell != nullptr
                            ? anchor.cell->align
                            : MD_ALIGN_DEFAULT);
                        cell.hspan = anchor.hspan;
                        cell.vspan = anchor.vspan;
                        cell.covered = anchor.row != r || anchor.column != c;
                        if (!cell.covered && anchor.cell != nullptr)
                        {
                            cell.runs = anchor.cell->runs;
                        }
                    }
                }
                document_.tables.push_back(std::move(grid));

                tableRows_.clear();
                tableHeader_ = false;
            }

            PreviewDocument document_;
            PreviewLine current_;
            PreviewLineStyle currentStyle_ = PreviewLineStyle::PARAGRAPH;
            MarkdownRenderOptions options_;
            bool hasCurrent_ = false;
            /** @brief 代码块中尚未换行输出的源文本范围。 */
            std::size_t pendingSourceStart_ = std::string::npos;
            std::size_t pendingSourceEnd_ = std::string::npos;
            bool allowLeadingBlank_ = false;
            bool inCode_ = false;
            bool inTable_ = false;
            bool tableHeader_ = false;
            bool pendingTaskCheckbox_ = false;
            bool pendingTaskChecked_ = false;
            std::size_t pendingTaskOffset_ = std::string::npos;
            std::string codeLanguage_;
            std::string codePending_;
            CodeFamily codeFamily_ = CodeFamily::NONE;
            bool codeInBlockComment_ = false;
            int nextBlockId_ = 1;
            int currentBlockId_ = -1;
            int nextQuoteId_ = 1;
            int currentQuoteId_ = -1;
            int quoteDepth_ = 0;
            std::vector<std::size_t> summaryDetailsOffsets_;
            std::size_t nextSummaryOffset_ = 0;
            std::unordered_set<std::size_t> collapsedSet_;
            std::vector<std::pair<std::size_t, std::size_t>> collapsedRanges_;
            std::unordered_set<std::size_t> collapsedCloseOffsets_;
            std::deque<std::size_t> pendingDetailsOffsets_;
            const std::string* markdown_ = nullptr;
            bool inCollapsedContent_ = false;
            bool justClosedCollapsed_ = false;
            int mathDepth_ = 0;
            bool displayMath_ = false;
            std::string mathSource_;
            std::vector<MarkdownMathRange> mathRanges_;
            std::size_t nextMathRange_ = 0;
            std::vector<MarkdownMermaidRange> mermaidRanges_;
            std::size_t nextMermaidRange_ = 0;
            bool inImage_ = false;
            std::string pendingImageSrc_;
            std::string pendingImageTitle_;
            std::wstring pendingImageAlt_;
            bool mermaidBlock_ = false;
            std::string mermaidSource_;
            std::wstring pendingListPrefix_;
            std::wstring continuationPrefix_;
            std::vector<TableCell> currentCells_;
            std::vector<TableRow> tableRows_;
            std::vector<ListContext> lists_;
            std::vector<InlineKind> inlineStack_;
            std::vector<LinkContext> linkStack_;
            bool hasFootnoteContext_ = false;
            FootnoteContext footnoteContext_;
            bool inFootnoteDef_ = false;
            std::string footnoteRefsBuffer_;
        };
    }

    namespace
    {
        /** @brief 识别仅含列表标记且正文为空的源行，供预览补出可继续输入的空列表项。 */
        struct EmptyListLineInfo
        {
            bool valid = false;
            std::size_t indentLen = 0;
            std::size_t markerEnd = 0;
            std::wstring markerText;
        };

        EmptyListLineInfo detectEmptyListLine(std::string_view line)
        {
            EmptyListLineInfo info;
            std::size_t index = 0;
            while (index < line.size() && (line[index] == ' ' || line[index] == '\t'))
            {
                ++index;
            }
            info.indentLen = index;
            if (index >= line.size())
            {
                return info;
            }
            std::size_t at = index;
            if (line[at] == '-' || line[at] == '*' || line[at] == '+')
            {
                if (at + 1 >= line.size()
                    || (line[at + 1] != ' ' && line[at + 1] != '\t'))
                {
                    return info;
                }
                ++at;
                while (at < line.size() && (line[at] == ' ' || line[at] == '\t'))
                {
                    ++at;
                }
                if (at + 2 < line.size() && line[at] == '['
                    && (line[at + 1] == ' ' || line[at + 1] == 'x' || line[at + 1] == 'X')
                    && line[at + 2] == ']')
                {
                    at += 3;
                    while (at < line.size() && (line[at] == ' ' || line[at] == '\t'))
                    {
                        ++at;
                    }
                    info.markerText = L"\u2610 ";
                }
                else
                {
                    info.markerText = L"\u2022 ";
                }
            }
            else if (std::isdigit(static_cast<unsigned char>(line[at])))
            {
                while (at < line.size()
                    && std::isdigit(static_cast<unsigned char>(line[at])) && at - index < 9)
                {
                    ++at;
                }
                if (at >= line.size() || (line[at] != '.' && line[at] != ')'))
                {
                    return info;
                }
                ++at;
                if (at < line.size() && line[at] != ' ' && line[at] != '\t')
                {
                    return info;
                }
                while (at < line.size() && (line[at] == ' ' || line[at] == '\t'))
                {
                    ++at;
                }
                info.markerText = text::utf8ToWide(std::string(line.substr(index, at - index)));
            }
            else
            {
                return info;
            }
            for (std::size_t i = at; i < line.size(); ++i)
            {
                if (line[i] != ' ' && line[i] != '\t')
                {
                    return info;
                }
            }
            info.valid = true;
            info.markerEnd = at;
            return info;
        }

        // md4c 不为段落间的空行发出回调，也不为仅有列表标记的空项生成行。
        // 按真实行首恢复空行与空列表项，并复用相邻的排版间隔。
        // 用零长度源码范围标记可编辑的空段落，区别于解析器生成的装饰性 BLANK。
        void restoreEditableLines(PreviewDocument& doc, const std::string& source, bool lastChunk)
        {
            std::vector<PreviewLine> lines;
            lines.reserve(doc.lines.size());
            std::vector<int> indices(doc.lines.size());
            std::size_t scanned = 0;
            auto restoreBefore = [&](std::size_t end, bool includeEnd)
            {
                if (end < scanned || end > source.size()) return;
                std::vector<std::pair<std::size_t, PreviewLine>> entries;
                if (includeEnd)
                {
                    PreviewLine blank;
                    blank.sourceStart = blank.sourceEnd = end;
                    entries.push_back({ end, std::move(blank) });
                }
                while (end > scanned && source[end - 1] == '\n')
                {
                    const std::size_t lineEnd = end - 1;
                    const std::size_t contentEnd = lineEnd > 0 && source[lineEnd - 1] == '\r'
                        ? lineEnd - 1 : lineEnd;
                    std::size_t lineStart = contentEnd;
                    while (lineStart > scanned && source[lineStart - 1] != '\n')
                    {
                        --lineStart;
                    }
                    const std::string_view view(source.data() + lineStart,
                        contentEnd - lineStart);
                    const EmptyListLineInfo listInfo = detectEmptyListLine(view);
                    if (listInfo.valid)
                    {
                        PreviewLine item;
                        item.style = PreviewLineStyle::LIST_ITEM;
                        item.sourceStart = lineStart;
                        item.sourceEnd = contentEnd;
                        const std::size_t markerStart = lineStart + listInfo.indentLen;
                        if (listInfo.indentLen > 0)
                        {
                            PreviewRun indentRun;
                            indentRun.text = text::utf8ToWide(
                                std::string(view.substr(0, listInfo.indentLen)));
                            indentRun.sourceStart = lineStart;
                            indentRun.sourceEnd = markerStart;
                            item.runs.push_back(std::move(indentRun));
                        }
                        PreviewRun markerRun;
                        markerRun.text = listInfo.markerText;
                        markerRun.style.marker = true;
                        markerRun.sourceStart = markerStart;
                        markerRun.sourceEnd = lineStart + listInfo.markerEnd;
                        item.runs.push_back(std::move(markerRun));
                        entries.push_back({ lineStart, std::move(item) });
                        end = lineStart;
                        continue;
                    }
                    if (isMarkdownMarkerOnlyLine(view))
                    {
                        // 仅含标记符号的行（空引用 / 空标题 / 无空格列表符号等）：
                        // 保留为可编辑占位行，避免被解析器省略后点击定位到别的行。
                        PreviewLine marker;
                        marker.sourceStart = lineStart;
                        marker.sourceEnd = contentEnd;
                        entries.push_back({ lineStart, std::move(marker) });
                        end = lineStart;
                        continue;
                    }
                    if (view.find_first_not_of(" \t") != std::string_view::npos)
                    {
                        break;
                    }
                    std::size_t blankStart = contentEnd;
                    while (blankStart > lineStart
                        && (source[blankStart - 1] == ' ' || source[blankStart - 1] == '\t'))
                    {
                        --blankStart;
                    }
                    if (blankStart && source[blankStart - 1] != '\n')
                    {
                        break;
                    }
                    PreviewLine blank;
                    blank.sourceStart = blank.sourceEnd = blankStart;
                    entries.push_back({ blankStart, std::move(blank) });
                    end = blankStart;
                }
                if (entries.empty()) return;
                std::sort(entries.begin(), entries.end(),
                    [](const auto& left, const auto& right) { return left.first < right.first; });
                if (!lines.empty() && lines.back().style == PreviewLineStyle::BLANK
                    && lines.back().runs.empty())
                {
                    lines.pop_back();
                }
                for (auto& [offset, restored] : entries)
                {
                    (void)offset;
                    lines.push_back(std::move(restored));
                }
            };

            for (std::size_t i = 0; i < doc.lines.size(); ++i)
            {
                auto& line = doc.lines[i];
                if (line.sourceStart != std::string::npos && line.sourceStart < source.size()
                    && line.sourceStart >= scanned)
                {
                    const auto prev = line.sourceStart ? source.rfind('\n', line.sourceStart - 1)
                                                       : std::string::npos;
                    const auto start = prev == std::string::npos ? 0 : prev + 1;
                    // 围栏内的空行已有专门的代码行，不能重复插入。
                    if (line.style != PreviewLineStyle::CODE) restoreBefore(start, false);
                    scanned = line.sourceStart + 1;
                }
                indices[i] = static_cast<int>(lines.size());
                lines.push_back(std::move(line));
            }
            if (source.empty() || source.back() == '\n')
                restoreBefore(source.size(), lastChunk);
            else
            {
                // 文档末尾没有换行：若最后一行是空白行或仅含标记符号，补出可编辑占位行。
                std::size_t lineStart = source.size();
                while (lineStart > 0 && source[lineStart - 1] != '\n')
                {
                    --lineStart;
                }
                const std::string_view view(source.data() + lineStart,
                    source.size() - lineStart);
                const bool markerOnly = isMarkdownMarkerOnlyLine(view);
                const bool blank = view.find_first_not_of(" \t") == std::string_view::npos;
                if ((markerOnly || blank) && lineStart >= scanned)
                {
                    bool exists = false;
                    for (const auto& line : lines)
                    {
                        if (line.sourceStart != std::string::npos
                            && line.sourceStart >= lineStart && line.sourceStart <= source.size())
                        {
                            exists = true;
                            break;
                        }
                    }
                    if (!exists)
                    {
                        PreviewLine placeholder;
                        placeholder.sourceStart = lineStart;
                        placeholder.sourceEnd = source.size();
                        lines.push_back(std::move(placeholder));
                    }
                }
            }
            // 末尾没有换行符的表格也提供可落笔的位置，方向键本身不修改文档。
            if (lastChunk && !source.empty() && source.back() != '\n' && !doc.tables.empty()
                && doc.tables.back().sourceEnd == source.size())
            {
                PreviewLine blank;
                blank.sourceStart = blank.sourceEnd = source.size();
                lines.push_back(std::move(blank));
            }
            doc.lines = std::move(lines);
            for (auto& table : doc.tables) table.firstLine = indices.at(table.firstLine);
            for (auto& image : doc.images) image.line = indices.at(image.line);
            for (auto& block : doc.mermaid) block.line = indices.at(block.line);
        }
    }

    // Only reuse a final, isolated plain paragraph. A possible delimiter, reference,
    // block transition or changed prefix must go through the full Markdown parser.
    bool updatePlainTail(PreviewDocument& model, const std::string& previous, const std::string& source)
    {
        if (model.lines.empty() || previous.empty() || source.empty()) return false;
        auto& line = model.lines.back();
        if (line.style != PreviewLineStyle::PARAGRAPH || line.runs.size() != 1
            || line.quoteDepth || line.indent) return false;
        auto& run = line.runs.front();
        const auto start = run.sourceStart;
        if (start >= previous.size() || start >= source.size() || run.sourceEnd != previous.size()
            || (start && (start < 2 || previous.compare(start - 2, 2, "\n\n") != 0))
            || source.compare(0, start, previous, 0, start) != 0) return false;
        auto simple = [start](const std::string& value) {
            for (auto i = start; i < value.size(); ++i)
            {
                const auto ch = static_cast<unsigned char>(value[i]);
                if (ch < 128 && !std::isalpha(ch)) return false;
            }
            return true;
        };
        if (!simple(source) || !simple(previous) || text::wideToUtf8(run.text) != previous.substr(start))
            return false;
        run.text = text::utf8ToWide(source.substr(start));
        run.sourceEnd = line.sourceEnd = source.size();
        return true;
    }

    std::wstring markdownPlainText(const std::string& source, const MarkdownRenderOptions& options,
        std::size_t chunkSize)
    {
        std::wstring result;
        auto append = [&](const PreviewDocument& model) {
            for (const auto& line : model.lines)
            {
                for (const auto& run : line.runs) result += run.text;
                while (!result.empty() && (result.back() == L' ' || result.back() == L'\t'
                    || result.back() == L'\r')) result.pop_back();
                result += L'\n';
            }
        };
        if (!chunkSize || source.size() < 2 * 1024 * 1024)
            append(buildMarkdownPreview(source, options));
        else
        {
            MarkdownFootnoteState notes;
            scanMarkdownFootnoteDefinitions(source, notes.defs);
            int block = 1, quote = 1;
            for (const auto& range : planMarkdownPreviewChunks(source, chunkSize))
            {
                auto part = buildMarkdownPreviewChunk(source, range.start, range.end, options, block, quote, &notes);
                block = part.nextBlockId;
                quote = part.nextQuoteId;
                trimPreviewDocumentBlanks(part.document, range.start != 0, range.end == source.size());
                append(part.document);
            }
            if (!notes.order.empty()) append(buildMarkdownFootnoteSection(notes, options));
        }
        while (!result.empty() && result.back() == L'\n') result.pop_back();
        return result;
    }

    PreviewDocument buildMarkdownPreview(const std::string& utf8Markdown,
        const MarkdownRenderOptions& options)
    {
        PreviewBuilder builder(options);
        auto doc = builder.build(utf8Markdown);
        if (options.preserveLineBreaks) restoreEditableLines(doc, utf8Markdown, true);
        return doc;
    }

    namespace
    {
        /** @brief 按行拆分源码（保留行首尾字节位置，去掉行尾 '\r'）。 */
        struct FootnoteLineSpan
        {
            std::size_t start = 0;
            std::size_t end = 0;
            std::size_t next = 0;
        };

        std::vector<FootnoteLineSpan> splitFootnoteLines(const std::string& text)
        {
            std::vector<FootnoteLineSpan> lines;
            std::size_t pos = 0;
            while (pos < text.size())
            {
                FootnoteLineSpan line;
                line.start = pos;
                const std::size_t nl = text.find('\n', pos);
                line.end = nl == std::string::npos ? text.size() : nl;
                line.next = nl == std::string::npos ? text.size() : nl + 1;
                lines.push_back(line);
                if (nl == std::string::npos)
                {
                    break;
                }
                pos = nl + 1;
            }
            return lines;
        }

        std::string_view footnoteLineView(const std::string& text, const FootnoteLineSpan& line)
        {
            std::size_t len = line.end - line.start;
            if (len > 0 && text[line.start + len - 1] == '\r')
            {
                --len;
            }
            return std::string_view(text.data() + line.start, len);
        }

        /** @brief 逐字符读取 UTF-8 代码点（不校验合法性，用于脚注标签归一化）。 */
        std::size_t decodeUtf8CodePoint(std::string_view s, std::size_t i, char32_t& out)
        {
            const unsigned char c0 = static_cast<unsigned char>(s[i]);
            if (c0 < 0x80)
            {
                out = c0;
                return 1;
            }
            std::size_t len = 1;
            char32_t value = 0;
            if ((c0 & 0xE0) == 0xC0)
            {
                len = 2;
                value = c0 & 0x1F;
            }
            else if ((c0 & 0xF0) == 0xE0)
            {
                len = 3;
                value = c0 & 0x0F;
            }
            else if ((c0 & 0xF8) == 0xF0)
            {
                len = 4;
                value = c0 & 0x07;
            }
            else
            {
                out = c0;
                return 1;
            }
            if (i + len > s.size())
            {
                out = c0;
                return 1;
            }
            for (std::size_t k = 1; k < len; ++k)
            {
                const unsigned char ck = static_cast<unsigned char>(s[i + k]);
                if ((ck & 0xC0) != 0x80)
                {
                    out = c0;
                    return 1;
                }
                value = (value << 6) | (ck & 0x3F);
            }
            out = value;
            return len;
        }

        bool isFootnoteLabelSpace(char32_t c)
        {
            return c == U' ' || c == U'\t' || c == U'\n' || c == U'\r' || c == U'\f'
                || c == 0x00A0 || c == 0x3000;
        }

        /** @brief 解析脚注标签（去掉外层方括号，支持 [^label] 形式），返回标签原始文本。 */
        bool parseFootnoteLabelAt(std::string_view line, std::size_t bracketPos,
            std::size_t& labelEnd)
        {
            if (bracketPos + 2 >= line.size() || line[bracketPos] != '['
                || line[bracketPos + 1] != '^')
            {
                return false;
            }
            const std::size_t begin = bracketPos + 2;
            std::size_t i = begin;
            while (i < line.size())
            {
                if (line[i] == ']' && i > begin)
                {
                    labelEnd = i;
                    return true;
                }
                if (line[i] == '[')
                {
                    return false;
                }
                ++i;
            }
            return false;
        }

        /** @brief 去除行首缩进（最多 maxSpaces 个空格，tab 按 4 空格计），返回去掉的字符数与列宽。 */
        std::size_t stripLeadingIndent(std::string_view line, std::size_t maxSpaces,
            std::size_t& outColumns)
        {
            std::size_t i = 0;
            std::size_t columns = 0;
            while (i < line.size())
            {
                const char ch = line[i];
                std::size_t width = 0;
                if (ch == ' ')
                {
                    width = 1;
                }
                else if (ch == '\t')
                {
                    width = 4 - (columns % 4);
                }
                else
                {
                    break;
                }
                if (columns + width > maxSpaces)
                {
                    break;
                }
                columns += width;
                ++i;
            }
            outColumns = columns;
            return i;
        }
    }

    std::wstring normalizeFootnoteLabel(const std::wstring& label)
    {
        std::wstring result;
        bool pendingSpace = false;
        for (const wchar_t wc : label)
        {
            if (wc == L' ' || wc == L'\t' || wc == L'\n' || wc == L'\r' || wc == L'\f'
                || wc == 0x00A0 || wc == 0x3000)
            {
                if (!result.empty())
                {
                    pendingSpace = true;
                }
                continue;
            }
            if (pendingSpace)
            {
                result += L' ';
                pendingSpace = false;
            }
            wchar_t lowered = wc;
            if (lowered >= L'A' && lowered <= L'Z')
            {
                lowered = static_cast<wchar_t>(lowered - L'A' + L'a');
            }
            result += lowered;
        }
        return result;
    }

    std::vector<MarkdownFootnoteSpan> scanMarkdownFootnoteDefinitions(
        const std::string& utf8Markdown, std::vector<MarkdownFootnoteDef>& defs)
    {
        std::vector<MarkdownFootnoteSpan> spans;
        defs.clear();
        const std::vector<FootnoteLineSpan> lines = splitFootnoteLines(utf8Markdown);
        bool inFence = false;
        char fenceChar = 0;
        std::size_t fenceLen = 0;

        const auto matchFence = [](std::string_view lv, char& outChar, std::size_t& outLen,
            std::string_view& outRest) -> bool
        {
            std::size_t i = 0;
            while (i < lv.size() && (lv[i] == ' ' || lv[i] == '\t'))
            {
                ++i;
            }
            if (i >= lv.size() || (lv[i] != '`' && lv[i] != '~'))
            {
                return false;
            }
            const char ch = lv[i];
            std::size_t j = i;
            while (j < lv.size() && lv[j] == ch)
            {
                ++j;
            }
            if (j - i < 3)
            {
                return false;
            }
            outChar = ch;
            outLen = j - i;
            outRest = lv.substr(j);
            return true;
        };

        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            const std::string_view lv = footnoteLineView(utf8Markdown, lines[i]);
            char ch = 0;
            std::size_t runLen = 0;
            std::string_view rest;
            if (matchFence(lv, ch, runLen, rest))
            {
                if (!inFence)
                {
                    if (!(ch == '`' && rest.find('`') != std::string_view::npos))
                    {
                        inFence = true;
                        fenceChar = ch;
                        fenceLen = runLen;
                    }
                }
                else if (ch == fenceChar && runLen >= fenceLen)
                {
                    bool onlySpaces = true;
                    for (const char c : rest)
                    {
                        if (c != ' ' && c != '\t' && c != '\r')
                        {
                            onlySpaces = false;
                            break;
                        }
                    }
                    if (onlySpaces)
                    {
                        inFence = false;
                    }
                }
                continue;
            }
            if (inFence)
            {
                continue;
            }

            std::size_t columns = 0;
            const std::size_t indentChars = stripLeadingIndent(lv, 3, columns);
            std::size_t labelEnd = 0;
            if (indentChars >= lv.size() || lv[indentChars] != '['
                || !parseFootnoteLabelAt(lv, indentChars, labelEnd))
            {
                continue;
            }
            // parseFootnoteLabelAt 返回 ']' 的位置，标签文本位于 [^ 与 ] 之间。
            // 标签后必须紧跟 ':'（md4c 的脚注定义语法）。
            if (labelEnd + 1 >= lv.size() || lv[labelEnd + 1] != ':')
            {
                continue;
            }
            const std::string labelRaw(lv.substr(indentChars + 2,
                labelEnd - indentChars - 2));
            const std::wstring label = normalizeFootnoteLabel(text::utf8ToWide(labelRaw));
            if (label.empty())
            {
                continue;
            }
            std::size_t bodyOffset = labelEnd + 2;
            while (bodyOffset < lv.size() && (lv[bodyOffset] == ' ' || lv[bodyOffset] == '\t'))
            {
                ++bodyOffset;
            }

            MarkdownFootnoteSpan span;
            span.start = lines[i].start;
            span.bodyStart = lines[i].start + bodyOffset;
            std::string body(lv.substr(bodyOffset));
            std::size_t last = i;
            for (std::size_t j = i + 1; j < lines.size(); ++j)
            {
                const std::string_view next = footnoteLineView(utf8Markdown, lines[j]);
                std::size_t nextCols = 0;
                const std::size_t nextIndent = stripLeadingIndent(next, 4, nextCols);
                bool blank = true;
                for (const char c : next)
                {
                    if (c != ' ' && c != '\t' && c != '\r')
                    {
                        blank = false;
                        break;
                    }
                }
                if (blank)
                {
                    // 空行：后面若仍是缩进续行则归入定义，否则定义在此结束。
                    std::size_t k = j + 1;
                    while (k < lines.size())
                    {
                        const std::string_view peek = footnoteLineView(utf8Markdown, lines[k]);
                        bool peekBlank = true;
                        for (const char c : peek)
                        {
                            if (c != ' ' && c != '\t' && c != '\r')
                            {
                                peekBlank = false;
                                break;
                            }
                        }
                        if (!peekBlank)
                        {
                            break;
                        }
                        ++k;
                    }
                    if (k < lines.size())
                    {
                        const std::string_view peek = footnoteLineView(utf8Markdown, lines[k]);
                        std::size_t peekCols = 0;
                        stripLeadingIndent(peek, 4, peekCols);
                        if (peekCols >= 4)
                        {
                            body += '\n';
                            last = j;
                            continue;
                        }
                    }
                    break;
                }
                if (nextCols >= 4)
                {
                    body += '\n';
                    body += next.substr(nextIndent);
                    last = j;
                    continue;
                }
                // 非缩进且不是新块起始的续行（GitHub 风格脚注允许未缩进续行）。
                const std::string_view trimmed = next.substr(nextIndent);
                const bool startsNewBlock = trimmed.empty()
                    || trimmed[0] == '#' || trimmed[0] == '>' || trimmed[0] == '`'
                    || trimmed[0] == '~' || trimmed[0] == '<'
                    || (trimmed.size() >= 2 && (trimmed[0] == '-' || trimmed[0] == '*'
                        || trimmed[0] == '+') && (trimmed[1] == ' ' || trimmed[1] == '\t'))
                    || (trimmed[0] >= '0' && trimmed[0] <= '9');
                if (startsNewBlock)
                {
                    break;
                }
                body += '\n';
                body += trimmed;
                last = j;
            }
            span.end = lines[last].next;
            spans.push_back(span);
            MarkdownFootnoteDef def;
            def.label = label;
            def.body = std::move(body);
            defs.push_back(std::move(def));
            i = last;
        }
        return spans;
    }

    PreviewDocument buildMarkdownFootnoteSection(
        const MarkdownFootnoteState& state, const MarkdownRenderOptions& options)
    {
        std::unordered_map<std::wstring, std::size_t> defIndex;
        defIndex.reserve(state.defs.size());
        for (std::size_t i = 0; i < state.defs.size(); ++i)
        {
            defIndex.emplace(state.defs[i].label, i);
        }
        std::vector<std::string> bodies;
        bodies.reserve(state.order.size());
        for (const auto& entry : state.order)
        {
            const auto found = defIndex.find(entry.first);
            if (found != defIndex.end())
            {
                bodies.push_back(state.defs[found->second].body);
            }
        }
        return buildMarkdownFootnoteSection(bodies, options);
    }

    PreviewDocument buildMarkdownFootnoteSection(
        const std::vector<std::string>& orderedBodies,
        const MarkdownRenderOptions& options)
    {
        PreviewDocument section;
        if (orderedBodies.empty())
        {
            return section;
        }
        // 先用占位定义收集全部脚注正文行（编号顺序即传入顺序），再拼上分隔线。
        std::string combined;
        for (std::size_t i = 0; i < orderedBodies.size(); ++i)
        {
            combined += "[^f" + std::to_string(i + 1) + "]: ";
            combined += orderedBodies[i];
            combined += "\n\n";
        }
        // 引用全部脚注，确保 md4c 输出所有定义。
        std::string refs;
        for (std::size_t i = 0; i < orderedBodies.size(); ++i)
        {
            refs += "[^f" + std::to_string(i + 1) + "]";
        }
        combined = refs + "\n\n" + combined;
        PreviewBuilder builder(options);
        PreviewDocument parsed = builder.build(combined, false);
        // 丢弃引用段落，保留脚注汇总区（分隔线 + 脚注行）。
        std::size_t firstFootnote = parsed.lines.size();
        for (std::size_t i = 0; i < parsed.lines.size(); ++i)
        {
            if (parsed.lines[i].style == PreviewLineStyle::HORIZONTAL_RULE)
            {
                firstFootnote = i;
                break;
            }
        }
        if (firstFootnote < parsed.lines.size())
        {
            // 去掉分隔线前残留的空行。
            while (firstFootnote > 0 && parsed.lines[firstFootnote - 1].style == PreviewLineStyle::BLANK)
            {
                --firstFootnote;
            }
            if (firstFootnote > 0)
            {
                const int shift = -static_cast<int>(firstFootnote);
                const auto adjust = [shift](int& lineIndex)
                {
                    lineIndex = std::max(0, lineIndex + shift);
                };
                for (PreviewTableGrid& table : parsed.tables)
                {
                    adjust(table.firstLine);
                }
                for (PreviewImageBlock& image : parsed.images)
                {
                    adjust(image.line);
                }
                for (PreviewMermaidBlock& block : parsed.mermaid)
                {
                    adjust(block.line);
                }
                parsed.lines.erase(parsed.lines.begin(),
                    parsed.lines.begin() + static_cast<std::ptrdiff_t>(firstFootnote));
            }
        }
        return parsed;
    }


    MarkdownPreviewChunkModel buildMarkdownPreviewChunk(const std::string& utf8Markdown,
        std::size_t startByte, std::size_t endByte,
        const MarkdownRenderOptions& options, int firstBlockId, int firstQuoteId,
        MarkdownFootnoteState* footnotes)
    {
        const std::size_t size = utf8Markdown.size();
        startByte = std::min(startByte, size);
        endByte = std::min(std::max(endByte, startByte), size);

        MarkdownRenderOptions localOptions = options;
        localOptions.collapsedDetails.clear();
        for (const std::size_t offset : options.collapsedDetails)
        {
            if (offset >= startByte && offset < endByte)
            {
                localOptions.collapsedDetails.push_back(offset - startByte);
            }
        }

        std::string slice = utf8Markdown.substr(startByte, endByte - startByte);

        // 分块模式下脚注定义可能落在其它分块里，md4c 解析本块时就无法解析这些引用。
        // 这里为本块引用到、但定义不在本块内的脚注补一条同标签的占位定义，
        // 让引用能被识别为脚注（定义块本身会被抑制，正文由文末汇总区统一渲染）。
        std::string parseText;
        const std::string* parseInput = &slice;
        if (footnotes != nullptr && !footnotes->defs.empty())
        {
            std::unordered_set<std::wstring> definedHere;
            std::vector<MarkdownFootnoteDef> localDefs;
            for (const MarkdownFootnoteSpan& span : scanMarkdownFootnoteDefinitions(slice, localDefs))
            {
                (void)span;
            }
            for (const MarkdownFootnoteDef& def : localDefs)
            {
                definedHere.insert(def.label);
            }
            std::unordered_set<std::wstring> knownLabels;
            for (const MarkdownFootnoteDef& def : footnotes->defs)
            {
                knownLabels.insert(def.label);
            }
            std::unordered_set<std::wstring> needed;
            for (std::size_t pos = slice.find("[^"); pos != std::string::npos;
                pos = slice.find("[^", pos + 2))
            {
                const std::size_t close = slice.find(']', pos + 2);
                if (close == std::string::npos || close == pos + 2)
                {
                    continue;
                }
                const std::string_view raw(slice.data() + pos + 2, close - pos - 2);
                if (raw.find('[') != std::string_view::npos)
                {
                    continue;
                }
                const std::wstring label = normalizeFootnoteLabel(text::utf8ToWide(std::string(raw)));
                if (knownLabels.count(label) && !definedHere.count(label))
                {
                    needed.insert(label);
                }
            }
            if (!needed.empty())
            {
                parseText = slice;
                if (!parseText.empty() && parseText.back() != '\n')
                {
                    parseText += '\n';
                }
                parseText += '\n';
                for (const std::wstring& label : needed)
                {
                    parseText += "[^" + text::wideToUtf8(label) + "]: x\n\n";
                }
                parseInput = &parseText;
            }
        }

        PreviewBuilder builder(localOptions);
        if (footnotes != nullptr)
        {
            PreviewBuilder::FootnoteContext ctx;
            ctx.labelIds = &footnotes->labelIds;
            ctx.order = &footnotes->order;
            builder.setFootnoteContext(ctx);
        }
        PreviewDocument doc = builder.build(*parseInput, false, startByte > 0,
            firstBlockId, firstQuoteId);
        if (options.preserveLineBreaks) restoreEditableLines(doc, slice, endByte == size);

        if (startByte > 0)
        {
            const auto shift = [startByte](std::size_t& value)
            {
                if (value != std::string::npos)
                {
                    value += startByte;
                }
            };
            for (PreviewLine& line : doc.lines)
            {
                shift(line.sourceStart);
                shift(line.sourceEnd);
                shift(line.taskMarkerOffset);
                shift(line.detailsOffset);
                for (PreviewRun& run : line.runs)
                {
                    shift(run.sourceStart);
                    shift(run.sourceEnd);
                    shift(run.mathSourceStart);
                    shift(run.mathSourceEnd);
                    shift(run.mathContentStart);
                    shift(run.mathContentEnd);
                }
            }
            for (PreviewTableGrid& table : doc.tables)
            {
                shift(table.sourceStart);
                shift(table.sourceEnd);
            }
            for (PreviewMermaidBlock& block : doc.mermaid)
            {
                shift(block.sourceStart);
                shift(block.sourceEnd);
                shift(block.contentStart);
                shift(block.contentEnd);
            }
        }

        MarkdownPreviewChunkModel result;
        result.document = std::move(doc);
        result.nextBlockId = builder.nextBlockIdValue();
        result.nextQuoteId = builder.nextQuoteIdValue();
        return result;
    }

    std::wstring buildPreviewTableCopyText(const PreviewTableGrid& table,
        int firstRow, int lastRow, int firstColumn, int lastColumn)
    {
        if (table.rowCount <= 0 || table.columnCount <= 0
            || table.cells.size() < static_cast<std::size_t>(table.rowCount)
                * static_cast<std::size_t>(table.columnCount))
        {
            return {};
        }
        firstRow = std::clamp(firstRow, 0, table.rowCount - 1);
        lastRow = std::clamp(lastRow, 0, table.rowCount - 1);
        firstColumn = std::clamp(firstColumn, 0, table.columnCount - 1);
        lastColumn = std::clamp(lastColumn, 0, table.columnCount - 1);
        if (lastRow < firstRow || lastColumn < firstColumn)
        {
            return {};
        }
        std::wstring out;
        for (int r = firstRow; r <= lastRow; ++r)
        {
            if (r > firstRow)
            {
                out += L"\r\n";
            }
            for (int c = firstColumn; c <= lastColumn; ++c)
            {
                if (c > firstColumn)
                {
                    out += L'\t';
                }
                const PreviewTableCell& cell = table.cells[static_cast<std::size_t>(r)
                    * static_cast<std::size_t>(table.columnCount) + static_cast<std::size_t>(c)];
                if (cell.covered)
                {
                    continue;
                }
                for (const PreviewRun& run : cell.runs)
                {
                    out += run.text;
                }
            }
        }
        return out;
    }

}
