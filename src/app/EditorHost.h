#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ZufyUIWidgets.h"
#include "ZufyUIWindowTool.h"

#include "core/MarkdownListService.h"
#include "core/SyntaxHighlight.h"
#include "core/TextTypes.h"
#include "EditorThemes.h"

namespace Scintilla
{
    class ILexer5;
}

namespace easypad
{
    /**
     * @brief 把 Scintilla 编辑窗口嵌入 ZufyUI 的 HwndView 宿主，并封装编辑命令。
     * @details Scintilla 负责大文档渲染、语法高亮、撤销/重做、选择和输入法；
     *          ZufyUI 负责应用外壳与其余界面。
     */
    class EditorHost
    {
    public:
        struct Callbacks
        {
            std::function<void()> onTextModified;
            std::function<void()> onSelectionChanged;
            std::function<void()> onContentTimer;
            std::function<void()> onSessionTimer;
            std::function<void()> onPreviewTimer;
            std::function<void()> onValidationTimer;
            std::function<bool(int key, int modifiers)> onShortcut;
            /** @brief 纵向滚动位置变化（滚轮、拖动滚动条、键盘翻页）。 */
            std::function<void()> onScroll;
            /** @brief 滚轮消息（delta 为带符号的滚轮增量，point 为屏幕坐标）；返回 true 表示已处理。 */
            std::function<bool(int delta, POINT screenPoint)> onWheel;
            /** @brief 编辑区鼠标按下（用于退出预览内联编辑等外围状态）。 */
            std::function<void()> onEditorMouseDown;
        };

        EditorHost(ZufyUI::Window& window, Callbacks callbacks);
        ~EditorHost();

        EditorHost(const EditorHost&) = delete;
        EditorHost& operator=(const EditorHost&) = delete;

        std::shared_ptr<ZufyUI::HwndView> GetView() const { return view_; }
        HWND GetWindowHandle() const { return sciWindow_; }
        bool IsValid() const { return sciWindow_ != nullptr; }

        void SetLanguage(TextLanguage language);
        TextLanguage GetLanguage() const { return language_; }

        void SetTextSilently(const std::string& utf8Text, std::size_t caretPosition = 0);
        void LoadSnapshot(const std::shared_ptr<const std::string>& snapshot, std::size_t caret);
        std::size_t GetTextLength() const;
        std::shared_ptr<const std::string> TextSnapshot() const;
        std::string GetText() const;
        void ReplaceAllText(const std::string& utf8Text);
        void SetCursorPosition(std::size_t position);
        /** @brief 跳转到指定行（0 基）：移动光标到行首并滚动到可见位置；alignTop 为 true 时把该行置顶显示。 */
        void GoToLine(int line, bool alignTop = false);
        /** @brief 折叠（expand=false）或展开（expand=true）全部代码块，仅代码语言生效。 */
        void FoldAll(bool expand);
        /** @brief 折叠或展开光标所在当前层级的折叠分组，保持子层级折叠状态不变。 */
        void FoldCurrentLevel(bool expand);
        std::size_t GetCursorPosition() const;
        std::size_t GetSelectionStart() const;
        std::size_t GetSelectionEnd() const;
        std::string GetTextRange(std::size_t from, std::size_t to) const;
        void SelectRange(std::size_t from, std::size_t to);
        /** @brief 编辑器客户区像素坐标 → 文档字符位置；坐标无效时返回 npos。 */
        std::size_t PositionFromPoint(int xClient, int yClient) const;
        /** @brief 在光标处插入文本（替换选区），作为单个撤销步骤。 */
        void InsertText(const std::string& utf8Text);
        /** @brief 替换任意文本区间，作为单个撤销步骤。 */
        void ReplaceTextRange(std::size_t from, std::size_t to, const std::string& utf8Text);

        void ApplyTheme(EditorThemeId themeId);
        /** @brief 应用主题 JSON 解析出的自定义调色板。 */
        void ApplyPalette(const EditorPalette& palette);
        /** @brief 应用用户自定义高亮规则、配色覆盖与解析后的代码字体。 */
        void SetCodeHighlightSettings(const syntax::SyntaxHighlightSettings& settings,
            const std::string& resolvedCodeFont);
        EditorThemeId GetTheme() const { return theme_; }
        void SetWhitespaceVisible(bool visible);
        bool IsWhitespaceVisible() const { return showWhitespace_; }
        void SetWrap(bool wrap);
        /** @brief 自动换行模式：不换行 / 视口换行 / 参考列宽换行。 */
        void SetWrapMode(syntax::WrapMode mode);
        syntax::WrapMode GetWrapMode() const { return wrapMode_; }
        bool IsWrapEnabled() const { return wrapMode_ != syntax::WrapMode::NONE; }

        void Undo();
        void Redo();
        void Cut();
        void Copy();
        void Paste();
        void SelectAll();
        void FocusEditor();

        void ApplyListCommand(MarkdownListKind kind);
        void IndentSelection(bool increase);
        bool HandleListEnter();
        /** @brief 在指定源码偏移处执行列表回车续写（与源码编辑模式共用同一实现）。 */
        bool HandleListEnterAt(std::size_t caret);
        /** @brief 立即执行待处理的有序列表重排，供行内编辑提交后同步源码与预览。 */
        void FlushPendingListRenumber();
        void IndentWithTab(bool backward);
        /** @brief 当前行操作：复制/删除/上下移动（保持 Scintilla 原生撤销步骤）。 */
        void DuplicateLine();
        void DeleteLine();
        void MoveLine(bool up);
        /** @brief 切换选中行（或当前行）的行注释前缀，支持常见语言注释语法。 */
        void ToggleLineComment();

        /** @brief 用成对标记包裹/取消包裹当前选区（如 **加粗**、*斜体*、`代码`）。 */
        void ToggleInlineWrap(const std::string& before, const std::string& after);
        /** @brief 用不同的前后缀包裹选区（空选区插入成对标记并把光标放到中间），作为单个撤销步骤。 */
        void WrapSelection(const std::string& before, const std::string& after);
        /** @brief 在当前行循环切换 Markdown 标题级别：无 → # → ## → ### → 无。 */
        void ToggleHeading();
        /** @brief 对选中行切换 Markdown 引用前缀（> ）。 */
        void ToggleBlockQuote();
        /** @brief 插入 Markdown 链接；有选区时以选区作为链接文字并选中 URL。 */
        void InsertLink();
        /** @brief 插入 Markdown 脚注引用与文末定义，并把光标定位到定义内容处。 */
        void InsertFootnote();

        /** @brief 文本搜索选项。 */
        struct TextSearchOptions
        {
            bool matchCase = false;
            bool wholeWord = false;     /**< 仅匹配前后不连接单词字符的独立片段。 */
            bool newlineMode = false;   /**< 将查询中的字面量 \n 解释为换行符。 */
            bool useRegex = false;      /**< 将查询按 ECMAScript 正则表达式解析。 */
        };

        /** @brief 高亮全部匹配并返回数量；传入空查询时仅清除高亮。 */
        int HighlightMatches(const std::string& query, const TextSearchOptions& options);
        /** @brief 从当前光标向后查找，命中后选中并滚动到可见位置，末尾自动回绕。 */
        bool FindNext(const std::string& query, const TextSearchOptions& options);
        /** @brief 替换当前匹配（无匹配时先查找下一个），返回替换数量。 */
        int ReplaceCurrent(const std::string& query, const std::string& replacement,
            const TextSearchOptions& options);
        /** @brief 一次性替换全部匹配，作为单个撤销步骤，返回替换数量。 */
        int ReplaceAll(const std::string& query, const std::string& replacement,
            const TextSearchOptions& options);
        /** @brief 清除搜索高亮。 */
        void ClearSearchHighlights();

        void SetIssues(const std::vector<TextIssue>& issues);
        void JumpToIssue(const TextIssue& issue);

        void ArmContentTimer(int intervalMs);
        void ArmSessionTimer(int intervalMs);
        void ArmPreviewTimer();
        void ArmValidationTimer(int intervalMs);
        void CancelTimers();

        int GetCursorLine() const;
        int GetCursorColumn() const;
        int LineAtOffset(std::size_t offset) const;
        int GetLineCount() const;
        std::size_t GetSelectionCharCount() const;

        /** @brief 顶部可见行（开启换行时为显示行）。 */
        int GetTopVisibleLine() const;
        int SourceLine(int display) const;
        int DisplayLine(int source) const;
        /** @brief 顶部可见行的最大值，坐标系与 GetTopVisibleLine 一致。 */
        int GetMaxTopVisibleLine() const;
        /** @brief 立即把指定行设为顶部可见行。 */
        void SetTopVisibleLine(int line);
        /** @brief 单行高度（物理像素），用于自定义滚动条的像素/行换算。 */
        float GetLineHeightPx() const;
        /** @brief 系统滚轮每格滚动的行数；返回 0 表示系统禁用了滚轮滚动。 */
        int GetWheelStepLines() const;
        /** @brief 设置 Markdown/纯文本正文行高（DIP）；<=0 时恢复默认的自然行高 × 1.5。 */
        void SetPlainTextLineHeightDip(float lineHeightDip);

    private:
        static LRESULT CALLBACK SubclassProc(HWND hwnd, UINT message, WPARAM wParam,
            LPARAM lParam, UINT_PTR subClassId, DWORD_PTR referenceData);
        static LRESULT CALLBACK InputSubclassProc(HWND hwnd, UINT message, WPARAM wParam,
            LPARAM lParam, UINT_PTR subClassId, DWORD_PTR referenceData);
        LRESULT HandleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

        void CreateScintilla();
        void ConfigureEditor();
        void ApplyLanguageRules();
        void ApplyWrapLayout();
        void Recolourize();
        void ApplyColors();
        void ApplyLexerStyles();
        void UpdateBraceHighlight();
        /** @brief 选中关键字后在全文中同步高亮所有匹配项。 */
        void UpdateKeywordHighlight();
        /** @brief 根据鼠标位置更新折叠箭头悬浮底色，返回是否位于可折叠箭头。 */
        bool UpdateFoldHoverAt(int x, int y);
        /** @brief 清除折叠箭头悬浮底色与鼠标离开跟踪。 */
        void ClearFoldHover();
        void UpdateLineNumberMarginWidth();
        void ApplyStyle(int style, int foreground, bool bold = false, bool italic = false);
        void SetDefaultStyles();
        std::string GetRange(std::size_t from, std::size_t to) const;
        /** @brief 检查 [start, end) 处的匹配是否满足全字匹配边界。 */
        bool IsWholeWordMatchAt(std::size_t start, std::size_t end) const;
        void ReplaceRange(std::size_t from, std::size_t to, const std::string& text);
        std::vector<TextChange> ApplyChangesWithUndo(const std::vector<TextChange>& changes,
            std::size_t selectionStart, std::size_t selectionEnd);
        void RestoreSelection(const std::vector<TextChange>& changes,
            std::size_t selectionStart, std::size_t selectionEnd);
        /** @brief 删除有序列表项后延迟重排剩余项编号（避免在修改通知中重入改文档）。 */
        void ApplyPendingOrderedListRenumber();

        enum class StyleRole
        {
            COMMENT,
            KEYWORD,
            TYPE,
            CONTROL,
            FUNCTION,
            STRING,
            NUMBER,
            OPERATOR,
            ERROR_STYLE,
            PROPERTY,
            LINK
        };

        struct StyleRule
        {
            int style = 0;
            StyleRole role = StyleRole::PROPERTY;
            bool bold = false;
            bool italic = false;
        };

        void CollectMetadataStyles(Scintilla::ILexer5& lexer);
        void ApplyStyleRule(const StyleRule& rule);

        ZufyUI::Window* window_ = nullptr;
        Callbacks callbacks_;
        std::shared_ptr<ZufyUI::HwndView> view_;
        HWND hostWindow_ = nullptr;
        HWND sciWindow_ = nullptr;
        TextLanguage language_ = TextLanguage::PLAIN_TEXT;
        EditorThemeId theme_ = EditorThemeId::LIGHT;
        EditorPalette palette_;
        syntax::SyntaxHighlightSettings highlightSettings_;
        std::string codeFontFamily_;
        int codeFontSize_ = 14;
        std::vector<StyleRule> metadataStyleRules_;
        bool showWhitespace_ = false;
        syntax::WrapMode wrapMode_ = syntax::WrapMode::NONE;
        /** @brief Markdown/纯文本正文目标行高（DIP），与右侧预览正文行高保持一致。 */
        float plainTextLineHeightDip_ = 0.0f;
        mutable std::weak_ptr<const std::string> textSnapshot_;
        bool loading_ = false;
        int foldHoverLine_ = -1;
        bool foldHoverTracking_ = false;
        bool keywordHighlightBusy_ = false;
        std::string keywordHighlightText_;
        std::size_t keywordHighlightDocRevision_ = 0;
        mutable std::size_t countedRevision_ = 0, countedStart_ = 0, countedEnd_ = 0, countedChars_ = 0;
        std::size_t keywordHighlightRevision_ = 0;
        bool suppressNextChar_ = false;
        bool pendingListRenumber_ = false;
        bool suppressListRenumber_ = false;
        std::size_t pendingRenumberPosition_ = 0;
        std::string pendingDeletedText_;
        /** @brief 换行模式下的总显示行数缓存：滚轮同步按行映射进度，避免每次事件遍历全文。 */
        mutable int cachedDisplayLineCount_ = 0;
        mutable bool displayLineCacheValid_ = false;
        static constexpr UINT_PTR kSubclassId = 1;
        static constexpr UINT_PTR kInputSubclassId = 2;
        static constexpr UINT_PTR kContentTimerId = 101;
        static constexpr UINT_PTR kValidationTimerId = 102;
        static constexpr UINT_PTR kSessionTimerId = 103;
        static constexpr UINT_PTR kPreviewTimerId = 104;
        bool previewTimerPending_ = false;
        static constexpr UINT kListRenumberMessage = WM_APP + 0x41;
    };
}
