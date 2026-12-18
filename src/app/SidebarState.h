#pragma once

namespace easypad
{
    /** @brief 右侧侧边栏的功能面板类型。 */
    enum class SidebarPanel
    {
        OUTLINE = 0,     /**< 大纲（Markdown 标题树）。 */
        FUNCTIONS = 1    /**< 函数列表（代码函数定义）。 */
    };

    /**
     * @brief 右侧侧边栏的独立状态：分别维护显隐状态与当前激活的面板类型。
     * @details 显隐切换与面板切换互不影响；默认隐藏且激活「大纲」面板。
     */
    class SidebarState
    {
    public:
        bool IsVisible() const { return visible_; }
        SidebarPanel ActivePanel() const { return panel_; }

        void SetVisible(bool visible) { visible_ = visible; }
        void ToggleVisible() { visible_ = !visible_; }

        /** @brief 切换激活面板；返回是否实际发生变化（重复设置返回 false）。 */
        bool SetPanel(SidebarPanel panel)
        {
            if (panel_ == panel)
            {
                return false;
            }
            panel_ = panel;
            return true;
        }

    private:
        bool visible_ = false;
        SidebarPanel panel_ = SidebarPanel::OUTLINE;
    };
}
