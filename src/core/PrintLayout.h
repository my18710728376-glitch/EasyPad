#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace easypad
{
    /** @brief 打印纸张规格（尺寸为纵向宽 × 高，毫米）。 */
    enum class PrintPaperSize
    {
        A4,
        A5,
        B5,
        LETTER
    };

    /** @brief 打印版式设置；默认值为推荐设置（A4、常规边距、页眉显示文档名、页脚显示页码）。 */
    struct PrintPageSettings
    {
        PrintPaperSize paper = PrintPaperSize::A4;
        double marginTopMm = 20.0;
        double marginBottomMm = 20.0;
        double marginLeftMm = 18.0;
        double marginRightMm = 18.0;
        bool headerEnabled = true;
        std::wstring headerText;          /**< 页眉文字；留空时使用文档名。 */
        bool pageNumbersEnabled = true;
        std::wstring footerText;          /**< 页脚附加文字（与页码同处页脚区）。 */
    };

    struct PaperDimensionsMm
    {
        double width = 210.0;
        double height = 297.0;
    };

    /** @brief 纸张的毫米尺寸（纵向）。 */
    PaperDimensionsMm GetPaperDimensionsMm(PrintPaperSize size);

    /** @brief 纸张显示名（用于下拉选项）。 */
    const wchar_t* PrintPaperDisplayName(PrintPaperSize size);

    /** @brief 页码文字："第 N / M 页"。 */
    std::wstring FormatPageNumberLabel(int pageNumber, int totalPages);

    /** @brief 分页结果：本页起始条目索引与条目数量。 */
    struct PrintPageRange
    {
        std::size_t firstItem = 0;
        std::size_t itemCount = 0;
    };

    /**
     * @brief 按内容高度把顺序条目贪心分页。
     * @param itemHeights 每个不可拆分条目的高度（同单位）。
     * @param contentHeight 每页可用内容高度（需 > 0，否则按单页处理）。
     * @return 每页条目范围；条目为空时返回一页空页（仍可输出页眉页脚）。
     * @details 单项高于整页时独占一页（绘制阶段做裁剪，不会吞掉后续条目）。
     */
    std::vector<PrintPageRange> PaginatePrintItems(const std::vector<double>& itemHeights,
        double contentHeight);
}
