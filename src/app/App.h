#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "ZufyUIWidgets.h"
#include "ZDataViewer.h"
#include "ZufyUIWindowTool.h"

#include "EditorHost.h"
#include "EditorThemes.h"
#include "SidebarState.h"
#include "ThemeSystem.h"
#include "UiDialogs.h"
#include "UiTheme.h"
#include "ViewModeToggle.h"
#include "core/FunctionListService.h"
#include "core/MarkdownInsertService.h"
#include "core/MarkdownObjectRanges.h"
#include "core/MarkdownPreview.h"
#include <future>
#include "core/TextUtils.h"
#include "core/PrintLayout.h"
#include "core/TextTypes.h"
#include "core/SessionStore.h"
#include "core/PreviewImageLoader.h"

namespace easypad
{
    class MarkdownPrefetch;
    class TabStripRow;
    class TabScrollViewer;
    class OutlineToggleButton;
    class SidebarPanelHost;
    class SidebarToggleIcon;
    class SymbolRowElement;
    class InlineSourceTextEdit;
    class TableCellTextEdit;

    /** @brief 主窗口：拦截系统消息，用于「跟随系统明暗」的实时切换。 */
    class AppWindow final : public ZufyUI::Window
    {
    public:
        std::function<bool(UINT, WPARAM, LPARAM, LRESULT*)> messageHandler;

        bool OnWindowMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT* result) override
        {
            return messageHandler ? messageHandler(message, wParam, lParam, result) : false;
        }
    };

    /** @brief 应用主类：组合 ZufyUI 外壳、Scintilla 编辑器和核心服务。 */
    class App
    {
    public:
        App();
        ~App();

        App(const App&) = delete;
        App& operator=(const App&) = delete;

        /** @brief 创建窗口、构建界面并进入消息循环；可传入启动时要打开的文件列表。 */
        int Run(const std::vector<std::wstring>& startupFiles = {});

    private:
        struct TextDocument
        {
            std::wstring name;
            std::wstring path;
            TextLanguage language = TextLanguage::PLAIN_TEXT;
            TextEncoding encoding = TextEncoding::UTF8;
            EolStyle eol = EolStyle::CRLF;
            std::shared_ptr<const std::string> snapshot = std::make_shared<const std::string>();
            const std::string& Text() const { return *snapshot; }
            bool dirty = false;
            /** @brief 本次运行内是否由 EasyPad 实际修改过：只有它为真时退出才提示保存。 */
            bool editedInSession = false;
            /** @brief 最近一次打开/保存时的内容基线：用于按真实内容判断是否存在未保存修改。 */
            std::shared_ptr<const std::string> savedText = snapshot;
            mutable std::weak_ptr<const std::string> countedSnapshot;
            mutable std::size_t wordCount = 0;
            bool hasSavedText = false;
            /** @brief 最近一次打开/保存/重载时磁盘上的编码与换行基线：用于判断格式切换是否尚未保存。 */
            TextEncoding savedEncoding = TextEncoding::UTF8;
            EolStyle savedEol = EolStyle::CRLF;
            int viewMode = 0;   // 0 = 编辑，1 = 分屏，2 = 预览
            std::size_t caret = 0;
            uint32_t tabColor = 0;  // 0xRRGGBB 标签颜色，0 = 跟随主题默认
            /** @brief 打开/保存/重载时记录的磁盘状态，用于检测外部程序对文件的修改。 */
            std::filesystem::file_time_type diskWriteTime{};
            std::uintmax_t diskSize = 0;
            bool diskStateKnown = false;
            std::vector<TextIssue> issues;
        };

        bool CreateWindowAndUi();
        void BuildMenuBar();
        void BuildToolbar();
        void BuildTabStrip();
        void BuildWorkspace();
        void BuildProblemsPanel();
        void BuildSearchResultsPanel();
        void BuildStatusBar();

        void AddWelcomeDocument();
        void NewDocument(TextLanguage language);
        void OpenFilesDialog();
        bool OpenPath(const std::wstring& path);
        /** @brief 按传入顺序打开多个文件；已打开的文件只激活，不重复建标签。 */
        void OpenPaths(const std::vector<std::wstring>& paths);
        bool SaveActiveDocument(bool saveAs);
        bool SaveDocument(int index, bool saveAs);
        /** @brief 导出文档包：复制当前文档与引用的图片（本地复制、远程下载）到目标目录，引用改写为相对路径。 */
        void ExportDocumentBundle();
        /** @brief 将当前文档导出为独立单文件 HTML（复用预览解析模型，全部文本转义）。 */
        void ExportActiveDocumentAsHtml();
        /** @brief 记录文档对应的磁盘修改时间与大小（打开/保存/重载后调用）。 */
        void RefreshDocumentDiskState(TextDocument& document);
        /** @brief 主窗口重新获得焦点时检查当前文档是否被外部修改并提示重新加载。 */
        void CheckActiveDocumentExternalChange();
        /** @brief 从磁盘重新读取指定文档；confirm=true 时若存在未保存修改先确认。 */
        void ReloadDocumentFromDisk(int index, bool confirm);
        /** @brief 切换当前文档保存编码（下次保存生效并标记未保存）。 */
        void ConvertActiveEncoding(TextEncoding encoding);
        /** @brief 切换当前文档保存换行风格（下次保存生效并标记未保存）。 */
        void ConvertActiveEol(EolStyle eol);
        /** @brief 用当前内容与保存基线比对，刷新真实脏状态并返回是否确有未保存修改。 */
        bool RefreshDocumentDirty(int index);
        bool RequestCloseDocument(int index);
        /** @brief 收集指定下标中本次运行内实际修改且未保存的文件条目。 */
        std::vector<UnsavedFileEntry> CollectUnsavedFiles(const std::vector<int>& indices);
        /** @brief 批量关闭标签：仅对本次运行内修改过的文件弹出一次汇总保存确认。 */
        bool CloseTabs(const std::vector<int>& indices);
        /** @brief 关闭指定标签左侧 / 右侧 / 其他标签；用户取消时停止后续关闭。 */
        void CloseTabsToLeft(int index);
        void CloseTabsToRight(int index);
        void CloseOtherTabs(int index);
        void RenameTab(int index);
        void SetTabColor(int index);
        void ResetTabColor(int index);
        void ReopenClosedTab();
        void ShowNavigator(bool headings);
        void ShowReadingMenu();
        void CopyMarkdown(bool source);
        void ResizeBottomPanel(float height, bool persist);
        void SyncTabIndices();
        std::vector<TextDocument> closedTabs_;
        bool batchOpening_ = false;
        int batchTarget_ = -1;
        float bottomHeight_ = 180;
        float readingWidth_ = 0;
        int toolbarMode_ = 0;
        std::shared_ptr<ZufyUI::Menu> toolsPopup_;
        std::shared_ptr<ZufyUI::Button> readingButton_, moreButton_;
        std::shared_ptr<ZufyUI::Button> issuesTab_;
        std::shared_ptr<ZufyUI::Timer> imageViewportTimer_;
        std::shared_ptr<ZufyUI::Timer> backupTimer_;
        std::shared_ptr<ZufyUI::Label> saveState_;
        bool compactTools_ = false;
        bool CanCloseApplication();
        void ActivateDocument(int index, bool force = false);
        /** @brief 防抖的标签激活入口：合并连续点击，只处理最后一次请求。 */
        void RequestActivateDocument(int index);
        void CycleDocument(int delta);
        int FindDocumentByPath(const std::wstring& path) const;

        void RefreshTabStrip();
        /** @brief 仅原地更新标签选中样式，不销毁子元素（文档切换专用）。 */
        void UpdateTabStripSelection();
        /** @brief 应用标签拖动排序：order 为文档下标的新顺序，landingOffsets 为重建后各槽位的初始视觉偏移。 */
        void ApplyTabReorder(const std::vector<int>& order, const std::vector<float>& landingOffsets);
        void UpdateWindowTitle();
        void UpdateToolbarVisibility();
        void UpdateStatus();
        void UpdateCursorStatus();
        void UpdateProblemsPanel();
        void SetProblemsVisible(bool visible);
        void ToggleProblems();

        /** @brief 一条全局查找命中（用于底部结果面板）。 */
        struct GlobalSearchHit
        {
            std::wstring path;      /**< 文档完整路径（未命名文档为空）。 */
            std::wstring name;      /**< 标签显示名。 */
            int line = 1;
            int column = 1;
            std::size_t offset = 0;
            std::weak_ptr<const std::string> source;
            std::shared_ptr<const std::wstring> snippet;   /**< 命中行上下文。 */
        };

        void SetSearchResultsVisible(bool visible);
        void ShowGlobalSearchResults(const std::wstring& query, const SearchOptions& options);
        void RefreshGlobalSearchResults();
        void OnSearchResultClicked(int index);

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
        void ApplySplitRatio();
        /** @brief 大纲侧边栏可见时固定工作区宽度，避免编辑/预览显式宽度撑大整行把侧边栏挤出。 */
        void SyncOutlineWorkspaceWidth();
        /** @brief 按预览卡片实际宽度更新内容两侧留白，使内容居中且不过宽。 */
        void UpdatePreviewMargins();
        /** @brief 当前是否处于「编辑 + 预览」分屏，可启用滚轮同步。 */
        bool IsSplitScrollSyncActive() const;
        /** @brief 任一侧滚轮：按共享进度同步两侧位置；返回 true 表示已接管消息。 */
        bool HandleSplitWheel(int wheelDelta, POINT screenPoint);
        /** @brief 指针下元素未消费滚轮时，把滚轮兜底转发给主滚动区域。 */
        bool HandleGlobalWheel(float deltaY);
        /** @brief 指针位于 Markdown 预览区且按住 Ctrl 时，把滚轮转换为预览字号缩放并消费事件。 */
        bool HandlePreviewZoomWheel(int wheelDelta, POINT screenPoint);
        /** @brief 读取并同步 Ctrl 键状态（兼顾主窗口键盘事件与全局键态）。 */
        bool IsPreviewZoomModifierDown();
        /** @brief 以步进方式调整预览基础字号（12–32px），立即重建预览并恢复阅读位置。 */
        void ApplyPreviewZoomSteps(int steps);
        /** @brief 把共享进度映射到两侧（编辑区按行、预览区按像素）；分屏滚轮时预览使用平滑动画。 */
        void ApplySplitScrollRatio(float ratio, bool animatePreview = false);
        /** @brief 把预览位置对齐到编辑区当前滚动进度。 */
        void SyncPreviewToEditor();
        /** @brief 重建/排版切换前记录预览顶部行锚点，重建后按相同内容恢复阅读位置。 */
        struct PreviewScrollAnchor
        {
            bool valid = false;
            int topLine = 0;
            std::wstring topText;
            float offsetInLine = 0.0f;
            float ratio = 0.0f;
        };
        PreviewScrollAnchor CapturePreviewScrollAnchor();
        void RestorePreviewScrollAnchor(const PreviewScrollAnchor& anchor, float fallbackOffset);
        /** @brief 预览表格追加按钮：axis 0=追加行，1=追加列。 */
        void OnPreviewTableAppend(int tableId, int axis);
        /** @brief 在预览表格指定行的上方或下方插入一行。 */
        void OnPreviewTableInsertRow(int tableId, int row, bool below);
        /** @brief 在预览表格指定列的左侧或右侧插入一列。 */
        void OnPreviewTableInsertColumn(int tableId, int column, bool right);
        /** @brief Delete 键删除入口：按当前选择分发到行 / 列 / 行列删除确认流程。 */
        void OnPreviewTableDelete();
        /** @brief 按轴执行删除确认与写回（rows / columns 至少一个为 true）。 */
        void DeletePreviewTableSelection(bool rows, bool columns);
        /** @brief 单击预览表格中的单元格：权限检查通过后进入单元格原地编辑。 */
        void OnPreviewTableCellClicked(int tableId, int row, int column);
        /** @brief 在预览普通文本行上启动行内直接编辑（非块级卡片）；rawSource=true 时整行显示包括块级前缀的源码。 */
        void StartInlineLineEdit(std::size_t sourceOffset, int previewLine,
            bool rawSource = false, int caretPosition = -1);
        /** @brief 在预览中只把点击处的行内片段（普通文本 / 高亮 / 链接等）切换为源码编辑。 */
        bool SyncInlineSpanEdit(const std::string& markdown, int previewLine);
        void StartInlineSpanEdit(const std::string& markdown, const MarkdownInlineEditSpan& span,
            std::size_t clickSourceOffset, int previewLine);
        /** @brief 行内编辑态的方向键跨片段导航：离开当前块并自动进入相邻块（特殊块进入源码态）。 */
        bool NavigateInlineEdit(int dx, int dy);
        bool EnterMarkdownCodeBlock(const std::string& markdown, std::size_t offset, int direction);
        /** @brief 行内编辑框开头继续退格：整行清空后删除换行并定位到上一行末尾。 */
        bool HandleInlineBackspaceAtStart();
        /** @brief 结构编辑后重开光标所在位置的行内片段编辑；无法定位时返回 false。 */
        bool OpenInlineEditAtSourceCaret(const std::string& markdown, std::size_t caretPos);
        /** @brief 应用行内结构编辑（合并行等），重建预览并在指定源码光标处继续编辑。 */
        void ApplyInlineStructuralEdit(std::size_t from, std::size_t to,
            const std::string& replacement, std::size_t caretPos);
        /** @brief 在预览表格的指定单元格上启动原地编辑覆盖层。 */
        void StartTableCellEdit(int tableId, int row, int column);
        void NavigateTableCell(int dx, int dy);
        /** @brief 结束表格单元格编辑：写回源码并立即重渲染；cancel=true 放弃草稿。返回是否成功提交。 */
        bool FinishTableCellEdit(bool cancel = false);
        /** @brief 提交表格单元格编辑后自动保存到磁盘并给出保存状态反馈。 */
        void SaveTableCellEditToDisk(TextDocument& document);
        /** @brief 检查当前文档是否具备修改表格内容的权限（Markdown / 锁定 / 文件只读或不可写）。 */
        TableEditPermission CheckTableCellEditPermission(const TextDocument& document) const;
        /** @brief 按当前表格编辑状态设置覆盖层编辑器字体与配色。 */
        void StyleTableCellEditor();
        /** @brief 在状态栏显示临时提示（保存成功 / 失败 / 权限拒绝），自动隐藏。 */
        void ShowStatusFeedback(const std::wstring& text, bool error, bool warning = false);
        /** @brief 切换预览中指定代码块的折叠 / 展开状态（仅影响预览，不改源码）。 */
        void TogglePreviewCodeFold(int blockId);
        /** @brief 预览表格右键菜单：提供复制选中文本、任意位置插入行列与分别删除选中行 / 列。 */
        std::shared_ptr<ZufyUI::Menu> BuildPreviewTableMenu();
        /** @brief 复制预览表格单元格矩形选区（TSV 保留行列结构与渲染文本）；无选区返回 false。 */
        bool CopyPreviewTableSelection();

        /** @brief 大纲中的一条标题：源码行与预览渲染行双坐标。 */
        struct OutlineEntry
        {
            int level = 1;
            std::wstring text;
            int sourceLine = 0;
            int previewLine = 0;
        };

        /** @brief 用当前文档标题重建大纲面板；内容未变化时只刷新样式。 */
        void RefreshOutline();
        /** @brief 刷新侧边栏当前可见面板（大纲 / 函数列表）。 */
        void RefreshSidebar();
        /** @brief 提取当前代码文档函数并重建函数列表面板。 */
        void RefreshFunctionList();
        /** @brief 按函数数据重建函数列表行（名称按钮 + 行号）。 */
        void RebuildFunctionRows();
        /** @brief 从文档源码提取标题（编辑模式下无预览行坐标时使用）。 */
        void RebuildOutlineFromSource();
        /** @brief 按折叠状态重建可见行（每个可见标题一行，含展开箭头）。 */
        void RebuildOutlineRows();
        /** @brief 统一刷新侧边栏标签按钮、大纲/函数行与标题栏按钮的配色。 */
        void StyleSidebarButtons();
        /** @brief 按当前激活面板刷新对应高亮（大纲章节 / 函数定义）。 */
        void UpdateSidebarHighlight();
        /** @brief 按滚动位置高亮当前章节（命中被折叠的祖先时高亮该祖先）。 */
        void UpdateOutlineHighlight();
        /** @brief 按光标所在行高亮当前函数定义。 */
        void UpdateFunctionHighlight();
        /** @brief 点击函数条目：跳转到对应源码行。 */
        void OnFunctionClicked(int index);
        /** @brief 展开 / 折叠函数树中的容器节点（类 / 含嵌套函数的函数）。 */
        void ToggleFunctionCollapsed(int entryIndex);
        /** @brief 点击大纲条目：预览滚动到对应标题，必要时同步编辑区。 */
        void OnOutlineHeadingClicked(int index);
        /** @brief 显示 / 隐藏侧边栏；animate=false 用于启动初始化。 */
        void SetSidebarVisible(bool visible, bool animate = true);
        /** @brief 切换侧边栏显隐状态。 */
        void ToggleSidebar();
        /** @brief 切换侧边栏当前激活面板；animate=true 时带滑入过渡。 */
        void SetSidebarPanel(SidebarPanel panel, bool animate = true);
        /** @brief 同步侧边栏功能按钮组的激活态。 */
        void UpdateSidebarTabs();
        /** @brief 同步主视图侧边栏显隐入口的激活态配色。 */
        void UpdateSidebarToggleVisual();
        /** @brief 记录一次磁盘文件打开/保存：去重前置并异步持久化到会话文件。 */
        void RecordRecentFile(const std::wstring& path);
        /** @brief 按 recentFiles_ 重建左侧历史文件列表。 */
        void RebuildRecentFileRows();
        /** @brief 展开 / 收起左侧历史文件侧边栏；animate=false 用于启动初始化。 */
        void SetRecentSidebarExpanded(bool expanded, bool animate = true);
        /** @brief 切换左侧历史文件侧边栏展开状态。 */
        void ToggleRecentSidebar();
        /** @brief 左侧历史文件侧边栏目标宽度：展开 200，收起保留 36 窄条。 */
        float RecentSidebarTargetWidth() const;
        /** @brief 同步左侧历史文件侧边栏按钮与文字配色。 */
        void StyleRecentSidebarButtons();
        /** @brief 切换单条大纲的展开 / 收起状态。 */
        void ToggleOutlineExpanded(int index);
        /** @brief 一键展开或收起所有含子级的章节。 */
        void SetAllOutlineCollapsed(bool collapse);
        /** @brief 按当前大纲结构与折叠状态同步全部收起 / 展开按钮。 */
        void RefreshOutlineCollapseButton();
        /** @brief 当前文档的标题是否处于折叠状态。 */
        bool IsOutlineCollapsed(int index) const;
        /** @brief 折叠条目时向上找到最近可见祖先。 */
        int ResolveVisibleOutlineEntry(int index) const;
        /** @brief 响应式侧边栏宽度：随可用宽度在 160~240 DIP 之间调整。 */
        float OutlineSidebarTargetWidth() const;
        /** @brief 按编辑区当前位置同步自定义纵向滚动条的范围与滑块。 */
        void UpdateEditorScrollBar();
        /** @brief 编辑器与预览滚动条使用同一套主题色（宽度/圆角/交互一致）。 */
        void ApplyScrollBarPalette();
        /** @brief 屏幕坐标是否落在指定面板内（坐标换算为窗口 DIP）。 */
        bool IsPointInPane(const std::shared_ptr<ZufyUI::UIElement>& pane,
            POINT screenPoint) const;
        /** @brief 切换视图模式时重置分屏滚轮同步状态，避免跨模式残留。 */
        void ResetSplitScrollSync();
        void UpdateViewModeToggle();
        /** @brief 重建右侧预览；syncFromEditor=false 时复用已同步的文档文本。 */
        void BuildPreview(bool syncFromEditor = true);
        /** @brief 预览转换上下文（主题配色 / 字体 / 排版宽度），定义见 App.cpp。 */
        struct PreviewRenderStyle;
        /** @brief 单次预览模型转换结果，定义见 App.cpp。 */
        struct PreviewConverted;
        /** @brief 大文档分块懒加载状态，定义见 App.cpp。 */
        struct PreviewLazyState;
        /** @brief 采集当前主题下的预览渲染上下文。 */
        PreviewRenderStyle BuildPreviewRenderStyle(const TextDocument& document, float arrangedWidth);
        /** @brief 把预览模型（整篇或单块）转换为控件可用的行 / 嵌入块 / 索引数据。 */
        PreviewConverted ConvertPreviewModel(const PreviewDocument& model,
            const PreviewRenderStyle& style, int tableIdBase);
        /** @brief 应用转换结果：append=false 整篇替换，append=true 追加到末尾。 */
        void ApplyPreviewConverted(PreviewConverted&& converted, const PreviewRenderStyle& style,
            int lineOffset, bool append, bool documentChanged,
            const PreviewScrollAnchor* scrollAnchor, float previousOffset);
        /** @brief 大文档预览入口：规划分块并同步加载首屏附近内容。 */
        void BuildLazyPreview(const TextDocument& document, const PreviewRenderStyle& style,
            const MarkdownRenderOptions& markdownOptions, bool documentChanged,
            const PreviewScrollAnchor& scrollAnchor);
        /** @brief 解析并追加下一个分块（全部分块完成后追加脚注汇总区）；无更多内容返回 false。 */
        bool AppendNextPreviewChunk();
        /** @brief 滚动位置接近已加载内容底部时按需追加后续分块。 */
        void EnsurePreviewChunksLoaded(bool synchronous = false);
        void SchedulePreviewChunk();
        /** @brief 把模型中的标题按出现顺序配对源码标题行，并追加到 target 大纲条目。 */
        void AppendOutlineHeadings(const std::vector<OutlineEntry>& headings,
            const std::vector<MarkdownHeading>& sourceHeadings, std::size_t& sourceCursor,
            int lineOffset, std::vector<OutlineEntry>& target);
        /** @brief 加载预览图片（本地路径 / file:// / data URI），带缓存；失败返回空。 */
        std::shared_ptr<ZufyUI::Image> LoadPreviewImage(const std::string& source, std::wstring& pendingUrl);
        /** @brief 纯文本渲染视图被点击：切换到该处的源码编辑（同一区域，无分栏）。 */
        void OnPreviewClicked(int previewPos);
        /** @brief 开关预览模式下的所见即所得块编辑；开启时确保 Markdown 文档处于仅预览视图。 */
        void SetWysiwygEnabled(bool enabled);
        /** @brief 在预览中就地编辑指定 Markdown 源块（源码编辑卡片 + 点击外部写回重渲染）。 */
        void StartInlineBlockEdit(std::size_t sourceStart, std::size_t sourceEnd,
            const std::wstring& label);
        /** @brief 按渲染行定位源码位置并进入纯文本编辑状态。 */
        void BeginTxtSourceEditing(int previewLine);
        void ToggleWrap();

        /** @brief 当前文档是否支持 Markdown 表格/代码块插入（Markdown 与纯文本）。 */
        bool CanInsertMarkdownBlock() const;
        void OpenInsertTableDialog();
        void OpenInsertCodeBlockDialog();
        /** @brief 打开数学公式编辑器：光标在公式内时编辑，否则插入新公式。 */
        void OpenMathEditor();
        /** @brief 打开 Mermaid 编辑器：光标在围栏块内时编辑，否则插入新图表。 */
        void OpenMermaidEditor();
        /** @brief 打开指定源码范围的数学公式编辑器（预览可见时进入内联实时编辑）。 */
        void OpenMathEditorForRange(const MarkdownMathRange& range);
        /** @brief 打开指定源码范围的 Mermaid 编辑器（预览可见时进入内联实时编辑）。 */
        void OpenMermaidEditorForRange(const MarkdownMermaidRange& range);
        /** @brief 在预览中就地开始编辑公式或 Mermaid 图表。 */
        void StartInlineMathEdit(const MarkdownMathRange& range);
        void StartInlineMermaidEdit(const MarkdownMermaidRange& range);
        /** @brief 退出内联编辑并写回草稿；返回写回造成的源码长度变化量。 */
        std::ptrdiff_t FinishInlineObjectEdit(bool deferPreview = false);
        /** @brief 行内实时编辑中的回车列表续写：复用源码编辑模式的续写与重排逻辑。 */
        bool HandleInlineListEnter(const std::wstring& draft, std::size_t pos);

        /** @brief 丢弃内联编辑状态（目标对象已消失时使用），不写回、不重建预览。 */
        void AbandonInlineObjectEdit();
        /** @brief 内联源码编辑框内容变化：刷新实时预览卡片与校验结果。 */
        void OnInlineSourceChanged(const std::wstring& draft);
        void HandleInlineInput(wchar_t ch);
        void ShowMarkdownInsertMenu();
        void CloseMarkdownInsertMenu();
        bool HandleMarkdownInsertMenu(UINT message, WPARAM key, LPARAM data);
        void DrawMarkdownInsertMenu(ID2D1RenderTarget* target);
        struct InsertCommand
        {
            std::wstring label;
            std::wstring hint;
            std::function<void()> run;
        };
        struct InsertPanel
        {
            std::vector<InsertCommand> commands;
            ZufyUI::Rect bounds;
            int selected = 0;
            int first = 0;
            int visible = 0;
            static constexpr float row = 29.0f;
            static constexpr float header = 34.0f;
            static constexpr float padding = 6.0f;
        } insertPanel_;
        void ResumeMarkdownLine(std::size_t caret, bool afterMarkup);
        /** @brief 按当前草稿重新计算并更新预览卡片（不重建整篇预览）。 */
        void RefreshInlineObjectCard();
        /** @brief 同步内联源码编辑框的主题配色。 */
        void StyleInlineSourceEditor();
        /** @brief 把源码替换作为单个撤销步骤写回，并同步文档状态与预览。 */
        void ApplyMarkdownSourceEdit(std::size_t from, std::size_t to,
            const std::string& replacement);
        /** @brief 打开取色器并给选区包裹 <span style="color:#RRGGBB">…</span>。 */
        void PickTextColor();
        void InsertMarkdownTable(int rows, int columns, int preset);
        void InsertMarkdownCodeBlock(const std::string& fence, CodeIndentStyle style);

        /** @brief 读取光标所在 Markdown 表格；失败时提示用户。 */
        bool LoadTableAtCaret(ParsedTable& table);
        /** @brief 读取表格并计算文本选区覆盖的行列矩形。 */
        bool LoadTableAtSelection(ParsedTable& table);
        void ApplyTableEdit(const ParsedTable& table,
            std::vector<std::vector<std::string>> rows,
            std::vector<TableAlignment> alignments);
        void ApplyTableGrid(const ParsedTable& table, const TableGrid& grid);
        void TableInsertRow(bool below);
        void TableDeleteRow();
        void TableInsertColumn(bool right);
        void TableDeleteColumn();
        void TableMergeCells();
        void TableSplitCell();
        void TableSetAllAlignment(TableAlignment alignment);
        /** @brief 将剪贴板中的 CSV / TSV 文本转换并插入为 Markdown 表格。 */
        void PasteClipboardAsMarkdownTable();
        /** @brief 将光标所在 Markdown 表格复制为 CSV 文本到剪贴板。 */
        void CopyCurrentTableAsCsv();
        std::string CurrentEol() const;

        void ApplyThemeById(const std::string& id, bool save);
        void ApplyThemeConfig(const ThemeConfig& config);
        void ApplyCodeHighlightSettings();
        void OpenThemeCenter();
        void OpenCodeHighlightSettings();
        /** @brief 保存当前会话快照（原子写入，静默失败，不影响编辑）。 */
        void SaveSession();
        /** @brief 启动时恢复上次会话；返回是否恢复了文档。 */
        bool RestoreSession();
        void ApplyChromeColors();
        void ApplyWindowBackdrop();
        void ApplyWindowIcon();
        void SetWhitespaceVisible(bool visible);

        /** @brief 注册整窗文件拖放：拖入即加载，并提供全窗口视觉反馈。 */
        void SetupFileDrop();
        void HandleDragOver(ZufyUI::DragEventArgs& e);
        void HandleFileDrop(ZufyUI::DragEventArgs& e);
        /** @brief 将拖入的图片文件以 Markdown 图片引用插入文档光标处（xDip/yDip 为窗口客户区 DIP 落点，落在编辑器内则移光标到落点）。 */
        void InsertDroppedImage(const std::wstring& path, float xDip, float yDip);
        void SetDropActive(bool active);
        void DrawDropOverlay(ID2D1RenderTarget* renderTarget);

        void ShowAbout();
        void ShowShortcuts();
        /** @brief 打开命令面板：列出 ExtensionRegistry 中已注册命令并支持模糊过滤执行。 */
        void ShowCommandPalette();
        /** @brief 打开文档对比窗口：左右分屏、同步滚动并高亮行级/字符级差异。 */
        void ShowDiffWindow();
        /** @brief 打开选项卡式查找/替换对话框（Ctrl+F，默认「查找」页）。 */
        void ShowFind();
        /** @brief 打开选项卡式查找/替换对话框并激活「替换」页（Ctrl+H）。 */
        void ShowReplace();
        /** @brief 打印当前文档：先在设置对话框确认版式，再调用系统打印对话框。 */
        void PrintActiveDocument();
        /** @brief 导出当前文档为 PDF（使用系统「Microsoft Print to PDF」驱动）。 */
        void ExportActivePdf();
        /** @brief 打印与导出 PDF 共用流程：版式设置、整篇/选区文本与打印服务调用。 */
        void RunPrintFlow(bool exportPdf);
        /** @brief 组装查找/替换两个选项卡共用的后端回调。 */
        FindReplaceHost BuildFindReplaceHost();
        /** @brief 统计当前查询的匹配数量，并刷新编辑器高亮。 */
        SearchHit SearchDocuments(const std::wstring& query, const SearchOptions& options,
            bool advance);
        void UpdatePreviewSearch(bool reveal, int firstLine = 0);
        std::vector<std::pair<std::size_t, std::size_t>> previewMatches_;
        int previewMatchIndex_ = -1;
        int previewMatchDocument_ = -1;

        ZufyUI::FastButton ShowMessage(const std::wstring& title, const std::wstring& content,
            ZufyUI::MessageBox::Icon icon = ZufyUI::MessageBox::Icon::None,
            ZufyUI::FastButton buttons = ZufyUI::FastButton::OK);
        ZufyUI::FastButton ShowSuccessMessage(const std::wstring& title, const std::wstring& content);

        std::wstring NextUntitledName(TextLanguage language) const;
        TextDocument* ActiveDocument();
        const TextDocument* ActiveDocument() const;

        AppWindow window_;

        std::unique_ptr<EditorHost> editor_;
        std::shared_ptr<ZufyUI::MenuBar> menuBar_;
        std::shared_ptr<ZufyUI::DefaultTitleBar> titleBar_;
        std::shared_ptr<ViewModeToggle> viewModeToggle_;

        std::shared_ptr<ZufyUI::ColumnBox> root_;
        std::shared_ptr<ZufyUI::Card> toolbarCard_;
        std::shared_ptr<ZufyUI::RowBox> toolbar_;
        std::shared_ptr<TabScrollViewer> tabScroll_;
        std::shared_ptr<TabStripRow> tabBar_;
        std::shared_ptr<ZufyUI::RowBox> workspace_;
        std::shared_ptr<ZufyUI::Label> sourceCaption_;
        std::shared_ptr<ZufyUI::Label> previewCaption_;
        std::shared_ptr<ZufyUI::Card> editorPane_;
        std::shared_ptr<ZufyUI::UIElement> splitDivider_;
        std::shared_ptr<ZufyUI::Card> previewCard_;
        float splitRatio_ = 0.5f;
        /** @brief 预览卡片当前内边距：仅预览模式收窄以扩大展示区。 */
        float previewCardPadding_ = 18.0f;
        /** @brief 分屏宽度与预览留白待在新布局下重新应用（视图切换 / 拖动 / 窗口缩放后）。 */
        bool previewLayoutPending_ = false;
        /** @brief 分屏滚轮共享进度：用于累积小于一行的滚轮增量，避免高精度滚轮丢步。 */
        float splitScrollRatio_ = 0.0f;
        bool splitScrollRatioValid_ = false;
        /** @brief 上次同步后两侧的实际位置，用于识别外部滚动并重新对齐。 */
        int splitSyncEditorTopLine_ = 0;
        float splitSyncPreviewOffset_ = 0.0f;
        std::shared_ptr<ZufyUI::TextEdit> previewEdit_;
        /** @brief 预览内联源码编辑框：点击公式 / Mermaid 图表后嵌入预览卡片上方。 */
        std::shared_ptr<InlineSourceTextEdit> inlineSourceEdit_;
        /** @brief 预览内联编辑状态：仅允许一个对象处于编辑态，草稿在退出时写回源码。 */
        struct InlineObjectEditState
        {
            bool active = false;
            /** @brief true 表示编辑普通 Markdown 源块（所见即所得模式），false 表示公式 / Mermaid 对象。 */
            bool blockEdit = false;
            /** @brief true 表示在普通文本行内直接编辑单行，不生成块级卡片。 */
            bool lineEdit = false;
            bool afterTable = false; // 表尾虚拟空行，仅在输入后写入换行符。
            /** @brief true 表示只编辑点击处的行内片段，其余内容保持 Markdown 渲染。 */
            bool spanEdit = false;
            bool spanPlain = false;
            std::size_t spanAnchor = std::string::npos;
            /** @brief 当前编辑块覆盖的预览行范围与渲染列范围（供方向键跨块导航定位）。 */
            int previewFirstLine = -1;
            int previewLastLine = -1;
            int spanFirstColumn = 0;
            int spanLastColumn = 0;
            /** @brief 行内编辑时保留在行首的块级前缀（标题 / 列表 / 引用 / 任务 / 脚注）。 */
            std::string linePrefix;
            /** @brief 行内编辑的源行类型与视觉参数，用于让编辑框保持与预览正文一致的外观。 */
            MarkdownEditBlockKind lineKind = MarkdownEditBlockKind::PARAGRAPH;
            int lineHeadingLevel = 0;
            float lineInset = 0.0f;
            bool lineCheckedTask = false;
            std::wstring blockLabel;
            MarkdownObjectKind kind = MarkdownObjectKind::MATH_DISPLAY;
            std::size_t sourceStart = std::string::npos;
            std::size_t sourceEnd = std::string::npos;
            std::size_t contentStart = std::string::npos;
            std::size_t contentEnd = std::string::npos;
            bool multiline = false;
            MarkdownMermaidRange mermaidRange;
            int cardLine = -1;
        };
        InlineObjectEditState inlineEdit_;
        bool inlineUpdatingSource_ = false;
        /** @brief 预览表格单元格原地编辑状态：编辑框覆盖在目标单元格上方，提交后立即写回并保存。 */
        struct TableCellEditState
        {
            bool active = false;
            int tableId = -1;
            int row = 0;
            int column = 0;
            bool header = false;
            std::size_t tableStart = std::string::npos;
            std::size_t tableEnd = std::string::npos;
            std::string originalText;
        };
        TableCellEditState tableCellEdit_;
        std::shared_ptr<TableCellTextEdit> tableCellEditor_;
        /** @brief 编辑器自定义纵向滚动条：与预览使用同一 ScrollBar 实现与主题色。 */
        std::shared_ptr<ZufyUI::ScrollBar> editorScroll_;
        /** @brief 工作区行：左侧历史文件侧边栏 + 编辑/预览工作区 + 右侧大纲侧边栏。 */
        std::shared_ptr<ZufyUI::RowBox> workspaceRow_;
        /** @brief 左侧历史文件侧边栏：默认完全隐藏，由工具栏开关 / 状态栏按钮 / 快捷键展开。 */
        std::shared_ptr<ZufyUI::Card> recentSidebar_;
        std::shared_ptr<ZufyUI::ColumnBox> recentExpandedColumn_;
        std::shared_ptr<ZufyUI::ScrollViewer> recentScroll_;
        std::shared_ptr<ZufyUI::ColumnBox> recentList_;
        std::shared_ptr<ZufyUI::Label> recentTitleLabel_;
        std::shared_ptr<ZufyUI::Label> recentEmptyLabel_;
        std::shared_ptr<ZufyUI::Button> recentCollapseButton_;
        std::vector<std::shared_ptr<ZufyUI::Button>> recentFileButtons_;
        /** @brief 最近打开过的磁盘文件路径（最新在前、去重、上限 30 条）。 */
        std::vector<std::wstring> recentFiles_;
        /** @brief 左侧历史文件侧边栏是否展开（默认隐藏）。 */
        bool recentSidebarExpanded_ = false;
        /** @brief 顶部工具栏与视图菜单中的左侧历史边栏开关。 */
        std::shared_ptr<ZufyUI::Button> recentSidebarToggleButton_;
        std::shared_ptr<SidebarToggleIcon> recentSidebarToggleIcon_;
        std::shared_ptr<ZufyUI::MenuItem> recentSidebarMenuItem_;
        /** @brief 状态栏左下角固定快捷按钮：展开最近文件侧边栏。 */
        std::shared_ptr<ZufyUI::Button> statusRecentButton_;
        std::shared_ptr<ZufyUI::Card> outlineSidebar_;
        std::shared_ptr<ZufyUI::ScrollViewer> outlineScroll_;
        std::shared_ptr<ZufyUI::ColumnBox> outlineList_;
        /** @brief 侧边栏独立状态：显隐与当前激活面板（默认隐藏、大纲）。 */
        SidebarState sidebarState_;
        std::shared_ptr<SidebarPanelHost> sidebarPanelHost_;
        std::shared_ptr<ZufyUI::ColumnBox> outlinePanel_;
        std::shared_ptr<ZufyUI::ColumnBox> functionPanel_;
        std::shared_ptr<ZufyUI::ColumnBox> functionList_;
        std::shared_ptr<OutlineToggleButton> sidebarTabOutline_;
        std::shared_ptr<OutlineToggleButton> sidebarTabFunctions_;
        std::shared_ptr<OutlineToggleButton> outlineCollapseAllButton_;
        std::shared_ptr<ZufyUI::Button> outlineCloseButton_;
        /** @brief 主视图工具栏中的侧边栏显隐入口。 */
        std::shared_ptr<ZufyUI::Button> sidebarToggleButton_;
        std::shared_ptr<SidebarToggleIcon> sidebarToggleIcon_;
        /** @brief 视图菜单中的「显示侧边栏」勾选项，隐藏时同步回写。 */
        std::shared_ptr<ZufyUI::MenuItem> outlineSidebarMenuItem_;
        std::vector<std::shared_ptr<ZufyUI::Button>> outlineButtons_;
        std::vector<std::shared_ptr<OutlineToggleButton>> outlineExpanders_;
        /** @brief 函数列表面板数据与 VS Code 大纲风格符号行。 */
        std::vector<FunctionEntry> functions_;
        std::vector<std::shared_ptr<SymbolRowElement>> functionRows_;
        std::vector<int> functionRowEntries_;
        std::set<int> functionCollapsed_;
        int functionCurrentIndex_ = -1;
        int functionDocumentIndex_ = -1;
        std::weak_ptr<const std::string> functionSource_;
        TextLanguage functionLanguage_ = TextLanguage::PLAIN_TEXT;
        std::weak_ptr<const std::string> outlineSource_;
        std::wstring functionSignature_;
        bool functionRowsValid_ = false;
        std::vector<int> outlineRowEntries_;
        std::vector<int> outlineParent_;
        std::vector<int> outlineChildCount_;
        std::vector<bool> outlineEntryVisible_;
        std::set<std::wstring> outlineCollapsed_;
        std::vector<OutlineEntry> outlineEntries_;
        bool outlineRowsValid_ = false;
        int outlineCurrentIndex_ = -1;
        /** @brief 点击大纲后的固定高亮：章节无法滚动到顶部时仍以点击项为准。 */
        int outlinePinnedIndex_ = -1;
        float outlinePinnedOffset_ = 0.0f;
        /** @brief 大纲数据所属文档下标；切换文档后旧大纲不再显示。 */
        int outlineDocumentIndex_ = -1;
        /** @brief 上一次大纲内容签名；相同则只更新高亮，不重建按钮。 */
        std::wstring outlineSignature_;
        /** @brief 上一次编辑器滚动条数值，用于仅在位置变化时请求重绘。 */
        float lastEditorScrollValue_ = -1.0f;
        /** @brief 最近一次预览构建的表格（源范围与单元格），供追加按钮回写源码。 */
        std::vector<PreviewTableGrid> previewTables_;
        /** @brief 预览任务列表复选框的点击命中信息。 */
        struct PreviewTaskMarker
        {
            std::size_t sourceOffset = std::string::npos;   /**< 源码标记字节偏移。 */
            int runStart = 0;                               /**< 复选框在预览行内的起始字符。 */
            int runLength = 0;                              /**< 复选框字符数。 */
        };
        /** @brief 最近一次预览构建的任务列表项（键为预览输出行索引）。 */
        std::map<int, PreviewTaskMarker> previewTaskMarkers_;
        /** @brief 预览链接在输出行内的字符区间（键为预览输出行索引）。 */
        struct PreviewLinkRange
        {
            int runStart = 0;
            int runLength = 0;
            std::wstring url;
        };
        std::map<int, std::vector<PreviewLinkRange>> previewLinks_;
        /** @brief 预览数学公式在输出行内的字符区间与源码范围。 */
        struct PreviewMathRange
        {
            int runStart = 0;
            int runLength = 0;
            std::size_t sourceStart = std::string::npos;
            std::size_t sourceEnd = std::string::npos;
            std::size_t contentStart = std::string::npos;
            std::size_t contentEnd = std::string::npos;
            bool display = false;
            bool multiline = false;
        };
        std::map<int, std::vector<PreviewMathRange>> previewMathRanges_;
        /** @brief 预览 Mermaid 占位行对应的源码范围。 */
        struct PreviewMermaidRange
        {
            std::size_t sourceStart = std::string::npos;
            std::size_t sourceEnd = std::string::npos;
            std::size_t contentStart = std::string::npos;
            std::size_t contentEnd = std::string::npos;
            std::string source;
        };
        std::map<int, PreviewMermaidRange> previewMermaidRanges_;
        /** @brief 预览折叠块标题行对应的 `<details>` 源码偏移（键为预览输出行索引）。 */
        std::map<int, std::size_t> previewDetailsMarkers_;
        /** @brief 预览输出行对应的源文本起始字节偏移（所见即所得点击定位可编辑块）。 */
        std::vector<std::pair<std::size_t, int>> splitAnchors_;
        std::map<int, std::size_t> previewLineSourceOffsets_;
        /** @brief 当前预览中被用户折叠的 `<details>` 标签字节偏移（不改源码）。 */
        std::set<std::size_t> collapsedDetailsOffsets_;
        /** @brief 当前预览中被用户手动展开的代码块 blockId；未记录的代码块默认折叠（仅影响预览，不改源码）。 */
        std::set<int> expandedCodeBlocks_;
        /** @brief 首次预览渐显待触发；仅文档切换/首次加载重置代码块与表格渐显，主题与排版切换不重播。 */
        bool previewRevealPending_ = true;
        /** @brief 上次构建预览的文档索引：切换文档时重置滚动位置与区块渐显。 */
        int previewBuiltDocumentIndex_ = -1;
        /** @brief 大文档分块懒加载状态（空表示当前为整篇渲染）。 */
        std::unique_ptr<MarkdownPrefetch> previewParser_;
        std::shared_ptr<const std::string> parsedSource_;
        MarkdownRenderOptions parsedOptions_;
        PreviewDocument parsedPreview_;
        std::unique_ptr<PreviewLazyState> previewLazy_;
        /** @brief 懒加载正在追加分块（防止滚动回调重入）。 */
        bool previewLazyBusy_ = false;
        /** @brief 从仅编辑切到仅预览时按编辑区进度恢复位置；<0 表示不使用。 */
        float pendingPreviewRatio_ = -1.0f;
        /** @brief 预览图片缓存（键为解析后的绝对路径或 data URI）。 */
        using RemoteLoader = PreviewImageLoader<Microsoft::WRL::ComPtr<IWICBitmap>>;
        std::unique_ptr<RemoteLoader> remoteLoader_;
        ImageCache<std::shared_ptr<ZufyUI::Image>> previewImageCache_{128u << 20, 64};
        void ApplyRemoteImage();
        void CachePreviewImage(const std::wstring& key, const std::shared_ptr<ZufyUI::Image>& image);
        std::shared_ptr<ZufyUI::Card> problemsCard_;
        std::shared_ptr<ZufyUI::ListView> problemsList_;
        std::shared_ptr<ZufyUI::Label> problemsTitle_;
        std::shared_ptr<ZufyUI::Card> searchResultsCard_;
        std::shared_ptr<ZufyUI::Label> searchResultsStats_;
        std::shared_ptr<ZufyUI::ListView> searchResultsList_;
        void RenderSearchResults();
        void PollSearch();
        struct SearchBatch
        {
            std::vector<GlobalSearchHit> hits;
            std::vector<text::MatchRanges> ranges;
        };
        std::future<SearchBatch> searchTask_;
        std::vector<text::MatchRanges> searchRanges_;
        std::vector<std::weak_ptr<const std::string>> searchSources_;
        std::wstring searchedQuery_;
        SearchOptions searchedOptions_;
        bool SearchCurrent(const std::wstring& query, const SearchOptions& options) const;
        std::shared_ptr<ZufyUI::Timer> searchTimer_;
        unsigned searchEpoch_ = 0;
        std::vector<GlobalSearchHit> globalSearchHits_;
        /** @brief 文件分组的折叠状态（键为路径；未命名文档使用名称）。 */
        std::map<std::wstring, bool> searchGroupExpanded_;
        /** @brief 结果列表每一行对应的命中下标（文件标题行为 -1）。 */
        std::vector<int> searchResultRowHits_;
        /** @brief 结果列表每一行对应的文件分组键（命中行为空）。 */
        std::vector<std::wstring> searchResultRowKeys_;
        std::wstring globalSearchQuery_;
        SearchOptions globalSearchOptions_;
        bool showSearchResults_ = false;
        bool searchResultsRefreshPending_ = false;
        std::shared_ptr<ZufyUI::Card> statusCard_;
        std::shared_ptr<ZufyUI::Label> statusLanguageLabel_;
        std::shared_ptr<ZufyUI::Label> statusEncodingLabel_;
        std::shared_ptr<ZufyUI::Label> statusEolLabel_;
        std::shared_ptr<ZufyUI::Label> statusCursorLabel_;
        std::shared_ptr<ZufyUI::Label> statusWordsLabel_;
        std::shared_ptr<ZufyUI::Label> statusSelectionLabel_;
        std::shared_ptr<ZufyUI::Button> statusIssuesLabel_;
        /** @brief 状态栏左侧临时提示（表格修改保存成功 / 失败 / 权限拒绝），由定时器自动隐藏。 */
        std::shared_ptr<ZufyUI::Label> statusFeedbackLabel_;
        std::vector<std::shared_ptr<ZufyUI::Label>> statusRules_;
        std::shared_ptr<ZufyUI::Timer> statusFeedbackTimer_;

        std::shared_ptr<ZufyUI::Button> newTextButton_;
        std::shared_ptr<ZufyUI::Button> newMarkdownButton_;
        std::shared_ptr<ZufyUI::Button> openButton_;
        std::shared_ptr<ZufyUI::Button> saveButton_;
        std::shared_ptr<ZufyUI::Button> diffButton_;
        std::shared_ptr<ZufyUI::Button> undoButton_;
        std::shared_ptr<ZufyUI::Button> redoButton_;
        std::shared_ptr<ZufyUI::Button> headingButton_;
        std::shared_ptr<ZufyUI::Button> boldButton_;
        std::shared_ptr<ZufyUI::Button> italicButton_;
        std::shared_ptr<ZufyUI::Button> strikethroughButton_;
        std::shared_ptr<ZufyUI::Button> linkButton_;
        std::shared_ptr<ZufyUI::Button> textColorButton_;
        std::shared_ptr<ZufyUI::Button> orderedButton_;
        std::shared_ptr<ZufyUI::Button> bulletButton_;
        std::shared_ptr<ZufyUI::Button> taskButton_;
        std::shared_ptr<ZufyUI::Button> quoteButton_;
        std::shared_ptr<ZufyUI::Button> codeButton_;
        std::shared_ptr<ZufyUI::Button> footnoteButton_;
        std::shared_ptr<ZufyUI::Button> insertTableButton_;
        std::shared_ptr<ZufyUI::Button> insertCodeBlockButton_;
        std::shared_ptr<ZufyUI::Button> insertMathButton_;
        std::shared_ptr<ZufyUI::Button> insertMermaidButton_;
        std::shared_ptr<ZufyUI::Button> formatButton_;
        std::shared_ptr<ZufyUI::Button> validateButton_;
        std::shared_ptr<ZufyUI::Button> settingsButton_;

        /** @brief 工具栏分组分隔线，按当前文档格式同步显隐，避免残留空白。 */
        std::shared_ptr<ZufyUI::Label> toolbarDividerAfterFile_;
        std::shared_ptr<ZufyUI::Label> toolbarDividerAfterHistory_;
        std::shared_ptr<ZufyUI::Label> toolbarDividerAfterFormat_;
        std::shared_ptr<ZufyUI::Label> toolbarDividerBeforeLists_;
        std::shared_ptr<ZufyUI::Label> toolbarDividerBeforeInsert_;
        std::shared_ptr<ZufyUI::Label> outlineCount_;

        std::vector<TextDocument> documents_;
        int activeIndex_ = -1;
        /** @brief 与 documents_ 下标一一对应的标签按钮，供切换时原地更新样式。 */
        std::vector<std::shared_ptr<ZufyUI::Button>> tabButtons_;
        /** @brief 与 documents_ 下标一一对应的标签行容器；拖动排序时原地移动、不销毁重建。 */
        std::vector<std::shared_ptr<ZufyUI::RowBox>> tabItems_;
        /** @brief 每个标签的当前槽位令牌：按钮回调读取它，重排后无需重建按钮即可保持下标正确。 */
        std::vector<std::shared_ptr<int>> tabSlots_;
        /** @brief 上一次应用选中样式的标签下标，用于只刷新受影响的两个按钮。 */
        int styledActiveIndex_ = -1;
        /** @brief 其他实例转发过来、待在当前消息循环内打开的文件路径。 */
        std::vector<std::wstring> pendingOpenFiles_;
        /** @brief 待处理的标签切换请求（只保留最后一次点击）。 */
        int pendingTabIndex_ = -1;
        unsigned pendingTabEpoch_ = 0;
        /** @brief 文档结构代数：文档增删/重排后让延迟的切换请求自动作废。 */
        unsigned documentEpoch_ = 0;
        bool tabActivationPosted_ = false;
        int untitledCounter_ = 1;
        /** @brief 查找/替换对话框之间共享的上次查询与选项。 */
        std::wstring lastFindQuery_;
        std::wstring lastReplaceText_;
        SearchOptions lastSearchOptions_;
        /** @brief 内容变动后尚有未写入会话快照的修改：用于在 2 秒节流窗口结束时延迟补写。 */
        bool pendingSessionFlush_ = false;
        /** @brief 外部修改提示框是否正在显示：防止模态框内的窗口激活消息再次触发检查。 */
        bool externalChangePromptActive_ = false;
        ThemeSystem themeSystem_;
        /** @brief 上次确认的打印设置（初始为推荐默认：A4、常规边距、页眉文档名、页码开启）。 */
        PrintPageSettings printSettings_;
        bool wrap_ = false;
        bool showWhitespace_ = false;
        bool showProblems_ = false;
        bool allowClose_ = false;
        bool dropActive_ = false;
        /** @brief 纯文本是否处于源码编辑态（否则为同区域的渲染视图）。 */
        bool txtEditing_ = false;
        /** @brief 左侧内容已变更、右侧预览需要在下一次内容定时器中重建。 */
        bool previewNeedsRefresh_ = true;
        /** @brief 所见即所得模式：预览模式下点击任意 Markdown 块即可就地编辑并写回。 */
        bool wysiwygEnabled_ = true;
        /** @brief 视图菜单中的「所见即所得模式」勾选项，随状态同步。 */
        std::shared_ptr<ZufyUI::MenuItem> wysiwygMenuItem_;
        /** @brief Ctrl 键按下状态标识：由窗口键盘消息更新，并在滚轮事件中与系统键态同步。 */
        bool previewCtrlKeyDown_ = false;
        /** @brief Markdown 预览基础字号（px / DIP），默认 17，Ctrl+滚轮可在 12–32 间缩放。 */
        float previewFontSize_ = 17.0f;
        /** @brief Ctrl+滚轮缩放的高精度滚轮增量累积（WHEEL_DELTA 为单位）。 */
        float previewZoomWheelRemainder_ = 0.0f;
        /** @brief 上次提交会话快照的时间，用于节流自动持久化。 */
        std::chrono::steady_clock::time_point lastSessionSave_{};
        SessionWriter sessionWriter_{DefaultSessionFilePath()};
        /** @brief 新建 Markdown 按钮上次触发时间，用于点击防抖。 */
        std::chrono::steady_clock::time_point lastNewMarkdownClick_{};
        /** @brief 纯文本渲染视图的逐行纯文本，用于点击定位源码。 */
        std::vector<std::wstring> previewPlainLines_;
        /** @brief 渲染行 → 源码行（纯文本，单调递增映射）。 */
        std::vector<int> previewSourceLines_;
        Microsoft::WRL::ComPtr<IDropTarget> editorDropTarget_;
        Microsoft::WRL::ComPtr<IDropTarget> editorHostDropTarget_;
        HICON iconLarge_ = nullptr;
        HICON iconSmall_ = nullptr;
    };
}
