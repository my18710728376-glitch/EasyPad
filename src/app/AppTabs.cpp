#include "AppUi.h"
#include "AppTabWidgets.h"
#include "AppPreviewState.h"

namespace easypad
{
    bool App::RefreshDocumentDirty(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return false;
        }
        TextDocument& document = documents_[index];
        if (index == activeIndex_ && editor_)
        {
            document.snapshot = editor_->TextSnapshot();
        }
        if (document.hasSavedText)
        {
            document.dirty = !text::sameTextIgnoringEol(document.Text(), *document.savedText)
                || document.encoding != document.savedEncoding
                || document.eol != document.savedEol;
        }
        return document.dirty;
    }

    std::vector<UnsavedFileEntry> App::CollectUnsavedFiles(const std::vector<int>& indices)
    {
        // 仅本次运行内经 EasyPad 实际修改过的文档才提示保存；会话恢复带入的旧未保存内容不弹框，
        // 关闭时仍会写入会话，下次启动可继续编辑。
        std::vector<UnsavedFileEntry> unsavedFiles;
        for (int index : indices)
        {
            if (RefreshDocumentDirty(index) && documents_[index].editedInSession)
            {
                const TextDocument& document = documents_[index];
                std::wstring fullPath = document.path;
                if (!fullPath.empty())
                {
                    std::error_code ec;
                    const auto absolute = std::filesystem::absolute(std::filesystem::path(fullPath), ec);
                    if (!ec)
                    {
                        fullPath = absolute.wstring();
                    }
                }
                unsavedFiles.push_back({ document.name, fullPath });
            }
        }
        return unsavedFiles;
    }

    bool App::CloseTabs(const std::vector<int>& indices)
    {
        std::vector<int> targets;
        targets.reserve(indices.size());
        for (int index : indices)
        {
            if (index >= 0 && index < static_cast<int>(documents_.size())
                && std::find(targets.begin(), targets.end(), index) == targets.end())
            {
                targets.push_back(index);
            }
        }
        if (targets.empty())
        {
            return true;
        }
        if (inlineEdit_.active && activeIndex_ >= 0
            && std::find(targets.begin(), targets.end(), activeIndex_) != targets.end())
        {
            FinishInlineObjectEdit();
        }
        if (tableCellEdit_.active && activeIndex_ >= 0
            && std::find(targets.begin(), targets.end(), activeIndex_) != targets.end())
        {
            FinishTableCellEdit(false);
        }

        const std::vector<UnsavedFileEntry> unsavedFiles = CollectUnsavedFiles(targets);
        if (!unsavedFiles.empty())
        {
            const ExitChoice choice = ShowCloseTabsDialog(window_, unsavedFiles);
            if (choice == ExitChoice::CANCEL)
            {
                return false;
            }
            if (choice == ExitChoice::SAVE)
            {
                for (int index : targets)
                {
                    if (RefreshDocumentDirty(index) && documents_[index].editedInSession
                        && !SaveDocument(index, false))
                    {
                        return false;
                    }
                }
            }
        }

        std::sort(targets.begin(), targets.end());
        const bool closeActive = std::binary_search(targets.begin(), targets.end(), activeIndex_);
        const int next = activeIndex_ - static_cast<int>(
            std::lower_bound(targets.begin(), targets.end(), activeIndex_) - targets.begin());
        std::vector<TextDocument> kept;
        kept.reserve(documents_.size() - targets.size());
        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            if (!std::binary_search(targets.begin(), targets.end(), i))
                kept.push_back(std::move(documents_[i]));
            else
            {
                closedTabs_.push_back(std::move(documents_[i]));
                if (closedTabs_.size() > 10) closedTabs_.erase(closedTabs_.begin());
            }
        }
        documents_ = std::move(kept);
        ++documentEpoch_;
        pendingTabIndex_ = -1;
        if (closeActive)
        {
            activeIndex_ = -1;
            previewBuiltDocumentIndex_ = -1;
            if (documents_.empty()) { NewDocument(TextLanguage::PLAIN_TEXT); RefreshTabStrip(); }
            else ActivateDocument(std::min(next, static_cast<int>(documents_.size()) - 1), true);
        }
        else
        {
            activeIndex_ = next;
            SyncTabIndices();
            RefreshTabStrip();
            UpdateWindowTitle();
            SaveSession();
        }
        if (showSearchResults_) RefreshGlobalSearchResults();
        return true;
    }

    bool App::RequestCloseDocument(int index)
    {
        return CloseTabs({ index });
    }

    void App::CloseTabsToLeft(int index)
    {
        std::vector<int> targets;
        for (int i = 0; i < index && i < static_cast<int>(documents_.size()); ++i)
        {
            targets.push_back(i);
        }
        CloseTabs(targets);
    }

    void App::CloseTabsToRight(int index)
    {
        std::vector<int> targets;
        for (int i = index + 1; i < static_cast<int>(documents_.size()); ++i)
        {
            targets.push_back(i);
        }
        CloseTabs(targets);
    }

    void App::CloseOtherTabs(int index)
    {
        std::vector<int> targets;
        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            if (i != index)
            {
                targets.push_back(i);
            }
        }
        CloseTabs(targets);
    }

    void App::RenameTab(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }
        const std::wstring name = ShowRenameTabDialog(window_, documents_[index].name);
        if (name.empty() || name == documents_[index].name)
        {
            return;
        }
        documents_[index].name = name;
        searchSources_.clear();
        if (showSearchResults_) RefreshGlobalSearchResults();
        SaveSession();
        RefreshTabStrip();
        UpdateWindowTitle();
        UpdateStatus();
    }

    void App::SetTabColor(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }
        const uint32_t color = ShowTabColorDialog(window_, documents_[index].tabColor);
        if (color == 0 || color == documents_[index].tabColor)
        {
            return;
        }
        documents_[index].tabColor = color;
        RefreshTabStrip();
        SaveSession();
    }

    void App::ResetTabColor(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }
        documents_[index].tabColor = 0;
        RefreshTabStrip();
        SaveSession();
    }

    void App::SyncTabIndices()
    {
        if (previewLazy_) previewLazy_->documentIndex = activeIndex_;
        if (previewBuiltDocumentIndex_ >= 0) previewBuiltDocumentIndex_ = activeIndex_;
        if (previewMatchDocument_ >= 0) previewMatchDocument_ = activeIndex_;
        outlineDocumentIndex_ = activeIndex_;
    }

    void App::ReopenClosedTab()
    {
        if (closedTabs_.empty()) { ShowStatusFeedback(L"没有最近关闭的标签", false, true); return; }
        auto doc = std::move(closedTabs_.back());
        closedTabs_.pop_back();
        if (!doc.path.empty() && !doc.dirty) { OpenPath(doc.path); return; }
        if (FindDocumentByPath(doc.path) >= 0) doc.path.clear();
        documents_.push_back(std::move(doc));
        ActivateDocument(static_cast<int>(documents_.size()) - 1, true);
    }

    void App::ShowNavigator(bool headings)
    {
        std::vector<CommandPaletteEntry> entries;
        if (headings)
        {
            RefreshOutline();
            for (int i = 0; i < static_cast<int>(outlineEntries_.size()); ++i)
            {
                const auto& entry = outlineEntries_[i];
                entries.push_back({std::to_string(i), entry.text, L"H" + std::to_wstring(entry.level),
                    L"行 " + std::to_wstring(entry.sourceLine + 1)});
            }
        }
        else for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            const auto& doc = documents_[i];
            entries.push_back({std::to_string(i), doc.name, doc.path.empty() ? L"未命名" : doc.path,
                i == activeIndex_ ? L"当前" : L""});
        }
        ShowCommandPaletteDialog(window_, entries, [this, headings](const std::string& id)
        {
            if (id.empty()) return;
            if (headings) OnOutlineHeadingClicked(std::stoi(id));
            else RequestActivateDocument(std::stoi(id));
        }, headings ? L"跳转到标题" : L"所有标签", headings ? L"搜索标题或输入 H1、H2 等级" : L"搜索文件名或路径");
    }

    bool App::CanCloseApplication()
    {
        if (allowClose_)
        {
            return true;
        }

        std::vector<int> indices(static_cast<std::size_t>(documents_.size()));
        for (std::size_t i = 0; i < indices.size(); ++i)
        {
            indices[i] = static_cast<int>(i);
        }
        const std::vector<UnsavedFileEntry> unsavedFiles = CollectUnsavedFiles(indices);
        if (unsavedFiles.empty())
        {
            allowClose_ = true;
            return true;
        }

        const ExitChoice choice = ShowExitDialog(window_, unsavedFiles);
        if (choice == ExitChoice::CANCEL)
        {
            return false;
        }
        if (choice == ExitChoice::DISCARD)
        {
            allowClose_ = true;
            return true;
        }

        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            if (RefreshDocumentDirty(i) && documents_[i].editedInSession
                && !SaveDocument(i, false))
            {
                return false;
            }
        }
        allowClose_ = true;
        return true;
    }

    void App::RequestActivateDocument(int index)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }

        // 只保留最后一次点击：连续快速点击 10 次也只会执行一次真正的切换。
        pendingTabIndex_ = index;
        pendingTabEpoch_ = documentEpoch_;
        if (tabActivationPosted_)
        {
            return;
        }
        tabActivationPosted_ = true;
        if (!PostMessageW(window_.GetHwnd(), kActivateTabMessage, 0, 0))
        {
            OutputDebugStringA(("EasyPad: tab activation post failed win32="
                + std::to_string(GetLastError()) + "\n").c_str());
            // 窗口正在销毁或消息投递失败：放弃本轮请求，避免留下无法消费的挂起状态。
            tabActivationPosted_ = false;
            pendingTabIndex_ = -1;
        }
    }

    void App::ActivateDocument(int index, bool force)
    {
        if (index < 0 || index >= static_cast<int>(documents_.size()))
        {
            return;
        }
        if (inlineEdit_.active)
        {
            FinishInlineObjectEdit();
        }
        if (tableCellEdit_.active)
        {
            FinishTableCellEdit(false);
        }

        if (!force && index == activeIndex_)
        {
            if (editor_)
            {
                editor_->FocusEditor();
            }
            return;
        }

        const auto started = std::chrono::steady_clock::now();
        if (editor_ && activeIndex_ >= 0 && activeIndex_ < static_cast<int>(documents_.size())
            && activeIndex_ != index)
        {
            documents_[activeIndex_].snapshot = editor_->TextSnapshot();
            documents_[activeIndex_].caret = editor_->GetCursorPosition();
        }

        if (editor_)
        {
            editor_->CancelTimers();
        }

        previewMatches_.clear();
        previewMatchDocument_ = -1;
        UpdatePreviewSearch(false);
        activeIndex_ = index;
        txtEditing_ = false;   // 切换文档时回到渲染视图
        TextDocument& document = documents_[index];

        if (editor_)
        {
            // 语言未变化时跳过 Lexer 重建与整篇重新着色，降低连续切换开销。
            if (editor_->GetLanguage() != document.language)
            {
                editor_->SetLanguage(document.language);
            }
            editor_->LoadSnapshot(document.snapshot, document.caret);
            editor_->SetIssues(document.issues);
            editor_->SetWrap(wrap_);
        }

        if (document.language != TextLanguage::JSON && document.language != TextLanguage::YAML)
        {
            if (showProblems_)
            {
                showProblems_ = false;
                if (problemsCard_)
                {
                    problemsCard_->SetVisible(false);
                }
            }
        }

        else if (editor_) editor_->ArmValidationTimer(340);

        // 标签数量一致时只原地更新选中样式，避免销毁仍被鼠标/焦点引用的按钮；
        // 新增、关闭、恢复会话等结构变化仍需重建标签栏。
        if (tabButtons_.size() != documents_.size())
        {
            RefreshTabStrip();
        }
        else
        {
            UpdateTabStripSelection();
        }
        UpdateToolbarVisibility();
        UpdateStatus();
        UpdateWindowTitle();
        ApplyViewMode();

        if (showProblems_)
        {
            UpdateProblemsPanel();
        }

        if (editor_ && !(SupportsMarkdownEditing(document.language) && document.viewMode == 2))
        {
            editor_->FocusEditor();
        }

        const auto updated = std::chrono::steady_clock::now();
        SaveSession();
        const auto finished = std::chrono::steady_clock::now();
        const auto uiMs = std::chrono::duration_cast<std::chrono::milliseconds>(updated - started).count();
        const auto snapshotMs = std::chrono::duration_cast<std::chrono::milliseconds>(finished - updated).count();
        if (uiMs + snapshotMs >= 50)
        {
            OutputDebugStringA(("EasyPad: slow tab activation index=" + std::to_string(index)
                + " tabs=" + std::to_string(documents_.size())
                + " bytes=" + std::to_string(document.Text().size())
                + " ui_ms=" + std::to_string(uiMs)
                + " snapshot_ms=" + std::to_string(snapshotMs) + "\n").c_str());
        }
        // 标签切换后同样检查目标文件是否被外部修改：延迟到当前输入派发结束后处理，
        // 避免在标签按钮回调内直接弹模态框干扰 ZufyUI 的悬停/焦点状态。
        if (HWND hwnd = window_.GetHwnd())
        {
            PostMessageW(hwnd, kExternalChangeCheckMessage, 0, 0);
        }
    }

    void App::CycleDocument(int delta)
    {
        if (documents_.empty())
        {
            return;
        }
        int next = activeIndex_ + delta;
        const int count = static_cast<int>(documents_.size());
        next = (next % count + count) % count;
        ActivateDocument(next);
    }

    int App::FindDocumentByPath(const std::wstring& path) const
    {
        if (path.empty())
        {
            return -1;
        }
        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            if (!documents_[i].path.empty() && _wcsicmp(documents_[i].path.c_str(), path.c_str()) == 0)
            {
                return i;
            }
        }
        return -1;
    }

    void App::RefreshTabStrip()
    {
        if (!tabBar_)
        {
            return;
        }

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color hover = theme.Get(ZufyUI::ThemeRole::ControlHover);
        const ZufyUI::Color pressed = theme.Get(ZufyUI::ThemeRole::ControlPressed);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const bool dark = themeSystem_.Resolved().dark;

        // 文档结构发生变化：代数递增，之前排队的切换请求自动作废。
        ++documentEpoch_;

        // 先释放按钮引用，再清空标签栏，确保旧按钮在本次重建中即被销毁。
        tabButtons_.clear();
        tabItems_.clear();
        tabSlots_.clear();
        tabBar_->ResetDragState();
        tabBar_->ClearChildren();
        tabButtons_.reserve(documents_.size());
        tabItems_.reserve(documents_.size());
        tabSlots_.reserve(documents_.size());

        std::unordered_map<std::wstring, int> counts;
        for (const auto& doc : documents_) ++counts[doc.name];
        for (int i = 0; i < static_cast<int>(documents_.size()); ++i)
        {
            const TextDocument& document = documents_[i];
            const bool active = i == activeIndex_;
            // 槽位令牌：拖动排序后只更新令牌值即可，按钮回调始终读到当前下标。
            const auto slot = std::make_shared<int>(i);

            auto item = std::make_shared<DocumentTab>();
            item->Select(active);
            item->SetSpacing(0.0f);
            item->SetHeight(32.0f);
            item->SetCrossAlign(ZufyUI::LayoutAlignment::Center);

            std::wstring label = document.name;
            if (counts[label] > 1)
            {
                const auto parent = std::filesystem::path(document.path).parent_path();
                auto suffix = parent.filename();
                for (auto base = parent.parent_path(); !base.empty() && !suffix.empty();)
                {
                    const auto part = suffix.wstring();
                    if (std::none_of(documents_.begin(), documents_.end(), [&](const auto& other)
                        { return &other != &document && other.name == document.name
                            && std::filesystem::path(other.path).parent_path().wstring().ends_with(part); })) break;
                    suffix = base.filename() / suffix;
                    if (base == base.parent_path()) { suffix = parent; break; }
                    base = base.parent_path();
                }
                label += L" · " + (suffix.empty() ? std::to_wstring(i + 1) : suffix.wstring());
            }
            if (document.dirty)
            {
                label += L" \u25CF";
            }

            auto tabButton = std::make_shared<ZufyUI::Button>(label);
            tabButton->SetHeight(28.0f);
            // Button 默认显式宽 120，会让 RowBox 忽略按文字测出的宽度，导致截断与右侧留白
            tabButton->SetWidth(0.0f);
            tabButton->SetIcon(ZufyUI::Icon::File, 13.0f);
            tabButton->SetIconColor(active ? GetUiPalette().accentText : secondary);
            ApplyHoverTiming(tabButton);
            tabButton->SetPadding(9.0f);
            tabButton->SetCornerRadius(8.0f);
            tabButton->SetFont(MakeFont(12.0f, active));
            tabButton->SetHorizontalStretchWeight(0.0f);
            tabButton->SetToolTip(document.path.empty() ? document.name : document.path);
            if (active)
            {
                tabButton->SetColors(Transparent(), Transparent(), pressed);
                tabButton->SetTextColor(GetUiPalette().accentText);
            }
            else
            {
                tabButton->SetColors(Transparent(), hover, pressed);
                tabButton->SetTextColor(secondary);
            }
            ZufyUI::Color tabNormal;
            ZufyUI::Color tabHover;
            ZufyUI::Color tabPressed;
            ZufyUI::Color tabText;
            TabFillColors(document.tabColor, dark, tabNormal, tabHover, tabPressed, tabText);
            if ((document.tabColor >> 24) == 0xFF)
            {
                tabButton->SetColors(tabNormal, tabHover, tabPressed);
                tabButton->SetTextColor(tabText);
                tabButton->SetIconColor(tabText);
            }
            tabButton->Connect(tabButton->Clicked, [this, slot]()
            {
                // 拖动排序结束的松开动作可能仍会触发 Clicked，此处跳过以避免误切换
                if (tabBar_ && tabBar_->IsDragActive())
                {
                    return;
                }
                RequestActivateDocument(*slot);
            });
            tabButton->Connect(tabButton->MouseDown, [this, slot](float x, float y)
            {
                if (tabBar_)
                {
                    tabBar_->ArmDrag(*slot, static_cast<int>(documents_.size()), x, y);
                }
            });
            const auto tabMenuFactory = [this, slot]()
            {
                auto menu = std::make_shared<ZufyUI::Menu>();
                menu->AddItem(L"关闭左侧所有标签", [this, slot]() { CloseTabsToLeft(*slot); });
                menu->AddItem(L"关闭右侧所有标签", [this, slot]() { CloseTabsToRight(*slot); });
                menu->AddItem(L"关闭其他所有标签", [this, slot]() { CloseOtherTabs(*slot); });
                menu->AddSeparator();
                menu->AddItem(L"恢复关闭的标签   Ctrl+Shift+T", [this]() { ReopenClosedTab(); });
                menu->AddItem(L"重命名标签…", [this, slot]() { RenameTab(*slot); });
                menu->AddItem(L"设置标签颜色…", [this, slot]() { SetTabColor(*slot); });
                menu->AddItem(L"恢复默认颜色", [this, slot]() { ResetTabColor(*slot); });
                return menu;
            };
            tabButton->SetContextMenuFactory(tabMenuFactory);
            // 按钮文字由内部 Label 命中，右键工厂需同时挂到该 Label 才能覆盖文字区域
            if (const std::shared_ptr<ZufyUI::Label> tabLabel = tabButton->GetLabel())
            {
                tabLabel->SetContextMenuFactory(tabMenuFactory);
            }
            item->SetContextMenuFactory(tabMenuFactory);
            item->AddChild(tabButton);
            tabButtons_.push_back(tabButton);
            tabItems_.push_back(item);
            tabSlots_.push_back(slot);

            auto closeButton = std::make_shared<ZufyUI::Button>(L"\u00D7");
            closeButton->SetWidth(24.0f);
            closeButton->SetHeight(24.0f);
            closeButton->SetMargin(ZufyUI::Thickness(0, 0, 4, 0));
            closeButton->SetPadding(0.0f);
            closeButton->SetCornerRadius(8.0f);
            closeButton->SetFont(MakeFont(12.0f));
            closeButton->SetHorizontalStretchWeight(0.0f);
            closeButton->SetTextColor(secondary);
            closeButton->SetColors(Transparent(), WithAlpha(theme.Get(ZufyUI::ThemeRole::Danger), 0.16f),
                WithAlpha(theme.Get(ZufyUI::ThemeRole::Danger), 0.28f));
            closeButton->SetToolTip(L"关闭标签");
            closeButton->Connect(closeButton->Clicked, [this, slot]() { RequestCloseDocument(*slot); });
            item->AddChild(closeButton);

            tabBar_->AddChild(item);
        }

        auto addButton = std::make_shared<ZufyUI::Button>(L"+");
        addButton->SetWidth(30.0f);
        addButton->SetHeight(30.0f);
        addButton->SetPadding(0.0f);
        addButton->SetCornerRadius(6.0f);
        addButton->SetFont(MakeFont(15.0f, true));
        addButton->SetHorizontalStretchWeight(0.0f);
        addButton->SetColors(Transparent(), hover, pressed);
        addButton->SetTextColor(secondary);
        addButton->SetToolTip(L"新建文本");
        addButton->Connect(addButton->Clicked, [this]() { NewDocument(TextLanguage::PLAIN_TEXT); });
        tabBar_->AddChild(addButton);
        tabBar_->SetDocumentCount(static_cast<int>(documents_.size()));
        styledActiveIndex_ = activeIndex_;
        if (tabScroll_ && activeIndex_ >= 0
            && activeIndex_ < static_cast<int>(tabItems_.size()))
        {
            tabScroll_->EnsureVisible(tabItems_[static_cast<std::size_t>(activeIndex_)]);
        }
    }

    void App::UpdateTabStripSelection()
    {
        if (!tabBar_ || tabButtons_.empty())
        {
            return;
        }
        const int count = std::min(static_cast<int>(tabButtons_.size()),
            static_cast<int>(documents_.size()));
        if (count <= 0)
        {
            return;
        }

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color hover = theme.Get(ZufyUI::ThemeRole::ControlHover);
        const ZufyUI::Color pressed = theme.Get(ZufyUI::ThemeRole::ControlPressed);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const bool dark = themeSystem_.Resolved().dark;

        const auto styleButton = [&](int index)
        {
            if (index < 0 || index >= count || !tabButtons_[static_cast<std::size_t>(index)])
            {
                return;
            }
            ZufyUI::Button& button = *tabButtons_[static_cast<std::size_t>(index)];
            const bool active = index == activeIndex_;
            std::static_pointer_cast<DocumentTab>(tabItems_[index])->Select(active);
            button.SetIconColor(active ? GetUiPalette().accentText : secondary);
            if (active)
            {
                button.SetColors(Transparent(), Transparent(), pressed);
                button.SetTextColor(GetUiPalette().accentText);
                button.SetFont(MakeFont(12.0f, true));
            }
            else
            {
                button.SetColors(Transparent(), hover, pressed);
                button.SetTextColor(secondary);
                button.SetFont(MakeFont(12.0f, false));
            }
            const uint32_t tabColor = documents_[static_cast<std::size_t>(index)].tabColor;
            ZufyUI::Color tabNormal;
            ZufyUI::Color tabHover;
            ZufyUI::Color tabPressed;
            ZufyUI::Color tabText;
            TabFillColors(tabColor, dark, tabNormal, tabHover, tabPressed, tabText);
            if ((tabColor >> 24) == 0xFF)
            {
                button.SetColors(tabNormal, tabHover, tabPressed);
                button.SetTextColor(tabText);
                button.SetIconColor(tabText);
            }
        };

        // 只刷新受影响的两个按钮（旧选中项与新选中项），避免整条标签栏重排。
        styleButton(styledActiveIndex_);
        styleButton(activeIndex_);
        styledActiveIndex_ = activeIndex_;
        if (tabScroll_ && activeIndex_ >= 0 && activeIndex_ < count)
        {
            tabScroll_->EnsureVisible(tabItems_[static_cast<std::size_t>(activeIndex_)]);
        }
    }

    void App::ApplyTabReorder(const std::vector<int>& order, const std::vector<float>& landingOffsets)
    {
        const int count = static_cast<int>(documents_.size());
        if (count == 0 || !tabBar_ || !taborder::isPermutation(order, count))
        {
            return;
        }

        // 标签按钮与文档必须一一对应。结构不同步时退回整栏重建，
        // 保证后续回调里的槽位令牌与 documents_ 下标一致。
        if (static_cast<int>(tabItems_.size()) != count
            || static_cast<int>(tabButtons_.size()) != count
            || static_cast<int>(tabSlots_.size()) != count)
        {
            RefreshTabStrip();
            return;
        }

        // 先整理新顺序下的引用：标签栏子元素原地移动，不销毁任何按钮 / 标签。
        // 旧实现会在松开鼠标的同一调用栈里 ClearChildren + 重建全部按钮，
        // 此时 ZufyUI 窗口仍持有旧按钮的按下 / 悬停 / 捕获指针，内存被复用后会悬垂访问。
        std::vector<std::shared_ptr<ZufyUI::RowBox>> items;
        std::vector<std::shared_ptr<ZufyUI::Button>> buttons;
        std::vector<std::shared_ptr<int>> slots;
        items.reserve(order.size());
        buttons.reserve(order.size());
        slots.reserve(order.size());
        for (int index : order)
        {
            items.push_back(tabItems_[static_cast<size_t>(index)]);
            buttons.push_back(tabButtons_[static_cast<size_t>(index)]);
            slots.push_back(tabSlots_[static_cast<size_t>(index)]);
        }

        for (int slot = 0; slot < count; ++slot)
        {
            tabBar_->RefreshChildren();
            const std::vector<ZufyUI::UIElement*>& children = tabBar_->GetChildren();
            const ZufyUI::UIElement* wanted = items[static_cast<size_t>(slot)].get();
            int from = -1;
            const int limit = std::min(count, static_cast<int>(children.size()));
            for (int index = slot; index < limit; ++index)
            {
                if (children[static_cast<size_t>(index)] == wanted)
                {
                    from = index;
                    break;
                }
            }
            if (from > slot)
            {
                tabBar_->MoveChild(from, slot);
            }
        }

        std::vector<TextDocument> reordered;
        reordered.reserve(order.size());
        for (int index : order)
        {
            reordered.push_back(std::move(documents_[static_cast<size_t>(index)]));
        }

        const int newActive = taborder::slotOf(order, activeIndex_);
        documents_ = std::move(reordered);
        activeIndex_ = newActive;
        SyncTabIndices();
        tabItems_ = std::move(items);
        tabButtons_ = std::move(buttons);
        tabSlots_ = std::move(slots);
        for (int slot = 0; slot < count; ++slot)
        {
            *tabSlots_[static_cast<size_t>(slot)] = slot;
        }

        // 下标语义已变化：让排队中、尚未执行的标签切换请求自动作废。
        ++documentEpoch_;
        pendingTabIndex_ = -1;
        tabBar_->SetDocumentCount(count);
        // 原地刷新选中样式（不重建按钮），再播放落位动画。
        UpdateTabStripSelection();
        if (static_cast<int>(landingOffsets.size()) == count)
        {
            tabBar_->PlayLanding(landingOffsets);
        }
        if (showSearchResults_)
        {
            RefreshGlobalSearchResults();
        }
        SaveSession();
    }

    void App::UpdateWindowTitle()
    {
        const TextDocument* document = ActiveDocument();
        if (document == nullptr)
        {
            window_.SetTitle(kAppTitle);
            return;
        }
        if (saveState_) saveState_->SetText(document->dirty ? L"● 未保存" :
            (document->path.empty() ? L"新建" : L"已保存"));
        std::wstring title = document->name;
        if (document->dirty)
        {
            title += L" ●";
        }
        title += L" - ";
        title += kAppTitle;
        window_.SetTitle(title);
    }

    void App::UpdateToolbarVisibility()
    {
        const TextDocument* document = ActiveDocument();
        const bool isMarkdownLike = document != nullptr
            && (document->language == TextLanguage::MARKDOWN
                || document->language == TextLanguage::PLAIN_TEXT);
        const bool isPlainText = document != nullptr
            && document->language == TextLanguage::PLAIN_TEXT;
        const bool isData = document != nullptr
            && (document->language == TextLanguage::JSON || document->language == TextLanguage::YAML);

        // 仅 Markdown 语义的排版按钮：TXT 与代码等格式不可用，直接隐藏避免占位。
        const std::shared_ptr<ZufyUI::Button> markdownOnlyButtons[] = {
            headingButton_, boldButton_, italicButton_, strikethroughButton_, linkButton_,
            textColorButton_, taskButton_, quoteButton_, codeButton_, footnoteButton_,
            insertCodeBlockButton_, insertMathButton_, insertMermaidButton_
        };
        for (const std::shared_ptr<ZufyUI::Button>& button : markdownOnlyButtons)
        {
            if (button)
            {
                button->SetVisible(isMarkdownLike && !isPlainText);
                button->SetEnabled(isMarkdownLike);
            }
        }

        // 列表与表格按钮：Markdown 与 TXT 可用；代码与数据文档不可用，直接隐藏。
        const std::shared_ptr<ZufyUI::Button> listButtons[] = {
            orderedButton_, bulletButton_, insertTableButton_
        };
        for (const std::shared_ptr<ZufyUI::Button>& button : listButtons)
        {
            if (button)
            {
                button->SetVisible(isMarkdownLike);
                button->SetEnabled(isMarkdownLike);
            }
        }

        if (settingsButton_)
        {
            // 所有类型均可从工具栏切换主题。
            settingsButton_->SetVisible(true);
        }

        if (formatButton_)
        {
            formatButton_->SetVisible(isData);
        }
        if (validateButton_)
        {
            validateButton_->SetVisible(isData);
        }
        toolbarDividerBeforeLists_->SetVisible(isMarkdownLike && !isPlainText);
        toolbarDividerBeforeInsert_->SetVisible(isMarkdownLike);
        toolbarDividerAfterHistory_->SetVisible(isMarkdownLike);
        if (toolbarDividerAfterFormat_)
        {
            // 格式化 / 校验整组隐藏时同步隐藏分隔线，避免残留占位。
            toolbarDividerAfterFormat_->SetVisible(isData);
        }
        const bool compact = compactTools_ || toolbarMode_ == 1;
        toolbarCard_->SetVisible(toolbarMode_ != 2);
        if (compact)
        {
            for (auto& button : { insertCodeBlockButton_, insertMathButton_, insertMermaidButton_,
                footnoteButton_, textColorButton_, quoteButton_, codeButton_ })
                button->SetVisible(false);
        }
        moreButton_->SetVisible(compact && isMarkdownLike && !isPlainText);
        if (issuesTab_) issuesTab_->SetVisible(isData);
        readingButton_->SetVisible(isMarkdownLike && !isPlainText);
        readingButton_->SetText(std::wstring(wysiwygEnabled_ ? L"所见即所得 " : L"阅读 ")
            + std::to_wstring(std::lround(previewFontSize_ * 100 / kPreviewFontSizeDefault)) + L"%");
    }

}
