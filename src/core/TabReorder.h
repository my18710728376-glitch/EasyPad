#pragma once

#include <algorithm>
#include <vector>

namespace easypad
{
    namespace taborder
    {
        /**
         * @brief 计算“把 draggedDoc 拖到 dropSlot 槽位”之后的文档下标顺序。
         *
         * dropSlot 会被夹取到 [0, docCount - 1]，因此拖到最左 / 最右或鼠标移出标签栏
         * 都能得到确定结果；参数非法时返回空数组（调用方应视为无操作）。
         * 该函数只做纯下标运算，不依赖界面，便于对高频拖动做单元测试。
         */
        inline std::vector<int> buildOrder(int docCount, int draggedDoc, int dropSlot)
        {
            std::vector<int> order;
            if (docCount <= 0 || draggedDoc < 0 || draggedDoc >= docCount)
            {
                return order;
            }

            const int slot = std::clamp(dropSlot, 0, docCount - 1);
            order.reserve(static_cast<std::size_t>(docCount));
            for (int doc = 0; doc < docCount; ++doc)
            {
                if (doc == draggedDoc)
                {
                    continue;
                }
                if (static_cast<int>(order.size()) == slot)
                {
                    order.push_back(draggedDoc);
                }
                order.push_back(doc);
            }
            // 目标槽位在末尾：其余标签全部排完后补上被拖动标签
            if (static_cast<int>(order.size()) < docCount)
            {
                order.push_back(draggedDoc);
            }
            return order;
        }

        /** @brief 校验 order 是否为 0..docCount-1 的完整排列（防止越界 / 重复下标）。 */
        inline bool isPermutation(const std::vector<int>& order, int docCount)
        {
            if (docCount < 0 || static_cast<int>(order.size()) != docCount)
            {
                return false;
            }
            std::vector<bool> seen(order.size(), false);
            for (int index : order)
            {
                if (index < 0 || index >= docCount || seen[static_cast<std::size_t>(index)])
                {
                    return false;
                }
                seen[static_cast<std::size_t>(index)] = true;
            }
            return true;
        }

        /** @brief 查询文档下标 docIndex 在 order 中的槽位；不存在时返回 -1。 */
        inline int slotOf(const std::vector<int>& order, int docIndex)
        {
            for (std::size_t slot = 0; slot < order.size(); ++slot)
            {
                if (order[slot] == docIndex)
                {
                    return static_cast<int>(slot);
                }
            }
            return -1;
        }
    }
}
