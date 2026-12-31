#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace easypad
{
    /** @brief Markdown 表格列对齐方式。 */
    enum class TableAlignment
    {
        DEFAULT,
        LEFT,
        CENTER,
        RIGHT
    };

    /** @brief 代码块缩进风格。 */
    enum class CodeIndentStyle
    {
        KEEP,
        SPACES_2,
        SPACES_4,
        TAB
    };

    /** @brief 新建表格参数。rows 含表头行。 */
    struct TableSpec
    {
        int rows = 3;
        int columns = 3;
        TableAlignment alignment = TableAlignment::DEFAULT;
    };

    /** @brief 在文本中解析出的 Markdown 表格。 */
    struct ParsedTable
    {
        bool found = false;
        std::size_t start = 0;          /**< 表格首行起始偏移。 */
        std::size_t end = 0;            /**< 表格末行结束偏移（含行尾 \r，不含 \n）。 */
        std::string eol = "\n";         /**< 表格所在文档的换行符。 */
        int caretRow = 0;               /**< 光标所在行：0 为表头，其余为数据行。 */
        int caretColumn = 0;            /**< 光标所在列。 */
        std::vector<std::vector<std::string>> rows;   /**< 第一行为表头。 */
        std::vector<TableAlignment> alignments;

        /** @brief 文本选区覆盖的矩形区域；未选中时与光标单元格一致。 */
        int selectionFirstRow = 0;
        int selectionLastRow = 0;
        int selectionFirstColumn = 0;
        int selectionLastColumn = 0;
        bool hasSelection = false;      /**< 选区是否跨单元格或跨行。 */
    };

    /** @brief 表格网格中的一个单元格（锚点；被覆盖的槽位 text 为空）。 */
    struct TableGridCell
    {
        std::string text;
        int hspan = 1;                  /**< 横向跨列数。 */
        int vspan = 1;                  /**< 纵向跨行数。 */
        bool covered = false;           /**< 是否被其他单元格合并覆盖。 */
    };

    /** @brief 行列等宽的表格网格模型，用于合并/拆分/删除等结构编辑。 */
    struct TableGrid
    {
        int columns = 0;
        std::vector<std::vector<TableGridCell>> cells;   /**< 行 × 列槽位。 */
        std::vector<TableAlignment> alignments;
    };

    /** @brief 横向合并标记（不可见字符 U+2063），追加在单元格内容末尾。 */
    const std::string& horizontalSpanMarker();

    /** @brief 纵向合并标记（不可见字符 U+2062），追加在单元格内容末尾。 */
    const std::string& verticalSpanMarker();

    /** @brief 代码块插入对话框中的语言选项。 */
    struct CodeLanguageOption
    {
        std::wstring label;
        std::string fence;
    };

    /** @brief 供对话框展示的主流语言列表。 */
    const std::vector<CodeLanguageOption>& codeLanguageOptions();

    /** @brief 图表插入模板：菜单显示名与可直接写入 Markdown 的 Mermaid 围栏片段。 */
    struct DiagramTemplate
    {
        std::wstring label;
        std::string source;
    };

    /** @brief 可在「插入片段模板 → 图表」中选择的 Mermaid 图表模板。 */
    const std::vector<DiagramTemplate>& diagramTemplates();

    /** @brief 生成带表头与分隔行的 Markdown 表格文本。 */
    std::string buildMarkdownTable(const TableSpec& spec, const std::string& eol = "\n");

    /** @brief 按列对齐方式与内容重新排版表格（自动补空格对齐）。 */
    std::string formatMarkdownTable(const std::vector<std::vector<std::string>>& rows,
        const std::vector<TableAlignment>& alignments, const std::string& eol = "\n");

    /**
     * @brief 将 CSV / TSV 文本转换为规范 Markdown 表格。
     * @details 自动识别制表符（TSV）或逗号（CSV）分隔，支持双引号包裹字段与 "" 转义；
     *          单元格中的竖线会转义为 \|，换行折叠为空格，空行忽略。
     * @return 解析成功返回 Markdown 表格文本；无有效数据时返回空字符串。
     */
    std::string parseDelimitedToMarkdownTable(const std::string& text, const std::string& eol = "\n");

    /**
     * @brief 将表格行数据导出为 CSV（','）或 TSV（'\t'）文本，自动按需加引号转义。
     * @param rows 行数据（第一行通常为表头）；列数不一致时自动补空单元格。
     * @param delimiter 分隔符，建议 ',' 或 '\t'。
     */
    std::string formatTableAsDelimited(const std::vector<std::vector<std::string>>& rows,
        char delimiter = ',', const std::string& eol = "\r\n");

    /** @brief 从光标位置向上/向下识别 Markdown 表格，供行列编辑使用。 */
    bool parseMarkdownTableAt(const std::string& text, std::size_t caret, ParsedTable& table);

    /** @brief 解析光标处表格，并计算文本选区覆盖的行列矩形。 */
    bool parseMarkdownTableForSelection(const std::string& text, std::size_t selectionStart,
        std::size_t selectionEnd, ParsedTable& table);

    /** @brief 将解析结果转换为网格模型（解析合并标记）。 */
    TableGrid buildTableGrid(const ParsedTable& table);

    /** @brief 将网格模型序列化为 Markdown 表格文本（写入合并标记）。 */
    std::string serializeTableGrid(const TableGrid& grid, const std::string& eol = "\n");

    /** @brief 在指定行边界插入空行（index 为插入位置的行号，0 表示插在表头之前，新行成为表头）。 */
    void insertTableGridRow(TableGrid& grid, int index);

    /** @brief 在指定列插入空列。 */
    void insertTableGridColumn(TableGrid& grid, int index);

    /** @brief 删除 [firstRow, lastRow] 行，表头行受保护。 */
    bool eraseTableGridRows(TableGrid& grid, int firstRow, int lastRow);

    /** @brief 删除 [firstColumn, lastColumn] 列，至少保留一列。 */
    bool eraseTableGridColumns(TableGrid& grid, int firstColumn, int lastColumn);

    /**
     * @brief 删除预览中选中的行与列。
     * @details 行只作用于数据行（表头受保护），列至少保留一列；全列选中时整体拒绝，
     *          避免只删一半造成用户预期外的结果。
     * @return 是否真正修改了网格；无有效选择或全列选中时返回 false。
     */
    bool eraseTableGridSelection(TableGrid& grid, int firstRow, int lastRow,
        int firstColumn, int lastColumn);

    /** @brief 合并矩形区域（含端点），保留左上角内容。 */
    bool mergeTableGridCells(TableGrid& grid, int firstRow, int firstColumn,
        int lastRow, int lastColumn);

    /** @brief 拆分指定单元格。 */
    bool splitTableGridCell(TableGrid& grid, int row, int column);

    /** @brief 表格内容编辑权限判定结果。 */
    enum class TableEditPermission
    {
        PERMITTED,
        UNSUPPORTED_DOCUMENT,
        DOCUMENT_IS_LOCKED,
        FILE_IS_READ_ONLY,
        FILE_IS_NOT_WRITABLE
    };

    /** @brief 表格内容编辑权限上下文（由界面结合文档类型与文件系统状态填充）。 */
    struct TableEditContext
    {
        bool markdownDocument = true;   /**< 当前活动文档是否为 Markdown。 */
        bool documentLocked = false;    /**< 文档是否被锁定为只读。 */
        bool hasFilePath = false;       /**< 是否关联磁盘文件。 */
        bool fileReadOnly = false;      /**< 文件是否带只读属性。 */
        bool fileWritable = true;       /**< 当前用户是否具备文件写入权限。 */
    };

    /** @brief 判定当前用户是否具备修改表格内容的权限（Markdown + 未锁定 + 文件可写）。 */
    TableEditPermission evaluateTableEditPermission(const TableEditContext& context);

    /**
     * @brief 规范化表格单元格输入：折叠换行与制表符为空格、去除首尾空白、转义未转义竖线。
     * @details 单元格内容必须保持单行，且未转义的 `|` 会被视为列分隔符，写回源码前统一转义。
     */
    std::string normalizeTableCellText(const std::string& raw);

    /**
     * @brief 更新表格网格中指定单元格的文本（覆盖槽位或越界返回 false）。
     * @param normalizedOut 非空时输出规范化后的最终单元格文本。
     */
    bool updateTableGridCell(TableGrid& grid, int row, int column, const std::string& raw,
        std::string* normalizedOut = nullptr);

    /** @brief 按指定风格规整代码行首缩进。 */
    std::string normalizeCodeIndent(const std::string& code, CodeIndentStyle style);

    /**
     * @brief 生成围栏代码块。
     * @param baseIndent 代码块整体前缀（用于在列表项内保持层级）。
     */
    std::string buildFencedCodeBlock(const std::string& language, const std::string& code,
        CodeIndentStyle style, const std::string& baseIndent = {});
}
