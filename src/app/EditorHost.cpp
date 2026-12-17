#include "EditorHost.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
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
            switch (language)
            {
            case TextLanguage::JSON:
                return "json";
            case TextLanguage::YAML:
                return "yaml";
            case TextLanguage::MARKDOWN:
                return "markdown";
            case TextLanguage::PLAIN_TEXT:
            default:
                return "null";
            }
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
        SendMessageW(sciWindow_, SCI_SETTABWIDTH, 2, 0);
        SendMessageW(sciWindow_, SCI_SETUSETABS, 0, 0);
        SendMessageW(sciWindow_, SCI_SETINDENT, 2, 0);
        SendMessageW(sciWindow_, SCI_SETTABINDENTS, TRUE, 0);
        SendMessageW(sciWindow_, SCI_SETBACKSPACEUNINDENTS, TRUE, 0);
        SendMessageW(sciWindow_, SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
        SendMessageW(sciWindow_, SCI_SETMARGINWIDTHN, 0, 48);
        SendMessageW(sciWindow_, SCI_SETMARGINWIDTHN, 1, 0);
        SendMessageW(sciWindow_, SCI_SETMARGINWIDTHN, 2, 0);
        SendMessageW(sciWindow_, SCI_SETMARGINLEFT, 1, 6);
        SendMessageW(sciWindow_, SCI_SETMARGINRIGHT, 1, 0);
        SendMessageW(sciWindow_, SCI_SETCARETLINEVISIBLE, TRUE, 0);
        SendMessageW(sciWindow_, SCI_SETCARETSTYLE, CARETSTYLE_LINE, 0);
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
        SendMessageW(sciWindow_, SCI_SETWRAPMODE, wrap_ ? SC_WRAP_WORD : SC_WRAP_NONE, 0);
    }

    void EditorHost::SetLanguage(TextLanguage language)
    {
        language_ = language;
        if (sciWindow_ == nullptr)
        {
            return;
        }

        ILexer5* lexer = ::CreateLexer(LexerName(language));
        if (lexer == nullptr)
        {
            lexer = ::CreateLexer("null");
        }
        SendMessageW(sciWindow_, SCI_SETILEXER, 0, reinterpret_cast<sptr_t>(lexer));
        ApplyColors();
        SendMessageW(sciWindow_, SCI_COLOURISE, 0, static_cast<sptr_t>(-1));
    }

    void EditorHost::SetTextSilently(const std::string& utf8Text, std::size_t caretPosition)
    {
        if (sciWindow_ == nullptr)
        {
            return;
        }

        loading_ = true;
        pendingListRenumber_ = false;
        pendingDeletedText_.clear();
        SendMessageW(sciWindow_, SCI_SETTEXT, 0, reinterpret_cast<LPARAM>(utf8Text.c_str()));
        SendMessageW(sciWindow_, SCI_EMPTYUNDOBUFFER, 0, 0);
        SendMessageW(sciWindow_, SCI_SETSAVEPOINT, 0, 0);
        // 用 GOTOPOS 而不是 SETCURRENTPOS：隐藏/未布局状态下 SETCURRENTPOS 可能不生效，
        // 加载完成后光标会停留在 0，导致会话记忆的编辑位置丢失。
        SendMessageW(sciWindow_, SCI_GOTOPOS, static_cast<WPARAM>(caretPosition), 0);
        SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
        loading_ = false;
    }

    std::string EditorHost::GetText() const
    {
        if (sciWindow_ == nullptr)
        {
            return {};
        }

        const int length = static_cast<int>(SendMessageW(sciWindow_, SCI_GETLENGTH, 0, 0));
        if (length <= 0)
        {
            return {};
        }

        std::vector<char> buffer(static_cast<std::size_t>(length) + 1, '\0');
        SendMessageW(sciWindow_, SCI_GETTEXT, static_cast<WPARAM>(length + 1),
            reinterpret_cast<LPARAM>(buffer.data()));
        return std::string(buffer.data(), static_cast<std::size_t>(length));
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
        SendMessageW(sciWindow_, SCI_COLOURISE, 0, static_cast<sptr_t>(-1));
    }

    void EditorHost::ApplyPalette(const EditorPalette& palette)
    {
        palette_ = palette;
        if (sciWindow_ == nullptr)
        {
            return;
        }

        ApplyColors();
        SendMessageW(sciWindow_, SCI_COLOURISE, 0, static_cast<sptr_t>(-1));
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
        wrap_ = wrap;
        displayLineCacheValid_ = false;
        if (sciWindow_ != nullptr)
        {
            SendMessageW(sciWindow_, SCI_SETWRAPMODE, wrap ? SC_WRAP_WORD : SC_WRAP_NONE, 0);
        }
    }

    void EditorHost::SetDefaultStyles()
    {
        const EditorPalette& palette = palette_;

        // 按语言切换正文字体：Markdown / 纯文本用中文主字体，
        // JSON / YAML 等配置文件用代码字体，保证缩进与符号对齐。
        const fonts::Role textRole = (language_ == TextLanguage::JSON
            || language_ == TextLanguage::YAML) ? fonts::Role::CODE : fonts::Role::UI;
        const std::string textFont = fonts::familyUtf8(textRole);
        const std::string codeFont = fonts::familyUtf8(fonts::Role::CODE);

        SendMessageW(sciWindow_, SCI_STYLESETFONT, STYLE_DEFAULT,
            reinterpret_cast<LPARAM>(textFont.c_str()));
        SendMessageW(sciWindow_, SCI_STYLESETSIZE, STYLE_DEFAULT, 12);
        SendMessageW(sciWindow_, SCI_STYLESETFORE, STYLE_DEFAULT, palette.foreground);
        SendMessageW(sciWindow_, SCI_STYLESETBACK, STYLE_DEFAULT, palette.background);
        SendMessageW(sciWindow_, SCI_STYLECLEARALL, 0, 0);

        // 行间距：上下各补 3px，贴近设计稿的舒展排版
        SendMessageW(sciWindow_, SCI_SETEXTRAASCENT, 3, 0);
        SendMessageW(sciWindow_, SCI_SETEXTRADESCENT, 3, 0);

        SendMessageW(sciWindow_, SCI_STYLESETFORE, STYLE_LINENUMBER, palette.gutterForeground);
        SendMessageW(sciWindow_, SCI_STYLESETBACK, STYLE_LINENUMBER, palette.gutterBackground);
        SendMessageW(sciWindow_, SCI_STYLESETFONT, STYLE_LINENUMBER,
            reinterpret_cast<LPARAM>(codeFont.c_str()));
        SendMessageW(sciWindow_, SCI_STYLESETSIZE, STYLE_LINENUMBER, 10);
        SendMessageW(sciWindow_, SCI_SETMARGINBACKN, 0, palette.gutterBackground);

        SendMessageW(sciWindow_, SCI_SETCARETFORE, palette.caret, 0);
        SendMessageW(sciWindow_, SCI_SETCARETLINEBACK, palette.currentLine, 0);
        SendMessageW(sciWindow_, SCI_SETCARETLINEVISIBLEALWAYS, TRUE, 0);
        // 选中背景：完全不透明，边界清晰；前景沿用语法颜色，保证文字可读性
        SendMessageW(sciWindow_, SCI_SETSELBACK, TRUE, palette.selection);
        SendMessageW(sciWindow_, SCI_SETSELALPHA, SC_ALPHA_NOALPHA, 0);
        SendMessageW(sciWindow_, SCI_SETADDITIONALSELALPHA, SC_ALPHA_NOALPHA, 0);
        SendMessageW(sciWindow_, SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_INACTIVE_BACK,
            RgbaColor(palette.selection, 255));
        SendMessageW(sciWindow_, SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_INACTIVE_TEXT,
            RgbaColor(palette.foreground, 255));
        SendMessageW(sciWindow_, SCI_STYLESETFORE, STYLE_BRACELIGHT, palette.keyword);
        SendMessageW(sciWindow_, SCI_STYLESETBOLD, STYLE_BRACELIGHT, TRUE);
        SendMessageW(sciWindow_, SCI_STYLESETFORE, STYLE_BRACEBAD, palette.error);
        SendMessageW(sciWindow_, SCI_STYLESETBOLD, STYLE_BRACEBAD, TRUE);
        SendMessageW(sciWindow_, SCI_STYLESETFORE, STYLE_INDENTGUIDE, palette.gutterForeground);

        SendMessageW(sciWindow_, SCI_INDICSETFORE, 0, palette.error);
        SendMessageW(sciWindow_, SCI_INDICSETFORE, 1,
            palette.isDark ? RGB(255, 184, 108) : RGB(154, 103, 0));
        SendMessageW(sciWindow_, SCI_SETWHITESPACEFORE, TRUE, palette.whitespace);
        SendMessageW(sciWindow_, SCI_SETWHITESPACESIZE, 2, 0);
    }

    void EditorHost::ApplyStyle(int style, int foreground, bool bold, bool italic)
    {
        SendMessageW(sciWindow_, SCI_STYLESETFORE, style, foreground);
        SendMessageW(sciWindow_, SCI_STYLESETBOLD, style, bold ? TRUE : FALSE);
        SendMessageW(sciWindow_, SCI_STYLESETITALIC, style, italic ? TRUE : FALSE);
    }

    void EditorHost::ApplyLexerStyles()
    {
        const EditorPalette& palette = palette_;

        switch (language_)
        {
        case TextLanguage::JSON:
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
            ApplyStyle(SCE_JSON_ERROR, palette.error, true);
            break;
        case TextLanguage::YAML:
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
            break;
        case TextLanguage::MARKDOWN:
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
            ApplyStyle(SCE_MARKDOWN_FRONT_MARK, palette.marker);
            ApplyStyle(SCE_MARKDOWN_FRONT, palette.foreground);
            ApplyStyle(SCE_MARKDOWN_FRONT_KEY, palette.property);
            for (int level = 0; level < 6; ++level)
            {
                const int style = SCE_MARKDOWN_HEADER1 + level;
                ApplyStyle(style, palette.heading, true);
                SendMessageW(sciWindow_, SCI_STYLESETSIZE, style, 18 - level);
            }
            break;
        case TextLanguage::PLAIN_TEXT:
        default:
            break;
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
        const int line = static_cast<int>(
            SendMessageW(sciWindow_, SCI_LINEFROMPOSITION, caret, 0));
        const std::size_t lineStart = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_POSITIONFROMLINE, static_cast<WPARAM>(line), 0));
        const std::size_t lineEnd = static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_GETLINEENDPOSITION, static_cast<WPARAM>(line), 0));

        const std::string lineText = GetRange(lineStart, lineEnd);
        const std::size_t relativeCaret = caret >= lineStart ? caret - lineStart : 0;
        const ListEnterResult result = continueListOnEnter(lineText, relativeCaret);
        if (!result.handled)
        {
            return false;
        }

        SendMessageW(sciWindow_, SCI_BEGINUNDOACTION, 0, 0);
        ReplaceRange(lineStart + result.replaceFrom, lineStart + result.replaceTo, result.insert);
        SendMessageW(sciWindow_, SCI_ENDUNDOACTION, 0, 0);
        const std::size_t newPosition = lineStart + result.replaceFrom + result.insert.size();
        SendMessageW(sciWindow_, SCI_GOTOPOS, newPosition, 0);
        SendMessageW(sciWindow_, SCI_SCROLLCARET, 0, 0);
        return true;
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
        return static_cast<std::size_t>(
            SendMessageW(sciWindow_, SCI_COUNTCHARACTERS, start, static_cast<sptr_t>(end)));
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
        if (!wrap_)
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
        return static_cast<int>(std::min<UINT>(lines, 100));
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
                if (!loading_ && (notification->updated & SC_UPDATE_V_SCROLL) != 0
                    && callbacks_.onScroll)
                {
                    callbacks_.onScroll();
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
            KillTimer(hwnd, kContentTimerId);
            KillTimer(hwnd, kValidationTimerId);
            break;
        default:
            break;
        }
        return -1;
    }
}
