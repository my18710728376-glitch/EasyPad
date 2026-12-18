#pragma once

#include <string>

#include "ZufyUI.h"
#include "EditorThemes.h"

namespace easypad
{
    /**
     * @brief 打开「文档对比」窗口。
     * @details 左右分屏展示两个文本文件，同步滚动，并以行级 + 字符级粒度高亮差异；
     *          右侧差异列表与上一个/下一个导航按钮可直接定位到对应差异。
     * @param owner 所属主窗口。
     * @param palette 编辑区调色板（跟随应用当前主题 Token）。
     * @param initialLeftPath 可选的左侧文件路径。
     * @param initialRightPath 可选的右侧文件路径。
     */
    void ShowDiffWindowDialog(ZufyUI::Window& owner, const EditorPalette& palette,
        const std::wstring& initialLeftPath = L"",
        const std::wstring& initialRightPath = L"");
}
