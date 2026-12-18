#pragma once

#include <string>

#include "ZufyUI.h"

namespace easypad
{
    /**
     * @brief 全应用字体族解析与 FontSpec 工厂。
     * @details 中文界面统一 Noto Sans SC、拉丁文本统一 Inter、等宽代码统一 JetBrains Mono；
     *          运行期通过 DirectWrite 探测系统字库，缺失时逐级回退，保证跨平台渲染稳定。
     */
    namespace fonts
    {
        enum class Role
        {
            UI,      /**< 中文界面：菜单、按钮、标签、编辑器正文、预览正文。 */
            LATIN,   /**< 英文/数字：快捷键键帽、纯英文提示。 */
            CODE     /**< 等宽：JSON/YAML、代码块、行号。 */
        };

        /** @brief 创建指定角色的字体规格；familyOverride 非空时优先使用该字族。 */
        ZufyUI::FontSpec make(float size, bool bold = false, bool italic = false,
            Role role = Role::UI, const std::wstring& familyOverride = L"");

        /** @brief 解析后的实际字族名（已应用回退链）。 */
        const std::wstring& family(Role role);

        /** @brief 解析后的实际字族名（UTF-8），供 Scintilla SCI_STYLESETFONT 使用。 */
        std::string familyUtf8(Role role);

        /** @brief 校验用户指定字族是否已安装；缺失时回退到 role 的默认解析链。 */
        std::string resolveFamilyUtf8(const std::string& preferredUtf8,
            Role fallbackRole = Role::CODE);
    }
}
