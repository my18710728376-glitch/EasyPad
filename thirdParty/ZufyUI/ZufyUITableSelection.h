#pragma once

namespace ZufyUI
{
    /** @brief 预览表格的行/列选择；行只包含数据行，列包含整列。 */
    struct TableSelection
    {
        int tableId = -1;
        int firstRow = 0, lastRow = -1;
        int firstColumn = 0, lastColumn = -1;
        bool HasRows() const { return tableId >= 0 && lastRow >= firstRow; }
        bool HasColumns() const { return tableId >= 0 && lastColumn >= firstColumn; }
        bool Empty() const { return !HasRows() && !HasColumns(); }
    };

    /** @brief 命中的表格单元格；header=true 时用于选择整列。 */
    struct TableSelectionHit
    {
        int tableId = -1;
        int row = 0;
        int column = 0;
        bool header = false;
    };

    /** @brief 命中点是否落在已有选区内（用于右键保留多选）。 */
    inline bool TableSelectionContains(const TableSelection& selection,
        const TableSelectionHit& hit)
    {
        if (hit.tableId < 0 || selection.tableId != hit.tableId) return false;
        const bool inColumns = selection.HasColumns()
            && hit.column >= selection.firstColumn && hit.column <= selection.lastColumn;
        const bool inRows = selection.HasRows()
            && hit.row >= selection.firstRow && hit.row <= selection.lastRow;
        return inRows || inColumns;
    }

    /** @brief 扩展行/列选择；add=true 时保留另一轴并扩展当前轴（Ctrl 多选）。 */
    inline TableSelection ExtendTableSelection(TableSelection selection,
        const TableSelectionHit& hit, bool add)
    {
        if (hit.tableId < 0) return selection;
        TableSelection next;
        if (add && selection.tableId == hit.tableId) next = selection;
        next.tableId = hit.tableId;
        if (hit.header)
        {
            if (add && next.HasColumns())
            {
                if (hit.column < next.firstColumn) next.firstColumn = hit.column;
                if (hit.column > next.lastColumn) next.lastColumn = hit.column;
            }
            else
            {
                next.firstColumn = next.lastColumn = hit.column;
            }
        }
        else if (add && next.HasRows())
        {
            if (hit.row < next.firstRow) next.firstRow = hit.row;
            if (hit.row > next.lastRow) next.lastRow = hit.row;
        }
        else
        {
            next.firstRow = next.lastRow = hit.row;
        }
        return next;
    }
}
