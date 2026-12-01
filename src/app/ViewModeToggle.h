#pragma once

#include <memory>

#include "ZufyUIWidgets.h"
#include "ZufyUIWindowTool.h"

namespace notepad
{
    /**
     * @brief 标题栏中的紧凑「编辑 / 预览」状态切换按钮。
     * @details 采用两段式胶囊布局，滑块和文字颜色带平滑动画；
     *          实际视图模式由 App 统一管理，按钮只负责展示与点击。
     */
    class ViewModeToggle : public ZufyUI::CaptionButton
    {
    public:
        ViewModeToggle();

        /** @brief 更新当前是否为预览状态（驱动滑块动画）。 */
        void SetPreviewMode(bool preview);
        bool IsPreviewMode() const { return preview_; }

        /** @brief 当前文档是否支持预览；不支持时按钮置灰。 */
        void SetAvailable(bool available);
        bool IsAvailable() const { return available_; }

        void UpdateAnimation(float deltaTime) override;
        bool HasActiveAnimation() const override;
        void Draw(ID2D1RenderTarget* renderTarget) override;
        void ReleaseDeviceResources() override;

        void OnMouseEnter() override;
        void OnMouseLeave() override;
        void OnMouseDown(float x, float y) override;
        void OnMouseUp(float x, float y) override;

    private:
        void RefreshToolTip();

        bool available_ = true;
        bool preview_ = false;
        bool hovered_ = false;
        bool pressed_ = false;
        float hoverProgress_ = 0.0f;
        float pressProgress_ = 0.0f;
        float thumbProgress_ = 0.0f;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> backgroundBrush_;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush_;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> thumbBrush_;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush_;
    };
}
