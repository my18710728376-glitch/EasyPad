#include "test_support.hpp"

TEST_CASE("表格网格：合并与拆分单元格", "[table]")
{
    using namespace easypad;

    const std::string markdown =
        "| A | B | C |\n"
        "| --- | --- | --- |\n"
        "| 1 | 2 | 3 |\n"
        "| 4 | 5 | 6 |\n";

    ParsedTable parsed;
    REQUIRE(parseMarkdownTableAt(markdown, markdown.find('1'), parsed));
    TableGrid grid = buildTableGrid(parsed);
    REQUIRE(grid.columns == 3);
    REQUIRE(grid.cells.size() == 3);

    REQUIRE(mergeTableGridCells(grid, 0, 0, 0, 1));
    const std::string serialized = serializeTableGrid(grid, "\n");
    REQUIRE(serialized.find(horizontalSpanMarker()) != std::string::npos);

    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(serialized, 0, reparsed));
    TableGrid roundTrip = buildTableGrid(reparsed);
    REQUIRE(roundTrip.cells[0][0].text == "A");
    REQUIRE(roundTrip.cells[0][0].hspan == 2);
    REQUIRE(roundTrip.cells[0][1].covered);
    REQUIRE(roundTrip.cells[0][2].text == "C");

    REQUIRE(splitTableGridCell(roundTrip, 0, 1));
    REQUIRE(roundTrip.cells[0][0].hspan == 1);
    REQUIRE_FALSE(roundTrip.cells[0][1].covered);
}

TEST_CASE("表格网格：跨行合并与删除行列", "[table]")
{
    using namespace easypad;

    const std::string markdown =
        "| A | B |\n"
        "| --- | --- |\n"
        "| 1 | 2 |\n"
        "| 3 | 4 |\n";

    ParsedTable parsed;
    REQUIRE(parseMarkdownTableAt(markdown, markdown.find('1'), parsed));
    TableGrid grid = buildTableGrid(parsed);
    REQUIRE(mergeTableGridCells(grid, 0, 0, 1, 0));

    const std::string serialized = serializeTableGrid(grid, "\n");
    REQUIRE(serialized.find(verticalSpanMarker()) != std::string::npos);

    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(serialized, 0, reparsed));
    TableGrid roundTrip = buildTableGrid(reparsed);
    REQUIRE(roundTrip.cells[0][0].vspan == 2);
    REQUIRE(roundTrip.cells[1][0].covered);
    REQUIRE(roundTrip.cells[1][1].text == "2");

    REQUIRE(eraseTableGridRows(roundTrip, 1, 1));
    REQUIRE(roundTrip.cells.size() == 2);
    REQUIRE(roundTrip.cells[0][0].vspan == 1);

    REQUIRE(eraseTableGridColumns(roundTrip, 1, 1));
    REQUIRE(roundTrip.columns == 1);
    REQUIRE(roundTrip.cells[0][0].text == "A");
}

TEST_CASE("表格网格：选中行列删除与边界", "[table]")
{
    using namespace easypad;

    const auto buildGrid = []()
    {
        ParsedTable parsed;
        const std::string source =
            "| A | B | C |\n"
            "| --- | --- | --- |\n"
            "| 1 | 2 | 3 |\n"
            "| 4 | 5 | 6 |\n";
        REQUIRE(parseMarkdownTableAt(source, source.find('1'), parsed));
        return buildTableGrid(parsed);
    };

    // 单行删除
    TableGrid singleRow = buildGrid();
    REQUIRE(eraseTableGridSelection(singleRow, 1, 1, -1, -1));
    REQUIRE(singleRow.cells.size() == 2);
    REQUIRE(singleRow.cells[1][0].text == "4");

    // 多行删除：删掉全部数据行后仅保留表头，序列化仍是合法表格
    TableGrid allRows = buildGrid();
    REQUIRE(eraseTableGridSelection(allRows, 1, 2, -1, -1));
    REQUIRE(allRows.cells.size() == 1);
    const std::string headerOnly = serializeTableGrid(allRows, "\n");
    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(headerOnly, 0, reparsed));
    const PreviewDocument preview = buildMarkdownPreview(headerOnly);
    REQUIRE(preview.tables.size() == 1);
    REQUIRE(preview.tables.front().rowCount == 1);
    REQUIRE(preview.tables.front().columnCount == 3);
    // 空表（只剩表头）再次删除行应无改动，不产生非法表格
    REQUIRE_FALSE(eraseTableGridSelection(allRows, 1, 1, -1, -1));
    REQUIRE(serializeTableGrid(allRows, "\n") == headerOnly);

    // 多列删除
    TableGrid columns = buildGrid();
    REQUIRE(eraseTableGridSelection(columns, -1, -1, 1, 2));
    REQUIRE(columns.columns == 1);
    REQUIRE(columns.cells[0][0].text == "A");
    REQUIRE(columns.cells[2][0].text == "4");

    // 混合删除：同时删第 1 行与第 1 列
    TableGrid mixed = buildGrid();
    REQUIRE(eraseTableGridSelection(mixed, 1, 1, 1, 1));
    REQUIRE(mixed.cells.size() == 2);
    REQUIRE(mixed.columns == 2);
    REQUIRE(mixed.cells[0][0].text == "A");
    REQUIRE(mixed.cells[0][1].text == "C");
    REQUIRE(mixed.cells[1][0].text == "4");
    REQUIRE(mixed.cells[1][1].text == "6");

    // 边界：表头行不可删、全部列选中被拒绝且不修改网格
    TableGrid headerOnlySelection = buildGrid();
    REQUIRE_FALSE(eraseTableGridSelection(headerOnlySelection, 0, 0, -1, -1));
    REQUIRE(headerOnlySelection.cells.size() == 3);

    TableGrid allColumns = buildGrid();
    REQUIRE_FALSE(eraseTableGridSelection(allColumns, -1, -1, 0, 2));
    REQUIRE(allColumns.columns == 3);
    REQUIRE(allColumns.cells.size() == 3);

    // 混合选择中包含全部列时整体拒绝，避免只删行造成误解
    TableGrid mixedAllColumns = buildGrid();
    REQUIRE_FALSE(eraseTableGridSelection(mixedAllColumns, 1, 1, 0, 2));
    REQUIRE(mixedAllColumns.cells.size() == 3);
    REQUIRE(mixedAllColumns.columns == 3);
}

TEST_CASE("表格网格：大量数据删除保持结构", "[table]")
{
    using namespace easypad;

    // 200 行数据 × 8 列，验证批量删除后行号/列号与序列化仍然有效。
    std::string markdown = "|";
    for (int column = 0; column < 8; ++column)
    {
        markdown += " C" + std::to_string(column) + " |";
    }
    markdown += "\n|";
    for (int column = 0; column < 8; ++column)
    {
        markdown += " --- |";
    }
    markdown += "\n";
    for (int row = 0; row < 200; ++row)
    {
        markdown += "|";
        for (int column = 0; column < 8; ++column)
        {
            markdown += " r" + std::to_string(row) + "c" + std::to_string(column) + " |";
        }
        markdown += "\n";
    }

    ParsedTable parsed;
    REQUIRE(parseMarkdownTableAt(markdown, markdown.find("r0c0"), parsed));
    TableGrid grid = buildTableGrid(parsed);
    REQUIRE(grid.columns == 8);
    REQUIRE(grid.cells.size() == 201);

    REQUIRE(eraseTableGridSelection(grid, 100, 150, -1, -1));
    REQUIRE(grid.cells.size() == 150);
    REQUIRE(grid.cells[100][0].text == "r150c0");

    REQUIRE(eraseTableGridSelection(grid, -1, -1, 2, 4));
    REQUIRE(grid.columns == 5);
    REQUIRE(grid.cells[0][2].text == "C5");

    const std::string rebuilt = serializeTableGrid(grid, "\n");
    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(rebuilt, rebuilt.find("r0c0"), reparsed));
    const PreviewDocument preview = buildMarkdownPreview(rebuilt);
    REQUIRE(preview.tables.size() == 1);
    REQUIRE(preview.tables.front().rowCount == 150);
    REQUIRE(preview.tables.front().columnCount == 5);
}

TEST_CASE("表格选择：右键菜单触发的行/列选择状态", "[table][contextmenu]")
{
    using namespace ZufyUI;

    const auto bodyHit = [](int row, int column)
    {
        TableSelectionHit hit;
        hit.tableId = 0;
        hit.row = row;
        hit.column = column;
        return hit;
    };
    const auto headerHit = [](int column)
    {
        TableSelectionHit hit;
        hit.tableId = 0;
        hit.row = 0;
        hit.column = column;
        hit.header = true;
        return hit;
    };

    // 单行、单列：右键应能拿到非空选择并弹菜单。
    const TableSelection singleRow = ExtendTableSelection(TableSelection{}, bodyHit(2, 1), false);
    CHECK(singleRow.HasRows());
    CHECK_FALSE(singleRow.HasColumns());
    CHECK(singleRow.firstRow == 2);
    CHECK(singleRow.lastRow == 2);
    CHECK_FALSE(singleRow.Empty());

    const TableSelection singleColumn = ExtendTableSelection(TableSelection{}, headerHit(1), false);
    CHECK_FALSE(singleColumn.HasRows());
    CHECK(singleColumn.HasColumns());
    CHECK(singleColumn.firstColumn == 1);
    CHECK(singleColumn.lastColumn == 1);
    CHECK_FALSE(singleColumn.Empty());

    // 多行：拖拽/追加同轴扩展为连续范围。
    TableSelection multiRow = ExtendTableSelection(singleRow, bodyHit(4, 1), true);
    CHECK(multiRow.firstRow == 2);
    CHECK(multiRow.lastRow == 4);
    CHECK_FALSE(multiRow.HasColumns());

    // 多列：Ctrl 追加列扩展为连续范围。
    TableSelection multiColumn = ExtendTableSelection(singleColumn, headerHit(3), true);
    CHECK(multiColumn.firstColumn == 1);
    CHECK(multiColumn.lastColumn == 3);
    CHECK_FALSE(multiColumn.HasRows());

    // 混合：行选择上 Ctrl 追加列，两个轴同时保留。
    const TableSelection mixed = ExtendTableSelection(multiRow, headerHit(2), true);
    CHECK(mixed.HasRows());
    CHECK(mixed.HasColumns());
    CHECK(mixed.firstRow == 2);
    CHECK(mixed.lastRow == 4);
    CHECK(mixed.firstColumn == 2);
    CHECK(mixed.lastColumn == 2);

    // 混合：列选择上 Ctrl 追加行。
    const TableSelection mixedReverse = ExtendTableSelection(multiColumn, bodyHit(1, 0), true);
    CHECK(mixedReverse.HasRows());
    CHECK(mixedReverse.HasColumns());
    CHECK(mixedReverse.firstRow == 1);
    CHECK(mixedReverse.lastRow == 1);
    CHECK(mixedReverse.firstColumn == 1);
    CHECK(mixedReverse.lastColumn == 3);

    // 跨表 Ctrl 追加应重置到新表，避免删错表。
    TableSelectionHit otherTable = bodyHit(1, 1);
    otherTable.tableId = 1;
    const TableSelection crossTable = ExtendTableSelection(mixed, otherTable, true);
    CHECK(crossTable.tableId == 1);
    CHECK(crossTable.HasRows());
    CHECK_FALSE(crossTable.HasColumns());

    // 右键点是否已在选区内：决定保留多选还是重新定位。
    CHECK(TableSelectionContains(mixed, bodyHit(3, 0)));
    CHECK(TableSelectionContains(mixed, headerHit(2)));
    CHECK_FALSE(TableSelectionContains(mixed, bodyHit(0, 0)));
    CHECK_FALSE(TableSelectionContains(mixed, headerHit(0)));
    TableSelectionHit outsideTable = bodyHit(3, 2);
    outsideTable.tableId = 2;
    CHECK_FALSE(TableSelectionContains(mixed, outsideTable));
    CHECK(TableSelection{}.Empty());
    CHECK_FALSE(TableSelectionContains(TableSelection{}, bodyHit(1, 1)));
}

TEST_CASE("表格追加按钮：仅命中加号本体，不误触最后一行或最后一列", "[table]")
{
    using namespace ZufyUI;

    constexpr float left = 100.0f;
    constexpr float top = 100.0f;
    constexpr float right = 500.0f;
    constexpr float bottom = 300.0f;
    constexpr float inset = 8.0f;
    constexpr float extent = 16.0f;
    const auto hit = [&](float x, float y)
    {
        return TableAppendButtonAxisAt(x, y, left, top, right, bottom, inset, extent);
    };

    // 表格内部（含最后一行、最后一列及右下角）不触发追加。
    CHECK(hit(300.0f, 280.0f) == -1);
    CHECK(hit(300.0f, 299.0f) == -1);
    CHECK(hit(499.0f, 200.0f) == -1);
    CHECK(hit(499.0f, 299.0f) == -1);
    CHECK(hit(300.0f, 307.0f) == -1);

    // 右侧加列按钮：x=[right+inset, right+inset+extent]，垂直居中。
    CHECK(hit(516.0f, 200.0f) == 1);
    CHECK(hit(508.0f, 192.0f) == 1);
    CHECK(hit(524.0f, 208.0f) == 1);
    // 底部加行按钮：水平居中，y=[bottom+inset, bottom+inset+extent]。
    CHECK(hit(300.0f, 316.0f) == 0);
    CHECK(hit(292.0f, 308.0f) == 0);
    CHECK(hit(308.0f, 324.0f) == 0);

    // 按钮矩形之外的边距与邻近区域不触发追加。
    CHECK(hit(507.0f, 200.0f) == -1);
    CHECK(hit(516.0f, 191.0f) == -1);
    CHECK(hit(291.0f, 316.0f) == -1);
    CHECK(hit(300.0f, 325.0f) == -1);
}

TEST_CASE("表格：按文本选区定位行列矩形", "[table]")
{
    using namespace easypad;

    const std::string document =
        "前言\n\n"
        "| A | B | C |\n"
        "| --- | --- | --- |\n"
        "| 1 | 2 | 3 |\n"
        "| 4 | 5 | 6 |\n";

    ParsedTable table;
    REQUIRE(parseMarkdownTableForSelection(document, document.find('1'),
        document.find('5') + 1, table));
    REQUIRE(table.hasSelection);
    REQUIRE(table.selectionFirstRow == 1);
    REQUIRE(table.selectionLastRow == 2);
    REQUIRE(table.selectionFirstColumn == 0);
    REQUIRE(table.selectionLastColumn == 1);

    ParsedTable caretOnly;
    REQUIRE(parseMarkdownTableForSelection(document, document.find('2'),
        document.find('2'), caretOnly));
    REQUIRE_FALSE(caretOnly.hasSelection);
    REQUIRE(caretOnly.caretRow == 1);
    REQUIRE(caretOnly.caretColumn == 1);
}

TEST_CASE("预览表格：结构化单元格与源码范围可定位", "[markdown][table]")
{
    using namespace easypad;

    const std::string markdown =
        "# 标题\n\n"
        "| 场景 | 说明 |\n"
        "| --- | :---: |\n"
        "| 配置 | JSON |\n\n"
        "```\n"
        "| 代码 | 块 |\n"
        "| --- | --- |\n"
        "```\n\n"
        "| A | B |\n"
        "| --- | --- |\n"
        "| 1 | 2 |\n";

    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(document.tables.size() == 2);

    const PreviewTableGrid& first = document.tables[0];
    REQUIRE(first.cells.size() == 4);
    REQUIRE(first.cells[0].runs.size() == 1);
    REQUIRE(first.cells[0].runs[0].text == L"场景");
    REQUIRE(first.cells[0].alignment == PreviewTableAlignment::DEFAULT);
    REQUIRE(first.cells[1].alignment == PreviewTableAlignment::CENTER);
    const std::size_t expectedStart = markdown.find("| 场景");
    const std::string lastRow = "| 配置 | JSON |";
    REQUIRE(first.sourceStart == expectedStart);
    REQUIRE(first.sourceEnd == markdown.find(lastRow) + lastRow.size());

    // 代码块中的伪表格不参与配对，之后的真实表格仍能正确定位
    const PreviewTableGrid& second = document.tables[1];
    REQUIRE(second.sourceStart == markdown.find("| A | B |"));
    REQUIRE(second.cells.size() == 4);
    REQUIRE(second.cells[0].runs[0].text == L"A");
}

TEST_CASE("预览表格列宽按内容分配", "[markdown][table]")
{
    using namespace easypad;

    const std::string markdown =
        "| Scene | Description |\n"
        "| --- | :---: |\n"
        "| Config editing | JSON / YAML highlighting, formatting and validation |\n"
        "| Markdown writing | Editor and preview split with tables and code blocks |\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(document.tables.size() == 1);
    const PreviewTableGrid& grid = document.tables.front();
    REQUIRE(grid.columnCells.size() == 3);
    const int firstWidth = grid.columnCells[1] - grid.columnCells[0];
    const int secondWidth = grid.columnCells[2] - grid.columnCells[1];
    INFO("column units: " << firstWidth << " vs " << secondWidth);
    REQUIRE(secondWidth > firstWidth);

    REQUIRE(grid.cells.size() == 6);
    REQUIRE(grid.cells[0].runs.size() == 1);
    REQUIRE(grid.cells[0].runs[0].text == L"Scene");
    REQUIRE(grid.cells[1].runs.size() == 1);
    REQUIRE(grid.cells[1].runs[0].text == L"Description");
}

TEST_CASE("预览表格空表头列仍可定位源码", "[markdown][table]")
{
    using namespace easypad;

    const std::string markdown =
        "| Scene | Description |  |\n"
        "| --- | :---: | :-: |\n"
        "| A | B |  |\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(document.tables.size() == 1);
    REQUIRE(document.tables.front().columnCount == 3);
    REQUIRE(document.tables.front().sourceStart == 0);
    REQUIRE(document.tables.front().sourceEnd == markdown.size() - 1);
}

TEST_CASE("预览表格追加行列：格式与对齐保持", "[markdown][table]")
{
    using namespace easypad;

    const std::string markdown = "| 场景 | 说明 |\n| --- | :---: |\n| A | B |\n";
    ParsedTable parsed;
    REQUIRE(parseMarkdownTableAt(markdown, markdown.find("| A"), parsed));

    TableGrid grid = buildTableGrid(parsed);
    insertTableGridRow(grid, static_cast<int>(grid.cells.size()));
    const TableAlignment inherited = grid.alignments.back();
    insertTableGridColumn(grid, grid.columns);
    grid.alignments.back() = inherited;

    const std::string rebuilt = serializeTableGrid(grid, "\n");
    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(rebuilt, rebuilt.find("| A"), reparsed));
    REQUIRE(reparsed.rows.size() == 3);
    REQUIRE(reparsed.alignments.size() == 3);
    REQUIRE(reparsed.alignments[1] == TableAlignment::CENTER);
    // 新列沿用最后一列的对齐方式，分隔行不会退化为默认格式
    REQUIRE(reparsed.alignments[2] == TableAlignment::CENTER);
    REQUIRE(reparsed.rows[0].size() == 3);
    REQUIRE(reparsed.rows[2].size() == 3);
    REQUIRE(reparsed.rows[2][2].empty());
}

TEST_CASE("表格网格：任意行列位置插入与删除", "[table]")
{
    using namespace easypad;

    const std::string source =
        "| A | B | C |\n"
        "| --- | :---: | ---: |\n"
        "| 1 | 2 | 3 |\n"
        "| 4 | 5 | 6 |\n";
    const auto makeGrid = [&]()
    {
        ParsedTable parsed;
        REQUIRE(parseMarkdownTableAt(source, source.find("| 1"), parsed));
        return buildTableGrid(parsed);
    };

    // 表头之前插入：新行成为表头，原表头顺延为数据行。
    TableGrid beforeHeader = makeGrid();
    insertTableGridRow(beforeHeader, 0);
    REQUIRE(beforeHeader.cells.size() == 4);
    CHECK(beforeHeader.cells[0][0].text.empty());
    CHECK(beforeHeader.cells[1][0].text == "A");
    CHECK(beforeHeader.cells[2][0].text == "1");

    // 两行数据之间插入与末尾插入。
    TableGrid middleRow = makeGrid();
    insertTableGridRow(middleRow, 2);
    REQUIRE(middleRow.cells.size() == 4);
    CHECK(middleRow.cells[1][0].text == "1");
    CHECK(middleRow.cells[2][0].text.empty());
    CHECK(middleRow.cells[3][0].text == "4");
    TableGrid endRow = makeGrid();
    insertTableGridRow(endRow, 3);
    REQUIRE(endRow.cells.size() == 4);
    CHECK(endRow.cells[3][0].text.empty());
    const std::string rowRebuilt = serializeTableGrid(endRow, "\n");
    ParsedTable rowReparsed;
    REQUIRE(parseMarkdownTableAt(rowRebuilt, 0, rowReparsed));
    CHECK(rowReparsed.rows.size() == 4);
    CHECK(rowReparsed.rows[2][0] == "4");

    // 最左侧、两列之间与最右侧插入列，所有单元格与对齐数量同步扩展。
    for (const int index : { 0, 2, 3 })
    {
        TableGrid columns = makeGrid();
        insertTableGridColumn(columns, index);
        REQUIRE(columns.columns == 4);
        REQUIRE(columns.alignments.size() == 4);
        for (const auto& row : columns.cells)
        {
            REQUIRE(static_cast<int>(row.size()) == 4);
            CHECK(row[static_cast<std::size_t>(index)].text.empty());
        }
        ParsedTable reparsed;
        const std::string rebuilt = serializeTableGrid(columns, "\n");
        REQUIRE(parseMarkdownTableAt(rebuilt, 0, reparsed));
        CHECK(reparsed.rows[0].size() == 4);
        CHECK(reparsed.rows[2].size() == 4);
        const PreviewDocument preview = buildMarkdownPreview(rebuilt);
        REQUIRE(preview.tables.size() == 1);
        CHECK(preview.tables.front().columnCount == 4);
    }

    // 删除任意数据行与首尾列。
    TableGrid removeRows = makeGrid();
    REQUIRE(eraseTableGridSelection(removeRows, 1, 1, -1, -1));
    REQUIRE(removeRows.cells.size() == 2);
    CHECK(removeRows.cells[1][0].text == "4");
    REQUIRE(eraseTableGridSelection(removeRows, 1, 1, -1, -1));
    CHECK(removeRows.cells.size() == 1);

    TableGrid removeFirstColumn = makeGrid();
    REQUIRE(eraseTableGridSelection(removeFirstColumn, -1, -1, 0, 0));
    CHECK(removeFirstColumn.columns == 2);
    CHECK(removeFirstColumn.cells[0][0].text == "B");
    CHECK(removeFirstColumn.cells[2][1].text == "6");

    TableGrid removeLastColumn = makeGrid();
    REQUIRE(eraseTableGridSelection(removeLastColumn, -1, -1, 2, 2));
    CHECK(removeLastColumn.columns == 2);
    CHECK(removeLastColumn.cells[0][1].text == "B");
    CHECK(removeLastColumn.cells[2][1].text == "5");

    // 合并区域跨越插入边界时自动扩展跨度，结构仍可重新解析。
    TableGrid merged = makeGrid();
    REQUIRE(mergeTableGridCells(merged, 1, 0, 1, 1));
    insertTableGridColumn(merged, 1);
    REQUIRE(merged.columns == 4);
    CHECK(merged.cells[1][0].hspan == 3);
    CHECK(merged.cells[1][1].covered);
    CHECK(merged.cells[1][3].text == "3");
    ParsedTable mergedReparsed;
    const std::string mergedRebuilt = serializeTableGrid(merged, "\n");
    REQUIRE(parseMarkdownTableAt(mergedRebuilt, 0, mergedReparsed));
    CHECK(mergedReparsed.rows.size() == 3);
    CHECK(mergedReparsed.rows[1].size() == 4);
}

TEST_CASE("表格实时编辑：权限判定、单元格规范化与网格写回", "[markdown][table][edit]")
{
    using namespace easypad;

    TableEditContext context;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::PERMITTED);

    context.markdownDocument = false;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::UNSUPPORTED_DOCUMENT);
    context.markdownDocument = true;

    context.documentLocked = true;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::DOCUMENT_IS_LOCKED);
    context.documentLocked = false;

    // 未关联磁盘文件（未保存文档）不检查文件权限。
    context.hasFilePath = true;
    context.fileReadOnly = true;
    context.fileWritable = false;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::FILE_IS_READ_ONLY);

    context.fileReadOnly = false;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::FILE_IS_NOT_WRITABLE);

    context.fileWritable = true;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::PERMITTED);

    context.hasFilePath = false;
    context.fileReadOnly = true;
    context.fileWritable = false;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::PERMITTED);

    CHECK(normalizeTableCellText("  新内容  ") == "新内容");
    CHECK(normalizeTableCellText("第一行\r\n第二行\n\t第三列") == "第一行 第二行 第三列");
    CHECK(normalizeTableCellText("a | b") == "a \\| b");
    CHECK(normalizeTableCellText("a \\| b") == "a \\| b");
    CHECK(normalizeTableCellText("a \\\\| b") == "a \\\\\\| b");
    CHECK(normalizeTableCellText("   ") == "");

    const std::string markdown =
        "| 名称 | 值 |\n"
        "| --- | ---: |\n"
        "| 甲 | 1 |\n";
    ParsedTable table;
    REQUIRE(parseMarkdownTableAt(markdown, 0, table));
    TableGrid grid = buildTableGrid(table);
    std::string updated;
    REQUIRE(updateTableGridCell(grid, 1, 1, "2 | 3\n4", &updated));
    CHECK(updated == "2 \\| 3 4");
    CHECK(grid.cells[1][1].text == "2 \\| 3 4");
    CHECK_FALSE(updateTableGridCell(grid, -1, 0, "x"));
    CHECK_FALSE(updateTableGridCell(grid, 0, 9, "x"));
    grid.cells[1][0].covered = true;
    CHECK_FALSE(updateTableGridCell(grid, 1, 0, "x"));
    grid.cells[1][0].covered = false;

    const std::string rebuilt = serializeTableGrid(grid, table.eol);
    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(rebuilt, 0, reparsed));
    REQUIRE(reparsed.rows.size() == 2);
    CHECK(reparsed.rows[0][0] == "名称");
    CHECK(reparsed.rows[1][0] == "甲");
    CHECK(reparsed.rows[1][1] == "2 | 3 4");
    CHECK(reparsed.alignments[1] == TableAlignment::RIGHT);

    // 预览模型能重新解析修改后的单元格文本，无需重新加载文档。
    const PreviewDocument preview = buildMarkdownPreview(rebuilt);
    bool foundUpdated = false;
    for (const PreviewLine& line : preview.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            foundUpdated = foundUpdated || run.text.find(L"2 | 3 4") != std::wstring::npos;
        }
    }
    CHECK(foundUpdated);
}

TEST_CASE("预览表格：合并单元格内部不残留边框线", "[table][markdown]")
{
    using namespace easypad;
    using namespace ZufyUI;

    const std::string markdown =
        "| 合并区域" + horizontalSpanMarker() + " |  | 对齐示例 |\n"
        "| --- | --- | --- |\n"
        "| 横向合并跨两列" + horizontalSpanMarker() + " |  | 100.00 |\n"
        "| 纵向合并跨两行" + verticalSpanMarker() + " | 居中内容 | 200.00 |\n"
        "|  | 续行内容 | 300.00 |\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(document.tables.size() == 1);
    const PreviewTableGrid& grid = document.tables.front();
    REQUIRE(grid.rowCount == 4);
    REQUIRE(grid.columnCount == 3);
    REQUIRE(grid.vertical.size() == static_cast<std::size_t>(grid.rowCount * 4));
    REQUIRE(grid.horizontal.size() == static_cast<std::size_t>(5 * grid.columnCount));

    // 第 1 列右侧竖线：表头与第 1 条数据行横向合并后隐藏，其余数据行保留为连续线段。
    const std::vector<std::pair<int, int>> mergedVertical =
        TableVisibleLineRuns(grid.vertical, 1, grid.rowCount, grid.columnCount + 1);
    REQUIRE(mergedVertical.size() == 1);
    CHECK(mergedVertical[0].first == 2);
    CHECK(mergedVertical[0].second == 4);

    // 未合并的列边界保持整列贯通。
    const std::vector<std::pair<int, int>> intactVertical =
        TableVisibleLineRuns(grid.vertical, 2, grid.rowCount, grid.columnCount + 1);
    REQUIRE(intactVertical.size() == 1);
    CHECK(intactVertical[0].first == 0);
    CHECK(intactVertical[0].second == 4);

    // 纵向合并单元格所在行之间的横线：合并列隐藏，仅保留右侧两列。
    const std::vector<std::pair<int, int>> mergedHorizontal =
        TableVisibleLineRuns(grid.horizontal, 3 * grid.columnCount, grid.columnCount);
    REQUIRE(mergedHorizontal.size() == 1);
    CHECK(mergedHorizontal[0].first == 1);
    CHECK(mergedHorizontal[0].second == 3);

    // 未合并的行边界保持整行贯通。
    const std::vector<std::pair<int, int>> intactHorizontal =
        TableVisibleLineRuns(grid.horizontal, 1 * grid.columnCount, grid.columnCount);
    REQUIRE(intactHorizontal.size() == 1);
    CHECK(intactHorizontal[0].first == 0);
    CHECK(intactHorizontal[0].second == 3);

    // 未提供网格标志时按整段可见处理，兼容旧调用方。
    const std::vector<std::pair<int, int>> fallback =
        TableVisibleLineRuns({}, 0, 4);
    REQUIRE(fallback.size() == 1);
    CHECK(fallback[0].first == 0);
    CHECK(fallback[0].second == 4);
}

TEST_CASE("Markdown table at EOF has one editable landing line in live preview", "[markdown][table]")
{
    using namespace easypad;
    MarkdownRenderOptions options;
    options.preserveLineBreaks = true;
    for (const auto& eol : { std::string("\n"), std::string("\r\n") })
    {
        const auto table = buildMarkdownTable({}, eol);
        const auto following = buildMarkdownPreview(table + eol + "正文", options);
        REQUIRE(following.tables.size() == 1);
        CHECK(following.tables.front().rowCount == 3);
        REQUIRE_FALSE(following.lines.empty());
        CHECK(following.lines.back().sourceStart == table.size() + eol.size());
        for (const auto& source : { table, table + eol })
        {
            const auto preview = buildMarkdownPreview(source, options);
            REQUIRE(preview.tables.size() == 1);
            REQUIRE_FALSE(preview.lines.empty());
            CHECK(preview.lines.back().sourceStart == source.size());
            CHECK(preview.lines.back().sourceEnd == source.size());
            CHECK(preview.lines.back().runs.empty());
        }
    }
}

