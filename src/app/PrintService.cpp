#include "PrintService.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <commdlg.h>
#include <objidl.h>
#include <d2d1.h>
#include <gdiplus.h>
#include <wrl/client.h>

#ifndef CLR_NONE
#define CLR_NONE 0xFFFFFFFFL
#endif

#include "core/MarkdownPreview.h"
#include "core/MermaidFlowchart.h"
#include "core/MermaidSequence.h"
#include "core/TextUtils.h"
#include "core/ThemeConfig.h"

#include "MermaidDiagramRenderer.h"

namespace easypad
{
    namespace
    {
        // ---------- 打印配色（固定浅色纸张版式，与深色界面主题解耦） ----------
        constexpr uint32_t kTextColor = 0x202733;
        constexpr uint32_t kSecondaryColor = 0x526074;
        constexpr uint32_t kAccentColor = 0x1554AD;
        constexpr uint32_t kCodeTextColor = 0x28354B;
        constexpr uint32_t kCodeBackground = 0xF5F7FA;
        constexpr uint32_t kInlineCodeBackground = 0xEAF0F8;
        constexpr uint32_t kBorderColor = 0xC6D0DF;
        constexpr uint32_t kTableHeaderBackground = 0xE8EFF9;
        constexpr uint32_t kTableZebraBackground = 0xF7F9FC;
        constexpr uint32_t kHighlightBackground = 0xFFE999;

        COLORREF RgbOf(uint32_t rgb)
        {
            return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
        }

        int MmToPx(double mm, int dpi)
        {
            return static_cast<int>(std::lround(mm * dpi / 25.4));
        }

        struct GdiplusSession
        {
            ULONG_PTR token = 0;
            bool started = false;
            GdiplusSession()
            {
                Gdiplus::GdiplusStartupInput input;
                started = Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok;
            }
            ~GdiplusSession()
            {
                if (started)
                {
                    Gdiplus::GdiplusShutdown(token);
                }
            }
        };

        // ---------- 字体池 ----------
        struct FontEntry
        {
            HFONT handle = nullptr;
            bool mono = false;
            int pt10 = 0;
            bool bold = false;
            bool italic = false;
            bool underline = false;
        };

        class FontPool
        {
        public:
            FontPool(int dpi, std::wstring uiFamily, std::wstring codeFamily)
                : dpi_(dpi), uiFamily_(std::move(uiFamily)), codeFamily_(std::move(codeFamily)) {}
            ~FontPool()
            {
                for (const FontEntry& entry : fonts_)
                {
                    if (entry.handle != nullptr)
                    {
                        DeleteObject(entry.handle);
                    }
                }
            }

            const std::wstring& UiFamily() const { return uiFamily_; }

            HFONT Get(bool mono, int pt10, bool bold, bool italic, bool underline = false)
            {
                for (const FontEntry& entry : fonts_)
                {
                    if (entry.mono == mono && entry.pt10 == pt10 && entry.bold == bold
                        && entry.italic == italic && entry.underline == underline)
                    {
                        return entry.handle;
                    }
                }
                LOGFONTW logFont{};
                logFont.lfHeight = -MulDiv(pt10, dpi_, 720);
                logFont.lfWeight = bold ? FW_BOLD : FW_NORMAL;
                logFont.lfItalic = italic ? TRUE : FALSE;
                logFont.lfUnderline = underline ? TRUE : FALSE;
                logFont.lfCharSet = DEFAULT_CHARSET;
                logFont.lfQuality = ANTIALIASED_QUALITY;
                const std::wstring& family = mono ? codeFamily_ : uiFamily_;
                wcsncpy_s(logFont.lfFaceName, family.c_str(), _TRUNCATE);
                FontEntry entry;
                entry.handle = CreateFontIndirectW(&logFont);
                entry.mono = mono;
                entry.pt10 = pt10;
                entry.bold = bold;
                entry.italic = italic;
                entry.underline = underline;
                fonts_.push_back(entry);
                return entry.handle;
            }

        private:
            int dpi_ = 96;
            std::wstring uiFamily_;
            std::wstring codeFamily_;
            std::vector<FontEntry> fonts_;
        };

        // ---------- 版式数据结构 ----------
        struct StyledRun
        {
            std::wstring text;
            HFONT font = nullptr;
            COLORREF color = 0;
            COLORREF background = CLR_NONE;
            bool strikethrough = false;
            bool centeredBullet = false;
        };

        struct PrintPiece
        {
            std::wstring text;
            HFONT font = nullptr;
            COLORREF color = 0;
            COLORREF background = CLR_NONE;
            bool strikethrough = false;
            bool centeredBullet = false;
            int x = 0;
            int width = 0;
        };

        struct PrintLineLayout
        {
            std::vector<PrintPiece> pieces;
            int height = 0;
            int baseline = 0;
            int lineWidth = 0;
        };

        struct PrintTableLayout
        {
            int rows = 0;
            int cols = 0;
            int headerRows = 0;
            std::vector<int> colWidths;
            std::vector<int> rowHeights;
            struct Cell
            {
                std::vector<PrintLineLayout> lines;
                float alignment = 0.0f;
                bool covered = false;
                bool header = false;
                int hspan = 1;
                int vspan = 1;
            };
            std::vector<Cell> cells;   // 行优先，rows * cols
            int width = 0;
            int height = 0;
            int padX = 0;
            int padY = 0;
        };

        struct PrintItem
        {
            enum class Kind { LINES, SPACE, RULE, IMAGE, TABLE };
            Kind kind = Kind::LINES;
            std::vector<PrintLineLayout> lines;
            int height = 0;
            bool fullWidthBackground = false;
            COLORREF background = CLR_NONE;
            PrintTableLayout table;
            std::unique_ptr<Gdiplus::Bitmap> bitmap;
            int imageWidth = 0;
            int imageHeight = 0;
            bool centerImage = false;
        };

        struct JobContext
        {
            HDC hdc = nullptr;
            int dpi = 96;
            FontPool* fonts = nullptr;
            std::unordered_map<HFONT, TEXTMETRICW> metrics;

            const TEXTMETRICW& Metrics(HFONT font)
            {
                const auto found = metrics.find(font);
                if (found != metrics.end())
                {
                    return found->second;
                }
                TEXTMETRICW tm{};
                HFONT old = static_cast<HFONT>(SelectObject(hdc, font));
                GetTextMetricsW(hdc, &tm);
                SelectObject(hdc, old);
                return metrics.emplace(font, tm).first->second;
            }

            int MeasureText(HFONT font, const std::wstring& text)
            {
                if (text.empty())
                {
                    return 0;
                }
                HFONT old = static_cast<HFONT>(SelectObject(hdc, font));
                SIZE size{};
                GetTextExtentPoint32W(hdc, text.c_str(), static_cast<int>(text.size()), &size);
                SelectObject(hdc, old);
                return size.cx;
            }
        };

        // ---------- 文本换行与行布局 ----------
        bool IsWideChar(wchar_t ch)
        {
            const uint32_t code = static_cast<uint32_t>(ch);
            return (code >= 0x1100 && code <= 0x115F) || (code >= 0x2E80 && code <= 0xA4CF)
                || (code >= 0xAC00 && code <= 0xD7A3) || (code >= 0xF900 && code <= 0xFAFF)
                || (code >= 0xFF00 && code <= 0xFF60) || (code >= 0xFFE0 && code <= 0xFFE6);
        }

        bool IsBulletMarkerGlyph(wchar_t ch)
        {
            return ch == L'\u2022' || ch == L'\u25E6' || ch == L'\u25AA';
        }

        void FinishLineLayout(JobContext& ctx, PrintLineLayout& line)
        {
            int maxAscent = 0;
            int maxDescent = 0;
            int lineWidth = 0;
            for (const PrintPiece& piece : line.pieces)
            {
                const TEXTMETRICW& tm = ctx.Metrics(piece.font);
                maxAscent = std::max<int>(maxAscent, tm.tmAscent);
                maxDescent = std::max<int>(maxDescent, tm.tmDescent + tm.tmExternalLeading);
                lineWidth = piece.x + piece.width;
            }
            const int leading = (maxAscent + maxDescent) / 6;
            line.baseline = maxAscent + leading / 2;
            line.height = maxAscent + maxDescent + leading;
            line.lineWidth = lineWidth;
        }

        std::vector<PrintLineLayout> WrapRuns(JobContext& ctx, const std::vector<StyledRun>& runs,
            int maxWidth)
        {
            std::vector<PrintLineLayout> out;
            PrintLineLayout line;
            int x = 0;
            const auto flush = [&]()
            {
                if (line.pieces.empty())
                {
                    return;
                }
                FinishLineLayout(ctx, line);
                out.push_back(std::move(line));
                line = PrintLineLayout{};
                x = 0;
            };
            const auto appendPiece = [&](const std::wstring& text, HFONT font, COLORREF color,
                COLORREF background, bool strikethrough, bool centeredBullet, int width)
            {
                if (!line.pieces.empty() && line.pieces.back().font == font
                    && line.pieces.back().color == color && line.pieces.back().background == background
                    && line.pieces.back().strikethrough == strikethrough
                    && line.pieces.back().centeredBullet == centeredBullet)
                {
                    line.pieces.back().text += text;
                    line.pieces.back().width += width;
                }
                else
                {
                    PrintPiece piece;
                    piece.text = text;
                    piece.font = font;
                    piece.color = color;
                    piece.background = background;
                    piece.strikethrough = strikethrough;
                    piece.centeredBullet = centeredBullet;
                    piece.x = x;
                    piece.width = width;
                    line.pieces.push_back(std::move(piece));
                }
                x += width;
            };
            for (const StyledRun& run : runs)
            {
                const std::wstring& text = run.text;
                std::size_t i = 0;
                while (i < text.size())
                {
                    std::size_t tokenEnd = i + 1;
                    if (text[i] == L' ' || text[i] == L'\t')
                    {
                        while (tokenEnd < text.size() && (text[tokenEnd] == L' ' || text[tokenEnd] == L'\t'))
                        {
                            ++tokenEnd;
                        }
                    }
                    else if (!IsWideChar(text[i]))
                    {
                        while (tokenEnd < text.size() && text[tokenEnd] != L' ' && text[tokenEnd] != L'\t'
                            && !IsWideChar(text[tokenEnd]))
                        {
                            ++tokenEnd;
                        }
                    }
                    const std::wstring token = text.substr(i, tokenEnd - i);
                    const int tokenWidth = ctx.MeasureText(run.font, token);
                    const bool allSpace = token.find_first_not_of(L" \t") == std::wstring::npos;
                    if (x > 0 && x + tokenWidth > maxWidth)
                    {
                        if (allSpace)
                        {
                            i = tokenEnd;
                            continue;   // 行尾空白直接丢弃
                        }
                        flush();
                    }
                    if (tokenWidth > maxWidth && token.size() > 1)
                    {
                        for (const wchar_t ch : token)
                        {
                            const std::wstring single(1, ch);
                            const int chWidth = ctx.MeasureText(run.font, single);
                            if (x > 0 && x + chWidth > maxWidth)
                            {
                                flush();
                            }
                            appendPiece(single, run.font, run.color, run.background,
                                run.strikethrough, run.centeredBullet, chWidth);
                        }
                    }
                    else
                    {
                        appendPiece(token, run.font, run.color, run.background,
                            run.strikethrough, run.centeredBullet, tokenWidth);
                    }
                    i = tokenEnd;
                }
            }
            flush();
            return out;
        }

        void FillRectColor(HDC hdc, int left, int top, int right, int bottom, COLORREF color)
        {
            RECT rect{ left, top, right, bottom };
            HBRUSH brush = CreateSolidBrush(color);
            FillRect(hdc, &rect, brush);
            DeleteObject(brush);
        }

        void DrawLineLayout(JobContext& ctx, const PrintLineLayout& line, int contentLeft,
            int contentWidth, int top, COLORREF lineBackground)
        {
            HDC hdc = ctx.hdc;
            if (lineBackground != CLR_NONE)
            {
                FillRectColor(hdc, contentLeft, top, contentLeft + contentWidth, top + line.height,
                    lineBackground);
            }
            for (const PrintPiece& piece : line.pieces)
            {
                if (piece.background != CLR_NONE)
                {
                    FillRectColor(hdc, contentLeft + piece.x, top, contentLeft + piece.x + piece.width,
                        top + line.height, piece.background);
                }
            }
            for (const PrintPiece& piece : line.pieces)
            {
                const TEXTMETRICW& tm = ctx.Metrics(piece.font);
                int textY = top + line.baseline - tm.tmAscent;
                if (piece.centeredBullet)
                {
                    // 项目符号按整行高度居中，而不是与正文共用基线。
                    textY = top + (line.height - tm.tmHeight - tm.tmExternalLeading) / 2;
                }
                SetTextColor(hdc, piece.color);
                SetBkMode(hdc, TRANSPARENT);
                HFONT old = static_cast<HFONT>(SelectObject(hdc, piece.font));
                TextOutW(hdc, contentLeft + piece.x, textY,
                    piece.text.c_str(), static_cast<int>(piece.text.size()));
                SelectObject(hdc, old);
            }
            for (const PrintPiece& piece : line.pieces)
            {
                if (!piece.strikethrough || piece.width <= 0)
                {
                    continue;
                }
                const TEXTMETRICW& tm = ctx.Metrics(piece.font);
                const int thickness = std::max(1, ctx.dpi / 96);
                const int strikeY = top + line.baseline
                    - static_cast<int>(std::lround(tm.tmAscent * 0.36));
                HPEN pen = CreatePen(PS_SOLID, thickness, piece.color);
                HPEN oldPen = static_cast<HPEN>(SelectObject(hdc, pen));
                MoveToEx(hdc, contentLeft + piece.x, strikeY, nullptr);
                LineTo(hdc, contentLeft + piece.x + piece.width, strikeY);
                SelectObject(hdc, oldPen);
                DeleteObject(pen);
            }
        }

        // ---------- 预览行 → 打印样式 ----------
        struct RunStyleSpec
        {
            bool mono = false;
            int pt10 = 110;
            bool bold = false;
            bool italic = false;
            bool underline = false;
            bool strikethrough = false;
            COLORREF color = 0;
        };

        RunStyleSpec BaseStyleForLine(PreviewLineStyle style)
        {
            RunStyleSpec spec;
            spec.color = RgbOf(kTextColor);
            switch (style)
            {
            case PreviewLineStyle::HEADING_1:
                spec.pt10 = 200;
                spec.bold = true;
                break;
            case PreviewLineStyle::HEADING_2:
                spec.pt10 = 155;
                spec.bold = true;
                spec.color = RgbOf(kAccentColor);
                break;
            case PreviewLineStyle::HEADING_3:
                spec.pt10 = 135;
                spec.bold = true;
                spec.color = RgbOf(kAccentColor);
                break;
            case PreviewLineStyle::HEADING_4:
                spec.pt10 = 120;
                spec.bold = true;
                spec.color = RgbOf(kAccentColor);
                break;
            case PreviewLineStyle::HEADING_5:
            case PreviewLineStyle::HEADING_6:
                spec.pt10 = 110;
                spec.bold = true;
                spec.color = RgbOf(kAccentColor);
                break;
            case PreviewLineStyle::QUOTE:
                spec.color = RgbOf(kSecondaryColor);
                break;
            case PreviewLineStyle::DETAILS_SUMMARY:
                spec.pt10 = 120;
                spec.bold = true;
                spec.color = RgbOf(kAccentColor);
                break;
            case PreviewLineStyle::CODE:
                spec.mono = true;
                spec.pt10 = 95;
                spec.color = RgbOf(kCodeTextColor);
                break;
            case PreviewLineStyle::HORIZONTAL_RULE:
                spec.color = RgbOf(kSecondaryColor);
                break;
            case PreviewLineStyle::MATH_DISPLAY:
                spec.pt10 = 115;
                break;
            case PreviewLineStyle::TABLE:
                spec.pt10 = 100;
                break;
            case PreviewLineStyle::TABLE_HEADER:
                spec.pt10 = 100;
                spec.bold = true;
                spec.color = RgbOf(kAccentColor);
                break;
            case PreviewLineStyle::FOOTNOTE:
                spec.pt10 = 100;
                spec.color = RgbOf(kSecondaryColor);
                break;
            case PreviewLineStyle::LIST_ITEM:
            case PreviewLineStyle::PARAGRAPH:
            default:
                break;
            }
            return spec;
        }

        std::vector<StyledRun> BuildStyledRuns(const PreviewLine& line, FontPool& fonts)
        {
            std::vector<StyledRun> runs;
            const RunStyleSpec base = BaseStyleForLine(line.style);
            bool checkedTaskLine = false;
            for (const PreviewRun& run : line.runs)
            {
                if (run.style.taskCheckbox && run.style.taskChecked)
                {
                    checkedTaskLine = true;
                    break;
                }
            }
            for (const PreviewRun& run : line.runs)
            {
                if (run.text.empty())
                {
                    continue;
                }
                RunStyleSpec spec = base;
                COLORREF background = CLR_NONE;
                if (run.style.strong) spec.bold = true;
                if (run.style.emphasis) spec.italic = true;
                if (run.style.code)
                {
                    spec.mono = true;
                    spec.pt10 = std::min(base.pt10, 95);
                    if (line.style != PreviewLineStyle::CODE)
                    {
                        spec.color = RgbOf(kCodeTextColor);
                    }
                }
                if (run.style.link)
                {
                    spec.color = RgbOf(kAccentColor);
                    spec.underline = true;
                }
                if (run.style.strikethrough)
                {
                    spec.strikethrough = true;
                }
                if (run.style.footnoteRef)
                {
                    spec.color = RgbOf(kAccentColor);
                    spec.pt10 = std::max(75, spec.pt10 * 4 / 5);
                    spec.bold = true;
                }
                if (run.style.marker)
                {
                    spec.color = line.style == PreviewLineStyle::LIST_ITEM
                        ? RgbOf(kAccentColor)
                        : RgbOf(kSecondaryColor);
                }
                if (run.style.taskCheckbox)
                {
                    spec.bold = run.style.taskChecked;
                    spec.color = run.style.taskChecked ? RgbOf(kAccentColor) : RgbOf(kSecondaryColor);
                    spec.pt10 = static_cast<int>(base.pt10 * 4 / 3);
                }
                if (run.style.codeLabel)
                {
                    spec.color = RgbOf(kAccentColor);
                    spec.pt10 = 85;
                }
                if (run.style.codeComment) spec.color = RgbOf(0x53647A);
                else if (run.style.codeKeyword) spec.color = RgbOf(0x1D4ED8);
                else if (run.style.codeString) spec.color = RgbOf(0xB45309);
                else if (run.style.codeNumber) spec.color = RgbOf(0xBE185D);
                else if (run.style.codeProperty) spec.color = RgbOf(0x6045A1);
                if (run.style.code && line.style != PreviewLineStyle::CODE && !run.style.codeLabel)
                {
                    background = RgbOf(kInlineCodeBackground);
                }
                if (run.style.highlight)
                {
                    background = RgbOf(kHighlightBackground);
                }
                if (run.style.textColor != 0)
                {
                    const uint32_t backdrop = run.style.highlight ? kHighlightBackground
                        : line.style == PreviewLineStyle::CODE ? kCodeBackground
                        : run.style.code ? kInlineCodeBackground
                        : line.style == PreviewLineStyle::TABLE_HEADER ? kTableHeaderBackground
                        : 0xFFFFFFu;
                    spec.color = RgbOf(EnsureReadableContrast(run.style.textColor, backdrop));
                }
                if (run.style.math)
                {
                    spec.color = RgbOf(kTextColor);
                }
                if (checkedTaskLine && !run.style.taskCheckbox)
                {
                    // 已完成任务正文与预览一致置灰并保留删除线。
                    spec.color = RgbOf(kSecondaryColor);
                }
                // GDI 的等宽字体回退可能将中文替换成宋体，按文字类型分别测量和绘制。
                const bool listMarker = run.style.marker && line.style == PreviewLineStyle::LIST_ITEM;
                const auto isBullet = [listMarker](wchar_t ch) {
                    return listMarker && IsBulletMarkerGlyph(ch);
                };
                const auto useMono = [&spec](wchar_t ch) {
                    return spec.mono && !IsWideChar(ch);
                };
                for (std::size_t at = 0; at < run.text.size();)
                {
                    const bool bullet = isBullet(run.text[at]);
                    const bool mono = useMono(run.text[at]);
                    std::size_t end = at + 1;
                    while (end < run.text.size() && isBullet(run.text[end]) == bullet
                        && useMono(run.text[end]) == mono)
                    {
                        ++end;
                    }
                    StyledRun piece;
                    piece.text = run.text.substr(at, end - at);
                    piece.font = fonts.Get(mono, spec.pt10, spec.bold, spec.italic, spec.underline);
                    piece.color = spec.color;
                    piece.background = background;
                    piece.strikethrough = spec.strikethrough;
                    piece.centeredBullet = bullet;
                    runs.push_back(std::move(piece));
                    at = end;
                }
            }
            return runs;
        }

        // ---------- 图片解析 ----------
        std::string DecodePercent(const std::string& input)
        {
            const auto hex = [](char ch) -> int
            {
                if (ch >= '0' && ch <= '9') return ch - '0';
                if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
                if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
                return -1;
            };
            std::string output;
            output.reserve(input.size());
            for (std::size_t i = 0; i < input.size(); ++i)
            {
                if (input[i] == '%' && i + 2 < input.size())
                {
                    const int high = hex(input[i + 1]);
                    const int low = hex(input[i + 2]);
                    if (high >= 0 && low >= 0)
                    {
                        output.push_back(static_cast<char>((high << 4) | low));
                        i += 2;
                        continue;
                    }
                }
                output.push_back(input[i]);
            }
            return output;
        }

        std::wstring ResolveImagePath(const std::string& source, const std::wstring& baseDir)
        {
            if (source.empty())
            {
                return {};
            }
            std::string pathUtf8 = source;
            if (pathUtf8.rfind("file://", 0) == 0)
            {
                pathUtf8 = pathUtf8.substr(7);
                if (pathUtf8.size() >= 3 && pathUtf8[0] == '/' && pathUtf8[2] == ':')
                {
                    pathUtf8.erase(0, 1);
                }
            }
            pathUtf8 = DecodePercent(pathUtf8);
            std::filesystem::path path(text::utf8ToWide(pathUtf8));
            if (path.is_relative() && !baseDir.empty())
            {
                path = std::filesystem::path(baseDir) / path;
            }
            return path.wstring();
        }

        // ---------- 表格排版 ----------
        PrintItem BuildTableItem(JobContext& ctx, const PreviewTableGrid& grid, int contentWidth)
        {
            PrintItem item;
            item.kind = PrintItem::Kind::TABLE;
            PrintTableLayout& table = item.table;
            table.rows = grid.rowCount;
            table.cols = grid.columnCount;
            table.headerRows = grid.headerRows;
            if (table.rows <= 0 || table.cols <= 0
                || grid.cells.size() < static_cast<std::size_t>(table.rows * table.cols))
            {
                return item;
            }
            const int padX = std::max(4, ctx.dpi * 7 / 96);
            const int padY = std::max(3, ctx.dpi * 5 / 96);
            const int minRowHeight = std::max(12, ctx.dpi * 20 / 96);
            const float dpiScale = static_cast<float>(ctx.dpi) / 96.0f;

            // 1) 收集每个单元格的样式 run，并计算列宽（按未换行内容宽度）
            struct CellRuns
            {
                std::vector<StyledRun> runs;
                float alignment = 0.0f;
                bool covered = false;
                bool header = false;
                int hspan = 1;
                int vspan = 1;
            };
            std::vector<CellRuns> cells(static_cast<std::size_t>(table.rows * table.cols));
            std::vector<int> intrinsic(static_cast<std::size_t>(table.cols), std::max(24, ctx.dpi * 28 / 96));
            for (int r = 0; r < table.rows; ++r)
            {
                for (int c = 0; c < table.cols; ++c)
                {
                    const PreviewTableCell& source = grid.cells[static_cast<std::size_t>(r * table.cols + c)];
                    CellRuns& cell = cells[static_cast<std::size_t>(r * table.cols + c)];
                    cell.covered = source.covered;
                    cell.header = r < table.headerRows;
                    cell.hspan = std::max(1, source.hspan);
                    cell.vspan = std::max(1, source.vspan);
                    switch (source.alignment)
                    {
                    case PreviewTableAlignment::CENTER:
                        cell.alignment = 0.5f;
                        break;
                    case PreviewTableAlignment::RIGHT:
                        cell.alignment = 1.0f;
                        break;
                    case PreviewTableAlignment::LEFT:
                        cell.alignment = 0.0f;
                        break;
                    default:
                        cell.alignment = cell.header ? 0.5f : 0.0f;
                        break;
                    }
                    if (cell.covered)
                    {
                        continue;
                    }
                    PreviewLine fakeLine;
                    fakeLine.style = cell.header ? PreviewLineStyle::TABLE_HEADER : PreviewLineStyle::TABLE;
                    fakeLine.runs = source.runs;
                    cell.runs = BuildStyledRuns(fakeLine, *ctx.fonts);
                    if (cell.hspan == 1)
                    {
                        int textWidth = 0;
                        for (const StyledRun& run : cell.runs)
                        {
                            textWidth += ctx.MeasureText(run.font, run.text);
                        }
                        intrinsic[static_cast<std::size_t>(c)] = std::max(
                            intrinsic[static_cast<std::size_t>(c)], textWidth + 2 * padX);
                    }
                }
            }

            // 2) 列宽铺满内容宽度（等比缩放）
            double total = 0.0;
            for (const int width : intrinsic)
            {
                total += width;
            }
            table.colWidths.resize(static_cast<std::size_t>(table.cols), 0);
            if (total > 0.0)
            {
                int used = 0;
                for (int c = 0; c < table.cols; ++c)
                {
                    int width = c == table.cols - 1
                        ? contentWidth - used
                        : static_cast<int>(std::lround(intrinsic[static_cast<std::size_t>(c)] * contentWidth / total));
                    width = std::max(24, width);
                    if (c == table.cols - 1 && used + width > contentWidth)
                    {
                        width = std::max(24, contentWidth - used);
                    }
                    table.colWidths[static_cast<std::size_t>(c)] = width;
                    used += width;
                }
                if (used != contentWidth && table.cols > 0)
                {
                    table.colWidths.back() += contentWidth - used;
                    if (table.colWidths.back() < 24)
                    {
                        table.colWidths.back() = 24;
                    }
                }
            }
            table.width = contentWidth;

            // 3) 单元格换行 + 行高
            std::vector<int> rowHeights(static_cast<std::size_t>(table.rows), minRowHeight);
            table.cells.resize(cells.size());
            for (int r = 0; r < table.rows; ++r)
            {
                for (int c = 0; c < table.cols; ++c)
                {
                    CellRuns& source = cells[static_cast<std::size_t>(r * table.cols + c)];
                    PrintTableLayout::Cell& target = table.cells[static_cast<std::size_t>(r * table.cols + c)];
                    target.covered = source.covered;
                    target.header = source.header;
                    target.alignment = source.alignment;
                    target.hspan = source.hspan;
                    target.vspan = source.vspan;
                    if (source.covered)
                    {
                        continue;
                    }
                    int spanWidth = 0;
                    for (int k = 0; k < source.hspan && c + k < table.cols; ++k)
                    {
                        spanWidth += table.colWidths[static_cast<std::size_t>(c + k)];
                    }
                    target.lines = WrapRuns(ctx, source.runs, std::max(1, spanWidth - 2 * padX));
                    int needed = 2 * padY;
                    for (const PrintLineLayout& line : target.lines)
                    {
                        needed += line.height;
                    }
                    needed = std::max(needed, minRowHeight);
                    if (source.vspan == 1)
                    {
                        rowHeights[static_cast<std::size_t>(r)] = std::max(rowHeights[static_cast<std::size_t>(r)], needed);
                    }
                    else
                    {
                        const int lastRow = std::min(table.rows - 1, r + source.vspan - 1);
                        int current = 0;
                        for (int rr = r; rr <= lastRow; ++rr)
                        {
                            current += rowHeights[static_cast<std::size_t>(rr)];
                        }
                        if (current < needed)
                        {
                            rowHeights[static_cast<std::size_t>(lastRow)] += needed - current;
                        }
                    }
                }
            }
            table.rowHeights = rowHeights;
            table.padX = padX;
            table.padY = padY;
            table.height = 0;
            for (const int height : rowHeights)
            {
                table.height += height;
            }
            item.height = table.height;
            (void)dpiScale;
            return item;
        }

        void DrawTable(JobContext& ctx, const PrintTableLayout& table, int contentLeft, int top)
        {
            HDC hdc = ctx.hdc;
            int y = top;
            for (int r = 0; r < table.rows; ++r)
            {
                const int rowHeight = table.rowHeights[static_cast<std::size_t>(r)];
                int x = contentLeft;
                for (int c = 0; c < table.cols; ++c)
                {
                    const int colWidth = table.colWidths[static_cast<std::size_t>(c)];
                    const PrintTableLayout::Cell& cell = table.cells[static_cast<std::size_t>(r * table.cols + c)];
                    if (!cell.covered)
                    {
                        int cellWidth = 0;
                        for (int k = 0; k < cell.hspan && c + k < table.cols; ++k)
                        {
                            cellWidth += table.colWidths[static_cast<std::size_t>(c + k)];
                        }
                        int cellHeight = 0;
                        for (int k = 0; k < cell.vspan && r + k < table.rows; ++k)
                        {
                            cellHeight += table.rowHeights[static_cast<std::size_t>(r + k)];
                        }
                        COLORREF background = RGB(255, 255, 255);
                        if (cell.header)
                        {
                            background = RgbOf(kTableHeaderBackground);
                        }
                        else if (((r - table.headerRows) % 2) == 1)
                        {
                            background = RgbOf(kTableZebraBackground);
                        }
                        FillRectColor(hdc, x, y, x + cellWidth, y + cellHeight, background);
                        int lineTop = y + table.padY;
                        for (const PrintLineLayout& line : cell.lines)
                        {
                            const int innerWidth = std::max(0, cellWidth - 2 * table.padX);
                            const int offset = static_cast<int>(std::lround(
                                std::max(0, innerWidth - line.lineWidth) * cell.alignment));
                            DrawLineLayout(ctx, line, x + table.padX + offset, cellWidth, lineTop, CLR_NONE);
                            lineTop += line.height;
                        }
                    }
                    x += colWidth;
                }
                y += rowHeight;
            }
            // 网格线：按合并归属逐段绘制，合并单元格内部不画线。
            const int rows = table.rows;
            const int cols = table.cols;
            std::vector<int> owner(static_cast<std::size_t>(rows * cols), -1);
            int nextOwner = 0;
            for (int r = 0; r < rows; ++r)
            {
                for (int c = 0; c < cols; ++c)
                {
                    const std::size_t index = static_cast<std::size_t>(r * cols + c);
                    if (owner[index] >= 0)
                    {
                        continue;
                    }
                    const PrintTableLayout::Cell& cell = table.cells[index];
                    const int hspan = cell.covered ? 1 : std::max(1, cell.hspan);
                    const int vspan = cell.covered ? 1 : std::max(1, cell.vspan);
                    const int id = nextOwner++;
                    for (int rr = r; rr < std::min(rows, r + vspan); ++rr)
                    {
                        for (int cc = c; cc < std::min(cols, c + hspan); ++cc)
                        {
                            owner[static_cast<std::size_t>(rr * cols + cc)] = id;
                        }
                    }
                }
            }
            std::vector<int> columnX(static_cast<std::size_t>(cols + 1), 0);
            std::vector<int> rowY(static_cast<std::size_t>(rows + 1), 0);
            for (int c = 0; c < cols; ++c)
            {
                columnX[static_cast<std::size_t>(c) + 1] = columnX[static_cast<std::size_t>(c)]
                    + table.colWidths[static_cast<std::size_t>(c)];
            }
            for (int r = 0; r < rows; ++r)
            {
                rowY[static_cast<std::size_t>(r) + 1] = rowY[static_cast<std::size_t>(r)]
                    + table.rowHeights[static_cast<std::size_t>(r)];
            }
            HPEN pen = CreatePen(PS_SOLID, 1, RgbOf(kBorderColor));
            HPEN oldPen = static_cast<HPEN>(SelectObject(hdc, pen));
            const auto drawHorizontal = [&](int r, int firstColumn, int endColumn)
            {
                const int y = top + rowY[static_cast<std::size_t>(r)];
                MoveToEx(hdc, contentLeft + columnX[static_cast<std::size_t>(firstColumn)], y,
                    nullptr);
                LineTo(hdc, contentLeft + columnX[static_cast<std::size_t>(endColumn)], y);
            };
            const auto drawVertical = [&](int c, int firstRow, int endRow)
            {
                const int x = contentLeft + columnX[static_cast<std::size_t>(c)];
                MoveToEx(hdc, x, top + rowY[static_cast<std::size_t>(firstRow)], nullptr);
                LineTo(hdc, x, top + rowY[static_cast<std::size_t>(endRow)]);
            };
            for (int r = 0; r <= rows; ++r)
            {
                if (r == 0 || r == rows)
                {
                    drawHorizontal(r, 0, cols);
                    continue;
                }
                for (int c = 0; c < cols;)
                {
                    const bool visible = owner[static_cast<std::size_t>((r - 1) * cols + c)]
                        != owner[static_cast<std::size_t>(r * cols + c)];
                    if (!visible)
                    {
                        ++c;
                        continue;
                    }
                    const int start = c;
                    while (c < cols && owner[static_cast<std::size_t>((r - 1) * cols + c)]
                        != owner[static_cast<std::size_t>(r * cols + c)])
                    {
                        ++c;
                    }
                    drawHorizontal(r, start, c);
                }
            }
            for (int c = 0; c <= cols; ++c)
            {
                if (c == 0 || c == cols)
                {
                    drawVertical(c, 0, rows);
                    continue;
                }
                for (int r = 0; r < rows;)
                {
                    const bool visible = owner[static_cast<std::size_t>(r * cols + c - 1)]
                        != owner[static_cast<std::size_t>(r * cols + c)];
                    if (!visible)
                    {
                        ++r;
                        continue;
                    }
                    const int start = r;
                    while (r < rows && owner[static_cast<std::size_t>(r * cols + c - 1)]
                        != owner[static_cast<std::size_t>(r * cols + c)])
                    {
                        ++r;
                    }
                    drawVertical(c, start, r);
                }
            }
            SelectObject(hdc, oldPen);
            DeleteObject(pen);
        }

        // ---------- Mermaid 图表离屏渲染 ----------
        bool BuildMermaidPrintItem(JobContext& ctx, const std::string& source,
            int contentWidth, int contentHeight, PrintItem& out)
        {
            if (source.empty() || contentWidth <= 0 || contentHeight <= 0 || ctx.dpi <= 0)
            {
                return false;
            }

            const double targetScale = static_cast<double>(ctx.dpi) / 96.0;
            const double contentWidthDip = static_cast<double>(contentWidth) / targetScale;
            const double contentHeightDip = static_cast<double>(contentHeight) / targetScale;
            constexpr double kHorizontalPaddingDip = 16.0;
            constexpr double kVerticalPaddingDip = 8.0;
            const float maxLayoutWidth = static_cast<float>(
                std::max(80.0, contentWidthDip - kHorizontalPaddingDip * 2.0));

            MermaidFlowchart chart;
            MermaidLayout flowchartLayout;
            MermaidSequence sequence;
            MermaidSequenceLayout sequenceLayout;
            bool flowchart = false;
            if (parseMermaidChart(source, chart))
            {
                flowchartLayout = layoutMermaidFlowchart(chart, maxLayoutWidth);
                flowchart = flowchartLayout.width > 0.0f && !flowchartLayout.nodes.empty();
            }
            if (!flowchart)
            {
                if (!parseMermaidSequence(source, sequence))
                {
                    return false;
                }
                sequenceLayout = layoutMermaidSequence(sequence, maxLayoutWidth);
                if (sequenceLayout.width <= 0.0f || sequenceLayout.centerX.empty())
                {
                    return false;
                }
            }

            const double layoutWidth = flowchart
                ? static_cast<double>(flowchartLayout.width)
                : static_cast<double>(sequenceLayout.width);
            const double layoutHeight = flowchart
                ? static_cast<double>(flowchartLayout.height)
                : static_cast<double>(sequenceLayout.height);
            const double totalHeightDip = layoutHeight + kVerticalPaddingDip * 2.0;
            const double fit = totalHeightDip > contentHeightDip
                ? contentHeightDip / totalHeightDip : 1.0;
            const double outputWidthDip = contentWidthDip * fit;
            const double outputHeightDip = totalHeightDip * fit;
            const int renderDpi = std::clamp(ctx.dpi, 96, 300);
            const double renderScale = static_cast<double>(renderDpi) / 96.0 * fit;
            const int bitmapWidth = std::max(1, static_cast<int>(std::lround(outputWidthDip * renderDpi / 96.0)));
            const int bitmapHeight = std::max(1, static_cast<int>(std::lround(outputHeightDip * renderDpi / 96.0)));
            const int imageWidth = std::max(1, static_cast<int>(std::lround(outputWidthDip * targetScale)));
            const int imageHeight = std::max(1, static_cast<int>(std::lround(outputHeightDip * targetScale)));

            HDC memDc = CreateCompatibleDC(nullptr);
            if (memDc == nullptr)
            {
                return false;
            }
            BITMAPINFO bitmapInfo{};
            bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bitmapInfo.bmiHeader.biWidth = bitmapWidth;
            bitmapInfo.bmiHeader.biHeight = -bitmapHeight;
            bitmapInfo.bmiHeader.biPlanes = 1;
            bitmapInfo.bmiHeader.biBitCount = 32;
            bitmapInfo.bmiHeader.biCompression = BI_RGB;
            void* pixels = nullptr;
            HBITMAP dib = CreateDIBSection(memDc, &bitmapInfo, DIB_RGB_COLORS, &pixels, nullptr, 0);
            if (dib == nullptr || pixels == nullptr)
            {
                DeleteDC(memDc);
                return false;
            }
            HGDIOBJ oldBitmap = SelectObject(memDc, dib);

            bool rendered = false;
            Microsoft::WRL::ComPtr<ID2D1Factory> factory;
            if (SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                factory.GetAddressOf())) && factory)
            {
                const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
                    D2D1_RENDER_TARGET_TYPE_DEFAULT,
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                    96.0f, 96.0f);
                Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> target;
                if (SUCCEEDED(factory->CreateDCRenderTarget(&props, target.GetAddressOf())) && target)
                {
                    RECT bindRect{ 0, 0, bitmapWidth, bitmapHeight };
                    if (SUCCEEDED(target->BindDC(memDc, &bindRect)))
                    {
                        target->BeginDraw();
                        target->SetTransform(D2D1::Matrix3x2F::Identity());
                        target->Clear(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f));
                        const float scale = static_cast<float>(renderScale);
                        target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale));
                        const float originX = static_cast<float>(
                            (contentWidthDip - layoutWidth) * 0.5);
                        const float originY = static_cast<float>(kVerticalPaddingDip);
                        const MermaidDiagramPalette palette;
                        if (flowchart)
                        {
                            DrawMermaidFlowchartDiagram(target.Get(), chart, flowchartLayout,
                                originX, originY, palette);
                        }
                        else
                        {
                            DrawMermaidSequenceDiagram(target.Get(), sequence, sequenceLayout,
                                originX, originY, palette);
                        }
                        rendered = SUCCEEDED(target->EndDraw());
                    }
                }
            }

            SelectObject(memDc, oldBitmap);
            std::unique_ptr<Gdiplus::Bitmap> bitmap;
            if (rendered)
            {
                Gdiplus::Bitmap* raw = Gdiplus::Bitmap::FromHBITMAP(dib, nullptr);
                if (raw != nullptr && raw->GetLastStatus() == Gdiplus::Ok
                    && raw->GetWidth() == static_cast<UINT>(bitmapWidth)
                    && raw->GetHeight() == static_cast<UINT>(bitmapHeight))
                {
                    bitmap.reset(raw);
                }
                else
                {
                    delete raw;
                }
            }
            DeleteObject(dib);
            DeleteDC(memDc);
            if (!bitmap)
            {
                return false;
            }

            out.kind = PrintItem::Kind::IMAGE;
            out.bitmap = std::move(bitmap);
            out.imageWidth = imageWidth;
            out.imageHeight = imageHeight;
            out.height = imageHeight;
            out.centerImage = true;
            return true;
        }

        // ---------- 文档 → 打印条目 ----------
        std::vector<PrintItem> BuildPrintItems(JobContext& ctx, const std::wstring& baseDir,
            const PreviewDocument& model, int contentWidth, int contentHeight)
        {
            std::vector<PrintItem> items;
            const int bodyHeight = ctx.Metrics(ctx.fonts->Get(false, 110, false, false)).tmHeight;
            std::vector<int> tableAtLine(model.lines.size(), -1);
            std::vector<bool> tableCovered(model.lines.size(), false);
            for (std::size_t t = 0; t < model.tables.size(); ++t)
            {
                const PreviewTableGrid& grid = model.tables[t];
                if (grid.firstLine < 0 || grid.firstLine >= static_cast<int>(model.lines.size())
                    || grid.rowCount <= 0)
                {
                    continue;
                }
                tableAtLine[static_cast<std::size_t>(grid.firstLine)] = static_cast<int>(t);
                for (int r = 1; r < grid.rowCount; ++r)
                {
                    const int line = grid.firstLine + r;
                    if (line < static_cast<int>(model.lines.size()))
                    {
                        tableCovered[static_cast<std::size_t>(line)] = true;
                    }
                }
            }
            const auto findImage = [&model](int line) -> const PreviewImageBlock*
            {
                for (const PreviewImageBlock& block : model.images)
                {
                    if (block.line == line) return &block;
                }
                return nullptr;
            };
            const auto findMermaid = [&model](int line) -> const PreviewMermaidBlock*
            {
                for (const PreviewMermaidBlock& block : model.mermaid)
                {
                    if (block.line == line) return &block;
                }
                return nullptr;
            };
            const auto makeCodeLine = [&](const std::wstring& text) -> PrintItem
            {
                PrintItem item;
                item.kind = PrintItem::Kind::LINES;
                item.fullWidthBackground = true;
                item.background = RgbOf(kCodeBackground);
                StyledRun run;
                run.text = text;
                run.font = ctx.fonts->Get(true, 95, false, false);
                run.color = RgbOf(kCodeTextColor);
                std::vector<StyledRun> runs{ run };
                item.lines = WrapRuns(ctx, runs, contentWidth);
                if (item.lines.empty())
                {
                    PrintLineLayout blank;
                    blank.height = ctx.Metrics(run.font).tmHeight + ctx.Metrics(run.font).tmExternalLeading;
                    item.lines.push_back(blank);
                }
                for (const PrintLineLayout& line : item.lines)
                {
                    item.height += line.height;
                }
                return item;
            };

            for (std::size_t li = 0; li < model.lines.size(); ++li)
            {
                const int lineIndex = static_cast<int>(li);
                if (tableCovered[li])
                {
                    continue;
                }
                if (tableAtLine[li] >= 0)
                {
                    PrintItem item = BuildTableItem(ctx, model.tables[static_cast<std::size_t>(tableAtLine[li])], contentWidth);
                    if (item.height > 0)
                    {
                        items.push_back(std::move(item));
                    }
                    continue;
                }
                const PreviewLine& line = model.lines[li];
                switch (line.style)
                {
                case PreviewLineStyle::BLANK:
                {
                    PrintItem item;
                    item.kind = PrintItem::Kind::SPACE;
                    item.height = std::max(8, bodyHeight / 2);
                    items.push_back(std::move(item));
                    break;
                }
                case PreviewLineStyle::HORIZONTAL_RULE:
                {
                    PrintItem item;
                    item.kind = PrintItem::Kind::RULE;
                    item.height = std::max(12, ctx.dpi * 14 / 96);
                    items.push_back(std::move(item));
                    break;
                }
                case PreviewLineStyle::IMAGE:
                {
                    const PreviewImageBlock* block = findImage(lineIndex);
                    std::wstring alt = block != nullptr ? block->alt : std::wstring(L"图片");
                    if (alt.empty() && block != nullptr)
                    {
                        alt = text::utf8ToWide(block->source);
                    }
                    std::unique_ptr<Gdiplus::Bitmap> bitmap;
                    if (block != nullptr && block->source.rfind("http://", 0) != 0
                        && block->source.rfind("https://", 0) != 0
                        && block->source.rfind("data:", 0) != 0)
                    {
                        const std::wstring path = ResolveImagePath(block->source, baseDir);
                        if (!path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
                        {
                            bitmap.reset(Gdiplus::Bitmap::FromFile(path.c_str(), FALSE));
                            if (bitmap && (bitmap->GetLastStatus() != Gdiplus::Ok
                                || bitmap->GetWidth() == 0 || bitmap->GetHeight() == 0))
                            {
                                bitmap.reset();
                            }
                        }
                    }
                    if (bitmap)
                    {
                        const float naturalWidth = static_cast<float>(bitmap->GetWidth());
                        const float naturalHeight = static_cast<float>(bitmap->GetHeight());
                        float scale = std::min(1.0f, std::min(contentWidth / naturalWidth,
                            contentHeight * 0.55f / naturalHeight));
                        if (scale > 3.0f) scale = 1.0f;
                        PrintItem item;
                        item.kind = PrintItem::Kind::IMAGE;
                        item.bitmap = std::move(bitmap);
                        item.imageWidth = std::max(1, static_cast<int>(naturalWidth * scale));
                        item.imageHeight = std::max(1, static_cast<int>(naturalHeight * scale));
                        item.height = item.imageHeight;
                        items.push_back(std::move(item));
                    }
                    else
                    {
                        PreviewLine fallback;
                        fallback.style = PreviewLineStyle::PARAGRAPH;
                        PreviewRun run;
                        run.text = L"[图片无法显示：" + alt + L"]";
                        run.style.code = true;
                        fallback.runs.push_back(std::move(run));
                        std::vector<StyledRun> runs = BuildStyledRuns(fallback, *ctx.fonts);
                        PrintItem item;
                        item.kind = PrintItem::Kind::LINES;
                        item.lines = WrapRuns(ctx, runs, contentWidth);
                        for (const PrintLineLayout& ln : item.lines) item.height += ln.height;
                        items.push_back(std::move(item));
                    }
                    break;
                }
                case PreviewLineStyle::MERMAID:
                {
                    const PreviewMermaidBlock* block = findMermaid(lineIndex);
                    if (block != nullptr)
                    {
                        PrintItem diagram;
                        if (BuildMermaidPrintItem(ctx, block->source, contentWidth, contentHeight,
                            diagram))
                        {
                            items.push_back(std::move(diagram));
                            break;
                        }
                        const std::wstring source = text::utf8ToWide(block->source);
                        std::size_t start = 0;
                        while (start <= source.size())
                        {
                            const std::size_t nl = source.find(L'\n', start);
                            const std::wstring segment = nl == std::wstring::npos
                                ? source.substr(start) : source.substr(start, nl - start);
                            items.push_back(makeCodeLine(segment));
                            if (nl == std::wstring::npos) break;
                            start = nl + 1;
                        }
                    }
                    else
                    {
                        items.push_back(makeCodeLine(L"[Mermaid 图表]"));
                    }
                    break;
                }
                case PreviewLineStyle::CODE:
                {
                    PrintItem item;
                    item.kind = PrintItem::Kind::LINES;
                    item.fullWidthBackground = true;
                    item.background = RgbOf(kCodeBackground);
                    std::vector<StyledRun> runs = BuildStyledRuns(line, *ctx.fonts);
                    item.lines = WrapRuns(ctx, runs, contentWidth);
                    if (item.lines.empty())
                    {
                        PrintLineLayout blank;
                        const HFONT font = ctx.fonts->Get(true, 95, false, false);
                        blank.height = ctx.Metrics(font).tmHeight + ctx.Metrics(font).tmExternalLeading;
                        item.lines.push_back(blank);
                    }
                    for (const PrintLineLayout& ln : item.lines)
                    {
                        item.height += ln.height;
                    }
                    items.push_back(std::move(item));
                    break;
                }
                default:
                {
                    std::vector<StyledRun> runs = BuildStyledRuns(line, *ctx.fonts);
                    PrintItem item;
                    item.kind = PrintItem::Kind::LINES;
                    item.lines = WrapRuns(ctx, runs, contentWidth);
                    for (const PrintLineLayout& ln : item.lines)
                    {
                        item.height += ln.height;
                    }
                    if (item.height > 0)
                    {
                        items.push_back(std::move(item));
                    }
                    break;
                }
                }
            }
            return items;
        }

        void DrawItem(JobContext& ctx, const PrintItem& item, int contentLeft, int contentWidth, int top)
        {
            switch (item.kind)
            {
            case PrintItem::Kind::SPACE:
                break;
            case PrintItem::Kind::RULE:
            {
                const int y = top + item.height / 2;
                HPEN pen = CreatePen(PS_SOLID, std::max(1, ctx.dpi / 96), RgbOf(kBorderColor));
                HPEN old = static_cast<HPEN>(SelectObject(ctx.hdc, pen));
                MoveToEx(ctx.hdc, contentLeft, y, nullptr);
                LineTo(ctx.hdc, contentLeft + contentWidth, y);
                SelectObject(ctx.hdc, old);
                DeleteObject(pen);
                break;
            }
            case PrintItem::Kind::LINES:
            {
                int y = top;
                for (const PrintLineLayout& line : item.lines)
                {
                    DrawLineLayout(ctx, line, contentLeft, contentWidth, y,
                        item.fullWidthBackground ? item.background : CLR_NONE);
                    y += line.height;
                }
                break;
            }
            case PrintItem::Kind::IMAGE:
                if (item.bitmap)
                {
                    const int left = contentLeft + (item.centerImage
                        ? std::max(0, (contentWidth - item.imageWidth) / 2) : 0);
                    Gdiplus::Graphics graphics(ctx.hdc);
                    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                    graphics.DrawImage(item.bitmap.get(),
                        Gdiplus::Rect(left, top, item.imageWidth, item.imageHeight));
                }
                break;
            case PrintItem::Kind::TABLE:
                DrawTable(ctx, item.table, contentLeft, top);
                break;
            }
        }

        void DrawHeaderFooter(JobContext& ctx, const PrintPageSettings& settings,
            const std::wstring& title, int pageIndex, int totalPages, int pageWidth, int pageHeight,
            int marginL, int marginR, int marginT, int marginB)
        {
            HDC hdc = ctx.hdc;
            SetBkMode(hdc, TRANSPARENT);
            const HFONT smallFont = ctx.fonts->Get(false, 85, false, false);
            const TEXTMETRICW& tm = ctx.Metrics(smallFont);
            const int textHeight = tm.tmHeight + tm.tmExternalLeading;
            const int contentLeft = marginL;
            const int contentWidth = pageWidth - marginL - marginR;
            HFONT oldFont = static_cast<HFONT>(SelectObject(hdc, smallFont));

            if (settings.headerEnabled)
            {
                std::wstring header = settings.headerText.empty() ? title : settings.headerText;
                if (!header.empty())
                {
                    const int headerTop = marginT > textHeight
                        ? (marginT - textHeight) / 2 : 0;
                    SetTextColor(hdc, RgbOf(kSecondaryColor));
                    TextOutW(hdc, contentLeft, headerTop, header.c_str(),
                        static_cast<int>(header.size()));
                }
            }
            if (settings.pageNumbersEnabled || !settings.footerText.empty())
            {
                const int footerTop = pageHeight - marginB + (marginB > textHeight
                    ? (marginB - textHeight) / 2 : 0);
                SetTextColor(hdc, RgbOf(kSecondaryColor));
                if (!settings.footerText.empty())
                {
                    TextOutW(hdc, contentLeft, footerTop, settings.footerText.c_str(),
                        static_cast<int>(settings.footerText.size()));
                }
                if (settings.pageNumbersEnabled)
                {
                    const std::wstring label = FormatPageNumberLabel(pageIndex + 1, totalPages);
                    const int labelWidth = ctx.MeasureText(smallFont, label);
                    TextOutW(hdc, contentLeft + contentWidth - labelWidth, footerTop, label.c_str(),
                        static_cast<int>(label.size()));
                }
            }
            SelectObject(hdc, oldFont);
        }

        /** @brief 覆盖渲染目标几何（内存 DC 无法从设备查询纸张与 DPI）。 */
        struct RenderTargetInfo
        {
            int dpi = 96;
            int pageWidth = 0;
            int pageHeight = 0;
            std::function<bool()> savePage;  // 逐页编码，整篇只排版一次。
        };

        /** @brief 渲染整个打印作业到设备上下文；成功返回页数，失败返回 -1。 */
        int RenderPrintJob(HDC hdc, const PrintJobOptions& options, std::wstring& error,
            const RenderTargetInfo* target = nullptr)
        {
            const int dpi = target != nullptr ? target->dpi : GetDeviceCaps(hdc, LOGPIXELSY);
            if (dpi <= 0)
            {
                error = L"无法读取打印设备 DPI。";
                return -1;
            }
            int pageWidth = target != nullptr ? target->pageWidth : GetDeviceCaps(hdc, HORZRES);
            int pageHeight = target != nullptr ? target->pageHeight : GetDeviceCaps(hdc, VERTRES);
            if (pageWidth <= 0 || pageHeight <= 0)
            {
                const PaperDimensionsMm paper = GetPaperDimensionsMm(options.settings.paper);
                pageWidth = MmToPx(paper.width, dpi);
                pageHeight = MmToPx(paper.height, dpi);
            }
            const PrintPageSettings& settings = options.settings;
            const int marginL = MmToPx(settings.marginLeftMm, dpi);
            const int marginR = MmToPx(settings.marginRightMm, dpi);
            const int marginT = MmToPx(settings.marginTopMm, dpi);
            const int marginB = MmToPx(settings.marginBottomMm, dpi);
            const int contentWidth = pageWidth - marginL - marginR;
            const int contentHeight = pageHeight - marginT - marginB;
            if (contentWidth <= 40 || contentHeight <= 40)
            {
                error = L"页面边距过大，内容区不足。";
                return -1;
            }

            const std::wstring uiFamily = options.bodyFontFamily.empty()
                ? std::wstring(L"Microsoft YaHei UI") : options.bodyFontFamily;
            const std::wstring codeFamily = options.codeFontFamily.empty()
                ? std::wstring(L"Consolas") : options.codeFontFamily;
            FontPool fonts(dpi, uiFamily, codeFamily);
            JobContext ctx;
            ctx.hdc = hdc;
            ctx.dpi = dpi;
            ctx.fonts = &fonts;
            HGDIOBJ oldFont = SelectObject(hdc, GetStockObject(DEFAULT_GUI_FONT));

            // 构建文档模型
            PreviewDocument model;
            if (options.markdown)
            {
                model = buildMarkdownPreview(options.text, MarkdownRenderOptions{});
            }
            else
            {
                const std::wstring wide = text::utf8ToWide(options.text);
                std::size_t start = 0;
                while (start <= wide.size())
                {
                    const std::size_t nl = wide.find(L'\n', start);
                    std::wstring segment = nl == std::wstring::npos
                        ? wide.substr(start) : wide.substr(start, nl - start);
                    if (!segment.empty() && segment.back() == L'\r')
                    {
                        segment.pop_back();
                    }
                    PreviewLine line;
                    line.style = PreviewLineStyle::CODE;
                    PreviewRun run;
                    run.text = std::move(segment);
                    run.style.code = true;
                    line.runs.push_back(std::move(run));
                    model.lines.push_back(std::move(line));
                    if (nl == std::wstring::npos) break;
                    start = nl + 1;
                }
                if (model.lines.empty())
                {
                    model.lines.push_back(PreviewLine{});
                }
            }

            std::vector<PrintItem> items = BuildPrintItems(ctx, options.baseDir, model,
                contentWidth, contentHeight);
            std::vector<double> heights;
            heights.reserve(items.size());
            for (const PrintItem& item : items)
            {
                heights.push_back(static_cast<double>(item.height));
            }
            const std::vector<PrintPageRange> pages =
                PaginatePrintItems(heights, static_cast<double>(contentHeight));
            const int totalPages = static_cast<int>(pages.size());
            const std::wstring jobTitle = options.title.empty()
                ? std::wstring(L"EasyPad 文档") : options.title;

            for (int pageIndex = 0; pageIndex < totalPages; ++pageIndex)
            {
                if (target)
                {
                    PatBlt(hdc, 0, 0, pageWidth, pageHeight, WHITENESS);
                }
                else if (StartPage(hdc) <= 0)
                {
                    error = L"开始打印页面失败。";
                    SelectObject(hdc, oldFont);
                    return -1;
                }
                const PrintPageRange& range = pages[static_cast<std::size_t>(pageIndex)];
                DrawHeaderFooter(ctx, settings, jobTitle, pageIndex, totalPages, pageWidth,
                    pageHeight, marginL, marginR, marginT, marginB);
                const int saved = SaveDC(hdc);
                IntersectClipRect(hdc, marginL, marginT, marginL + contentWidth, marginT + contentHeight);
                int y = marginT;
                const std::size_t begin = range.firstItem;
                const std::size_t end = pageIndex + 1 < totalPages
                    ? pages[static_cast<std::size_t>(pageIndex) + 1].firstItem
                    : items.size();
                for (std::size_t i = begin; i < end; ++i)
                {
                    DrawItem(ctx, items[i], marginL, contentWidth, y);
                    y += items[i].height;
                }
                RestoreDC(hdc, saved);
                if (target ? !target->savePage() : EndPage(hdc) <= 0)
                {
                    error = target ? L"PDF 页面图像编码失败。" : L"结束打印页面失败。";
                    SelectObject(hdc, oldFont);
                    return -1;
                }
            }
            SelectObject(hdc, oldFont);
            return totalPages;
        }

        // ---------- 内置光栅 PDF 回退（系统未安装 Microsoft Print to PDF 时使用） ----------

        // PNG 的 IDAT 数据可直接用于 PDF FlateDecode，避免 JPEG 在字形边缘产生色斑。
        bool EncodePdfPage(Gdiplus::Bitmap& image, std::vector<unsigned char>& compressed)
        {
            const CLSID pngEncoder = { 0x557cf406, 0x1a04, 0x11d3,
                { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
            Microsoft::WRL::ComPtr<IStream> stream;
            if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))
                || image.Save(stream.Get(), &pngEncoder, nullptr) != Gdiplus::Ok)
            {
                return false;
            }
            LARGE_INTEGER zero{};
            if (FAILED(stream->Seek(zero, STREAM_SEEK_SET, nullptr))) return false;
            const auto read = [&](void* data, ULONG count)
            {
                ULONG actual = 0;
                return SUCCEEDED(stream->Read(data, count, &actual)) && actual == count;
            };
            // 校验 8 位、RGB、非隔行的 IHDR，跳过 CRC 和辅助数据块。
            BYTE header[33]{};
            if (!read(header, sizeof(header)) || std::memcmp(header + 12, "IHDR", 4)
                || header[24] != 8 || header[25] != 2 || header[28] != 0) return false;
            BYTE chunk[8]{};
            while (read(chunk, sizeof(chunk)))
            {
                const ULONG length = (ULONG(chunk[0]) << 24) | (ULONG(chunk[1]) << 16)
                    | (ULONG(chunk[2]) << 8) | chunk[3];
                if (std::memcmp(chunk + 4, "IEND", 4) == 0) return !compressed.empty();
                LARGE_INTEGER skip{};
                skip.QuadPart = 4;
                if (std::memcmp(chunk + 4, "IDAT", 4) == 0)
                {
                    const auto offset = compressed.size();
                    compressed.resize(offset + length);
                    if (!read(compressed.data() + offset, length)) return false;
                }
                else skip.QuadPart += length;
                if (FAILED(stream->Seek(skip, STREAM_SEEK_CUR, nullptr))) return false;
            }
            return false;
        }

        bool ExportPdfViaRaster(const PrintJobOptions& options, const std::wstring& outputPath,
            std::wstring& error)
        {
            constexpr int kDpi = 300;
            const PaperDimensionsMm paper = GetPaperDimensionsMm(options.settings.paper);
            const int pageWidth = MmToPx(paper.width, kDpi);
            const int pageHeight = MmToPx(paper.height, kDpi);
            if (pageWidth <= 0 || pageHeight <= 0)
            {
                error = L"纸张尺寸无效。";
                return false;
            }
            GdiplusSession gdiplus;
            HDC memDc = CreateCompatibleDC(nullptr);
            if (memDc == nullptr)
            {
                error = L"无法创建离屏绘图上下文。";
                return false;
            }
            BITMAPINFO bitmapInfo{};
            bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bitmapInfo.bmiHeader.biWidth = pageWidth;
            bitmapInfo.bmiHeader.biHeight = -pageHeight;   // 顶向下
            bitmapInfo.bmiHeader.biPlanes = 1;
            bitmapInfo.bmiHeader.biBitCount = 24;
            bitmapInfo.bmiHeader.biCompression = BI_RGB;
            void* pixels = nullptr;
            HBITMAP dib = CreateDIBSection(memDc, &bitmapInfo, DIB_RGB_COLORS, &pixels, nullptr, 0);
            if (dib == nullptr || pixels == nullptr)
            {
                DeleteDC(memDc);
                error = L"无法创建离屏位图。";
                return false;
            }
            const int stride = ((pageWidth * 3 + 3) & ~3);
            HGDIOBJ oldBitmap = SelectObject(memDc, dib);

            RenderTargetInfo info;
            info.dpi = kDpi;
            info.pageWidth = pageWidth;
            info.pageHeight = pageHeight;
            std::vector<std::vector<unsigned char>> pageImages;
            info.savePage = [&]()
            {
                GdiFlush();
                Gdiplus::Bitmap image(pageWidth, pageHeight, stride, PixelFormat24bppRGB,
                    static_cast<BYTE*>(pixels));
                return EncodePdfPage(image, pageImages.emplace_back());
            };
            std::wstring renderError;
            const int totalPages = RenderPrintJob(memDc, options, renderError, &info);
            SelectObject(memDc, oldBitmap);
            DeleteObject(dib);
            DeleteDC(memDc);
            if (totalPages <= 0)
            {
                error = renderError.empty() ? std::wstring(L"PDF 排版渲染失败。") : renderError;
                return false;
            }

            const int widthPt = static_cast<int>(std::lround(paper.width / 25.4 * 72.0));
            const int heightPt = static_cast<int>(std::lround(paper.height / 25.4 * 72.0));
            const int pageCount = static_cast<int>(pageImages.size());
            const int objectCount = 2 + pageCount * 3;
            std::string pdf;
            pdf.reserve(static_cast<std::size_t>(pageCount) * 256 * 1024);
            pdf += "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
            std::vector<long long> offsets(static_cast<std::size_t>(objectCount) + 1, 0);
            const auto beginObject = [&pdf, &offsets](int id)
            {
                offsets[static_cast<std::size_t>(id)] = static_cast<long long>(pdf.size());
                pdf += std::to_string(id) + " 0 obj\n";
            };
            beginObject(1);
            pdf += "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";
            beginObject(2);
            std::string kids;
            for (int i = 0; i < pageCount; ++i)
            {
                kids += std::to_string(3 + i * 3) + " 0 R";
                if (i + 1 < pageCount)
                {
                    kids += " ";
                }
            }
            pdf += "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pageCount)
                + " >>\nendobj\n";
            for (int i = 0; i < pageCount; ++i)
            {
                const int pageObj = 3 + i * 3;
                const int imageObj = pageObj + 1;
                const int contentObj = pageObj + 2;
                beginObject(pageObj);
                pdf += "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + std::to_string(widthPt)
                    + " " + std::to_string(heightPt) + "] /Resources << /XObject << /Im0 "
                    + std::to_string(imageObj) + " 0 R >> >> /Contents "
                    + std::to_string(contentObj) + " 0 R >>\nendobj\n";
                beginObject(imageObj);
                const std::vector<unsigned char>& compressed = pageImages[static_cast<std::size_t>(i)];
                pdf += "<< /Type /XObject /Subtype /Image /Width " + std::to_string(pageWidth)
                    + " /Height " + std::to_string(pageHeight)
                    + " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /FlateDecode "
                    + "/DecodeParms << /Predictor 15 /Colors 3 /BitsPerComponent 8 /Columns "
                    + std::to_string(pageWidth) + " >> /Length "
                    + std::to_string(compressed.size()) + " >>\nstream\n";
                pdf.append(reinterpret_cast<const char*>(compressed.data()), compressed.size());
                pdf += "\nendstream\nendobj\n";
                beginObject(contentObj);
                const std::string content = "q " + std::to_string(widthPt) + " 0 0 "
                    + std::to_string(heightPt) + " 0 0 cm /Im0 Do Q\n";
                pdf += "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content
                    + "endstream\nendobj\n";
            }
            const long long xrefOffset = static_cast<long long>(pdf.size());
            pdf += "xref\n0 " + std::to_string(objectCount + 1) + "\n";
            pdf += "0000000000 65535 f \n";
            for (int id = 1; id <= objectCount; ++id)
            {
                char line[32] = {};
                std::snprintf(line, sizeof(line), "%010lld 00000 n \n",
                    offsets[static_cast<std::size_t>(id)]);
                pdf += line;
            }
            pdf += "trailer\n<< /Size " + std::to_string(objectCount + 1)
                + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xrefOffset) + "\n%%EOF\n";
            std::ofstream file(outputPath, std::ios::binary | std::ios::trunc);
            if (!file)
            {
                error = L"无法写入 PDF 文件：" + outputPath;
                return false;
            }
            file.write(pdf.data(), static_cast<std::streamsize>(pdf.size()));
            if (!file)
            {
                error = L"写入 PDF 文件失败：" + outputPath;
                return false;
            }
            return true;
        }
    }

    bool PrintDocumentInteractive(HWND owner, const PrintJobOptions& options, std::wstring& error)
    {
        error.clear();
        PRINTDLGW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = owner;
        dialog.Flags = PD_RETURNDC | PD_NOPAGENUMS | PD_NOSELECTION | PD_NOCURRENTPAGE;
        if (!PrintDlgW(&dialog))
        {
            if (CommDlgExtendedError() != 0)
            {
                error = L"无法打开打印对话框。";
            }
            return false;
        }
        HDC hdc = dialog.hDC;
        GdiplusSession gdiplus;
        DOCINFOW docInfo{};
        docInfo.cbSize = sizeof(docInfo);
        const std::wstring jobTitle = options.title.empty()
            ? std::wstring(L"EasyPad 文档") : options.title;
        docInfo.lpszDocName = jobTitle.c_str();
        if (StartDocW(hdc, &docInfo) <= 0)
        {
            error = L"启动打印作业失败（请检查所选打印机）。";
            DeleteDC(hdc);
            if (dialog.hDevMode) GlobalFree(dialog.hDevMode);
            if (dialog.hDevNames) GlobalFree(dialog.hDevNames);
            return false;
        }
        std::wstring renderError;
        const int pages = RenderPrintJob(hdc, options, renderError);
        bool ok = pages >= 0;
        if (!ok)
        {
            error = renderError;
        }
        const int endCode = EndDoc(hdc);
        if (ok && endCode <= 0)
        {
            error = L"结束打印作业失败。";
            ok = false;
        }
        DeleteDC(hdc);
        if (dialog.hDevMode) GlobalFree(dialog.hDevMode);
        if (dialog.hDevNames) GlobalFree(dialog.hDevNames);
        return ok;
    }

    bool ExportDocumentToPdf(const PrintJobOptions& options, const std::wstring& outputPath,
        std::wstring& error)
    {
        error.clear();
        static constexpr wchar_t kPdfPrinter[] = L"Microsoft Print to PDF";
        HDC hdc = CreateDCW(L"WINSPOOL", kPdfPrinter, nullptr, nullptr);
        if (hdc == nullptr)
        {
            // 系统未安装 Microsoft Print to PDF 驱动（精简版系统或已卸载可选功能）：回退内置光栅 PDF。
            return ExportPdfViaRaster(options, outputPath, error);
        }
        GdiplusSession gdiplus;
        DOCINFOW docInfo{};
        docInfo.cbSize = sizeof(docInfo);
        const std::wstring jobTitle = options.title.empty()
            ? std::wstring(L"EasyPad 文档") : options.title;
        docInfo.lpszDocName = jobTitle.c_str();
        docInfo.lpszOutput = outputPath.c_str();
        if (StartDocW(hdc, &docInfo) <= 0)
        {
            error = L"启动 PDF 打印作业失败。";
            DeleteDC(hdc);
            return false;
        }
        std::wstring renderError;
        const int pages = RenderPrintJob(hdc, options, renderError);
        bool ok = pages >= 0;
        if (!ok)
        {
            error = renderError;
        }
        const int endCode = EndDoc(hdc);
        if (ok && endCode <= 0)
        {
            error = L"写入 PDF 文件失败。";
            ok = false;
        }
        DeleteDC(hdc);
        if (ok && GetFileAttributesW(outputPath.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            error = L"PDF 文件未生成：" + outputPath;
            ok = false;
        }
        return ok;
    }
}
