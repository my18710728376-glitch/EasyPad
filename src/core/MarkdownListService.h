#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace easypad
{
    /** @brief 工具栏支持切换的 Markdown 列表类型。 */
    enum class MarkdownListKind
    {
        BULLET,
        ORDERED,
        TASK
    };

    /** @brief 一处文本替换（偏移均基于原始文本）。 */
    struct TextChange
    {
        std::size_t from = 0;
        std::size_t to = 0;
        std::string insert;
    };

    /** @brief 列表切换/缩进命令产生的替换集合。 */
    struct ListEditResult
    {
        std::vector<TextChange> changes;
    };

    /** @brief 回车续写列表的结果。handled=false 时交给编辑器默认处理。 */
    struct ListEnterResult
    {
        bool handled = false;
        std::size_t replaceFrom = 0;
        std::size_t replaceTo = 0;
        std::string insert;
    };

    /**
     * @brief 切换选中行的列表类型；若选中行已经全部是目标类型，则移除列表标记。
     * @param text 完整文档 UTF-8 文本。
     * @param selectionStart/selectionEnd 选区字节偏移。
     */
    ListEditResult toggleList(const std::string& text, std::size_t selectionStart,
        std::size_t selectionEnd, MarkdownListKind kind);

    /**
     * @brief 对选中的行增加/减少一级缩进（2 个空格）。
     */
    ListEditResult indentLines(const std::string& text, std::size_t selectionStart,
        std::size_t selectionEnd, bool increase);

    /**
     * @brief 计算在 Markdown 列表行回车时应插入的列表延续文本。
     * @details 空列表项回车会移除标记并退出列表；有序列表自动递增编号。
     */
    ListEnterResult continueListOnEnter(const std::string& text, std::size_t caret);

    /**
     * @brief 删除有序列表项后重排受影响列表块剩余项的序号。
     * @details 仅当 deletedText 含完整的「有序列表项行」（从行首开始并包含行尾换行）
     *          时触发；对删除位置相邻的连续有序列表块按缩进层级连续编号，
     *          顶层沿用删除前该块的首项编号，嵌套层级从 1 开始，保留缩进与分隔符。
     * @param text 删除后的完整文档文本。
     * @param deletionPosition 删除点在新文本中的字节偏移。
     * @param deletedText 本次删除的原始文本。
     * @return 重排替换集合；无需调整时为空。
     */
    ListEditResult renumberOrderedListAfterDelete(const std::string& text,
        std::size_t deletionPosition, const std::string& deletedText);

    /**
     * @brief 按从后往前的顺序应用一组不重叠的替换，便于测试或批量编辑。
     */
    std::string applyTextChanges(const std::string& text, const std::vector<TextChange>& changes);
}
