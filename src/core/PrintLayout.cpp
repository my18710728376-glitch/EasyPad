#include "PrintLayout.h"

namespace easypad
{
    PaperDimensionsMm GetPaperDimensionsMm(PrintPaperSize size)
    {
        switch (size)
        {
        case PrintPaperSize::A5:
            return { 148.0, 210.0 };
        case PrintPaperSize::B5:
            return { 176.0, 250.0 };
        case PrintPaperSize::LETTER:
            return { 215.9, 279.4 };
        case PrintPaperSize::A4:
        default:
            return { 210.0, 297.0 };
        }
    }

    const wchar_t* PrintPaperDisplayName(PrintPaperSize size)
    {
        switch (size)
        {
        case PrintPaperSize::A5:
            return L"A5 (148 × 210 mm)";
        case PrintPaperSize::B5:
            return L"B5 (176 × 250 mm)";
        case PrintPaperSize::LETTER:
            return L"Letter (8.5 × 11 in)";
        case PrintPaperSize::A4:
        default:
            return L"A4 (210 × 297 mm)";
        }
    }

    std::wstring FormatPageNumberLabel(int pageNumber, int totalPages)
    {
        if (totalPages < 1)
        {
            totalPages = 1;
        }
        return L"第 " + std::to_wstring(pageNumber) + L" / " + std::to_wstring(totalPages) + L" 页";
    }

    std::vector<PrintPageRange> PaginatePrintItems(const std::vector<double>& itemHeights,
        double contentHeight)
    {
        std::vector<PrintPageRange> pages;
        if (itemHeights.empty())
        {
            pages.push_back({ 0, 0 });
            return pages;
        }
        const double pageHeight = contentHeight > 0.0 ? contentHeight : 0.0;
        PrintPageRange current{ 0, 0 };
        double used = 0.0;
        for (std::size_t i = 0; i < itemHeights.size(); ++i)
        {
            const double height = itemHeights[i] < 0.0 ? 0.0 : itemHeights[i];
            if (current.itemCount > 0 && pageHeight > 0.0 && used + height > pageHeight)
            {
                pages.push_back(current);
                current = { i, 0 };
                used = 0.0;
            }
            if (current.itemCount == 0)
            {
                current.firstItem = i;
            }
            ++current.itemCount;
            used += height;
        }
        pages.push_back(current);
        return pages;
    }
}
