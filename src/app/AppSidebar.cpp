#include "AppUi.h"
#include "AppTabWidgets.h"
#include "AppPreviewState.h"

namespace easypad
{
    void App::RebuildOutlineFromSource()
    {
        outlineEntries_.clear();
        outlineDocumentIndex_ = activeIndex_;
        const TextDocument* document = ActiveDocument();
        if (!document)
        {
            return;
        }
        for (const MarkdownHeading& heading : extractMarkdownHeadings(document->text))
        {
            OutlineEntry entry;
            entry.level = heading.level;
            entry.text = heading.text;
            entry.sourceLine = heading.line;
            entry.previewLine = -1;
            outlineEntries_.push_back(std::move(entry));
        }
    }

    bool App::IsOutlineCollapsed(int index) const
    {
        if (index < 0 || index >= static_cast<int>(outlineEntries_.size()))
        {
            return false;
        }
        const OutlineEntry& entry = outlineEntries_[static_cast<std::size_t>(index)];
        return outlineCollapsed_.count(
            std::to_wstring(entry.sourceLine) + L"|" + entry.text) > 0;
    }

    int App::ResolveVisibleOutlineEntry(int index) const
    {
        while (index >= 0 && index < static_cast<int>(outlineEntryVisible_.size())
            && !outlineEntryVisible_[static_cast<std::size_t>(index)])
        {
            index = index < static_cast<int>(outlineParent_.size())
                ? outlineParent_[static_cast<std::size_t>(index)] : -1;
        }
        return index >= 0 && index < static_cast<int>(outlineEntryVisible_.size())
            ? index : -1;
    }

    float App::OutlineSidebarTargetWidth() const
    {
        float total = workspaceRow_ ? workspaceRow_->GetArrangedRect().width : 0.0f;
        if (total <= 0.0f && workspace_)
        {
            total = workspace_->GetArrangedRect().width + 200.0f;
        }
        if (total <= 0.0f)
        {
            total = 1000.0f;
        }
        return std::max(160.0f, std::min(240.0f, total * 0.18f));
    }

    void App::RefreshOutline()
    {
        if (!outlineSidebar_ || !outlineList_)
        {
            return;
        }

        const bool previewVisible = previewCard_ && previewCard_->IsVisible();
        if (outlineDocumentIndex_ != activeIndex_ || !previewVisible)
        {
            RebuildOutlineFromSource();
        }
        if (!sidebarState_.IsVisible())
        {
            return;
        }
        outlineSidebar_->SetVisible(true);

        // 标题树：父级为最近一个层级更小的标题，供缩进与折叠使用。
        const std::size_t count = outlineEntries_.size();
        outlineParent_.assign(count, -1);
        outlineChildCount_.assign(count, 0);
        std::vector<int> stack;
        stack.reserve(8);
        for (std::size_t i = 0; i < count; ++i)
        {
            while (!stack.empty()
                && outlineEntries_[static_cast<std::size_t>(stack.back())].level
                    >= outlineEntries_[i].level)
            {
                stack.pop_back();
            }
            if (!stack.empty())
            {
                outlineParent_[i] = stack.back();
                ++outlineChildCount_[static_cast<std::size_t>(stack.back())];
            }
            stack.push_back(static_cast<int>(i));
        }

        // 仅标题结构（层级 / 文本 / 源码行）变化时重建大纲行控件。
        // 预览换行导致 previewLine 变化（如切换左侧边栏改变工作区宽度）时保留现有按钮，
        // 避免销毁正在悬浮或按下的展开按钮，导致收起/展开状态丢失或点击无响应。
        std::wstring signature;
        for (const OutlineEntry& entry : outlineEntries_)
        {
            signature += std::to_wstring(entry.level);
            signature += L'|';
            signature += entry.text;
            signature += L'|';
            signature += std::to_wstring(entry.sourceLine);
            signature += L'\n';
        }
        if (signature != outlineSignature_ || !outlineRowsValid_)
        {
            outlineSignature_ = std::move(signature);
            outlinePinnedIndex_ = -1;
            RebuildOutlineRows();
        }
        else
        {
            RefreshOutlineCollapseButton();
            StyleSidebarButtons();
        }
        if (sidebarState_.ActivePanel() == SidebarPanel::OUTLINE)
        {
            UpdateOutlineHighlight();
        }
    }

    void App::RefreshSidebar()
    {
        if (!outlineSidebar_ || !sidebarState_.IsVisible())
        {
            return;
        }
        RefreshOutline();
        if (sidebarState_.ActivePanel() == SidebarPanel::FUNCTIONS)
        {
            RefreshFunctionList();
        }
    }

    void App::RefreshFunctionList()
    {
        if (!functionList_ || !sidebarState_.IsVisible())
        {
            return;
        }
        const TextDocument* document = ActiveDocument();
        const std::string text = document != nullptr ? document->text : std::string();
        // 以长度 + FNV-1a 哈希判断源码是否变化；未变化时跳过重新扫描与重建。
        std::uint64_t hash = 1469598103934665603ull;
        for (const unsigned char ch : text)
        {
            hash ^= ch;
            hash *= 1099511628211ull;
        }
        const bool sourceChanged = functionDocumentIndex_ != activeIndex_
            || functionSourceLength_ != text.size() || functionSourceHash_ != hash
            || !functionRowsValid_;
        if (sourceChanged)
        {
            functionDocumentIndex_ = activeIndex_;
            functionSourceLength_ = text.size();
            functionSourceHash_ = hash;
            functions_.clear();
            if (document != nullptr)
            {
                functions_ = ExtractFunctions(text, document->language);
            }
            std::wstring signature;
            for (const FunctionEntry& entry : functions_)
            {
                signature += text::utf8ToWide(entry.name);
                signature += L'|';
                signature += std::to_wstring(entry.line);
                signature += L'\n';
            }
            if (signature != functionSignature_ || !functionRowsValid_)
            {
                functionSignature_ = std::move(signature);
                RebuildFunctionRows();
            }
            else
            {
                StyleSidebarButtons();
            }
        }
        UpdateFunctionHighlight();
    }

    void App::RebuildFunctionRows()
    {
        if (!functionList_)
        {
            return;
        }
        functionList_->ClearChildren();
        functionRows_.clear();
        functionRowEntries_.clear();

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        if (functions_.empty())
        {
            auto empty = std::make_shared<ZufyUI::Label>(L"当前文档没有可识别的函数");
            empty->SetFont(MakeFont(11.5f, false, false, fonts::Role::UI));
            empty->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            empty->SetHeight(48.0f);
            empty->SetAlignment(ZufyUI::Label::HAlign::Left, ZufyUI::Label::VAlign::Center);
            functionList_->AddChild(empty);
            functionRowsValid_ = true;
            return;
        }

        const std::size_t count = functions_.size();
        std::vector<std::vector<int>> children(count);
        std::vector<int> roots;
        for (std::size_t i = 0; i < count; ++i)
        {
            const int parent = functions_[i].parent;
            if (parent >= 0 && parent < static_cast<int>(count))
            {
                children[static_cast<std::size_t>(parent)].push_back(static_cast<int>(i));
            }
            else
            {
                roots.push_back(static_cast<int>(i));
            }
        }

        // 深度优先按层级顺序生成可见行；折叠的容器只显示自身，不展开子节点。
        std::function<void(int)> addRow = [&](int index)
        {
            const FunctionEntry& entry = functions_[static_cast<std::size_t>(index)];
            const bool hasChildren = !children[static_cast<std::size_t>(index)].empty();
            const bool expanded = hasChildren && functionCollapsed_.count(index) == 0;

            // 悬浮提示保留完整关键信息（名称 / 完整定义 / 参数 / 返回 / 行范围）。
            std::wstring paramsText;
            if (entry.structured)
            {
                if (entry.parameters.empty())
                {
                    paramsText = L"无";
                }
                else
                {
                    for (std::size_t k = 0; k < entry.parameters.size(); ++k)
                    {
                        if (k > 0)
                        {
                            paramsText += L"；";
                        }
                        const FunctionParameter& param = entry.parameters[k];
                        paramsText += text::utf8ToWide(param.name);
                        if (param.hasAnnotation)
                        {
                            paramsText += L": " + text::utf8ToWide(param.annotation);
                        }
                        if (param.hasDefault)
                        {
                            paramsText += L" = " + text::utf8ToWide(param.defaultValue);
                        }
                    }
                }
            }
            const std::wstring returnText = entry.hasReturnType
                ? text::utf8ToWide(entry.returnType) : std::wstring(L"未标注");
            const std::wstring definitionText = text::utf8ToWide(entry.signature);
            std::wstring tip = text::utf8ToWide(entry.name);
            if (!definitionText.empty())
            {
                tip += L"\n" + definitionText;
            }
            if (entry.structured)
            {
                tip += L"\n参数：" + paramsText + L"\n返回：" + returnText;
            }
            tip += L"\n第 " + std::to_wstring(entry.line + 1) + L" 行";
            if (entry.bodyEndLine > entry.line)
            {
                tip += L" - 第 " + std::to_wstring(entry.bodyEndLine + 1) + L" 行";
            }

            auto row = std::make_shared<SymbolRowElement>(index, entry.kind, entry.depth,
                hasChildren, expanded, text::utf8ToWide(entry.name));
            row->SetToolTip(tip);
            row->Connect(row->Activated, [this, index]()
            {
                OnFunctionClicked(index);
            });
            row->Connect(row->Toggled, [this, index]()
            {
                ToggleFunctionCollapsed(index);
            });
            functionList_->AddChild(row);
            functionRows_.push_back(row);
            functionRowEntries_.push_back(index);
            if (expanded)
            {
                for (const int child : children[static_cast<std::size_t>(index)])
                {
                    addRow(child);
                }
            }
        };
        for (const int root : roots)
        {
            addRow(root);
        }
        functionRowsValid_ = true;
        StyleSidebarButtons();
    }

    void App::ToggleFunctionCollapsed(int entryIndex)
    {
        if (entryIndex < 0 || entryIndex >= static_cast<int>(functions_.size()))
        {
            return;
        }
        if (functions_[static_cast<std::size_t>(entryIndex)].childCount <= 0)
        {
            return;
        }
        if (functionCollapsed_.count(entryIndex) > 0)
        {
            functionCollapsed_.erase(entryIndex);
        }
        else
        {
            functionCollapsed_.insert(entryIndex);
        }
        RebuildFunctionRows();
        UpdateFunctionHighlight();
    }

    void App::UpdateSidebarHighlight()
    {
        if (!sidebarState_.IsVisible())
        {
            return;
        }
        if (sidebarState_.ActivePanel() == SidebarPanel::FUNCTIONS)
        {
            UpdateFunctionHighlight();
        }
        else
        {
            UpdateOutlineHighlight();
        }
    }

    void App::UpdateFunctionHighlight()
    {
        if (functions_.empty() || functionRows_.empty() || !editor_)
        {
            return;
        }
        const int cursorLine = editor_->GetCursorLine() - 1;   // 转为 0 基源码行号
        int current = -1;
        int bestDepth = -1;
        for (std::size_t i = 0; i < functions_.size(); ++i)
        {
            const FunctionEntry& entry = functions_[i];
            if (cursorLine >= entry.line && cursorLine <= entry.bodyEndLine
                && entry.depth > bestDepth)
            {
                current = static_cast<int>(i);
                bestDepth = entry.depth;
            }
        }
        // 当前符号位于已折叠容器内时，高亮其最近的可见祖先。
        const auto isVisibleRow = [this](int index)
        {
            return std::find(functionRowEntries_.begin(), functionRowEntries_.end(), index)
                != functionRowEntries_.end();
        };
        if (current >= 0 && !isVisibleRow(current))
        {
            int parent = functions_[static_cast<std::size_t>(current)].parent;
            while (parent >= 0 && !isVisibleRow(parent))
            {
                parent = functions_[static_cast<std::size_t>(parent)].parent;
            }
            current = parent;
        }
        if (current == functionCurrentIndex_)
        {
            return;
        }
        functionCurrentIndex_ = current;
        StyleSidebarButtons();
    }

    void App::OnFunctionClicked(int index)
    {
        if (index < 0 || index >= static_cast<int>(functions_.size()) || !editor_)
        {
            return;
        }
        editor_->GoToLine(functions_[static_cast<std::size_t>(index)].line, true);
        functionCurrentIndex_ = index;
        StyleSidebarButtons();
    }

    void App::RebuildOutlineRows()
    {
        if (!outlineList_)
        {
            return;
        }
        outlineList_->ClearChildren();
        outlineButtons_.clear();
        outlineExpanders_.clear();
        outlineRowEntries_.clear();
        outlineCount_->SetText(outlineEntries_.empty() ? L"" :
            std::to_wstring(outlineEntries_.size()) + L" 个标题");

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        if (outlineEntries_.empty())
        {
            auto empty = std::make_shared<ZufyUI::Label>(L"当前文档没有标题");
            empty->SetFont(MakeFont(11.5f, false, false, fonts::Role::UI));
            empty->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            empty->SetHeight(48.0f);
            empty->SetAlignment(ZufyUI::Label::HAlign::Left, ZufyUI::Label::VAlign::Center);
            outlineList_->AddChild(empty);
            if (outlineCollapseAllButton_)
            {
                outlineCollapseAllButton_->SetVisible(false);
            }
            outlineRowsValid_ = true;
            outlineCurrentIndex_ = -1;
            return;
        }

        // 重新计算可见性：任一祖先折叠时该条目不渲染。
        outlineEntryVisible_.assign(outlineEntries_.size(), true);
        for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
        {
            for (int p = outlineParent_[i]; p >= 0;
                p = outlineParent_[static_cast<std::size_t>(p)])
            {
                if (IsOutlineCollapsed(p))
                {
                    outlineEntryVisible_[i] = false;
                    break;
                }
            }
        }

        bool hasChildren = false;
        bool allCollapsed = true;
        for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
        {
            if (outlineChildCount_[i] <= 0)
            {
                continue;
            }
            hasChildren = true;
            if (!IsOutlineCollapsed(static_cast<int>(i)))
            {
                allCollapsed = false;
            }
        }

        for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
        {
            if (!outlineEntryVisible_[i])
            {
                continue;
            }
            const OutlineEntry& entry = outlineEntries_[i];
            const float rowHeight = entry.level <= 2 ? 31.0f : 27.0f;

            auto row = std::make_shared<ZufyUI::RowBox>();
            row->SetSpacing(3.0f);
            row->SetFillWidth(true);
            row->SetHeight(rowHeight);

            auto indent = std::make_shared<ZufyUI::Label>(L"");
            indent->SetWidth(static_cast<float>(std::max(0, entry.level - 1)) * 10.0f);
            indent->SetHeight(1.0f);
            row->AddChild(indent);

            std::shared_ptr<OutlineToggleButton> expander;
            if (outlineChildCount_[i] > 0)
            {
                const int index = static_cast<int>(i);
                expander = std::make_shared<OutlineToggleButton>(16.0f, rowHeight,
                    !IsOutlineCollapsed(index), L"", 10.0f);
                expander->Connect(expander->Clicked, [this, index]()
                {
                    ToggleOutlineExpanded(index);
                });
            }
            else
            {
                auto spacer = std::make_shared<ZufyUI::Label>(L"");
                spacer->SetWidth(16.0f);
                spacer->SetHeight(1.0f);
                row->AddChild(spacer);
            }
            if (expander)
            {
                row->AddChild(expander);
            }

            auto button = std::make_shared<ZufyUI::Button>(entry.text);
            button->SetAutoSizeToText(false);
            button->SetFillWidth(true);
            button->SetHorizontalStretchWeight(1.0f);
            button->SetHeight(rowHeight);
            button->SetCornerRadius(6.0f);
            button->SetPadding(6.0f);
            button->SetTextAlignment(ZufyUI::Label::HAlign::Left);
            button->SetFont(MakeFont(entry.level <= 2 ? 13.0f : 12.5f,
                entry.level == 1, false, fonts::Role::UI));
            button->SetToolTip(entry.text);
            ApplyHoverTiming(button);
            const int index = static_cast<int>(i);
            button->Connect(button->Clicked, [this, index]()
            {
                OnOutlineHeadingClicked(index);
            });
            row->AddChild(button);

            outlineList_->AddChild(row);
            outlineRowEntries_.push_back(static_cast<int>(i));
            outlineButtons_.push_back(std::move(button));
            outlineExpanders_.push_back(std::move(expander));
        }

        if (outlineCollapseAllButton_)
        {
            outlineCollapseAllButton_->SetVisible(hasChildren);
            outlineCollapseAllButton_->SetText(allCollapsed ? L"展开" : L"收起");
        }
        outlineRowsValid_ = true;
        outlinePinnedIndex_ = -1;
        outlineCurrentIndex_ = -2;
        StyleSidebarButtons();
    }

    void App::RefreshOutlineCollapseButton()
    {
        if (!outlineCollapseAllButton_)
        {
            return;
        }
        bool hasChildren = false;
        bool allCollapsed = true;
        for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
        {
            if (i >= outlineChildCount_.size() || outlineChildCount_[i] <= 0)
            {
                continue;
            }
            hasChildren = true;
            if (!IsOutlineCollapsed(static_cast<int>(i)))
            {
                allCollapsed = false;
            }
        }
        outlineCollapseAllButton_->SetVisible(hasChildren);
        outlineCollapseAllButton_->SetText(allCollapsed ? L"展开" : L"收起");
        outlineCollapseAllButton_->RequestRepaint();
    }

    void App::ToggleOutlineExpanded(int index)
    {
        if (index < 0 || index >= static_cast<int>(outlineEntries_.size())
            || index >= static_cast<int>(outlineChildCount_.size())
            || outlineChildCount_[static_cast<std::size_t>(index)] <= 0)
        {
            return;
        }
        const OutlineEntry& entry = outlineEntries_[static_cast<std::size_t>(index)];
        const std::wstring key = std::to_wstring(entry.sourceLine) + L"|" + entry.text;
        if (outlineCollapsed_.erase(key) == 0)
        {
            outlineCollapsed_.insert(key);
        }
        RebuildOutlineRows();
        UpdateOutlineHighlight();
    }

    void App::SetAllOutlineCollapsed(bool collapse)
    {
        for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
        {
            if (i >= outlineChildCount_.size() || outlineChildCount_[i] <= 0)
            {
                continue;
            }
            const OutlineEntry& entry = outlineEntries_[i];
            const std::wstring key = std::to_wstring(entry.sourceLine) + L"|" + entry.text;
            if (collapse)
            {
                outlineCollapsed_.insert(key);
            }
            else
            {
                outlineCollapsed_.erase(key);
            }
        }
        RebuildOutlineRows();
        UpdateOutlineHighlight();
    }

    void App::StyleSidebarButtons()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
        const ZufyUI::Color text = theme.Get(ZufyUI::ThemeRole::Text);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
        auto mix = [](const ZufyUI::Color& a, const ZufyUI::Color& b, float t)
        {
            return ZufyUI::Color(
                a.r + (b.r - a.r) * t,
                a.g + (b.g - a.g) * t,
                a.b + (b.b - a.b) * t,
                a.a + (b.a - a.a) * t);
        };
        const ZufyUI::Color transparent(0.0f, 0.0f, 0.0f, 0.0f);
        const ZufyUI::Color hover = mix(surface, text, 0.10f);
        const ZufyUI::Color pressed = mix(surface, text, 0.16f);

        // 功能按钮组（大纲 / 函数列表）与展开按钮：自绘控件直接读取当前主题色。
        if (sidebarTabOutline_)
        {
            sidebarTabOutline_->SetCurrent(sidebarState_.ActivePanel() == SidebarPanel::OUTLINE);
            sidebarTabOutline_->RequestRepaint();
        }
        if (sidebarTabFunctions_)
        {
            sidebarTabFunctions_->SetCurrent(sidebarState_.ActivePanel() == SidebarPanel::FUNCTIONS);
            sidebarTabFunctions_->RequestRepaint();
        }
        if (outlineCollapseAllButton_)
        {
            outlineCollapseAllButton_->RequestRepaint();
        }
        if (outlineCloseButton_)
        {
            outlineCloseButton_->SetColors(transparent, hover, pressed);
            outlineCloseButton_->SetTextColor(secondary);
        }

        for (std::size_t row = 0; row < outlineButtons_.size(); ++row)
        {
            const bool current = row < outlineRowEntries_.size()
                && outlineRowEntries_[row] == outlineCurrentIndex_;
            const ZufyUI::Color normal = current
                ? ZufyUI::Color(accent.r, accent.g, accent.b, 0.14f) : transparent;
            const ZufyUI::Color rowHover = current
                ? ZufyUI::Color(accent.r, accent.g, accent.b, 0.22f) : hover;
            const ZufyUI::Color rowPressed = current
                ? ZufyUI::Color(accent.r, accent.g, accent.b, 0.30f) : pressed;
            outlineButtons_[row]->SetColors(normal, rowHover, rowPressed);
            outlineButtons_[row]->SetTextColor(current ? GetUiPalette().accentText : secondary);

            if (row < outlineExpanders_.size() && outlineExpanders_[row])
            {
                outlineExpanders_[row]->SetCurrent(current);
                outlineExpanders_[row]->RequestRepaint();
            }
        }

        for (std::size_t row = 0; row < functionRows_.size(); ++row)
        {
            if (!functionRows_[row])
            {
                continue;
            }
            const bool current = row < functionRowEntries_.size()
                && functionRowEntries_[row] == functionCurrentIndex_;
            functionRows_[row]->SetCurrent(current);
            functionRows_[row]->RequestRepaint();
        }
        UpdateSidebarToggleVisual();
    }

    void App::UpdateOutlineHighlight()
    {
        if (!outlineSidebar_ || !outlineSidebar_->IsVisible() || outlineEntries_.empty()
            || outlineRowEntries_.empty())
        {
            return;
        }
        const bool previewVisible = previewCard_ && previewCard_->IsVisible() && previewEdit_;
        // 点击的章节若已到文档末尾、无法滚动到顶部，保持点击项高亮直到用户再次滚动。
        if (outlinePinnedIndex_ >= 0 && previewVisible)
        {
            if (std::abs(previewEdit_->GetScrollOffsetY() - outlinePinnedOffset_) < 0.5f)
            {
                const int pinned = ResolveVisibleOutlineEntry(outlinePinnedIndex_);
                if (pinned != outlineCurrentIndex_)
                {
                    outlineCurrentIndex_ = pinned;
                    StyleSidebarButtons();
                }
                return;
            }
            outlinePinnedIndex_ = -1;
        }

        int current = -1;
        if (previewVisible)
        {
            const int topLine = previewEdit_->GetTopVisibleLineIndex();
            for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
            {
                if (outlineEntries_[i].previewLine >= 0 && outlineEntries_[i].previewLine <= topLine)
                {
                    current = static_cast<int>(i);
                }
                else if (outlineEntries_[i].previewLine > topLine)
                {
                    break;
                }
            }
        }
        else if (editor_)
        {
            const int topLine = editor_->GetTopVisibleLine();
            for (std::size_t i = 0; i < outlineEntries_.size(); ++i)
            {
                if (outlineEntries_[i].sourceLine <= topLine)
                {
                    current = static_cast<int>(i);
                }
                else
                {
                    break;
                }
            }
        }
        current = ResolveVisibleOutlineEntry(current);
        if (current == outlineCurrentIndex_)
        {
            return;
        }
        outlineCurrentIndex_ = current;
        StyleSidebarButtons();
    }

    void App::OnOutlineHeadingClicked(int index)
    {
        if (index < 0 || index >= static_cast<int>(outlineEntries_.size()))
        {
            return;
        }
        // 懒加载预览：目标标题所在分块尚未加载时，按顺序追加分块直到该标题可用。
        if (previewLazy_ && previewLazy_->active && previewEdit_ && previewCard_
            && previewCard_->IsVisible() && outlineEntries_[static_cast<std::size_t>(index)].previewLine < 0)
        {
            while (index < static_cast<int>(outlineEntries_.size())
                && outlineEntries_[static_cast<std::size_t>(index)].previewLine < 0
                && previewLazy_->nextChunk < previewLazy_->ranges.size())
            {
                if (!AppendNextPreviewChunk())
                {
                    break;
                }
            }
            RefreshSidebar();
        }
        if (index >= static_cast<int>(outlineEntries_.size()))
        {
            return;
        }
        const OutlineEntry entry = outlineEntries_[static_cast<std::size_t>(index)];
        if (editor_ && entry.sourceLine >= 0)
        {
            editor_->SetTopVisibleLine(entry.sourceLine);
        }
        if (previewEdit_ && previewCard_ && previewCard_->IsVisible() && entry.previewLine >= 0)
        {
            // 顶部精确对齐标题行：偏移早一像素都会被判定为上一个章节。
            previewEdit_->SnapScrollOffsetY(
                previewEdit_->GetLineTopOffsetY(entry.previewLine));
            outlinePinnedIndex_ = index;
            outlinePinnedOffset_ = previewEdit_->GetScrollOffsetY();
        }
        else
        {
            outlinePinnedIndex_ = -1;
        }
        splitScrollRatioValid_ = false;
        UpdateOutlineHighlight();
    }

    void App::SetSidebarVisible(bool visible, bool animate)
    {
        animate = animate && UiMotionEnabled();
        sidebarState_.SetVisible(visible);
        if (outlineSidebarMenuItem_)
        {
            outlineSidebarMenuItem_->checked = visible;
        }
        UpdateSidebarToggleVisual();
        if (!outlineSidebar_)
        {
            return;
        }
        auto* sidebar = static_cast<OutlineSidebar*>(outlineSidebar_.get());
        if (visible)
        {
            UpdateSidebarTabs();
            if (sidebarPanelHost_)
            {
                sidebarPanelHost_->SwitchTo(static_cast<int>(sidebarState_.ActivePanel()), false);
            }
            RefreshSidebar();
            const float target = OutlineSidebarTargetWidth();
            if (animate)
            {
                if (!sidebar->IsVisible() || sidebar->GetWidth() <= 1.0f)
                {
                    sidebar->SetWidth(0.0f);
                    sidebar->SetVisible(true);
                    ApplySplitRatio();
                }
                sidebar->AnimateWidthTo(target, false);
            }
            else
            {
                sidebar->SetVisible(true);
                sidebar->SetWidth(target);
                ApplySplitRatio();
            }
        }
        else if (animate && sidebar->IsVisible())
        {
            // 点击关闭后先快速收拢宽度，动画结束再真正隐藏。
            sidebar->AnimateWidthTo(0.0f, true);
        }
        else
        {
            sidebar->SetWidth(0.0f);
            sidebar->SetVisible(false);
            ApplySplitRatio();
        }
    }

    void App::ToggleSidebar()
    {
        SetSidebarVisible(!sidebarState_.IsVisible());
    }

    void App::SetSidebarPanel(SidebarPanel panel, bool animate)
    {
        const bool changed = sidebarState_.SetPanel(panel);
        UpdateSidebarTabs();
        if (sidebarPanelHost_)
        {
            sidebarPanelHost_->SwitchTo(static_cast<int>(panel), animate && changed && UiMotionEnabled());
        }
        if (changed)
        {
            functionCurrentIndex_ = -1;
            RefreshSidebar();
            UpdateSidebarHighlight();
        }
    }

    void App::UpdateSidebarTabs()
    {
        if (sidebarTabOutline_)
        {
            sidebarTabOutline_->SetCurrent(sidebarState_.ActivePanel() == SidebarPanel::OUTLINE);
        }
        if (sidebarTabFunctions_)
        {
            sidebarTabFunctions_->SetCurrent(sidebarState_.ActivePanel() == SidebarPanel::FUNCTIONS);
        }
    }

    void App::UpdateSidebarToggleVisual()
    {
        const auto& p = GetUiPalette();
        const auto style = [&](const std::shared_ptr<ZufyUI::Button>& button, bool open)
        {
            if (button) button->SetColors(open ? p.selected : Transparent(),
                ZufyUI::Color::Lerp(p.surface, p.accent, 0.18f),
                ZufyUI::Color::Lerp(p.surface, p.accent, 0.24f));
        };
        style(sidebarToggleButton_, sidebarState_.IsVisible());
        style(recentSidebarToggleButton_, recentSidebarExpanded_);
        if (sidebarToggleIcon_)
        {
            sidebarToggleIcon_->SetActive(sidebarState_.IsVisible());
        }
        if (recentSidebarToggleIcon_)
        {
            recentSidebarToggleIcon_->SetActive(recentSidebarExpanded_);
        }
    }

    float App::RecentSidebarTargetWidth() const
    {
        return recentSidebarExpanded_ ? kRecentSidebarExpandedWidth : 0.0f;
    }

    void App::SetRecentSidebarExpanded(bool expanded, bool animate)
    {
        animate = animate && UiMotionEnabled();
        recentSidebarExpanded_ = expanded;
        if (recentSidebarMenuItem_)
        {
            recentSidebarMenuItem_->checked = expanded;
        }
        UpdateSidebarToggleVisual();
        if (!recentSidebar_)
        {
            return;
        }
        auto* sidebar = static_cast<OutlineSidebar*>(recentSidebar_.get());
        const float target = RecentSidebarTargetWidth();
        if (expanded)
        {
            RebuildRecentFileRows();
        }
        if (animate)
        {
            // 动画期间先隐藏内容避免窄宽度下溢出；展开完成由 onAnimationFinished 重新显示。
            if (recentExpandedColumn_)
            {
                recentExpandedColumn_->SetVisible(false);
            }
            sidebar->AnimateWidthTo(target, !expanded);
        }
        else
        {
            if (recentExpandedColumn_)
            {
                recentExpandedColumn_->SetVisible(expanded);
            }
            sidebar->SetWidth(target);
            sidebar->SetVisible(expanded);
            ApplySplitRatio();
        }
    }

    void App::ToggleRecentSidebar()
    {
        SetRecentSidebarExpanded(!recentSidebarExpanded_);
    }

    void App::RecordRecentFile(const std::wstring& path)
    {
        if (path.empty())
        {
            return;
        }
        std::wstring normalized = path;
        std::error_code error;
        const std::filesystem::path resolved =
            std::filesystem::absolute(std::filesystem::path(path), error);
        if (!error)
        {
            normalized = resolved.lexically_normal().wstring();
        }

        const bool unchanged = !recentFiles_.empty()
            && _wcsicmp(recentFiles_.front().c_str(), normalized.c_str()) == 0
            && std::none_of(recentFiles_.begin() + 1, recentFiles_.end(),
                [&normalized](const std::wstring& item)
                {
                    return _wcsicmp(item.c_str(), normalized.c_str()) == 0;
                });
        if (unchanged)
        {
            return;
        }

        recentFiles_.erase(std::remove_if(recentFiles_.begin(), recentFiles_.end(),
            [&normalized](const std::wstring& item)
            {
                return _wcsicmp(item.c_str(), normalized.c_str()) == 0;
            }), recentFiles_.end());
        recentFiles_.insert(recentFiles_.begin(), normalized);
        if (recentFiles_.size() > kRecentFilesMax)
        {
            recentFiles_.resize(kRecentFilesMax);
        }
        RebuildRecentFileRows();
        SaveSession();
    }

    void App::RebuildRecentFileRows()
    {
        if (!recentList_)
        {
            return;
        }
        recentList_->ClearChildren();
        recentFileButtons_.clear();
        recentEmptyLabel_.reset();

        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        if (recentFiles_.empty())
        {
            recentEmptyLabel_ = std::make_shared<ZufyUI::Label>(L"暂无历史文件");
            recentEmptyLabel_->SetFont(MakeFont(11.5f, false, false, fonts::Role::UI));
            recentEmptyLabel_->SetTextColor(theme.Get(ZufyUI::ThemeRole::TextSecondary));
            recentEmptyLabel_->SetHeight(48.0f);
            recentEmptyLabel_->SetAlignment(ZufyUI::Label::HAlign::Left, ZufyUI::Label::VAlign::Center);
            recentList_->AddChild(recentEmptyLabel_);
            return;
        }

        for (const std::wstring& path : recentFiles_)
        {
            std::wstring name = std::filesystem::path(path).filename().wstring();
            if (name.empty())
            {
                name = path;
            }
            auto button = std::make_shared<ZufyUI::Button>(name);
            button->SetIcon(ZufyUI::Icon::File, 14.0f);
            button->SetAutoSizeToText(false);
            button->SetFillWidth(true);
            button->SetHorizontalStretchWeight(1.0f);
            button->SetHeight(32.0f);
            button->SetCornerRadius(6.0f);
            button->SetPadding(6.0f);
            button->SetTextAlignment(ZufyUI::Label::HAlign::Left);
            button->SetFont(MakeFont(12.5f, false, false, fonts::Role::UI));
            button->SetToolTip(path);
            ApplyHoverTiming(button);
            const std::wstring target = path;
            button->Connect(button->Clicked, [this, target]()
            {
                OpenPath(target);
            });
            recentList_->AddChild(button);
            recentFileButtons_.push_back(std::move(button));
        }
        StyleRecentSidebarButtons();
    }

    void App::StyleRecentSidebarButtons()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
        const ZufyUI::Color text = theme.Get(ZufyUI::ThemeRole::Text);
        const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
        auto mix = [](const ZufyUI::Color& a, const ZufyUI::Color& b, float t)
        {
            return ZufyUI::Color(
                a.r + (b.r - a.r) * t,
                a.g + (b.g - a.g) * t,
                a.b + (b.b - a.b) * t,
                a.a + (b.a - a.a) * t);
        };
        const ZufyUI::Color transparent(0.0f, 0.0f, 0.0f, 0.0f);
        const ZufyUI::Color hover = mix(surface, text, 0.10f);
        const ZufyUI::Color pressed = mix(surface, text, 0.16f);

        if (recentTitleLabel_)
        {
            recentTitleLabel_->SetTextColor(text);
        }
        if (recentEmptyLabel_)
        {
            recentEmptyLabel_->SetTextColor(secondary);
        }
        if (recentCollapseButton_)
        {
            recentCollapseButton_->SetColors(transparent, hover, pressed);
            recentCollapseButton_->SetTextColor(secondary);
        }
        for (const std::shared_ptr<ZufyUI::Button>& button : recentFileButtons_)
        {
            button->SetColors(transparent, hover, pressed);
            button->SetTextColor(text);
            button->SetIconColor(secondary);
        }
    }

}
