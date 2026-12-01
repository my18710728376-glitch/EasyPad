#pragma once

#include <memory>
#include <string>
#include <vector>

#include "ZufyUIWidgets.h"
#include "ZDataViewer.h"
#include "ZufyUIWindowTool.h"

#include "EditorHost.h"
#include "EditorThemes.h"
#include "ViewModeToggle.h"
#include "core/TextTypes.h"

namespace easypad
{
    /** @brief 应用主类：组合 ZufyUI 外壳、Scintilla 编辑器和核心服务。 */
    class App
    {
    public:
        App();
        ~App();

        App(const App&) = delete;
        App& operator=(const App&) = delete;

        /** @brief 创建窗口、构建界面并进入消息循环；可传入启动时要打开的文件。 */
        int Run(const std::wstring& startupFile = L"");

    private:
        struct TextDocument
        {
            std::wstring name;
            std::wstring path;
            TextLanguage language = TextLanguage::PLAIN_TEXT;
            TextEncoding encoding = TextEncoding::UTF8;
            EolStyle eol = EolStyle::CRLF;
            std::string text;
            bool dirty = false;
            int viewMode = 0;   // 0 = 编辑，1 = 分屏，2 = 预览
            std::size_t caret = 0;
            std::vector<TextIssue> issues;
        };

        bool CreateWindowAndUi();
        void BuildMenuBar();
        void BuildToolbar();
        void BuildTabStrip();
        void BuildWorkspace();
        void BuildProblemsPanel();
        void BuildStatusBar();

        void AddWelcomeDocument();
        void NewDocument(TextLanguage language);
        void OpenFilesDialog();
        bool OpenPath(const std::wstring& path);
        bool SaveActiveDocument(bool saveAs);
        bool SaveDocument(int index, bool saveAs);
        void RequestCloseDocument(int index);
        void CloseDocument(int index);
        bool CanCloseApplication();
        void ActivateDocument(int index, bool force = false);
        void CycleDocument(int delta);
        int FindDocumentByPath(const std::wstring& path) const;

        void RefreshTabStrip();
        void UpdateWindowTitle();
        void UpdateToolbarVisibility();
        void UpdateStatus();
        void UpdateCursorStatus();
        void UpdateProblemsPanel();
        void SetProblemsVisible(bool visible);
        void ToggleProblems();

        void OnTextModified();
        void OnContentTimer();
        void OnValidationTimer();
        bool OnEditorShortcut(int key, int modifiers);

        void ValidateData(bool manual, bool openPanel, bool jumpToFirst);
        void FormatActiveDocument();
        void JumpToFirstIssue();

        void OnProblemClicked(int index);
        void CycleViewMode();
        void SetViewMode(int mode);
        void ApplyViewMode();
        void UpdateViewModeToggle();
        void ToggleEditorPreview();
        void BuildPreview();
        void ToggleWrap();

        void ApplyEditorTheme(EditorThemeId themeId);
        void ApplyChromeColors();
        void ApplyWindowBackdrop();
        void ApplyWindowIcon();
        void SetWhitespaceVisible(bool visible);

        void ShowAbout();
        ZufyUI::FastButton ShowMessage(const std::wstring& title, const std::wstring& content,
            ZufyUI::MessageBox::Icon icon = ZufyUI::MessageBox::Icon::None,
            ZufyUI::FastButton buttons = ZufyUI::FastButton::OK);

        std::wstring NextUntitledName(TextLanguage language) const;
        TextDocument* ActiveDocument();
        const TextDocument* ActiveDocument() const;

        ZufyUI::Window window_;
        std::unique_ptr<EditorHost> editor_;
        std::shared_ptr<ZufyUI::MenuBar> menuBar_;
        std::shared_ptr<ZufyUI::DefaultTitleBar> titleBar_;
        std::shared_ptr<ViewModeToggle> viewModeToggle_;

        std::shared_ptr<ZufyUI::ColumnBox> root_;
        std::shared_ptr<ZufyUI::Card> toolbarCard_;
        std::shared_ptr<ZufyUI::RowBox> toolbar_;
        std::shared_ptr<ZufyUI::ScrollViewer> tabScroll_;
        std::shared_ptr<ZufyUI::RowBox> tabBar_;
        std::shared_ptr<ZufyUI::RowBox> workspace_;
        std::shared_ptr<ZufyUI::Card> editorPane_;
        std::shared_ptr<ZufyUI::Card> previewCard_;
        std::shared_ptr<ZufyUI::TextEdit> previewEdit_;
        std::shared_ptr<ZufyUI::Label> previewTitle_;
        std::shared_ptr<ZufyUI::Label> previewLiveLabel_;
        std::shared_ptr<ZufyUI::Card> problemsCard_;
        std::shared_ptr<ZufyUI::ListView> problemsList_;
        std::shared_ptr<ZufyUI::Label> problemsTitle_;
        std::shared_ptr<ZufyUI::StatusBar> statusBar_;

        std::shared_ptr<ZufyUI::Button> newTextButton_;
        std::shared_ptr<ZufyUI::Button> newMarkdownButton_;
        std::shared_ptr<ZufyUI::Button> openButton_;
        std::shared_ptr<ZufyUI::Button> saveButton_;
        std::shared_ptr<ZufyUI::Button> undoButton_;
        std::shared_ptr<ZufyUI::Button> redoButton_;
        std::shared_ptr<ZufyUI::Button> formatButton_;
        std::shared_ptr<ZufyUI::Button> validateButton_;
        std::shared_ptr<ZufyUI::Button> problemsButton_;
        std::shared_ptr<ZufyUI::Button> orderedButton_;
        std::shared_ptr<ZufyUI::Button> bulletButton_;
        std::shared_ptr<ZufyUI::Button> taskButton_;
        std::shared_ptr<ZufyUI::Button> indentButton_;
        std::shared_ptr<ZufyUI::Button> outdentButton_;

        std::vector<TextDocument> documents_;
        int activeIndex_ = -1;
        int untitledCounter_ = 1;
        EditorThemeId editorTheme_ = EditorThemeId::LIGHT;
        bool wrap_ = false;
        bool showWhitespace_ = false;
        bool showProblems_ = false;
        bool allowClose_ = false;
        HICON iconLarge_ = nullptr;
        HICON iconSmall_ = nullptr;
        int statusCursorPanel_ = 0;
        int statusSelectionPanel_ = 1;
        int statusWordsPanel_ = 2;
        int statusLanguagePanel_ = 3;
        int statusEncodingPanel_ = 4;
        int statusIssuesPanel_ = 5;
    };
}
