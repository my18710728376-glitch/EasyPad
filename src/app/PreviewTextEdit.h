#pragma once

#include "AppPreviewTypes.h"

namespace easypad
{
    /** @brief 只读预览文本控件：正文在卡片内居中，纵向滚动条固定在卡片最右侧。 */
    class PreviewTextEdit final : public ZufyUI::TextEdit
    {
    public:
        std::function<void()> onCopyAll;
        std::function<void(std::size_t, std::size_t)> onDeleteImage;
        bool OnMouseWheel(float dx, float dy) override
        {
            UINT lines = 3;
            if (!(GetKeyState(VK_SHIFT) & 0x8000)
                && SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0))
            {
                if (!lines) return true;
                const float step = std::max(1.f, GetWheelScrollStep());
                dy *= lines == WHEEL_PAGESCROLL ? GetArrangedRect().height / step
                    : static_cast<float>(std::min<UINT>(lines, 100)) / 4.f;
            }
            return ZufyUI::TextEdit::OnMouseWheel(dx, dy);
        }

        void ShowCopyFeedback() { previewCopyFeedbackTimer_ = 1.6f; RequestRepaint(); }

        PreviewTextEdit()
        {
            // 正文区通过左右 margin 居中收窄，滚动条需越过正文边界贴到卡片最右侧显示，
            // 因此作为浮层（DrawAfterLayout）绘制，避免被子元素边界裁掉。
            SetVerticalScrollBarOverlay(true);
        }

        struct SearchMark
        {
            int line, column, length;
            bool current;
        };

        void SetSearchMarks(std::vector<SearchMark> marks, int firstLine = 0)
        {
            auto lock = GuardRender();
            if (firstLine == 0) searchMarks_ = std::move(marks);
            else
            {
                const auto start = std::lower_bound(searchMarks_.begin(), searchMarks_.end(), firstLine,
                    [](const SearchMark& mark, int line) { return mark.line < line; });
                searchMarks_.erase(start, searchMarks_.end());
                searchMarks_.insert(searchMarks_.end(), marks.begin(), marks.end());
            }
            RequestRepaint();
        }

        // 叠画在预览字形上，不重写富文本，不触发行内编辑或改变换行。
        void DrawSearchMarks(ID2D1RenderTarget* target)
        {
            if (searchMarks_.empty()) return;
            int first = 0, last = 0;
            GetVisibleLineRange(first, last);
            auto it = std::lower_bound(searchMarks_.begin(), searchMarks_.end(), first,
                [](const SearchMark& mark, int line) { return mark.line < line; });
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (FAILED(target->CreateSolidColorBrush(D2D1::ColorF(0xffc107, 0.32f),
                brush.GetAddressOf()))) return;
            for (; it != searchMarks_.end() && it->line <= last; ++it)
            {
                ZufyUI::Rect rect{};
                float spare = 0;
                if (!GetRichTextRangeRect(it->line, it->column, it->length, rect, spare)) continue;
                brush->SetColor(it->current ? D2D1::ColorF(0xff8400, 0.55f)
                                            : D2D1::ColorF(0xffd12b, 0.32f));
                target->FillRectangle(rect.ToD2D(), brush.Get());
            }
        }

        std::vector<SearchMark> searchMarks_;

        // 等待侧栏或窗口尺寸稳定后再重排 Markdown，浮层位置则每帧更新。
        std::function<void()> onWidthChanged;

        /** @brief 由窗口覆盖层绘制预览区右上角「复制」按钮，避免被正文区域裁剪。 */
        void DrawPreviewCopyOverlay(ID2D1RenderTarget* renderTarget)
        {
            DrawPreviewCopyButton(renderTarget);
        }

        /** @brief 内联卡片被按下（保持编辑态并把焦点还给源码编辑框）。 */
        std::function<void()> onInlineCardPressed;

        /** @brief 普通文本行内编辑期间点击编辑框外：请求宿主提交并退出。 */
        std::function<void()> onInlineLineEditDismiss;
        std::function<void(int, wchar_t)> onLineStartSlash;

        void OnChar(wchar_t ch) override
        {
            if (IsMarkdownSlash(ch) && !HasSelection() && GetCursorColumn() == 0 && onLineStartSlash)
            {
                onLineStartSlash(GetCursorLine(), ch);
                return;
            }
            ZufyUI::TextEdit::OnChar(ch);
        }

        /** @brief 点击代码块右上角「折叠 / 展开」按钮，参数为代码块 blockId。 */
        std::function<void(int)> onToggleCodeFold;

        /** @brief 单击表格单元格：tableId + row + column，由宿主进入单元格原地编辑。 */
        std::function<void(int, int, int)> onTableCellClicked;

        /** @brief 单元格编辑期间点击编辑框外：请求宿主提交并退出单元格编辑。 */
        std::function<void()> onTableCellEditCommitRequested;

        /** @brief 挂载表格单元格编辑框子控件。 */
        void SetCellEditor(std::shared_ptr<ZufyUI::TextEdit> editor)
        {
            auto _rg = GuardRender();
            cellEditor_ = std::move(editor);
            if (cellEditor_)
            {
                cellEditor_->SetParent(this);
                cellEditor_->SetVisible(false);
                if (GetWindow() != nullptr)
                {
                    cellEditor_->AttachWindowRecursive(GetWindow());
                }
            }
            MarkChildrenDirty();
            RefreshChildren();
        }

        /** @brief 进入单元格编辑：记录目标单元格并显示覆盖在单元格上方的编辑框。 */
        void BeginCellEdit(int tableId, int row, int column)
        {
            auto _rg = GuardRender();
            cellEditTableId_ = tableId;
            cellEditRow_ = row;
            cellEditColumn_ = column;
            lastCellEditorRect_ = {};
            ClearTableSelection();
            if (cellEditor_)
            {
                cellEditor_->SetVisible(true);
            }
            ZufyUI::Rect cell;
            bool header = false;
            if (TableCellRectForEdit(tableId, row, column, cell, header))
                EnsureEditRectVisible(cell);
            ArrangeCellEditor();
            RequestRepaint();
        }

        /** @brief 退出单元格编辑并隐藏覆盖编辑框（预览内容由宿主决定是否重建）。 */
        void ClearCellEdit()
        {
            auto _rg = GuardRender();
            cellEditTableId_ = -1;
            cellEditRow_ = 0;
            cellEditColumn_ = 0;
            lastCellEditorRect_ = {};
            if (cellEditor_)
            {
                cellEditor_->SetVisible(false);
            }
            RequestRepaint();
        }

        bool IsCellEditActive() const { return cellEditTableId_ >= 0; }
        bool IsInlineLineEditActive() const { return inlineLineEditActive_; }
        /** @brief 让当前行内编辑框在预览视口中保持可见（供宿主键盘导航切换后调用）。 */
        void EnsureInlineEditorVisible() { EnsureInlineLineEditVisible(); }

        int ClickedGlyph() const { return clickedGlyph_; }

        /** @brief 鼠标按下时暂缓 Clicked，供拖选文本与单击进入编辑区分；返回 true 表示本次 Clicked 已暂缓。 */
        bool ConsumeDeferredClick(int pos)
        {
            if (!deferClickUntilRelease_) return false;
            deferredClickPos_ = pos;
            return true;
        }

        /** @brief 预览表格的单元格矩形选区（含表头，行列闭区间）。 */
        struct CellRangeSelection
        {
            int tableId = -1;
            int firstRow = 0, lastRow = -1;
            int firstColumn = 0, lastColumn = -1;
            bool Empty() const
            {
                return tableId < 0 || lastRow < firstRow || lastColumn < firstColumn;
            }
        };
        const CellRangeSelection& GetCellRangeSelection() const { return cellRangeSelection_; }
        void ClearCellRangeSelection()
        {
            if (cellRangeSelection_.Empty()) return;
            cellRangeSelection_ = CellRangeSelection{};
            RequestRepaint();
        }

        bool BeginInlineSpanEdit(int line, int column, int length, const ZufyUI::TextRun& run,
            bool unchangedPlain)
        {
            auto _rg = GuardRender();
            ZufyUI::Rect original;
            float spare = 0.0f;
            if (!inlineEditor_ || !GetRichTextRangeRect(line, column, length, original, spare))
                return false;
            inlineLineEditActive_ = inlineLineEditSpanMode_ = true;
            inlineLineEditFirst_ = line;
            inlineRange_ = { static_cast<UINT32>(column), static_cast<UINT32>(length) };
            inlineOriginalWidth_ = original.width;
            inlineMaxWidth_ = original.width + std::max(0.0f, spare - 12.0f);
            inlineEditor_->SetBaseFont(run.font);
            inlineEditor_->SetTextColor(run.color);
            inlineEditor_->SetCursorColor(run.color);
            inlineEditor_->SetInlineRowHeight(original.height);
            inlineEditor_->SetVisible(true);
            SetInlineSpanWidth(unchangedPlain ? original.width
                : MeasurePreviewTextWidth(inlineEditor_->GetText(), run.font));
            return true;
        }

        void UpdateInlineEditLayout()
        {
            auto _rg = GuardRender();
            if (!inlineLineEditActive_ || !inlineEditor_) return;
            if (inlineEditor_->LineCount() > 1)
                SetInlineEditHeight(inlineLineEditFirst_, inlineEditor_->GetContentHeight());
            else
                SetInlineEditHeight(-1, 0.0f);
            if (!inlineLineEditSpanMode_)
            {
                ArrangeInlineEditor();
                EnsureInlineLineEditVisible();
                return;
            }
            // 按最长视觉行计算宽度，避免多行文本把换行符计入宽度。
            const std::wstring text = inlineEditor_->GetText();
            const ZufyUI::FontSpec font = inlineEditor_->GetBaseFont();
            float desired = 0.0f;
            for (std::size_t start = 0; start <= text.size();)
            {
                const std::size_t newline = text.find(L'\n', start);
                const std::size_t length = (newline == std::wstring::npos
                    ? text.size() : newline) - start;
                desired = std::max(desired,
                    MeasurePreviewTextWidth(text.substr(start, length), font));
                if (newline == std::wstring::npos)
                {
                    break;
                }
                start = newline + 1;
            }
            if (desired >= inlineMaxWidth_ && inlineWidth_ == inlineMaxWidth_)
            {
                // 宽度已达上限时仍要响应 Enter 新增行带来的高度变化。
                lastInlineEditorRect_ = {};
                ArrangeInlineEditor();
                EnsureInlineLineEditVisible();
                RequestRepaint();
                return;
            }
            SetInlineSpanWidth(desired);
            EnsureInlineLineEditVisible();
        }

        void SetInlineSpanWidth(float desired)
        {
            inlineWidth_ = std::max(1.0f, std::min(desired, inlineMaxWidth_));
            const auto slot = Microsoft::WRL::Make<InlineTextSlot>(inlineWidth_);
            SetRichInlineObject(inlineLineEditFirst_, inlineRange_, slot.Get());
            lastInlineEditorRect_ = {};
            ArrangeInlineEditor();
            inlineEditor_->EnsureCursorVisible();
            RequestRepaint();
        }

        /** @brief 计算指定预览行行首标记前缀（列表符号 / 引用缩进 / 任务复选框）的像素宽度。 */
        float InlineLinePrefixWidth(int line) const
        {
            float width = 0.0f;
            for (const ZufyUI::TextRun& run : GetRichLineRuns(line))
            {
                if (run.markerPrefix || run.taskCheckbox)
                {
                    width += MeasurePreviewTextWidth(run.text, run.font);
                    continue;
                }
                bool allSpace = !run.text.empty();
                for (wchar_t ch : run.text)
                {
                    if (ch != L' ' && ch != L'\t' && ch != L'\u3000')
                    {
                        allSpace = false;
                        break;
                    }
                }
                if (!allSpace)
                {
                    break;
                }
                width += MeasurePreviewTextWidth(run.text, run.font);
            }
            return width;
        }

        /** @brief 在指定预览行范围上显示无卡片包装的普通文本行内编辑框。 */
        void BeginInlineLineEdit(int firstLine, int lastLine, float leftInset, float rightInset = 0.0f)
        {
            auto _rg = GuardRender();
            inlineLineEditActive_ = true;
            inlineLineEditFirst_ = firstLine;
            inlineLineEditLast_ = lastLine;
            inlineLineEditInset_ = std::max(0.0f, leftInset);
            inlineLineEditRightInset_ = std::max(0.0f, rightInset);
            lastInlineEditorRect_ = {};
            if (inlineEditor_)
            {
                inlineEditor_->SetVisible(true);
            }
            ArrangeInlineEditor();
            EnsureInlineLineEditVisible();
            RequestRepaint();
        }

        /** @brief 退出普通文本行内编辑并隐藏覆盖编辑框。 */
        void ClearInlineLineEdit()
        {
            auto _rg = GuardRender();
            if (!inlineLineEditActive_)
            {
                return;
            }
            inlineLineEditActive_ = false;
            SetInlineEditHeight(-1, 0.0f);
            inlineLineEditFirst_ = 0;
            inlineLineEditLast_ = 0;
            inlineLineEditInset_ = 0.0f;
            inlineLineEditRightInset_ = 0.0f;
            inlineLineEditSpanMode_ = false;
            SetRichInlineObject(-1, {}, nullptr);
            if (inlineEditor_) inlineEditor_->SetInlineRowHeight(0.0f);
            lastInlineEditorRect_ = {};
            if (inlineEditor_ && !inlineCardPresent_)
            {
                inlineEditor_->SetVisible(false);
            }
            RequestRepaint();
        }

        /** @brief 让单元格编辑框跟随表格单元格位置与滚动偏移。 */
        void ArrangeCellEditor()
        {
            if (!cellEditor_ || cellEditTableId_ < 0)
            {
                return;
            }
            ZufyUI::Rect cellRect;
            bool header = false;
            if (!TableCellRectForEdit(cellEditTableId_, cellEditRow_, cellEditColumn_,
                    cellRect, header))
            {
                return;
            }
            const ZufyUI::Rect target(cellRect.x + 5.0f, cellRect.y + 4.0f,
                std::max(20.0f, cellRect.width - 10.0f), std::max(20.0f, cellRect.height - 8.0f));
            if (std::fabs(target.x - lastCellEditorRect_.x) < 0.25f
                && std::fabs(target.y - lastCellEditorRect_.y) < 0.25f
                && std::fabs(target.width - lastCellEditorRect_.width) < 0.25f
                && std::fabs(target.height - lastCellEditorRect_.height) < 0.25f)
            {
                return;
            }
            lastCellEditorRect_ = target;
            cellEditor_->Arrange(target);
        }

        /** @brief 挂载内联源码编辑框子控件。 */
        void SetInlineEditor(std::shared_ptr<ZufyUI::TextEdit> editor)
        {
            auto _rg = GuardRender();
            inlineEditor_ = std::move(editor);
            if (inlineEditor_)
            {
                inlineEditor_->SetParent(this);
                inlineEditor_->SetVisible(false);
                if (GetWindow() != nullptr)
                {
                    inlineEditor_->AttachWindowRecursive(GetWindow());
                }
            }
            MarkChildrenDirty();
            RefreshChildren();
        }

        /** @brief 设置当前活动的内联编辑卡片；不重置已经就位的源码编辑框内容。 */
        void SetInlineCard(PreviewInlineCard card, std::wstring source)
        {
            auto _rg = GuardRender();
            inlineLineEditActive_ = false;
            inlineLineEditSpanMode_ = false;
            SetRichInlineObject(-1, {}, nullptr);
            if (inlineEditor_) inlineEditor_->SetInlineRowHeight(0.0f);
            inlineCard_ = std::move(card);
            inlineCardPresent_ = inlineCard_.line >= 0;
            inlineSourceText_ = std::move(source);
            hoveredInlineCopy_ = false;
            inlineCopyFeedbackTimer_ = 0.0f;
            if (inlineEditor_)
            {
                inlineEditor_->SetVisible(inlineCard_.line >= 0);
            }
            ArrangeInlineEditor();
            RequestRepaint();
        }

        /** @brief 清除内联卡片并隐藏源码编辑框。 */
        void ClearInlineCard()
        {
            auto _rg = GuardRender();
            inlineCard_ = PreviewInlineCard{};
            inlineCardPresent_ = false;
            inlineSourceText_.clear();
            hoveredInlineCopy_ = false;
            inlineCopyFeedbackTimer_ = 0.0f;
            if (!inlineLineEditActive_)
            {
                lastInlineEditorRect_ = {};
                if (inlineEditor_)
                {
                    inlineEditor_->SetVisible(false);
                }
            }
            RequestRepaint();
        }

        /** @brief 源码草稿变化：更新实时预览内容与卡片高度，保持编辑框内容与焦点。 */
        void UpdateInlineCard(const PreviewInlineCard& card, const std::wstring& source)
        {
            auto _rg = GuardRender();
            inlineCard_ = card;
            inlineCardPresent_ = card.line >= 0;
            inlineSourceText_ = source;
            if (card.line >= 0 && card.line < static_cast<int>(richMinHeights_.size()))
            {
                const float target = card.height + kInlineCardLinePad * 2.0f;
                if (std::fabs(richMinHeights_[static_cast<std::size_t>(card.line)] - target) > 0.05f)
                {
                    richMinHeights_[static_cast<std::size_t>(card.line)] = target;
                    ZufyUI::TextEdit::SetRichLineMinHeights(richMinHeights_);
                }
            }
            ArrangeInlineEditor();
            RequestRepaint();
        }

        /** @brief 保存并下发预览富文本最小行高，同时保留副本供卡片高度动态更新。 */
        void SetLineMinHeights(std::vector<float> heights)
        {
            richMinHeights_ = heights;
            ZufyUI::TextEdit::SetRichLineMinHeights(std::move(heights));
        }

        /** @brief 滚动预览使当前内联卡片完整可见，避免展开的实时预览落在窗口下方。 */
        void EnsureInlineCardVisible()
        {
            if (!inlineCardPresent_ || inlineCard_.line < 0 || inlineCard_.height <= 0.0f)
            {
                return;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            if (area.height <= 1.0f)
            {
                return;
            }
            const ZufyUI::Rect card = InlineCardClientRect();
            constexpr float margin = 12.0f;
            float delta = 0.0f;
            if (card.height >= area.height - margin * 2.0f)
            {
                // 卡片本身高于视口：优先让源码编辑区停在视口顶部。
                delta = card.y - (area.y + margin);
            }
            else if (card.y < area.y + margin)
            {
                delta = card.y - (area.y + margin);
            }
            else if (card.y + card.height > area.y + area.height - margin)
            {
                delta = card.y + card.height - (area.y + area.height - margin);
            }
            if (std::fabs(delta) > 0.5f)
            {
                SnapScrollOffsetY(std::max(0.0f, GetScrollOffsetY() + delta));
            }
        }

        /** @brief 点击是否落在当前内联卡片（含源码编辑区与渲染预览区）范围内。 */
        bool IsPointInInlineCard(float x, float y)
        {
            if (!inlineCardPresent_ || inlineCard_.line < 0)
            {
                return false;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            if (x < area.x || x > area.x + area.width || y < area.y || y > area.y + area.height)
            {
                return false;
            }
            const ZufyUI::Rect card = InlineCardClientRect();
            return x >= card.x && x <= card.x + card.width
                && y >= card.y && y <= card.y + card.height;
        }

        /** @brief 设置当前激活（语言徽标可见）的代码块 blockId，-1 表示全部隐藏。 */
        void SetActiveCodeBlockId(int blockId)
        {
            if (activeCodeBlockId_ == blockId)
            {
                return;
            }
            activeCodeBlockId_ = blockId;
            RequestRepaint();
        }

        /** @brief 当前激活的代码块 blockId（-1 表示无）。 */
        int GetActiveCodeBlockId() const { return activeCodeBlockId_; }

        void UpdateImageViewport(ImageCache<std::shared_ptr<ZufyUI::Image>>& cache,
            const std::function<void(const std::wstring&)>& request)
        {
            if (embeddedImages_.empty()) return;
            auto lock = GuardRender();
            int first = 0, last = -1;
            GetVisibleLineRange(first, last);
            if (last < first) return;
            const int margin = std::max(4, last - first);
            auto start = std::lower_bound(embeddedImages_.begin(), embeddedImages_.end(), first - margin,
                [](const auto& image, int line) { return image.line < line; });
            const auto begin = static_cast<std::size_t>(start - embeddedImages_.begin());
            auto end = begin;
            while (end < embeddedImages_.size() && embeddedImages_[end].line <= last + margin) ++end;
            for (auto i = imageBegin_; i < imageEnd_; ++i)
            {
                auto& item = embeddedImages_[i];
                if ((i >= begin && i < end) || item.remoteUrl.empty()) continue;
                item.image.reset();
                item.pendingUrl = item.remoteUrl;
            }
            imageBegin_ = begin;
            imageEnd_ = end;
            for (auto i = begin; i < end; ++i)
            {
                auto& item = embeddedImages_[i];
                if (item.remoteUrl.empty() || item.failed || item.image) continue;
                const auto url = item.remoteUrl;
                if (auto cached = cache.Find(L"url:" + url)) ResolveImage(url, cached);
                else request(url);
            }
        }

        void ResolveImage(const std::wstring& url, const std::shared_ptr<ZufyUI::Image>& image)
        {
            auto lock = GuardRender();
            std::vector<std::pair<int, float>> heights;
            const auto pending = pendingImages_.find(url);
            if (pending == pendingImages_.end()) return;
            for (const auto index : pending->second)
            {
                if (index < imageBegin_ || index >= imageEnd_) continue;
                auto& item = embeddedImages_[index];
                if (!image || image->IsNull()) { item.failed = true; continue; }
                item.failed = false;
                item.Fit(image, item.availableWidth);
                const float height = item.height + 12.0f;
                if (item.line < static_cast<int>(richMinHeights_.size()))
                    richMinHeights_[item.line] = height;
                heights.emplace_back(item.line, height);
            }

            if (!heights.empty()) UpdateEmbeddedHeights(heights);
            RequestRepaint();
        }

        /** @brief 设置需要叠加绘制的嵌入图片、流程图、时序图、公式、列表符号与代码块复制按钮。 */
        void SetEmbeddedBlocks(std::vector<PreviewEmbeddedImage> images,
            std::vector<PreviewEmbeddedDiagram> diagrams,
            std::vector<PreviewEmbeddedSequence> sequences,
            std::vector<PreviewEmbeddedMath> math,
            std::vector<PreviewEmbeddedBullet> bullets,
            std::vector<PreviewEmbeddedCode> codeBlocks,
            std::vector<PreviewEmbeddedCheckbox> checkboxes,
            std::vector<int> ruleLines)
        {
            auto _rg = GuardRender();
            selectedImage_ = std::string::npos;
            embeddedImages_ = std::move(images);
            imageBegin_ = 0;
            imageEnd_ = embeddedImages_.size();
            pendingImages_.clear();
            IndexPendingImages(0);
            embeddedDiagrams_ = std::move(diagrams);
            embeddedSequences_ = std::move(sequences);
            embeddedMath_ = std::move(math);
            embeddedBullets_ = std::move(bullets);
            embeddedCode_ = std::move(codeBlocks);
            if (activeCodeBlockId_ >= 0
                && std::none_of(embeddedCode_.begin(), embeddedCode_.end(),
                    [this](const PreviewEmbeddedCode& block)
                    {
                        return block.blockId == activeCodeBlockId_;
                    }))
            {
                activeCodeBlockId_ = -1;
            }
            embeddedCheckboxes_ = std::move(checkboxes);
            ruleLines_ = std::move(ruleLines);
            hoveredCodeBlock_ = -1;
            hoveredCodeFoldBlock_ = -1;
            hoveredCodeFooterBlock_ = -1;
            copiedCodeBlock_ = -1;
            copyFeedbackTimer_ = 0.0f;
            RequestRepaint();
        }

        /** @brief 更新代码块/表格渐显区域；新建区块从透明渐入，已有区块保持完成态。
         *  @param resetAll true 表示文档切换/首次加载，全部区块重新渐显；false 仅新增区块渐显，
         *                  主题 / 排版 / 窗口尺寸变化不重播渐显，避免整页闪烁。 */
        void SetRevealBlocks(std::vector<PreviewRevealBlock> blocks, bool resetAll = false)
        {
            auto _rg = GuardRender();
            revealBlocks_ = std::move(blocks);
            if (resetAll)
            {
                revealElapsed_.clear();
            }
            std::unordered_map<int, float> next;
            next.reserve(revealBlocks_.size());
            for (const PreviewRevealBlock& block : revealBlocks_)
            {
                const auto found = revealElapsed_.find(block.key);
                next[block.key] = (found != revealElapsed_.end() && !resetAll)
                    ? found->second : 0.0f;
            }
            revealElapsed_ = std::move(next);
            std::erase_if(revealBlocks_, [this](const PreviewRevealBlock& block)
            {
                return revealElapsed_.at(block.key) >= kRevealDuration;
            });
            RequestRepaint();
        }

        /** @brief 追加嵌入块（分块懒加载用）：lineOffset 为本次追加首行在控件中的行号。 */
        void AppendEmbeddedBlocks(int lineOffset,
            std::vector<PreviewEmbeddedImage> images,
            std::vector<PreviewEmbeddedDiagram> diagrams,
            std::vector<PreviewEmbeddedSequence> sequences,
            std::vector<PreviewEmbeddedMath> math,
            std::vector<PreviewEmbeddedBullet> bullets,
            std::vector<PreviewEmbeddedCode> codeBlocks,
            std::vector<PreviewEmbeddedCheckbox> checkboxes,
            std::vector<int> ruleLines)
        {
            auto _rg = GuardRender();
            for (PreviewEmbeddedImage& item : images) item.line += lineOffset;
            for (PreviewEmbeddedDiagram& item : diagrams) item.line += lineOffset;
            for (PreviewEmbeddedSequence& item : sequences) item.line += lineOffset;
            for (PreviewEmbeddedMath& item : math) item.line += lineOffset;
            for (PreviewEmbeddedBullet& item : bullets) item.line += lineOffset;
            for (PreviewEmbeddedCheckbox& item : checkboxes) item.line += lineOffset;
            for (PreviewEmbeddedCode& block : codeBlocks)
            {
                block.firstLine += lineOffset;
                block.lastLine += lineOffset;
                if (block.footerLine >= 0) block.footerLine += lineOffset;
            }
            for (int& rule : ruleLines) rule += lineOffset;
            auto append = [](auto& dst, auto& src)
            {
                dst.insert(dst.end(), std::make_move_iterator(src.begin()),
                    std::make_move_iterator(src.end()));
            };
            const auto firstImage = embeddedImages_.size();
            append(embeddedImages_, images);
            imageEnd_ = embeddedImages_.size();
            IndexPendingImages(firstImage);
            append(embeddedDiagrams_, diagrams);
            append(embeddedSequences_, sequences);
            append(embeddedMath_, math);
            append(embeddedBullets_, bullets);
            append(embeddedCode_, codeBlocks);
            append(embeddedCheckboxes_, checkboxes);
            append(ruleLines_, ruleLines);
            RequestRepaint();
        }

        /** @brief 追加代码块 / 表格渐显区域（分块懒加载用），新增区域从透明渐入。 */
        void AppendRevealBlocks(std::vector<PreviewRevealBlock> blocks, int lineOffset)
        {
            auto _rg = GuardRender();
            for (PreviewRevealBlock& block : blocks)
            {
                block.firstLine += lineOffset;
                block.lastLine += lineOffset;
                revealElapsed_[block.key] = 0.0f;
                revealBlocks_.push_back(std::move(block));
            }
            RequestRepaint();
        }

        /** @brief 串行化整次预览模型更新，避免渲染线程在 SetRichText/表格/嵌入块之间画出中间帧。 */
        std::unique_lock<std::recursive_mutex> LockForPreviewUpdate()
        {
            return GuardRender();
        }

        std::optional<D2D1_RECT_F> GetClipRect() const override
        {
            const ZufyUI::Rect area = GetArrangedRect();
            return D2D1::RectF(area.x, area.y, area.x + area.width, area.y + area.height);
        }

        void RefreshChildren() override
        {
            ZufyUI::TextEdit::RefreshChildren();
            if (inlineEditor_)
            {
                auto& children = childrenView_;
                if (std::find(children.begin(), children.end(), inlineEditor_.get()) == children.end())
                {
                    children.push_back(inlineEditor_.get());
                }
            }
            if (cellEditor_)
            {
                auto& children = childrenView_;
                if (std::find(children.begin(), children.end(), cellEditor_.get()) == children.end())
                {
                    children.push_back(cellEditor_.get());
                }
            }
        }

        void AttachWindowRecursive(ZufyUI::Window* window) override
        {
            ZufyUI::TextEdit::AttachWindowRecursive(window);
            if (inlineEditor_)
            {
                inlineEditor_->AttachWindowRecursive(window);
            }
            if (cellEditor_)
            {
                cellEditor_->AttachWindowRecursive(window);
            }
        }

        void ArrangeOverride(const ZufyUI::Rect& finalRect) override
        {
            const float oldWidth = GetArrangedRect().width;
            ZufyUI::TextEdit::ArrangeOverride(finalRect);
            scrollBarRight_ = finalRect.x + finalRect.width + GetMargin().right;
            if (std::abs(finalRect.width - oldWidth) > 0.5f && onWidthChanged)
            {
                onWidthChanged();
            }
            PlaceScrollBar();
            ArrangeInlineEditor();
            ArrangeCellEditor();
        }

        void Draw(ID2D1RenderTarget* renderTarget) override
        {
            ZufyUI::TextEdit::Draw(renderTarget);
            // 基类 Draw 会 SyncBars 把滚动条摆回正文右侧，这里再移到卡片最右侧
            PlaceScrollBar();
            ArrangeInlineEditor();
            ArrangeCellEditor();
            DrawCellRangeSelection(renderTarget);
            DrawEmbedded(renderTarget);
            DrawSearchMarks(renderTarget);
            DrawRevealVeil(renderTarget);
            // 浮层滚动条在内容首次溢出时才可见：可见性变化后请求一次重排，让窗口层收集到浮层元素。
            const auto& children = GetChildren();
            const bool barVisible = !children.empty() && children[0] && children[0]->IsVisible();
            if (barVisible != overlayScrollBarVisible_)
            {
                overlayScrollBarVisible_ = barVisible;
                InvalidateLayout();
            }
        }

        /** @brief 绘制表格单元格矩形选区：强调色半透明填充与边框，覆盖合并单元格完整区域。 */
        void DrawCellRangeSelection(ID2D1RenderTarget* renderTarget)
        {
            if (renderTarget == nullptr || cellRangeSelection_.Empty()) return;
            const CellRangeSelection& sel = cellRangeSelection_;
            float minX = 1.0e9f, minY = 1.0e9f, maxX = -1.0e9f, maxY = -1.0e9f;
            bool found = false;
            for (int r = sel.firstRow; r <= sel.lastRow; ++r)
            {
                for (int c = sel.firstColumn; c <= sel.lastColumn; ++c)
                {
                    ZufyUI::Rect cellRect{};
                    bool header = false;
                    if (!TableCellRectForEdit(sel.tableId, r, c, cellRect, header)) continue;
                    minX = std::min(minX, cellRect.x);
                    minY = std::min(minY, cellRect.y);
                    maxX = std::max(maxX, cellRect.x + cellRect.width);
                    maxY = std::max(maxY, cellRect.y + cellRect.height);
                    found = true;
                }
            }
            if (!found || maxX <= minX || maxY <= minY) return;
            const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
            const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
            ZufyUI::Color fill = accent;
            fill.a = 0.22f;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (FAILED(renderTarget->CreateSolidColorBrush(fill.ToD2D(),
                    brush.GetAddressOf())) || !brush)
            {
                return;
            }
            const D2D1_RECT_F rect = D2D1::RectF(minX, minY, maxX, maxY);
            renderTarget->FillRectangle(rect, brush.Get());
            brush->SetColor(accent.ToD2D());
            renderTarget->DrawRectangle(D2D1::RectF(minX + 0.5f, minY + 0.5f,
                maxX - 0.5f, maxY - 0.5f), brush.Get(), 1.0f);
        }

        ZufyUI::UIElement* HitTest(float x, float y) override
        {
            // 复制按钮可位于正文右侧留白（超出正文矩形），需在基类裁剪命中前优先判断。
            if (IsOverPreviewCopyButton(x, y))
            {
                return this;
            }
            // 基类先检查正文矩形，滚动条移出正文后会被漏掉：先让子滚动条命中
            RefreshChildren();
            const ZufyUI::Rect area = GetArrangedRect();
            const bool insidePane = x >= area.x && x <= area.x + area.width
                && y >= area.y && y <= area.y + area.height;
            for (ZufyUI::UIElement* child : GetChildren())
            {
                if (!child || !child->IsVisible())
                {
                    continue;
                }
                if (child == inlineEditor_.get() && inlineLineEditSpanMode_
                    && (x < lastInlineEditorRect_.x + 4.0f
                        || x >= lastInlineEditorRect_.x + 4.0f + inlineWidth_
                        || y < lastInlineEditorRect_.y + 2.0f
                        || y >= lastInlineEditorRect_.y + lastInlineEditorRect_.height - 2.0f))
                {
                    continue;
                }
                if (child == inlineEditor_.get() && !insidePane)
                {
                    continue;   // 编辑框随滚动可能越出预览区域，命中范围限制在预览内
                }
                if (child == cellEditor_.get() && !insidePane)
                {
                    continue;
                }
                if (ZufyUI::UIElement* hit = child->HitTest(x, y))
                {
                    return hit;
                }
            }
            return ZufyUI::TextEdit::HitTest(x, y);
        }

        void OnMouseDown(float x, float y) override
        {
            deferClickUntilRelease_ = false;
            deferredClickPos_ = -1;
            ClearCellRangeSelection();
            ClearImageSelection();
            if (inlineLineEditActive_)
            {
                // 行内编辑框内部点击由子控件处理；父控件收到即表示点击了其他位置：
                // 先提交当前草稿并退出，再继续按普通点击处理，实现一次点击直接切换编辑位置。
                // 收起源码后将点击坐标还原到原先命中的右侧文字。
                if (inlineLineEditSpanMode_ && y >= lastInlineEditorRect_.y + 2.0f
                    && y < lastInlineEditorRect_.y + lastInlineEditorRect_.height - 2.0f
                    && x >= lastInlineEditorRect_.x + 4.0f + inlineWidth_)
                {
                    x -= inlineWidth_ - inlineOriginalWidth_;
                }
                if (onInlineLineEditDismiss)
                {
                    onInlineLineEditDismiss();
                }
                if (inlineLineEditActive_)
                {
                    return;
                }
            }
            if (cellEditTableId_ >= 0)
            {
                // 点击单元格编辑框之外的预览位置：提交当前单元格草稿并退出。
                const bool overPreviewCopy = IsOverPreviewCopyButton(x, y);
                if (onTableCellEditCommitRequested)
                {
                    onTableCellEditCommitRequested();
                }
                if (!overPreviewCopy || cellEditTableId_ >= 0)
                {
                    return;
                }
            }
            if (IsOverPreviewCopyButton(x, y))
            {
                if (onCopyAll) onCopyAll();
                return;
            }
            for (auto i = imageBegin_; i < imageEnd_; ++i)
            {
                const auto& item = embeddedImages_[i];
                if (!item.image) continue;
                const auto rect = ImageRect(item);
                if (x < rect.x || x > rect.x + rect.width || y < rect.y || y > rect.y + rect.height)
                    continue;
                if (GetWindow()) GetWindow()->FocusElement(this);
                Deselect();
                ClearTableSelection();
                SetActiveCodeBlockId(-1);
                selectedImage_ = i;
                RequestRepaint();
                return;
            }
            if (inlineCardPresent_ && inlineCard_.line >= 0 && inlineCard_.height > 0.0f)
            {
                const ZufyUI::Rect card = InlineCardClientRect();
                const ZufyUI::Rect copyRect = InlineCopyButtonRect();
                const bool insideCard = x >= card.x && x <= card.x + card.width
                    && y >= card.y && y <= card.y + card.height;
                if (insideCard)
                {
                    SetActiveCodeBlockId(-1);
                    if (x >= copyRect.x && x <= copyRect.x + copyRect.width
                        && y >= copyRect.y && y <= copyRect.y + copyRect.height)
                    {
                        if (CopyTextToClipboard(inlineSourceText_))
                        {
                            inlineCopyFeedbackTimer_ = 1.6f;
                            RequestRepaint();
                        }
                    }
                    if (onInlineCardPressed)
                    {
                        onInlineCardPressed();   // 保持编辑态并把焦点还给源码编辑框
                    }
                    return;
                }
            }
            // 点击代码块卡片内部（含头部与按钮）激活该代码块的语言徽标；点击其他区域则隐藏全部语言徽标。
            const int cardIndex = CodeBlockCardAt(x, y);
            SetActiveCodeBlockId(cardIndex >= 0
                ? embeddedCode_[static_cast<std::size_t>(cardIndex)].blockId : -1);

            const int footerIndex = CodeBlockFooterAt(x, y);
            if (footerIndex >= 0)
            {
                const PreviewEmbeddedCode& block = embeddedCode_[static_cast<std::size_t>(footerIndex)];
                if (onToggleCodeFold && block.blockId >= 0)
                {
                    onToggleCodeFold(block.blockId);
                }
                return;
            }
            const int foldIndex = CodeBlockFoldButtonAt(x, y);
            if (foldIndex >= 0)
            {
                const PreviewEmbeddedCode& block = embeddedCode_[static_cast<std::size_t>(foldIndex)];
                if (onToggleCodeFold && block.foldable && block.blockId >= 0)
                {
                    onToggleCodeFold(block.blockId);
                }
                return;
            }
            const int index = CodeBlockButtonAt(x, y);
            if (index >= 0)
            {
                const PreviewEmbeddedCode& block = embeddedCode_[static_cast<std::size_t>(index)];
                if (CopyTextToClipboard(block.text))
                {
                    copiedCodeBlock_ = index;
                    copyFeedbackTimer_ = 1.6f;
                    RequestRepaint();
                }
                return;
            }
            // 表格单元格：按下先记录起点，松开未拖选才进入原地编辑；拖选形成任意矩形单元格选区。
            // 右键仍由基类处理行列选择与右键菜单。
            if (onTableCellClicked)
            {
                int tableId = -1;
                int row = 0;
                int column = 0;
                ZufyUI::Rect cellRect;
                bool header = false;
                if (HitTestTableCellForEdit(x, y, tableId, row, column, cellRect, header))
                {
                    if (GetWindow()) GetWindow()->FocusElement(this);
                    pendingCell_ = true;
                    cellDownX_ = x;
                    cellDownY_ = y;
                    cellAnchorTable_ = tableId;
                    cellAnchorRow_ = row;
                    cellAnchorColumn_ = column;
                    return;
                }
            }
            clickedGlyph_ = HitTestGlyph(x, y);
            // 鼠标按下先启动文本选区；仅当松开时未形成拖选，才把 Clicked 交给宿主进入行内编辑。
            deferClickUntilRelease_ = true;
            mouseDownX_ = x;
            mouseDownY_ = y;
            ZufyUI::TextEdit::OnMouseDown(x, y);
            if (inlineLineEditActive_)
            {
                // Clicked 已把输入交给子控件。结束父控件刚开始的拖选，避免移动鼠标时跨行选中。
                ZufyUI::TextEdit::OnMouseUp(x, y);
                Deselect();
            }
        }

        void OnMouseUp(float x, float y) override
        {
            if (pendingCell_)
            {
                pendingCell_ = false;
                if (cellRangeSelection_.Empty() && onTableCellClicked)
                {
                    onTableCellClicked(cellAnchorTable_, cellAnchorRow_, cellAnchorColumn_);
                }
                return;
            }
            ZufyUI::TextEdit::OnMouseUp(x, y);
            if (!deferClickUntilRelease_) return;
            deferClickUntilRelease_ = false;
            const int pos = deferredClickPos_;
            deferredClickPos_ = -1;
            const bool dragged = HasSelection()
                || std::abs(x - mouseDownX_) + std::abs(y - mouseDownY_) > 4.0f;
            if (!dragged && pos >= 0)
            {
                Clicked(pos);
            }
        }

        void OnBlur() override
        {
            ClearImageSelection();
            ZufyUI::TextEdit::OnBlur();
        }

        void OnKeyDown(WPARAM key, LPARAM lParam) override
        {
            if (selectedImage_ < embeddedImages_.size())
            {
                const auto& item = embeddedImages_[selectedImage_];
                ClearImageSelection();
                if (key == VK_DELETE || key == VK_BACK)
                {
                    if (onDeleteImage) onDeleteImage(item.sourceStart, item.sourceEnd);
                    return;
                }
                if (key == VK_ESCAPE) return;
            }
            if (key == VK_ESCAPE && !cellRangeSelection_.Empty())
            {
                ClearCellRangeSelection();
                return;
            }
            ZufyUI::TextEdit::OnKeyDown(key, lParam);
        }

        void OnMouseMove(float x, float y) override
        {
            if (pendingCell_)
            {
                if (std::abs(x - cellDownX_) + std::abs(y - cellDownY_) > 4.0f)
                {
                    int tableId = -1, row = 0, column = 0;
                    ZufyUI::Rect cellRect;
                    bool header = false;
                    if (HitTestTableCellForEdit(x, y, tableId, row, column, cellRect, header)
                        && tableId == cellAnchorTable_)
                    {
                        CellRangeSelection next;
                        next.tableId = tableId;
                        next.firstRow = std::min(cellAnchorRow_, row);
                        next.lastRow = std::max(cellAnchorRow_, row);
                        next.firstColumn = std::min(cellAnchorColumn_, column);
                        next.lastColumn = std::max(cellAnchorColumn_, column);
                        if (cellRangeSelection_.tableId != next.tableId
                            || cellRangeSelection_.firstRow != next.firstRow
                            || cellRangeSelection_.lastRow != next.lastRow
                            || cellRangeSelection_.firstColumn != next.firstColumn
                            || cellRangeSelection_.lastColumn != next.lastColumn)
                        {
                            cellRangeSelection_ = next;
                            RequestRepaint();
                        }
                    }
                }
                return;
            }
            ZufyUI::TextEdit::OnMouseMove(x, y);
            const bool overPreviewCopy = IsOverPreviewCopyButton(x, y);
            if (overPreviewCopy != hoveredPreviewCopy_)
            {
                hoveredPreviewCopy_ = overPreviewCopy;
                RequestRepaint();
            }
            bool overInlineCopy = false;
            if (inlineCardPresent_ && inlineCard_.line >= 0 && inlineCard_.height > 0.0f)
            {
                const ZufyUI::Rect copyRect = InlineCopyButtonRect();
                overInlineCopy = x >= copyRect.x && x <= copyRect.x + copyRect.width
                    && y >= copyRect.y && y <= copyRect.y + copyRect.height;
            }
            if (overInlineCopy != hoveredInlineCopy_)
            {
                hoveredInlineCopy_ = overInlineCopy;
                RequestRepaint();
            }
            const int hovered = CodeBlockButtonAt(x, y);
            if (hovered != hoveredCodeBlock_)
            {
                hoveredCodeBlock_ = hovered;
                RequestRepaint();
            }
            const int hoveredFold = CodeBlockFoldButtonAt(x, y);
            if (hoveredFold != hoveredCodeFoldBlock_)
            {
                hoveredCodeFoldBlock_ = hoveredFold;
                RequestRepaint();
            }
            const int hoveredFooter = CodeBlockFooterAt(x, y);
            if (hoveredFooter != hoveredCodeFooterBlock_)
            {
                hoveredCodeFooterBlock_ = hoveredFooter;
                RequestRepaint();
            }
            if ((overPreviewCopy || overInlineCopy || hovered >= 0 || hoveredFold >= 0
                    || hoveredFooter >= 0) && GetWindow() != nullptr)
            {
                SetCursor(LoadCursor(nullptr, IDC_HAND));
            }
        }

        void OnMouseLeave() override
        {
            ZufyUI::TextEdit::OnMouseLeave();
            if (hoveredPreviewCopy_ || hoveredCodeBlock_ != -1 || hoveredCodeFoldBlock_ != -1
                || hoveredCodeFooterBlock_ != -1 || hoveredInlineCopy_)
            {
                hoveredPreviewCopy_ = false;
                hoveredCodeBlock_ = -1;
                hoveredCodeFoldBlock_ = -1;
                hoveredCodeFooterBlock_ = -1;
                hoveredInlineCopy_ = false;
                RequestRepaint();
            }
        }

        void UpdateAnimation(float deltaTime) override
        {
            ZufyUI::TextEdit::UpdateAnimation(deltaTime);
            if (inlineEditor_)
            {
                inlineEditor_->UpdateAnimation(deltaTime);
            }
            auto _rg = GuardRender();
            if (copyFeedbackTimer_ > 0.0f)
            {
                copyFeedbackTimer_ = std::max(0.0f, copyFeedbackTimer_ - deltaTime);
                if (copyFeedbackTimer_ <= 0.0f)
                {
                    copiedCodeBlock_ = -1;
                    RequestRepaint();
                }
            }
            if (inlineCopyFeedbackTimer_ > 0.0f)
            {
                inlineCopyFeedbackTimer_ = std::max(0.0f, inlineCopyFeedbackTimer_ - deltaTime);
                if (inlineCopyFeedbackTimer_ <= 0.0f)
                {
                    RequestRepaint();
                }
            }
            if (previewCopyFeedbackTimer_ > 0.0f)
            {
                previewCopyFeedbackTimer_ = std::max(0.0f,
                    previewCopyFeedbackTimer_ - deltaTime);
                if (previewCopyFeedbackTimer_ <= 0.0f)
                {
                    RequestRepaint();
                }
            }
            if (!revealBlocks_.empty())
            {
                // Retain finished keys for rebuilds, but only tick and draw active blocks.
                std::erase_if(revealBlocks_, [this, deltaTime](const PreviewRevealBlock& block)
                {
                    auto& elapsed = revealElapsed_.at(block.key);
                    elapsed = std::min(kRevealDuration, elapsed + std::max(0.0f, deltaTime));
                    return elapsed >= kRevealDuration;
                });
                RequestRepaint();
            }
        }

        bool HasActiveAnimation() const override
        {
            if (ZufyUI::TextEdit::HasActiveAnimation() || copyFeedbackTimer_ > 0.0f
                || inlineCopyFeedbackTimer_ > 0.0f || previewCopyFeedbackTimer_ > 0.0f
                || (inlineEditor_ && inlineEditor_->HasActiveAnimation()))
            {
                return true;
            }
            auto _rg = GuardRender();
            return !revealBlocks_.empty();
        }

    private:
        static constexpr float kCodeCopyButtonWidth = 46.0f;
        static constexpr float kCodeFoldButtonWidth = 46.0f;
        static constexpr float kCodeCopyButtonHeight = 20.0f;
        static constexpr float kCodeButtonGap = 6.0f;
        static constexpr float kRevealDuration = 0.16f;
        static constexpr float kPreviewCopyButtonWidth = 64.0f;
        static constexpr float kPreviewCopyButtonHeight = 22.0f;

        /** @brief 代码块卡片矩形（与 ZufyUI RichLineBand 的背景带矩形完全对齐）。 */
        ZufyUI::Rect CodeBlockCardRect(const PreviewEmbeddedCode& block)
        {
            const ZufyUI::Rect area = GetArrangedRect();
            const float contentTop = PaintOriginY();
            const float cardLeft = area.x + kCodeCardInsetLeft;
            const float cardRight = area.x + ViewW() - kCodeCardInsetRight;
            const float cardTop = contentTop + GetLineTopOffsetY(block.firstLine)
                - kCodeCardPadTop;
            const float cardBottom = contentTop + GetLineTopOffsetY(block.lastLine + 1)
                + kCodeCardPadBottom;
            return ZufyUI::Rect(cardLeft, cardTop, std::max(0.0f, cardRight - cardLeft),
                std::max(0.0f, cardBottom - cardTop));
        }

        /** @brief 头部栏（卡片上缘到分割线）的垂直中心坐标。 */
        float CodeBlockHeaderCenterY(const PreviewEmbeddedCode& block)
        {
            const ZufyUI::Rect area = GetArrangedRect();
            const float contentTop = PaintOriginY();
            const float headerRowTop = contentTop + GetLineTopOffsetY(block.firstLine);
            const float dividerY = contentTop + GetLineTopOffsetY(block.firstLine + 1);
            return (headerRowTop - kCodeCardPadTop + dividerY) * 0.5f;
        }

        /** @brief 返回落在代码块卡片内部（含头部与内边距）的代码块下标；未命中返回 -1。 */
        int CodeBlockCardAt(float x, float y)
        {
            int lo = 0;
            int hi = static_cast<int>(embeddedCode_.size()) - 1;
            while (lo <= hi)
            {
                const int mid = (lo + hi) / 2;
                const ZufyUI::Rect card = CodeBlockCardRect(
                    embeddedCode_[static_cast<std::size_t>(mid)]);
                if (y < card.y)
                {
                    hi = mid - 1;
                    continue;
                }
                if (y > card.y + card.height)
                {
                    lo = mid + 1;
                    continue;
                }
                return (x >= card.x && x <= card.x + card.width) ? mid : -1;
            }
            return -1;
        }

        /** @brief 代码块折叠按钮矩形：位于头部栏最右侧并垂直居中（与 DrawCodeCopyButtons 一致）。 */
        ZufyUI::Rect CodeBlockFoldButtonRect(const PreviewEmbeddedCode& block)
        {
            const ZufyUI::Rect card = CodeBlockCardRect(block);
            const float right = card.x + card.width - 14.0f;
            const float top = CodeBlockHeaderCenterY(block) - kCodeCopyButtonHeight * 0.5f;
            return ZufyUI::Rect(right - kCodeFoldButtonWidth, top, kCodeFoldButtonWidth,
                kCodeCopyButtonHeight);
        }

        /** @brief 代码块复制按钮矩形：可折叠代码块的复制按钮紧邻折叠按钮左侧，否则位于最右侧。 */
        ZufyUI::Rect CodeBlockButtonRect(const PreviewEmbeddedCode& block)
        {
            if (block.foldable)
            {
                const ZufyUI::Rect fold = CodeBlockFoldButtonRect(block);
                return ZufyUI::Rect(fold.x - kCodeButtonGap - kCodeCopyButtonWidth, fold.y,
                    kCodeCopyButtonWidth, kCodeCopyButtonHeight);
            }
            const ZufyUI::Rect card = CodeBlockCardRect(block);
            const float right = card.x + card.width - 14.0f;
            const float top = CodeBlockHeaderCenterY(block) - kCodeCopyButtonHeight * 0.5f;
            return ZufyUI::Rect(right - kCodeCopyButtonWidth, top, kCodeCopyButtonWidth,
                kCodeCopyButtonHeight);
        }

        /** @brief 折叠代码块底部「展开全部」提示文案，明确标注已折叠行数与总行数。 */
        std::wstring CodeFoldFooterText(const PreviewEmbeddedCode& block) const
        {
            return L"\u25BE \u5DF2\u6298\u53E0 " + std::to_wstring(block.hiddenLineCount)
                + L" \u884C \u00B7 \u5C55\u5F00\u5168\u90E8 "
                + std::to_wstring(block.totalLineCount) + L" \u884C";
        }

        /** @brief 折叠代码块底部提示胶囊矩形（水平居中于正文区域）。 */
        ZufyUI::Rect CodeBlockFooterRect(const PreviewEmbeddedCode& block)
        {
            if (block.footerLine < 0)
            {
                return ZufyUI::Rect(0.0f, 0.0f, 0.0f, 0.0f);
            }
            const ZufyUI::Rect area = GetArrangedRect();
            const float contentTop = PaintOriginY();
            const float lineTop = contentTop + GetLineTopOffsetY(block.footerLine);
            const float nextTop = contentTop + GetLineTopOffsetY(block.footerLine + 1);
            const float lineHeight = std::max(28.0f, nextTop - lineTop);
            const ZufyUI::FontSpec footerFont = MakeFont(11.5f, false, false, fonts::Role::UI);
            const std::wstring text = CodeFoldFooterText(block);
            const float textWidth = MeasurePreviewTextWidth(text, footerFont);
            const float width = std::min(std::max(120.0f, textWidth + 30.0f),
                std::max(48.0f, area.width - 24.0f));
            constexpr float height = 24.0f;
            const float contentLeft = area.x + 4.0f;
            const float contentWidth = std::max(0.0f, area.width - 16.0f);
            const float x = contentLeft + (contentWidth - width) * 0.5f;
            const float y = lineTop + (lineHeight - height) * 0.5f;
            return ZufyUI::Rect(x, y, width, height);
        }

        /** @brief 返回落在底部「展开全部」提示上的折叠代码块下标；未命中返回 -1。 */
        int CodeBlockFooterAt(float x, float y)
        {
            const int index = CodeBlockIndexAtY(y);
            if (index < 0)
            {
                return -1;
            }
            const PreviewEmbeddedCode& block = embeddedCode_[static_cast<std::size_t>(index)];
            if (!block.folded || block.footerLine < 0)
            {
                return -1;
            }
            const ZufyUI::Rect rect = CodeBlockFooterRect(block);
            if (x >= rect.x && x <= rect.x + rect.width
                && y >= rect.y && y <= rect.y + rect.height)
            {
                return index;
            }
            return -1;
        }

        /** @brief 二分定位指定纵坐标所在行的代码块下标；未命中返回 -1。 */
        int CodeBlockIndexAtY(float y)
        {
            if (embeddedCode_.empty())
            {
                return -1;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            const int line = LineIndexAtOffsetY(y - area.y - 2.0f + GetScrollOffsetY());
            // embeddedCode_ 按 firstLine 升序：二分定位包含该行的代码块，避免长文档逐块命中测试。
            const auto it = std::upper_bound(embeddedCode_.begin(), embeddedCode_.end(), line,
                [](int value, const PreviewEmbeddedCode& block)
                {
                    return value < block.firstLine;
                });
            if (it == embeddedCode_.begin())
            {
                return -1;
            }
            const auto candidate = std::prev(it);
            if (candidate->firstLine < 0 || line > candidate->lastLine)
            {
                return -1;
            }
            return static_cast<int>(candidate - embeddedCode_.begin());
        }

        /** @brief 返回落在复制按钮上的代码块下标；未命中返回 -1。 */
        int CodeBlockButtonAt(float x, float y)
        {
            const int index = CodeBlockIndexAtY(y);
            if (index < 0)
            {
                return -1;
            }
            const ZufyUI::Rect rect = CodeBlockButtonRect(embeddedCode_[static_cast<std::size_t>(index)]);
            if (x >= rect.x && x <= rect.x + rect.width
                && y >= rect.y && y <= rect.y + rect.height)
            {
                return index;
            }
            return -1;
        }

        /** @brief 返回落在折叠按钮上的代码块下标；未命中返回 -1。 */
        int CodeBlockFoldButtonAt(float x, float y)
        {
            const int index = CodeBlockIndexAtY(y);
            if (index < 0)
            {
                return -1;
            }
            const PreviewEmbeddedCode& block = embeddedCode_[static_cast<std::size_t>(index)];
            if (!block.foldable)
            {
                return -1;
            }
            const ZufyUI::Rect rect = CodeBlockFoldButtonRect(block);
            if (x >= rect.x && x <= rect.x + rect.width
                && y >= rect.y && y <= rect.y + rect.height)
            {
                return index;
            }
            return -1;
        }

        /** @brief 绘制分割线：细灰横线 + 居中珊瑚红菱形，线条在菱形两侧留白。 */
        void DrawHorizontalRules(ID2D1RenderTarget* renderTarget, const ZufyUI::Rect& area)
        {
            if (ruleLines_.empty() || renderTarget == nullptr)
            {
                return;
            }
            int first = 0, last = -1;
            GetVisibleLineRange(first, last);
            auto rule = std::lower_bound(ruleLines_.begin(), ruleLines_.end(), first - 1);
            if (rule == ruleLines_.end() || *rule > last + 1) return;
            const ZufyUI::Color lineColor = GetUiPalette().border;
            const ZufyUI::Color diamondColor = GetUiPalette().accent;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> lineBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> diamondBrush;
            if (FAILED(renderTarget->CreateSolidColorBrush(lineColor.ToD2D(), lineBrush.GetAddressOf()))
                || FAILED(renderTarget->CreateSolidColorBrush(diamondColor.ToD2D(), diamondBrush.GetAddressOf()))
                || !lineBrush || !diamondBrush)
            {
                return;
            }
            const float contentLeft = area.x + 4.0f;
            const float contentRight = area.x + area.width - 12.0f;
            if (contentRight <= contentLeft + 48.0f)
            {
                return;
            }
            Microsoft::WRL::ComPtr<ID2D1Factory> factory;
            renderTarget->GetFactory(factory.GetAddressOf());
            const float centerX = (contentLeft + contentRight) * 0.5f;
            const float contentTop = PaintOriginY();
            constexpr float kLineGap = 16.0f;
            constexpr float kDiamondRadius = 4.0f;
            constexpr float kLineThickness = 1.0f;
            for (; rule != ruleLines_.end() && *rule <= last + 1; ++rule)
            {
                const int ruleLine = *rule;
                if (ruleLine < 0)
                {
                    continue;
                }
                const float top = contentTop + GetLineTopOffsetY(ruleLine);
                const float bottom = contentTop + GetLineTopOffsetY(ruleLine + 1);
                if (bottom < area.y || top > area.y + area.height)
                {
                    continue;
                }
                const float centerY = top + (bottom - top) * 0.5f;
                renderTarget->DrawLine(D2D1::Point2F(contentLeft, centerY),
                    D2D1::Point2F(centerX - kLineGap, centerY), lineBrush.Get(), kLineThickness);
                renderTarget->DrawLine(D2D1::Point2F(centerX + kLineGap, centerY),
                    D2D1::Point2F(contentRight, centerY), lineBrush.Get(), kLineThickness);
                Microsoft::WRL::ComPtr<ID2D1PathGeometry> diamond;
                Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                if (factory && SUCCEEDED(factory->CreatePathGeometry(diamond.GetAddressOf()))
                    && diamond && SUCCEEDED(diamond->Open(sink.GetAddressOf())) && sink)
                {
                    sink->BeginFigure(D2D1::Point2F(centerX, centerY - kDiamondRadius),
                        D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(D2D1::Point2F(centerX + kDiamondRadius, centerY));
                    sink->AddLine(D2D1::Point2F(centerX, centerY + kDiamondRadius));
                    sink->AddLine(D2D1::Point2F(centerX - kDiamondRadius, centerY));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    if (SUCCEEDED(sink->Close()))
                    {
                        renderTarget->FillGeometry(diamond.Get(), diamondBrush.Get());
                    }
                }
            }
        }

        /** @brief 绘制代码块头部栏装饰（红黄绿圆点、分割线、点击后显示的语言徽标）、右上角复制 / 折叠按钮与折叠提示胶囊。 */
        void DrawCodeCopyButtons(ID2D1RenderTarget* renderTarget, const ZufyUI::Rect& area)
        {
            if (embeddedCode_.empty() || renderTarget == nullptr)
            {
                return;
            }
            const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
            const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
            const ZufyUI::Color textColor = theme.Get(ZufyUI::ThemeRole::Text);
            const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
            const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
            const ZufyUI::Color border = theme.Get(ZufyUI::ThemeRole::Border);
            const ZufyUI::FontSpec buttonFont = MakeFont(11.0f, false, false, fonts::Role::UI);
            const ZufyUI::FontSpec codeLabelFont = MakeFont(11.5f, false, false, fonts::Role::CODE);
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> chromeBrush;
            if (FAILED(renderTarget->CreateSolidColorBrush(surface.ToD2D(),
                    chromeBrush.GetAddressOf())) || !chromeBrush)
            {
                return;
            }
            int firstVisibleLine = 0, lastVisibleLine = -1;
            GetVisibleLineRange(firstVisibleLine, lastVisibleLine);
            if (lastVisibleLine < firstVisibleLine)
            {
                return;
            }
            const auto beginIt = std::lower_bound(embeddedCode_.begin(), embeddedCode_.end(),
                firstVisibleLine - 1, [](const PreviewEmbeddedCode& block, int value)
                {
                    return block.firstLine < value;
                });
            const auto drawCodeButton = [&](const ZufyUI::Rect& rect, const std::wstring& label,
                const ZufyUI::Color& fill, const ZufyUI::Color& outline,
                const ZufyUI::Color& labelColor) -> bool
            {
                if (!fillBrush)
                {
                    if (FAILED(renderTarget->CreateSolidColorBrush(fill.ToD2D(),
                            fillBrush.GetAddressOf())) || !fillBrush)
                    {
                        return false;
                    }
                }
                else
                {
                    fillBrush->SetColor(fill.ToD2D());
                }
                if (!borderBrush)
                {
                    if (FAILED(renderTarget->CreateSolidColorBrush(outline.ToD2D(),
                            borderBrush.GetAddressOf())) || !borderBrush)
                    {
                        return false;
                    }
                }
                else
                {
                    borderBrush->SetColor(outline.ToD2D());
                }
                const D2D1_ROUNDED_RECT button = D2D1::RoundedRect(
                    D2D1::RectF(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height),
                    5.0f, 5.0f);
                renderTarget->FillRoundedRectangle(button, fillBrush.Get());
                renderTarget->DrawRoundedRectangle(button, borderBrush.Get(), 1.0f);
                DrawPreviewTextInRect(renderTarget, label, buttonFont, labelColor, rect);
                return true;
            };
            for (auto it = beginIt; it != embeddedCode_.end(); ++it)
            {
                const PreviewEmbeddedCode& block = *it;
                if (block.firstLine > lastVisibleLine + 1)
                {
                    break;
                }
                if (block.firstLine < 0)
                {
                    continue;
                }
                const ZufyUI::Rect cardRect = CodeBlockCardRect(block);
                if (cardRect.y + cardRect.height < area.y || cardRect.y > area.y + area.height)
                {
                    continue;
                }
                const ZufyUI::Rect rect = CodeBlockButtonRect(block);
                const float contentTop = PaintOriginY();
                const float dividerY = std::floor(
                    contentTop + GetLineTopOffsetY(block.firstLine + 1)) + 0.5f;
                chromeBrush->SetColor(block.cardBorder.ToD2D());
                renderTarget->DrawLine(D2D1::Point2F(cardRect.x + 1.0f, dividerY),
                    D2D1::Point2F(cardRect.x + cardRect.width - 1.0f, dividerY),
                    chromeBrush.Get(), 1.0f);

                const float headerCenterY = CodeBlockHeaderCenterY(block);
                // 左上角经典红黄绿三圆点，固定绘制，不受点击态影响。
                const ZufyUI::Color dotColors[3] = {
                    ZufyUI::Color::FromArgb(255, 0xFF, 0x5F, 0x57),
                    ZufyUI::Color::FromArgb(255, 0xFF, 0xBD, 0x2E),
                    ZufyUI::Color::FromArgb(255, 0x28, 0xC8, 0x40),
                };
                for (int dot = 0; dot < 3; ++dot)
                {
                    chromeBrush->SetColor(dotColors[dot].ToD2D());
                    const float cx = cardRect.x + kCodeDotFirstOffsetX + dot * kCodeDotSpacing;
                    renderTarget->FillEllipse(D2D1::Ellipse(
                        D2D1::Point2F(cx, headerCenterY), kCodeDotRadius, kCodeDotRadius),
                        chromeBrush.Get());
                }

                const int index = static_cast<int>(it - embeddedCode_.begin());
                if (block.blockId == activeCodeBlockId_ && !block.headerLabel.empty())
                {
                    // 仅当前点击激活的代码块在圆点右侧显示语言徽标；其余代码块隐藏语言信息。
                    const float textWidth = MeasurePreviewTextWidth(block.headerLabel, codeLabelFont);
                    const float badgeLeft = cardRect.x + kCodeBadgeOffsetX;
                    const float maxBadgeWidth = rect.x - 12.0f - badgeLeft;
                    const float badgeWidth = std::min(std::max(156.0f, textWidth + 24.0f),
                        maxBadgeWidth);
                    if (badgeWidth >= 56.0f)
                    {
                        const float badgeTop = headerCenterY - kCodeBadgeHeight * 0.5f;
                        const D2D1_ROUNDED_RECT badge = D2D1::RoundedRect(
                            D2D1::RectF(badgeLeft, badgeTop,
                                badgeLeft + badgeWidth, badgeTop + kCodeBadgeHeight),
                            6.0f, 6.0f);
                        const ZufyUI::Color badgeFill = theme.isDark
                            ? ZufyUI::Color::Lerp(block.cardFill, textColor, 0.08f)
                            : ZufyUI::Color::FromArgb(255, 0xF5, 0xF8, 0xF3);
                        chromeBrush->SetColor(badgeFill.ToD2D());
                        renderTarget->FillRoundedRectangle(badge, chromeBrush.Get());
                        chromeBrush->SetColor(block.cardBorder.ToD2D());
                        renderTarget->DrawRoundedRectangle(badge, chromeBrush.Get(), 1.0f);
                        const float textRectWidth = std::max(8.0f,
                            std::min(textWidth + 2.0f, badgeWidth - 14.0f));
                        DrawPreviewTextInRect(renderTarget, block.headerLabel, codeLabelFont,
                            theme.isDark ? textColor
                                : ZufyUI::Color::FromArgb(255, 0x30, 0x38, 0x31),
                            ZufyUI::Rect(badgeLeft + 10.0f, badgeTop,
                                textRectWidth, kCodeBadgeHeight));
                    }
                }

                const bool copied = copiedCodeBlock_ == index && copyFeedbackTimer_ > 0.0f;
                const bool hovered = hoveredCodeBlock_ == index;
                const ZufyUI::Color copyFill = copied
                    ? ZufyUI::Color::Lerp(surface, accent, 0.22f)
                    : (hovered ? ZufyUI::Color::Lerp(surface, accent, 0.16f)
                        : ZufyUI::Color::Lerp(surface, textColor, 0.07f));
                const ZufyUI::Color copyOutline = ZufyUI::Color::Lerp(border, accent,
                    (hovered || copied) ? 0.55f : 0.25f);
                const ZufyUI::Color copyLabel = (hovered || copied) ? accent : secondary;
                if (!drawCodeButton(rect,
                        copied ? L"已复制" : L"复制",
                        copyFill, copyOutline, copyLabel))
                {
                    continue;
                }
                const bool folded = block.folded;
                if (block.foldable)
                {
                    const ZufyUI::Rect foldRect = CodeBlockFoldButtonRect(block);
                    const bool foldHovered = hoveredCodeFoldBlock_ == index;
                    const ZufyUI::Color foldFill = foldHovered
                        ? ZufyUI::Color::Lerp(surface, accent, 0.16f)
                        : (folded ? ZufyUI::Color::Lerp(surface, accent, 0.10f)
                            : ZufyUI::Color::Lerp(surface, textColor, 0.07f));
                    const ZufyUI::Color foldOutline = ZufyUI::Color::Lerp(border, accent,
                        (foldHovered || folded) ? 0.55f : 0.25f);
                    const ZufyUI::Color foldLabel = (foldHovered || folded) ? accent : secondary;
                    drawCodeButton(foldRect,
                        folded ? L"\u5C55\u5F00" : L"\u6298\u53E0",
                        foldFill, foldOutline, foldLabel);
                }
                if (folded && block.footerLine >= 0)
                {
                    const ZufyUI::Rect footerRect = CodeBlockFooterRect(block);
                    if (footerRect.y + footerRect.height >= area.y
                        && footerRect.y <= area.y + area.height)
                    {
                        const bool footerHovered = hoveredCodeFooterBlock_ == index;
                        const ZufyUI::Color footerFill = ZufyUI::Color::Lerp(surface, accent,
                            footerHovered ? 0.18f : 0.08f);
                        const ZufyUI::Color footerOutline = ZufyUI::Color::Lerp(border, accent,
                            footerHovered ? 0.60f : 0.35f);
                        const ZufyUI::Color footerLabel = ZufyUI::Color::Lerp(secondary, accent,
                            footerHovered ? 1.0f : 0.55f);
                        if (!fillBrush)
                        {
                            renderTarget->CreateSolidColorBrush(footerFill.ToD2D(),
                                fillBrush.GetAddressOf());
                        }
                        else
                        {
                            fillBrush->SetColor(footerFill.ToD2D());
                        }
                        if (!borderBrush)
                        {
                            renderTarget->CreateSolidColorBrush(footerOutline.ToD2D(),
                                borderBrush.GetAddressOf());
                        }
                        else
                        {
                            borderBrush->SetColor(footerOutline.ToD2D());
                        }
                        if (fillBrush && borderBrush)
                        {
                            const D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
                                D2D1::RectF(footerRect.x, footerRect.y,
                                    footerRect.x + footerRect.width,
                                    footerRect.y + footerRect.height),
                                footerRect.height * 0.5f, footerRect.height * 0.5f);
                            renderTarget->FillRoundedRectangle(pill, fillBrush.Get());
                            renderTarget->DrawRoundedRectangle(pill, borderBrush.Get(), 1.0f);
                            DrawPreviewTextInRect(renderTarget, CodeFoldFooterText(block),
                                buttonFont, footerLabel, footerRect);
                        }
                    }
                }
            }
        }

        /** @brief 预览区右上角「复制」按钮矩形：优先放在右侧留白、滚动条左侧，窄宽度时回退为浮层。 */
        ZufyUI::Rect PreviewCopyButtonRect()
        {
            const ZufyUI::Rect area = GetArrangedRect();
            const float scrollRight = scrollBarRight_ > 0.0f
                ? scrollBarRight_ : area.x + area.width;
            const float right = scrollRight - 13.0f;
            float left = right - kPreviewCopyButtonWidth;
            if (left < area.x + area.width + 4.0f)
            {
                left = area.x + area.width - kPreviewCopyButtonWidth - 8.0f;
            }
            return ZufyUI::Rect(left, area.y + 2.0f,
                kPreviewCopyButtonWidth, kPreviewCopyButtonHeight);
        }

        bool IsOverPreviewCopyButton(float x, float y)
        {
            if (!HasText())
            {
                return false;
            }
            const ZufyUI::Rect rect = PreviewCopyButtonRect();
            return x >= rect.x && x <= rect.x + rect.width
                && y >= rect.y && y <= rect.y + rect.height;
        }

        /** @brief 复制当前预览显示的文本（去掉行尾空白与首尾空行）。 */
        /** @brief 绘制预览区右上角「复制预览」按钮，复制后短暂显示「已复制」。 */
        void DrawPreviewCopyButton(ID2D1RenderTarget* renderTarget)
        {
            if (renderTarget == nullptr || !HasText())
            {
                return;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            const ZufyUI::Rect rect = PreviewCopyButtonRect();
            if (area.width <= 1.0f || rect.x + rect.width <= area.x
                || rect.y + rect.height > area.y + area.height)
            {
                return;
            }
            const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
            const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
            const ZufyUI::Color textColor = theme.Get(ZufyUI::ThemeRole::Text);
            const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
            const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
            const ZufyUI::Color border = theme.Get(ZufyUI::ThemeRole::Border);
            const bool copied = previewCopyFeedbackTimer_ > 0.0f;
            const bool hovered = hoveredPreviewCopy_;
            const ZufyUI::Color fill = copied
                ? ZufyUI::Color::Lerp(surface, accent, 0.22f)
                : (hovered ? ZufyUI::Color::Lerp(surface, accent, 0.16f)
                    : ZufyUI::Color::Lerp(surface, textColor, 0.07f));
            const ZufyUI::Color outline = ZufyUI::Color::Lerp(border, accent,
                (hovered || copied) ? 0.55f : 0.25f);
            const ZufyUI::Color labelColor = (hovered || copied) ? accent : secondary;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush;
            if (FAILED(renderTarget->CreateSolidColorBrush(fill.ToD2D(), fillBrush.GetAddressOf()))
                || !fillBrush
                || FAILED(renderTarget->CreateSolidColorBrush(outline.ToD2D(),
                    borderBrush.GetAddressOf())) || !borderBrush)
            {
                return;
            }
            const D2D1_ROUNDED_RECT button = D2D1::RoundedRect(
                D2D1::RectF(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height),
                6.0f, 6.0f);
            renderTarget->FillRoundedRectangle(button, fillBrush.Get());
            renderTarget->DrawRoundedRectangle(button, borderBrush.Get(), 1.0f);
            DrawPreviewTextInRect(renderTarget, copied ? L"已复制" : L"复制全文",
                MakeFont(11.0f, false, false, fonts::Role::UI), labelColor, rect);
        }

        /** @brief 当前内联编辑卡片在窗口客户区中的矩形。 */
        ZufyUI::Rect InlineCardClientRect()
        {
            const ZufyUI::Rect area = GetArrangedRect();
            const float contentLeft = area.x + 4.0f;
            const float contentWidth = std::max(0.0f, area.width - 16.0f);
            const float contentTop = PaintOriginY();
            const float top = contentTop + GetLineTopOffsetY(inlineCard_.line) + kInlineCardLinePad;
            return ZufyUI::Rect(contentLeft, top, contentWidth, inlineCard_.height);
        }

        /** @brief 内联卡片右上角「复制」按钮矩形。 */
        ZufyUI::Rect InlineCopyButtonRect()
        {
            const ZufyUI::Rect card = InlineCardClientRect();
            return ZufyUI::Rect(
                card.x + card.width - kInlineCardPadX - kInlineCopyButtonWidth,
                card.y + kInlineCardPadTop + (kInlineHeaderHeight - kInlineCopyButtonHeight) * 0.5f,
                kInlineCopyButtonWidth, kInlineCopyButtonHeight);
        }

        /** @brief 普通文本行内编辑框矩形：覆盖对应源行在预览中的全部折行，外观与正文一致。 */
        ZufyUI::Rect InlineLineEditRect()
        {
            const ZufyUI::Rect area = GetArrangedRect();
            const int lineCount = LineCount();
            if (area.width <= 1.0f || lineCount <= 0)
            {
                return {};
            }
            const int first = std::clamp(inlineLineEditFirst_, 0, lineCount - 1);
            const int last = std::clamp(inlineLineEditLast_, first, lineCount - 1);
            const float contentTop = PaintOriginY();
            const float top = contentTop + GetLineTopOffsetY(first);
            const float bottom = contentTop + GetLineTopOffsetY(last + 1);
            const float left = area.x + std::min(inlineLineEditInset_,
                std::max(0.0f, area.width - 48.0f));
            const float right = area.x + area.width - 12.0f
                - std::min(inlineLineEditRightInset_, std::max(0.0f, area.width - 60.0f));
            return ZufyUI::Rect(left, top - 2.0f, std::max(40.0f, right - left),
                std::max(20.0f, bottom - top + 4.0f));
        }

        /** @brief 行内片段编辑：按占位 Run 的实际排版矩形求并集，编辑框只覆盖被点击片段。 */
        bool InlineEditorTargetRect(ZufyUI::Rect& out)
        {
            if (!inlineLineEditSpanMode_)
            {
                out = InlineLineEditRect();
                return out.width > 0.0f && out.height > 0.0f;
            }
            float spare = 0.0f;
            if (!GetRichTextRangeRect(inlineLineEditFirst_, inlineRange_.startPosition,
                    inlineRange_.length, out, spare)) return false;
            // Enter 插入换行后按编辑框内容行数向下扩展高度，覆盖后续预览内容。
            const float contentHeight = inlineEditor_ ? inlineEditor_->GetContentHeight() : 0.0f;
            // 抵消 TextEdit 默认内边距，正文起点及基线与原字形重合。
            out = ZufyUI::Rect(out.x - 4.0f, out.y - 2.0f, inlineWidth_ + 8.0f,
                std::max(out.height, contentHeight) + 4.0f);
            return true;
        }

        /** @brief 行内编辑框超出预览视口时滚动使其完整可见。 */
        void EnsureInlineLineEditVisible()
        {
            if (!inlineLineEditActive_)
            {
                return;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            if (area.height <= 1.0f)
            {
                return;
            }
            ZufyUI::Rect target;
            if (!InlineEditorTargetRect(target))
            {
                return;
            }
            EnsureEditRectVisible(target);
        }

        void EnsureEditRectVisible(const ZufyUI::Rect& target)
        {
            const auto area = GetArrangedRect();
            constexpr float margin = 12.0f;
            float delta = 0.0f;
            if (target.y < area.y + margin)
            {
                delta = target.y - (area.y + margin);
            }
            else if (target.y + target.height > area.y + area.height - margin)
            {
                delta = target.y + target.height - (area.y + area.height - margin);
            }
            if (std::fabs(delta) > 0.5f)
            {
                SnapScrollOffsetY(std::max(0.0f, GetScrollOffsetY() + delta));
            }
        }

        /** @brief 让内联源码编辑框跟随卡片位置与滚动偏移。 */
        void ArrangeInlineEditor()
        {
            if (!inlineEditor_)
            {
                return;
            }
            if (inlineLineEditActive_)
            {
                ZufyUI::Rect target;
                if (!InlineEditorTargetRect(target))
                {
                    return;
                }
                if (std::fabs(target.x - lastInlineEditorRect_.x) < 0.25f
                    && std::fabs(target.y - lastInlineEditorRect_.y) < 0.25f
                    && std::fabs(target.width - lastInlineEditorRect_.width) < 0.25f
                    && std::fabs(target.height - lastInlineEditorRect_.height) < 0.25f)
                {
                    return;
                }
                lastInlineEditorRect_ = target;
                inlineEditor_->Arrange(target);
                return;
            }
            if (!inlineCardPresent_ || inlineCard_.line < 0
                || inlineCard_.height <= 0.0f)
            {
                return;
            }
            const ZufyUI::Rect card = InlineCardClientRect();
            const InlineCardGeometry geometry = ComputeInlineCardGeometry(
                inlineCard_.editorHeight, inlineCard_.previewHeight);
            const ZufyUI::Rect target(
                card.x + kInlineCardPadX,
                card.y + geometry.editorY,
                std::max(20.0f, card.width - kInlineCardPadX * 2.0f),
                inlineCard_.editorHeight);
            if (std::fabs(target.x - lastInlineEditorRect_.x) < 0.25f
                && std::fabs(target.y - lastInlineEditorRect_.y) < 0.25f
                && std::fabs(target.width - lastInlineEditorRect_.width) < 0.25f
                && std::fabs(target.height - lastInlineEditorRect_.height) < 0.25f)
            {
                return;
            }
            lastInlineEditorRect_ = target;
            inlineEditor_->Arrange(target);
        }

        /** @brief 绘制内联编辑卡片：标题栏、复制按钮、分隔线与下方实时渲染预览。 */
        void DrawInlineCard(ID2D1RenderTarget* renderTarget, const ZufyUI::Rect& area)
        {
            if (renderTarget == nullptr || !inlineCardPresent_ || inlineCard_.line < 0
                || inlineCard_.height <= 0.0f)
            {
                return;
            }
            const ZufyUI::Rect card = InlineCardClientRect();
            if (card.y + card.height < area.y || card.y > area.y + area.height)
            {
                return;   // 卡片在可见区外
            }
            const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
            const ZufyUI::Color surface = theme.Get(ZufyUI::ThemeRole::Surface);
            const ZufyUI::Color textColor = theme.Get(ZufyUI::ThemeRole::Text);
            const ZufyUI::Color secondary = theme.Get(ZufyUI::ThemeRole::TextSecondary);
            const ZufyUI::Color accent = theme.Get(ZufyUI::ThemeRole::Accent);
            const ZufyUI::Color border = theme.Get(ZufyUI::ThemeRole::Border);
            const ZufyUI::Color danger = theme.Get(ZufyUI::ThemeRole::Danger);
            const ZufyUI::Color cardFill = ZufyUI::Color::Lerp(surface, textColor,
                theme.isDark ? 0.10f : 0.055f);
            const ZufyUI::Color cardBorder = ZufyUI::Color::Lerp(border, accent, 0.35f);
            const ZufyUI::Color dividerColor = ZufyUI::Color::Lerp(border, textColor, 0.10f);
            const InlineCardGeometry geometry = ComputeInlineCardGeometry(
                inlineCard_.editorHeight, inlineCard_.previewHeight);

            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> accentBrush;
            if (FAILED(renderTarget->CreateSolidColorBrush(cardFill.ToD2D(),
                    fillBrush.GetAddressOf())) || !fillBrush
                || FAILED(renderTarget->CreateSolidColorBrush(cardBorder.ToD2D(),
                    borderBrush.GetAddressOf())) || !borderBrush
                || FAILED(renderTarget->CreateSolidColorBrush(textColor.ToD2D(),
                    textBrush.GetAddressOf())) || !textBrush
                || FAILED(renderTarget->CreateSolidColorBrush(accent.ToD2D(),
                    accentBrush.GetAddressOf())) || !accentBrush)
            {
                return;
            }
            const D2D1_ROUNDED_RECT cardRect = D2D1::RoundedRect(
                D2D1::RectF(card.x, card.y, card.x + card.width, card.y + card.height),
                10.0f, 10.0f);
            renderTarget->FillRoundedRectangle(cardRect, fillBrush.Get());
            renderTarget->DrawRoundedRectangle(cardRect, borderBrush.Get(), 1.0f);

            const ZufyUI::FontSpec labelFont = MakeFont(11.5f, true, false, fonts::Role::UI);
            const float labelWidth = MeasurePreviewTextWidth(inlineCard_.label, labelFont);
            DrawPreviewTextInRect(renderTarget, inlineCard_.label, labelFont, accent,
                ZufyUI::Rect(card.x + kInlineCardPadX, card.y + kInlineCardPadTop,
                    std::max(12.0f, labelWidth + 6.0f), kInlineHeaderHeight));

            const ZufyUI::Rect copyRect = InlineCopyButtonRect();
            const bool copied = inlineCopyFeedbackTimer_ > 0.0f;
            const bool hovered = hoveredInlineCopy_;
            const ZufyUI::Color copyFill = copied
                ? ZufyUI::Color::Lerp(cardFill, accent, 0.22f)
                : (hovered ? ZufyUI::Color::Lerp(cardFill, accent, 0.16f)
                    : ZufyUI::Color::Lerp(cardFill, textColor, 0.07f));
            const ZufyUI::Color copyOutline = ZufyUI::Color::Lerp(border, accent,
                (hovered || copied) ? 0.55f : 0.25f);
            const ZufyUI::Color copyLabel = (hovered || copied) ? accent : secondary;
            fillBrush->SetColor(copyFill.ToD2D());
            borderBrush->SetColor(copyOutline.ToD2D());
            const D2D1_ROUNDED_RECT copyButton = D2D1::RoundedRect(
                D2D1::RectF(copyRect.x, copyRect.y, copyRect.x + copyRect.width,
                    copyRect.y + copyRect.height),
                5.0f, 5.0f);
            renderTarget->FillRoundedRectangle(copyButton, fillBrush.Get());
            renderTarget->DrawRoundedRectangle(copyButton, borderBrush.Get(), 1.0f);
            DrawPreviewTextInRect(renderTarget, copied ? L"已复制" : L"复制",
                MakeFont(11.0f, false, false, fonts::Role::UI), copyLabel, copyRect);

            borderBrush->SetColor(dividerColor.ToD2D());
            const float dividerY = card.y + geometry.dividerY + 0.5f;
            renderTarget->DrawLine(
                D2D1::Point2F(card.x + kInlineCardPadX, dividerY),
                D2D1::Point2F(card.x + card.width - kInlineCardPadX, dividerY),
                borderBrush.Get(), 1.0f);

            const ZufyUI::Rect inner(
                card.x + kInlineCardPadX,
                card.y + geometry.previewY,
                std::max(1.0f, card.width - kInlineCardPadX * 2.0f),
                std::max(1.0f, inlineCard_.previewHeight));
            if (inlineCard_.blockEdit)
            {
                DrawPreviewTextInRect(renderTarget,
                    L"\u70B9\u51FB\u5176\u4ED6\u533A\u57DF\u5B8C\u6210\u5E76\u91CD\u65B0\u6E32\u67D3 \u00B7 Esc \u5B8C\u6210 \u00B7 Ctrl+S \u4FDD\u5B58",
                    MakeFont(11.5f, false, false, fonts::Role::UI), secondary, inner);
                return;
            }
            if (inlineCard_.empty)
            {
                return;   // 空公式不渲染任何内容，也不显示校验错误。
            }
            if (!inlineCard_.valid || !inlineCard_.hasRenderable)
            {
                const std::wstring message = inlineCard_.statusText.empty()
                    ? L"\u8BED\u6CD5\u9519\u8BEF\uFF0C\u8BF7\u68C0\u67E5\u6E90\u7801\u3002"
                    : inlineCard_.statusText;
                DrawPreviewTextInRect(renderTarget, message,
                    MakeFont(11.5f, false, false, fonts::Role::UI), danger, inner);
                return;
            }
            if (inlineCard_.math)
            {
                const MathTypeset& formula = inlineCard_.formula;
                if (!formula.valid() || formula.width <= 0.0f)
                {
                    return;
                }
                const float formulaHeight = std::max(1.0f, formula.ascent + formula.descent);
                const float scale = std::min(1.0f, std::min(inner.width / formula.width,
                    inner.height / formulaHeight));
                const float originX = inner.x + (inner.width - formula.width * scale) * 0.5f;
                const float originY = inner.y + (inner.height - formulaHeight * scale) * 0.5f;
                if (scale >= 0.999f)
                {
                    DrawMathTypeset(renderTarget, formula, originX, originY + formula.ascent,
                        textColor);
                }
                else
                {
                    D2D1_MATRIX_3X2_F oldTransform{};
                    renderTarget->GetTransform(&oldTransform);
                    const D2D1_MATRIX_3X2_F transform = D2D1::Matrix3x2F::Scale(scale, scale)
                        * D2D1::Matrix3x2F::Translation(originX, originY);
                    renderTarget->SetTransform(transform);
                    DrawMathTypeset(renderTarget, formula, 0.0f, formula.ascent, textColor);
                    renderTarget->SetTransform(oldTransform);
                }
                return;
            }
            const float layoutWidth = inlineCard_.isFlowchart
                ? inlineCard_.flowLayout.width : inlineCard_.sequenceLayout.width;
            const float layoutHeight = inlineCard_.isFlowchart
                ? inlineCard_.flowLayout.height : inlineCard_.sequenceLayout.height;
            if (layoutWidth <= 0.0f || layoutHeight <= 0.0f)
            {
                return;
            }
            const float scale = std::min(1.0f, std::min(inner.width / layoutWidth,
                inner.height / layoutHeight));
            const float originX = inner.x + (inner.width - layoutWidth * scale) * 0.5f;
            const float originY = inner.y + (inner.height - layoutHeight * scale) * 0.5f;
            const MermaidDiagramPalette palette = AppThemeMermaidPalette();
            if (scale >= 0.999f)
            {
                if (inlineCard_.isFlowchart)
                {
                    DrawMermaidFlowchartDiagram(renderTarget, inlineCard_.chart,
                        inlineCard_.flowLayout, originX, originY, palette);
                }
                else
                {
                    DrawMermaidSequenceDiagram(renderTarget, inlineCard_.sequence,
                        inlineCard_.sequenceLayout, originX, originY, palette);
                }
            }
            else
            {
                D2D1_MATRIX_3X2_F oldTransform{};
                renderTarget->GetTransform(&oldTransform);
                const D2D1_MATRIX_3X2_F transform = D2D1::Matrix3x2F::Scale(scale, scale)
                    * D2D1::Matrix3x2F::Translation(originX, originY);
                renderTarget->SetTransform(transform);
                if (inlineCard_.isFlowchart)
                {
                    DrawMermaidFlowchartDiagram(renderTarget, inlineCard_.chart,
                        inlineCard_.flowLayout, 0.0f, 0.0f, palette);
                }
                else
                {
                    DrawMermaidSequenceDiagram(renderTarget, inlineCard_.sequence,
                        inlineCard_.sequenceLayout, 0.0f, 0.0f, palette);
                }
                renderTarget->SetTransform(oldTransform);
            }
        }

        void DrawEmbedded(ID2D1RenderTarget* renderTarget)
        {
            if (renderTarget == nullptr
                || (embeddedImages_.empty() && embeddedDiagrams_.empty()
                    && embeddedSequences_.empty() && embeddedMath_.empty()
                    && embeddedBullets_.empty() && embeddedCode_.empty()
                    && embeddedCheckboxes_.empty() && !inlineCardPresent_))
            {
                return;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            if (area.width <= 0.0f || area.height <= 0.0f)
            {
                return;
            }
            const float contentLeft = area.x + 4.0f;
            const float contentWidth = std::max(0.0f, area.width - 16.0f);
            const float contentTop = PaintOriginY();
            // 嵌入项均按行号升序构建：先求可见行区间再二分裁剪，长文档滚动时不再逐项遍历。
            int firstVisibleLine = 0, lastVisibleLine = -1;
            GetVisibleLineRange(firstVisibleLine, lastVisibleLine);
            if (lastVisibleLine < firstVisibleLine)
            {
                return;
            }
            const int minLine = firstVisibleLine - 2;
            const int maxLine = lastVisibleLine + 2;
            const auto firstAtOrAfter = [](const auto& items, int line)
            {
                return std::lower_bound(items.begin(), items.end(), line,
                    [](const auto& item, int value)
                    {
                        return item.line < value;
                    });
            };
            renderTarget->PushAxisAlignedClip(
                D2D1::RectF(area.x, area.y, area.x + area.width - 8.0f, area.y + area.height),
                D2D1_ANTIALIAS_MODE_ALIASED);
            for (auto it = firstAtOrAfter(embeddedImages_, minLine);
                it != embeddedImages_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedImage& item = *it;
                if (!item.pendingUrl.empty())
                {
                    const auto label = (item.failed ? L"[加载失败 · 阅读菜单重试] " : L"[加载中] ") + (item.alt.empty() ? item.pendingUrl : item.alt);
                    DrawPreviewTextInRect(renderTarget, label, MakeFont(13.0f), GetUiPalette().text,
                        ZufyUI::Rect(contentLeft, contentTop + GetLineTopOffsetY(item.line) + 6.0f,
                            contentWidth, item.height));
                    continue;
                }
                if (!item.image || item.image->IsNull() || item.width <= 0.0f
                    || item.height <= 0.0f)
                {
                    continue;
                }
                const auto rect = ImageRect(item);
                if (rect.y + rect.height < area.y || rect.y > area.y + area.height) continue;
                item.image->Draw(renderTarget, rect);
                if (selectedImage_ < embeddedImages_.size() && &item == &embeddedImages_[selectedImage_])
                {
                    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
                    if (SUCCEEDED(renderTarget->CreateSolidColorBrush(GetUiPalette().accent.ToD2D(),
                            brush.GetAddressOf())))
                        renderTarget->DrawRectangle(D2D1::RectF(rect.x, rect.y,
                            rect.x + rect.width, rect.y + rect.height), brush.Get(), 3.0f);
                }
            }
            const MermaidDiagramPalette mermaidPalette = AppThemeMermaidPalette();
            for (auto it = firstAtOrAfter(embeddedDiagrams_, minLine);
                it != embeddedDiagrams_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedDiagram& item = *it;
                const float top = contentTop + GetLineTopOffsetY(item.line) + 8.0f;
                if (top + item.layout.height < area.y || top > area.y + area.height)
                {
                    continue;
                }
                const float left = contentLeft
                    + std::max(0.0f, (contentWidth - item.layout.width) * 0.5f);
                DrawMermaidFlowchartDiagram(renderTarget, item.chart, item.layout, left, top,
                    mermaidPalette);
            }
            for (auto it = firstAtOrAfter(embeddedSequences_, minLine);
                it != embeddedSequences_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedSequence& item = *it;
                const float top = contentTop + GetLineTopOffsetY(item.line) + 8.0f;
                if (top + item.layout.height < area.y || top > area.y + area.height)
                {
                    continue;
                }
                const float left = contentLeft
                    + std::max(0.0f, (contentWidth - item.layout.width) * 0.5f);
                DrawMermaidSequenceDiagram(renderTarget, item.sequence, item.layout, left, top,
                    mermaidPalette);
            }
            const ZufyUI::Color mathColor = ZufyUI::ThemeManager::AppTheme()
                .Get(ZufyUI::ThemeRole::Text);
            for (auto it = firstAtOrAfter(embeddedMath_, minLine);
                it != embeddedMath_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedMath& item = *it;
                if (item.formula.ops.empty() || item.formula.width <= 0.0f)
                {
                    continue;
                }
                const float lineOffset = GetLineTopOffsetY(item.line);
                const float nextOffset = GetLineTopOffsetY(item.line + 1);
                const float lineHeight = nextOffset > lineOffset
                    ? nextOffset - lineOffset
                    : item.formula.ascent + item.formula.descent + 4.0f;
                const float top = contentTop + lineOffset;
                if (top + lineHeight < area.y || top > area.y + area.height)
                {
                    continue;
                }
                const float baseline = top
                    + (lineHeight - (item.formula.ascent + item.formula.descent)) * 0.5f
                    + item.formula.ascent;
                float left = item.display
                    ? contentLeft + std::max(0.0f, (contentWidth - item.formula.width) * 0.5f)
                    : contentLeft + item.x;
                if (!item.display && inlineLineEditSpanMode_ && item.line == inlineLineEditFirst_
                    && left >= lastInlineEditorRect_.x + 4.0f + inlineOriginalWidth_ - 0.5f)
                {
                    left += inlineWidth_ - inlineOriginalWidth_;
                }
                DrawMathTypeset(renderTarget, item.formula, left, baseline, mathColor);
            }
            for (auto it = firstAtOrAfter(embeddedBullets_, minLine);
                it != embeddedBullets_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedBullet& item = *it;
                const float lineOffset = GetLineTopOffsetY(item.line);
                const float nextOffset = GetLineTopOffsetY(item.line + 1);
                const float lineHeight = nextOffset > lineOffset
                    ? nextOffset - lineOffset
                    : item.font.size * 1.4f;
                if (contentTop + lineOffset + lineHeight < area.y
                    || contentTop + lineOffset > area.y + area.height)
                {
                    continue;
                }
                // 行距放大后正文基线相对行盒下移，按正文命中框中心叠绘才能保持符号与文字齐平。
                const float textCenter = GetLineTextCenterOffsetY(item.line);
                const float bulletTop = contentTop + lineOffset + textCenter - lineHeight * 0.5f;
                if (bulletTop + lineHeight < area.y || bulletTop > area.y + area.height)
                {
                    continue;
                }
                const float glyphWidth = item.width > 0.0f ? item.width
                    : std::max(4.0f, MeasurePreviewTextWidth(item.glyph, item.font));
                DrawPreviewTextInRect(renderTarget, item.glyph, item.font, item.color,
                    ZufyUI::Rect(contentLeft + item.x, bulletTop, glyphWidth, lineHeight));
            }
            for (auto it = firstAtOrAfter(embeddedCheckboxes_, minLine);
                it != embeddedCheckboxes_.end() && it->line <= maxLine; ++it)
            {
                const PreviewEmbeddedCheckbox& item = *it;
                const float lineOffset = GetLineTopOffsetY(item.line);
                const float nextOffset = GetLineTopOffsetY(item.line + 1);
                const float lineHeight = nextOffset > lineOffset
                    ? nextOffset - lineOffset : item.size * 1.5f;
                const float textCenter = GetLineTextCenterOffsetY(item.line);
                const float boxTop = contentTop + lineOffset + textCenter - item.size * 0.5f;
                if (boxTop + lineHeight < area.y || boxTop > area.y + area.height)
                {
                    continue;
                }
                const float boxLeft = contentLeft + item.x;
                const D2D1_ROUNDED_RECT box = D2D1::RoundedRect(
                    D2D1::RectF(boxLeft, boxTop, boxLeft + item.size, boxTop + item.size),
                    4.0f, 4.0f);
                const ZufyUI::Theme& th = ZufyUI::ThemeManager::AppTheme();
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
                if (item.checked)
                {
                    if (FAILED(renderTarget->CreateSolidColorBrush(
                            th.Get(ZufyUI::ThemeRole::Accent).ToD2D(), brush.GetAddressOf()))
                        || !brush)
                    {
                        continue;
                    }
                    renderTarget->FillRoundedRectangle(box, brush.Get());
                    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> checkBrush;
                    if (SUCCEEDED(renderTarget->CreateSolidColorBrush(
                            th.Get(ZufyUI::ThemeRole::TextOnAccent).ToD2D(),
                            checkBrush.GetAddressOf())) && checkBrush)
                    {
                        const float x1 = boxLeft + item.size * 0.24f;
                        const float y1 = boxTop + item.size * 0.52f;
                        const float x2 = boxLeft + item.size * 0.42f;
                        const float y2 = boxTop + item.size * 0.70f;
                        const float x3 = boxLeft + item.size * 0.78f;
                        const float y3 = boxTop + item.size * 0.30f;
                        renderTarget->DrawLine(D2D1::Point2F(x1, y1),
                            D2D1::Point2F(x2, y2), checkBrush.Get(), 2.0f);
                        renderTarget->DrawLine(D2D1::Point2F(x2, y2),
                            D2D1::Point2F(x3, y3), checkBrush.Get(), 2.0f);
                    }
                }
                else
                {
                    if (FAILED(renderTarget->CreateSolidColorBrush(
                            th.Get(ZufyUI::ThemeRole::Border).ToD2D(), brush.GetAddressOf()))
                        || !brush)
                    {
                        continue;
                    }
                    renderTarget->DrawRoundedRectangle(box, brush.Get(), 1.5f);
                }
            }
            DrawHorizontalRules(renderTarget, area);
            DrawCodeCopyButtons(renderTarget, area);
            DrawInlineCard(renderTarget, area);
            renderTarget->PopAxisAlignedClip();
        }

        /** @brief 代码块与表格的渐显过渡：仅对新建/重置的区块绘制柔和淡出遮罩，不做整页遮罩闪烁。 */
        void DrawRevealVeil(ID2D1RenderTarget* renderTarget)
        {
            if (renderTarget == nullptr || revealBlocks_.empty() || revealElapsed_.empty())
            {
                return;
            }
            const ZufyUI::Rect area = GetArrangedRect();
            if (area.width <= 1.0f || area.height <= 1.0f)
            {
                return;
            }
            int firstVisibleLine = 0, lastVisibleLine = -1;
            GetVisibleLineRange(firstVisibleLine, lastVisibleLine);
            if (lastVisibleLine < firstVisibleLine)
            {
                return;
            }
            const ZufyUI::Color surface = ZufyUI::ThemeManager::AppTheme()
                .Get(ZufyUI::ThemeRole::Surface);
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (FAILED(renderTarget->CreateSolidColorBrush(surface.ToD2D(), brush.GetAddressOf()))
                || !brush)
            {
                return;
            }
            const float contentLeft = area.x + 4.0f;
            const float contentWidth = std::max(0.0f, area.width - 16.0f);
            if (contentWidth <= 1.0f)
            {
                return;
            }
            const float contentTop = PaintOriginY();
            renderTarget->PushAxisAlignedClip(
                D2D1::RectF(area.x, area.y, area.x + area.width - 8.0f, area.y + area.height),
                D2D1_ANTIALIAS_MODE_ALIASED);
            const auto setAlpha = [&](float alpha)
            {
                ZufyUI::Color color = surface;
                color.a = std::clamp(alpha, 0.0f, 1.0f);
                brush->SetColor(color.ToD2D());
            };
            for (const PreviewRevealBlock& block : revealBlocks_)
            {
                const auto found = revealElapsed_.find(block.key);
                if (found == revealElapsed_.end() || found->second >= kRevealDuration)
                {
                    continue;
                }
                if (block.lastLine < firstVisibleLine - 1 || block.firstLine > lastVisibleLine + 1)
                {
                    continue;   // 屏外区块不参与遮罩绘制
                }
                const float t = std::min(1.0f, found->second / kRevealDuration);
                const float eased = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
                const float veil = (1.0f - eased) * 0.90f;
                if (veil <= 0.002f)
                {
                    continue;
                }
                const float top = contentTop + GetLineTopOffsetY(block.firstLine) - block.padTop;
                const float bottom = contentTop + GetLineTopOffsetY(block.lastLine + 1)
                    + block.padBottom;
                if (bottom < area.y || top > area.y + area.height)
                {
                    continue;
                }
                setAlpha(veil);
                const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                    D2D1::RectF(contentLeft, top, contentLeft + contentWidth, bottom),
                    block.radius, block.radius);
                renderTarget->FillRoundedRectangle(rr, brush.Get());
            }
            renderTarget->PopAxisAlignedClip();
        }

        void PlaceScrollBar()
        {
            if (scrollBarRight_ <= 0.0f)
            {
                return;
            }
            RefreshChildren();
            const auto& children = GetChildren();
            if (children.empty() || !children[0] || !children[0]->IsVisible())
            {
                return;
            }
            ZufyUI::UIElement* bar = children[0];   // 基类 RefreshChildren 先放纵向滚动条
            const ZufyUI::Rect rect = bar->GetArrangedRect();
            const float targetX = scrollBarRight_ - rect.width;
            if (std::abs(rect.x - targetX) > 0.5f)
            {
                bar->Arrange(ZufyUI::Rect(targetX, rect.y, rect.width, rect.height));
            }
        }

        float scrollBarRight_ = 0.0f;
        bool overlayScrollBarVisible_ = false;
        std::size_t selectedImage_ = std::string::npos;

        void ClearImageSelection()
        {
            if (selectedImage_ == std::string::npos) return;
            selectedImage_ = std::string::npos;
            RequestRepaint();
        }

        ZufyUI::Rect ImageRect(const PreviewEmbeddedImage& item)
        {
            const auto area = GetArrangedRect();
            const float width = std::max(0.0f, area.width - 16.0f);
            return ZufyUI::Rect(area.x + 4.0f + (width - item.width) * 0.5f,
                PaintOriginY() + GetLineTopOffsetY(item.line) + 6.0f, item.width, item.height);
        }

        void IndexPendingImages(std::size_t first)
        {
            for (auto i = first; i < embeddedImages_.size(); ++i)
            {
                const auto& url = embeddedImages_[i].remoteUrl;
                if (!url.empty()) pendingImages_[url].push_back(i);
            }
        }
        std::unordered_map<std::wstring, std::vector<std::size_t>> pendingImages_;
        std::size_t imageBegin_ = 0, imageEnd_ = 0;
        std::vector<PreviewEmbeddedImage> embeddedImages_;
        std::vector<PreviewEmbeddedDiagram> embeddedDiagrams_;
        std::vector<PreviewEmbeddedSequence> embeddedSequences_;
        std::vector<PreviewEmbeddedMath> embeddedMath_;
        std::vector<PreviewEmbeddedBullet> embeddedBullets_;
        std::vector<PreviewEmbeddedCheckbox> embeddedCheckboxes_;
        std::vector<PreviewEmbeddedCode> embeddedCode_;
        std::vector<int> ruleLines_;
        std::vector<PreviewRevealBlock> revealBlocks_;
        std::unordered_map<int, float> revealElapsed_;
        int activeCodeBlockId_ = -1;
        int hoveredCodeBlock_ = -1;
        int hoveredCodeFoldBlock_ = -1;
        int hoveredCodeFooterBlock_ = -1;
        int copiedCodeBlock_ = -1;
        float copyFeedbackTimer_ = 0.0f;
        std::shared_ptr<ZufyUI::TextEdit> inlineEditor_;
        std::shared_ptr<ZufyUI::TextEdit> cellEditor_;
        PreviewInlineCard inlineCard_;
        bool inlineCardPresent_ = false;
        std::wstring inlineSourceText_;
        std::vector<float> richMinHeights_;
        ZufyUI::Rect lastInlineEditorRect_;
        ZufyUI::Rect lastCellEditorRect_;
        bool hoveredInlineCopy_ = false;
        float inlineCopyFeedbackTimer_ = 0.0f;
        bool hoveredPreviewCopy_ = false;
        float previewCopyFeedbackTimer_ = 0.0f;
        int clickedGlyph_ = -1;
        DWRITE_TEXT_RANGE inlineRange_{};
        float inlineOriginalWidth_ = 0.0f;
        float inlineMaxWidth_ = 0.0f;
        float inlineWidth_ = 0.0f;
        bool inlineLineEditActive_ = false;
        bool inlineLineEditSpanMode_ = false;
        int inlineLineEditFirst_ = 0;
        int inlineLineEditLast_ = 0;
        float inlineLineEditInset_ = 0.0f;
        float inlineLineEditRightInset_ = 0.0f;
        int cellEditTableId_ = -1;
        int cellEditRow_ = 0;
        int cellEditColumn_ = 0;
        bool deferClickUntilRelease_ = false;
        int deferredClickPos_ = -1;
        float mouseDownX_ = 0.0f;
        float mouseDownY_ = 0.0f;
        CellRangeSelection cellRangeSelection_;
        bool pendingCell_ = false;
        float cellDownX_ = 0.0f;
        float cellDownY_ = 0.0f;
        int cellAnchorTable_ = -1;
        int cellAnchorRow_ = 0;
        int cellAnchorColumn_ = 0;
    };
}
