#pragma once

#include "AppUi.h"

namespace easypad
{
    /** @brief 编辑器纵向滚动条：每帧从 Scintilla 拉取行范围，交互与预览滚动条一致。 */
    class EditorScrollBar final : public ZufyUI::ScrollBar
    {
    public:
        using RefreshHandler = std::function<void()>;

        EditorScrollBar() : ZufyUI::ScrollBar(true)
        {
            SetBarWidth(10.0f);
            SetMinLength(26.0f);
            SetHitExtra(4.0f);
            // 分屏/编辑模式需要始终清晰可见的滚动条：关闭空闲缩小，避免静止后淡成细线。
            SetAutoShrink(false);
            SetIdleDelay(2.0f);
        }

        void SetRefreshHandler(RefreshHandler handler) { refresh_ = std::move(handler); }

        void UpdateAnimation(float deltaTime) override
        {
            if (refresh_)
            {
                refresh_();
            }
            ZufyUI::ScrollBar::UpdateAnimation(deltaTime);
        }

    private:
        RefreshHandler refresh_;
    };

    /** @brief 大纲侧边栏：驱动宽度展开/收起，并每帧回调刷新当前章节。 */
    class OutlineSidebar final : public ZufyUI::Card
    {
    public:
        std::function<void()> onFrame;
        std::function<void()> onWidthChanged;
        /** @brief 宽度动画结束回调：用于在展开动画完成后显示内容，避免动画期间内容溢出卡片。 */
        std::function<void()> onAnimationFinished;

        void AnimateWidthTo(float target, bool hideWhenDone)
        {
            startWidth_ = GetWidth();
            elapsed_ = 0.0f;
            targetWidth_ = std::max(0.0f, target);
            hideWhenDone_ = hideWhenDone;
            animating_ = true;
            if (targetWidth_ > 0.0f)
            {
                SetVisible(true);
            }
            // 显式宽度 0 在 ZufyUI 布局中等价于“未设置”，会退回内容期望宽度（最近文件列表等），
            // 动画从 0 起步时导致侧边栏短暂占据内容宽度并挤偏右侧大纲栏；可见动画期间保持极小正宽度。
            if (visible_ && GetWidth() <= 0.0f)
            {
                SetWidth(kMinVisibleWidth);
            }
            RequestRepaint();
        }

        void HideImmediately()
        {
            animating_ = false;
            SetVisible(false);
            SetWidth(0.0f);
            RequestRepaint();
        }

        bool IsAnimating() const { return animating_; }
        bool HasActiveAnimation() const override
        {
            return animating_ || ZufyUI::Card::HasActiveAnimation();
        }

        void UpdateAnimation(float deltaTime) override
        {
            bool needsFrame = false;
            if (animating_)
            {
                elapsed_ += std::max(0.0f, deltaTime);
                const float progress = workspace::SidebarProgress(elapsed_);
                if (progress >= 1.0f)
                {
                    SetWidth(targetWidth_);
                    animating_ = false;
                    if (hideWhenDone_ && targetWidth_ <= 0.0f)
                    {
                        SetVisible(false);
                    }
                    if (onWidthChanged)
                    {
                        onWidthChanged();
                    }
                    if (onAnimationFinished)
                    {
                        onAnimationFinished();
                    }
                    // 完成帧同步了最终宽度 / 可见性，必须请求一次重绘，
                    // 否则最终布局校正可能延迟到下一次外部事件才显示。
                    needsFrame = true;
                }
                else
                {
                    SetWidth(std::max(kMinVisibleWidth,
                        startWidth_ + (targetWidth_ - startWidth_) * progress));
                    needsFrame = true;
                    if (onWidthChanged)
                    {
                        onWidthChanged();
                    }
                }
            }
            if (onFrame)
            {
                onFrame();
            }
            if (needsFrame)
            {
                RequestRepaint();
            }
            ZufyUI::Card::UpdateAnimation(deltaTime);
        }

    private:
        static constexpr float kMinVisibleWidth = 0.01f;
        float startWidth_ = 0.0f;
        float elapsed_ = 0.0f;
        float targetWidth_ = 0.0f;
        bool hideWhenDone_ = false;
        bool animating_ = false;
        bool fading_ = false;
    };

    // 将选中标记绘制在整行内，使关闭按钮和文档名随拖动一起移动。
    class DocumentTab final : public ZufyUI::RowBox
    {
    public:
        void Select(bool active)
        {
            active_ = active;
            RequestRepaint();
        }

        void Draw(ID2D1RenderTarget* rt) override
        {
            if (!active_ || !rt) return;
            const auto r = GetArrangedRect();
            if (r.width < 20.0f) return;
            const auto& p = GetUiPalette();
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (FAILED(rt->CreateSolidColorBrush(p.selected.ToD2D(), brush.GetAddressOf()))) return;
            rt->FillRoundedRectangle(D2D1::RoundedRect(r.ToD2D(), 7, 7), brush.Get());
            brush->SetColor(p.accent.ToD2D());
            const float y = r.y + r.height;
            rt->FillRoundedRectangle(D2D1::RoundedRect(
                D2D1::RectF(r.x + 9, y - 2, r.x + r.width - 9, y), 1, 1), brush.Get());
        }

    private:
        bool active_ = false;
    };

    /**
     * @brief 标签栏行容器：在 RowBox 布局之上提供「左右拖动排序」能力。
     *
     * 设计要点：
     *  - 拖动期间不重建子元素，也不修改布局；通过 GetChildRenderTransform 给标签叠加绘制平移：
     *    被拖动标签实时跟随鼠标，其余标签平滑移动到目标槽位；
     *  - 插入位置由被拖动标签中心与其余标签（保持原相对顺序、紧凑排列）的中点比较得出，
     *    结果限制在 [0, N-1]，因此拖到最左/最右或鼠标移出标签栏都能得到确定结果；
     *  - 松开鼠标后由宿主应用提交新顺序并重建标签，重建后通过 PlayLanding 把每个标签
     *    从松开瞬间的位置平滑过渡到新槽位（落位动画）；
     *  - 偏移只影响绘制，不影响布局与命中测试；拖动期间由本元素独占鼠标捕获，
     *    捕获被系统夺走时自动取消，不改变文档顺序。
     */
    class TabStripRow final : public ZufyUI::RowBox
    {
    public:
        using ReorderHandler = std::function<void(const std::vector<int>& order,
            const std::vector<float>& landingOffsets)>;

        /** @brief 设置排序提交回调：order 为文档下标的新顺序，landingOffsets 按槽位给出初始视觉偏移。 */
        void SetReorderHandler(ReorderHandler handler)
        {
            reorderHandler_ = std::move(handler);
        }

        /** @brief 是否有标签正在拖动（用于避免拖动结束时误触发标签切换）。 */
        bool IsDragActive() const
        {
            return dragActive_;
        }

        /** @brief 是否处于标签拖拽手势中（已按下待超过阈值，或正在拖动）。 */
        bool IsDragInteractionActive() const
        {
            return pending_ || dragActive_;
        }

        /** @brief 标签重建后同步文档数量（不含末尾“+”按钮）。 */
        void SetDocumentCount(int count)
        {
            docCount_ = count > 0 ? count : 0;
        }

        /** @brief 标签按下：记录起点并接管鼠标捕获；横向移动超过阈值后进入拖动。 */
        void ArmDrag(int docIndex, int docCount, float x, float y)
        {
            (void)y;   // 只按横向位移判定拖动
            CancelDragImmediate();
            RefreshChildren();
            const std::vector<ZufyUI::UIElement*>& children = GetChildren();
            if (docCount < 1 || docIndex < 0 || docIndex >= docCount
                || docCount > static_cast<int>(children.size()))
            {
                return;
            }
            docCount_ = docCount;
            pending_ = true;
            pendingDoc_ = docIndex;
            dragStartX_ = x;
            lastPointerX_ = x;
            const ZufyUI::Rect rect = children[static_cast<size_t>(docIndex)]->GetArrangedRect();
            grabOffset_ = ZufyUI::clamp(x - rect.x, 0.0f, rect.width);
            if (ZufyUI::Window* window = GetWindow())
            {
                window->SetMouseCapture(this);
            }
        }

        void OnMouseMove(float x, float y) override
        {
            (void)y;   // 拖动只跟随横向位置
            if (!pending_ && !dragActive_)
            {
                return;
            }
            lastPointerX_ = x;
            if (!dragActive_)
            {
                // 超过阈值才进入拖动，避免影响普通点击
                if (std::fabs(x - dragStartX_) < kDragThreshold)
                {
                    return;
                }
                if (!BeginDragVisual())
                {
                    pending_ = false;
                    if (ZufyUI::Window* window = GetWindow())
                    {
                        window->ReleaseMouseCapture(this);
                    }
                    return;
                }
            }
            UpdateDragVisual();
        }

        void OnMouseUp(float x, float y) override
        {
            (void)y;
            lastPointerX_ = x;
            if (dragActive_)
            {
                UpdateDragVisual();
                FinishDrag();
            }
            else
            {
                pending_ = false;
            }
            // 无论是否发生拖动都要释放元素级捕获，否则下一次点击会被本元素吞掉
            if (ZufyUI::Window* window = GetWindow())
            {
                window->ReleaseMouseCapture(this);
            }
        }

        /** @brief 鼠标捕获被系统夺走（切窗等）：取消拖动，保持原有顺序。 */
        void OnPointerCancel() override
        {
            const bool wasDragging = dragActive_;
            pending_ = false;
            if (wasDragging)
            {
                CancelDrag();
            }
            if (ZufyUI::Window* window = GetWindow())
            {
                window->ReleaseMouseCapture(this);
            }
        }

        /** @brief 标签重建前重置拖动状态，避免残留旧子元素指针。 */
        void ResetDragState()
        {
            CancelDragImmediate();
        }

        /** @brief 重建标签后播放落位动画：offsetsBySlot 为每个槽位的初始视觉偏移。 */
        void PlayLanding(const std::vector<float>& offsetsBySlot)
        {
            dragActive_ = false;
            draggedElement_ = nullptr;
            childrenDirty_ = true;
            RefreshChildren();
            slotElements_.clear();
            const std::vector<ZufyUI::UIElement*>& children = GetChildren();
            const int count = std::min(docCount_, static_cast<int>(children.size()));
            slotElements_.reserve(static_cast<size_t>(count));
            for (int index = 0; index < count; ++index)
            {
                slotElements_.push_back(children[static_cast<size_t>(index)]);
            }
            // offset_ / targetOffset_ / slotElements_ 三者长度必须一致：
            // 外部传入的落位偏移按槽位截断，避免越界或遗留上一轮拖动的长度。
            offset_.assign(static_cast<size_t>(count), 0.0f);
            const size_t offsetCount = std::min(offset_.size(), offsetsBySlot.size());
            for (size_t index = 0; index < offsetCount; ++index)
            {
                offset_[index] = offsetsBySlot[index];
            }
            targetOffset_.assign(static_cast<size_t>(count), 0.0f);
            landing_ = true;
            RequestRepaint();
        }

        D2D1::Matrix3x2F GetChildRenderTransform(ZufyUI::UIElement* child) const override
        {
            const size_t count = std::min(offset_.size(), slotElements_.size());
            for (size_t index = 0; index < count; ++index)
            {
                if (slotElements_[index] != child)
                {
                    continue;
                }
                if (std::fabs(offset_[index]) < 0.01f)
                {
                    return D2D1::Matrix3x2F::Identity();
                }
                return D2D1::Matrix3x2F::Translation(offset_[index], 0.0f);
            }
            return D2D1::Matrix3x2F::Identity();
        }

        void RefreshChildren() override
        {
            ZufyUI::RowBox::RefreshChildren();
            if (!dragActive_ || draggedElement_ == nullptr)
            {
                return;
            }
            auto it = std::find(childrenView_.begin(), childrenView_.end(), draggedElement_);
            if (it == childrenView_.end())
            {
                return;
            }
            // 被拖动标签最后绘制，避免与相邻标签重叠时被遮挡
            std::rotate(it, it + 1, childrenView_.end());
        }

        void UpdateAnimation(float deltaTime) override
        {
            ZufyUI::RowBox::UpdateAnimation(deltaTime);
            bool changed = false;
            const float factor = std::min(1.0f, std::max(0.0f, deltaTime * kAnimationSpeed));
            const size_t count = std::min(offset_.size(), targetOffset_.size());
            for (size_t index = 0; index < count; ++index)
            {
                if (dragActive_ && static_cast<int>(index) == draggedDoc_)
                {
                    continue;   // 被拖动标签由鼠标位置直接驱动
                }
                const float target = landing_ ? 0.0f : targetOffset_[index];
                const float diff = target - offset_[index];
                if (std::fabs(diff) <= kSnapThreshold)
                {
                    if (offset_[index] != target)
                    {
                        offset_[index] = target;
                        changed = true;
                    }
                    continue;
                }
                offset_[index] += diff * factor;
                changed = true;
            }
            if (changed)
            {
                RequestRepaint();
            }
        }

        bool HasActiveAnimation() const override
        {
            // 拖动期间只有偏移尚未收敛时才需要续帧；指针静止时由鼠标消息驱动重绘，
            // 不再无条件按帧率空转，避免长按拖动时的持续整窗合成造成卡顿。
            for (float value : offset_)
            {
                if (std::fabs(value) > kSnapThreshold)
                {
                    return true;
                }
            }
            return ZufyUI::RowBox::HasActiveAnimation();
        }

        void Draw(ID2D1RenderTarget* renderTarget) override
        {
            if (!dragActive_ || renderTarget == nullptr || draggedDoc_ < 0
                || draggedDoc_ >= static_cast<int>(targetX_.size())
                || draggedDoc_ >= static_cast<int>(widthOf_.size()))
            {
                return;
            }
            const ZufyUI::Color accent = ZufyUI::ThemeManager::AppTheme().Get(ZufyUI::ThemeRole::Accent);
            if (!indicatorBrush_)
            {
                if (FAILED(renderTarget->CreateSolidColorBrush(accent.ToD2D(),
                    indicatorBrush_.GetAddressOf())))
                {
                    return;
                }
            }
            const float holeX = targetX_[static_cast<size_t>(draggedDoc_)];
            const float holeWidth = widthOf_[static_cast<size_t>(draggedDoc_)];
            const float top = slotTop_ + 2.0f;
            const float bottom = slotTop_ + std::max(12.0f, slotHeight_ - 2.0f);

            // 目标槽位占位块：即使被拖动标签遮挡，也能提示松开后的落点
            ZufyUI::Color ghost = accent;
            ghost.a *= 0.16f;
            indicatorBrush_->SetColor(ghost.ToD2D());
            renderTarget->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(holeX, top, holeX + holeWidth, bottom), 8.0f, 8.0f),
                indicatorBrush_.Get());

            // 插入位置指示线：位于目标槽位之前的间隙中
            const float lineX = holeX - GetSpacing() * 0.5f;
            const float lineTop = slotTop_ + 6.0f;
            const float lineBottom = slotTop_ + std::max(12.0f, slotHeight_ - 6.0f);
            indicatorBrush_->SetColor(accent.ToD2D());
            renderTarget->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(lineX - 1.5f, lineTop, lineX + 1.5f, lineBottom), 1.5f, 1.5f),
                indicatorBrush_.Get());
        }

        void ReleaseDeviceResources() override
        {
            indicatorBrush_.Reset();
            ZufyUI::RowBox::ReleaseDeviceResources();
        }

    private:
        static constexpr float kDragThreshold = 4.0f;
        static constexpr float kAnimationSpeed = 22.0f;
        static constexpr float kSnapThreshold = 0.35f;

        bool BeginDragVisual()
        {
            RefreshChildren();
            const std::vector<ZufyUI::UIElement*>& children = GetChildren();
            if (pendingDoc_ < 0 || pendingDoc_ >= docCount_
                || docCount_ > static_cast<int>(children.size()))
            {
                return false;
            }

            dragActive_ = true;
            draggedDoc_ = pendingDoc_;
            draggedElement_ = children[static_cast<size_t>(draggedDoc_)];
            slotElements_.clear();
            layoutX_.assign(static_cast<size_t>(docCount_), 0.0f);
            widthOf_.assign(static_cast<size_t>(docCount_), 0.0f);
            targetX_.assign(static_cast<size_t>(docCount_), 0.0f);
            targetOffset_.assign(static_cast<size_t>(docCount_), 0.0f);
            offset_.assign(static_cast<size_t>(docCount_), 0.0f);
            for (int index = 0; index < docCount_; ++index)
            {
                const ZufyUI::Rect rect = children[static_cast<size_t>(index)]->GetArrangedRect();
                slotElements_.push_back(children[static_cast<size_t>(index)]);
                layoutX_[static_cast<size_t>(index)] = rect.x;
                widthOf_[static_cast<size_t>(index)] = rect.width;
                if (index == 0)
                {
                    layoutStartX_ = rect.x;
                    slotTop_ = rect.y;
                    slotHeight_ = rect.height;
                }
            }
            others_.clear();
            others_.reserve(static_cast<size_t>(docCount_ - 1));
            for (int index = 0; index < docCount_; ++index)
            {
                if (index != draggedDoc_)
                {
                    others_.push_back(index);
                }
            }
            // 其余标签保持原相对顺序并紧凑排列：其中点作为插入位置判定阈值（宽度不同也稳定）
            compactCenters_.clear();
            compactCenters_.reserve(others_.size());
            float cursorX = layoutStartX_;
            for (int doc : others_)
            {
                const float width = widthOf_[static_cast<size_t>(doc)];
                compactCenters_.push_back(cursorX + width * 0.5f);
                cursorX += width + GetSpacing();
            }
            dropSlot_ = draggedDoc_;
            RecomputeTargets();
            childrenDirty_ = true;   // 重建绘制列表，把被拖动标签放到最后
            RequestRepaint();
            return true;
        }

        void UpdateDragVisual()
        {
            if (!dragActive_)
            {
                return;
            }
            const float draggedCenter = lastPointerX_ - grabOffset_
                + widthOf_[static_cast<size_t>(draggedDoc_)] * 0.5f;
            int slot = 0;
            for (float center : compactCenters_)
            {
                if (draggedCenter > center)
                {
                    ++slot;
                }
            }
            slot = std::min(std::max(slot, 0), docCount_ - 1);
            if (slot != dropSlot_)
            {
                dropSlot_ = slot;
                RecomputeTargets();
            }
            // 被拖动标签直接跟随鼠标；其余标签由 UpdateAnimation 平滑趋近目标槽位
            offset_[static_cast<size_t>(draggedDoc_)] =
                (lastPointerX_ - grabOffset_) - layoutX_[static_cast<size_t>(draggedDoc_)];
            RequestRepaint();
        }

        void RecomputeTargets()
        {
            if (docCount_ < 1)
            {
                return;
            }
            order_ = taborder::buildOrder(docCount_, draggedDoc_, dropSlot_);
            if (static_cast<int>(order_.size()) != docCount_)
            {
                order_.clear();
                return;
            }

            float cursorX = layoutStartX_;
            for (int doc : order_)
            {
                targetX_[static_cast<size_t>(doc)] = cursorX;
                cursorX += widthOf_[static_cast<size_t>(doc)] + GetSpacing();
            }
            for (int doc = 0; doc < docCount_; ++doc)
            {
                targetOffset_[static_cast<size_t>(doc)] =
                    targetX_[static_cast<size_t>(doc)] - layoutX_[static_cast<size_t>(doc)];
            }
        }

        void FinishDrag()
        {
            RecomputeTargets();
            dragActive_ = false;
            pending_ = false;
            draggedElement_ = nullptr;
            childrenDirty_ = true;

            const std::vector<int> finalOrder = order_;
            if (static_cast<int>(finalOrder.size()) != docCount_)
            {
                CancelDrag();
                return;
            }
            std::vector<float> landingOffsets(static_cast<size_t>(docCount_), 0.0f);
            bool reordered = false;
            for (int slot = 0; slot < docCount_; ++slot)
            {
                const int doc = finalOrder[static_cast<size_t>(slot)];
                if (doc != slot)
                {
                    reordered = true;
                }
                const float visualX = layoutX_[static_cast<size_t>(doc)] + offset_[static_cast<size_t>(doc)];
                landingOffsets[static_cast<size_t>(slot)] = visualX - targetX_[static_cast<size_t>(doc)];
            }

            if (!reordered || !reorderHandler_)
            {
                CancelDrag();
                return;
            }

            // 先清空偏移进入落位态：宿主原地重排同一批子元素（不销毁、不重建），
            // 再由 PlayLanding 按新槽位把落位偏移装回去，避免松开瞬间闪烁。
            landing_ = true;
            offset_.assign(static_cast<size_t>(docCount_), 0.0f);
            targetOffset_.assign(static_cast<size_t>(docCount_), 0.0f);
            reorderHandler_(finalOrder, landingOffsets);
            RequestRepaint();
        }

        void CancelDrag()
        {
            dragActive_ = false;
            pending_ = false;
            landing_ = false;
            draggedElement_ = nullptr;
            dropSlot_ = -1;
            targetOffset_.assign(offset_.size(), 0.0f);
            order_.clear();
            childrenDirty_ = true;
            RequestRepaint();
        }

        void CancelDragImmediate()
        {
            dragActive_ = false;
            pending_ = false;
            landing_ = false;
            draggedElement_ = nullptr;
            pendingDoc_ = -1;
            draggedDoc_ = -1;
            dropSlot_ = -1;
            docCount_ = 0;
            order_.clear();
            others_.clear();
            offset_.clear();
            targetOffset_.clear();
            targetX_.clear();
            layoutX_.clear();
            widthOf_.clear();
            compactCenters_.clear();
            slotElements_.clear();
            childrenDirty_ = true;
        }

        ReorderHandler reorderHandler_;
        bool pending_ = false;
        bool dragActive_ = false;
        bool landing_ = false;
        int pendingDoc_ = -1;
        int draggedDoc_ = -1;
        int docCount_ = 0;
        int dropSlot_ = -1;
        float dragStartX_ = 0.0f;
        float lastPointerX_ = 0.0f;
        float grabOffset_ = 0.0f;
        float layoutStartX_ = 0.0f;
        float slotTop_ = 0.0f;
        float slotHeight_ = 0.0f;
        std::vector<int> order_;
        std::vector<int> others_;
        std::vector<float> layoutX_;
        std::vector<float> widthOf_;
        std::vector<float> targetX_;
        std::vector<float> offset_;
        std::vector<float> targetOffset_;
        std::vector<float> compactCenters_;
        std::vector<ZufyUI::UIElement*> slotElements_;
        ZufyUI::UIElement* draggedElement_ = nullptr;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> indicatorBrush_;
    };

    /** @brief 标签栏滚动容器：按激活标签平滑定位，忽略鼠标滚轮横向滚动。 */
    class TabScrollViewer final : public ZufyUI::ScrollViewer
    {
    public:
        /** @brief 请求在下次布局后把指定标签滚入可视区；无溢出时保持不动。 */
        void EnsureVisible(const std::shared_ptr<ZufyUI::UIElement>& target)
        {
            target_ = target;
            pending_ = true;
            InvalidateLayout();
        }

        bool OnMouseWheelAt(float x, float y, float deltaX, float deltaY) override
        {
            (void)deltaX;   // 标签栏不支持鼠标滚轮横向滚动
            return ZufyUI::ScrollViewer::OnMouseWheelAt(x, y, 0.0f, deltaY);
        }

        void ArrangeOverride(const ZufyUI::Rect& finalRect) override
        {
            ZufyUI::ScrollViewer::ArrangeOverride(finalRect);
            if (!pending_ || !target_)
            {
                return;
            }
            const ZufyUI::Rect child = target_->GetArrangedRect();
            if (child.width <= 0.0f)
            {
                return;   // 尚未排版，等待下一次布局
            }
            pending_ = false;

            constexpr float kEdgePadding = 8.0f;
            const float currentX = GetScrollOffsetX();
            const float left = child.x - finalRect.x;
            const float right = left + child.width;
            float desiredX = currentX;
            if (left < kEdgePadding)
            {
                desiredX = currentX + left - kEdgePadding;
            }
            else if (right > finalRect.width - kEdgePadding)
            {
                desiredX = currentX + right - finalRect.width + kEdgePadding;
            }
            ScrollTo(desiredX, GetScrollOffsetY(), true);
        }

    private:
        std::shared_ptr<ZufyUI::UIElement> target_;
        bool pending_ = false;
    };
}
