#include "EditorHost.h"
#include <uxtheme.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <regex>
#include <utility>
#include <vector>

#include <commctrl.h>

#include "Scintilla.h"
#include "SciLexer.h"
#include "ILexer.h"
#include "Lexilla.h"

#include "core/MarkdownListService.h"
#include "core/TextUtils.h"

#include "AppFonts.h"

#undef min
#undef max

namespace easypad
{
    namespace
    {
        int RgbaColor(int rgb, int alpha)
        {
            return (rgb & 0x00FFFFFF) | ((alpha & 0xFF) << 24);
        }

        /** @brief 按比例把 COLORREF 颜色从 from 混向 to（0 保持 from，1 变为 to）。 */
        int BlendColor(int from, int to, float amount)
        {
            const float t = std::clamp(amount, 0.0f, 1.0f);
            const auto mix = [t](int a, int b)
            {
                return static_cast<int>(std::lround(a + (b - a) * t));
            };
            const int red = mix(from & 0xFF, to & 0xFF);
            const int green = mix((from >> 8) & 0xFF, (to >> 8) & 0xFF);
            const int blue = mix((from >> 16) & 0xFF, (to >> 16) & 0xFF);
            return red | (green << 8) | (blue << 16);
        }

        /** @brief 按主题色生成抗锯齿折线箭头标记，效果接近 VS Code 的折叠箭头。 */
        void DefineFoldChevronMarker(HWND sciWindow, int marker, bool expanded, int rgb)
        {
            constexpr int kSize = 16;
            constexpr float kHalfStroke = 0.85f;
            const float red = static_cast<float>(GetRValue(rgb));
            const float green = static_cast<float>(GetGValue(rgb));
            const float blue = static_cast<float>(GetBValue(rgb));

            const auto distanceToSegment = [](float px, float py,
                float ax, float ay, float bx, float by)
            {
                const float dx = bx - ax;
                const float dy = by - ay;
                const float lengthSq = dx * dx + dy * dy;
                const float t = lengthSq > 0.0f
                    ? std::clamp(((px - ax) * dx + (py - ay) * dy) / lengthSq, 0.0f, 1.0f)
                    : 0.0f;
                const float cx = ax + t * dx;
                const float cy = ay + t * dy;
                return std::hypot(px - cx, py - cy);
            };

            const float ax = expanded ? 4.0f : 5.5f;
            const float ay = expanded ? 5.5f : 4.0f;
            const float bx = expanded ? 8.0f : 10.0f;
            const float by = expanded ? 10.0f : 8.0f;
            const float cx = expanded ? 12.0f : 5.5f;
            const float cy = expanded ? 5.5f : 12.0f;

            unsigned char pixels[kSize * kSize * 4] = {};
            for (int y = 0; y < kSize; ++y)
            {
                for (int x = 0; x < kSize; ++x)
                {
                    const float px = static_cast<float>(x) + 0.5f;
                    const float py = static_cast<float>(y) + 0.5f;
                    const float distance = std::min(
                        distanceToSegment(px, py, ax, ay, bx, by),
                        distanceToSegment(px, py, bx, by, cx, cy));
                    const float alpha = std::clamp(kHalfStroke + 0.5f - distance, 0.0f, 1.0f);
                    const int offset = (y * kSize + x) * 4;
                    pixels[offset] = static_cast<unsigned char>(red + 0.5f);
                    pixels[offset + 1] = static_cast<unsigned char>(green + 0.5f);
                    pixels[offset + 2] = static_cast<unsigned char>(blue + 0.5f);
                    pixels[offset + 3] = static_cast<unsigned char>(alpha * 255.0f + 0.5f);
                }
            }

            SendMessageW(sciWindow, SCI_RGBAIMAGESETWIDTH, kSize, 0);
            SendMessageW(sciWindow, SCI_RGBAIMAGESETHEIGHT, kSize, 0);
            SendMessageW(sciWindow, SCI_RGBAIMAGESETSCALE, 100, 0);
            SendMessageW(sciWindow, SCI_MARKERDEFINERGBAIMAGE, marker,
                reinterpret_cast<LPARAM>(pixels));
        }

        /** @brief 折叠箭头悬浮底占用的独立 marker 编号（避开 21..24 历史标记与 25..31 折叠标记）。 */
        constexpr int kFoldHoverMarker = 20;

        /** @brief 生成 VS Code 风格折叠悬浮底：16×16 抗锯齿中性圆角方块（半透明）。 */
        void DefineFoldHoverMarker(HWND sciWindow, int marker, int rgb, float opacity)
        {
            constexpr int kSize = 16;
            const float red = static_cast<float>(GetRValue(rgb));
            const float green = static_cast<float>(GetGValue(rgb));
            const float blue = static_cast<float>(GetBValue(rgb));
            const float center = kSize * 0.5f;
            const float halfExtent = 7.0f;
            const float radius = 4.0f;

            unsigned char pixels[kSize * kSize * 4] = {};
            for (int y = 0; y < kSize; ++y)
            {
                for (int x = 0; x < kSize; ++x)
                {
                    const float px = static_cast<float>(x) + 0.5f;
                    const float py = static_cast<float>(y) + 0.5f;
                    const float qx = std::abs(px - center) - (halfExtent - radius);
                    const float qy = std::abs(py - center) - (halfExtent - radius);
                    const float distance = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f))
                        + std::min(std::max(qx, qy), 0.0f) - radius;
                    const float coverage = std::clamp(0.5f - distance, 0.0f, 1.0f);
                    const int offset = (y * kSize + x) * 4;
                    pixels[offset] = static_cast<unsigned char>(red + 0.5f);
                    pixels[offset + 1] = static_cast<unsigned char>(green + 0.5f);
                    pixels[offset + 2] = static_cast<unsigned char>(blue + 0.5f);
                    pixels[offset + 3] = static_cast<unsigned char>(
                        coverage * opacity * 255.0f + 0.5f);
                }
            }

            SendMessageW(sciWindow, SCI_RGBAIMAGESETWIDTH, kSize, 0);
            SendMessageW(sciWindow, SCI_RGBAIMAGESETHEIGHT, kSize, 0);
            SendMessageW(sciWindow, SCI_RGBAIMAGESETSCALE, 100, 0);
            SendMessageW(sciWindow, SCI_MARKERDEFINERGBAIMAGE, marker,
                reinterpret_cast<LPARAM>(pixels));
        }

        /** @brief 换行匹配模式下把查询中的字面量 \n 转为实际换行。 */
        std::string ExpandSearchQuery(const std::string& query, bool newlineMode)
        {
            if (!newlineMode)
            {
                return query;
            }
            std::string expanded;
            expanded.reserve(query.size());
            for (std::size_t i = 0; i < query.size(); ++i)
            {
                if (query[i] == '\\' && i + 1 < query.size() && query[i + 1] == 'n')
                {
                    expanded.push_back('\n');
                    ++i;
                }
                else
                {
                    expanded.push_back(query[i]);
                }
            }
            return expanded;
        }

        bool EqualsAsciiIgnoreCase(const std::string& left, const std::string& right)
        {
            if (left.size() != right.size())
            {
                return false;
            }
            for (std::size_t i = 0; i < left.size(); ++i)
            {
                const unsigned char a = static_cast<unsigned char>(left[i]);
                const unsigned char b = static_cast<unsigned char>(right[i]);
                if (std::tolower(a) != std::tolower(b))
                {
                    return false;
                }
            }
            return true;
        }

        std::size_t MapPosition(const std::vector<TextChange>& changes, std::size_t position)
        {
            std::size_t delta = 0;
            for (const TextChange& change : changes)
            {
                if (position < change.from)
                {
                    break;
                }
                if (position >= change.to)
                {
                    delta += change.insert.size() - (change.to - change.from);
                }
                else
                {
                    return change.from + delta + change.insert.size();
                }
            }
            return position + delta;
        }

        const char* LexerName(TextLanguage language)
        {
            const syntax::LanguageDefinition* definition = syntax::FindLanguage(language);
            return definition != nullptr ? definition->lexer : "null";
        }
    }

    EditorHost::EditorHost(ZufyUI::Window& window, Callbacks callbacks)
        : window_(&window), callbacks_(std::move(callbacks))
    {
        CreateScintilla();
        if (sciWindow_ == nullptr)
        {
            return;
        }

        hostWindow_ = view_->GetHostHwnd();
        SetWindowSubclass(hostWindow_, &EditorHost::SubclassProc, kSubclassId,
            reinterpret_cast<DWORD_PTR>(this));
        SetWindowSubclass(sciWindow_, &EditorHost::InputSubclassProc, kInputSubclassId,
            reinterpret_cast<DWORD_PTR>(this));

        ConfigureEditor();
        ApplyTheme(EditorThemeId::LIGHT);
        SetLanguage(TextLanguage::PLAIN_TEXT);
    }

    EditorHost::~EditorHost()
    {
        if (sciWindow_ != nullptr)
        {
            RemoveWindowSubclass(sciWindow_, &EditorHost::InputSubclassProc, kInputSubclassId);
        }
        if (hostWindow_ != nullptr)
        {
            KillTimer(hostWindow_, kContentTimerId);
            KillTimer(hostWindow_, kValidationTimerId);
            KillTimer(hostWindow_, kSessionTimerId);
            KillTimer(hostWindow_, kPreviewTimerId);
            previewTimerPending_ = false;
            RemoveWindowSubclass(hostWindow_, &EditorHost::SubclassProc, kSubclassId);
        }

        view_.reset();
        hostWindow_ = nullptr;
        sciWindow_ = nullptr;
    }

    void EditorHost::CreateScintilla()
    {
        if (window_ == nullptr || window_->GetHwnd() == nullptr)
        {
            return;
        }

        Scintilla_RegisterClasses(GetModuleHandleW(nullptr));

        view_ = std::make_shared<ZufyUI::HwndView>(window_->GetHwnd(), true);
        const HWND host = view_->GetHostHwnd();
        if (host == nullptr)
        {
            view_.reset();
            return;
        }

        sciWindow_ = CreateWindowExW(0, L"Scintilla", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPCHILDREN,
            0, 0, 320, 240, host, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (sciWindow_ == nullptr)
        {
            view_.reset();
            return;
        }

        view_->SetContentHwnd(sciWindow_, true);
        view_->SetOnBoundsChanged([this](HWND, int width, int height)
        {
            displayLineCacheValid_ = false;   // 宽度变化会改变换行结果
            if (sciWindow_ != nullptr && width > 0 && height > 0)
            {
                SetWindowPos(sciWindow_, nullptr, 0, 0, width, height,
                    SWP_NOZORDER | SWP_NOACTIVATE);
                ApplyWrapLayout();   // 列宽换行依赖实际视口宽度
            }
        });
    }

    void EditorHost::ConfigureEditor()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        SendMessageW(sciWindow_, SCI_SETCODEPAGE, SC_CP_UTF8, 0);
        SendMessageW(sciWindow_, SCI_SETEOLMODE, SC_EOL_LF, 0);
        // 代码文件始终走原生 Scintilla 展示；默认先按代码基线配置，
        // SetLanguage 会再按 JSON/YAML/Markdown 等语言覆盖缩进宽度。
        SendMessageW(sciWindow_, SCI_SETTABWIDTH, 4, 0);
        SendMessageW(sciWindow_, SCI_SETUSETABS, 0, 0);
        SendMessageW(sciWindow_, SCI_SETINDENT, 4, 0);
        SendMessageW(sciWindow_, SCI_SETTABINDENTS, TRUE, 0);
        SendMessageW(sciWindow_, SCI_SETBACKSPACEUNINDENTS, TRUE, 0);
        SendMessageW(sciWindow_, SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
        SendMessageW(sciWindow_, SCI_SETMARGINWIDTHN, 0, 40);
        SendMessageW(sciWindow_, SCI_SETMARGINWIDTHN, 1, 0);
        // 行号右侧保留窄折叠边距：参考 VS Code 使用向右/向下箭头指示折叠状态，不绘制连接线；
        // 这里先定义内置箭头作为兜底，SetDefaultStyles 会按主题色生成平滑箭头图像。
        SendMessageW(sciWindow_, SCI_SETMARGINTYPEN, 2, SC_MARGIN_SYMBOL);
        // 折叠标记 + 悬浮圆角底 marker（鼠标经过折叠箭头时显示 VS Code 风格底色）。
        SendMessageW(sciWindow_, SCI_SETMARGINMASKN, 2,
            static_cast<LPARAM>(static_cast<unsigned int>(SC_MASK_FOLDERS)
                | (1u << kFoldHoverMarker)));
        SendMessageW(sciWindow_, SCI_SETMARGINWIDTHN, 2, 16);
        SendMessageW(sciWindow_, SCI_SETMARGINSENSITIVEN, 2, TRUE);
        SendMessageW(sciWindow_, SCI_SETAUTOMATICFOLD,
            SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CLICK | SC_AUTOMATICFOLD_CHANGE, 0);
        SendMessageW(sciWindow_, SCI_MARKERDEFINE, SC_MARKNUM_FOLDEROPEN, SC_MARK_ARROWDOWN);
        SendMessageW(sciWindow_, SCI_MARKERDEFINE, SC_MARKNUM_FOLDER, SC_MARK_ARROW);
        SendMessageW(sciWindow_, SCI_MARKERDEFINE, SC_MARKNUM_FOLDERSUB, SC_MARK_EMPTY);
        SendMessageW(sciWindow_, SCI_MARKERDEFINE, SC_MARKNUM_FOLDERTAIL, SC_MARK_EMPTY);
        SendMessageW(sciWindow_, SCI_MARKERDEFINE, SC_MARKNUM_FOLDEREND, SC_MARK_EMPTY);
        SendMessageW(sciWindow_, SCI_MARKERDEFINE, SC_MARKNUM_FOLDEROPENMID, SC_MARK_EMPTY);
        SendMessageW(sciWindow_, SCI_MARKERDEFINE, SC_MARKNUM_FOLDERMIDTAIL, SC_MARK_EMPTY);
        // 代码区域左右内边距默认 8 / 16 px，SetDefaultStyles 会按用户设置重新应用。
        SendMessageW(sciWindow_, SCI_SETMARGINLEFT, 1, 8);
        SendMessageW(sciWindow_, SCI_SETMARGINRIGHT, 1, 16);
        SendMessageW(sciWindow_, SCI_SETCARETLINEVISIBLE, TRUE, 0);
        SendMessageW(sciWindow_, SCI_SETCARETLINEVISIBLEALWAYS, TRUE, 0);
        SendMessageW(sciWindow_, SCI_SETCARETLINEFRAME, 0, 0);
        SendMessageW(sciWindow_, SCI_SETCARETLINEHIGHLIGHTSUBLINE, FALSE, 0);
        SendMessageW(sciWindow_, SCI_SETCARETSTYLE, CARETSTYLE_LINE, 0);
        SendMessageW(sciWindow_, SCI_BRACEHIGHLIGHTINDICATOR, TRUE, 3);
        SendMessageW(sciWindow_, SCI_BRACEBADLIGHTINDICATOR, TRUE, 4);
        SendMessageW(sciWindow_, SCI_SETMULTIPLESELECTION, TRUE, 0);
        SendMessageW(sciWindow_, SCI_SETADDITIONALSELECTIONTYPING, TRUE, 0);
        SendMessageW(sciWindow_, SCI_SETEXTRAASCENT, 2, 0);
        SendMessageW(sciWindow_, SCI_SETEXTRADESCENT, 2, 0);
        SendMessageW(sciWindow_, SCI_SETWRAPVISUALFLAGS, SC_WRAPVISUALFLAG_END, 0);
        SendMessageW(sciWindow_, SCI_SETSCROLLWIDTHTRACKING, TRUE, 0);
        // 纵向滚动条改由 ZufyUI 绘制，与预览侧保持一致的宽度/颜色/圆角与交互。
        SendMessageW(sciWindow_, SCI_SETVSCROLLBAR, FALSE, 0);
        SendMessageW(sciWindow_, SCI_SETINDICATORCURRENT, 0, 0);
        SendMessageW(sciWindow_, SCI_INDICSETSTYLE, 0, INDIC_SQUIGGLE);
        SendMessageW(sciWindow_, SCI_INDICSETUNDER, 0, TRUE);
        SendMessageW(sciWindow_, SCI_INDICSETSTYLE, 1, INDIC_SQUIGGLE);
        SendMessageW(sciWindow_, SCI_INDICSETUNDER, 1, TRUE);
        SendMessageW(sciWindow_, SCI_SETWRAPMODE, SC_WRAP_NONE, 0);
        SendMessageW(sciWindow_, SCI_SETIDLESTYLING, SC_IDLESTYLING_ALL, 0);
    }

    void EditorHost::SetLanguage(TextLanguage language)
    {
        language_ = language;
        if (sciWindow_ == nullptr)
        {
            return;
        }
        ClearFoldHover();

        ILexer5* lexer = ::CreateLexer(LexerName(language));
        if (lexer == nullptr)
        {
            lexer = ::CreateLexer("null");
        }
        metadataStyleRules_.clear();
        if (lexer != nullptr)
        {
            CollectMetadataStyles(*lexer);
        }
        SendMessageW(sciWindow_, SCI_SETILEXER, 0, reinterpret_cast<sptr_t>(lexer));
        ApplyLanguageRules();
        // 换行模式来自代码展示设置：默认 No Wrap 保留源码真实换行，长行交给横向滚动。
        ApplyWrapLayout();
        ApplyColors();
        Recolourize();
    }

    void EditorHost::CollectMetadataStyles(Scintilla::ILexer5& lexer)
    {
        const int styleCount = lexer.NamedStyles();
        for (int style = 0; style < styleCount; ++style)
        {
            const char* name = lexer.NameOfStyle(style);
            const char* tags = lexer.TagsOfStyle(style);
            std::string text = name != nullptr ? name : "";
            text.push_back(' ');
            if (tags != nullptr)
            {
                text += tags;
            }
            std::transform(text.begin(), text.end(), text.begin(),
                [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

            StyleRule rule;
            rule.style = style;
            const bool comment = text.find("comment") != std::string::npos;
            const bool error = text.find("error") != std::string::npos
                || text.find("eol") != std::string::npos;
            const bool keyword = text.find("keyword") != std::string::npos;
            const bool type = text.find("datatype") != std::string::npos
                || text.find("type") != std::string::npos
                || text.find("class") != std::string::npos;
            const bool number = text.find("number") != std::string::npos
                || text.find("numeric") != std::string::npos;
            const bool string = text.find("string") != std::string::npos
                || text.find("character") != std::string::npos
                || text.find("literal") != std::string::npos;
            const bool op = text.find("operator") != std::string::npos
                || text.find("symbol") != std::string::npos;
            const bool function = text.find("function") != std::string::npos;
            const bool property = text.find("preprocessor") != std::string::npos
                || text.find("macro") != std::string::npos
                || text.find("directive") != std::string::npos
                || text.find("attribute") != std::string::npos
                || text.find("decorator") != std::string::npos
                || text.find("identifier") != std::string::npos
                || text.find("variable") != std::string::npos
                || text.find("property") != std::string::npos
                || text.find("label") != std::string::npos;

            if (comment)
            {
                rule.role = StyleRole::COMMENT;
                rule.italic = true;
            }
            else if (error)
            {
                rule.role = StyleRole::ERROR_STYLE;
                rule.bold = true;
            }
            else if (keyword || text.find("tag") != std::string::npos)
            {
                rule.role = StyleRole::KEYWORD;
                rule.bold = keyword;
            }
            else if (type)
            {
                rule.role = StyleRole::TYPE;
            }
            else if (number)
            {
                rule.role = StyleRole::NUMBER;
            }
            else if (string)
            {
                rule.role = StyleRole::STRING;
            }
            else if (op)
            {
                rule.role = StyleRole::OPERATOR;
            }
            else if (function)
            {
                rule.role = StyleRole::FUNCTION;
            }
            else if (property)
            {
                rule.role = StyleRole::PROPERTY;
            }
            else
            {
                continue;
            }
            metadataStyleRules_.push_back(rule);
        }
    }

    void EditorHost::ApplyStyleRule(const StyleRule& rule)
    {
        int color = palette_.foreground;
        switch (rule.role)
        {
        case StyleRole::COMMENT:
            color = palette_.comment;
            break;
        case StyleRole::KEYWORD:
            color = palette_.keyword;
            break;
        case StyleRole::TYPE:
            color = palette_.type != 0 ? palette_.type : palette_.property;
            break;
        case StyleRole::CONTROL:
            color = palette_.control != 0 ? palette_.control : palette_.keyword;
            break;
        case StyleRole::FUNCTION:
            color = palette_.function != 0 ? palette_.function : palette_.property;
            break;
        case StyleRole::STRING:
            color = palette_.string;
            break;
        case StyleRole::NUMBER:
            color = palette_.number;
            break;
        case StyleRole::OPERATOR:
            color = palette_.op;
            break;
        case StyleRole::ERROR_STYLE:
            color = palette_.error;
            break;
        case StyleRole::LINK:
            color = palette_.link;
            break;
        case StyleRole::PROPERTY:
        default:
            color = palette_.property;
            break;
        }
        ApplyStyle(rule.style, color, rule.bold, rule.italic);
    }

    void EditorHost::SetCodeHighlightSettings(const syntax::SyntaxHighlightSettings& settings,
        const std::string& resolvedCodeFont)
    {
        highlightSettings_ = settings;
        codeFontFamily_ = resolvedCodeFont;
        codeFontSize_ = syntax::ClampCodeFontSize(settings.codeFontSize);
        wrapMode_ = static_cast<syntax::WrapMode>(std::clamp(settings.wrapMode, 0, 2));
        if (sciWindow_ == nullptr)
        {
            return;
        }

        ApplyLanguageRules();
        ApplyColors();
        Recolourize();
    }

    void EditorHost::ApplyLanguageRules()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        const auto setProperty = [this](const char* key, const char* value)
        {
            SendMessageW(sciWindow_, SCI_SETPROPERTY, reinterpret_cast<WPARAM>(key),
                reinterpret_cast<LPARAM>(value));
        };
        const auto setWords = [this](int list, const std::string& words)
        {
            SendMessageW(sciWindow_, SCI_SETKEYWORDS, static_cast<WPARAM>(list),
                reinterpret_cast<LPARAM>(words.c_str()));
        };
        const auto merge = [](const std::string& first, const std::string& second)
        {
            if (first.empty())
            {
                return second;
            }
            if (second.empty())
            {
                return first;
            }
            return first + " " + second;
        };
        const auto lower = [](const std::string& text)
        {
            std::string result = text;
            std::transform(result.begin(), result.end(), result.begin(),
                [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            return result;
        };

        // 缩进规则：用户指定 Tab 宽度时优先；否则跟随语言默认（Go 用 Tab，JS/TS/HTML/CSS 等 2 空格）。
        const bool codeDocument = syntax::IsCodeLanguage(language_);
        const int indentWidth = highlightSettings_.tabSize > 0
            ? highlightSettings_.tabSize : syntax::IndentWidth(language_);
        const bool useTabs = syntax::UseTabs(language_) || !highlightSettings_.insertSpaces;
        SendMessageW(sciWindow_, SCI_SETTABWIDTH, indentWidth, 0);
        SendMessageW(sciWindow_, SCI_SETINDENT, indentWidth, 0);
        SendMessageW(sciWindow_, SCI_SETUSETABS, useTabs ? 1 : 0, 0);
        SendMessageW(sciWindow_, SCI_SETINDENTATIONGUIDES,
            codeDocument && highlightSettings_.indentGuides ? SC_IV_LOOKBOTH : SC_IV_NONE, 0);
        setProperty("fold", codeDocument ? "1" : "0");
        if (codeDocument)
        {
            setProperty("fold.compact", "0");
            setProperty("fold.comment", "1");
            setProperty("fold.html", "1");
        }

        syntax::SyntaxRuleOverrides overrides;
        const auto found = highlightSettings_.rules.find(syntax::LanguageId(language_));
        if (found != highlightSettings_.rules.end())
        {
            overrides = found->second;
        }
        const syntax::SyntaxRuleSet rules = syntax::MergeRules(language_, overrides);
        const std::string keywords = syntax::JoinWordList(rules.keywords);
        const std::string types = syntax::JoinWordList(rules.types);
        const std::string control = syntax::JoinWordList(rules.controlFlow);
        const std::string primary = merge(keywords, control);
        const std::string everything = merge(primary, types);
        const std::string lexer = LexerName(language_);

        if (lexer == "cpp")
        {
            const bool cLikePreprocessor = language_ == TextLanguage::C
                || language_ == TextLanguage::CPP
                || language_ == TextLanguage::OBJECTIVE_C;
            setProperty("lexer.cpp.enable.preprocessor", cLikePreprocessor ? "1" : "0");
            setProperty("lexer.cpp.escape.sequence", "1");
            if (language_ == TextLanguage::JAVASCRIPT
                || language_ == TextLanguage::TYPESCRIPT)
            {
                setProperty("lexer.cpp.allow.dollars", "1");
                setProperty("lexer.cpp.backquoted.strings", "2");
            }
            else if (language_ == TextLanguage::GO)
            {
                setProperty("lexer.cpp.backquoted.strings", "1");
            }
            setWords(0, keywords);
            setWords(1, types);
            setWords(3, control);
        }
        else if (lexer == "cil")
        {
            setWords(0, keywords);
            setWords(1, types);
            setWords(2, control);
        }
        else if (lexer == "python")
        {
            setWords(0, primary);
            setWords(1, types);
        }
        else if (lexer == "rust")
        {
            setWords(0, keywords);
            setWords(1, types);
            setWords(2, control);
        }
        else if (lexer == "d")
        {
            setWords(0, keywords);
            setWords(1, control);
            setWords(3, types);
        }
        else if (lexer == "json")
        {
            if (language_ == TextLanguage::JSON5)
            {
                setProperty("lexer.json.allow.comments", "1");
                setProperty("lexer.json.escape.sequence", "1");
            }
            setWords(0, keywords);
        }
        else if (lexer == "yaml")
        {
            setWords(0, keywords);
        }
        else if (lexer == "css")
        {
            if (language_ == TextLanguage::SCSS)
            {
                setProperty("lexer.css.scss.language", "1");
            }
            setWords(0, keywords);
            setWords(2, keywords);
            setWords(3, keywords);
        }
        else if (lexer == "phpscript")
        {
            // LexHTML 的 PHP 词表位于索引 4。
            setWords(4, primary);
        }
        else if (lexer == "hypertext")
        {
            const auto joinAll = [&merge](const syntax::SyntaxRuleSet& ruleSet)
            {
                return merge(merge(syntax::JoinWordList(ruleSet.keywords),
                    syntax::JoinWordList(ruleSet.controlFlow)),
                    syntax::JoinWordList(ruleSet.types));
            };
            const syntax::SyntaxRuleSet html = syntax::BuiltinRules(TextLanguage::HTML);
            const syntax::SyntaxRuleSet vb = syntax::BuiltinRules(TextLanguage::VB);
            const syntax::SyntaxRuleSet py = syntax::BuiltinRules(TextLanguage::PYTHON);
            const syntax::SyntaxRuleSet php = syntax::BuiltinRules(TextLanguage::PHP);
            std::string jsWords = joinAll(syntax::BuiltinRules(TextLanguage::JAVASCRIPT));
            if (language_ == TextLanguage::JSP)
            {
                // LexHTML 将 ASP/JSP 脚本块按 JavaScript 词法处理，JSP 额外补入 Java 词表。
                jsWords = merge(jsWords, joinAll(syntax::BuiltinRules(TextLanguage::JAVA)));
            }
            if (language_ == TextLanguage::ASP)
            {
                // Classic ASP 默认脚本语言为 VBScript；显式 Language=JScript 仍由词法器识别。
                setProperty("asp.default.language", "2");
            }
            setWords(0, language_ == TextLanguage::HTML
                ? joinAll(html) : syntax::JoinWordList(html.keywords));
            setWords(1, jsWords);
            setWords(2, joinAll(vb));
            setWords(3, joinAll(py));
            setWords(4, joinAll(php));
        }
        else if (lexer == "xml")
        {
            // XML 标签和实体由词法器结构识别，无需词表。
        }
        else if (lexer == "ruby" || lexer == "perl" || lexer == "pascal"
            || lexer == "bash" || lexer == "makefile" || lexer == "props")
        {
            setWords(0, everything);
        }
        else if (lexer == "au3")
        {
            // LexAU3 将输入转为小写后查表，词表也必须保持小写。
            setWords(0, lower(primary));
            setWords(1, lower(types));
        }
        else
        {
            setWords(0, primary);
            setWords(1, types);
            if (language_ == TextLanguage::MSSQL)
            {
                setWords(4, types);
            }
        }
    }

    void EditorHost::Recolourize()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        // 大文件只同步着色当前可见区域，其余交给 Scintilla 空闲/按需增量着色，
        // 避免打开数 MB 源码时一次性遍历全文造成界面停顿。
        constexpr sptr_t kLargeFileThreshold = 2 * 1024 * 1024;
        const sptr_t length = static_cast<sptr_t>(SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        if (length <= kLargeFileThreshold)
        {
            SendMessageW(sciWindow_, SCI_COLOURISE, 0, static_cast<LPARAM>(-1));
        }
        else
        {
            const sptr_t lineCount = static_cast<sptr_t>(
                SendMessageW(sciWindow_, SCI_GETLINECOUNT, 0, 0));
            const sptr_t firstLine = static_cast<sptr_t>(
                SendMessageW(sciWindow_, SCI_GETFIRSTVISIBLELINE, 0, 0));
            const sptr_t visibleLines = static_cast<sptr_t>(
                SendMessageW(sciWindow_, SCI_LINESONSCREEN, 0, 0));
            const sptr_t lastLine = std::min(firstLine + std::max<sptr_t>(1, visibleLines),
                std::max<sptr_t>(0, lineCount - 1));
            const sptr_t start = static_cast<sptr_t>(
                SendMessageW(sciWindow_, SCI_POSITIONFROMLINE, static_cast<WPARAM>(firstLine), 0));
            const sptr_t end = static_cast<sptr_t>(
                SendMessageW(sciWindow_, SCI_GETLINEENDPOSITION, static_cast<WPARAM>(lastLine), 0));
            SendMessageW(sciWindow_, SCI_COLOURISE, static_cast<WPARAM>(start),
                static_cast<LPARAM>(end));
        }
        UpdateLineNumberMarginWidth();
        UpdateBraceHighlight();
    }

    void EditorHost::UpdateLineNumberMarginWidth()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        if (!highlightSettings_.showLineNumbers)
        {
            if (static_cast<int>(SendMessageW(sciWindow_, SCI_GETMARGINWIDTHN, 0, 0)) != 0)
            {
                SendMessageW(sciWindow_, SCI_SETMARGINWIDTHN, 0, 0);
            }
            return;
        }
        const int lineCount = std::max(1,
            static_cast<int>(SendMessageW(sciWindow_, SCI_GETLINECOUNT, 0, 0)));
        const int digits = std::max(2, static_cast<int>(std::to_string(lineCount).size()));
        const std::string sample(static_cast<std::size_t>(digits), '9');
        const int textWidth = static_cast<int>(SendMessageW(sciWindow_, SCI_TEXTWIDTH,
            STYLE_LINENUMBER, reinterpret_cast<LPARAM>(sample.c_str())));
        // 行号栏宽度按位数动态计算，最小 48px。
        const int desired = std::max(48, textWidth + 24);
        if (static_cast<int>(SendMessageW(sciWindow_, SCI_GETMARGINWIDTHN, 0, 0)) != desired)
        {
            SendMessageW(sciWindow_, SCI_SETMARGINWIDTHN, 0, desired);
        }
    }

    void EditorHost::UpdateBraceHighlight()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        const auto clear = [this]()
        {
            // Scintilla 的匹配/错误括号共享同一组高亮槽位，清除时只调用一次高亮消息。
            SendMessageW(sciWindow_, SCI_BRACEHIGHLIGHT,
                static_cast<WPARAM>(INVALID_POSITION), static_cast<LPARAM>(INVALID_POSITION));
        };
        const sptr_t selectionStart = SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0);
        const sptr_t selectionEnd = SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0);
        if (selectionStart != selectionEnd)
        {
            clear();
            return;
        }

        const auto isBracket = [](int ch)
        {
            return ch == '(' || ch == ')' || ch == '[' || ch == ']' || ch == '{' || ch == '}';
        };
        const auto charAt = [this](sptr_t position)
        {
            if (position < 0)
            {
                return 0;
            }
            return static_cast<int>(SendMessageW(sciWindow_, SCI_GETCHARAT,
                static_cast<WPARAM>(position), 0));
        };

        const sptr_t caret = SendMessageW(sciWindow_, SCI_GETCURRENTPOS, 0, 0);
        sptr_t brace = INVALID_POSITION;
        if (isBracket(charAt(caret)))
        {
            brace = caret;
        }
        else if (caret > 0 && isBracket(charAt(caret - 1)))
        {
            brace = caret - 1;
        }
        if (brace == INVALID_POSITION)
        {
            clear();
            return;
        }

        const sptr_t match = SendMessageW(sciWindow_, SCI_BRACEMATCH,
            static_cast<WPARAM>(brace), 0);
        if (match >= 0 && match != brace)
        {
            SendMessageW(sciWindow_, SCI_BRACEHIGHLIGHT, static_cast<WPARAM>(brace),
                static_cast<LPARAM>(match));
        }
        else
        {
            SendMessageW(sciWindow_, SCI_BRACEBADLIGHT, static_cast<WPARAM>(brace), 0);
        }
    }

    void EditorHost::SetTextSilently(const std::string& utf8Text, std::size_t caretPosition)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        ClearFoldHover();
        loading_ = true;
        pendingListRenumber_ = false;
        pendingDeletedText_.clear();
        // 让宽度跟踪从当前文档重新开始，避免短文档沿用上一个标签的横向滚动范围。
        SendMessageW(sciWindow_, SCI_SETSCROLLWIDTH, 1, 0);
        textSnapshot_.reset();
        countedEnd_ = 0;
        SendMessageW(sciWindow_, SCI_SETTEXT, 0, reinterpret_cast<LPARAM>(utf8Text.c_str()));
        SendMessageW(sciWindow_, SCI_EMPTYUNDOBUFFER, 0, 0);
        SendMessageW(sciWindow_, SCI_SETSAVEPOINT, 0, 0);
        // 用 GOTOPOS 而不是 SETCURRENTPOS：隐藏/未布局状态下 SETCURRENTPOS 可能不生效，
        // 加载完成后光标会停留在 0，导致会话记忆的编辑位置丢失。
        SendMessageW(sciWindow_, SCI_GOTOPOS, static_cast<WPARAM>(caretPosition), 0);
        SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
        loading_ = false;
        UpdateLineNumberMarginWidth();
        UpdateBraceHighlight();
        UpdateKeywordHighlight();
    }

    void EditorHost::LoadSnapshot(const std::shared_ptr<const std::string>& snapshot, std::size_t caret)
    {
        SetTextSilently(*snapshot, caret);
        if (GetTextLength() == snapshot->size()) textSnapshot_ = snapshot;
    }

    std::size_t EditorHost::GetTextLength() const
    {
        return sciWindow_ ? static_cast<std::size_t>(SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0)) : 0;
    }

    std::shared_ptr<const std::string> EditorHost::TextSnapshot() const
    {
        if (auto cached = textSnapshot_.lock()) return cached;
        auto snapshot = std::make_shared<const std::string>(GetText());
        textSnapshot_ = snapshot;
        return snapshot;
    }

    std::string EditorHost::GetText() const
    {
        const auto length = GetTextLength();
        if (!length) return {};
        std::string result(length + 1, '\0');
        SendMessageW(sciWindow_, SCI_GETTEXT, length + 1, reinterpret_cast<LPARAM>(result.data()));
        result.resize(length);
        return result;
    }

    std::string EditorHost::GetRange(std::size_t from, std::size_t to) const
    {
        if (sciWindow_ == nullptr || to <= from)
        {
            return {};
        }

        const std::size_t length = to - from;
        std::vector<char> buffer(length + 1, '\0');
        Sci_TextRange range{};
        range.chrg.cpMin = static_cast<Sci_PositionCR>(from);
        range.chrg.cpMax = static_cast<Sci_PositionCR>(to);
        range.lpstrText = buffer.data();
        SendMessageW(sciWindow_, SCI_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&range));
        return std::string(buffer.data(), length);
    }

    void EditorHost::ReplaceRange(std::size_t from, std::size_t to, const std::string& text)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        SendMessageW(sciWindow_, SCI_SETTARGETRANGE, from, static_cast<sptr_t>(to));
        SendMessageW(sciWindow_, SCI_REPLACETARGET, static_cast<WPARAM>(-1),
            reinterpret_cast<LPARAM>(text.c_str()));
    }

    void EditorHost::ReplaceAllText(const std::string& utf8Text)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        const int line = GetCursorLine() - 1;
        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        ReplaceRange(0, length, utf8Text);
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);

        const int lineCount = GetLineCount();
        const int targetLine = std::max(0, std::min(line, lineCount - 1));
        const std::size_t position = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_POSITIONFROMLINE, static_cast<WPARAM>(targetLine), 0));
        SetCursorPosition(position);
    }

    void EditorHost::SetCursorPosition(std::size_t position)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        SendMessageW(sciWindow_, SCI_GOTOPOS, position, 0);
        SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
    }

    void EditorHost::GoToLine(int line, bool alignTop)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        const int lineCount = GetLineCount();
        const int target = std::max(0, std::min(line, lineCount - 1));
        SendMessageW(sciWindow_, SCI_GOTOLINE, static_cast<WPARAM>(target), 0);
        SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
        if (alignTop)
        {
            // 目标行可能被折叠隐藏：确保展开后再把其显示行置顶（文档末尾会被 Scintilla 夹到最大顶行）。
            SendMessageW(sciWindow_, SCI_ENSUREVISIBLE, static_cast<WPARAM>(target), 0);
            const int displayLine = wrapMode_ == syntax::WrapMode::NONE
                ? target
                : static_cast<int>(SendMessageW(sciWindow_, SCI_VISIBLEFROMDOCLINE,
                    static_cast<WPARAM>(target), 0));
            SendMessageW(sciWindow_, SCI_SETFIRSTVISIBLELINE,
                static_cast<WPARAM>(displayLine), 0);
        }
        FocusEditor();
    }

    void EditorHost::FoldAll(bool expand)
    {
        if (sciWindow_ == nullptr || !syntax::IsCodeLanguage(language_))
        {
            return;
        }
        ClearFoldHover();
        // 全部折叠同时折叠每个嵌套层级；全部展开恢复所有层级可见。
        const WPARAM action = expand
            ? static_cast<WPARAM>(SC_FOLDACTION_EXPAND)
            : static_cast<WPARAM>(SC_FOLDACTION_CONTRACT | SC_FOLDACTION_CONTRACT_EVERY_LEVEL);
        SendMessageW(sciWindow_, SCI_FOLDALL, action, 0);
        FocusEditor();
    }

    void EditorHost::FoldCurrentLevel(bool expand)
    {
        if (sciWindow_ == nullptr || !syntax::IsCodeLanguage(language_))
        {
            return;
        }
        ClearFoldHover();
        const auto caretPosition = static_cast<Sci_Position>(
            SendMessageW(sciWindow_, SCI_GETCURRENTPOS, 0, 0));
        const int caretLine = static_cast<int>(
            SendMessageW(sciWindow_, SCI_LINEFROMPOSITION, static_cast<WPARAM>(caretPosition), 0));
        int header = caretLine;
        const int level = static_cast<int>(SendMessageW(sciWindow_, SCI_GETFOLDLEVEL,
            static_cast<WPARAM>(caretLine), 0));
        if ((level & SC_FOLDLEVELHEADERFLAG) == 0)
        {
            // 非标题行取所在层级分组的最近祖先标题行。
            header = static_cast<int>(SendMessageW(sciWindow_, SCI_GETFOLDPARENT,
                static_cast<WPARAM>(caretLine), 0));
        }
        if (header < 0)
        {
            return;
        }
        const int lastChild = static_cast<int>(SendMessageW(sciWindow_, SCI_GETLASTCHILD,
            static_cast<WPARAM>(header), -1));
        const LPARAM action = expand ? SC_FOLDACTION_EXPAND : SC_FOLDACTION_CONTRACT;
        // SCI_FOLDLINE 只切换该分组的展开状态，不改变子层级的折叠 / 展开状态。
        SendMessageW(sciWindow_, SCI_FOLDLINE, static_cast<WPARAM>(header), action);
        if (!expand && caretLine > header && caretLine <= lastChild)
        {
            // 光标位于被折叠块内部时回到折叠首行，保证折叠后光标仍然可见。
            SendMessageW(sciWindow_, SCI_GOTOLINE, static_cast<WPARAM>(header), 0);
            SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
        }
        FocusEditor();
    }

    std::size_t EditorHost::GetCursorPosition() const
    {
        if (sciWindow_ == nullptr)
        {
            return 0;
        }
        return static_cast<std::size_t>(SendMessageW(sciWindow_, SCI_GETCURRENTPOS, 0, 0));
    }

    std::size_t EditorHost::GetSelectionStart() const
    {
        if (sciWindow_ == nullptr)
        {
            return 0;
        }
        return static_cast<std::size_t>(SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
    }

    std::size_t EditorHost::GetSelectionEnd() const
    {
        if (sciWindow_ == nullptr)
        {
            return 0;
        }
        return static_cast<std::size_t>(SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
    }

    std::string EditorHost::GetTextRange(std::size_t from, std::size_t to) const
    {
        return GetRange(from, to);
    }

    void EditorHost::SelectRange(std::size_t from, std::size_t to)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(from), static_cast<LPARAM>(to));
    }

    std::size_t EditorHost::PositionFromPoint(int xClient, int yClient) const
    {
        if (sciWindow_ == nullptr)
        {
            return std::string::npos;
        }
        const LRESULT position = SendMessageW(sciWindow_, SCI_POSITIONFROMPOINT,
            static_cast<WPARAM>(xClient), static_cast<LPARAM>(yClient));
        return position < 0 ? std::string::npos : static_cast<std::size_t>(position);
    }

    void EditorHost::InsertText(const std::string& utf8Text)
    {
        ReplaceTextRange(GetSelectionStart(), GetSelectionEnd(), utf8Text);
    }

    void EditorHost::ReplaceTextRange(std::size_t from, std::size_t to, const std::string& utf8Text)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        ReplaceRange(from, to, utf8Text);
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
    }

    void EditorHost::ApplyTheme(EditorThemeId themeId)
    {
        theme_ = themeId;
        palette_ = GetEditorPalette(themeId);
        if (sciWindow_ == nullptr)
        {
            return;
        }

        ApplyColors();
        Recolourize();
    }

    void EditorHost::ApplyPalette(const EditorPalette& palette)
    {
        palette_ = palette;
        if (sciWindow_ == nullptr)
        {
            return;
        }

        SetWindowTheme(sciWindow_, palette.isDark ? L"DarkMode_Explorer" : nullptr, nullptr);
        ApplyColors();
        Recolourize();
    }

    void EditorHost::SetWhitespaceVisible(bool visible)
    {
        showWhitespace_ = visible;
        if (sciWindow_ == nullptr)
        {
            return;
        }

        SendMessageW(sciWindow_, SCI_SETWHITESPACESIZE, 2, 0);
        if (visible)
        {
            const EditorPalette& palette = palette_;
            SendMessageW(sciWindow_, SCI_SETWHITESPACEFORE, TRUE, palette.whitespace);
            SendMessageW(sciWindow_, SCI_SETVIEWWS, SCWS_VISIBLEALWAYS, 0);
        }
        else
        {
            SendMessageW(sciWindow_, SCI_SETVIEWWS, SCWS_INVISIBLE, 0);
        }
    }

    void EditorHost::SetWrap(bool wrap)
    {
        SetWrapMode(wrap ? syntax::WrapMode::VIEWPORT : syntax::WrapMode::NONE);
    }

    void EditorHost::SetPlainTextLineHeightDip(float lineHeightDip)
    {
        const float clamped = lineHeightDip > 0.0f ? std::max(16.0f, std::min(96.0f, lineHeightDip)) : 0.0f;
        if (std::abs(plainTextLineHeightDip_ - clamped) < 0.01f)
        {
            return;
        }
        plainTextLineHeightDip_ = clamped;
        SetDefaultStyles();
        displayLineCacheValid_ = false;
    }

    void EditorHost::SetWrapMode(syntax::WrapMode mode)
    {
        wrapMode_ = mode;
        ApplyWrapLayout();
    }

    void EditorHost::ApplyWrapLayout()
    {
        displayLineCacheValid_ = false;
        if (sciWindow_ == nullptr)
        {
            return;
        }
        const bool wrapped = wrapMode_ != syntax::WrapMode::NONE;
        SendMessageW(sciWindow_, SCI_SETWRAPMODE, wrapped ? SC_WRAP_WORD : SC_WRAP_NONE, 0);

        // 右侧文本边距 = 内边距；列宽换行时额外预留右侧空白，把折行宽度限制在参考列宽内。
        int rightMargin = std::clamp(highlightSettings_.paddingRight, 0, 48);
        if (wrapMode_ == syntax::WrapMode::BOUNDED)
        {
            const int charWidth = std::max(1, static_cast<int>(SendMessageW(sciWindow_,
                SCI_TEXTWIDTH, STYLE_DEFAULT, reinterpret_cast<LPARAM>("M"))));
            RECT client{};
            GetClientRect(sciWindow_, &client);
            const int available = (client.right - client.left)
                - std::clamp(highlightSettings_.paddingLeft, 0, 48) - rightMargin;
            const int bounded = std::clamp(highlightSettings_.preferredLineWidth, 20, 300)
                * charWidth;
            rightMargin += std::max(0, available - bounded);
        }
        SendMessageW(sciWindow_, SCI_SETMARGINRIGHT, 1, rightMargin);
    }

    void EditorHost::SetDefaultStyles()
    {
        const EditorPalette& palette = palette_;

        // 代码类文档统一使用专属等宽字体；Markdown / 纯文本正文保留中文主字体。
        const bool codeDocument = language_ == TextLanguage::JSON
            || language_ == TextLanguage::YAML || syntax::IsCodeLanguage(language_);
        const std::string codeFont = codeFontFamily_.empty()
            ? fonts::familyUtf8(fonts::Role::CODE) : codeFontFamily_;
        const int codeSizePx = syntax::ClampCodeFontSize(codeFontSize_);
        // Scintilla 字号以磅为单位：设置值按像素语义换算为磅（96 DPI 下 1px = 0.75pt）。
        const auto toPoints = [](int px)
        {
            return std::max(6, (px * 3 + 2) / 4);
        };
        const int codePoints = toPoints(codeSizePx);
        const std::string textFont = codeDocument ? codeFont : fonts::familyUtf8(fonts::Role::UI);
        const int textSize = codeDocument ? codePoints : 12;

        SendMessageW(sciWindow_, SCI_STYLESETFONT, STYLE_DEFAULT,
            reinterpret_cast<LPARAM>(textFont.c_str()));
        SendMessageW(sciWindow_, SCI_STYLESETSIZE, STYLE_DEFAULT, textSize);
        SendMessageW(sciWindow_, SCI_STYLESETFORE, STYLE_DEFAULT, palette.foreground);
        SendMessageW(sciWindow_, SCI_STYLESETBACK, STYLE_DEFAULT, palette.background);
        SendMessageW(sciWindow_, SCI_STYLECLEARALL, 0, 0);

        // 行高：代码按「字号 × 行高比例」计算；Markdown/纯文本正文统一用自然行高的 1.5 倍，
        // 扣除字体自然高度后均分到上下行距，字号变化时同步重算。
        int extraAscent = 0;
        int extraDescent = 0;
        SendMessageW(sciWindow_, SCI_SETEXTRAASCENT, 0, 0);
        SendMessageW(sciWindow_, SCI_SETEXTRADESCENT, 0, 0);
        const int natural = static_cast<int>(SendMessageW(sciWindow_, SCI_TEXTHEIGHT, 0, 0));
        int target = natural;
        if (codeDocument && highlightSettings_.lineHeightRatio > 0.0f)
        {
            target = static_cast<int>(std::lround(
                codeSizePx * highlightSettings_.lineHeightRatio));
        }
        else if (!codeDocument)
        {
            if (plainTextLineHeightDip_ > 0.0f && sciWindow_ != nullptr)
            {
                const float dpiScale = static_cast<float>(std::max<UINT>(96u, GetDpiForWindow(sciWindow_))) / 96.0f;
                target = static_cast<int>(std::lround(plainTextLineHeightDip_ * dpiScale));
            }
            else
            {
                target = static_cast<int>(std::lround(natural * 1.5f));
            }
        }
        const int extra = std::max(0, target - natural);
        extraAscent = extra / 2;
        extraDescent = extra - extraAscent;
        SendMessageW(sciWindow_, SCI_SETEXTRAASCENT, extraAscent, 0);
        SendMessageW(sciWindow_, SCI_SETEXTRADESCENT, extraDescent, 0);

        // 行号：字号默认 12px，颜色与背景取自主题 Token。
        const int lineNumberPx = highlightSettings_.lineNumberFontSize > 0
            ? highlightSettings_.lineNumberFontSize : std::max(9, codeSizePx - 2);
        SendMessageW(sciWindow_, SCI_STYLESETFORE, STYLE_LINENUMBER, palette.gutterForeground);
        SendMessageW(sciWindow_, SCI_STYLESETBACK, STYLE_LINENUMBER, palette.gutterBackground);
        SendMessageW(sciWindow_, SCI_STYLESETFONT, STYLE_LINENUMBER,
            reinterpret_cast<LPARAM>(codeFont.c_str()));
        SendMessageW(sciWindow_, SCI_STYLESETSIZE, STYLE_LINENUMBER, toPoints(lineNumberPx));
        SendMessageW(sciWindow_, SCI_STYLESETWEIGHT, STYLE_LINENUMBER, 400);
        SendMessageW(sciWindow_, SCI_STYLESETBOLD, STYLE_LINENUMBER, FALSE);
        SendMessageW(sciWindow_, SCI_SETMARGINBACKN, 0, palette.gutterBackground);

        // 代码区域左右内边距（列宽换行时会由 ApplyWrapLayout 追加右侧留白）。
        SendMessageW(sciWindow_, SCI_SETMARGINLEFT, 1,
            static_cast<WPARAM>(std::clamp(highlightSettings_.paddingLeft, 0, 48)));
        SendMessageW(sciWindow_, SCI_SETMARGINRIGHT, 1,
            static_cast<WPARAM>(std::clamp(highlightSettings_.paddingRight, 0, 48)));

        SendMessageW(sciWindow_, SCI_SETCARETFORE, palette.caret, 0);
        SendMessageW(sciWindow_, SCI_SETCARETLINEBACK, palette.currentLine, 0);
        const bool showCurrentLine = highlightSettings_.highlightCurrentLine;
        SendMessageW(sciWindow_, SCI_SETCARETLINEVISIBLE, showCurrentLine ? TRUE : FALSE, 0);
        SendMessageW(sciWindow_, SCI_SETCARETLINEVISIBLEALWAYS, showCurrentLine ? TRUE : FALSE, 0);
        // 选中背景：完全不透明，边界清晰；前景沿用语法颜色，保证文字可读性
        SendMessageW(sciWindow_, SCI_SETSELBACK, TRUE, palette.selection);
        SendMessageW(sciWindow_, SCI_SETSELALPHA, SC_ALPHA_NOALPHA, 0);
        SendMessageW(sciWindow_, SCI_SETADDITIONALSELALPHA, SC_ALPHA_NOALPHA, 0);
        SendMessageW(sciWindow_, SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_INACTIVE_BACK,
            RgbaColor(palette.selection, 255));
        SendMessageW(sciWindow_, SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_INACTIVE_TEXT,
            RgbaColor(palette.foreground, 255));
        SendMessageW(sciWindow_, SCI_STYLESETFORE, STYLE_BRACELIGHT, palette.link);
        SendMessageW(sciWindow_, SCI_STYLESETBOLD, STYLE_BRACELIGHT, TRUE);
        SendMessageW(sciWindow_, SCI_STYLESETFORE, STYLE_BRACEBAD, palette.error);
        SendMessageW(sciWindow_, SCI_STYLESETBOLD, STYLE_BRACEBAD, TRUE);
        // 缩进参考线颜色优先取主题 Token；旧主题缺省时回退为淡化的派生色。
        const int guideColor = palette.indentGuide != 0
            ? palette.indentGuide
            : BlendColor(palette.gutterForeground, palette.background, 0.35f);
        SendMessageW(sciWindow_, SCI_STYLESETFORE, STYLE_INDENTGUIDE, guideColor);
        SendMessageW(sciWindow_, SCI_STYLESETBACK, STYLE_INDENTGUIDE, palette.background);

        // 参考列线：显示在指定列宽处，使用低对比度主题色。
        const int rulerColor = palette.ruler != 0
            ? palette.ruler : BlendColor(palette.gutterForeground, palette.background, 0.70f);
        SendMessageW(sciWindow_, SCI_SETEDGECOLUMN,
            static_cast<WPARAM>(std::clamp(highlightSettings_.rulerColumn, 20, 300)), 0);
        SendMessageW(sciWindow_, SCI_SETEDGEMODE,
            highlightSettings_.showRuler ? EDGE_LINE : EDGE_NONE, 0);
        SendMessageW(sciWindow_, SCI_SETEDGECOLOUR, rulerColor, 0);

        // 括号匹配：圆角描边 + 轻底色；错误括号使用错误色提示。
        const auto configureBoxIndicator = [this](int indicator, int color, int fillAlpha,
            int outlineAlpha)
        {
            SendMessageW(sciWindow_, SCI_INDICSETSTYLE, indicator, INDIC_ROUNDBOX);
            SendMessageW(sciWindow_, SCI_INDICSETFORE, indicator, color);
            SendMessageW(sciWindow_, SCI_INDICSETALPHA, indicator, fillAlpha);
            SendMessageW(sciWindow_, SCI_INDICSETOUTLINEALPHA, indicator, outlineAlpha);
            SendMessageW(sciWindow_, SCI_INDICSETUNDER, indicator, FALSE);
        };
        configureBoxIndicator(3, palette.link, 64, 235);
        configureBoxIndicator(4, palette.error, 64, 240);
        // 选中关键字全文高亮：柔和圆角底 + 细描边，沿用主题选区色以区别于搜索高亮（indicator 2）。
        configureBoxIndicator(5, palette.selection != 0 ? palette.selection : palette.link, 76, 190);

        // 折叠边距与折叠按钮：沿用行号栏底色，用淡化的前景色绘制向右/向下折叠箭头。
        const int foldMarkerColor = BlendColor(palette.gutterForeground, palette.background, 0.20f);
        SendMessageW(sciWindow_, SCI_SETMARGINBACKN, 2, palette.gutterBackground);
        SendMessageW(sciWindow_, SCI_SETFOLDMARGINCOLOUR, TRUE, palette.gutterBackground);
        SendMessageW(sciWindow_, SCI_SETFOLDMARGINHICOLOUR, TRUE,
            BlendColor(palette.gutterBackground, palette.currentLine, 0.60f));
        for (int marker = SC_MARKNUM_FOLDEREND; marker <= SC_MARKNUM_FOLDEROPEN; ++marker)
        {
            SendMessageW(sciWindow_, SCI_MARKERSETFORE, marker, foldMarkerColor);
            SendMessageW(sciWindow_, SCI_MARKERSETBACK, marker, palette.gutterBackground);
        }
        DefineFoldChevronMarker(sciWindow_, SC_MARKNUM_FOLDEROPEN, true, foldMarkerColor);
        DefineFoldChevronMarker(sciWindow_, SC_MARKNUM_FOLDER, false, foldMarkerColor);
        // VS Code 风格悬浮底：中性半透明圆角方块，由鼠标命中折叠箭头时叠加。
        DefineFoldHoverMarker(sciWindow_, kFoldHoverMarker, palette.foreground, 0.16f);

        SendMessageW(sciWindow_, SCI_INDICSETFORE, 0, palette.error);
        SendMessageW(sciWindow_, SCI_INDICSETFORE, 1, palette.warning != 0
            ? palette.warning
            : (palette.isDark ? RGB(255, 184, 108) : RGB(154, 103, 0)));
        SendMessageW(sciWindow_, SCI_SETWHITESPACEFORE, TRUE, palette.whitespace);
        SendMessageW(sciWindow_, SCI_SETWHITESPACESIZE, 2, 0);
    }

    void EditorHost::ApplyStyle(int style, int foreground, bool bold, bool italic)
    {
        SendMessageW(sciWindow_, SCI_STYLESETFORE, style, foreground);
        // 排版规范：普通代码 400 字重，关键字/强调使用 500 字重。
        SendMessageW(sciWindow_, SCI_STYLESETWEIGHT, style, bold ? 500 : 400);
        SendMessageW(sciWindow_, SCI_STYLESETITALIC, style, italic ? TRUE : FALSE);
    }

    void EditorHost::ApplyLexerStyles()
    {
        const EditorPalette& palette = palette_;
        const int typeColor = palette.type != 0 ? palette.type : palette.property;
        const int controlColor = palette.control != 0 ? palette.control : palette.keyword;
        const int functionColor = palette.function != 0 ? palette.function : palette.property;
        const int macroColor = palette.macro != 0 ? palette.macro : palette.property;
        const int builtinColor = palette.builtin != 0 ? palette.builtin : typeColor;
        const int constantColor = palette.constant != 0 ? palette.constant : palette.number;
        (void)builtinColor;
        (void)constantColor;
        const std::string codeFont = codeFontFamily_.empty()
            ? fonts::familyUtf8(fonts::Role::CODE) : codeFontFamily_;
        const int codeSizePx = syntax::ClampCodeFontSize(codeFontSize_);
        const int codePoints = std::max(6, (codeSizePx * 3 + 2) / 4);
        const auto applyCodeFont = [this, &codeFont, codePoints](int style)
        {
            SendMessageW(sciWindow_, SCI_STYLESETFONT, style,
                reinterpret_cast<LPARAM>(codeFont.c_str()));
            SendMessageW(sciWindow_, SCI_STYLESETSIZE, style, codePoints);
        };
        const std::string lexer = LexerName(language_);

        if (lexer == "cpp")
        {
            ApplyStyle(SCE_C_DEFAULT, palette.foreground);
            ApplyStyle(SCE_C_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_C_COMMENTLINE, palette.comment, false, true);
            ApplyStyle(SCE_C_COMMENTDOC, palette.comment, false, true);
            ApplyStyle(SCE_C_COMMENTLINEDOC, palette.comment, false, true);
            ApplyStyle(SCE_C_COMMENTDOCKEYWORD, palette.keyword);
            ApplyStyle(SCE_C_COMMENTDOCKEYWORDERROR, palette.error, true);
            ApplyStyle(SCE_C_PREPROCESSORCOMMENT, palette.comment, false, true);
            ApplyStyle(SCE_C_PREPROCESSORCOMMENTDOC, palette.comment, false, true);
            ApplyStyle(SCE_C_NUMBER, palette.number);
            ApplyStyle(SCE_C_UUID, palette.number);
            ApplyStyle(SCE_C_WORD, palette.keyword, true);
            ApplyStyle(SCE_C_WORD2, typeColor);
            ApplyStyle(SCE_C_GLOBALCLASS, controlColor, true);
            ApplyStyle(SCE_C_STRING, palette.string);
            ApplyStyle(SCE_C_CHARACTER, palette.string);
            ApplyStyle(SCE_C_VERBATIM, palette.string);
            ApplyStyle(SCE_C_STRINGRAW, palette.string);
            ApplyStyle(SCE_C_TRIPLEVERBATIM, palette.string);
            ApplyStyle(SCE_C_HASHQUOTEDSTRING, palette.string);
            ApplyStyle(SCE_C_ESCAPESEQUENCE, palette.string);
            ApplyStyle(SCE_C_REGEX, palette.string);
            ApplyStyle(SCE_C_PREPROCESSOR, macroColor);
            ApplyStyle(SCE_C_OPERATOR, palette.op);
            ApplyStyle(SCE_C_IDENTIFIER, palette.foreground);
            ApplyStyle(SCE_C_STRINGEOL, palette.error);
            ApplyStyle(SCE_C_USERLITERAL, palette.number);
            ApplyStyle(SCE_C_TASKMARKER, palette.error, true);
        }
        else if (lexer == "cil")
        {
            ApplyStyle(SCE_CIL_DEFAULT, palette.foreground);
            ApplyStyle(SCE_CIL_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_CIL_COMMENTLINE, palette.comment, false, true);
            ApplyStyle(SCE_CIL_WORD, palette.keyword, true);
            ApplyStyle(SCE_CIL_WORD2, typeColor);
            ApplyStyle(SCE_CIL_WORD3, controlColor, true);
            ApplyStyle(SCE_CIL_STRING, palette.string);
            ApplyStyle(SCE_CIL_LABEL, palette.property);
            ApplyStyle(SCE_CIL_OPERATOR, palette.op);
            ApplyStyle(SCE_CIL_IDENTIFIER, palette.foreground);
            ApplyStyle(SCE_CIL_STRINGEOL, palette.error);
        }
        else if (lexer == "d")
        {
            ApplyStyle(SCE_D_DEFAULT, palette.foreground);
            ApplyStyle(SCE_D_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_D_COMMENTLINE, palette.comment, false, true);
            ApplyStyle(SCE_D_COMMENTDOC, palette.comment, false, true);
            ApplyStyle(SCE_D_COMMENTLINEDOC, palette.comment, false, true);
            ApplyStyle(SCE_D_COMMENTNESTED, palette.comment, false, true);
            ApplyStyle(SCE_D_COMMENTDOCKEYWORD, palette.keyword);
            ApplyStyle(SCE_D_COMMENTDOCKEYWORDERROR, palette.error, true);
            ApplyStyle(SCE_D_NUMBER, palette.number);
            ApplyStyle(SCE_D_WORD, palette.keyword, true);
            ApplyStyle(SCE_D_WORD2, controlColor, true);
            ApplyStyle(SCE_D_WORD3, palette.property);
            ApplyStyle(SCE_D_TYPEDEF, typeColor);
            ApplyStyle(SCE_D_WORD5, palette.property);
            ApplyStyle(SCE_D_WORD6, palette.property);
            ApplyStyle(SCE_D_WORD7, palette.property);
            ApplyStyle(SCE_D_STRING, palette.string);
            ApplyStyle(SCE_D_STRINGB, palette.string);
            ApplyStyle(SCE_D_STRINGR, palette.string);
            ApplyStyle(SCE_D_CHARACTER, palette.string);
            ApplyStyle(SCE_D_STRINGEOL, palette.error);
            ApplyStyle(SCE_D_OPERATOR, palette.op);
            ApplyStyle(SCE_D_IDENTIFIER, palette.foreground);
        }
        else if (lexer == "python")
        {
            ApplyStyle(SCE_P_DEFAULT, palette.foreground);
            ApplyStyle(SCE_P_COMMENTLINE, palette.comment, false, true);
            ApplyStyle(SCE_P_COMMENTBLOCK, palette.comment, false, true);
            ApplyStyle(SCE_P_NUMBER, palette.number);
            ApplyStyle(SCE_P_STRING, palette.string);
            ApplyStyle(SCE_P_CHARACTER, palette.string);
            ApplyStyle(SCE_P_TRIPLE, palette.string);
            ApplyStyle(SCE_P_TRIPLEDOUBLE, palette.string);
            ApplyStyle(SCE_P_FSTRING, palette.string);
            ApplyStyle(SCE_P_FCHARACTER, palette.string);
            ApplyStyle(SCE_P_FTRIPLE, palette.string);
            ApplyStyle(SCE_P_FTRIPLEDOUBLE, palette.string);
            ApplyStyle(SCE_P_WORD, palette.keyword, true);
            ApplyStyle(SCE_P_WORD2, typeColor);
            ApplyStyle(SCE_P_CLASSNAME, typeColor, true);
            ApplyStyle(SCE_P_DEFNAME, functionColor, true);
            ApplyStyle(SCE_P_DECORATOR, palette.property);
            ApplyStyle(SCE_P_ATTRIBUTE, palette.property);
            ApplyStyle(SCE_P_OPERATOR, palette.op);
            ApplyStyle(SCE_P_IDENTIFIER, palette.foreground);
            ApplyStyle(SCE_P_STRINGEOL, palette.error);
        }
        else if (lexer == "rust")
        {
            ApplyStyle(SCE_RUST_DEFAULT, palette.foreground);
            ApplyStyle(SCE_RUST_COMMENTBLOCK, palette.comment, false, true);
            ApplyStyle(SCE_RUST_COMMENTLINE, palette.comment, false, true);
            ApplyStyle(SCE_RUST_COMMENTBLOCKDOC, palette.comment, false, true);
            ApplyStyle(SCE_RUST_COMMENTLINEDOC, palette.comment, false, true);
            ApplyStyle(SCE_RUST_NUMBER, palette.number);
            ApplyStyle(SCE_RUST_WORD, palette.keyword, true);
            ApplyStyle(SCE_RUST_WORD2, typeColor);
            ApplyStyle(SCE_RUST_WORD3, controlColor, true);
            ApplyStyle(SCE_RUST_WORD4, palette.property);
            ApplyStyle(SCE_RUST_WORD5, palette.property);
            ApplyStyle(SCE_RUST_WORD6, palette.property);
            ApplyStyle(SCE_RUST_WORD7, palette.property);
            ApplyStyle(SCE_RUST_STRING, palette.string);
            ApplyStyle(SCE_RUST_STRINGR, palette.string);
            ApplyStyle(SCE_RUST_CHARACTER, palette.string);
            ApplyStyle(SCE_RUST_OPERATOR, palette.op);
            ApplyStyle(SCE_RUST_IDENTIFIER, palette.foreground);
            ApplyStyle(SCE_RUST_LIFETIME, palette.property);
            ApplyStyle(SCE_RUST_MACRO, macroColor);
            ApplyStyle(SCE_RUST_LEXERROR, palette.error, true);
            ApplyStyle(SCE_RUST_BYTESTRING, palette.string);
            ApplyStyle(SCE_RUST_BYTESTRINGR, palette.string);
            ApplyStyle(SCE_RUST_BYTECHARACTER, palette.string);
            ApplyStyle(SCE_RUST_CSTRING, palette.string);
            ApplyStyle(SCE_RUST_CSTRINGR, palette.string);
        }
        else if (lexer == "json")
        {
            ApplyStyle(SCE_JSON_DEFAULT, palette.foreground);
            ApplyStyle(SCE_JSON_NUMBER, palette.number);
            ApplyStyle(SCE_JSON_STRING, palette.string);
            ApplyStyle(SCE_JSON_STRINGEOL, palette.error);
            ApplyStyle(SCE_JSON_PROPERTYNAME, palette.property);
            ApplyStyle(SCE_JSON_ESCAPESEQUENCE, palette.string);
            ApplyStyle(SCE_JSON_LINECOMMENT, palette.comment, false, true);
            ApplyStyle(SCE_JSON_BLOCKCOMMENT, palette.comment, false, true);
            ApplyStyle(SCE_JSON_OPERATOR, palette.op);
            ApplyStyle(SCE_JSON_URI, palette.link);
            ApplyStyle(SCE_JSON_COMPACTIRI, palette.link);
            ApplyStyle(SCE_JSON_KEYWORD, palette.keyword, true);
            ApplyStyle(SCE_JSON_LDKEYWORD, palette.keyword, true);
            // LexJSON 不支持 JSON5 的无引号键与单引号字符串，避免把合法 JSON5 标成错误。
            const bool json5 = language_ == TextLanguage::JSON5;
            ApplyStyle(SCE_JSON_ERROR, json5 ? palette.foreground : palette.error, !json5);
        }
        else if (lexer == "yaml")
        {
            ApplyStyle(SCE_YAML_DEFAULT, palette.foreground);
            ApplyStyle(SCE_YAML_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_YAML_IDENTIFIER, palette.property);
            ApplyStyle(SCE_YAML_KEYWORD, palette.keyword, true);
            ApplyStyle(SCE_YAML_NUMBER, palette.number);
            ApplyStyle(SCE_YAML_REFERENCE, palette.link);
            ApplyStyle(SCE_YAML_DOCUMENT, palette.keyword, true);
            ApplyStyle(SCE_YAML_TEXT, palette.foreground);
            ApplyStyle(SCE_YAML_ERROR, palette.error, true);
            ApplyStyle(SCE_YAML_OPERATOR, palette.op);
        }
        else if (lexer == "markdown")
        {
            ApplyStyle(SCE_MARKDOWN_DEFAULT, palette.foreground);
            ApplyStyle(SCE_MARKDOWN_LINE_BEGIN, palette.marker);
            ApplyStyle(SCE_MARKDOWN_STRONG1, palette.foreground, true);
            ApplyStyle(SCE_MARKDOWN_STRONG2, palette.foreground, true);
            ApplyStyle(SCE_MARKDOWN_EM1, palette.foreground, false, true);
            ApplyStyle(SCE_MARKDOWN_EM2, palette.foreground, false, true);
            ApplyStyle(SCE_MARKDOWN_PRECHAR, palette.marker);
            ApplyStyle(SCE_MARKDOWN_ULIST_ITEM, palette.marker);
            ApplyStyle(SCE_MARKDOWN_OLIST_ITEM, palette.marker);
            ApplyStyle(SCE_MARKDOWN_BLOCKQUOTE, palette.comment, false, true);
            ApplyStyle(SCE_MARKDOWN_STRIKEOUT, palette.comment);
            ApplyStyle(SCE_MARKDOWN_HRULE, palette.marker);
            ApplyStyle(SCE_MARKDOWN_LINK, palette.link, false, true);
            SendMessageW(sciWindow_, SCI_STYLESETUNDERLINE, SCE_MARKDOWN_LINK, TRUE);
            ApplyStyle(SCE_MARKDOWN_CODE, palette.code);
            ApplyStyle(SCE_MARKDOWN_CODE2, palette.code);
            ApplyStyle(SCE_MARKDOWN_CODEBK, palette.code);
            applyCodeFont(SCE_MARKDOWN_CODE);
            applyCodeFont(SCE_MARKDOWN_CODE2);
            applyCodeFont(SCE_MARKDOWN_CODEBK);
            ApplyStyle(SCE_MARKDOWN_FRONT_MARK, palette.marker);
            ApplyStyle(SCE_MARKDOWN_FRONT, palette.foreground);
            ApplyStyle(SCE_MARKDOWN_FRONT_KEY, palette.property);
            for (int level = 0; level < 6; ++level)
            {
                const int style = SCE_MARKDOWN_HEADER1 + level;
                ApplyStyle(style, palette.heading, true);
                SendMessageW(sciWindow_, SCI_STYLESETSIZE, style, 18 - level);
            }
        }
        else if (lexer == "css")
        {
            ApplyStyle(SCE_CSS_DEFAULT, palette.foreground);
            ApplyStyle(SCE_CSS_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_CSS_TAG, palette.keyword);
            ApplyStyle(SCE_CSS_CLASS, palette.keyword);
            ApplyStyle(SCE_CSS_ID, palette.keyword);
            ApplyStyle(SCE_CSS_PSEUDOCLASS, palette.keyword);
            ApplyStyle(SCE_CSS_PSEUDOELEMENT, palette.keyword);
            ApplyStyle(SCE_CSS_EXTENDED_PSEUDOCLASS, palette.keyword);
            ApplyStyle(SCE_CSS_EXTENDED_PSEUDOELEMENT, palette.keyword);
            ApplyStyle(SCE_CSS_IDENTIFIER, palette.property);
            ApplyStyle(SCE_CSS_IDENTIFIER2, palette.property);
            ApplyStyle(SCE_CSS_IDENTIFIER3, palette.property);
            ApplyStyle(SCE_CSS_EXTENDED_IDENTIFIER, palette.property);
            ApplyStyle(SCE_CSS_UNKNOWN_IDENTIFIER, palette.property);
            ApplyStyle(SCE_CSS_ATTRIBUTE, typeColor);
            ApplyStyle(SCE_CSS_VALUE, palette.foreground);
            ApplyStyle(SCE_CSS_OPERATOR, palette.op);
            ApplyStyle(SCE_CSS_IMPORTANT, palette.error, true);
            ApplyStyle(SCE_CSS_DIRECTIVE, palette.keyword, true);
            ApplyStyle(SCE_CSS_GROUP_RULE, palette.keyword, true);
            ApplyStyle(SCE_CSS_VARIABLE, palette.property);
            ApplyStyle(SCE_CSS_DOUBLESTRING, palette.string);
            ApplyStyle(SCE_CSS_SINGLESTRING, palette.string);
        }
        else if (lexer == "sql")
        {
            ApplyStyle(SCE_SQL_DEFAULT, palette.foreground);
            ApplyStyle(SCE_SQL_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_SQL_COMMENTLINE, palette.comment, false, true);
            ApplyStyle(SCE_SQL_COMMENTDOC, palette.comment, false, true);
            ApplyStyle(SCE_SQL_COMMENTLINEDOC, palette.comment, false, true);
            ApplyStyle(SCE_SQL_COMMENTDOCKEYWORD, palette.keyword);
            ApplyStyle(SCE_SQL_COMMENTDOCKEYWORDERROR, palette.error, true);
            ApplyStyle(SCE_SQL_NUMBER, palette.number);
            ApplyStyle(SCE_SQL_WORD, palette.keyword, true);
            ApplyStyle(SCE_SQL_WORD2, typeColor);
            ApplyStyle(SCE_SQL_STRING, palette.string);
            ApplyStyle(SCE_SQL_CHARACTER, palette.string);
            ApplyStyle(SCE_SQL_SQLPLUS, palette.property);
            ApplyStyle(SCE_SQL_SQLPLUS_PROMPT, palette.property);
            ApplyStyle(SCE_SQL_OPERATOR, palette.op);
            ApplyStyle(SCE_SQL_IDENTIFIER, palette.foreground);
            ApplyStyle(SCE_SQL_QUOTEDIDENTIFIER, palette.property);
            ApplyStyle(SCE_SQL_QOPERATOR, palette.op);
        }
        else if (lexer == "mssql")
        {
            ApplyStyle(SCE_MSSQL_DEFAULT, palette.foreground);
            ApplyStyle(SCE_MSSQL_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_MSSQL_LINE_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_MSSQL_NUMBER, palette.number);
            ApplyStyle(SCE_MSSQL_STRING, palette.string);
            ApplyStyle(SCE_MSSQL_OPERATOR, palette.op);
            ApplyStyle(SCE_MSSQL_IDENTIFIER, palette.foreground);
            ApplyStyle(SCE_MSSQL_VARIABLE, palette.property);
            ApplyStyle(SCE_MSSQL_GLOBAL_VARIABLE, palette.property);
            ApplyStyle(SCE_MSSQL_COLUMN_NAME, palette.property);
            ApplyStyle(SCE_MSSQL_COLUMN_NAME_2, palette.property);
            ApplyStyle(SCE_MSSQL_STATEMENT, palette.keyword, true);
            ApplyStyle(SCE_MSSQL_DATATYPE, typeColor);
            ApplyStyle(SCE_MSSQL_DEFAULT_PREF_DATATYPE, typeColor);
            ApplyStyle(SCE_MSSQL_SYSTABLE, palette.property);
            ApplyStyle(SCE_MSSQL_FUNCTION, palette.property);
            ApplyStyle(SCE_MSSQL_STORED_PROCEDURE, palette.property);
        }
        else if (lexer == "powershell")
        {
            ApplyStyle(SCE_POWERSHELL_DEFAULT, palette.foreground);
            ApplyStyle(SCE_POWERSHELL_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_POWERSHELL_COMMENTSTREAM, palette.comment, false, true);
            ApplyStyle(SCE_POWERSHELL_COMMENTDOCKEYWORD, palette.keyword);
            ApplyStyle(SCE_POWERSHELL_STRING, palette.string);
            ApplyStyle(SCE_POWERSHELL_CHARACTER, palette.string);
            ApplyStyle(SCE_POWERSHELL_HERE_STRING, palette.string);
            ApplyStyle(SCE_POWERSHELL_HERE_CHARACTER, palette.string);
            ApplyStyle(SCE_POWERSHELL_NUMBER, palette.number);
            ApplyStyle(SCE_POWERSHELL_VARIABLE, palette.property);
            ApplyStyle(SCE_POWERSHELL_OPERATOR, palette.op);
            ApplyStyle(SCE_POWERSHELL_IDENTIFIER, palette.foreground);
            ApplyStyle(SCE_POWERSHELL_KEYWORD, palette.keyword, true);
            ApplyStyle(SCE_POWERSHELL_CMDLET, palette.keyword, true);
            ApplyStyle(SCE_POWERSHELL_ALIAS, palette.keyword);
            ApplyStyle(SCE_POWERSHELL_FUNCTION, palette.keyword, true);
        }
        else if (lexer == "nsis")
        {
            ApplyStyle(SCE_NSIS_DEFAULT, palette.foreground);
            ApplyStyle(SCE_NSIS_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_NSIS_COMMENTBOX, palette.comment, false, true);
            ApplyStyle(SCE_NSIS_STRINGDQ, palette.string);
            ApplyStyle(SCE_NSIS_STRINGLQ, palette.string);
            ApplyStyle(SCE_NSIS_STRINGRQ, palette.string);
            ApplyStyle(SCE_NSIS_STRINGVAR, palette.string);
            ApplyStyle(SCE_NSIS_FUNCTION, palette.keyword, true);
            ApplyStyle(SCE_NSIS_FUNCTIONDEF, palette.keyword, true);
            ApplyStyle(SCE_NSIS_VARIABLE, palette.property);
            ApplyStyle(SCE_NSIS_LABEL, palette.property);
            ApplyStyle(SCE_NSIS_USERDEFINED, typeColor);
            ApplyStyle(SCE_NSIS_SECTIONDEF, palette.keyword, true);
            ApplyStyle(SCE_NSIS_SUBSECTIONDEF, palette.keyword, true);
            ApplyStyle(SCE_NSIS_SECTIONGROUP, palette.keyword, true);
            ApplyStyle(SCE_NSIS_IFDEFINEDEF, palette.keyword);
            ApplyStyle(SCE_NSIS_MACRODEF, palette.keyword);
            ApplyStyle(SCE_NSIS_PAGEEX, palette.keyword);
            ApplyStyle(SCE_NSIS_NUMBER, palette.number);
        }
        else if (lexer == "au3")
        {
            ApplyStyle(SCE_AU3_DEFAULT, palette.foreground);
            ApplyStyle(SCE_AU3_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_AU3_COMMENTBLOCK, palette.comment, false, true);
            ApplyStyle(SCE_AU3_NUMBER, palette.number);
            ApplyStyle(SCE_AU3_FUNCTION, palette.keyword, true);
            ApplyStyle(SCE_AU3_KEYWORD, palette.keyword, true);
            ApplyStyle(SCE_AU3_MACRO, palette.property);
            ApplyStyle(SCE_AU3_STRING, palette.string);
            ApplyStyle(SCE_AU3_OPERATOR, palette.op);
            ApplyStyle(SCE_AU3_VARIABLE, palette.property);
            ApplyStyle(SCE_AU3_SENT, palette.keyword);
            ApplyStyle(SCE_AU3_PREPROCESSOR, palette.property);
            ApplyStyle(SCE_AU3_SPECIAL, palette.keyword);
            ApplyStyle(SCE_AU3_EXPAND, palette.keyword);
            ApplyStyle(SCE_AU3_COMOBJ, typeColor);
            ApplyStyle(SCE_AU3_UDF, typeColor);
        }
        else if (lexer == "props")
        {
            ApplyStyle(SCE_PROPS_DEFAULT, palette.foreground);
            ApplyStyle(SCE_PROPS_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_PROPS_SECTION, palette.keyword, true);
            ApplyStyle(SCE_PROPS_ASSIGNMENT, palette.op);
            ApplyStyle(SCE_PROPS_DEFVAL, palette.property);
            ApplyStyle(SCE_PROPS_KEY, palette.property);
        }
        else if (lexer == "cmake")
        {
            ApplyStyle(SCE_CMAKE_DEFAULT, palette.foreground);
            ApplyStyle(SCE_CMAKE_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_CMAKE_STRINGDQ, palette.string);
            ApplyStyle(SCE_CMAKE_STRINGLQ, palette.string);
            ApplyStyle(SCE_CMAKE_STRINGRQ, palette.string);
            ApplyStyle(SCE_CMAKE_STRINGVAR, palette.string);
            ApplyStyle(SCE_CMAKE_COMMANDS, palette.keyword, true);
            ApplyStyle(SCE_CMAKE_PARAMETERS, typeColor);
            ApplyStyle(SCE_CMAKE_VARIABLE, palette.property);
            ApplyStyle(SCE_CMAKE_USERDEFINED, typeColor);
            ApplyStyle(SCE_CMAKE_WHILEDEF, palette.keyword, true);
            ApplyStyle(SCE_CMAKE_FOREACHDEF, palette.keyword, true);
            ApplyStyle(SCE_CMAKE_IFDEFINEDEF, palette.keyword, true);
            ApplyStyle(SCE_CMAKE_MACRODEF, palette.keyword, true);
            ApplyStyle(SCE_CMAKE_NUMBER, palette.number);
        }
        else if (lexer == "phpscript")
        {
            ApplyStyle(SCE_HPHP_DEFAULT, palette.foreground);
            ApplyStyle(SCE_HPHP_HSTRING, palette.string);
            ApplyStyle(SCE_HPHP_SIMPLESTRING, palette.string);
            ApplyStyle(SCE_HPHP_HSTRING_VARIABLE, palette.string);
            ApplyStyle(SCE_HPHP_WORD, palette.keyword, true);
            ApplyStyle(SCE_HPHP_NUMBER, palette.number);
            ApplyStyle(SCE_HPHP_VARIABLE, palette.property);
            ApplyStyle(SCE_HPHP_COMPLEX_VARIABLE, palette.property);
            ApplyStyle(SCE_HPHP_COMMENT, palette.comment, false, true);
            ApplyStyle(SCE_HPHP_COMMENTLINE, palette.comment, false, true);
            ApplyStyle(SCE_HPHP_OPERATOR, palette.op);
        }
        else
        {
            for (const StyleRule& rule : metadataStyleRules_)
            {
                ApplyStyleRule(rule);
            }
        }
    }

    void EditorHost::ApplyColors()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        displayLineCacheValid_ = false;   // 字体/字号变化会影响换行后的行高与显示行数
        SetDefaultStyles();
        ApplyLexerStyles();
        SendMessageW(sciWindow_, SCI_SETVIEWWS,
            showWhitespace_ ? SCWS_VISIBLEALWAYS : SCWS_INVISIBLE, 0);
        SendMessageW(sciWindow_, SCI_INDICSETSTYLE, 0, INDIC_SQUIGGLE);
        SendMessageW(sciWindow_, SCI_INDICSETUNDER, 0, TRUE);
        SendMessageW(sciWindow_, SCI_INDICSETSTYLE, 1, INDIC_SQUIGGLE);
        SendMessageW(sciWindow_, SCI_INDICSETUNDER, 1, TRUE);
        // 搜索高亮：圆角底色 + 薄荷青描边
        SendMessageW(sciWindow_, SCI_INDICSETSTYLE, 2, INDIC_ROUNDBOX);
        SendMessageW(sciWindow_, SCI_INDICSETFORE, 2, RGB(24, 189, 179));
        SendMessageW(sciWindow_, SCI_INDICSETALPHA, 2, 80);
        SendMessageW(sciWindow_, SCI_INDICSETOUTLINEALPHA, 2, 170);
        SendMessageW(sciWindow_, SCI_INDICSETUNDER, 2, FALSE);
        // 样式变化后按新字体宽度重算列宽换行的右侧留白。
        ApplyWrapLayout();
    }

    void EditorHost::Undo()
    {
        if (sciWindow_ != nullptr)
        {
            SendMessageW(sciWindow_, SCI_UNDO, 0, 0);
            FocusEditor();
        }
    }

    void EditorHost::Redo()
    {
        if (sciWindow_ != nullptr)
        {
            SendMessageW(sciWindow_, SCI_REDO, 0, 0);
            FocusEditor();
        }
    }

    void EditorHost::Cut()
    {
        if (sciWindow_ != nullptr)
        {
            SendMessageW(sciWindow_, SCI_CUT, 0, 0);
            FocusEditor();
        }
    }

    void EditorHost::Copy()
    {
        if (sciWindow_ != nullptr)
        {
            SendMessageW(sciWindow_, SCI_COPY, 0, 0);
            FocusEditor();
        }
    }

    void EditorHost::Paste()
    {
        if (sciWindow_ != nullptr)
        {
            SendMessageW(sciWindow_, SCI_PASTE, 0, 0);
            FocusEditor();
        }
    }

    void EditorHost::SelectAll()
    {
        if (sciWindow_ != nullptr)
        {
            SendMessageW(sciWindow_, SCI_SELECTALL, 0, 0);
            FocusEditor();
        }
    }

    void EditorHost::FocusEditor()
    {
        if (sciWindow_ != nullptr)
        {
            SetFocus(sciWindow_);
        }
    }

    void EditorHost::DuplicateLine()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        SendMessageW(sciWindow_, SCI_LINEDUPLICATE, 0, 0);
        FocusEditor();
    }

    void EditorHost::DeleteLine()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        SendMessageW(sciWindow_, SCI_LINEDELETE, 0, 0);
        FocusEditor();
    }

    void EditorHost::MoveLine(bool up)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        SendMessageW(sciWindow_, up ? SCI_MOVESELECTEDLINESUP : SCI_MOVESELECTEDLINESDOWN, 0, 0);
        FocusEditor();
    }

    void EditorHost::ToggleLineComment()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        std::string prefix;
        switch (language_)
        {
        case TextLanguage::CPP:
        case TextLanguage::C:
        case TextLanguage::JAVA:
        case TextLanguage::JAVASCRIPT:
        case TextLanguage::TYPESCRIPT:
        case TextLanguage::CSHARP:
        case TextLanguage::GO:
        case TextLanguage::RUST:
        case TextLanguage::SWIFT:
        case TextLanguage::KOTLIN:
        case TextLanguage::OBJECTIVE_C:
        case TextLanguage::PHP:
        case TextLanguage::D:
        case TextLanguage::JSON5:
        case TextLanguage::CSS:
        case TextLanguage::SCSS:
            prefix = "//";
            break;
        case TextLanguage::PYTHON:
        case TextLanguage::RUBY:
        case TextLanguage::PERL:
        case TextLanguage::SHELL:
        case TextLanguage::POWERSHELL:
        case TextLanguage::YAML:
        case TextLanguage::INI:
        case TextLanguage::PROPERTIES:
        case TextLanguage::MAKEFILE:
        case TextLanguage::CMAKE:
        case TextLanguage::AUTOIT:
        case TextLanguage::NSIS:
            prefix = "#";
            break;
        case TextLanguage::SQL:
        case TextLanguage::MSSQL:
            prefix = "--";
            break;
        case TextLanguage::PASCAL_LANG:
        case TextLanguage::VB:
        case TextLanguage::VBSCRIPT:
        case TextLanguage::ASP:
            prefix = "'";
            break;
        default:
            prefix.clear();
            break;
        }
        if (prefix.empty())
        {
            return;
        }

        const std::size_t selectionStart = GetSelectionStart();
        const std::size_t selectionEnd = GetSelectionEnd();
        const int firstLine = static_cast<int>(SendMessageW(sciWindow_, SCI_LINEFROMPOSITION,
            selectionStart, 0));
        int lastLine = static_cast<int>(SendMessageW(sciWindow_, SCI_LINEFROMPOSITION,
            selectionEnd, 0));
        const std::size_t lastLineStart = static_cast<std::size_t>(SendMessageW(sciWindow_,
            SCI_POSITIONFROMLINE, lastLine, 0));
        if (selectionEnd > selectionStart && lastLine > firstLine && selectionEnd == lastLineStart)
        {
            --lastLine;
        }

        struct LineEdit
        {
            std::size_t position = 0;
            std::size_t length = 0;
            std::string replacement;
            std::size_t firstNonWhitespace = 0;
        };
        std::vector<LineEdit> edits;
        bool allCommented = true;
        for (int line = firstLine; line <= lastLine; ++line)
        {
            const std::size_t lineStart = static_cast<std::size_t>(SendMessageW(sciWindow_,
                SCI_POSITIONFROMLINE, line, 0));
            const std::size_t lineEnd = static_cast<std::size_t>(SendMessageW(sciWindow_,
                SCI_GETLINEENDPOSITION, line, 0));
            if (lineEnd <= lineStart)
            {
                continue;
            }
            const std::string text = GetRange(lineStart, lineEnd);
            std::size_t indent = 0;
            while (indent < text.size() && (text[indent] == ' ' || text[indent] == '\t'))
            {
                ++indent;
            }
            if (indent >= text.size())
            {
                continue;   // 空行不加注释，也不影响 allCommented 判定
            }
            LineEdit edit;
            edit.position = lineStart + indent;
            edit.firstNonWhitespace = indent;
            if (text.compare(indent, prefix.size(), prefix) == 0)
            {
                edit.length = prefix.size();
                if (indent + prefix.size() < text.size() && text[indent + prefix.size()] == ' ')
                {
                    ++edit.length;
                }
            }
            else
            {
                allCommented = false;
            }
            edits.push_back(edit);
        }
        if (edits.empty())
        {
            return;
        }
        for (LineEdit& edit : edits)
        {
            if (allCommented)
            {
                edit.replacement.clear();
            }
            else
            {
                edit.length = 0;
                edit.replacement = prefix + " ";
            }
        }

        const auto shifted = [&edits](std::size_t position)
        {
            std::ptrdiff_t delta = 0;
            for (const LineEdit& edit : edits)
            {
                if (edit.position >= position)
                {
                    break;
                }
                if (edit.replacement.empty())
                {
                    delta -= static_cast<std::ptrdiff_t>(edit.length);
                }
                else
                {
                    delta += static_cast<std::ptrdiff_t>(edit.replacement.size());
                }
            }
            return static_cast<std::size_t>(std::max<std::ptrdiff_t>(
                0, static_cast<std::ptrdiff_t>(position) + delta));
        };
        const std::size_t newStart = shifted(selectionStart);
        const std::size_t newEnd = shifted(selectionEnd);

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        for (auto it = edits.rbegin(); it != edits.rend(); ++it)
        {
            ReplaceRange(it->position, it->position + it->length, it->replacement);
        }
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
        SelectRange(newStart, newEnd);
        FocusEditor();
    }

    void EditorHost::ApplyListCommand(MarkdownListKind kind)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        const std::string text = GetText();
        const std::size_t start = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
        const std::size_t end = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
        const ListEditResult result = toggleList(text, start, end, kind);
        if (result.changes.empty())
        {
            return;
        }

        ApplyChangesWithUndo(result.changes, start, end);
        FocusEditor();
    }

    void EditorHost::IndentSelection(bool increase)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        const std::string text = GetText();
        const std::size_t start = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
        const std::size_t end = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
        const ListEditResult result = indentLines(text, start, end, increase);
        if (result.changes.empty())
        {
            return;
        }

        ApplyChangesWithUndo(result.changes, start, end);
        FocusEditor();
    }

    std::vector<TextChange> EditorHost::ApplyChangesWithUndo(const std::vector<TextChange>& changes,
        std::size_t selectionStart, std::size_t selectionEnd)
    {
        std::vector<TextChange> descending = changes;
        std::sort(descending.begin(), descending.end(), [](const TextChange& left, const TextChange& right)
        {
            return left.from > right.from;
        });

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        for (const TextChange& change : descending)
        {
            ReplaceRange(change.from, change.to, change.insert);
        }
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);

        std::vector<TextChange> ascending = changes;
        std::sort(ascending.begin(), ascending.end(), [](const TextChange& left, const TextChange& right)
        {
            return left.from < right.from;
        });

        const std::size_t newStart = MapPosition(ascending, selectionStart);
        const std::size_t newEnd = MapPosition(ascending, selectionEnd);
        SendMessageW(sciWindow_, SCI_SETSEL, newStart, static_cast<sptr_t>(newEnd));
        SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
        return changes;
    }

    bool EditorHost::HandleListEnter()
    {
        if (sciWindow_ == nullptr)
        {
            return false;
        }
        const std::size_t caret = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETCURRENTPOS, 0, 0));
        return HandleListEnterAt(caret);
    }

    bool EditorHost::HandleListEnterAt(std::size_t caret)
    {
        if (sciWindow_ == nullptr)
        {
            return false;
        }

        const std::string text = GetText();
        const ListEnterResult result = continueListOnEnter(text, caret);
        if (!result.handled || result.replaceFrom > result.replaceTo
            || result.replaceTo > text.size())
        {
            return false;
        }

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        ReplaceRange(result.replaceFrom, result.replaceTo, result.insert);
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
        const std::size_t newPosition = result.replaceFrom + result.insert.size();
        SendMessageW(sciWindow_, SCI_GOTOPOS, newPosition, 0);
        SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
        return true;
    }

    void EditorHost::FlushPendingListRenumber()
    {
        ApplyPendingOrderedListRenumber();
    }

    void EditorHost::IndentWithTab(bool backward)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        SendMessageW(sciWindow_, backward ? SCI_BACKTAB : SCI_TAB, 0, 0);
    }

    void EditorHost::ToggleInlineWrap(const std::string& before, const std::string& after)
    {
        if (sciWindow_ == nullptr || before.empty() || after.empty())
        {
            return;
        }

        const std::size_t start = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
        const std::size_t end = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        const std::string selected = GetRange(start, end);

        bool wrapped = false;
        if (start >= before.size() && end + after.size() <= length)
        {
            wrapped = GetRange(start - before.size(), start) == before
                && GetRange(end, end + after.size()) == after;
        }

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        if (wrapped)
        {
            const std::size_t from = start - before.size();
            ReplaceRange(from, end + after.size(), selected);
            SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(from),
                static_cast<sptr_t>(from + selected.size()));
        }
        else
        {
            const std::string replacement = before + selected + after;
            ReplaceRange(start, end, replacement);
            const std::size_t inner = start + before.size();
            SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(inner),
                static_cast<sptr_t>(inner + selected.size()));
        }
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
        FocusEditor();
    }

    void EditorHost::WrapSelection(const std::string& before, const std::string& after)
    {
        if (sciWindow_ == nullptr || before.empty() || after.empty())
        {
            return;
        }
        const std::size_t start = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
        const std::size_t end = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
        const std::string selected = GetRange(start, end);
        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        ReplaceRange(start, end, before + selected + after);
        const std::size_t inner = start + before.size();
        SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(inner),
            static_cast<sptr_t>(inner + selected.size()));
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
        FocusEditor();
    }

    void EditorHost::ToggleHeading()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        const int line = static_cast<int>(SendMessageW(sciWindow_, SCI_LINEFROMPOSITION,
            SendMessageW(sciWindow_, SCI_GETCURRENTPOS, 0, 0), 0));
        const std::size_t lineStart = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_POSITIONFROMLINE, line, 0));
        const std::size_t lineEnd = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLINEENDPOSITION, line, 0));
        const std::string content = GetRange(lineStart, lineEnd);

        std::string prefix;
        if (content.rfind("### ", 0) == 0)
        {
            prefix = "### ";
        }
        else if (content.rfind("## ", 0) == 0)
        {
            prefix = "## ";
        }
        else if (content.rfind("# ", 0) == 0)
        {
            prefix = "# ";
        }

        std::string next;
        if (prefix.empty())
        {
            next = "# ";
        }
        else if (prefix == "# ")
        {
            next = "## ";
        }
        else if (prefix == "## ")
        {
            next = "### ";
        }

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        ReplaceRange(lineStart, lineStart + prefix.size(), next);
        const std::size_t caret = lineStart + next.size();
        SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(caret),
            static_cast<sptr_t>(caret));
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
        FocusEditor();
    }

    void EditorHost::ToggleBlockQuote()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        const std::size_t start = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
        const std::size_t end = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
        int firstLine = static_cast<int>(
            SendMessageW(sciWindow_, SCI_LINEFROMPOSITION, start, 0));
        int lastLine = static_cast<int>(
            SendMessageW(sciWindow_, SCI_LINEFROMPOSITION, end, 0));
        if (lastLine > firstLine)
        {
            const std::size_t lastStart = static_cast<std::size_t>(
                SendMessageW(sciWindow_, SCI_POSITIONFROMLINE, lastLine, 0));
            if (lastStart == end)
            {
                --lastLine;
            }
        }

        std::vector<std::size_t> lineStarts;
        bool allQuoted = true;
        for (int line = firstLine; line <= lastLine; ++line)
        {
            const std::size_t lineStart = static_cast<std::size_t>(
                SendMessageW(sciWindow_, SCI_POSITIONFROMLINE, line, 0));
            const std::size_t lineEnd = static_cast<std::size_t>(
                SendMessageW(sciWindow_, SCI_GETLINEENDPOSITION, line, 0));
            lineStarts.push_back(lineStart);
            const std::string content = GetRange(lineStart, lineEnd);
            if (content.rfind("> ", 0) != 0 && content.rfind(">", 0) != 0)
            {
                allQuoted = false;
            }
        }

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        for (std::size_t index = lineStarts.size(); index-- > 0;)
        {
            const std::size_t lineStart = lineStarts[index];
            if (allQuoted)
            {
                const std::string content =
                    GetRange(lineStart, std::min(lineStart + 2, length));
                std::size_t remove = 0;
                if (content.rfind("> ", 0) == 0)
                {
                    remove = 2;
                }
                else if (content.rfind(">", 0) == 0)
                {
                    remove = 1;
                }
                if (remove > 0)
                {
                    ReplaceRange(lineStart, lineStart + remove, "");
                }
            }
            else
            {
                ReplaceRange(lineStart, lineStart, "> ");
            }
        }
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
        FocusEditor();
    }

    void EditorHost::InsertLink()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        const std::size_t start = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
        const std::size_t end = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
        const std::string selected = GetRange(start, end);
        const std::string url = "https://example.com";

        std::string replacement;
        std::size_t urlStart = 0;
        if (selected.empty())
        {
            replacement = "[链接文字](" + url + ")";
            urlStart = start + replacement.find(url);
        }
        else
        {
            replacement = "[" + selected + "](" + url + ")";
            urlStart = start + selected.size() + 3;
        }

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        ReplaceRange(start, end, replacement);
        SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(urlStart),
            static_cast<sptr_t>(urlStart + url.size()));
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
        FocusEditor();
    }

    void EditorHost::InsertFootnote()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        const std::size_t end = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        const std::string text = GetRange(0, length);

        // 扫描已有的 [^n] 引用与定义，取最大编号 + 1，避免重复编号。
        int nextId = 1;
        std::size_t pos = 0;
        while ((pos = text.find("[^", pos)) != std::string::npos)
        {
            std::size_t i = pos + 2;
            const std::size_t digitsBegin = i;
            while (i < text.size() && text[i] >= '0' && text[i] <= '9')
            {
                ++i;
            }
            if (i > digitsBegin && i < text.size() && text[i] == ']')
            {
                int id = 0;
                for (std::size_t k = digitsBegin; k < i && id <= 100000; ++k)
                {
                    id = id * 10 + (text[k] - '0');
                }
                if (id >= nextId)
                {
                    nextId = id + 1;
                }
                pos = i + 1;
            }
            else
            {
                ++pos;
            }
        }

        const std::string marker = "[^" + std::to_string(nextId) + "]";
        const std::string placeholder = "脚注内容";
        const std::string definition = marker + ": " + placeholder;

        std::string tail;
        if (end >= length)
        {
            // 引用插在文档末尾时，定义需与引用之间保留空行分隔。
            tail = "\n\n" + definition;
        }
        else if (text.empty())
        {
            tail = definition;
        }
        else if (text.size() >= 2 && text[text.size() - 1] == '\n'
            && text[text.size() - 2] == '\n')
        {
            tail = definition;
        }
        else if (text.back() == '\n')
        {
            tail = "\n" + definition;
        }
        else
        {
            tail = "\n\n" + definition;
        }
        const std::size_t tailOffset = tail.size() - definition.size();

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        // 先追加定义，再在选区末尾插入引用；引用插入会把文末定义整体后移。
        ReplaceRange(length, length, tail);
        ReplaceRange(end, end, marker);
        const std::size_t definitionPos = length + marker.size() + tailOffset;
        const std::size_t placeholderStart = definitionPos + marker.size() + 2;
        SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(placeholderStart),
            static_cast<sptr_t>(placeholderStart + placeholder.size()));
        SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
        FocusEditor();
    }

    bool EditorHost::IsWholeWordMatchAt(std::size_t start, std::size_t end) const
    {
        if (sciWindow_ == nullptr || start >= end)
        {
            return false;
        }
        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        if (end > length)
        {
            return false;
        }
        // 只取匹配两侧各 4 字节的上下文，避免全字匹配时复制整篇文档。
        const std::size_t windowStart = start >= 4 ? start - 4 : 0;
        const std::size_t windowEnd = std::min(length, end + 4);
        const std::string local = GetRange(windowStart, windowEnd);
        return text::isWholeWordMatch(local, start - windowStart, end - windowStart);
    }

    int EditorHost::HighlightMatches(const std::string& query, const TextSearchOptions& options)
    {
        ClearSearchHighlights();
        if (sciWindow_ == nullptr)
        {
            return 0;
        }
        const std::string needle = ExpandSearchQuery(query, options.newlineMode);
        if (needle.empty())
        {
            return 0;
        }
        if (options.useRegex)
        {
            const std::string text = GetText();
            const auto matches = text::findAllMatches(text, needle, options.matchCase,
                options.wholeWord, true);
            if (matches.empty())
            {
                return 0;
            }
            SendMessageW(sciWindow_, SCI_SETINDICATORCURRENT, 2, 0);
            for (const auto& match : matches)
            {
                SendMessageW(sciWindow_, SCI_INDICATORFILLRANGE,
                    static_cast<WPARAM>(match.first),
                    static_cast<sptr_t>(match.second - match.first));
            }
            return static_cast<int>(matches.size());
        }

        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        SendMessageW(sciWindow_, SCI_SETSEARCHFLAGS,
            options.matchCase ? SCFIND_MATCHCASE : 0, 0);

        int count = 0;
        std::size_t position = 0;
        while (position <= length)
        {
            SendMessageW(sciWindow_, SCI_SETTARGETRANGE, position,
                static_cast<sptr_t>(length));
            const sptr_t found = SendMessageW(sciWindow_, SCI_SEARCHINTARGET,
                static_cast<WPARAM>(needle.size()),
                reinterpret_cast<LPARAM>(needle.c_str()));
            if (found < 0)
            {
                break;
            }
            const std::size_t start = static_cast<std::size_t>(
                SendMessageW(sciWindow_, SCI_GETTARGETSTART, 0, 0));
            const std::size_t end = static_cast<std::size_t>(
                SendMessageW(sciWindow_, SCI_GETTARGETEND, 0, 0));
            if (options.wholeWord && !IsWholeWordMatchAt(start, end))
            {
                position = start + 1;
                continue;
            }
            SendMessageW(sciWindow_, SCI_SETINDICATORCURRENT, 2, 0);
            SendMessageW(sciWindow_, SCI_INDICATORFILLRANGE, start,
                static_cast<sptr_t>(end - start));
            ++count;
            position = end > start ? end : start + 1;
        }
        return count;
    }

    bool EditorHost::FindNext(const std::string& query, const TextSearchOptions& options)
    {
        if (sciWindow_ == nullptr)
        {
            return false;
        }
        const std::string needle = ExpandSearchQuery(query, options.newlineMode);
        if (needle.empty())
        {
            return false;
        }
        if (options.useRegex)
        {
            const std::string text = GetText();
            const auto matches = text::findAllMatches(text, needle, options.matchCase,
                options.wholeWord, true);
            if (matches.empty())
            {
                return false;
            }
            const std::size_t caret = static_cast<std::size_t>(
                SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
            const auto chosen = std::find_if(matches.begin(), matches.end(),
                [caret](const std::pair<std::size_t, std::size_t>& match)
                {
                    return match.first >= caret;
                });
            const auto& target = chosen != matches.end() ? *chosen : matches.front();
            SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(target.first),
                static_cast<sptr_t>(target.second));
            SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
            return true;
        }

        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        SendMessageW(sciWindow_, SCI_SETSEARCHFLAGS,
            options.matchCase ? SCFIND_MATCHCASE : 0, 0);

        auto searchFrom = [&](std::size_t from) -> bool
        {
            while (from <= length)
            {
                SendMessageW(sciWindow_, SCI_SETTARGETRANGE, from,
                    static_cast<sptr_t>(length));
                const sptr_t found = SendMessageW(sciWindow_, SCI_SEARCHINTARGET,
                    static_cast<WPARAM>(needle.size()),
                    reinterpret_cast<LPARAM>(needle.c_str()));
                if (found < 0)
                {
                    return false;
                }
                const std::size_t start = static_cast<std::size_t>(
                    SendMessageW(sciWindow_, SCI_GETTARGETSTART, 0, 0));
                const std::size_t end = static_cast<std::size_t>(
                    SendMessageW(sciWindow_, SCI_GETTARGETEND, 0, 0));
                if (!options.wholeWord || IsWholeWordMatchAt(start, end))
                {
                    SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(start),
                        static_cast<sptr_t>(end));
                    SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
                    return true;
                }
                from = start + 1;
            }
            return false;
        };

        const std::size_t caret = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
        if (searchFrom(caret))
        {
            return true;
        }
        return searchFrom(0);
    }

    int EditorHost::ReplaceCurrent(const std::string& query, const std::string& replacement,
        const TextSearchOptions& options)
    {
        if (sciWindow_ == nullptr)
        {
            return 0;
        }
        const std::string needle = ExpandSearchQuery(query, options.newlineMode);
        if (needle.empty())
        {
            return 0;
        }
        if (options.useRegex)
        {
            try
            {
                const auto flags = std::regex::ECMAScript
                    | (options.matchCase ? std::regex::flag_type{} : std::regex::icase);
                const std::regex compiled(needle, flags);
                std::size_t start = static_cast<std::size_t>(
                    SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
                std::size_t end = static_cast<std::size_t>(
                    SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
                std::string selected = GetRange(start, end);
                bool selectionMatches = std::regex_match(selected, compiled)
                    && (!options.wholeWord || IsWholeWordMatchAt(start, end));
                if (!selectionMatches)
                {
                    if (!FindNext(query, options))
                    {
                        return 0;
                    }
                    start = static_cast<std::size_t>(
                        SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
                    end = static_cast<std::size_t>(
                        SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
                    selected = GetRange(start, end);
                    if (!std::regex_match(selected, compiled))
                    {
                        return 0;
                    }
                }
                const std::string replaced = std::regex_replace(selected, compiled, replacement);
                SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
                ReplaceRange(start, end, replaced);
                SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(start),
                    static_cast<sptr_t>(start + replaced.size()));
                SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
                HighlightMatches(query, options);
                FocusEditor();
                return 1;
            }
            catch (const std::regex_error&)
            {
                return 0;
            }
        }

        std::size_t start = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
        std::size_t end = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
        const std::string selected = GetRange(start, end);
        const bool selectionMatches = (!options.wholeWord || IsWholeWordMatchAt(start, end))
            && (options.matchCase
                ? selected == needle
                : EqualsAsciiIgnoreCase(selected, needle));
        if (!selectionMatches)
        {
            if (!FindNext(query, options))
            {
                return 0;
            }
            start = static_cast<std::size_t>(
                SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
            end = static_cast<std::size_t>(
                SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
        }

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        ReplaceRange(start, end, replacement);
        SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(start),
            static_cast<sptr_t>(start + replacement.size()));
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
        HighlightMatches(query, options);
        FocusEditor();
        return 1;
    }

    int EditorHost::ReplaceAll(const std::string& query, const std::string& replacement,
        const TextSearchOptions& options)
    {
        if (sciWindow_ == nullptr)
        {
            return 0;
        }
        const std::string needle = ExpandSearchQuery(query, options.newlineMode);
        if (needle.empty())
        {
            return 0;
        }
        if (options.useRegex)
        {
            const std::string text = GetText();
            const auto matches = text::findAllMatches(text, needle, options.matchCase,
                options.wholeWord, true);
            if (matches.empty())
            {
                return 0;
            }
            const std::string replaced = text::replaceAllMatches(text, needle, replacement,
                options.matchCase, options.wholeWord, true);
            SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
            ReplaceRange(0, text.size(), replaced);
            SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
            HighlightMatches(query, options);
            FocusEditor();
            return static_cast<int>(matches.size());
        }

        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        SendMessageW(sciWindow_, SCI_SETSEARCHFLAGS,
            options.matchCase ? SCFIND_MATCHCASE : 0, 0);

        std::vector<std::pair<std::size_t, std::size_t>> matches;
        std::size_t position = 0;
        while (position <= length)
        {
            SendMessageW(sciWindow_, SCI_SETTARGETRANGE, position,
                static_cast<sptr_t>(length));
            const sptr_t found = SendMessageW(sciWindow_, SCI_SEARCHINTARGET,
                static_cast<WPARAM>(needle.size()),
                reinterpret_cast<LPARAM>(needle.c_str()));
            if (found < 0)
            {
                break;
            }
            const std::size_t start = static_cast<std::size_t>(
                SendMessageW(sciWindow_, SCI_GETTARGETSTART, 0, 0));
            const std::size_t end = static_cast<std::size_t>(
                SendMessageW(sciWindow_, SCI_GETTARGETEND, 0, 0));
            if (!options.wholeWord || IsWholeWordMatchAt(start, end))
            {
                matches.emplace_back(start, end);
                position = end > start ? end : start + 1;
            }
            else
            {
                position = start + 1;
            }
        }

        if (matches.empty())
        {
            return 0;
        }

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        for (std::size_t index = matches.size(); index-- > 0;)
        {
            ReplaceRange(matches[index].first, matches[index].second, replacement);
        }
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);

        const int count = static_cast<int>(matches.size());
        HighlightMatches(query, options);
        FocusEditor();
        return count;
    }

    void EditorHost::ClearSearchHighlights()
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        SendMessageW(sciWindow_, SCI_SETINDICATORCURRENT, 2, 0);
        SendMessageW(sciWindow_, SCI_INDICATORCLEARRANGE, 0,
            static_cast<sptr_t>(length));
    }

    void EditorHost::UpdateKeywordHighlight()
    {
        if (sciWindow_ == nullptr || loading_ || keywordHighlightBusy_)
        {
            return;
        }
        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        const std::size_t selStart = GetSelectionStart();
        const std::size_t selEnd = std::min(GetSelectionEnd(), length);

        // 仅当选中单个不含空白的短词（关键字 / 标识符）时启用全文匹配高亮。
        std::string query;
        if (selEnd > selStart && selEnd - selStart <= 64)
        {
            const std::string candidate = GetRange(selStart, selEnd);
            if (candidate.find_first_of(" \t\r\n") == std::string::npos)
            {
                query = candidate;
            }
        }
        if (!query.empty() && query == keywordHighlightText_
            && keywordHighlightRevision_ == keywordHighlightDocRevision_)
        {
            return;
        }
        if (query.empty() && keywordHighlightText_.empty())
        {
            return;
        }

        keywordHighlightBusy_ = true;
        struct BusyReset
        {
            bool& flag;
            ~BusyReset() { flag = false; }
        } busyReset{ keywordHighlightBusy_ };

        SendMessageW(sciWindow_, SCI_SETINDICATORCURRENT, 5, 0);
        SendMessageW(sciWindow_, SCI_INDICATORCLEARRANGE, 0, static_cast<sptr_t>(length));
        keywordHighlightText_.clear();
        if (query.empty())
        {
            return;
        }

        // shortcut: 文档超过 2 MB 或匹配超过 2000 处时停止自动高亮, 需要时改为分块/可见区标注
        constexpr std::size_t kMaxDocumentBytes = 2u * 1024u * 1024u;
        constexpr std::size_t kMaxMatches = 2000;
        if (length <= kMaxDocumentBytes)
        {
            const std::string documentText = GetText();
            const bool wholeWord = IsWholeWordMatchAt(selStart, selEnd);
            const auto matches = text::findAllMatches(documentText, query, true, wholeWord, false, kMaxMatches);
            const std::size_t count = matches.size();
            for (std::size_t i = 0; i < count; ++i)
            {
                SendMessageW(sciWindow_, SCI_INDICATORFILLRANGE,
                    static_cast<WPARAM>(matches[i].first),
                    static_cast<sptr_t>(matches[i].second - matches[i].first));
            }
        }
        keywordHighlightText_ = query;
        keywordHighlightDocRevision_ = keywordHighlightRevision_;
    }

    bool EditorHost::UpdateFoldHoverAt(int x, int y)
    {
        if (sciWindow_ == nullptr || loading_)
        {
            return false;
        }
        int line = -1;
        const int margin0 = static_cast<int>(
            SendMessageW(sciWindow_, SCI_GETMARGINWIDTHN, 0, 0));
        const int margin1 = static_cast<int>(
            SendMessageW(sciWindow_, SCI_GETMARGINWIDTHN, 1, 0));
        const int foldWidth = static_cast<int>(
            SendMessageW(sciWindow_, SCI_GETMARGINWIDTHN, 2, 0));
        const int foldLeft = margin0 + margin1;
        if (foldWidth > 0 && x >= foldLeft && x < foldLeft + foldWidth)
        {
            const int lineHeight = std::max(1, static_cast<int>(
                SendMessageW(sciWindow_, SCI_TEXTHEIGHT, 0, 0)));
            const int displayLine = static_cast<int>(
                SendMessageW(sciWindow_, SCI_GETFIRSTVISIBLELINE, 0, 0)) + y / lineHeight;
            const int docLine = static_cast<int>(SendMessageW(sciWindow_, SCI_DOCLINEFROMVISIBLE,
                static_cast<WPARAM>(displayLine), 0));
            const int lineCount = GetLineCount();
            if (docLine >= 0 && docLine < lineCount)
            {
                // 折叠箭头由 Scintilla 根据折叠层级动态绘制，不在文档 marker 中；
                // 有子层级的标题行才会显示箭头。
                const int level = static_cast<int>(SendMessageW(sciWindow_, SCI_GETFOLDLEVEL,
                    static_cast<WPARAM>(docLine), 0));
                const int nextLevel = docLine + 1 < lineCount
                    ? static_cast<int>(SendMessageW(sciWindow_, SCI_GETFOLDLEVEL,
                        static_cast<WPARAM>(docLine + 1), 0)) & SC_FOLDLEVELNUMBERMASK
                    : 0;
                if ((level & SC_FOLDLEVELHEADERFLAG) != 0
                    && (level & SC_FOLDLEVELNUMBERMASK) < nextLevel)
                {
                    line = docLine;
                }
            }
        }
        if (line != foldHoverLine_)
        {
            if (foldHoverLine_ >= 0 && foldHoverLine_ < GetLineCount())
            {
                SendMessageW(sciWindow_, SCI_MARKERDELETE,
                    static_cast<WPARAM>(foldHoverLine_), kFoldHoverMarker);
            }
            foldHoverLine_ = line;
            if (foldHoverLine_ >= 0)
            {
                SendMessageW(sciWindow_, SCI_MARKERADD,
                    static_cast<WPARAM>(foldHoverLine_), kFoldHoverMarker);
            }
        }
        return foldHoverLine_ >= 0;
    }

    void EditorHost::ClearFoldHover()
    {
        foldHoverTracking_ = false;
        if (foldHoverLine_ < 0)
        {
            return;
        }
        const int line = foldHoverLine_;
        foldHoverLine_ = -1;
        if (sciWindow_ != nullptr && line < GetLineCount())
        {
            SendMessageW(sciWindow_, SCI_MARKERDELETE, static_cast<WPARAM>(line),
                kFoldHoverMarker);
        }
    }

    void EditorHost::SetIssues(const std::vector<TextIssue>& issues)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));

        for (int indicator = 0; indicator < 2; ++indicator)
        {
            SendMessageW(sciWindow_, SCI_SETINDICATORCURRENT, indicator, 0);
            SendMessageW(sciWindow_, SCI_INDICATORCLEARRANGE, 0, static_cast<sptr_t>(length));
        }

        for (const TextIssue& issue : issues)
        {
            const int indicator = issue.severity == IssueSeverity::ERROR_LEVEL ? 0 : 1;
            std::size_t from = std::min(issue.from, length);
            std::size_t to = std::min(std::max(issue.to, from + 1), length);
            if (from == length && length > 0)
            {
                from = length - 1;
                to = length;
            }
            if (to > from)
            {
                SendMessageW(sciWindow_, SCI_SETINDICATORCURRENT, indicator, 0);
                SendMessageW(sciWindow_, SCI_INDICATORFILLRANGE, from,
                    static_cast<sptr_t>(to - from));
            }
        }
    }

    void EditorHost::JumpToIssue(const TextIssue& issue)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        const std::size_t length = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        const std::size_t from = std::min(issue.from, length);
        const std::size_t to = std::min(std::max(issue.to, from), length);
        SendMessageW(sciWindow_, SCI_GOTOPOS, from, 0);
        SendMessageW(sciWindow_, SCI_SETSEL, from, static_cast<sptr_t>(to));
        SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
        FocusEditor();
    }

    void EditorHost::ArmContentTimer(int intervalMs)
    {
        if (hostWindow_ != nullptr)
        {
            SetTimer(hostWindow_, kContentTimerId, static_cast<UINT>(std::max(1, intervalMs)), nullptr);
        }
    }

    void EditorHost::ArmSessionTimer(int intervalMs)
    {
        if (hostWindow_) SetTimer(hostWindow_, kSessionTimerId, std::max(1, intervalMs), nullptr);
    }

    void EditorHost::ArmPreviewTimer()
    {
        if (hostWindow_ && !previewTimerPending_)
            previewTimerPending_ = SetTimer(hostWindow_, kPreviewTimerId, 16, nullptr) != 0;
    }

    void EditorHost::ArmValidationTimer(int intervalMs)
    {
        if (hostWindow_ != nullptr)
        {
            SetTimer(hostWindow_, kValidationTimerId, static_cast<UINT>(std::max(1, intervalMs)), nullptr);
        }
    }

    void EditorHost::CancelTimers()
    {
        if (hostWindow_ != nullptr)
        {
            KillTimer(hostWindow_, kContentTimerId);
            KillTimer(hostWindow_, kValidationTimerId);
            KillTimer(hostWindow_, kSessionTimerId);
            KillTimer(hostWindow_, kPreviewTimerId);
            previewTimerPending_ = false;
        }
    }

    int EditorHost::GetCursorLine() const
    {
        if (sciWindow_ == nullptr)
        {
            return 1;
        }
        const auto position = static_cast<sptr_t>(SendMessageW(sciWindow_, SCI_GETCURRENTPOS, 0, 0));
        return static_cast<int>(SendMessageW(sciWindow_, SCI_LINEFROMPOSITION, position, 0)) + 1;
    }

    int EditorHost::GetCursorColumn() const
    {
        if (sciWindow_ == nullptr)
        {
            return 1;
        }
        const auto position = static_cast<sptr_t>(SendMessageW(sciWindow_, SCI_GETCURRENTPOS, 0, 0));
        return static_cast<int>(SendMessageW(sciWindow_, SCI_GETCOLUMN, position, 0)) + 1;
    }

    int EditorHost::GetLineCount() const
    {
        if (sciWindow_ == nullptr)
        {
            return 1;
        }
        return static_cast<int>(SendMessageW(sciWindow_, SCI_GETLINECOUNT, 0, 0));
    }

    std::size_t EditorHost::GetSelectionCharCount() const
    {
        if (sciWindow_ == nullptr)
        {
            return 0;
        }
        const auto start = static_cast<sptr_t>(SendMessageW(sciWindow_, SCI_GETSELECTIONSTART, 0, 0));
        const auto end = static_cast<sptr_t>(SendMessageW(sciWindow_, SCI_GETSELECTIONEND, 0, 0));
        if (end <= start)
        {
            return 0;
        }
        auto count = [this](std::size_t a, std::size_t b) {
            return static_cast<std::size_t>(SendMessageW(sciWindow_, SCI_COUNTCHARACTERS, a, b));
        };
        const auto a = static_cast<std::size_t>(start), b = static_cast<std::size_t>(end);
        if (countedRevision_ == keywordHighlightRevision_ && countedStart_ == a && countedEnd_ > a
            && (countedEnd_ <= b || countedEnd_ - b < b - a))
        {
            if (b > countedEnd_) countedChars_ += count(countedEnd_, b);
            else if (b < countedEnd_) countedChars_ -= count(b, countedEnd_);
        }
        else countedChars_ = count(a, b);
        countedRevision_ = keywordHighlightRevision_;
        countedStart_ = a;
        countedEnd_ = b;
        return countedChars_;
    }

    int EditorHost::LineAtOffset(std::size_t offset) const
    {
        return static_cast<int>(SendMessageW(sciWindow_, SCI_LINEFROMPOSITION, offset, 0));
    }

    int EditorHost::SourceLine(int display) const
    {
        return static_cast<int>(SendMessageW(sciWindow_, SCI_DOCLINEFROMVISIBLE, display, 0));
    }

    int EditorHost::DisplayLine(int source) const
    {
        return static_cast<int>(SendMessageW(sciWindow_, SCI_VISIBLEFROMDOCLINE, source, 0));
    }

    int EditorHost::GetTopVisibleLine() const
    {
        if (sciWindow_ == nullptr)
        {
            return 0;
        }
        return static_cast<int>(SendMessageW(sciWindow_, SCI_GETFIRSTVISIBLELINE, 0, 0));
    }

    int EditorHost::GetMaxTopVisibleLine() const
    {
        if (sciWindow_ == nullptr)
        {
            return 0;
        }

        const int lineCount = static_cast<int>(
            SendMessageW(sciWindow_, SCI_GETLINECOUNT, 0, 0));
        const int visibleLines = std::max(1, static_cast<int>(
            SendMessageW(sciWindow_, SCI_LINESONSCREEN, 0, 0)));
        if (wrapMode_ == syntax::WrapMode::NONE)
        {
            return std::max(0, lineCount - visibleLines);
        }

        // 换行模式下顶部可见行是显示行：总显示行数 = 末行的显示行下标 + 末行折行数。
        // 该换算与全文行数相关，缓存后仅在文本/宽度/样式变化时失效。
        if (!displayLineCacheValid_)
        {
            const int lastLine = std::max(0, lineCount - 1);
            const int displayStart = static_cast<int>(
                SendMessageW(sciWindow_, SCI_VISIBLEFROMDOCLINE, lastLine, 0));
            const int wrapped = std::max(1, static_cast<int>(
                SendMessageW(sciWindow_, SCI_WRAPCOUNT, lastLine, 0)));
            cachedDisplayLineCount_ = displayStart + wrapped;
            displayLineCacheValid_ = true;
        }
        return std::max(0, cachedDisplayLineCount_ - visibleLines);
    }

    void EditorHost::SetTopVisibleLine(int line)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }
        SendMessageW(sciWindow_, SCI_SETFIRSTVISIBLELINE,
            static_cast<WPARAM>(std::max(0, line)), 0);
    }

    float EditorHost::GetLineHeightPx() const
    {
        if (sciWindow_ == nullptr)
        {
            return 0.0f;
        }
        const int height = static_cast<int>(
            SendMessageW(sciWindow_, SCI_TEXTHEIGHT, 0, 0));
        return static_cast<float>(std::max(1, height));
    }

    int EditorHost::GetWheelStepLines() const
    {
        UINT lines = 3;
        if (!SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0))
        {
            return 3;
        }
        if (lines == 0)
        {
            return 0;
        }
        if (lines == WHEEL_PAGESCROLL)
        {
            if (sciWindow_ == nullptr)
            {
                return 1;
            }
            const int visibleLines = static_cast<int>(
                SendMessageW(sciWindow_, SCI_LINESONSCREEN, 0, 0));
            return std::max(1, visibleLines - 1);
        }
        // Preserve the system's one- and two-line settings for high-resolution wheels.
        return static_cast<int>(std::min<UINT>(lines, 100u));
    }

    void EditorHost::ApplyPendingOrderedListRenumber()
    {
        if (!pendingListRenumber_)
        {
            return;
        }
        pendingListRenumber_ = false;
        if (sciWindow_ == nullptr || loading_ || suppressListRenumber_
            || (language_ != TextLanguage::MARKDOWN && language_ != TextLanguage::PLAIN_TEXT))
        {
            pendingDeletedText_.clear();
            return;
        }

        const std::size_t position = pendingRenumberPosition_;
        const std::string deletedText = std::move(pendingDeletedText_);
        pendingDeletedText_.clear();

        const std::string text = GetText();
        const ListEditResult result = renumberOrderedListAfterDelete(text, position, deletedText);
        if (result.changes.empty())
        {
            return;
        }

        suppressListRenumber_ = true;
        const std::size_t selectionStart = GetSelectionStart();
        const std::size_t selectionEnd = GetSelectionEnd();

        std::vector<TextChange> descending = result.changes;
        std::sort(descending.begin(), descending.end(),
            [](const TextChange& left, const TextChange& right) { return left.from > right.from; });

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        for (const TextChange& change : descending)
        {
            ReplaceRange(change.from, change.to, change.insert);
        }
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);

        std::vector<TextChange> ascending = result.changes;
        std::sort(ascending.begin(), ascending.end(),
            [](const TextChange& left, const TextChange& right) { return left.from < right.from; });
        const auto mapPosition = [&ascending](std::size_t offset)
        {
            std::int64_t delta = 0;
            for (const TextChange& change : ascending)
            {
                if (offset <= change.from)
                {
                    break;
                }
                if (offset >= change.to)
                {
                    delta += static_cast<std::int64_t>(change.insert.size())
                        - static_cast<std::int64_t>(change.to - change.from);
                    continue;
                }
                return static_cast<std::size_t>(static_cast<std::int64_t>(change.from) + delta
                    + static_cast<std::int64_t>(change.insert.size()));
            }
            return static_cast<std::size_t>(std::max<std::int64_t>(
                0, static_cast<std::int64_t>(offset) + delta));
        };
        const std::size_t newStart = mapPosition(selectionStart);
        const std::size_t newEnd = mapPosition(selectionEnd);
        SendMessageW(sciWindow_, SCI_SETSEL, static_cast<WPARAM>(newStart), static_cast<LPARAM>(newEnd));
        SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
        suppressListRenumber_ = false;
    }

    LRESULT CALLBACK EditorHost::SubclassProc(HWND hwnd, UINT message, WPARAM wParam,
        LPARAM lParam, UINT_PTR, DWORD_PTR referenceData)
    {
        auto* self = reinterpret_cast<EditorHost*>(referenceData);
        if (self != nullptr)
        {
            const LRESULT result = self->HandleMessage(hwnd, message, wParam, lParam);
            if (result != -1)
            {
                return result;
            }
        }
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

    LRESULT CALLBACK EditorHost::InputSubclassProc(HWND hwnd, UINT message, WPARAM wParam,
        LPARAM lParam, UINT_PTR, DWORD_PTR referenceData)
    {
        auto* self = reinterpret_cast<EditorHost*>(referenceData);
        if (self == nullptr)
        {
            return DefSubclassProc(hwnd, message, wParam, lParam);
        }

        if ((message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK)
            && self->callbacks_.onEditorMouseDown)
        {
            self->callbacks_.onEditorMouseDown();
        }

        // 折叠箭头悬浮：位于可折叠行的箭头区域时叠加 VS Code 风格圆角底并显示手型光标。
        if (message == WM_MOUSEMOVE)
        {
            const int x = static_cast<short>(LOWORD(lParam));
            const int y = static_cast<short>(HIWORD(lParam));
            const bool overFold = self->UpdateFoldHoverAt(x, y);
            if (!self->foldHoverTracking_)
            {
                TRACKMOUSEEVENT tracking{};
                tracking.cbSize = sizeof(tracking);
                tracking.dwFlags = TME_LEAVE;
                tracking.hwndTrack = hwnd;
                if (TrackMouseEvent(&tracking))
                {
                    self->foldHoverTracking_ = true;
                }
            }
            const LRESULT result = DefSubclassProc(hwnd, message, wParam, lParam);
            if (overFold)
            {
                ::SetCursor(::LoadCursorW(nullptr, IDC_HAND));
            }
            return result;
        }
        if (message == WM_MOUSELEAVE)
        {
            self->ClearFoldHover();
        }
        else if (message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL)
        {
            self->ClearFoldHover();
        }
        else if (message == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT)
        {
            POINT pt{};
            if (::GetCursorPos(&pt) && ::ScreenToClient(hwnd, &pt)
                && self->UpdateFoldHoverAt(pt.x, pt.y))
            {
                ::SetCursor(::LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
        }

        // 分屏同步：由宿主决定是否接管滚轮；未接管时保持 Scintilla 原生滚动。
        if (message == WM_MOUSEWHEEL && self->callbacks_.onWheel)
        {
            POINT point;
            point.x = static_cast<short>(LOWORD(lParam));
            point.y = static_cast<short>(HIWORD(lParam));
            if (self->callbacks_.onWheel(
                static_cast<int>(GET_WHEEL_DELTA_WPARAM(wParam)), point))
            {
                return 0;
            }
        }

        if (self->callbacks_.onShortcut == nullptr)
        {
            return DefSubclassProc(hwnd, message, wParam, lParam);
        }

        if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN)
        {
            self->suppressNextChar_ = false;

            int modifiers = 0;
            if ((GetKeyState(VK_CONTROL) & 0x8000) != 0)
            {
                modifiers |= SCMOD_CTRL;
            }
            if ((GetKeyState(VK_SHIFT) & 0x8000) != 0)
            {
                modifiers |= SCMOD_SHIFT;
            }
            if ((GetKeyState(VK_MENU) & 0x8000) != 0)
            {
                modifiers |= SCMOD_ALT;
            }

            // 先置位再回调：快捷键可能同步打开模态对话框并重入消息循环，
            // 若回调返回后才置位，紧随其后的 WM_CHAR 会把控制字符（如 Ctrl+T 的 0x14）
            // 插入文档。
            self->suppressNextChar_ = true;
            if (self->callbacks_.onShortcut(static_cast<int>(wParam), modifiers))
            {
                return 0;
            }
            self->suppressNextChar_ = false;
        }
        else if (message == WM_CHAR)
        {
            if (self->suppressNextChar_)
            {
                self->suppressNextChar_ = false;
                return 0;
            }
        }

        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

    LRESULT EditorHost::HandleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == kListRenumberMessage)
        {
            ApplyPendingOrderedListRenumber();
            return 0;
        }

        // 滚轮可能落在宿主浮层而非 Scintilla 子窗口，这里统一转交分屏同步。
        if (message == WM_MOUSEWHEEL && callbacks_.onWheel)
        {
            POINT point;
            point.x = static_cast<short>(LOWORD(lParam));
            point.y = static_cast<short>(HIWORD(lParam));
            if (callbacks_.onWheel(
                static_cast<int>(GET_WHEEL_DELTA_WPARAM(wParam)), point))
            {
                return 0;
            }
        }

        switch (message)
        {
        case WM_NOTIFY:
        {
            if (lParam == 0)
            {
                break;
            }
            auto* notification = reinterpret_cast<SCNotification*>(lParam);
            switch (notification->nmhdr.code)
            {
            case SCN_MODIFIED:
                displayLineCacheValid_ = false;   // 文本变化会改变换行后的显示行数
                if ((notification->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) != 0)
                {
                    textSnapshot_.reset();
                    ++keywordHighlightRevision_;
                    UpdateLineNumberMarginWidth();
                }
                if (!loading_
                    && (notification->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) != 0)
                {
                    // 删除完成后再重排：SCN_MODIFIED 期间禁止修改文档，延迟到消息循环中执行。
                    if ((notification->modificationType & SC_MOD_DELETETEXT) != 0
                        && !suppressListRenumber_
                        && (notification->modificationType & (SC_PERFORMED_UNDO | SC_PERFORMED_REDO)) == 0
                        && (language_ == TextLanguage::MARKDOWN || language_ == TextLanguage::PLAIN_TEXT))
                    {
                        pendingListRenumber_ = true;
                        pendingRenumberPosition_ = notification->position > 0
                            ? static_cast<std::size_t>(notification->position) : 0;
                        pendingDeletedText_.clear();
                        if (notification->text != nullptr && notification->length > 0)
                        {
                            pendingDeletedText_.assign(notification->text,
                                static_cast<std::size_t>(notification->length));
                        }
                        PostMessageW(hwnd, kListRenumberMessage, 0, 0);
                    }
                    if (callbacks_.onTextModified)
                    {
                        callbacks_.onTextModified();
                    }
                }
                break;
            case SCN_UPDATEUI:
                // 静默加载期间忽略光标/选区回调：此时 SETTEXT 会先触发一次光标归零，
                // 回调若记录该位置会覆盖刚恢复的文档光标，导致会话记忆丢失。
                if (!loading_ && (notification->updated & SC_UPDATE_SELECTION) != 0
                    && callbacks_.onSelectionChanged)
                {
                    callbacks_.onSelectionChanged();
                }
                if (!loading_ && (notification->updated & SC_UPDATE_V_SCROLL) != 0)
                {
                    ClearFoldHover();   // 滚动后折叠悬浮底所在行失效，等待鼠标移动重新命中
                    if (callbacks_.onScroll)
                    {
                        callbacks_.onScroll();
                    }
                }
                if (!loading_
                    && (notification->updated & (SC_UPDATE_SELECTION | SC_UPDATE_CONTENT)) != 0)
                {
                    UpdateBraceHighlight();
                    UpdateKeywordHighlight();
                }
                break;
            case SCN_KEY:
                // Scintilla 5 不再主动发送 SCN_KEY，键盘输入由 InputSubclassProc 处理。
                break;
            default:
                break;
            }
            break;
        }
        case WM_TIMER:
            if (wParam == kContentTimerId)
            {
                KillTimer(hwnd, kContentTimerId);
                if (callbacks_.onContentTimer)
                {
                    callbacks_.onContentTimer();
                }
                return 0;
            }
            if (wParam == kSessionTimerId)
            {
                KillTimer(hwnd, kSessionTimerId);
                if (callbacks_.onSessionTimer) callbacks_.onSessionTimer();
                return 0;
            }
            if (wParam == kPreviewTimerId)
            {
                KillTimer(hwnd, kPreviewTimerId);
                previewTimerPending_ = false;
                if (callbacks_.onPreviewTimer) callbacks_.onPreviewTimer();
                return 0;
            }
            if (wParam == kValidationTimerId)
            {
                KillTimer(hwnd, kValidationTimerId);
                if (callbacks_.onValidationTimer)
                {
                    callbacks_.onValidationTimer();
                }
                return 0;
            }
            break;
        case WM_DESTROY:
            KillTimer(hwnd, kSessionTimerId);
            KillTimer(hwnd, kPreviewTimerId);
            KillTimer(hwnd, kContentTimerId);
            KillTimer(hwnd, kValidationTimerId);
            break;
        default:
            break;
        }
        return -1;
    }
}
