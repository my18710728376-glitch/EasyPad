#include "AppUi.h"
#include "PreviewTextEdit.h"
#include "AppTabWidgets.h"
#include "AppPreviewState.h"

namespace easypad
{
    class PanelGrip final : public ZufyUI::UIElement
    {
    public:
        explicit PanelGrip(std::function<void(float, bool)> resize) : resize_(std::move(resize))
        {
            SetHeight(6);
            SetToolTip(L"拖动调整面板高度");
        }
        ZufyUI::Size MeasureOverride(const ZufyUI::Size&) override { return {0, 6}; }
        void Draw(ID2D1RenderTarget* target) override
        {
            if (!target) return;
            const auto rect = GetArrangedRect();
            const float x = rect.x + rect.width / 2, y = rect.y + 3;
            const auto c = ZufyUI::ThemeManager::AppTheme().Get(ZufyUI::ThemeRole::TextSecondary);
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (SUCCEEDED(target->CreateSolidColorBrush(D2D1::ColorF(c.r, c.g, c.b, 0.55f), &brush)))
                target->DrawLine({x-22, y}, {x+22, y}, brush.Get(), 2);
        }
        void OnMouseDown(float, float y) override
        {
            last_ = y;
            dragging_ = true;
            if (auto window = GetWindow()) window->SetMouseCapture(this);
        }
        void OnMouseMove(float, float y) override
        {
            SetCursor(LoadCursor(nullptr, IDC_SIZENS));
            if (dragging_) { resize_(last_ - y, false); last_ = y; }
        }
        void OnMouseUp(float, float) override
        {
            if (!dragging_) return;
            dragging_ = false;
            if (auto window = GetWindow()) window->ReleaseMouseCapture(this);
            resize_(0, true);
        }
    private:
        float last_ = 0;
        bool dragging_ = false;
        std::function<void(float, bool)> resize_;
    };

    bool App::CreateWindowAndUi()
    {
        // 固定初始尺寸：宽 38cm、高 25cm，按 96 DPI 换算为逻辑单位（DIP），
        // 由 ZufyUI 按系统 DPI 还原为物理尺寸，保证不同缩放下的物理大小一致。
        constexpr float kWindowWidthCm = 38.0f;
        constexpr float kWindowHeightCm = 25.0f;
        constexpr float kDipPerCm = 96.0f / 2.54f;
        const int initialWidth = static_cast<int>(std::lround(kWindowWidthCm * kDipPerCm));
        const int initialHeight = static_cast<int>(std::lround(kWindowHeightCm * kDipPerCm));

        if (!window_.Create(initialWidth, initialHeight, kAppTitle))
        {
            return false;
        }

        // 指针位于工具栏 / 标签栏 / 留白等非滚动元素上时，滚轮兜底转发给主滚动区域。
        window_.onWheelUnhandled = [this](float, float deltaY) { return HandleGlobalWheel(deltaY); };

        // 跟随系统明暗：系统个性化设置变化时立即重解析并应用主题
        window_.messageHandler = [this](UINT message, WPARAM wParam, LPARAM lParam,
            LRESULT* result) -> bool
        {
            (void)result;
            if (!insertPanel_.commands.empty() && HandleMarkdownInsertMenu(message, wParam, lParam))
                return true;
            // 全局键盘状态：准确跟踪 Ctrl 按下 / 释放，供预览 Ctrl+滚轮缩放使用。
            if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN)
            {
                if (wParam == VK_CONTROL || wParam == VK_LCONTROL || wParam == VK_RCONTROL)
                {
                    previewCtrlKeyDown_ = true;
                }
            }
            else if (message == WM_KEYUP || message == WM_SYSKEYUP)
            {
                if (wParam == VK_CONTROL || wParam == VK_LCONTROL || wParam == VK_RCONTROL)
                {
                    previewCtrlKeyDown_ = false;
                }
            }
            else if (message == WM_KILLFOCUS)
            {
                previewCtrlKeyDown_ = false;
            }
            // 分屏滚轮同步：预览区没有独立子窗口，滚轮消息先到达主窗口。
            // 命中预览/编辑面板时由同步逻辑接管，避免只滚动预览一侧。
            if (message == WM_MOUSEWHEEL)
            {
                POINT point;
                point.x = static_cast<short>(LOWORD(lParam));
                point.y = static_cast<short>(HIWORD(lParam));
                const int wheelDelta = static_cast<int>(GET_WHEEL_DELTA_WPARAM(wParam));
                // 预览区 Ctrl+滚轮优先拦截为字号缩放，不触发滚动或分屏同步。
                if (HandlePreviewZoomWheel(wheelDelta, point))
                {
                    return true;
                }
                if (HandleSplitWheel(wheelDelta, point))
                {
                    return true;
                }
            }
            if (message == kFocusEditorMessage)
            {
                if (editor_)
                {
                    editor_->FocusEditor();
                }
                return true;
            }
            if (message == kMarkdownInsertMenuMessage)
            {
                if (inlineEdit_.active && (inlineEdit_.spanEdit || inlineEdit_.lineEdit)
                    && window_.GetFocusedElement() == inlineSourceEdit_.get()
                    && inlineSourceEdit_->GetCursorPosition() == 1)
                {
                    const auto draft = inlineSourceEdit_->GetText();
                    if (!draft.empty() && IsMarkdownSlash(draft.front())) ShowMarkdownInsertMenu();
                }
                return true;
            }
            if (message == kFocusInlineEditorMessage)
            {
                if (inlineEdit_.active && inlineSourceEdit_ && inlineSourceEdit_->IsVisible())
                {
                    window_.FocusElement(inlineSourceEdit_.get());
                }
                return true;
            }
            if (message == kFocusTableCellEditorMessage)
            {
                if (tableCellEdit_.active && tableCellEditor_ && tableCellEditor_->IsVisible())
                {
                    window_.FocusElement(tableCellEditor_.get());
                }
                return true;
            }
            if (message == WM_ACTIVATE && LOWORD(wParam) != WA_INACTIVE)
            {
                // 窗口重新获得焦点：延迟投递检查消息，避免打断系统激活流程，也不在激活回调里弹模态框。
                PostMessageW(window_.GetHwnd(), kExternalChangeCheckMessage, 0, 0);
            }
            if (message == kExternalChangeCheckMessage)
            {
                CheckActiveDocumentExternalChange();
                return true;
            }
            if (message == kActivateTabMessage)
            {
                // 关键：标签切换延迟到输入事件派发结束后执行。
                // 若在标签按钮的 Clicked 回调里重建标签栏，ZufyUI 窗口仍持有
                // 指向旧按钮的悬停/焦点/按下指针，连续点击时内存被复用会直接崩溃。
                tabActivationPosted_ = false;
                // 拖拽手势进行中（点击后立即按住拖动）：放弃本次切换，
                // 避免拖动期间替换编辑器内容、变更字体导致标签几何缓存失效并卡顿。
                if (tabBar_ && tabBar_->IsDragInteractionActive())
                {
                    pendingTabIndex_ = -1;
                    return true;
                }
                const int index = pendingTabIndex_;
                pendingTabIndex_ = -1;
                if (index >= 0 && pendingTabEpoch_ == documentEpoch_
                    && index < static_cast<int>(documents_.size()))
                {
                    try
                    {
                        ActivateDocument(index);
                        RefreshFindDialog();
                    }
                    catch (const std::exception& error)
                    {
                        OutputDebugStringA("EasyPad: tab activation failed: ");
                        OutputDebugStringA(error.what());
                        OutputDebugStringA("\n");
                    }
                    catch (...)
                    {
                        OutputDebugStringW(L"EasyPad: tab activation failed with unknown exception.\n");
                    }
                }
                return true;
            }
            if (message == kOpenFilesMessage)
            {
                std::vector<std::wstring> paths;
                paths.swap(pendingOpenFiles_);
                OpenPaths(paths);
                ShowWindow(window_.GetHwnd(), SW_RESTORE);
                SetForegroundWindow(window_.GetHwnd());
                return true;
            }
            if (message == kRemoteImageMessage)
            {
                ApplyRemoteImage();
                return true;
            }
            if (message == WM_COPYDATA)
            {
                const auto* copyData = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
                if (copyData != nullptr
                    && copyData->dwData == static_cast<ULONG_PTR>(ipc::kOpenFilesData))
                {
                    const std::vector<std::wstring> paths =
                        ipc::decodeOpenPaths(copyData->lpData, copyData->cbData);
                    pendingOpenFiles_.insert(pendingOpenFiles_.end(), paths.begin(), paths.end());
                    if (PostMessageW(window_.GetHwnd(), kOpenFilesMessage, 0, 0))
                    {
                        if (result != nullptr)
                        {
                            *result = 1;
                        }
                        return true;
                    }
                    // 窗口正在销毁：直接打开，避免文件请求丢失。
                    std::vector<std::wstring> pending;
                    pending.swap(pendingOpenFiles_);
                    OpenPaths(pending);
                    if (result != nullptr)
                    {
                        *result = 1;
                    }
                    return true;
                }
                return false;
            }
            if (message == WM_SIZE && ((previewCard_ && previewCard_->IsVisible())
                || (outlineSidebar_ && sidebarState_.IsVisible())
                || recentSidebar_))
            {
                // 预览折行、分屏比例与两侧留白都依赖实际宽度：窗口缩放后按新布局重新计算，
                // 再在下一轮按最终宽度重建预览。
                previewLayoutPending_ = true;
                previewNeedsRefresh_ = previewCard_ && previewCard_->IsVisible();
                if (editor_)
                {
                    editor_->ArmContentTimer(200);
                }
            }
            if (message == WM_SETTINGCHANGE && lParam != 0
                && std::wcscmp(reinterpret_cast<const wchar_t*>(lParam),
                    L"ImmersiveColorSet") == 0
                && themeSystem_.FollowSystem())
            {
                themeSystem_.SetActiveId(themeSystem_.SystemDefaultId(), false);
                ApplyThemeConfig(themeSystem_.Resolved());
            }
            return false;
        };

        window_.SetMinSize(900, 600);

        // 全局快捷键：无论焦点在编辑器、预览还是面板，均响应保存 / 全选 / 查找
        window_.AddKeyHandler([this](int vk) -> bool
        {
            // 修饰键自身的按下事件也会进入快捷键处理：不得当作普通快捷键提交/退出内联编辑。
            if (vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL
                || vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU
                || vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT
                || vk == VK_LWIN || vk == VK_RWIN)
            {
                return false;
            }
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (vk == VK_F5 && !ctrl && !alt && !shift)
            {
                // 全局 F5：无论焦点在编辑器还是预览区，都按磁盘最新内容重新加载当前文档。
                ReloadDocumentFromDisk(activeIndex_, true);
                return true;
            }
            if (!ctrl || alt)
            {
                return false;
            }
            const bool inlineFocused = inlineEdit_.active && inlineSourceEdit_
                && window_.GetFocusedElement() == inlineSourceEdit_.get();
            const bool cellFocused = tableCellEdit_.active && tableCellEditor_
                && window_.GetFocusedElement() == tableCellEditor_.get();
            if (inlineFocused)
            {
                if (vk == 'S')
                {
                    FinishInlineObjectEdit();
                    SaveActiveDocument(shift);
                    return true;
                }
                if (vk == 'Z' || vk == 'Y' || vk == 'A' || vk == 'C' || vk == 'X' || vk == 'V')
                {
                    return false;   // 交给内联源码编辑框自身的撤销 / 选择 / 剪贴板处理
                }
                FinishInlineObjectEdit();   // 其他全局快捷键先提交并退出内联编辑
            }
            if (cellFocused)
            {
                if (vk == 'S')
                {
                    FinishTableCellEdit(false);
                    SaveActiveDocument(shift);
                    return true;
                }
                if (vk == 'Z' || vk == 'Y' || vk == 'A' || vk == 'C' || vk == 'X' || vk == 'V')
                {
                    return false;   // 交给单元格编辑框自身的撤销 / 选择 / 剪贴板处理
                }
                FinishTableCellEdit(false);
            }
            if (shift && vk == 'T') { ReopenClosedTab(); return true; }
            if (!shift && (vk == '0' || vk == VK_NUMPAD0) && previewCard_->IsVisible())
            {
                ApplyPreviewZoomSteps(static_cast<int>(kPreviewFontSizeDefault - previewFontSize_));
                return true;
            }
            if (vk == 'Z')
            {
                if (editor_)
                {
                    if (shift)
                    {
                        editor_->Redo();
                    }
                    else
                    {
                        editor_->Undo();
                    }
                }
                return true;
            }
            if (vk == 'Y')
            {
                if (editor_)
                {
                    editor_->Redo();
                }
                return true;
            }
            if (vk == 'S')
            {
                SaveActiveDocument(shift);
                return true;
            }
            if (vk == 'B' && shift)
            {
                ToggleSidebar();
                return true;
            }
            if (vk == 'L' && shift)
            {
                ToggleRecentSidebar();
                return true;
            }
            if (vk == 'A')
            {
                const bool previewFocused = previewEdit_ && previewCard_ && previewCard_->IsVisible()
                    && (window_.GetFocusedElement() == previewEdit_.get()
                        || (editorPane_ && !editorPane_->IsVisible()));
                if (previewFocused)
                {
                    previewEdit_->SelectAll();
                }
                else if (editor_)
                {
                    editor_->SelectAll();
                }
                return true;
            }
            if (vk == 'C')
            {
                const bool previewFocused = previewEdit_ && previewCard_ && previewCard_->IsVisible()
                    && (window_.GetFocusedElement() == previewEdit_.get()
                        || (editorPane_ && !editorPane_->IsVisible()));
                if (previewFocused)
                {
                    if (!CopyPreviewTableSelection())
                    {
                        previewEdit_->Copy();
                    }
                    return true;
                }
                return false;
            }
            if (vk == 'F')
            {
                if (shift)
                {
                    FormatActiveDocument();
                }
                else
                {
                    ShowFind();
                }
                return true;
            }
            if (vk == 'H' && !shift)
            {
                ShowReplace();
                return true;
            }
            if (vk == 'P' && shift)
            {
                ShowCommandPalette();
                return true;
            }
            if (vk == 'W' && shift)
            {
                SetWysiwygEnabled(!wysiwygEnabled_);
                return true;
            }
            return false;
        });

        titleBar_ = std::make_shared<ZufyUI::DefaultTitleBar>();
        viewModeToggle_ = std::make_shared<ViewModeToggle>();
        titleBar_->AddCustomButton(viewModeToggle_);
        // 注册自定义按钮时标题栏会先写入系统按钮宽度。
        viewModeToggle_->SetButtonWidth(ViewModeToggle::PreferredWidth);
        viewModeToggle_->Connect(viewModeToggle_->ModeSelected, [this](int mode)
            { SetViewMode(mode); });
        window_.SetCustomTitleBar(titleBar_);

        themeSystem_.Load();
        wrap_ = themeSystem_.WordWrap();
        const ThemeConfig startupTheme = themeSystem_.Resolved();
        ZufyUI::ThemeManager::SetAppTheme(BuildChromeTheme(startupTheme));
        SetUiPalette(BuildUiPalette(startupTheme));
        window_.SetBorderColor(ToColorRef(
            ZufyUI::ThemeManager::AppTheme().Get(ZufyUI::ThemeRole::Border)));
        ApplyWindowBackdrop();
        window_.Connect(window_.BackdropUnsupported, [this]()
        {
            const ZufyUI::Color color = ZufyUI::ThemeManager::AppTheme()
                .Get(ZufyUI::ThemeRole::Backdrop);
            const DWORD tint = 0xFF000000u
                | (static_cast<DWORD>(std::lround(color.r * 255.0f)) << 16)
                | (static_cast<DWORD>(std::lround(color.g * 255.0f)) << 8)
                | static_cast<DWORD>(std::lround(color.b * 255.0f));
            window_.SetBackdrop(ZufyUI::Backdrop::None, tint);
        });
        window_.Connect(window_.Closing, [this](bool* cancel)
        {
            if (inlineEdit_.active)
            {
                FinishInlineObjectEdit();   // 关闭前写回内联编辑草稿
            }
            if (tableCellEdit_.active)
            {
                FinishTableCellEdit(false);   // 关闭前写回表格单元格草稿
            }
            // 关闭前先落盘会话（含未保存内容），与关闭确认结果无关，避免异常退出丢失
            SaveSession();
            std::string error;
            if (!sessionWriter_.Flush(error))
            {
                OutputDebugStringA(("EasyPad: session flush failed: " + error + "\n").c_str());
            }
            if (!CanCloseApplication() && cancel != nullptr)
            {
                *cancel = true;
            }
        });

        root_ = window_.GetRootColumnBox();
        root_->SetMargin(ZufyUI::Thickness(0, 0, 0, 0));
        root_->SetSpacing(0);

        BuildMenuBar();
        BuildToolbar();
        BuildTabStrip();

        EditorHost::Callbacks callbacks;
        callbacks.onTextModified = [this]() { OnTextModified(); };
        callbacks.onSelectionChanged = [this]()
        {
            UpdateCursorStatus();
            UpdateSidebarHighlight();
        };
        callbacks.onContentTimer = [this]() { OnContentTimer(); };
        callbacks.onSessionTimer = [this]() { if (pendingSessionFlush_) SaveSession(); };
        callbacks.onPreviewTimer = [this]() { EnsurePreviewChunksLoaded(); };
        callbacks.onValidationTimer = [this]() { OnValidationTimer(); };
        callbacks.onScroll = [this]() { UpdateEditorScrollBar(); };
        callbacks.onShortcut = [this](int key, int modifiers) { return OnEditorShortcut(key, modifiers); };
        callbacks.onWheel = [this](int delta, POINT screenPoint)
        {
            return HandleSplitWheel(delta, screenPoint);
        };
        callbacks.onEditorMouseDown = [this]()
        {
            if (inlineEdit_.active)
            {
                FinishInlineObjectEdit();
            }
            if (tableCellEdit_.active)
            {
                FinishTableCellEdit(false);
            }
            if (previewEdit_)
            {
                if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
                {
                    preview->SetActiveCodeBlockId(-1);
                }
            }
        };

        editor_ = std::make_unique<EditorHost>(window_, std::move(callbacks));
        if (!editor_->IsValid())
        {
            ShowMessage(L"启动失败", L"Scintilla 编辑控件创建失败。", ZufyUI::MessageBox::Icon::Error);
            return false;
        }
        editor_->SetWrapMode(static_cast<syntax::WrapMode>(themeSystem_.WrapMode()));
        editor_->ApplyPalette(BuildEditorPalette(startupTheme));
        editor_->SetWhitespaceVisible(showWhitespace_);

        BuildWorkspace();
        BuildProblemsPanel();
        BuildSearchResultsPanel();
        BuildStatusBar();
        ApplyChromeColors();
        statusFeedbackTimer_ = window_.CreateTimer(0);
        if (statusFeedbackTimer_)
        {
            statusFeedbackTimer_->Tick.connect([this]()
            {
                if (statusFeedbackTimer_)
                {
                    statusFeedbackTimer_->Stop();
                }
                if (statusFeedbackLabel_)
                {
                    statusFeedbackLabel_->SetVisible(false);
                }
            });
        }
        ApplyCodeHighlightSettings();

        ApplyWindowIcon();
        SetupFileDrop();

        // 优先恢复上次会话（含未保存内容）；没有可用会话时才显示欢迎文档。
        if (!RestoreSession())
        {
            AddWelcomeDocument();
        }

        UpdateToolbarVisibility();
        UpdateStatus();
        UpdateWindowTitle();
        single_instance::MarkWindow(window_.GetHwnd());
        return true;
    }

    void App::SetupFileDrop()
    {
        if (window_.GetHwnd() == nullptr)
        {
            return;
        }

        // Scintilla 自带文本拖放目标会截获文件拖入；撤销后在编辑窗口与其宿主
        // 重新注册文件落点，保证拖放区域覆盖整个应用窗口。
        if (editor_ && editor_->IsValid())
        {
            HWND editorHwnd = editor_->GetWindowHandle();
            RevokeDragDrop(editorHwnd);
            auto* target = new ZufyUI::detail::WindowDropTarget(&window_);
            if (FAILED(RegisterDragDrop(editorHwnd, target)))
            {
                target->Release();
            }
            else
            {
                editorDropTarget_.Attach(target);
            }

            HWND hostHwnd = editor_->GetView() ? editor_->GetView()->GetHostHwnd() : nullptr;
            if (hostHwnd != nullptr)
            {
                auto* hostTarget = new ZufyUI::detail::WindowDropTarget(&window_);
                if (FAILED(RegisterDragDrop(hostHwnd, hostTarget)))
                {
                    hostTarget->Release();
                }
                else
                {
                    editorHostDropTarget_.Attach(hostTarget);
                }
            }
        }

        window_.SetDropTargetEnabled(true);
        window_.Connect(window_.DragEnter, [this](ZufyUI::DragEventArgs& e) { HandleDragOver(e); });
        window_.Connect(window_.DragOver, [this](ZufyUI::DragEventArgs& e) { HandleDragOver(e); });
        window_.Connect(window_.DragLeave, [this](ZufyUI::DragEventArgs&) { SetDropActive(false); });
        window_.Connect(window_.Drop, [this](ZufyUI::DragEventArgs& e) { HandleFileDrop(e); });

        window_.Connect(ZufyUI::UIZSignals::DrawOverlay,
            [this](ZufyUI::Window* window, ID2D1RenderTarget* renderTarget)
            {
                if (window == &window_)
                {
                    DrawDropOverlay(renderTarget);
                    if (previewCard_ && previewCard_->IsVisible())
                    {
                        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
                        {
                            preview->DrawPreviewCopyOverlay(renderTarget);
                            DrawMarkdownInsertMenu(renderTarget);
                        }
                    }
                }
            });
        window_.Connect(ZufyUI::UIZSignals::GlobalMouseDown,
            [this](ZufyUI::Window* window, float x, float y)
            {
                if (window != &window_ || (!inlineEdit_.active && !tableCellEdit_.active)
                    || !previewEdit_)
                {
                    return;
                }
                if (previewCard_ && previewCard_->IsVisible())
                {
                    auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_);
                    if (inlineEdit_.active && preview && preview->IsPointInInlineCard(x, y))
                    {
                        return;   // 卡片内点击由预览控件自行处理并保持编辑态
                    }
                    if (tableCellEdit_.active && tableCellEditor_ && tableCellEditor_->IsVisible())
                    {
                        const ZufyUI::Rect cellEditorRect = tableCellEditor_->GetArrangedRect();
                        if (x >= cellEditorRect.x && x <= cellEditorRect.x + cellEditorRect.width
                            && y >= cellEditorRect.y
                            && y <= cellEditorRect.y + cellEditorRect.height)
                        {
                            return;   // 单元格编辑框内点击保持编辑态
                        }
                    }
                    const ZufyUI::Rect pane = previewEdit_->GetArrangedRect();
                    if (x >= pane.x && x <= pane.x + pane.width
                        && y >= pane.y && y <= pane.y + pane.height)
                    {
                        // 预览内其他位置：内联卡片交给 OnPreviewClicked 判断切换或退出；
                        // 表格单元格编辑由预览控件 OnMouseDown 触发提交后退出。
                        return;
                    }
                }
                if (inlineEdit_.active)
                {
                    FinishInlineObjectEdit();
                }
                if (tableCellEdit_.active)
                {
                    FinishTableCellEdit(false);
                }
            });
    }

    void App::HandleDragOver(ZufyUI::DragEventArgs& e)
    {
        const bool hasFiles = e.data.HasFiles();
        e.effect = hasFiles ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        SetDropActive(hasFiles);
    }

    void App::HandleFileDrop(ZufyUI::DragEventArgs& e)
    {
        std::vector<std::wstring> files;
        if (e.data.HasFiles())
        {
            for (const std::wstring& path : e.data.GetFiles())
            {
                std::error_code error;
                if (std::filesystem::is_regular_file(path, error))
                {
                    files.push_back(path);
                }
            }
        }

        e.effect = files.empty() ? DROPEFFECT_NONE : DROPEFFECT_COPY;
        SetDropActive(false);

        for (const std::wstring& path : files)
        {
            if (IsImageFile(path))
            {
                InsertDroppedImage(path, e.x, e.y);
            }
            else
            {
                OpenPath(path);
            }
        }
    }

    void App::InsertDroppedImage(const std::wstring& path, float xDip, float yDip)
    {
        if (editor_ == nullptr || !editor_->IsValid())
        {
            return;
        }
        if (ActiveDocument() == nullptr)
        {
            NewDocument(TextLanguage::MARKDOWN);
        }
        else if (!SupportsMarkdownEditing(ActiveDocument()->language))
        {
            ShowMessage(L"插入图片", L"拖入图片并插入引用仅支持 Markdown 与纯文本文档。",
                ZufyUI::MessageBox::Icon::Info);
            return;
        }

        // 拖到哪插到哪：窗口客户区 DIP 落点换算成屏幕坐标，落在编辑器内时把光标移过去。
        HWND sciHwnd = editor_->GetWindowHandle();
        POINT point{ static_cast<LONG>(xDip * window_.GetDpiScale() / 96.0f),
                     static_cast<LONG>(yDip * window_.GetDpiScale() / 96.0f) };
        ClientToScreen(window_.GetHwnd(), &point);
        RECT editorRect{};
        if (GetWindowRect(sciHwnd, &editorRect) && PtInRect(&editorRect, point))
        {
            ScreenToClient(sciHwnd, &point);
            const std::size_t position = editor_->PositionFromPoint(point.x, point.y);
            if (position != std::string::npos)
            {
                editor_->SelectRange(position, position);
            }
        }

        // Markdown 链接目标里反斜杠是转义符，统一换成正斜杠；尖括号包裹以支持空格路径。
        std::wstring ref = path;
        std::replace(ref.begin(), ref.end(), L'\\', L'/');

        std::wstring alt = FileNameOf(path);
        const std::size_t dot = alt.rfind(L'.');
        if (dot != std::wstring::npos && dot > 0)
        {
            alt.resize(dot);
        }
        // 文件名中的方括号会截断 ![] 语法，替换成空格。
        std::replace_if(alt.begin(), alt.end(),
            [](wchar_t ch) { return ch == L'[' || ch == L']'; }, L' ');

        editor_->InsertText(text::wideToUtf8(L"![" + alt + L"](<" + ref + L">)"));
        editor_->FocusEditor();
    }

    void App::SetDropActive(bool active)
    {
        if (dropActive_ == active)
        {
            return;
        }
        dropActive_ = active;
        if (HWND hwnd = window_.GetHwnd())
        {
            // 拖放期间消息队列被 OLE 连续占满，普通 InvalidateRect 的 WM_PAINT 会被饿死；
            // 用 UPDATENOW 同步重绘，保证拖入/离开时的视觉反馈立即出现。
            RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        }
    }

    void App::DrawDropOverlay(ID2D1RenderTarget* renderTarget)
    {
        if (!dropActive_ || renderTarget == nullptr)
        {
            return;
        }

        const float width = window_.GetClientWidthDip();
        const float height = window_.GetClientHeightDip();
        if (width <= 8.0f || height <= 8.0f)
        {
            return;
        }

        const ZufyUI::Color accent = GetUiPalette().accent;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush;
        if (FAILED(renderTarget->CreateSolidColorBrush(
            D2D1::ColorF(accent.r, accent.g, accent.b, 0.12f), fillBrush.GetAddressOf())))
        {
            return;
        }
        if (FAILED(renderTarget->CreateSolidColorBrush(
            D2D1::ColorF(accent.r, accent.g, accent.b, 1.0f), borderBrush.GetAddressOf())))
        {
            return;
        }

        const D2D1_ROUNDED_RECT outline = D2D1::RoundedRect(
            D2D1::RectF(6.0f, 6.0f, width - 6.0f, height - 6.0f), 14.0f, 14.0f);
        renderTarget->FillRoundedRectangle(outline, fillBrush.Get());
        renderTarget->DrawRoundedRectangle(outline, borderBrush.Get(), 2.5f);
    }

    void App::BuildMenuBar()
    {
        menuBar_ = std::make_shared<ZufyUI::MenuBar>();
        ZufyUI::Menu::DefaultFont = MakeFont(13.0f);
        menuBar_->SetFont(MakeFont(12.5f));
        menuBar_->SetOpenOnHover(true);

        auto fileMenu = std::make_shared<ZufyUI::Menu>();
        fileMenu->AddItem(L"新建文本          Ctrl+N", [this]() { NewDocument(TextLanguage::PLAIN_TEXT); });
        fileMenu->AddItem(L"新建 Markdown     Ctrl+Shift+N", [this]() { NewDocument(TextLanguage::MARKDOWN); });
        fileMenu->AddSeparator();
        fileMenu->AddItem(L"打开…             Ctrl+O", [this]() { OpenFilesDialog(); });
        fileMenu->AddItem(L"文档对比…         Ctrl+Shift+D", [this]() { ShowDiffWindow(); });
        fileMenu->AddSeparator();
        fileMenu->AddItem(L"保存              Ctrl+S", [this]() { SaveActiveDocument(false); });
        fileMenu->AddItem(L"另存为…           Ctrl+Shift+S", [this]() { SaveActiveDocument(true); });
        {
            auto encodingMenu = std::make_shared<ZufyUI::Menu>();
            encodingMenu->AddItem(L"UTF-8", [this]() { ConvertActiveEncoding(TextEncoding::UTF8); });
            encodingMenu->AddItem(L"UTF-8 BOM", [this]() { ConvertActiveEncoding(TextEncoding::UTF8_BOM); });
            encodingMenu->AddItem(L"UTF-16 LE", [this]() { ConvertActiveEncoding(TextEncoding::UTF16_LE); });
            encodingMenu->AddItem(L"UTF-16 BE", [this]() { ConvertActiveEncoding(TextEncoding::UTF16_BE); });
            fileMenu->AddSubmenu(L"编码", encodingMenu);
            auto eolMenu = std::make_shared<ZufyUI::Menu>();
            eolMenu->AddItem(L"LF (Unix)", [this]() { ConvertActiveEol(EolStyle::LF); });
            eolMenu->AddItem(L"CRLF (Windows)", [this]() { ConvertActiveEol(EolStyle::CRLF); });
            fileMenu->AddSubmenu(L"换行符", eolMenu);
        }
        fileMenu->AddItem(L"从磁盘重新加载    F5",
            [this]() { ReloadDocumentFromDisk(activeIndex_, true); });
        fileMenu->AddSeparator();
        fileMenu->AddItem(L"导出文档包…", [this]() { ExportDocumentBundle(); });
        fileMenu->AddSeparator();
        fileMenu->AddItem(L"打印…             Ctrl+P", [this]() { PrintActiveDocument(); });
        fileMenu->AddItem(L"导出为 PDF…", [this]() { ExportActivePdf(); });
        fileMenu->AddItem(L"导出为 HTML…", [this]() { ExportActiveDocumentAsHtml(); });
        fileMenu->AddSeparator();
        fileMenu->AddItem(L"关闭当前标签      Ctrl+W",
            [this]() { RequestCloseDocument(activeIndex_); });
        fileMenu->AddItem(L"退出",
            [this]() { PostMessageW(window_.GetHwnd(), WM_CLOSE, 0, 0); });
        menuBar_->AddMenu(L"文件(F)", fileMenu);

        auto editMenu = std::make_shared<ZufyUI::Menu>();
        editMenu->AddItem(L"撤销              Ctrl+Z", [this]() { if (editor_) editor_->Undo(); });
        editMenu->AddItem(L"重做              Ctrl+Y", [this]() { if (editor_) editor_->Redo(); });
        editMenu->AddSeparator();
        editMenu->AddItem(L"剪切              Ctrl+X", [this]() { if (editor_) editor_->Cut(); });
        const auto previewCopyTarget = [this]()
        {
            return previewEdit_ && previewCard_ && previewCard_->IsVisible()
                && (window_.GetFocusedElement() == previewEdit_.get()
                    || (editorPane_ && !editorPane_->IsVisible()));
        };
        editMenu->AddItem(L"复制              Ctrl+C", [this, previewCopyTarget]()
        {
            if (previewCopyTarget())
            {
                if (!CopyPreviewTableSelection())
                {
                    previewEdit_->Copy();
                }
            }
            else if (editor_)
            {
                editor_->Copy();
            }
        });
        editMenu->AddItem(L"粘贴              Ctrl+V", [this]() { if (editor_) editor_->Paste(); });
        editMenu->AddItem(L"全选              Ctrl+A", [this, previewCopyTarget]()
        {
            if (previewCopyTarget())
            {
                previewEdit_->SelectAll();
            }
            else if (editor_)
            {
                editor_->SelectAll();
            }
        });
        editMenu->AddSeparator();
        editMenu->AddItem(L"复制当前行          Ctrl+D", [this]() { if (editor_) editor_->DuplicateLine(); });
        editMenu->AddItem(L"删除当前行", [this]() { if (editor_) editor_->DeleteLine(); });
        editMenu->AddItem(L"上移当前行          Alt+↑", [this]() { if (editor_) editor_->MoveLine(true); });
        editMenu->AddItem(L"下移当前行          Alt+↓", [this]() { if (editor_) editor_->MoveLine(false); });
        editMenu->AddItem(L"切换行注释          Alt+C", [this]() { if (editor_) editor_->ToggleLineComment(); });
        editMenu->AddSeparator();
        editMenu->AddItem(L"查找…             Ctrl+F", [this]() { ShowFind(); });
        editMenu->AddItem(L"替换…             Ctrl+H", [this]() { ShowReplace(); });
        menuBar_->AddMenu(L"编辑(E)", editMenu);

        auto formatMenu = std::make_shared<ZufyUI::Menu>();
        formatMenu->AddItem(L"格式化 JSON / YAML    Ctrl+Shift+F", [this]() { FormatActiveDocument(); });
        formatMenu->AddItem(L"校验 JSON / YAML      Ctrl+Shift+K",
            [this]() { ValidateData(true, true, true); });
        formatMenu->AddSeparator();
        {
            const auto ensureMarkdownEditing = [this]() -> bool
            {
                const TextDocument* document = ActiveDocument();
                if (document != nullptr && SupportsMarkdownEditing(document->language))
                {
                    return true;
                }
                ShowMessage(L"Markdown 列表", L"列表操作仅支持 Markdown 与纯文本文档。",
                    ZufyUI::MessageBox::Icon::Info);
                return false;
            };
            auto listMenu = std::make_shared<ZufyUI::Menu>();
            listMenu->AddItem(L"有序列表", [this, ensureMarkdownEditing]()
            {
                if (editor_ && ensureMarkdownEditing())
                {
                    editor_->ApplyListCommand(MarkdownListKind::ORDERED);
                }
            });
            listMenu->AddItem(L"无序列表", [this, ensureMarkdownEditing]()
            {
                if (editor_ && ensureMarkdownEditing())
                {
                    editor_->ApplyListCommand(MarkdownListKind::BULLET);
                }
            });
            listMenu->AddItem(L"任务列表", [this, ensureMarkdownEditing]()
            {
                if (editor_ && ensureMarkdownEditing())
                {
                    editor_->ApplyListCommand(MarkdownListKind::TASK);
                }
            });
            listMenu->AddSeparator();
            listMenu->AddItem(L"增加缩进", [this, ensureMarkdownEditing]()
            {
                if (editor_ && ensureMarkdownEditing())
                {
                    editor_->IndentSelection(true);
                }
            });
            listMenu->AddItem(L"减少缩进", [this, ensureMarkdownEditing]()
            {
                if (editor_ && ensureMarkdownEditing())
                {
                    editor_->IndentSelection(false);
                }
            });
            formatMenu->AddSubmenu(L"Markdown 列表", listMenu);
        }
        {
            auto tableMenu = std::make_shared<ZufyUI::Menu>();
            tableMenu->AddItem(L"插入表格…          Ctrl+T", [this]() { OpenInsertTableDialog(); });
            tableMenu->AddItem(L"插入代码块…        Ctrl+Shift+C", [this]() { OpenInsertCodeBlockDialog(); });
            tableMenu->AddItem(L"插入/编辑数学公式… Ctrl+Shift+E", [this]() { OpenMathEditor(); });
            tableMenu->AddItem(L"插入/编辑 Mermaid 图表… Ctrl+Shift+M", [this]() { OpenMermaidEditor(); });
            tableMenu->AddSeparator();
            tableMenu->AddItem(L"在下方插入行", [this]() { TableInsertRow(true); });
            tableMenu->AddItem(L"在上方插入行", [this]() { TableInsertRow(false); });
            tableMenu->AddItem(L"删除当前行", [this]() { TableDeleteRow(); });
            tableMenu->AddSeparator();
            tableMenu->AddItem(L"在右侧插入列", [this]() { TableInsertColumn(true); });
            tableMenu->AddItem(L"在左侧插入列", [this]() { TableInsertColumn(false); });
            tableMenu->AddItem(L"删除当前列", [this]() { TableDeleteColumn(); });
            tableMenu->AddSeparator();
            tableMenu->AddItem(L"合并单元格", [this]() { TableMergeCells(); });
            tableMenu->AddItem(L"拆分单元格", [this]() { TableSplitCell(); });
            tableMenu->AddSeparator();
            auto alignMenu = std::make_shared<ZufyUI::Menu>();
            alignMenu->AddItem(L"默认对齐", [this]() { TableSetAllAlignment(TableAlignment::DEFAULT); });
            alignMenu->AddItem(L"左对齐", [this]() { TableSetAllAlignment(TableAlignment::LEFT); });
            alignMenu->AddItem(L"居中对齐", [this]() { TableSetAllAlignment(TableAlignment::CENTER); });
            alignMenu->AddItem(L"右对齐", [this]() { TableSetAllAlignment(TableAlignment::RIGHT); });
            tableMenu->AddSubmenu(L"整表对齐", alignMenu);
            tableMenu->AddSeparator();
            tableMenu->AddItem(L"从剪贴板粘贴为表格 (CSV/TSV)",
                [this]() { PasteClipboardAsMarkdownTable(); });
            tableMenu->AddItem(L"复制当前表格为 CSV",
                [this]() { CopyCurrentTableAsCsv(); });
            formatMenu->AddSubmenu(L"Markdown 表格", tableMenu);
        }
        {
            auto viewMenu = std::make_shared<ZufyUI::Menu>();
            viewMenu->AddItem(L"编辑模式", [this]() { SetViewMode(0); });
            viewMenu->AddItem(L"分屏预览", [this]() { SetViewMode(1); });
            viewMenu->AddItem(L"仅预览", [this]() { SetViewMode(2); });
            viewMenu->AddSeparator();
            viewMenu->AddItem(L"所见即所得模式        Ctrl+Shift+W",
                [this]() { SetWysiwygEnabled(!wysiwygEnabled_); });
            formatMenu->AddSubmenu(L"Markdown 视图", viewMenu);
        }
        {
            const auto insertSnippet = [this](const std::string& snippet)
            {
                if (!CanInsertMarkdownBlock() || !editor_)
                {
                    ShowMessage(L"插入片段", L"Markdown 片段模板仅支持 Markdown 与纯文本文档。",
                        ZufyUI::MessageBox::Icon::Info);
                    return;
                }
                const std::string eol = CurrentEol();
                std::string converted = snippet;
                std::size_t pos = 0;
                while (pos < converted.size())
                {
                    const std::size_t found = converted.find('\n', pos);
                    if (found == std::string::npos)
                    {
                        break;
                    }
                    converted.replace(found, 1, eol);
                    pos = found + eol.size();
                }
                const std::size_t start = editor_->GetSelectionStart();
                const std::size_t end = editor_->GetSelectionEnd();
                const std::string text = editor_->GetText();
                const bool atLineStart = start == 0 || text[start - 1] == '\n';
                const bool endsWithEol = converted.size() >= eol.size()
                    && converted.compare(converted.size() - eol.size(), eol.size(), eol) == 0;
                std::string insertion;
                if (!atLineStart)
                {
                    insertion += eol;
                }
                insertion += converted;
                if (!endsWithEol)
                {
                    insertion += eol;
                }
                editor_->ReplaceTextRange(start, end, insertion);
                const std::size_t caret = start + insertion.size();
                editor_->SelectRange(caret, caret);
                PostMessageW(window_.GetHwnd(), kFocusEditorMessage, 0, 0);
            };
            auto snippetMenu = std::make_shared<ZufyUI::Menu>();
            snippetMenu->AddItem(L"行内分式公式",
                [insertSnippet]() { insertSnippet(R"($\frac{a}{b}$)"); });
            snippetMenu->AddItem(L"块级积分公式",
                [insertSnippet]() { insertSnippet("$$\n\\int_{a}^{b} f(x) \\, dx = F(b) - F(a)\n$$"); });
            snippetMenu->AddItem(L"三阶矩阵 (bmatrix)",
                [insertSnippet]() { insertSnippet(
                    "$$\n\\mathbf{A} = \\begin{bmatrix}\n1 & 2 & 3 \\\\\n4 & 5 & 6 \\\\\n7 & 8 & 9\n\\end{bmatrix}\n$$"); });
            auto diagramMenu = std::make_shared<ZufyUI::Menu>();
            for (const DiagramTemplate& diagram : diagramTemplates())
            {
                const std::string snippet = diagram.source;
                diagramMenu->AddItem(diagram.label,
                    [insertSnippet, snippet]() { insertSnippet(snippet); });
            }
            snippetMenu->AddSubmenu(L"图表", diagramMenu);
            snippetMenu->AddItem(L"任务清单模板",
                [insertSnippet]() { insertSnippet("- [ ] 待办事项\n- [x] 已完成事项"); });
            formatMenu->AddSubmenu(L"插入片段模板", snippetMenu);
        }
        menuBar_->AddMenu(L"格式(O)", formatMenu);

        auto viewMenu = std::make_shared<ZufyUI::Menu>();
        viewMenu->AddItem(L"查找标签…", [this]() { ShowNavigator(false); });
        viewMenu->AddItem(L"恢复关闭的标签    Ctrl+Shift+T", [this]() { ReopenClosedTab(); });
        viewMenu->AddItem(L"查找标题…", [this]() { ShowNavigator(true); });
        auto toolbar = std::make_shared<ZufyUI::Menu>();
        toolbar->AddItem(L"标准", [this]() { toolbarMode_ = 0; UpdateToolbarVisibility(); });
        toolbar->AddItem(L"精简", [this]() { toolbarMode_ = 1; UpdateToolbarVisibility(); });
        toolbar->AddItem(L"隐藏", [this]() { toolbarMode_ = 2; UpdateToolbarVisibility(); });
        viewMenu->AddSubmenu(L"工具栏", toolbar);
        viewMenu->AddItem(L"阅读设置…", [this]() { ShowReadingMenu(); });
        viewMenu->AddItem(L"命令面板…        Ctrl+Shift+P", [this]() { ShowCommandPalette(); });
        viewMenu->AddSeparator();
        wysiwygMenuItem_ = std::make_shared<ZufyUI::MenuItem>();
        wysiwygMenuItem_->type = ZufyUI::MenuItem::Type::Normal;
        wysiwygMenuItem_->text = L"所见即所得模式        Ctrl+Shift+W";
        wysiwygMenuItem_->checkable = true;
        wysiwygMenuItem_->checked = wysiwygEnabled_;
        window_.Connect(wysiwygMenuItem_->Clicked, [this]()
        {
            SetWysiwygEnabled(wysiwygMenuItem_ && wysiwygMenuItem_->checked);
        });
        viewMenu->items.push_back(wysiwygMenuItem_);
        recentSidebarMenuItem_ = std::make_shared<ZufyUI::MenuItem>();
        recentSidebarMenuItem_->type = ZufyUI::MenuItem::Type::Normal;
        recentSidebarMenuItem_->text = L"显示最近文件侧边栏        Ctrl+Shift+L";
        recentSidebarMenuItem_->checkable = true;
        recentSidebarMenuItem_->checked = recentSidebarExpanded_;
        window_.Connect(recentSidebarMenuItem_->Clicked, [this]()
        {
            SetRecentSidebarExpanded(recentSidebarMenuItem_ && recentSidebarMenuItem_->checked);
        });
        viewMenu->items.push_back(recentSidebarMenuItem_);
        outlineSidebarMenuItem_ = std::make_shared<ZufyUI::MenuItem>();
        outlineSidebarMenuItem_->type = ZufyUI::MenuItem::Type::Normal;
        outlineSidebarMenuItem_->text = L"显示侧边栏        Ctrl+Shift+B";
        outlineSidebarMenuItem_->checkable = true;
        outlineSidebarMenuItem_->checked = sidebarState_.IsVisible();
        window_.Connect(outlineSidebarMenuItem_->Clicked, [this]()
        {
            SetSidebarVisible(outlineSidebarMenuItem_ && outlineSidebarMenuItem_->checked);
        });
        viewMenu->items.push_back(outlineSidebarMenuItem_);
        // 菜单打开时以实际状态为准：关闭按钮隐藏后选项仍保持同步。
        viewMenu->onOpening = [this](ZufyUI::Menu&)
        {
            if (outlineSidebarMenuItem_)
            {
                outlineSidebarMenuItem_->checked = sidebarState_.IsVisible();
            }
            if (recentSidebarMenuItem_)
            {
                recentSidebarMenuItem_->checked = recentSidebarExpanded_;
            }
            if (wysiwygMenuItem_)
            {
                wysiwygMenuItem_->checked = wysiwygEnabled_;
            }
        };
        viewMenu->AddSeparator();
        viewMenu->AddCheckItemCb(L"自动换行          Alt+Z", wrap_, [this](bool on)
        {
            wrap_ = on;
            themeSystem_.SetWrapMode(on ? 1 : 0, true);
            if (editor_)
            {
                editor_->SetWrapMode(static_cast<syntax::WrapMode>(themeSystem_.WrapMode()));
            }
        });
        viewMenu->AddCheckItemCb(L"显示空格与 Tab 标记", showWhitespace_, [this](bool on)
        {
            SetWhitespaceVisible(on);
        });
        viewMenu->AddItem(L"显示/隐藏问题面板", [this]() { ToggleProblems(); });
        menuBar_->AddMenu(L"视图(V)", viewMenu);

        auto settingsMenu = std::make_shared<ZufyUI::Menu>();
        settingsMenu->AddItem(L"主题预览中心…", [this]() { OpenThemeCenter(); });
        settingsMenu->AddItem(L"代码展示设置…", [this]() { OpenCodeHighlightSettings(); });
        menuBar_->AddMenu(L"设置(S)", settingsMenu);

        auto helpMenu = std::make_shared<ZufyUI::Menu>();
        helpMenu->AddItem(L"快捷键说明          Ctrl+/", [this]() { ShowShortcuts(); });
        helpMenu->AddSeparator();
        helpMenu->AddItem(L"关于 EasyPad", [this]() { ShowAbout(); });
        menuBar_->AddMenu(L"帮助(H)", helpMenu);

        window_.SetMenuBar(menuBar_);
    }

    void App::BuildToolbar()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color transparent = Transparent();

        toolbar_ = std::make_shared<ZufyUI::RowBox>();
        toolbar_->SetHeight(34.0f);
        toolbar_->SetSpacing(1.0f);
        toolbar_->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        auto toolbarCard = std::make_shared<ZufyUI::Card>();
        toolbarCard_ = toolbarCard;
        toolbarCard->SetHeight(42.0f);
        toolbarCard->SetMargin(ZufyUI::Thickness(0, 0, 0, 0));
        toolbarCard->SetPadding(4.0f);
        toolbar_->SetMargin(ZufyUI::Thickness(8, 0, 8, 0));
        toolbarCard->SetCornerRadius(0.0f);
        toolbarCard->SetShadow(false);
        toolbarCard->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        toolbarCard->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        toolbarCard->SetContent(toolbar_);

        auto addDivider = [this, theme]()
        {
            auto divider = std::make_shared<ZufyUI::Label>(L"");
            divider->SetWidth(1.0f);
            divider->SetHeight(18.0f);
            divider->SetMargin(ZufyUI::Thickness(5, 0, 5, 0));
            divider->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Divider));
            divider->SetBackgroundCornerRadius(0.5f);
            toolbar_->AddChild(divider);
            return divider;
        };

        auto makeIconButton = [this, transparent, theme](ZufyUI::Icon icon,
            const std::wstring& accessibleName, const std::wstring& tooltip, std::function<void()> action)
        {
            auto button = std::make_shared<ZufyUI::Button>(L"");
            button->SetWidth(30.0f);
            button->SetHeight(30.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(6.0f);
            button->SetIcon(icon, 16.5f);
            button->SetIconColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            button->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            button->SetColors(transparent,
                theme.Get(ZufyUI::ThemeRole::ControlHover),
                theme.Get(ZufyUI::ThemeRole::ControlPressed));
            button->SetAccessibleName(accessibleName);
            button->SetToolTip(tooltip);
            button->SetVerticalStretchWeight(0.0f);
            button->SetHorizontalStretchWeight(0.0f);
            button->SetAutoSizeToText(false);
            ApplyHoverTiming(button);
            button->Connect(button->Clicked, [action = std::move(action)]() { action(); });
            toolbar_->AddChild(button);
            return button;
        };

        constexpr auto iconCode = static_cast<ZufyUI::Icon>(0xE943);       // Code
        constexpr auto iconBulletList = static_cast<ZufyUI::Icon>(0xE8FD); // BulletedList

        auto makeTextIconButton = [this, transparent, theme](const std::wstring& text,
            const std::wstring& accessibleName, const std::wstring& tooltip, std::function<void()> action)
        {
            auto button = std::make_shared<ZufyUI::Button>(text);
            button->SetWidth(30.0f);
            button->SetHeight(30.0f);
            button->SetPadding(0.0f);
            button->SetCornerRadius(6.0f);
            button->SetFont(MakeFont(13.0f, true));
            button->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            button->SetColors(transparent,
                theme.Get(ZufyUI::ThemeRole::ControlHover),
                theme.Get(ZufyUI::ThemeRole::ControlPressed));
            button->SetAccessibleName(accessibleName);
            button->SetToolTip(tooltip);
            button->SetVerticalStretchWeight(0.0f);
            button->SetHorizontalStretchWeight(0.0f);
            button->SetAutoSizeToText(false);
            ApplyHoverTiming(button);
            button->Connect(button->Clicked, [action = std::move(action)]() { action(); });
            toolbar_->AddChild(button);
            return button;
        };

        newTextButton_ = makeIconButton(ZufyUI::Icon::File, L"新建文本",
            L"新建普通文本（Ctrl+N）", [this]() { NewDocument(TextLanguage::PLAIN_TEXT); });
        // 紧邻「新建文本」：自定义折角文档 + M 图标，避免与空白页入口混淆。
        newMarkdownButton_ = makeIconButton(ZufyUI::Icon::None,
            L"新建 Markdown 文档", L"新建 Markdown 文档",
            [this]()
            {
                // 防抖：300ms 内的重复点击只生效一次，避免连点创建多个文档。
                const auto now = std::chrono::steady_clock::now();
                if (now - lastNewMarkdownClick_ < std::chrono::milliseconds(300))
                {
                    return;
                }
                lastNewMarkdownClick_ = now;
                NewDocument(TextLanguage::MARKDOWN);
            });
        newMarkdownButton_->SetContent(std::make_shared<MarkdownFileIcon>());
        openButton_ = makeIconButton(ZufyUI::Icon::Open, L"打开",
            L"打开文本文件（Ctrl+O）", [this]() { OpenFilesDialog(); });
        saveButton_ = makeIconButton(ZufyUI::Icon::Save, L"保存",
            L"保存当前文档（Ctrl+S）", [this]() { SaveActiveDocument(false); });
        // 文件操作组内紧随保存：全局可用，与当前文档格式无关。
        diffButton_ = makeIconButton(ZufyUI::Icon::None, L"文档对比",
            L"文档对比（Ctrl+Shift+D）", [this]() { ShowDiffWindow(); });
        diffButton_->SetContent(std::make_shared<DiffCompareIcon>());

        toolbarDividerAfterFile_ = addDivider();
        undoButton_ = makeIconButton(ZufyUI::Icon::Undo, L"撤销",
            L"撤销（Ctrl+Z）", [this]() { if (editor_) editor_->Undo(); });
        redoButton_ = makeIconButton(ZufyUI::Icon::Redo, L"重做",
            L"重做（Ctrl+Y）", [this]() { if (editor_) editor_->Redo(); });
        toolbarDividerAfterHistory_ = addDivider();

        headingButton_ = makeTextIconButton(L"H", L"标题", L"切换标题级别（# / ## / ###）",
            [this]() { if (editor_) editor_->ToggleHeading(); });
        headingButton_->SetFont(MakeFont(14.0f, true));

        boldButton_ = makeTextIconButton(L"B", L"加粗", L"加粗（Ctrl+B）",
            [this]() { if (editor_) editor_->ToggleInlineWrap("**", "**"); });
        italicButton_ = makeTextIconButton(L"I", L"斜体", L"斜体（Ctrl+I）",
            [this]() { if (editor_) editor_->ToggleInlineWrap("*", "*"); });
        italicButton_->SetFont(MakeFont(13.5f, true, true));
        strikethroughButton_ = makeTextIconButton(L"~~", L"删除线",
            L"删除线（~~文字~~）",
            [this]() { if (editor_) editor_->ToggleInlineWrap("~~", "~~"); });
        strikethroughButton_->SetFont(MakeFont(11.5f, true));

        linkButton_ = makeIconButton(ZufyUI::Icon::Link, L"链接", L"插入链接（Ctrl+K）",
            [this]() { if (editor_) editor_->InsertLink(); });

        textColorButton_ = makeTextIconButton(L"A", L"文字颜色",
            L"设置选中文字颜色（<span style=\"color:#…\">）", [this]() { PickTextColor(); });
        textColorButton_->SetFont(MakeFont(14.0f, true));

        toolbarDividerBeforeLists_ = addDivider();
        bulletButton_ = makeIconButton(iconBulletList, L"无序列表", L"切换无序列表",
            [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::BULLET); });
        orderedButton_ = makeTextIconButton(L"1.", L"有序列表", L"切换有序列表",
            [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::ORDERED); });
        taskButton_ = makeIconButton(static_cast<ZufyUI::Icon>(0xE9D5), L"任务列表",
            L"切换任务列表",
            [this]() { if (editor_) editor_->ApplyListCommand(MarkdownListKind::TASK); });
        quoteButton_ = makeTextIconButton(L"\u275D", L"引用", L"切换引用块",
            [this]() { if (editor_) editor_->ToggleBlockQuote(); });
        codeButton_ = makeIconButton(iconCode, L"行内代码", L"行内代码（Ctrl+`）",
            [this]() { if (editor_) editor_->ToggleInlineWrap("`", "`"); });
        footnoteButton_ = makeTextIconButton(L"[^1]", L"脚注",
            L"插入脚注引用与文末定义（[^1]）",
            [this]() { if (editor_) editor_->InsertFootnote(); });
        footnoteButton_->SetFont(MakeFont(10.0f, true));

        toolbarDividerBeforeInsert_ = addDivider();
        insertTableButton_ = makeIconButton(ZufyUI::Icon::None, L"插入表格",
            L"插入 Markdown 表格（Ctrl+T）", [this]() { OpenInsertTableDialog(); });
        insertTableButton_->SetContent(std::make_shared<TableInsertIcon>());
        insertCodeBlockButton_ = makeTextIconButton(L"{}", L"插入代码块",
            L"插入 Markdown 代码块（Ctrl+Shift+C）",
            [this]() { OpenInsertCodeBlockDialog(); });
        insertMathButton_ = makeTextIconButton(L"\u2211", L"数学公式",
            L"插入/编辑数学公式（Ctrl+Shift+E）", [this]() { OpenMathEditor(); });
        insertMathButton_->SetFont(MakeFont(15.0f, true, false, fonts::Role::LATIN));
        insertMermaidButton_ = makeIconButton(ZufyUI::Icon::None, L"编辑 Mermaid 图表",
            L"插入/编辑 Mermaid 图表（Ctrl+Shift+M）", [this]() { OpenMermaidEditor(); });
        insertMermaidButton_->SetContent(std::make_shared<MermaidInsertIcon>());
        toolbarDividerAfterFormat_ = addDivider();

        formatButton_ = makeTextIconButton(L"格式化", L"格式化", L"格式化 JSON / YAML（Ctrl+Shift+F）",
            [this]() { FormatActiveDocument(); });
        formatButton_->SetWidth(58.0f);
        formatButton_->SetFont(MakeFont(11.5f));

        validateButton_ = makeTextIconButton(L"校验", L"校验", L"校验 JSON / YAML（Ctrl+Shift+K）",
            [this]() { ValidateData(true, true, true); });
        validateButton_->SetWidth(48.0f);
        validateButton_->SetFont(MakeFont(11.5f));
        makeTextIconButton(L"查找", L"查找", L"查找（Ctrl+F）", [this]() { ShowFind(); })->SetWidth(44);
        makeTextIconButton(L"替换", L"替换", L"替换（Ctrl+H）", [this]() { ShowReplace(); })->SetWidth(44);
        moreButton_ = makeTextIconButton(L"…", L"更多格式", L"更多 Markdown 操作", [this]()
        {
            toolsPopup_ = std::make_shared<ZufyUI::Menu>();
            toolsPopup_->AddItem(L"代码块", [this]() { OpenInsertCodeBlockDialog(); });
            toolsPopup_->AddItem(L"数学公式", [this]() { OpenMathEditor(); });
            toolsPopup_->AddItem(L"Mermaid", [this]() { OpenMermaidEditor(); });
            toolsPopup_->AddItem(L"文字颜色", [this]() { PickTextColor(); });
            toolsPopup_->AddItem(L"脚注", [this]() { editor_->InsertFootnote(); });
            toolsPopup_->AddItem(L"引用", [this]() { editor_->ToggleBlockQuote(); });
            toolsPopup_->AddItem(L"行内代码", [this]() { editor_->ToggleInlineWrap("`", "`"); });
            toolsPopup_->ShowAtCursor();
        });
        readingButton_ = makeTextIconButton(L"阅读", L"阅读设置", L"排版、缩放、复制与导航",
            [this]() { ShowReadingMenu(); });
        readingButton_->SetWidth(116);
        readingButton_->SetFont(MakeFont(11.5f));

        auto stretch = std::make_shared<ZufyUI::Label>(L"");
        stretch->SetHeight(1.0f);
        stretch->SetHorizontalStretchWeight(1.0f);
        toolbar_->AddChild(stretch);

        // 主视图侧边栏显隐入口：左侧最近文件栏与右侧大纲栏各自独立开关。
        recentSidebarToggleButton_ = makeIconButton(ZufyUI::Icon::None, L"切换最近文件侧边栏",
            L"展开/收起最近文件侧边栏（Ctrl+Shift+L）", [this]() { ToggleRecentSidebar(); });
        recentSidebarToggleIcon_ = std::make_shared<SidebarToggleIcon>(true);
        recentSidebarToggleButton_->SetContent(recentSidebarToggleIcon_);

        sidebarToggleButton_ = makeIconButton(ZufyUI::Icon::None, L"切换侧边栏",
            L"显示/隐藏侧边栏（Ctrl+Shift+B）", [this]() { ToggleSidebar(); });
        sidebarToggleIcon_ = std::make_shared<SidebarToggleIcon>();
        sidebarToggleButton_->SetContent(sidebarToggleIcon_);

        settingsButton_ = makeIconButton(ZufyUI::Icon::Settings, L"设置",
            L"打开主题预览中心", [this]() { OpenThemeCenter(); });

        root_->AddChild(toolbarCard);
    }

    void App::BuildTabStrip()
    {
        tabBar_ = std::make_shared<TabStripRow>();
        tabBar_->SetSpacing(4.0f);
        tabBar_->SetHeight(32.0f);
        tabBar_->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        // 标签按文件名自适应宽度，超出视口交给横向滚动，避免等比压缩产生截断与空白
        tabBar_->SetFitToAvailable(false);
        tabBar_->SetReorderHandler([this](const std::vector<int>& order,
            const std::vector<float>& landingOffsets)
        {
            ApplyTabReorder(order, landingOffsets);
        });

        tabScroll_ = std::make_shared<TabScrollViewer>();
        tabScroll_->SetHeight(38.0f);
        tabScroll_->SetMargin(ZufyUI::Thickness(0, 5, 0, 1));
        tabScroll_->SetHorizontalScrollEnabled(true);
        tabScroll_->SetVerticalScrollEnabled(false);
        tabScroll_->SetVerticalScrollBarVisibility(ZufyUI::ScrollViewer::ScrollBarVisibility::Hidden);
        tabScroll_->SetHorizontalScrollBarVisibility(ZufyUI::ScrollViewer::ScrollBarVisibility::Auto);
        tabScroll_->SetScrollBarWidth(6.0f);
        tabScroll_->SetContent(tabBar_);

        auto strip = std::make_shared<ZufyUI::RowBox>();
        strip->SetHeight(44);
        strip->SetMargin(ZufyUI::Thickness(12, 0, 12, 0));
        strip->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        tabScroll_->SetHorizontalStretchWeight(1);
        strip->AddChild(tabScroll_);
        auto all = std::make_shared<ZufyUI::Button>(L"全部 ▾");
        all->SetWidth(64);
        all->SetHeight(26);
        const auto& theme = ZufyUI::ThemeManager::AppTheme();
        all->SetAutoSizeToText(false);
        all->SetFont(MakeFont(12));
        all->SetColors(Transparent(), theme.Get(ZufyUI::ThemeRole::ControlHover),
            theme.Get(ZufyUI::ThemeRole::ControlPressed));
        all->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
        all->SetToolTip(L"按名称或路径查找标签");
        all->Connect(all->Clicked, [this]() { ShowNavigator(false); });
        strip->AddChild(all);
        root_->AddChild(strip);
    }

    void App::BuildWorkspace()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();

        workspace_ = std::make_shared<ZufyUI::RowBox>();
        workspace_->SetSpacing(2.0f);
        workspace_->SetFillHeight(true);
        workspace_->SetHorizontalStretchWeight(1.0f);
        workspace_->SetVerticalStretchWeight(1.0f);

        editorPane_ = std::make_shared<ZufyUI::Card>();
        editorPane_->SetPadding(0.0f);
        editorPane_->SetCornerRadius(8.0f);
        editorPane_->SetShadow(false);
        editorPane_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        editorPane_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        editorPane_->SetFillWidth(true);
        editorPane_->SetFillHeight(true);
        editorPane_->SetHorizontalStretchWeight(1.0f);
        editor_->GetView()->SetFillWidth(true);
        editor_->GetView()->SetFillHeight(true);
        // 编辑器右侧留出独立条带放自定义滚动条：Scintilla 是浮动的顶层窗口，
        // 画在其上的 ZufyUI 元素会被 airspace 遮住，因此滚动条必须与编辑视图并排。
        auto editorScroll = std::make_shared<EditorScrollBar>();
        editorScroll->SetWidth(12.0f);
        editorScroll->SetFillHeight(true);
        editorScroll->SetVisible(false);
        editorScroll_ = editorScroll;
        editorScroll->ValueChanged = [this](float value, bool)
        {
            if (!editor_)
            {
                return;
            }
            const float dpi = window_.GetDpiScale() > 0.0f ? window_.GetDpiScale() : 96.0f;
            const float lineHeight = editor_->GetLineHeightPx() * 96.0f / dpi;
            if (lineHeight <= 0.0f)
            {
                return;
            }
            editor_->SetTopVisibleLine(
                static_cast<int>(std::lround(value / lineHeight)));
            if (IsSplitScrollSyncActive())
            {
                SyncPreviewToEditor();
            }
        };
        editorScroll->SetRefreshHandler([this]() { UpdateEditorScrollBar(); });
        auto editorRow = std::make_shared<ZufyUI::RowBox>();
        editorRow->SetSpacing(0.0f);
        editorRow->SetFillWidth(true);
        editorRow->SetFillHeight(true);
        // 分屏对齐：预览卡片有 18 DIP 内边距 + 2 DIP 文本顶距，编辑区使用相同顶部留白，
        // 使左右两侧正文行盒顶部处于同一水平线上。

        editorRow->AddChild(editor_->GetView());
        editorRow->AddChild(editorScroll);
        // 分屏标题各占 24 DIP，保留两侧正文相同的首行基线。
        auto paneContent = [](const std::shared_ptr<ZufyUI::UIElement>& body,
            std::shared_ptr<ZufyUI::Label>& caption, const wchar_t* title, float inset)
        {
            auto column = std::make_shared<ZufyUI::ColumnBox>();
            // 把上边距放在卡片内容层，避免伸缩行重复占用分配给正文的高度。
            column->SetMargin(ZufyUI::Thickness(0, inset, 0, 0));
            column->SetSpacing(inset > 0 ? 2.0f : 0.0f);
            column->SetFillHeight(true);
            column->SetFillWidth(true);
            caption = std::make_shared<ZufyUI::Label>(title);
            caption->SetFont(MakeFont(12.0f, true));
            caption->SetHeight(24);
            caption->SetMargin(ZufyUI::Thickness(inset, 0, 0, 0));
            caption->SetVisible(false);
            column->AddChild(caption);
            column->AddChild(body);
            return column;
        };
        editorRow->SetVerticalStretchWeight(1.0f);
        editorPane_->SetContent(paneContent(editorRow, sourceCaption_, L"Markdown 源码", 18));
        workspace_->AddChild(editorPane_);

        previewCard_ = std::make_shared<ZufyUI::Card>();
        previewCard_->SetFillWidth(true);
        previewCard_->SetFillHeight(true);
        previewCard_->SetHorizontalStretchWeight(1.0f);
        previewCard_->SetPadding(18.0f);
        previewCard_->SetCornerRadius(8.0f);
        previewCard_->SetShadow(false);
        previewCard_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        previewCard_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        previewCard_->SetVisible(false);

        previewEdit_ = std::make_shared<PreviewTextEdit>();
        previewEdit_->SetBaseFont(MakeFont(17.0f));
        // 预览统一使用 1.35 倍行距，标题、列表、表格等样式按同一倍率放大。
        previewEdit_->SetLineSpacingScale(1.35f);
        // 预览中的富文本行高包含字体回退度量，源码按常规正文行距排版。
        if (editor_)
        {
            editor_->SetPlainTextLineHeightDip(28.0f);
        }
        // 预览隐藏行号；正文在 BuildPreview 中按实际字体度量折行（含代码块长行），
        // 控件本身保持 NoWrap，保证富文本多色 Run 按单行精确绘制、右侧内容不被裁切。
        previewEdit_->SetWrapMode(ZufyUI::TextEdit::WrapMode::NoWrap);
        previewEdit_->SetShowLineNumbers(false);
        previewEdit_->SetTabSize(4);
        previewEdit_->SetInsertSpaces(true);
        previewEdit_->SetShowNewlines(false);
        previewEdit_->SetShowCurrentLine(false);
        previewEdit_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        previewEdit_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        previewEdit_->SetSelectionColor(theme.Get(ZufyUI::ThemeRole::Selection));
        previewEdit_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Surface));
        previewEdit_->SetCornerRadius(0.0f);
        previewEdit_->SetScrollBarWidth(10.0f);
        previewEdit_->SetScrollBarAutoShrink(false);
        previewEdit_->SetFillWidth(true);
        previewEdit_->SetFillHeight(true);
        previewEdit_->SetVerticalStretchWeight(1.0f);
        previewEdit_->Connect(previewEdit_->Clicked, [this](int pos)
        {
            if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
            {
                if (preview->ConsumeDeferredClick(pos)) return;
            }
            OnPreviewClicked(pos);
        });
        previewEdit_->Connect(previewEdit_->TableAppendRequested,
            [this](int tableId, int axis) { OnPreviewTableAppend(tableId, axis); });
        previewEdit_->Connect(previewEdit_->TableDeleteRequested,
            [this]() { OnPreviewTableDelete(); });
        previewEdit_->SetContextMenuFactory([this]() { return BuildPreviewTableMenu(); });

        inlineSourceEdit_ = std::make_shared<InlineSourceTextEdit>();
        inlineSourceEdit_->SetBaseFont(MakeFont(13.5f, false, false, fonts::Role::CODE));
        inlineSourceEdit_->SetShowLineNumbers(true);
        inlineSourceEdit_->SetWrapMode(ZufyUI::TextEdit::WrapMode::WidgetWidth);
        inlineSourceEdit_->SetLineSpacingScale(1.3f);
        inlineSourceEdit_->SetTabSize(4);
        inlineSourceEdit_->SetInsertSpaces(true);
        inlineSourceEdit_->SetShowNewlines(false);
        inlineSourceEdit_->SetShowCurrentLine(false);
        inlineSourceEdit_->SetVisible(false);
        inlineSourceEdit_->Connect(inlineSourceEdit_->TextChanged,
            [this](const std::wstring& draft) { OnInlineSourceChanged(draft); });
        inlineSourceEdit_->onEscape = [this]() { FinishInlineObjectEdit(); };
        inlineSourceEdit_->onCommit = [this]() { FinishInlineObjectEdit(); };
        inlineSourceEdit_->onBackspaceAtStart = [this]() { return HandleInlineBackspaceAtStart(); };
        inlineSourceEdit_->onInput = [this](wchar_t ch) { HandleInlineInput(ch); };
        inlineSourceEdit_->onNavigate = [this](int dx, int dy) { return NavigateInlineEdit(dx, dy); };

        tableCellEditor_ = std::make_shared<TableCellTextEdit>();
        tableCellEditor_->SetBaseFont(MakeFont(previewFontSize_, false, false, fonts::Role::UI));
        tableCellEditor_->SetWrapMode(ZufyUI::TextEdit::WrapMode::WidgetWidth);
        tableCellEditor_->SetShowLineNumbers(false);
        tableCellEditor_->SetShowNewlines(false);
        tableCellEditor_->SetShowCurrentLine(false);
        tableCellEditor_->SetLineSpacingScale(1.2f);
        tableCellEditor_->SetTabSize(4);
        tableCellEditor_->SetCornerRadius(6.0f);
        tableCellEditor_->SetVisible(false);
        tableCellEditor_->onCommit = [this]() { FinishTableCellEdit(false); };
        tableCellEditor_->onCancel = [this]() { FinishTableCellEdit(true); };
        tableCellEditor_->onNavigate = [this](int dx, int dy) { NavigateTableCell(dx, dy); };
        tableCellEditor_->onTab = [this](bool backward)
        {
            const TableCellEditState state = tableCellEdit_;
            if (!FinishTableCellEdit(false))
            {
                return;
            }
            if (!state.active || state.tableId < 0
                || state.tableId >= static_cast<int>(previewTables_.size()))
            {
                return;
            }
            const PreviewTableGrid& table = previewTables_[static_cast<std::size_t>(state.tableId)];
            const int columns = table.columnCount;
            const int total = table.rowCount * columns;
            if (columns <= 0 || total <= 0
                || static_cast<int>(table.cells.size()) < total)
            {
                return;
            }
            const int current = state.row * columns + state.column;
            for (int step = 1; step < total; ++step)
            {
                const int raw = current + (backward ? -step : step);
                const int index = ((raw % total) + total) % total;
                if (index == current)
                {
                    break;
                }
                const PreviewTableCell& cell = table.cells[static_cast<std::size_t>(index)];
                if (cell.covered)
                {
                    continue;
                }
                StartTableCellEdit(state.tableId, index / columns, index % columns);
                return;
            }
        };
        if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
        {
            preview->SetInlineEditor(inlineSourceEdit_);
            preview->SetCellEditor(tableCellEditor_);
            // 用户滚动（滚轮 / 滚动条拖动）接近已加载内容底部时按需追加后续分块。
            imageViewportTimer_ = window_.CreateTimer(0);
            if (imageViewportTimer_)
            {
                imageViewportTimer_->Tick.connect([this]() {
                    if (!remoteLoader_ || !previewCard_->IsVisible()) return;
                    auto view = std::static_pointer_cast<PreviewTextEdit>(previewEdit_);
                    view->UpdateImageViewport(previewImageCache_,
                        [this](const auto& url) { remoteLoader_->Request(url); });
                });
            }
            preview->onCopyAll = [this]() { CopyMarkdown(false); };
            preview->onUserScroll = [this]() { SchedulePreviewChunk(); };
            preview->onWidthChanged = [this]()
            {
                if (editor_ && previewCard_->IsVisible())
                {
                    previewLayoutPending_ = true;
                    editor_->ArmContentTimer(100);
                }
            };
            preview->onInlineCardPressed = [this]()
            {
                PostMessageW(window_.GetHwnd(), kFocusInlineEditorMessage, 0, 0);
            };
            preview->onLineStartSlash = [this](int line, wchar_t ch)
            {
                if (!wysiwygEnabled_ || tableCellEdit_.active || !ActiveDocument()
                    || ActiveDocument()->language != TextLanguage::MARKDOWN) return;
                if (!inlineEdit_.active)
                {
                    const auto it = previewLineSourceOffsets_.find(line);
                    if (it == previewLineSourceOffsets_.end() || it->second > ActiveDocument()->Text().size()) return;
                    StartInlineLineEdit(it->second, line);
                    if (inlineEdit_.active) inlineSourceEdit_->SetCursorPosition(0);
                }
                if (!inlineEdit_.active || !(inlineEdit_.lineEdit || inlineEdit_.spanEdit)) return;
                window_.FocusElement(inlineSourceEdit_.get());
                inlineSourceEdit_->OnChar(ch);
            };
            preview->onInlineLineEditDismiss = [this]() { FinishInlineObjectEdit(); };
            preview->onToggleCodeFold = [this](int blockId) { TogglePreviewCodeFold(blockId); };
            preview->onDeleteImage = [this](std::size_t start, std::size_t end)
            {
                auto* document = ActiveDocument();
                if (!document || !editor_ || previewBuiltDocumentIndex_ != activeIndex_) return;
                const auto source = previewLazy_ ? previewLazy_->source : parsedSource_;
                const auto current = editor_->TextSnapshot();
                if (!source || !current || (source != current && *source != *current)
                    || start >= end || end > current->size() || current->compare(start, 2, "![") != 0)
                    return;
                const float offset = previewEdit_->GetScrollOffsetY();
                editor_->ReplaceTextRange(start, end, "");
                document->snapshot = editor_->TextSnapshot();
                document->dirty = true;
                BuildPreview(false);
                previewEdit_->SnapScrollOffsetY(offset);
                RefreshTabStrip();
                UpdateWindowTitle();
                UpdateStatus();
            };
            preview->onTableCellClicked = [this](int tableId, int row, int column)
            {
                OnPreviewTableCellClicked(tableId, row, column);
            };
            preview->onTableCellEditCommitRequested = [this]() { FinishTableCellEdit(false); };
        }
        StyleInlineSourceEditor();
        StyleTableCellEditor();
        previewCard_->SetContent(paneContent(previewEdit_, previewCaption_, L"实时预览", 0));
        workspace_->AddChild(previewCard_);

        editorPane_->SetMinWidth(1.0f);
        previewCard_->SetMinWidth(1.0f);

        splitDivider_ = std::make_shared<SplitDivider>();
        auto divider = std::static_pointer_cast<SplitDivider>(splitDivider_);
        divider->SetRatioHandler([this](float x)
        {
            const ZufyUI::Rect rect = workspace_->GetArrangedRect();
            const float workspaceWidth = workspace_->GetWidth() > 0.0f
                ? workspace_->GetWidth() : rect.width;
            const float spacing = workspace_->GetSpacing();
            const float dividerWidth = splitDivider_->GetWidth() > 0.0f
                ? splitDivider_->GetWidth() : 10.0f;
            if (workspaceWidth <= 0.0f)
            {
                return;
            }
            // 可用宽度：去掉两侧 spacing 与分隔条自身宽度
            const float usable = workspaceWidth - spacing * 2.0f - dividerWidth;
            if (usable <= 0.0f)
            {
                return;
            }
            // 目标：分界线中心跟随鼠标（分隔条紧跟编辑区面板，间隔一个 spacing）
            float editorWidth = x - rect.x - spacing - dividerWidth * 0.5f;
            splitRatio_ = x == -1.f ? 0.5f : workspace::PaneWidth(usable, editorWidth / usable) / usable;
            ApplySplitRatio();
            if (previewCard_ && previewCard_->IsVisible())
            {
                // 比例变化会改变预览控件宽度：下一轮按新宽度重算留白，再重建保证折行正确
                previewLayoutPending_ = true;
                previewNeedsRefresh_ = true;
                if (editor_)
                {
                    editor_->ArmContentTimer(120);
                }
            }
        });
        workspace_->InsertChild(1, splitDivider_);
        splitDivider_->SetVisible(false);
        ApplySplitRatio();

        // 工作区与大纲侧边栏并排：侧边栏与编辑卡片同高，宽度随窗口响应式调整。
        workspaceRow_ = std::make_shared<ZufyUI::RowBox>();
        workspaceRow_->SetSpacing(8.0f);
        workspaceRow_->SetFillWidth(true);
        workspaceRow_->SetFillHeight(true);
        workspaceRow_->SetHorizontalStretchWeight(1.0f);
        workspaceRow_->SetVerticalStretchWeight(1.0f);
        workspaceRow_->SetMargin(ZufyUI::Thickness(12, 0, 12, 0));
        workspace_->SetMargin(ZufyUI::Thickness(0, 0, 0, 0));

        auto sidebar = std::make_shared<OutlineSidebar>();
        outlineSidebar_ = sidebar;
        sidebar->SetWidth(200.0f);
        sidebar->SetFillHeight(true);
        sidebar->SetCornerRadius(8.0f);
        sidebar->SetShadow(false);
        sidebar->SetPadding(10.0f);
        sidebar->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        sidebar->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        sidebar->onWidthChanged = [this]() { ApplySplitRatio(); };
        sidebar->onFrame = [this]() { UpdateSidebarHighlight(); };

        // 侧边栏功能按钮组：大纲 / 函数列表（复用同一展示区域，默认隐藏）。
        sidebarTabOutline_ = std::make_shared<OutlineToggleButton>(
            0.0f, 28.0f, true, L"大纲", 12.5f);
        sidebarTabOutline_->SetFillWidth(true);
        sidebarTabOutline_->SetHorizontalStretchWeight(1.0f);
        sidebarTabOutline_->Connect(sidebarTabOutline_->Clicked, [this]()
        {
            SetSidebarPanel(SidebarPanel::OUTLINE);
        });
        sidebarTabFunctions_ = std::make_shared<OutlineToggleButton>(
            0.0f, 28.0f, false, L"函数列表", 12.5f);
        sidebarTabFunctions_->SetFillWidth(true);
        sidebarTabFunctions_->SetHorizontalStretchWeight(1.0f);
        sidebarTabFunctions_->Connect(sidebarTabFunctions_->Clicked, [this]()
        {
            SetSidebarPanel(SidebarPanel::FUNCTIONS);
        });

        outlineCloseButton_ = std::make_shared<ZufyUI::Button>(L"×");
        outlineCloseButton_->SetAutoSizeToText(false);
        outlineCloseButton_->SetWidth(24.0f);
        outlineCloseButton_->SetHeight(22.0f);
        outlineCloseButton_->SetCornerRadius(6.0f);
        outlineCloseButton_->SetPadding(0.0f);
        outlineCloseButton_->SetFont(MakeFont(14.0f, false, false, fonts::Role::UI));
        ApplyHoverTiming(outlineCloseButton_);
        outlineCloseButton_->Connect(outlineCloseButton_->Clicked, [this]()
        {
            SetSidebarVisible(false);
        });

        auto sidebarHeader = std::make_shared<ZufyUI::RowBox>();
        sidebarHeader->SetSpacing(4.0f);
        sidebarHeader->SetHeight(28.0f);
        sidebarHeader->SetFillWidth(true);
        sidebarHeader->AddChild(sidebarTabOutline_);
        sidebarHeader->AddChild(sidebarTabFunctions_);
        sidebarHeader->AddChild(outlineCloseButton_);

        // 展开/收起按钮：自绘悬浮反馈（强调色底纹、描边、轻微缩放），响应延迟 40ms。
        outlineCollapseAllButton_ = std::make_shared<OutlineToggleButton>(
            44.0f, 22.0f, false, L"收起", 11.0f);
        outlineCollapseAllButton_->Connect(outlineCollapseAllButton_->Clicked, [this]()
        {
            bool anyExpanded = false;
            for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
            {
                if (outlineChildCount_.size() > i && outlineChildCount_[i] > 0
                    && !IsOutlineCollapsed(static_cast<int>(i)))
                {
                    anyExpanded = true;
                    break;
                }
            }
            SetAllOutlineCollapsed(anyExpanded);
        });

        auto outlineTools = std::make_shared<ZufyUI::RowBox>();
        outlineTools->SetSpacing(4.0f);
        outlineTools->SetHeight(22.0f);
        outlineCount_ = std::make_shared<ZufyUI::Label>(L"");
        outlineCount_->SetFont(MakeFont(11.0f));
        outlineCount_->SetMargin(ZufyUI::Thickness(5, 0, 0, 0));
        outlineCount_->SetAlignment(ZufyUI::Label::HAlign::Left, ZufyUI::Label::VAlign::Center);
        outlineTools->AddChild(outlineCount_);
        auto toolsStretch = std::make_shared<ZufyUI::Label>(L"");
        toolsStretch->SetHeight(1.0f);
        toolsStretch->SetFillWidth(true);
        toolsStretch->SetHorizontalStretchWeight(1.0f);
        outlineTools->AddChild(toolsStretch);
        outlineTools->AddChild(outlineCollapseAllButton_);

        outlineList_ = std::make_shared<ZufyUI::ColumnBox>();
        outlineList_->SetSpacing(2.0f);

        outlinePanel_ = std::make_shared<ZufyUI::ColumnBox>();
        outlinePanel_->SetSpacing(4.0f);
        outlinePanel_->SetFillWidth(true);
        outlinePanel_->AddChild(outlineTools);
        outlinePanel_->AddChild(outlineList_);

        functionList_ = std::make_shared<ZufyUI::ColumnBox>();
        functionList_->SetSpacing(2.0f);
        functionPanel_ = std::make_shared<ZufyUI::ColumnBox>();
        functionPanel_->SetSpacing(4.0f);
        functionPanel_->SetFillWidth(true);
        functionPanel_->AddChild(functionList_);

        // 大纲与函数列表共享同一滚动展示区域，由宿主切换可见面板并带滑入过渡。
        sidebarPanelHost_ = std::make_shared<SidebarPanelHost>();
        sidebarPanelHost_->AddPanel(outlinePanel_);
        sidebarPanelHost_->AddPanel(functionPanel_);

        outlineScroll_ = std::make_shared<ZufyUI::ScrollViewer>();
        outlineScroll_->SetContent(sidebarPanelHost_);
        outlineScroll_->SetVerticalScrollEnabled(true);
        outlineScroll_->SetHorizontalScrollEnabled(false);
        outlineScroll_->SetHorizontalScrollBarVisibility(
            ZufyUI::ScrollViewer::ScrollBarVisibility::Hidden);
        outlineScroll_->SetScrollBarWidth(6.0f);
        outlineScroll_->SetFillHeight(true);
        outlineScroll_->SetVerticalStretchWeight(1.0f);

        auto sidebarColumn = std::make_shared<ZufyUI::ColumnBox>();
        sidebarColumn->SetSpacing(6.0f);
        sidebarColumn->SetFillHeight(true);
        sidebarColumn->SetFillWidth(true);
        sidebarColumn->AddChild(sidebarHeader);
        sidebarColumn->AddChild(outlineScroll_);
        sidebar->SetContent(sidebarColumn);

        // 左侧历史文件侧边栏：默认完全隐藏，通过顶部开关 / 状态栏按钮 / 快捷键展开。
        auto recentSidebar = std::make_shared<OutlineSidebar>();
        recentSidebar_ = recentSidebar;
        recentSidebar->SetWidth(0.0f);
        recentSidebar->SetVisible(false);
        recentSidebar->SetFillHeight(true);
        recentSidebar->SetCornerRadius(8.0f);
        recentSidebar->SetShadow(false);
        recentSidebar->SetPadding(10.0f);
        recentSidebar->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        recentSidebar->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        recentSidebar->onWidthChanged = [this]() { ApplySplitRatio(); };
        recentSidebar->onAnimationFinished = [this]()
        {
            // 展开动画结束再显示内容，避免卡片很窄时标题与列表溢出边界。
            if (recentExpandedColumn_)
            {
                recentExpandedColumn_->SetVisible(recentSidebarExpanded_);
            }
        };

        recentTitleLabel_ = std::make_shared<ZufyUI::Label>(L"最近文件");
        recentTitleLabel_->SetFont(MakeFont(13.5f, true, false, fonts::Role::UI));
        recentTitleLabel_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        recentTitleLabel_->SetFillWidth(true);
        recentTitleLabel_->SetHorizontalStretchWeight(1.0f);
        recentTitleLabel_->SetHeight(24.0f);
        recentTitleLabel_->SetAlignment(ZufyUI::Label::HAlign::Left, ZufyUI::Label::VAlign::Center);

        recentCollapseButton_ = std::make_shared<ZufyUI::Button>(L"\u00AB");
        recentCollapseButton_->SetAutoSizeToText(false);
        recentCollapseButton_->SetWidth(24.0f);
        recentCollapseButton_->SetHeight(22.0f);
        recentCollapseButton_->SetCornerRadius(6.0f);
        recentCollapseButton_->SetPadding(0.0f);
        recentCollapseButton_->SetFont(MakeFont(14.0f, false, false, fonts::Role::UI));
        recentCollapseButton_->SetToolTip(L"收起最近文件");
        ApplyHoverTiming(recentCollapseButton_);
        recentCollapseButton_->Connect(recentCollapseButton_->Clicked, [this]()
        {
            SetRecentSidebarExpanded(false);
        });

        auto recentHeader = std::make_shared<ZufyUI::RowBox>();
        recentHeader->SetSpacing(4.0f);
        recentHeader->SetHeight(24.0f);
        recentHeader->AddChild(recentTitleLabel_);
        recentHeader->AddChild(recentCollapseButton_);

        recentList_ = std::make_shared<ZufyUI::ColumnBox>();
        recentList_->SetSpacing(2.0f);

        recentScroll_ = std::make_shared<ZufyUI::ScrollViewer>();
        recentScroll_->SetContent(recentList_);
        recentScroll_->SetVerticalScrollEnabled(true);
        recentScroll_->SetHorizontalScrollEnabled(false);
        recentScroll_->SetHorizontalScrollBarVisibility(
            ZufyUI::ScrollViewer::ScrollBarVisibility::Hidden);
        recentScroll_->SetScrollBarWidth(6.0f);
        recentScroll_->SetFillHeight(true);
        recentScroll_->SetVerticalStretchWeight(1.0f);

        recentExpandedColumn_ = std::make_shared<ZufyUI::ColumnBox>();
        recentExpandedColumn_->SetSpacing(6.0f);
        recentExpandedColumn_->SetFillHeight(true);
        recentExpandedColumn_->AddChild(recentHeader);
        recentExpandedColumn_->AddChild(recentScroll_);
        recentExpandedColumn_->SetVisible(false);
        recentSidebar->SetContent(recentExpandedColumn_);

        workspaceRow_->AddChild(recentSidebar_);
        workspaceRow_->AddChild(workspace_);
        workspaceRow_->AddChild(outlineSidebar_);
        root_->AddChild(workspaceRow_);

        UpdateSidebarTabs();
        if (sidebarPanelHost_)
        {
            sidebarPanelHost_->SwitchTo(static_cast<int>(sidebarState_.ActivePanel()), false);
        }
        SetSidebarVisible(sidebarState_.IsVisible(), false);
        RebuildRecentFileRows();
        SetRecentSidebarExpanded(false, false);
        StyleSidebarButtons();
        ApplyScrollBarPalette();
        ApplySplitRatio();
    }

    void App::SyncOutlineWorkspaceWidth()
    {
        if (!workspace_ || !outlineSidebar_)
        {
            return;
        }
        // 右侧大纲栏宽度由自身目标值决定，并与左侧边栏的显隐 / 动画状态完全独立。
        const bool rightVisible = outlineSidebar_->IsVisible();
        const bool leftVisible = recentSidebar_ && recentSidebar_->IsVisible();
        float rowWidth = workspaceRow_ ? workspaceRow_->GetArrangedRect().width : 0.0f;
        if (rowWidth <= 1.0f && root_)
        {
            // 首帧布局前：用根布局宽度估算，保证工作区显式宽度一开始就正确。
            const ZufyUI::Thickness rowMargin = workspaceRow_
                ? workspaceRow_->GetMargin() : ZufyUI::Thickness(12, 0, 12, 0);
            rowWidth = root_->GetArrangedRect().width - rowMargin.left - rowMargin.right;
        }
        if (rowWidth <= 1.0f)
        {
            return;
        }
        if (rightVisible && !static_cast<OutlineSidebar*>(outlineSidebar_.get())->IsAnimating())
        {
            const float target = OutlineSidebarTargetWidth();
            if (std::abs(outlineSidebar_->GetWidth() - target) > 0.5f)
            {
                outlineSidebar_->SetWidth(target);
            }
        }
        const float spacing = workspaceRow_ ? workspaceRow_->GetSpacing() : 8.0f;
        if (compactTools_ != (rowWidth < 1110))
        {
            compactTools_ = rowWidth < 1110;
            UpdateToolbarVisibility();
        }
        if (leftVisible && !static_cast<OutlineSidebar*>(recentSidebar_.get())->IsAnimating())
        {
            const float target = std::clamp(rowWidth * 0.18f, 140.f, kRecentSidebarExpandedWidth);
            if (std::abs(recentSidebar_->GetWidth() - target) > 0.5f) recentSidebar_->SetWidth(target);
        }
        const float leftWidth = leftVisible ? recentSidebar_->GetWidth() : 0.0f;
        const float rightWidth = rightVisible ? outlineSidebar_->GetWidth() : 0.0f;
        // 间距必须与 Row 布局一致：按子元素 IsVisible() 计数（而不是按宽度阈值过滤）。
        // 左侧边栏动画经过 0 宽度帧时仍参与布局与间距，否则工作区宽度会与 Row 计算错位，
        // 导致右侧大纲栏被推挤偏移、按钮命中区域与显示位置不一致。
        const float spacingTotal = spacing * ((leftVisible ? 1.0f : 0.0f) + (rightVisible ? 1.0f : 0.0f));
        const float wsWidth = std::max(280.0f,
            rowWidth - spacingTotal - leftWidth - rightWidth);
        if (std::abs(workspace_->GetWidth() - wsWidth) > 0.5f)
        {
            workspace_->SetWidth(wsWidth);
        }
    }

    void App::ApplySplitRatio()
    {
        if (!editorPane_ || !previewCard_ || !workspace_)
        {
            return;
        }
        SyncOutlineWorkspaceWidth();
        // 只有分屏才使用显式宽度；单栏/仅预览由权重布局占满，避免残留比例把内容压窄。
        if (!splitDivider_ || !splitDivider_->IsVisible())
        {
            return;
        }
        const ZufyUI::Rect rect = workspace_->GetArrangedRect();
        const float workspaceWidth = workspace_->GetWidth() > 0.0f
            ? workspace_->GetWidth() : rect.width;
        const float spacing = workspace_->GetSpacing();
        const float dividerWidth = splitDivider_->GetWidth() > 0.0f
            ? splitDivider_->GetWidth() : 10.0f;
        const float ratio = std::max(0.05f, std::min(0.95f, splitRatio_));
        if (workspaceWidth > spacing * 2.0f + dividerWidth)
        {
            // 分屏下使用显式宽度：RowBox 的权重只分配 leftover（扣除各面板内容期望宽度
            // 后的剩余空间），按权重换算比例会让分界线偏离鼠标且存在死区；
            // 显式宽度让 splitRatio_ 成为唯一事实来源，窗口缩放后由定时器重新应用。
            const float usable = workspaceWidth - spacing * 2.0f - dividerWidth;
            const float editorWidth = workspace::PaneWidth(usable, ratio);
            editorPane_->SetWidth(editorWidth);
            previewCard_->SetWidth(std::max(1.0f, usable - editorWidth));
        }
        else
        {
            // 布局尚未完成（首次进入/启动）：先按权重占位，布局完成后由定时器重新应用
            editorPane_->SetHorizontalStretchWeight(ratio);
            previewCard_->SetHorizontalStretchWeight(1.0f - ratio);
        }
        workspace_->InvalidateLayout();
    }

    void App::UpdatePreviewMargins()
    {
        if (!previewCard_ || !previewEdit_)
        {
            return;
        }
        const ZufyUI::Rect rect = previewCard_->GetArrangedRect();
        if (rect.width <= 0.0f)
        {
            // 布局尚未完成：保持现有留白，下一轮定时器再按实际宽度计算
            return;
        }
        const bool splitMode = splitDivider_ && splitDivider_->IsVisible();
        // 仅预览模式收窄卡片内边距，把空间让给中间展示区；分屏保持原内边距
        const float cardPadding = splitMode ? 18.0f : 14.0f;
        if (std::abs(previewCardPadding_ - cardPadding) > 0.5f)
        {
            previewCard_->SetPadding(cardPadding);
            previewCardPadding_ = cardPadding;
        }
        const float innerWidth = std::max(1.0f, rect.width - cardPadding * 2.0f);

        // 阅读列只由可用空间决定，重命名或移动标签不会改变换行。
        const float side = readingWidth_ == 0 ? workspace::ReadingInset(innerWidth, splitMode)
            : readingWidth_ < 0 ? 0.f : std::max(0.f, (innerWidth - readingWidth_) * 0.5f);

        const ZufyUI::Thickness margin = previewEdit_->GetMargin();
        if (std::abs(margin.left - side) > 0.5f || std::abs(margin.right - side) > 0.5f)
        {
            previewEdit_->SetMargin(ZufyUI::Thickness(side, 0.0f, side, 0.0f));
        }
    }

    bool App::IsSplitScrollSyncActive() const
    {
        const TextDocument* document = ActiveDocument();
        return document != nullptr
            && document->language == TextLanguage::MARKDOWN
            && document->viewMode == 1
            && editorPane_ && editorPane_->IsVisible()
            && previewCard_ && previewCard_->IsVisible()
            && splitDivider_ && splitDivider_->IsVisible();
    }

    bool App::IsPointInPane(const std::shared_ptr<ZufyUI::UIElement>& pane,
        POINT screenPoint) const
    {
        if (!pane || !pane->IsVisible() || window_.GetHwnd() == nullptr)
        {
            return false;
        }
        POINT client = screenPoint;
        if (!ScreenToClient(window_.GetHwnd(), &client))
        {
            return false;
        }
        const float x = window_.ScreenPxToDipX(client.x);
        const float y = window_.ScreenPxToDipY(client.y);
        const ZufyUI::Rect rect = pane->GetArrangedRect();
        return x >= rect.x && x <= rect.x + rect.width
            && y >= rect.y && y <= rect.y + rect.height;
    }

    void App::ApplySplitScrollRatio(float ratio, bool animatePreview)
    {
        const float clamped = scrollSync::clampRatio(ratio);
        if (editor_)
        {
            const float maxTopLine = static_cast<float>(editor_->GetMaxTopVisibleLine());
            editor_->SetTopVisibleLine(static_cast<int>(
                std::lround(scrollSync::offsetFromRatio(clamped, maxTopLine))));
        }
        if (previewEdit_)
        {
            float target = scrollSync::offsetFromRatio(clamped, previewEdit_->GetMaxScrollOffsetY());
            if (editor_ && clamped > 0 && clamped < 1 && splitAnchors_.size() > 1 && !previewLazy_)
            {
                const float top = clamped * editor_->GetMaxTopVisibleLine();
                const auto display = [this](const auto& anchor) {
                    return editor_->DisplayLine(editor_->LineAtOffset(anchor.first));
                };
                auto after = std::upper_bound(splitAnchors_.begin(), splitAnchors_.end(), top,
                    [&](float y, const auto& anchor) { return y < display(anchor); });
                const float end = previewEdit_->GetMaxScrollOffsetY();
                const float first = after == splitAnchors_.begin() ? 0.f : float(display(*std::prev(after)));
                const float last = after == splitAnchors_.end() ? float(editor_->GetMaxTopVisibleLine())
                    : std::min(float(editor_->GetMaxTopVisibleLine()), float(display(*after)));
                const float y0 = after == splitAnchors_.begin() ? 0.f :
                    previewEdit_->GetLineTopOffsetY(std::prev(after)->second);
                const float y1 = last >= editor_->GetMaxTopVisibleLine() ? end :
                    previewEdit_->GetLineTopOffsetY(after->second);
                if (last > first) target = std::clamp(y0 + (y1 - y0) * (top - first) / (last - first), 0.f, end);
            }
            if (animatePreview)
            {
                previewEdit_->AnimateScrollOffsetY(target);
            }
            else
            {
                previewEdit_->SnapScrollOffsetY(target);
            }
        }

        // 记录共享进度与目标位置：小增量可继续累积，外部滚动可被识别。
        splitScrollRatio_ = clamped;
        splitScrollRatioValid_ = editor_ && previewEdit_;
        splitSyncEditorTopLine_ = editor_ ? editor_->GetTopVisibleLine() : 0;
        splitSyncPreviewOffset_ = previewEdit_ ? previewEdit_->GetTargetScrollOffsetY() : 0.0f;
        // 分屏滚动到已加载内容底部附近时，按需追加后续分块。
        SchedulePreviewChunk();
    }

    void App::ResetSplitScrollSync()
    {
        splitScrollRatioValid_ = false;
    }

    void App::SyncPreviewToEditor()
    {
        if (!IsSplitScrollSyncActive() || !editor_)
        {
            return;
        }
        ApplySplitScrollRatio(scrollSync::ratioFromOffset(
            static_cast<float>(editor_->GetTopVisibleLine()),
            static_cast<float>(editor_->GetMaxTopVisibleLine())));
    }

    App::PreviewScrollAnchor App::CapturePreviewScrollAnchor()
    {
        PreviewScrollAnchor anchor;
        if (!previewEdit_ || previewPlainLines_.empty())
        {
            return anchor;
        }
        anchor.valid = true;
        const float offset = previewEdit_->GetScrollOffsetY();
        const float maxScroll = previewEdit_->GetMaxScrollOffsetY();
        anchor.ratio = maxScroll > 0.0f ? std::clamp(offset / maxScroll, 0.0f, 1.0f) : 0.0f;
        const int top = previewEdit_->GetTopVisibleLineIndex();
        anchor.topLine = top;
        if (top >= 0 && top < static_cast<int>(previewPlainLines_.size()))
        {
            // 顶行为空白 / 公式占位行时寻找邻近可见文本行作为锚点：
            // 占位空格在文档中大量重复，直接作为锚点会匹配到顶部附近导致跳回顶部。
            const int anchorLine = scrollSync::findAnchorLine(previewPlainLines_, top);
            if (anchorLine >= 0)
            {
                anchor.topLine = anchorLine;
                anchor.topText = previewPlainLines_[static_cast<std::size_t>(anchorLine)];
                anchor.offsetInLine = offset - previewEdit_->GetLineTopOffsetY(anchorLine);
            }
            else
            {
                anchor.topLine = top;
                anchor.offsetInLine = 0.0f;
            }
        }
        return anchor;
    }

    void App::RestorePreviewScrollAnchor(const PreviewScrollAnchor& anchor, float fallbackOffset)
    {
        if (!previewEdit_)
        {
            return;
        }
        // 先触发一次度量，确保新内容的最大滚动范围与行位置已经就绪。
        previewEdit_->GetLineTopOffsetY(0);
        const float maxScroll = previewEdit_->GetMaxScrollOffsetY();
        float target = fallbackOffset;
        if (anchor.valid)
        {
            const int match = scrollSync::findNearestAnchorMatch(
                previewPlainLines_, anchor.topLine, anchor.topText, 32);
            target = match >= 0
                ? previewEdit_->GetLineTopOffsetY(match) + anchor.offsetInLine
                : anchor.ratio * maxScroll;
        }
        previewEdit_->SnapScrollOffsetY(std::clamp(target, 0.0f, maxScroll));
    }

    static float SplitWheelBase(float ratio, float notches, const ZufyUI::TextEdit& preview, bool anchored)
    {
        // 反向时从可见位置起算，避免两侧继续追赶尚未到达的预览目标。
        const float offset = preview.GetScrollOffsetY();
        const float range = preview.GetMaxScrollOffsetY();
        if (!anchored && range > 0.0f && (preview.GetTargetScrollOffsetY() - offset) * notches > 0.0f)
        {
            return scrollSync::ratioFromOffset(offset, range);
        }
        return ratio;
    }

    bool App::HandleSplitWheel(int wheelDelta, POINT screenPoint)
    {
        if (HandlePreviewZoomWheel(wheelDelta, screenPoint))
        {
            return true;
        }
        if (!IsSplitScrollSyncActive() || wheelDelta == 0 || !editor_ || !previewEdit_)
        {
            return false;
        }
        // Shift+滚轮保留横向滚动语义，不参与纵向同步。
        if ((GetKeyState(VK_SHIFT) & 0x8000) != 0)
        {
            return false;
        }

        const bool overPreview = IsPointInPane(previewCard_, screenPoint);
        const bool overEditor = IsPointInPane(editorPane_, screenPoint);
        if (!overPreview && !overEditor)
        {
            return false;
        }

        // 以编辑区行范围作为共享刻度：换行宽度或预览高度变化时仍保持同一进度。
        const int maxTopLine = editor_->GetMaxTopVisibleLine();
        const int stepLines = editor_->GetWheelStepLines();
        if (maxTopLine <= 0 || stepLines <= 0)
        {
            // 编辑区无法滚动（或系统禁用滚轮）时，分屏两侧都保持当前位置。
            return true;
        }

        const float notches = static_cast<float>(wheelDelta)
            / static_cast<float>(WHEEL_DELTA);
        const float previewOffset = previewEdit_->GetTargetScrollOffsetY();
        const float actual = overPreview
            ? scrollSync::ratioFromOffset(previewOffset,
                previewEdit_->GetMaxScrollOffsetY())
            : scrollSync::ratioFromOffset(
                static_cast<float>(editor_->GetTopVisibleLine()),
                static_cast<float>(maxTopLine));
        // 位置与上次同步结果一致时沿用共享进度，使小于一格的滚轮增量可以累积；
        // 用户拖动滚动条/键盘滚动造成偏差时重新从实际位置起算。
        const bool sourceUnchanged = splitScrollRatioValid_ && (overPreview
            ? std::fabs(previewOffset - splitSyncPreviewOffset_) <= 1.0f
            : editor_->GetTopVisibleLine() == splitSyncEditorTopLine_);
        ApplySplitScrollRatio(scrollSync::advanceRatio(
            sourceUnchanged ? SplitWheelBase(splitScrollRatio_, notches, *previewEdit_, !previewLazy_ && splitAnchors_.size() > 1) : actual, notches,
            static_cast<float>(stepLines), static_cast<float>(maxTopLine)), true);
        return true;
    }

    bool App::IsPreviewZoomModifierDown()
    {
        // 以系统全局键态为准同步标志：编辑器子窗口或其它窗口持有焦点时，
        // 主窗口可能收不到 WM_KEYUP，单靠消息标志会残留按下状态。
        const bool systemDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0
            || (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        previewCtrlKeyDown_ = systemDown;
        return previewCtrlKeyDown_;
    }

    bool App::HandlePreviewZoomWheel(int wheelDelta, POINT screenPoint)
    {
        if (wheelDelta == 0 || !previewCard_ || !previewEdit_ || !previewCard_->IsVisible())
        {
            return false;
        }
        const TextDocument* document = ActiveDocument();
        if (document == nullptr || document->language != TextLanguage::MARKDOWN)
        {
            return false;
        }
        if (!IsPreviewZoomModifierDown())
        {
            // 松开 Ctrl 后重置零头，避免下次缩放携带上一次的残余增量。
            previewZoomWheelRemainder_ = 0.0f;
            return false;
        }
        if (!IsPointInPane(previewCard_, screenPoint))
        {
            return false;
        }
        previewZoomWheelRemainder_ += static_cast<float>(wheelDelta);
        const int steps = static_cast<int>(previewZoomWheelRemainder_
            / static_cast<float>(WHEEL_DELTA));
        if (steps != 0)
        {
            previewZoomWheelRemainder_ -= static_cast<float>(steps * WHEEL_DELTA);
            ApplyPreviewZoomSteps(steps);
        }
        return true;   // Ctrl+滚轮已被缩放消费，不再滚动页面或触发其它快捷键行为
    }

    void App::ApplyPreviewZoomSteps(int steps)
    {
        if (steps == 0)
        {
            return;
        }
        // 滚轮向上（正增量）放大字号，向下（负增量）缩小字号，限制在 12–32px。
        const float target = std::clamp(previewFontSize_
            + static_cast<float>(steps) * kPreviewFontSizeStep,
            kPreviewFontSizeMin, kPreviewFontSizeMax);
        if (std::fabs(target - previewFontSize_) <= 0.01f)
        {
            previewZoomWheelRemainder_ = 0.0f;
            return;
        }
        if (tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }
        previewFontSize_ = target;
        UpdateToolbarVisibility();
        ShowStatusFeedback(L"预览缩放 " + std::to_wstring(std::lround(target * 100 / kPreviewFontSizeDefault)) + L"%", false);
        // 立即按新字号重建预览；BuildPreview 内部记录并恢复阅读位置，无需刷新页面。
        BuildPreview(false);
    }

    bool App::HandleGlobalWheel(float deltaY)
    {
        if (deltaY == 0.0f || (GetKeyState(VK_SHIFT) & 0x8000) != 0)
        {
            return false;
        }
        if (IsSplitScrollSyncActive())
        {
            const int maxTopLine = editor_->GetMaxTopVisibleLine();
            const int stepLines = editor_->GetWheelStepLines();
            if (maxTopLine <= 0 || stepLines <= 0)
            {
                return true;
            }
            const float actual = splitScrollRatioValid_
                ? splitScrollRatio_
                : scrollSync::ratioFromOffset(previewEdit_->GetTargetScrollOffsetY(),
                    previewEdit_->GetMaxScrollOffsetY());
            ApplySplitScrollRatio(scrollSync::advanceRatio(
                SplitWheelBase(actual, deltaY, *previewEdit_, !previewLazy_ && splitAnchors_.size() > 1), deltaY,
                static_cast<float>(stepLines), static_cast<float>(maxTopLine)), true);
            return true;
        }
        if (previewCard_ && previewCard_->IsVisible() && previewEdit_)
        {
            return previewEdit_->OnMouseWheelAt(0.0f, 0.0f, 0.0f, deltaY);
        }
        return false;
    }

    void App::CopyMarkdown(bool source)
    {
        if (!ActiveDocument() || !editor_) return;
        if (inlineEdit_.active) FinishInlineObjectEdit();
        if (tableCellEdit_.active) FinishTableCellEdit(false);
        if (source)
        {
            const bool ok = CopyTextToClipboard(text::utf8ToWide(*editor_->TextSnapshot()));
            ShowStatusFeedback(ok ? L"已复制源码" : L"无法访问剪贴板", !ok);
            return;
        }
        const auto snapshot = editor_->TextSnapshot();
        MarkdownRenderOptions options;
        options.preserveLineBreaks = wysiwygEnabled_;
        const bool ok = CopyTextToClipboard(markdownPlainText(*snapshot, options, kPreviewLazyChunkBytes));
        if (ok)
        {
            if (auto preview = std::dynamic_pointer_cast<PreviewTextEdit>(previewEdit_))
                preview->ShowCopyFeedback();
        }
        ShowStatusFeedback(ok ? L"已复制预览全文" : L"未复制，请检查内容或剪贴板", !ok);
    }

    void App::ShowReadingMenu()
    {
        if (!ActiveDocument()) return;
        toolsPopup_ = std::make_shared<ZufyUI::Menu>();
        auto& menu = *toolsPopup_;
        auto density = [this](float scale)
        {
            previewEdit_->SetLineSpacingScale(scale);
            BuildPreview(true);
        };
        menu.AddItem(L"紧凑行距", [density]() { density(1.15f); });
        menu.AddItem(L"标准行距", [density]() { density(1.35f); });
        menu.AddItem(L"宽松行距", [density]() { density(1.6f); });
        auto width = [this](float value)
        {
            readingWidth_ = value;
            UpdatePreviewMargins();
            previewLayoutPending_ = true;
            editor_->ArmContentTimer(1);
        };
        menu.AddSeparator();
        menu.AddItem(L"自动宽度", [width]() { width(0); });
        menu.AddItem(L"窄版 680", [width]() { width(680); });
        menu.AddItem(L"宽版 860", [width]() { width(860); });
        menu.AddItem(L"通栏", [width]() { width(-1); });
        menu.AddItem(L"恢复 100%    Ctrl+0", [this]() {
            ApplyPreviewZoomSteps(static_cast<int>(kPreviewFontSizeDefault - previewFontSize_));
        });
        menu.AddSeparator();
        menu.AddItem(L"复制预览全文（纯文本）", [this]() { CopyMarkdown(false); });
        menu.AddItem(L"复制源码", [this]() { CopyMarkdown(true); });
        menu.AddItem(L"重试失败图片", [this]() { if (remoteLoader_) remoteLoader_->RetryFailures(); BuildPreview(true); });
        menu.AddItem(L"回到顶部", [this]() {
            if (IsSplitScrollSyncActive()) ApplySplitScrollRatio(0);
            else previewEdit_->SnapScrollOffsetY(0);
        });
        menu.ShowAtCursor();
    }

    void App::ResizeBottomPanel(float height, bool persist)
    {
        const float available = root_->GetArrangedRect().height;
        bottomHeight_ = std::clamp(height, 120.f, available > 1 ?
            std::clamp(available * 0.45f, 120.f, 400.f) : 400.f);
        if (problemsCard_) problemsCard_->SetHeight(bottomHeight_);
        if (searchResultsCard_) searchResultsCard_->SetHeight(bottomHeight_);
        if (persist)
        {
            const DWORD value = static_cast<DWORD>(bottomHeight_);
            RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\EasyPad", L"PanelHeight",
                REG_DWORD, &value, sizeof(value));
        }
    }

    void App::BuildProblemsPanel()
    {
        DWORD value = 0, size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\EasyPad", L"PanelHeight",
            RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            ResizeBottomPanel(static_cast<float>(value), false);
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();

        problemsCard_ = std::make_shared<ZufyUI::Card>();
        problemsCard_->SetHeight(bottomHeight_);
        problemsCard_->SetMargin(ZufyUI::Thickness(12, 0, 12, 8));
        problemsCard_->SetPadding(8.0f);
        problemsCard_->SetCornerRadius(8.0f);
        problemsCard_->SetShadow(false);
        problemsCard_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::SurfaceRaised));
        problemsCard_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        problemsCard_->SetVisible(false);

        auto column = std::make_shared<ZufyUI::ColumnBox>();
        column->SetSpacing(4.0f);
        column->AddChild(std::make_shared<PanelGrip>([this](float delta, bool persist) {
            ResizeBottomPanel(bottomHeight_ + delta, persist);
        }));

        auto headerRow = std::make_shared<ZufyUI::RowBox>();
        headerRow->SetHeight(26.0f);
        headerRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        problemsTitle_ = std::make_shared<ZufyUI::Label>(L"问题 (0)");
        problemsTitle_->SetFont(MakeFont(12.0f, true));
        problemsTitle_->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        problemsTitle_->SetFillWidth(true);
        headerRow->AddChild(problemsTitle_);
        auto results = std::make_shared<ZufyUI::Button>(L"查找结果");
        results->SetHeight(24);
        results->Connect(results->Clicked, [this]() {
            if (globalSearchQuery_.empty()) ShowFind();
            else { SetSearchResultsVisible(true); RefreshGlobalSearchResults(); }
        });
        headerRow->AddChild(results);
        auto closeButton = std::make_shared<ZufyUI::Button>(L"\u00D7");
        closeButton->SetWidth(26.0f);
        closeButton->SetHeight(24.0f);
        closeButton->SetPadding(0.0f);
        closeButton->SetCornerRadius(5.0f);
        closeButton->SetFont(MakeFont(12.0f));
        closeButton->SetToolTip(L"关闭问题面板");
        closeButton->Connect(closeButton->Clicked, [this]() { SetProblemsVisible(false); });
        headerRow->AddChild(closeButton);
        column->AddChild(headerRow);

        problemsList_ = std::make_shared<ZufyUI::ListView>();
        problemsList_->SetFillWidth(true);
        problemsList_->SetFillHeight(true);
        problemsList_->SetVerticalStretchWeight(1.0f);
        problemsList_->SetItemHeight(26.0f);
        problemsList_->SetSelectionMode(ZufyUI::ListView::SelectionMode::Single);
        problemsList_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        problemsList_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        problemsList_->Connect(problemsList_->ItemClicked, [this](int index) { OnProblemClicked(index); });
        column->AddChild(problemsList_);

        problemsCard_->SetContent(column);
        root_->AddChild(problemsCard_);
    }

    void App::BuildSearchResultsPanel()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();

        searchResultsCard_ = std::make_shared<ZufyUI::Card>();
        searchResultsCard_->SetHeight(bottomHeight_);
        searchResultsCard_->SetMargin(ZufyUI::Thickness(12, 0, 12, 8));
        searchResultsCard_->SetPadding(8.0f);
        searchResultsCard_->SetCornerRadius(8.0f);
        searchResultsCard_->SetShadow(false);
        searchResultsCard_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::SurfaceRaised));
        searchResultsCard_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        searchResultsCard_->SetVisible(false);

        auto column = std::make_shared<ZufyUI::ColumnBox>();
        column->SetSpacing(4.0f);
        column->AddChild(std::make_shared<PanelGrip>([this](float delta, bool persist) {
            ResizeBottomPanel(bottomHeight_ + delta, persist);
        }));

        auto headerRow = std::make_shared<ZufyUI::RowBox>();
        headerRow->SetHeight(26.0f);
        headerRow->SetSpacing(12.0f);
        headerRow->SetCrossAlign(ZufyUI::LayoutAlignment::Center);
        auto title = std::make_shared<ZufyUI::Label>(L"查找结果");
        title->SetFont(MakeFont(12.0f, true));
        title->SetTextColor(theme.Get(ZufyUI::ThemeRole::Text));
        headerRow->AddChild(title);
        searchResultsStats_ = std::make_shared<ZufyUI::Label>(
            L"已查找文件：0 个，匹配到关键字：0 处");
        searchResultsStats_->SetFont(MakeFont(11.5f));
        searchResultsStats_->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
        searchResultsStats_->SetFillWidth(true);
        headerRow->AddChild(searchResultsStats_);
        auto issues = issuesTab_ = std::make_shared<ZufyUI::Button>(L"问题");
        issues->SetHeight(24);
        issues->Connect(issues->Clicked, [this]() { ToggleProblems(); });
        headerRow->AddChild(issues);
        auto closeButton = std::make_shared<ZufyUI::Button>(L"\u00D7");
        closeButton->SetWidth(26.0f);
        closeButton->SetHeight(24.0f);
        closeButton->SetPadding(0.0f);
        closeButton->SetCornerRadius(5.0f);
        closeButton->SetFont(MakeFont(12.0f));
        closeButton->SetToolTip(L"关闭查找结果面板");
        closeButton->Connect(closeButton->Clicked, [this]() { SetSearchResultsVisible(false); });
        headerRow->AddChild(closeButton);
        column->AddChild(headerRow);

        searchResultsList_ = std::make_shared<ZufyUI::ListView>();
        searchResultsList_->SetFillWidth(true);
        searchResultsList_->SetFillHeight(true);
        searchResultsList_->SetVerticalStretchWeight(1.0f);
        searchResultsList_->SetItemHeight(24.0f);
        searchResultsList_->SetSelectionMode(ZufyUI::ListView::SelectionMode::Single);
        searchResultsList_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        searchResultsList_->SetBorderColor(theme.Get(ZufyUI::ThemeRole::Border));
        searchResultsList_->Connect(searchResultsList_->ItemClicked,
            [this](int index) { OnSearchResultClicked(index); });
        column->AddChild(searchResultsList_);

        searchResultsCard_->SetContent(column);
        root_->AddChild(searchResultsCard_);
    }

    void App::SetSearchResultsVisible(bool visible)
    {
        if (visible) SetProblemsVisible(false);
        showSearchResults_ = visible;
        if (searchResultsCard_)
        {
            searchResultsCard_->SetVisible(visible);
        }
    }

    void App::ShowGlobalSearchResults(const std::wstring& query,
        const SearchOptions& options)
    {
        globalSearchQuery_ = query;
        globalSearchOptions_ = options;
        searchResultsRefreshPending_ = false;
        RefreshGlobalSearchResults();
        SetSearchResultsVisible(true);
    }

    bool App::SearchCurrent(const std::wstring& query, const SearchOptions& options) const
    {
        if (searchEpoch_ != documentEpoch_ || query != searchedQuery_ || options != searchedOptions_
            || documents_.size() != searchSources_.size()) return false;
        for (std::size_t i = 0; i < documents_.size(); ++i)
            if (searchSources_[i].lock() != documents_[i].snapshot) return false;
        return true;
    }

    void App::RefreshGlobalSearchResults()
    {
        if (!searchResultsList_ || globalSearchQuery_.empty())
        {
            return;
        }

        // 活动文档内容可能尚未写回 document->Text()，先同步一次，保证统计实时。
        if (TextDocument* active = ActiveDocument(); active != nullptr && editor_)
        {
            active->snapshot = editor_->TextSnapshot();
        }

        const std::string needle = ExpandSearchQuery(text::wideToUtf8(globalSearchQuery_),
            globalSearchOptions_.newlineMode);
        if (SearchCurrent(globalSearchQuery_, globalSearchOptions_)) return;
        if (searchTask_.valid()) return;
        if (!searchTimer_)
        {
            searchTimer_ = window_.CreateTimer(0);
            if (searchTimer_) searchTimer_->Tick.connect([this]() { PollSearch(); });
        }
        searchEpoch_ = documentEpoch_;
        searchResultsStats_->SetText(L"正在搜索…");
        searchedQuery_ = globalSearchQuery_;
        searchedOptions_ = globalSearchOptions_;
        searchSources_.clear();
        searchRanges_.clear();
        struct Input {
            std::wstring name, path;
            std::shared_ptr<const std::string> snapshot;
            const std::string& Text() const { return *snapshot; }
        };
        std::vector<Input> inputs;
        for (const auto& doc : documents_)
        {
            searchSources_.push_back(doc.snapshot);
            inputs.push_back({doc.name, doc.path, doc.snapshot});
        }
        auto scan = [documents = std::move(inputs), options = globalSearchOptions_, needle]()
        {
            auto lineSnippet = [](const std::string& text, std::size_t offset) -> std::wstring
            {
                std::size_t lineStart = offset == 0 ? 0 : offset - 1;
                const std::size_t found = offset == 0 ? std::string::npos : text.rfind('\n', lineStart);
                lineStart = found == std::string::npos ? 0 : found + 1;
                std::size_t lineEnd = text.find('\n', offset);
                if (lineEnd == std::string::npos)
                {
                    lineEnd = text.size();
                }
                std::string line = text.substr(lineStart, lineEnd - lineStart);
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back();
                }
                std::wstring wide = text::utf8ToWide(line);
                std::replace(wide.begin(), wide.end(), L'\t', L' ');
                const std::size_t first = wide.find_first_not_of(L' ');
                if (first != std::wstring::npos)
                {
                    wide = wide.substr(first);
                }
                if (wide.size() > 160)
                {
                    wide.resize(160);
                    wide += L"\u2026";
                }
                return wide;
            };

            SearchBatch batch;
            batch.ranges.resize(documents.size());
            auto& hits = batch.hits;
            for (int i = 0; i < static_cast<int>(documents.size()); ++i)
            {
                const auto& document = documents[i];
                if (document.Text().empty())
                {
                    continue;
                }
                const auto& matches = batch.ranges[i] = text::findAllMatches(document.Text(), needle,
                    options.matchCase, options.wholeWord,
                    options.useRegex);
                text::PositionCursor cursor;
                int previousLine = -1;
                std::shared_ptr<const std::wstring> snippet;
                for (const auto& match : matches)
                {
                    const TextPosition position = cursor.advance(document.Text(), match.first);
                    if (position.line != previousLine)
                    {
                        previousLine = position.line;
                        snippet = std::make_shared<const std::wstring>(lineSnippet(document.Text(), match.first));
                    }
                    GlobalSearchHit hit;
                    hit.path = document.path;
                    hit.name = document.name;
                    hit.line = position.line;
                    hit.column = position.column;
                    hit.offset = match.first;
                    hit.source = document.snapshot;
                    hit.snippet = snippet;
                    hits.push_back(std::move(hit));
                }
            }

            return batch;
        };
        if (!searchTimer_)
        {
            auto batch = scan();
            globalSearchHits_ = std::move(batch.hits);
            searchRanges_ = std::move(batch.ranges);
            RenderSearchResults();
            return;
        }
        searchTask_ = std::async(std::launch::async, std::move(scan));
        searchTimer_->Start(35);
    }

    void App::PollSearch()
    {
        if (!searchTask_.valid() || searchTask_.wait_for(std::chrono::milliseconds(0))
            != std::future_status::ready) return;
        searchTimer_->Stop();
        try
        {
            auto batch = searchTask_.get();
            if (ActiveDocument() && editor_) ActiveDocument()->snapshot = editor_->TextSnapshot();
            if (!SearchCurrent(globalSearchQuery_, globalSearchOptions_))
            {
                RefreshGlobalSearchResults();
                return;
            }
            globalSearchHits_ = std::move(batch.hits);
            searchRanges_ = std::move(batch.ranges);
            RenderSearchResults();
            RefreshFindDialog();
        }
        catch (const std::exception&)
        {
            searchSources_.clear();
            searchResultsStats_->SetText(L"搜索失败，请检查表达式或缩小范围");
        }
    }

    void App::RenderSearchResults()
    {
        // 按文件分组：文件名行可折叠，展开后逐行列出命中行号与上下文。
        struct SearchGroup
        {
            std::wstring key;
            std::wstring name;
            std::vector<int> hits;
        };
        std::vector<SearchGroup> groups;
        std::map<std::wstring, int> groupIndex;
        for (int i = 0; i < static_cast<int>(globalSearchHits_.size()); ++i)
        {
            const GlobalSearchHit& hit = globalSearchHits_[i];
            const std::wstring key = hit.path.empty() ? (L"untitled:" + hit.name) : hit.path;
            auto found = groupIndex.find(key);
            if (found == groupIndex.end())
            {
                groupIndex[key] = static_cast<int>(groups.size());
                SearchGroup group;
                group.key = key;
                group.name = hit.name;
                groups.push_back(std::move(group));
                found = groupIndex.find(key);
            }
            groups[found->second].hits.push_back(i);
        }

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color textColor = theme.Get(ZufyUI::ThemeRole::Text);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const ZufyUI::Color hitColor = theme.Get(ZufyUI::ThemeRole::Warning);
        const ZufyUI::FontSpec headerFont = MakeFont(12.0f);
        const ZufyUI::FontSpec headerSecondaryFont = MakeFont(11.5f);
        const ZufyUI::FontSpec lineFont = MakeFont(11.0f, false, false, fonts::Role::CODE);
        const ZufyUI::FontSpec hitFont = MakeFont(11.0f, true, false, fonts::Role::CODE);

        const auto appendRuns = [](std::vector<ZufyUI::LabelRun>& runs,
            const std::wstring& snippet, const std::wstring& query, bool matchCase,
            const ZufyUI::FontSpec& normalFont, const ZufyUI::FontSpec& highlightFont,
            ZufyUI::Color normalColor, ZufyUI::Color highlightColor)
        {
            const auto lowerAscii = [matchCase](std::wstring value)
            {
                if (matchCase)
                {
                    return value;
                }
                for (wchar_t& ch : value)
                {
                    if (ch >= L'A' && ch <= L'Z')
                    {
                        ch = static_cast<wchar_t>(ch - L'A' + L'a');
                    }
                }
                return value;
            };
            const std::wstring haystack = lowerAscii(snippet);
            const std::wstring needle = lowerAscii(query);
            std::size_t cursor = 0;
            while (!needle.empty() && cursor < snippet.size())
            {
                const std::size_t found = haystack.find(needle, cursor);
                if (found == std::wstring::npos)
                {
                    break;
                }
                if (found > cursor)
                {
                    ZufyUI::LabelRun plainRun;
                    plainRun.text = snippet.substr(cursor, found - cursor);
                    plainRun.font = normalFont;
                    plainRun.color = normalColor;
                    runs.push_back(std::move(plainRun));
                }
                ZufyUI::LabelRun highlightRun;
                highlightRun.text = snippet.substr(found, needle.size());
                highlightRun.font = highlightFont;
                highlightRun.color = highlightColor;
                runs.push_back(std::move(highlightRun));
                cursor = found + needle.size();
            }
            if (cursor < snippet.size())
            {
                ZufyUI::LabelRun restRun;
                restRun.text = snippet.substr(cursor);
                restRun.font = normalFont;
                restRun.color = normalColor;
                runs.push_back(std::move(restRun));
            }
            // 普通空格在相邻富文本段边界可能被排版丢弃：改为不换行空格，
            // 并把段尾空白移到下一段开头，确保「alpha beta」保持原样。
            for (ZufyUI::LabelRun& run : runs)
            {
                std::replace(run.text.begin(), run.text.end(), L' ', L'\u00A0');
            }
            for (std::size_t i = 0; i + 1 < runs.size(); ++i)
            {
                std::wstring& current = runs[i].text;
                std::size_t end = current.size();
                while (end > 0 && current[end - 1] == L'\u00A0')
                {
                    --end;
                }
                if (end < current.size())
                {
                    runs[i + 1].text.insert(0, current.substr(end));
                    current.erase(end);
                }
            }
        };

        searchResultsList_->Clear();
        searchResultRowHits_.clear();
        searchResultRowKeys_.clear();
        // Keep the provider independent of App and its mutable search state.
        struct Row
        {
            int line;
            std::shared_ptr<const std::wstring> snippet;
        };
        std::vector<Row> rows;
        std::map<int, std::vector<ZufyUI::LabelRun>> headers;
        for (const SearchGroup& group : groups)
        {
            auto expandedIt = searchGroupExpanded_.find(group.key);
            const bool expanded = expandedIt == searchGroupExpanded_.end()
                ? true
                : expandedIt->second;

            ZufyUI::LabelRun chevronRun;
            chevronRun.text = expanded ? L"\u25BE  " : L"\u25B8  ";
            chevronRun.font = MakeFont(13.0f);
            chevronRun.color = secondary;
            ZufyUI::LabelRun nameRun;
            nameRun.text = group.name;
            nameRun.font = headerFont;
            nameRun.color = textColor;
            ZufyUI::LabelRun countRun;
            countRun.text = L"（匹配 " + std::to_wstring(group.hits.size()) + L" 次）";
            countRun.font = headerSecondaryFont;
            countRun.color = secondary;
            headers[static_cast<int>(rows.size())] = { chevronRun, nameRun, countRun };
            rows.push_back({0, {}});
            searchResultRowHits_.push_back(-1);
            searchResultRowKeys_.push_back(group.key);

            if (!expanded)
            {
                continue;
            }
            for (const int hitIndex : group.hits)
            {
                const auto& hit = globalSearchHits_[hitIndex];
                rows.push_back({hit.line, hit.snippet});
                searchResultRowHits_.push_back(hitIndex);
                searchResultRowKeys_.push_back(L"");
            }
        }
        if (globalSearchHits_.empty())
        {
            searchResultsList_->SetItemProvider(1, [](int) { return std::wstring(L"未找到匹配"); });
            searchResultsList_->SetItemDisabled(0, true);
            searchResultRowHits_.push_back(-1);
            searchResultRowKeys_.push_back(L"");
        }
        else
        {
            const int count = static_cast<int>(rows.size());
            searchResultsList_->SetItemLabelProvider(count,
                [rows = std::move(rows), headers = std::move(headers), query = globalSearchQuery_,
                 matchCase = globalSearchOptions_.matchCase, appendRuns, lineFont, hitFont,
                 secondary, textColor, hitColor](int index, ZufyUI::Label& label)
                {
                    const auto& row = rows[index];
                    if (!row.snippet)
                    {
                        label.SetRichText(headers.at(index));
                        return;
                    }
                    std::vector<ZufyUI::LabelRun> runs;
                    ZufyUI::LabelRun lineRun;
                    lineRun.text = L"     行 " + std::to_wstring(row.line) + L"： ";
                    lineRun.font = lineFont;
                    lineRun.color = secondary;
                    runs.push_back(std::move(lineRun));
                    appendRuns(runs, *row.snippet, query, matchCase, lineFont, hitFont, textColor, hitColor);
                    label.SetRichText(runs);
                });
        }
        searchResultsList_->ScrollToItem(0);
        searchResultsStats_->SetText(L"已查找文件："
            + std::to_wstring(documents_.size()) + L" 个，匹配到关键字："
            + std::to_wstring(globalSearchHits_.size()) + L" 处");
    }

    void App::OnSearchResultClicked(int index)
    {
        if (index < 0 || index >= static_cast<int>(searchResultRowHits_.size()))
        {
            return;
        }

        // 文件标题行：切换该文件的折叠状态并重建列表，只影响当前分组。
        if (searchResultRowHits_[index] < 0)
        {
            const std::wstring key = searchResultRowKeys_[index];
            if (key.empty())
            {
                return;
            }
            auto found = searchGroupExpanded_.find(key);
            const bool expanded = found == searchGroupExpanded_.end() ? true : found->second;
            searchGroupExpanded_[key] = !expanded;
            RenderSearchResults();
            return;
        }

        const GlobalSearchHit hit = globalSearchHits_[searchResultRowHits_[index]];
        int target = -1;
        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            const TextDocument& document = documents_[i];
            const bool sameFile = !hit.path.empty() && document.path == hit.path;
            const bool sameUntitled = hit.path.empty() && document.path.empty()
                && document.name == hit.name;
            if (sameFile || sameUntitled)
            {
                target = i;
                break;
            }
        }
        if (target < 0 || !editor_)
        {
            return;
        }
        if (target != activeIndex_) ActivateDocument(target, true);
        const auto current = editor_->TextSnapshot();
        const auto offset = hit.source.lock() == current ? hit.offset
            : text::offsetAt(*current, TextPosition{ hit.line, hit.column });
        editor_->SetCursorPosition(offset);
        if (!RefreshFindDialog()) SearchDocuments(globalSearchQuery_, globalSearchOptions_, false);
        if (editorPane_->IsVisible()) editor_->FocusEditor();
    }

    void App::BuildStatusBar()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const ZufyUI::Color divider = theme.Get(ZufyUI::ThemeRole::Divider);
        const ZufyUI::Color transparent = Transparent();
        const ZufyUI::Color hover = theme.Get(ZufyUI::ThemeRole::ControlHover);
        const ZufyUI::Color pressed = theme.Get(ZufyUI::ThemeRole::ControlPressed);

        statusCard_ = std::make_shared<ZufyUI::Card>();
        statusCard_->SetHeight(32.0f);
        statusCard_->SetPadding(0.0f);
        statusCard_->SetMargin(ZufyUI::Thickness(0, 6, 0, 0));
        statusCard_->SetCornerRadius(0.0f);
        statusCard_->SetShadow(false);
        statusCard_->SetBackgroundColor(theme.Get(ZufyUI::ThemeRole::Surface));
        statusCard_->SetBorderColor(divider);

        auto row = std::make_shared<ZufyUI::RowBox>();
        row->SetHeight(32.0f);
        row->SetSpacing(0.0f);
        row->SetMargin(ZufyUI::Thickness(14, 0, 14, 0));
        row->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

        auto makeItem = [this, row, secondary](const std::wstring& text,
            ZufyUI::Icon icon = ZufyUI::Icon::None) -> std::shared_ptr<ZufyUI::Label>
        {
            auto label = std::make_shared<ZufyUI::Label>(text);
            label->SetFont(MakeFont(11.5f));
            label->SetTextColor(secondary);
            if (icon != ZufyUI::Icon::None)
            {
                label->SetIcon(icon, 12.5f);
            }
            label->SetMargin(ZufyUI::Thickness(0, 0, 14, 0));
            row->AddChild(label);
            return label;
        };

        auto addSeparator = [this, row, divider]()
        {
            auto separator = std::make_shared<ZufyUI::Label>(L"");
            separator->SetWidth(1.0f);
            separator->SetHeight(14.0f);
            separator->SetMargin(ZufyUI::Thickness(0, 0, 14, 0));
            separator->SetBackgroundColor(divider);
            statusRules_.push_back(separator);
            separator->SetBackgroundCornerRadius(0.5f);
            row->AddChild(separator);
        };

        // 左下角固定快捷操作：展开最近文件侧边栏（与顶部开关、Ctrl+Shift+L 等效）。
        statusRecentButton_ = std::make_shared<ZufyUI::Button>(L"最近文件");
        statusRecentButton_->SetIcon(ZufyUI::Icon::Open, 13.0f);
        statusRecentButton_->SetAutoSizeToText(false);
        statusRecentButton_->SetWidth(80.0f);
        statusRecentButton_->SetHeight(22.0f);
        statusRecentButton_->SetPadding(0.0f);
        statusRecentButton_->SetCornerRadius(6.0f);
        statusRecentButton_->SetFont(MakeFont(11.5f));
        statusRecentButton_->SetTextColor(secondary);
        statusRecentButton_->SetColors(transparent, hover, pressed);
        statusRecentButton_->SetAccessibleName(L"最近文件");
        statusRecentButton_->SetToolTip(L"切换最近文件侧边栏（Ctrl+Shift+L）");
        statusRecentButton_->SetMargin(ZufyUI::Thickness(0, 0, 8, 0));
        ApplyHoverTiming(statusRecentButton_);
        statusRecentButton_->Connect(statusRecentButton_->Clicked, [this]()
        {
            ToggleRecentSidebar();
        });
        row->AddChild(statusRecentButton_);
        saveState_ = makeItem(L"");

        // 状态栏左侧临时保存反馈（表格修改自动保存成功 / 失败、权限拒绝等），由定时器自动隐藏。
        statusFeedbackLabel_ = std::make_shared<ZufyUI::Label>(L"");
        statusFeedbackLabel_->SetFont(MakeFont(11.5f, true));
        statusFeedbackLabel_->SetTextColor(secondary);
        statusFeedbackLabel_->SetMargin(ZufyUI::Thickness(4, 0, 12, 0));
        statusFeedbackLabel_->SetHeight(23);
        statusFeedbackLabel_->SetMaxWidth(260);
        statusFeedbackLabel_->SetPadding(ZufyUI::Thickness(9, 0, 9, 0));
        statusFeedbackLabel_->SetTextOverflow(ZufyUI::Label::TextOverflow::Ellipsis);
        statusFeedbackLabel_->SetBackgroundCornerRadius(6);
        statusFeedbackLabel_->SetVisible(false);
        row->AddChild(statusFeedbackLabel_);

        // 前部弹性占位：把格式 / 行列 / 字数等信息统一推到状态栏右侧
        auto stretch = std::make_shared<ZufyUI::Label>(L"");
        stretch->SetHeight(1.0f);
        stretch->SetHorizontalStretchWeight(1.0f);
        row->AddChild(stretch);

        statusLanguageLabel_ = makeItem(L"纯文本", ZufyUI::Icon::File);
        addSeparator();
        statusEncodingLabel_ = makeItem(L"UTF-8");
        addSeparator();
        statusEolLabel_ = makeItem(L"CRLF");
        addSeparator();
        statusCursorLabel_ = makeItem(L"行 1, 列 1");
        addSeparator();
        statusWordsLabel_ = makeItem(L"字数: 0");
        addSeparator();
        statusSelectionLabel_ = makeItem(L"选中: 0");
        statusIssuesLabel_ = std::make_shared<ZufyUI::Button>(L"无问题");
        statusIssuesLabel_->SetHeight(24);
        statusIssuesLabel_->SetFont(MakeFont(11.5f));
        statusIssuesLabel_->SetColors(transparent, hover, pressed);
        row->AddChild(statusIssuesLabel_);
        statusIssuesLabel_->SetVisible(false);
        statusIssuesLabel_->SetToolTip(L"查看问题");
        statusIssuesLabel_->Connect(statusIssuesLabel_->Clicked, [this]() { ToggleProblems(); });

        statusCard_->SetContent(row);
        root_->AddChild(statusCard_);
    }

}
