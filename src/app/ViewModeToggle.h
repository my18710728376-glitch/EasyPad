#pragma once

#include "ZufyUI.h"
#include "ZufyUIWidgets.h"
#include "ZufyUIWindowTool.h"

namespace easypad
{
    /**
     * @brief 标题栏中的「编辑 / 分屏 / 预览」状态切换按钮。
     * @details 采用三段式胶囊布局，滑块和文字颜色带平滑动画；
     *          实际视图模式由 App 统一管理，按钮只负责展示与点击。
     */
    class ViewModeToggle : public ZufyUI::CaptionButton
    {
    public:
        static constexpr float PreferredWidth = 216.0f;
        ViewModeToggle();

        /** @brief 点击信号：0=编辑，1=分屏，2=预览。 */
        ZufyUI::ZSignal<int> ModeSelected;

        /** @brief 更新当前视图模式（0/1/2），驱动滑块动画。 */
        void SetMode(int mode);
        int Mode() const { return mode_; }

        /** @brief 兼容旧调用：仅设置纯编辑 / 纯预览。 */
        void SetPreviewMode(bool preview) { SetMode(preview ? 2 : 0); }
        bool IsPreviewMode() const { return mode_ == 2; }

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
        int SegmentFromX(float x) const;

        bool available_ = true;
        int mode_ = 1;
        bool hovered_ = false;
        bool pressed_ = false;
        int pressMode_ = 1;
        float hoverProgress_ = 0.0f;
        float pressProgress_ = 0.0f;
        float thumbProgress_ = 0.5f;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> backgroundBrush_;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush_;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> thumbBrush_;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush_;
    };
}
