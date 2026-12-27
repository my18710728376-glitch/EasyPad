#pragma once

#include <string>

#include "ZufyUIWindowTool.h"

namespace easypad
{
    /** @brief 提醒弹窗的语义类型（方案 A：柔光卡片）。 */
    enum class MessageKind
    {
        Info = 0,
        Success,
        Warning,
        Error
    };

    /** @brief 方案 A 提醒弹窗参数。 */
    struct CalmMessageOptions
    {
        std::wstring title;
        std::wstring content;
        MessageKind kind = MessageKind::Info;
        ZufyUI::FastButton buttons = ZufyUI::FastButton::OK;
        std::wstring primaryLabel;     /**< 主操作按钮文字；为空时按语义类型取默认值。 */
        std::wstring secondaryLabel;   /**< 取消类按钮文字；为空时取默认值。 */
        std::wstring dangerLabel;      /**< 非空时主操作按钮使用危险样式并显示该文字（如「删除」）。 */
    };

    /** @brief 以模态方式显示方案 A 提醒弹窗，返回用户选择的按钮。 */
    ZufyUI::FastButton ShowCalmMessageBox(ZufyUI::Window& owner, const CalmMessageOptions& options);
}
