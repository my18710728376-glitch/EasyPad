#include "MathTypesetter.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

#include "ZufyUIWidgets.h"

#include "AppFonts.h"
#include "core/MathFormula.h"
#include "core/TextUtils.h"

#undef min
#undef max

namespace easypad
{
    namespace
    {
        struct TextBoxMetrics
        {
            float width = 0.0f;
            float ascent = 0.0f;
            float descent = 0.0f;
        };

        const std::wstring& MathUprightFamily()
        {
            static const std::wstring family = text::utf8ToWide(
                fonts::resolveFamilyUtf8("Cambria Math", fonts::Role::UI));
            return family;
        }

        const std::wstring& MathItalicFamily()
        {
            static const std::wstring family = text::utf8ToWide(
                fonts::resolveFamilyUtf8("Cambria", fonts::Role::UI));
            return family;
        }

        bool MeasureText(const std::wstring& text, const ZufyUI::FontSpec& font,
            TextBoxMetrics& metrics)
        {
            if (text.empty())
            {
                return false;
            }
            ZufyUI::FontManager& manager = ZufyUI::FontManager::Instance();
            IDWriteFactory* factory = manager.GetFactory();
            IDWriteTextFormat* format = manager.GetFormat(font);
            if (factory == nullptr || format == nullptr)
            {
                return false;
            }
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                format, 1.0e5f, 1.0e4f, layout.GetAddressOf())) || !layout)
            {
                return false;
            }
            layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            DWRITE_TEXT_METRICS textMetrics{};
            layout->GetMetrics(&textMetrics);
            DWRITE_LINE_METRICS lineMetrics{};
            UINT32 lineCount = 1;
            if (SUCCEEDED(layout->GetLineMetrics(&lineMetrics, 1, &lineCount))
                && lineMetrics.height > 0.0f)
            {
                metrics.ascent = lineMetrics.baseline;
                metrics.descent = lineMetrics.height - lineMetrics.baseline;
            }
            else
            {
                metrics.ascent = font.size * 0.82f;
                metrics.descent = font.size * 0.24f;
            }
            metrics.width = textMetrics.widthIncludingTrailingWhitespace > 0.0f
                ? textMetrics.widthIncludingTrailingWhitespace : textMetrics.width;
            return metrics.width > 0.0f;
        }

        struct Box
        {
            float width = 0.0f;
            float ascent = 0.0f;
            float descent = 0.0f;
            std::vector<MathDrawOp> ops;
            bool bigOperator = false;
            bool limitsAbove = false;
        };

        void ShiftOps(Box& box, float dx, float dy)
        {
            for (MathDrawOp& op : box.ops)
            {
                op.x += dx;
                op.y += dy;
                if (op.kind == MathDrawOp::Kind::LINE)
                {
                    op.x2 += dx;
                    op.y2 += dy;
                }
            }
        }

        void AppendBox(Box& target, const Box& child, float dx, float dy)
        {
            Box shifted = child;
            ShiftOps(shifted, dx, dy);
            target.ops.insert(target.ops.end(),
                std::make_move_iterator(shifted.ops.begin()),
                std::make_move_iterator(shifted.ops.end()));
        }

        Box MakeSpace(float width)
        {
            Box box;
            box.width = width;
            return box;
        }

        Box MakeText(const std::wstring& text, float size, bool italic, bool bold = false)
        {
            if (text.empty())
            {
                return {};
            }
            ZufyUI::FontSpec font = fonts::make(size, bold, italic, fonts::Role::UI,
                italic ? MathItalicFamily() : MathUprightFamily());
            TextBoxMetrics metrics;
            if (!MeasureText(text, font, metrics))
            {
                metrics.width = static_cast<float>(text.size()) * size * 0.55f;
                metrics.ascent = size * 0.82f;
                metrics.descent = size * 0.24f;
            }
            Box box;
            box.width = metrics.width;
            box.ascent = metrics.ascent;
            box.descent = metrics.descent;
            MathDrawOp op;
            op.kind = MathDrawOp::Kind::TEXT;
            op.text = text;
            op.font = font;
            box.ops.push_back(std::move(op));
            return box;
        }

        void AddSideMargins(Box& box, float left, float right)
        {
            if (left > 0.0f)
            {
                ShiftOps(box, left, 0.0f);
                box.width += left;
            }
            box.width += right;
        }

        Box MakeFraction(const Box& numerator, const Box& denominator, float fontSize)
        {
            const float gap = fontSize * 0.14f;
            const float axis = fontSize * 0.28f;
            const float padding = fontSize * 0.14f;
            const float numeratorHeight = numerator.ascent + numerator.descent;
            const float denominatorHeight = denominator.ascent + denominator.descent;
            Box box;
            box.width = std::max(numerator.width, denominator.width) + padding * 2.0f;
            box.ascent = numeratorHeight + gap + axis;
            box.descent = std::max(denominatorHeight + gap - axis, fontSize * 0.12f);
            AppendBox(box, numerator, (box.width - numerator.width) * 0.5f,
                -(axis + gap + numerator.descent));
            AppendBox(box, denominator, (box.width - denominator.width) * 0.5f,
                -axis + gap + denominator.ascent);
            MathDrawOp bar;
            bar.kind = MathDrawOp::Kind::LINE;
            bar.x = 0.0f;
            bar.y = -axis;
            bar.x2 = box.width;
            bar.y2 = -axis;
            bar.thickness = std::max(1.0f, fontSize * 0.07f);
            box.ops.push_back(bar);
            return box;
        }

        Box MakeSqrt(const Box& content, const Box* index, float fontSize)
        {
            Box box;
            const float radicalWidth = fontSize * 0.62f;
            const float topPadding = fontSize * 0.16f;
            const float bottomPadding = fontSize * 0.10f;
            const float ascent = std::max(content.ascent + topPadding, fontSize * 0.95f);
            const float descent = std::max(content.descent, bottomPadding);
            box.width = radicalWidth + content.width;
            box.ascent = ascent;
            box.descent = descent;
            const float top = -ascent;
            const float bottom = descent;
            const float height = bottom - top;
            const float thickness = std::max(1.0f, fontSize * 0.075f);
            const auto addLine = [&box, thickness](float x1, float y1, float x2, float y2)
            {
                MathDrawOp op;
                op.kind = MathDrawOp::Kind::LINE;
                op.x = x1;
                op.y = y1;
                op.x2 = x2;
                op.y2 = y2;
                op.thickness = thickness;
                box.ops.push_back(op);
            };
            addLine(0.0f, top + height * 0.58f, radicalWidth * 0.22f, top + height * 0.46f);
            addLine(radicalWidth * 0.22f, top + height * 0.46f, radicalWidth * 0.42f, bottom);
            addLine(radicalWidth * 0.42f, bottom, radicalWidth, top);
            addLine(radicalWidth, top, radicalWidth + content.width, top);
            AppendBox(box, content, radicalWidth, 0.0f);
            if (index != nullptr && index->width > 0.0f)
            {
                AppendBox(box, *index, 0.0f, -ascent + index->ascent * 0.6f);
            }
            return box;
        }

        Box AttachScripts(const Box& base, const Box* superscript, const Box* subscript,
            float fontSize)
        {
            Box box;
            if (base.bigOperator && base.limitsAbove)
            {
                const float gap = fontSize * 0.14f;
                const float supWidth = superscript != nullptr ? superscript->width : 0.0f;
                const float subWidth = subscript != nullptr ? subscript->width : 0.0f;
                box.width = std::max(base.width, std::max(supWidth, subWidth));
                box.ascent = base.ascent;
                box.descent = base.descent;
                AppendBox(box, base, (box.width - base.width) * 0.5f, 0.0f);
                if (superscript != nullptr)
                {
                    const float shift = base.ascent + gap + superscript->descent;
                    AppendBox(box, *superscript, (box.width - superscript->width) * 0.5f, -shift);
                    box.ascent = std::max(box.ascent, shift + superscript->ascent);
                }
                if (subscript != nullptr)
                {
                    const float shift = base.descent + gap + subscript->ascent;
                    AppendBox(box, *subscript, (box.width - subscript->width) * 0.5f, shift);
                    box.descent = std::max(box.descent, shift + subscript->descent);
                }
                return box;
            }
            const float upShift = base.bigOperator ? fontSize * 0.62f : fontSize * 0.42f;
            const float downShift = base.bigOperator ? fontSize * 0.58f : fontSize * 0.22f;
            const float scriptGap = fontSize * 0.04f;
            const float scriptWidth = std::max(
                superscript != nullptr ? superscript->width : 0.0f,
                subscript != nullptr ? subscript->width : 0.0f);
            box.width = base.width + (scriptWidth > 0.0f ? scriptGap + scriptWidth : 0.0f);
            box.ascent = base.ascent;
            box.descent = base.descent;
            AppendBox(box, base, 0.0f, 0.0f);
            const float scriptX = base.width + scriptGap;
            if (superscript != nullptr)
            {
                AppendBox(box, *superscript, scriptX, -upShift);
                box.ascent = std::max(box.ascent, upShift + superscript->ascent);
            }
            if (subscript != nullptr)
            {
                AppendBox(box, *subscript, scriptX, downShift);
                box.descent = std::max(box.descent, downShift + subscript->descent);
            }
            return box;
        }

        class MathParser
        {
        public:
            MathParser(const std::wstring& source, float baseSize)
                : source_(source), baseSize_(baseSize)
            {
            }

            Box parseRow(bool stopAtBrace, float fontSize, bool displayStyle)
            {
                Box row;
                float cursorX = 0.0f;
                const auto append = [&row, &cursorX](const Box& child, float gapBefore)
                {
                    if (child.width <= 0.0f && child.ops.empty())
                    {
                        return;
                    }
                    cursorX += gapBefore;
                    AppendBox(row, child, cursorX, 0.0f);
                    cursorX += child.width;
                    row.width = cursorX;
                    row.ascent = std::max(row.ascent, child.ascent);
                    row.descent = std::max(row.descent, child.descent);
                };
                while (pos_ < source_.size())
                {
                    const wchar_t ch = source_[pos_];
                    if (ch == L'}')
                    {
                        if (stopAtBrace)
                        {
                            ++pos_;
                        }
                        break;
                    }
                    if (ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n')
                    {
                        ++pos_;
                        continue;
                    }
                    Box atom = parseAtomWithScripts(fontSize, displayStyle);
                    append(atom, 0.0f);
                }
                return row;
            }

        private:
            void skipSpaces()
            {
                while (pos_ < source_.size()
                    && (source_[pos_] == L' ' || source_[pos_] == L'\t'))
                {
                    ++pos_;
                }
            }

            Box parseAtomWithScripts(float fontSize, bool displayStyle)
            {
                Box base = parseAtom(fontSize, displayStyle);
                Box superscript;
                Box subscript;
                bool hasSup = false;
                bool hasSub = false;
                while (true)
                {
                    skipSpaces();
                    if (pos_ >= source_.size())
                    {
                        break;
                    }
                    if (source_[pos_] == L'^' && !hasSup)
                    {
                        ++pos_;
                        superscript = parseScriptArg(fontSize * 0.72f);
                        hasSup = true;
                    }
                    else if (source_[pos_] == L'_' && !hasSub)
                    {
                        ++pos_;
                        subscript = parseScriptArg(fontSize * 0.72f);
                        hasSub = true;
                    }
                    else
                    {
                        break;
                    }
                }
                if (!hasSup && !hasSub)
                {
                    return base;
                }
                return AttachScripts(base, hasSup ? &superscript : nullptr,
                    hasSub ? &subscript : nullptr, fontSize);
            }

            Box parseScriptArg(float fontSize)
            {
                skipSpaces();
                if (pos_ >= source_.size())
                {
                    return {};
                }
                if (source_[pos_] == L'{')
                {
                    ++pos_;
                    return parseRow(true, fontSize, false);
                }
                if (source_[pos_] == L'\\')
                {
                    return parseCommand(fontSize, false);
                }
                const wchar_t ch = source_[pos_++];
                return makeSymbolBox(std::wstring(1, ch), fontSize);
            }

            Box makeSymbolBox(const std::wstring& symbol, float fontSize)
            {
                if (symbol.empty())
                {
                    return {};
                }
                const wchar_t ch = symbol.front();
                if (ch == L'-')
                {
                    return MakeText(L"\u2212", fontSize, false);
                }
                if (ch == L'=' || ch == L'+' || ch == L'<' || ch == L'>')
                {
                    Box box = MakeText(symbol, fontSize, false);
                    AddSideMargins(box, fontSize * 0.22f, fontSize * 0.22f);
                    return box;
                }
                if (ch == L',' || ch == L';')
                {
                    Box box = MakeText(symbol, fontSize, false);
                    AddSideMargins(box, 0.0f, fontSize * 0.16f);
                    return box;
                }
                const bool latinLetter = (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z');
                const bool greekLower = ch >= 0x03B1 && ch <= 0x03C9;
                const bool latinUpper = ch >= L'A' && ch <= L'Z';
                return MakeText(symbol, fontSize, latinLetter || greekLower || latinUpper);
            }

            Box parseAtom(float fontSize, bool displayStyle)
            {
                skipSpaces();
                if (pos_ >= source_.size())
                {
                    return {};
                }
                const wchar_t ch = source_[pos_];
                if (ch == L'{')
                {
                    ++pos_;
                    return parseRow(true, fontSize, displayStyle);
                }
                if (ch == L'\\')
                {
                    return parseCommand(fontSize, displayStyle);
                }
                if (ch >= L'0' && ch <= L'9')
                {
                    std::wstring number;
                    while (pos_ < source_.size()
                        && ((source_[pos_] >= L'0' && source_[pos_] <= L'9') || source_[pos_] == L'.'))
                    {
                        number.push_back(source_[pos_++]);
                    }
                    return MakeText(number, fontSize, false);
                }
                if ((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z'))
                {
                    std::wstring word;
                    while (pos_ < source_.size()
                        && ((source_[pos_] >= L'a' && source_[pos_] <= L'z')
                            || (source_[pos_] >= L'A' && source_[pos_] <= L'Z')))
                    {
                        word.push_back(source_[pos_++]);
                    }
                    return MakeText(word, fontSize, true);
                }
                ++pos_;
                return makeSymbolBox(std::wstring(1, ch), fontSize);
            }

            Box parseArgument(float fontSize, bool displayStyle)
            {
                skipSpaces();
                if (pos_ >= source_.size())
                {
                    return {};
                }
                if (source_[pos_] == L'{')
                {
                    ++pos_;
                    return parseRow(true, fontSize, displayStyle);
                }
                if (source_[pos_] == L'\\')
                {
                    return parseCommand(fontSize, displayStyle);
                }
                return parseAtom(fontSize, displayStyle);
            }

            std::wstring parseRawGroup()
            {
                skipSpaces();
                if (pos_ >= source_.size() || source_[pos_] != L'{')
                {
                    return {};
                }
                ++pos_;
                int depth = 1;
                std::wstring raw;
                while (pos_ < source_.size() && depth > 0)
                {
                    const wchar_t ch = source_[pos_++];
                    if (ch == L'{')
                    {
                        ++depth;
                        if (depth > 1)
                        {
                            raw.push_back(ch);
                        }
                    }
                    else if (ch == L'}')
                    {
                        --depth;
                        if (depth > 0)
                        {
                            raw.push_back(ch);
                        }
                    }
                    else
                    {
                        raw.push_back(ch);
                    }
                }
                return raw;
            }

            std::wstring parseDelimiter()
            {
                skipSpaces();
                if (pos_ >= source_.size())
                {
                    return {};
                }
                if (source_[pos_] == L'\\')
                {
                    ++pos_;
                    if (pos_ >= source_.size())
                    {
                        return {};
                    }
                    if (!std::iswalpha(static_cast<wint_t>(source_[pos_])))
                    {
                        const wchar_t symbol = source_[pos_++];
                        switch (symbol)
                        {
                        case L'{': return L"{";
                        case L'}': return L"}";
                        case L'|': return L"\u2016";
                        default: return std::wstring(1, symbol);
                        }
                    }
                    std::wstring name;
                    while (pos_ < source_.size()
                        && std::iswalpha(static_cast<wint_t>(source_[pos_])))
                    {
                        name.push_back(source_[pos_++]);
                    }
                    if (name == L"langle") return L"\u27E8";
                    if (name == L"rangle") return L"\u27E9";
                    if (name == L"vert") return L"|";
                    if (name == L"Vert") return L"\u2016";
                    if (name == L"lbrace") return L"{";
                    if (name == L"rbrace") return L"}";
                    if (name == L"lfloor") return L"\u230A";
                    if (name == L"rfloor") return L"\u230B";
                    if (name == L"lceil") return L"\u2308";
                    if (name == L"rceil") return L"\u2309";
                    return {};
                }
                const wchar_t ch = source_[pos_++];
                if (ch == L'.')
                {
                    return {};
                }
                return std::wstring(1, ch);
            }

            Box parseCommand(float fontSize, bool displayStyle)
            {
                ++pos_;   // 跳过反斜杠
                if (pos_ >= source_.size())
                {
                    return MakeText(L"\\", fontSize, false);
                }
                if (!std::iswalpha(static_cast<wint_t>(source_[pos_])))
                {
                    const wchar_t symbol = source_[pos_++];
                    switch (symbol)
                    {
                    case L',': case L';': case L':': case L' ':
                        return MakeSpace(fontSize * 0.22f);
                    case L'!':
                        return {};
                    case L'\\':
                        return MakeSpace(fontSize * 0.5f);
                    case L'{': return MakeText(L"{", fontSize, false);
                    case L'}': return MakeText(L"}", fontSize, false);
                    case L'%': return MakeText(L"%", fontSize, false);
                    case L'#': return MakeText(L"#", fontSize, false);
                    case L'&': return MakeText(L"&", fontSize, false);
                    case L'_': return MakeText(L"_", fontSize, false);
                    case L'$': return MakeText(L"$", fontSize, false);
                    default: return MakeText(std::wstring(1, symbol), fontSize, false);
                    }
                }
                std::wstring name;
                while (pos_ < source_.size()
                    && std::iswalpha(static_cast<wint_t>(source_[pos_])))
                {
                    name.push_back(source_[pos_++]);
                }
                if (name == L"frac" || name == L"dfrac" || name == L"tfrac")
                {
                    const float childSize = fontSize * (displayStyle ? 0.86f : 0.78f);
                    const Box numerator = parseArgument(childSize, false);
                    const Box denominator = parseArgument(childSize, false);
                    return MakeFraction(numerator, denominator, fontSize);
                }
                if (name == L"sqrt")
                {
                    skipSpaces();
                    Box index;
                    bool hasIndex = false;
                    if (pos_ < source_.size() && source_[pos_] == L'[')
                    {
                        ++pos_;
                        std::wstring indexText;
                        while (pos_ < source_.size() && source_[pos_] != L']')
                        {
                            indexText.push_back(source_[pos_++]);
                        }
                        if (pos_ < source_.size() && source_[pos_] == L']')
                        {
                            ++pos_;
                        }
                        MathParser subParser(indexText, fontSize * 0.66f);
                        index = subParser.parseRow(false, fontSize * 0.66f, false);
                        hasIndex = index.width > 0.0f;
                    }
                    const Box radicand = parseArgument(fontSize, displayStyle);
                    return MakeSqrt(radicand, hasIndex ? &index : nullptr, fontSize);
                }
                if (name == L"text" || name == L"textrm" || name == L"textbf"
                    || name == L"textit" || name == L"mathrm" || name == L"mathbf"
                    || name == L"mathit" || name == L"operatorname")
                {
                    const std::wstring raw = parseRawGroup();
                    const bool bold = name == L"textbf" || name == L"mathbf";
                    const bool italic = name == L"textit" || name == L"mathit";
                    return MakeText(raw, fontSize, italic, bold);
                }
                if (name == L"left" || name == L"right" || name == L"big" || name == L"Big"
                    || name == L"bigg" || name == L"Bigg" || name == L"bigl" || name == L"bigr")
                {
                    const std::wstring delimiter = parseDelimiter();
                    return delimiter.empty() ? Box{} : MakeText(delimiter, fontSize, false);
                }
                if (name == L"quad")
                {
                    return MakeSpace(fontSize * 0.8f);
                }
                if (name == L"qquad")
                {
                    return MakeSpace(fontSize * 1.6f);
                }
                if (name == L"begin" || name == L"end")
                {
                    parseRawGroup();
                    return {};
                }
                std::wstring symbol;
                bool italicSymbol = false;
                bool bigOperator = false;
                bool limitsAbove = false;
                if (lookupLatexMathSymbol(name, symbol, italicSymbol, bigOperator, limitsAbove))
                {
                    if (bigOperator)
                    {
                        const float operatorSize = fontSize * (limitsAbove ? 1.35f : 1.7f);
                        Box box = MakeText(symbol, operatorSize, false);
                        box.bigOperator = true;
                        box.limitsAbove = limitsAbove;
                        return box;
                    }
                    Box box = MakeText(symbol, fontSize, italicSymbol);
                    if (name == L"sin" || name == L"cos" || name == L"tan" || name == L"log"
                        || name == L"ln" || name == L"lim" || name == L"max" || name == L"min")
                    {
                        AddSideMargins(box, 0.0f, fontSize * 0.14f);
                    }
                    return box;
                }
                return MakeText(name, fontSize, false);
            }

            const std::wstring& source_;
            float baseSize_ = 15.0f;
            std::size_t pos_ = 0;
        };
    }

    MathTypeset typesetLatexMath(const std::wstring& latex, float baseFontSize)
    {
        MathTypeset result;
        if (latex.empty())
        {
            return result;
        }
        MathParser parser(latex, baseFontSize);
        Box root = parser.parseRow(false, baseFontSize, true);
        result.width = root.width;
        result.ascent = root.ascent;
        result.descent = root.descent;
        result.ops = std::move(root.ops);
        return result;
    }

    void DrawMathTypeset(ID2D1RenderTarget* renderTarget, const MathTypeset& formula,
        float originX, float baselineY, const ZufyUI::Color& color)
    {
        if (renderTarget == nullptr || formula.ops.empty())
        {
            return;
        }
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
        if (FAILED(renderTarget->CreateSolidColorBrush(color.ToD2D(), brush.GetAddressOf()))
            || !brush)
        {
            return;
        }
        ZufyUI::FontManager& manager = ZufyUI::FontManager::Instance();
        IDWriteFactory* factory = manager.GetFactory();
        for (const MathDrawOp& op : formula.ops)
        {
            if (op.kind == MathDrawOp::Kind::LINE)
            {
                renderTarget->DrawLine(
                    D2D1::Point2F(originX + op.x, baselineY + op.y),
                    D2D1::Point2F(originX + op.x2, baselineY + op.y2),
                    brush.Get(), op.thickness);
                continue;
            }
            if (op.text.empty() || factory == nullptr)
            {
                continue;
            }
            IDWriteTextFormat* format = manager.GetFormat(op.font);
            if (format == nullptr)
            {
                continue;
            }
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(op.text.c_str(),
                static_cast<UINT32>(op.text.size()), format, 1.0e5f, 1.0e4f,
                layout.GetAddressOf())) || !layout)
            {
                continue;
            }
            // FontManager 的格式默认段落垂直居中；绘制前必须改回顶部对齐，否则文本落在巨大布局盒的中间（视口外）。
            layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            DWRITE_LINE_METRICS lineMetrics{};
            UINT32 lineCount = 1;
            float baselineOffset = op.font.size * 0.82f;
            if (SUCCEEDED(layout->GetLineMetrics(&lineMetrics, 1, &lineCount))
                && lineMetrics.height > 0.0f)
            {
                baselineOffset = lineMetrics.baseline;
            }
            renderTarget->DrawTextLayout(
                D2D1::Point2F(originX + op.x, baselineY + op.y - baselineOffset),
                layout.Get(), brush.Get());
        }
    }
}
