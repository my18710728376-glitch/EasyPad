#include "MathFormula.h"

#include <cstddef>
#include <cwchar>
#include <cwctype>
#include <string>
#include <utility>
#include <vector>

#include "TextUtils.h"

namespace easypad
{
    namespace
    {
        struct SymbolEntry
        {
            const wchar_t* name;
            const wchar_t* symbol;
        };

        const SymbolEntry kSymbols[] = {
            { L"alpha", L"\u03B1" }, { L"beta", L"\u03B2" }, { L"gamma", L"\u03B3" },
            { L"delta", L"\u03B4" }, { L"epsilon", L"\u03B5" }, { L"varepsilon", L"\u03B5" },
            { L"zeta", L"\u03B6" }, { L"eta", L"\u03B7" }, { L"theta", L"\u03B8" },
            { L"vartheta", L"\u03D1" }, { L"iota", L"\u03B9" }, { L"kappa", L"\u03BA" },
            { L"lambda", L"\u03BB" }, { L"mu", L"\u03BC" }, { L"nu", L"\u03BD" },
            { L"xi", L"\u03BE" }, { L"pi", L"\u03C0" }, { L"varpi", L"\u03D6" },
            { L"rho", L"\u03C1" }, { L"varrho", L"\u03F1" }, { L"sigma", L"\u03C3" },
            { L"varsigma", L"\u03C2" }, { L"tau", L"\u03C4" }, { L"upsilon", L"\u03C5" },
            { L"phi", L"\u03C6" }, { L"varphi", L"\u03D5" }, { L"chi", L"\u03C7" },
            { L"psi", L"\u03C8" }, { L"omega", L"\u03C9" },
            { L"Gamma", L"\u0393" }, { L"Delta", L"\u0394" }, { L"Theta", L"\u0398" },
            { L"Lambda", L"\u039B" }, { L"Xi", L"\u039E" }, { L"Pi", L"\u03A0" },
            { L"Sigma", L"\u03A3" }, { L"Upsilon", L"\u03A5" }, { L"Phi", L"\u03A6" },
            { L"Psi", L"\u03A8" }, { L"Omega", L"\u03A9" },
            { L"times", L"\u00D7" }, { L"div", L"\u00F7" }, { L"pm", L"\u00B1" },
            { L"mp", L"\u2213" }, { L"cdot", L"\u00B7" }, { L"ast", L"\u2217" },
            { L"leq", L"\u2264" }, { L"le", L"\u2264" }, { L"geq", L"\u2265" },
            { L"ge", L"\u2265" }, { L"neq", L"\u2260" }, { L"ne", L"\u2260" },
            { L"approx", L"\u2248" }, { L"equiv", L"\u2261" }, { L"sim", L"\u223C" },
            { L"simeq", L"\u2243" }, { L"propto", L"\u221D" }, { L"infty", L"\u221E" },
            { L"partial", L"\u2202" }, { L"nabla", L"\u2207" }, { L"sum", L"\u2211" },
            { L"prod", L"\u220F" }, { L"int", L"\u222B" }, { L"iint", L"\u222C" },
            { L"iiint", L"\u222D" }, { L"oint", L"\u222E" }, { L"in", L"\u2208" },
            { L"notin", L"\u2209" }, { L"subset", L"\u2282" }, { L"subseteq", L"\u2286" },
            { L"supset", L"\u2283" }, { L"supseteq", L"\u2287" }, { L"cup", L"\u222A" },
            { L"cap", L"\u2229" }, { L"forall", L"\u2200" }, { L"exists", L"\u2203" },
            { L"emptyset", L"\u2205" }, { L"varnothing", L"\u2205" }, { L"to", L"\u2192" },
            { L"rightarrow", L"\u2192" }, { L"leftarrow", L"\u2190" },
            { L"leftrightarrow", L"\u2194" }, { L"Rightarrow", L"\u21D2" },
            { L"Leftarrow", L"\u21D0" }, { L"Leftrightarrow", L"\u21D4" },
            { L"implies", L"\u27F9" }, { L"iff", L"\u27FA" }, { L"angle", L"\u2220" },
            { L"perp", L"\u22A5" }, { L"parallel", L"\u2225" }, { L"degree", L"\u00B0" },
            { L"circ", L"\u2218" }, { L"cdots", L"\u22EF" }, { L"ldots", L"\u2026" },
            { L"dots", L"\u2026" }, { L"prime", L"\u2032" }, { L"hbar", L"\u210F" },
            { L"ell", L"\u2113" }, { L"Re", L"\u211C" }, { L"Im", L"\u2111" },
            { L"therefore", L"\u2234" }, { L"because", L"\u2235" }
        };

        const SymbolEntry kFunctions[] = {
            { L"sin", L"sin" }, { L"cos", L"cos" }, { L"tan", L"tan" },
            { L"cot", L"cot" }, { L"sec", L"sec" }, { L"csc", L"csc" },
            { L"arcsin", L"arcsin" }, { L"arccos", L"arccos" }, { L"arctan", L"arctan" },
            { L"sinh", L"sinh" }, { L"cosh", L"cosh" }, { L"tanh", L"tanh" },
            { L"log", L"log" }, { L"ln", L"ln" }, { L"lg", L"lg" },
            { L"exp", L"exp" }, { L"lim", L"lim" }, { L"max", L"max" },
            { L"min", L"min" }, { L"sup", L"sup" }, { L"inf", L"inf" },
            { L"det", L"det" }, { L"dim", L"dim" }, { L"gcd", L"gcd" }
        };

        const wchar_t* Lookup(const wchar_t* name, const SymbolEntry* entries, std::size_t count)
        {
            for (std::size_t i = 0; i < count; ++i)
            {
                if (std::wcscmp(name, entries[i].name) == 0)
                {
                    return entries[i].symbol;
                }
            }
            return nullptr;
        }

        wchar_t SuperscriptChar(wchar_t ch)
        {
            switch (ch)
            {
            case L'0': return L'\u2070'; case L'1': return L'\u00B9';
            case L'2': return L'\u00B2'; case L'3': return L'\u00B3';
            case L'4': return L'\u2074'; case L'5': return L'\u2075';
            case L'6': return L'\u2076'; case L'7': return L'\u2077';
            case L'8': return L'\u2078'; case L'9': return L'\u2079';
            case L'+': return L'\u207A'; case L'-': return L'\u207B';
            case L'=': return L'\u207C'; case L'(': return L'\u207D';
            case L')': return L'\u207E'; case L'n': return L'\u207F';
            case L'i': return L'\u2071'; case L'a': return L'\u1D43';
            case L'b': return L'\u1D47'; case L'c': return L'\u1D9C';
            case L'd': return L'\u1D48'; case L'e': return L'\u1D49';
            case L'f': return L'\u1DA0'; case L'g': return L'\u1D4D';
            case L'h': return L'\u02B0'; case L'j': return L'\u02B2';
            case L'k': return L'\u1D4F'; case L'l': return L'\u02E1';
            case L'm': return L'\u1D50'; case L'o': return L'\u1D52';
            case L'p': return L'\u1D56'; case L'r': return L'\u02B3';
            case L's': return L'\u02E2'; case L't': return L'\u1D57';
            case L'u': return L'\u1D58'; case L'v': return L'\u1D5B';
            case L'w': return L'\u02B7'; case L'x': return L'\u02E3';
            case L'y': return L'\u02B8'; case L'z': return L'\u1DBB';
            default: return 0;
            }
        }

        wchar_t SubscriptChar(wchar_t ch)
        {
            switch (ch)
            {
            case L'0': return L'\u2080'; case L'1': return L'\u2081';
            case L'2': return L'\u2082'; case L'3': return L'\u2083';
            case L'4': return L'\u2084'; case L'5': return L'\u2085';
            case L'6': return L'\u2086'; case L'7': return L'\u2087';
            case L'8': return L'\u2088'; case L'9': return L'\u2089';
            case L'+': return L'\u208A'; case L'-': return L'\u208B';
            case L'=': return L'\u208C'; case L'(': return L'\u208D';
            case L')': return L'\u208E'; case L'a': return L'\u2090';
            case L'e': return L'\u2091'; case L'h': return L'\u2095';
            case L'i': return L'\u1D62'; case L'j': return L'\u2C7C';
            case L'k': return L'\u2096'; case L'l': return L'\u2097';
            case L'm': return L'\u2098'; case L'n': return L'\u2099';
            case L'o': return L'\u2092'; case L'p': return L'\u209A';
            case L'r': return L'\u1D63'; case L's': return L'\u209B';
            case L't': return L'\u209C'; case L'u': return L'\u1D64';
            case L'v': return L'\u1D65'; case L'x': return L'\u2093';
            default: return 0;
            }
        }

        bool NeedsParentheses(const std::wstring& value)
        {
            if (value.empty())
            {
                return false;
            }
            for (wchar_t ch : value)
            {
                switch (ch)
                {
                case L' ': case L'+': case L'-': case L'\u2212': case L'\u00B1':
                case L'\u00D7': case L'\u00F7': case L'/': case L'=': case L'<':
                case L'>': case L'\u2264': case L'\u2265': case L'\u2260': case L',':
                case L';':
                    return true;
                default:
                    break;
                }
            }
            return false;
        }

        std::wstring ConvertScript(const std::wstring& content, bool superscript)
        {
            std::wstring compact;
            for (wchar_t ch : content)
            {
                if (ch != L' ' && ch != L'\t')
                {
                    compact.push_back(ch);
                }
            }
            std::wstring mapped;
            mapped.reserve(compact.size());
            bool complete = !compact.empty();
            for (wchar_t ch : compact)
            {
                const wchar_t converted = superscript ? SuperscriptChar(ch) : SubscriptChar(ch);
                if (converted == 0)
                {
                    complete = false;
                    break;
                }
                mapped.push_back(converted);
            }
            if (complete)
            {
                return mapped;
            }
            return (superscript ? L"^(" : L"_(") + compact + L")";
        }

        class LatexParser
        {
        public:
            explicit LatexParser(const std::wstring& source) : source_(source) {}

            std::wstring parse()
            {
                return parseExpression(false);
            }

        private:
            std::wstring parseExpression(bool stopAtBrace)
            {
                std::wstring result;
                bool pendingSpace = false;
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
                        pendingSpace = !result.empty();
                        ++pos_;
                        continue;
                    }
                    if (ch == L'^' || ch == L'_')
                    {
                        const bool superscript = ch == L'^';
                        ++pos_;
                        const std::wstring argument = parseAtom();
                        if (pendingSpace && !result.empty() && result.back() != L' ')
                        {
                            result.push_back(L' ');
                        }
                        pendingSpace = false;
                        result += ConvertScript(argument, superscript);
                        continue;
                    }
                    if (ch == L'&')
                    {
                        ++pos_;
                        pendingSpace = true;
                        continue;
                    }
                    if (ch == L'{')
                    {
                        ++pos_;
                        const std::wstring group = parseExpression(true);
                        if (pendingSpace && !result.empty() && result.back() != L' ')
                        {
                            result.push_back(L' ');
                        }
                        pendingSpace = false;
                        result += group;
                        continue;
                    }
                    if (ch == L'\\')
                    {
                        const std::wstring token = parseCommand();
                        if (token == L"\\")
                        {
                            // 换行命令：以分号空格代替，保持单行可读
                            if (!result.empty() && result.back() != L' ')
                            {
                                result += L" ; ";
                            }
                            pendingSpace = false;
                            continue;
                        }
                        if (pendingSpace && !result.empty() && result.back() != L' '
                            && !token.empty() && token.front() != L' ')
                        {
                            result.push_back(L' ');
                        }
                        pendingSpace = false;
                        result += token;
                        continue;
                    }
                    if (pendingSpace && !result.empty() && result.back() != L' ')
                    {
                        result.push_back(L' ');
                    }
                    pendingSpace = false;
                    result.push_back(ch);
                    ++pos_;
                }
                return result;
            }

            std::wstring parseAtom()
            {
                while (pos_ < source_.size()
                    && (source_[pos_] == L' ' || source_[pos_] == L'\t'))
                {
                    ++pos_;
                }
                if (pos_ >= source_.size())
                {
                    return {};
                }
                if (source_[pos_] == L'{')
                {
                    ++pos_;
                    return parseExpression(true);
                }
                if (source_[pos_] == L'\\')
                {
                    return parseCommand();
                }
                return std::wstring(1, source_[pos_++]);
            }

            std::wstring parseRawGroup()
            {
                while (pos_ < source_.size()
                    && (source_[pos_] == L' ' || source_[pos_] == L'\t'))
                {
                    ++pos_;
                }
                if (pos_ >= source_.size() || source_[pos_] != L'{')
                {
                    return parseAtom();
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

            std::wstring parseCommand()
            {
                // 当前位置为反斜杠
                ++pos_;
                if (pos_ >= source_.size())
                {
                    return L"\\";
                }
                if (!std::iswalpha(static_cast<wint_t>(source_[pos_])))
                {
                    const wchar_t symbol = source_[pos_++];
                    switch (symbol)
                    {
                    case L',': case L';': case L':': case L' ':
                        return L" ";
                    case L'!':
                        return L"";
                    case L'\\':
                        return L"\\";
                    case L'{': return L"{";
                    case L'}': return L"}";
                    case L'%': return L"%";
                    case L'#': return L"#";
                    case L'&': return L"&";
                    case L'_': return L"_";
                    case L'$': return L"$";
                    default: return std::wstring(1, symbol);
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
                    const std::wstring numerator = parseAtom();
                    const std::wstring denominator = parseAtom();
                    const std::wstring numText = NeedsParentheses(numerator)
                        ? L"(" + numerator + L")" : numerator;
                    const std::wstring denText = NeedsParentheses(denominator)
                        ? L"(" + denominator + L")" : denominator;
                    return numText + L"/" + denText;
                }
                if (name == L"sqrt")
                {
                    std::wstring index;
                    while (pos_ < source_.size()
                        && (source_[pos_] == L' ' || source_[pos_] == L'\t'))
                    {
                        ++pos_;
                    }
                    if (pos_ < source_.size() && source_[pos_] == L'[')
                    {
                        ++pos_;
                        const std::size_t start = pos_;
                        const std::size_t close = source_.find(L']', start);
                        if (close != std::wstring::npos)
                        {
                            index = source_.substr(start, close - start);
                            pos_ = close + 1;
                        }
                    }
                    const std::wstring body = parseAtom();
                    std::wstring prefix;
                    if (!index.empty())
                    {
                        prefix = ConvertScript(index, true);
                    }
                    const bool simple = body.size() == 1
                        || (body.size() >= 2 && body.front() == L'(' && body.back() == L')');
                    return prefix + L"\u221A" + (simple ? body : L"(" + body + L")");
                }
                if (name == L"text" || name == L"textrm" || name == L"mathrm"
                    || name == L"mathbf" || name == L"mathit" || name == L"operatorname"
                    || name == L"textbf" || name == L"textit")
                {
                    return parseRawGroup();
                }
                if (name == L"left" || name == L"right" || name == L"big"
                    || name == L"Big" || name == L"bigg" || name == L"Bigg")
                {
                    while (pos_ < source_.size()
                        && (source_[pos_] == L' ' || source_[pos_] == L'\t'))
                    {
                        ++pos_;
                    }
                    if (pos_ >= source_.size())
                    {
                        return {};
                    }
                    if (source_[pos_] == L'.')
                    {
                        ++pos_;
                        return {};
                    }
                    if (source_[pos_] == L'\\')
                    {
                        return parseCommand();
                    }
                    return std::wstring(1, source_[pos_++]);
                }
                if (name == L"quad" || name == L"qquad")
                {
                    return L"  ";
                }
                if (name == L"begin" || name == L"end")
                {
                    parseRawGroup();
                    return L"";
                }
                if (name == L"displaylines" || name == L"cases")
                {
                    return {};
                }
                if (const wchar_t* symbol = Lookup(name.c_str(), kSymbols,
                    sizeof(kSymbols) / sizeof(kSymbols[0])))
                {
                    return symbol;
                }
                if (const wchar_t* function = Lookup(name.c_str(), kFunctions,
                    sizeof(kFunctions) / sizeof(kFunctions[0])))
                {
                    return function;
                }
                return name;
            }

            const std::wstring& source_;
            std::size_t pos_ = 0;
        };
    }

    std::wstring renderLatexFormula(const std::string& utf8Latex)
    {
        if (utf8Latex.empty())
        {
            return {};
        }
        const std::wstring source = text::utf8ToWide(utf8Latex);
        LatexParser parser(source);
        std::wstring rendered = parser.parse();
        // 去除首尾空白
        const std::size_t first = rendered.find_first_not_of(L" \t");
        if (first == std::wstring::npos)
        {
            return {};
        }
        const std::size_t last = rendered.find_last_not_of(L" \t");
        return rendered.substr(first, last - first + 1);
    }

    bool lookupLatexMathSymbol(const std::wstring& command, std::wstring& symbol,
        bool& italicSymbol, bool& bigOperator, bool& limitsAbove)
    {
        italicSymbol = false;
        bigOperator = false;
        limitsAbove = false;
        symbol.clear();
        if (command.empty())
        {
            return false;
        }
        if (const wchar_t* found = Lookup(command.c_str(), kSymbols,
            sizeof(kSymbols) / sizeof(kSymbols[0])))
        {
            symbol = found;
            if (!symbol.empty())
            {
                const wchar_t first = symbol.front();
                italicSymbol = (first >= 0x03B1 && first <= 0x03C9);
            }
            if (command == L"sum" || command == L"prod" || command == L"bigcup"
                || command == L"bigcap")
            {
                bigOperator = true;
                limitsAbove = true;
            }
            else if (command == L"int" || command == L"iint" || command == L"iiint"
                || command == L"oint")
            {
                bigOperator = true;
                limitsAbove = false;
            }
            return true;
        }
        if (const wchar_t* found = Lookup(command.c_str(), kFunctions,
            sizeof(kFunctions) / sizeof(kFunctions[0])))
        {
            symbol = found;
            italicSymbol = false;
            return true;
        }
        return false;
    }

    LatexMathValidation validateLatexMath(const std::string& utf8Latex)
    {
        LatexMathValidation result;
        const std::wstring text = text::utf8ToWide(utf8Latex);
        std::size_t first = 0;
        while (first < text.size() && (text[first] == L' ' || text[first] == L'\t'
            || text[first] == L'\r' || text[first] == L'\n'))
        {
            ++first;
        }
        std::size_t last = text.size();
        while (last > first && (text[last - 1] == L' ' || text[last - 1] == L'\t'
            || text[last - 1] == L'\r' || text[last - 1] == L'\n'))
        {
            --last;
        }
        if (first >= last)
        {
            result.valid = false;
            result.message = L"公式不能为空。";
            return result;
        }

        const auto isStructuralCommand = [](const std::wstring& name)
        {
            static const wchar_t* const commands[] = {
                L"frac", L"dfrac", L"tfrac", L"sqrt", L"text", L"textrm", L"textbf",
                L"textit", L"mathrm", L"mathbf", L"mathit", L"operatorname", L"left",
                L"right", L"big", L"Big", L"bigg", L"Bigg", L"bigl", L"bigr",
                L"quad", L"qquad", L"begin", L"end"
            };
            for (const wchar_t* command : commands)
            {
                if (name == command)
                {
                    return true;
                }
            }
            return false;
        };

        std::vector<int> braceLines;
        int line = 1;
        std::wstring warning;
        for (std::size_t i = first; i < last; ++i)
        {
            const wchar_t ch = text[i];
            if (ch == L'\n')
            {
                ++line;
                continue;
            }
            if (ch == L'\\')
            {
                if (i + 1 >= last)
                {
                    result.valid = false;
                    result.message = L"第 " + std::to_wstring(line) + L" 行：反斜杠后缺少命令名。";
                    return result;
                }
                const wchar_t next = text[++i];
                if (!std::iswalpha(static_cast<wint_t>(next)))
                {
                    if (next == L'\n')
                    {
                        ++line;
                    }
                    continue;
                }
                std::wstring name;
                while (i < last && std::iswalpha(static_cast<wint_t>(text[i])))
                {
                    name.push_back(text[i]);
                    ++i;
                }
                --i;
                std::wstring symbol;
                bool italicSymbol = false;
                bool bigOperator = false;
                bool limitsAbove = false;
                if (!isStructuralCommand(name)
                    && !lookupLatexMathSymbol(name, symbol, italicSymbol, bigOperator, limitsAbove)
                    && warning.empty())
                {
                    warning = L"第 " + std::to_wstring(line) + L" 行：暂不支持命令 \\"
                        + name + L"，将按文字显示。";
                }
                continue;
            }
            if (ch == L'{')
            {
                braceLines.push_back(line);
                continue;
            }
            if (ch == L'}')
            {
                if (braceLines.empty())
                {
                    result.valid = false;
                    result.message = L"第 " + std::to_wstring(line) + L" 行：多余的右花括号 }。";
                    return result;
                }
                braceLines.pop_back();
                continue;
            }
            if (ch == L'^' || ch == L'_')
            {
                std::size_t next = i + 1;
                while (next < last && (text[next] == L' ' || text[next] == L'\t'))
                {
                    ++next;
                }
                if (next >= last || text[next] == L'}' || text[next] == L'^'
                    || text[next] == L'_')
                {
                    result.valid = false;
                    result.message = L"第 " + std::to_wstring(line)
                        + L" 行：上下标缺少内容。";
                    return result;
                }
            }
        }
        if (!braceLines.empty())
        {
            result.valid = false;
            result.message = L"第 " + std::to_wstring(braceLines.back())
                + L" 行：缺少右花括号 }。";
            return result;
        }
        result.message = warning;
        return result;
    }
}
