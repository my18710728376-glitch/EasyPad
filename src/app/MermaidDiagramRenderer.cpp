#include "MermaidDiagramRenderer.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <sstream>
#include <string>

#include <wrl/client.h>

#include "AppFonts.h"
#include "ZufyUI.h"

#undef min
#undef max

namespace easypad
{
    namespace
    {
        ZufyUI::Color ColorFromArgb(uint32_t argb)
        {
            return ZufyUI::Color::FromArgb(
                static_cast<uint8_t>((argb >> 24) & 0xFF),
                static_cast<uint8_t>((argb >> 16) & 0xFF),
                static_cast<uint8_t>((argb >> 8) & 0xFF),
                static_cast<uint8_t>(argb & 0xFF));
        }

        uint32_t PackColor(const ZufyUI::Color& color)
        {
            const auto channel = [](float value) -> uint32_t
            {
                return static_cast<uint32_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
            };
            return (channel(color.a) << 24) | (channel(color.r) << 16)
                | (channel(color.g) << 8) | channel(color.b);
        }

        ZufyUI::FontSpec MakeDiagramFont(float size)
        {
            return fonts::make(size, false, false, fonts::Role::UI);
        }

        /** @brief 按真实字体度量文本宽度（DIP），用于标签胶囊尺寸计算。 */
        float MeasureTextWidth(const std::wstring& text, const ZufyUI::FontSpec& font)
        {
            if (text.empty())
            {
                return 0.0f;
            }
            ZufyUI::FontManager& manager = ZufyUI::FontManager::Instance();
            IDWriteFactory* factory = manager.GetFactory();
            IDWriteTextFormat* format = manager.GetFormat(font);
            if (factory == nullptr || format == nullptr)
            {
                return 0.0f;
            }
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                format, 1.0e6f, 1.0e4f, layout.GetAddressOf())) || !layout)
            {
                return 0.0f;
            }
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            return metrics.widthIncludingTrailingWhitespace > 0.0f
                ? metrics.widthIncludingTrailingWhitespace : metrics.width;
        }

        /** @brief 在指定矩形内居中绘制单段文本（用于节点标签与连线标签）。 */
        void DrawTextInRect(ID2D1RenderTarget* rt, const std::wstring& text,
            const ZufyUI::FontSpec& font, const ZufyUI::Color& color,
            const ZufyUI::Rect& rect)
        {
            if (text.empty() || rt == nullptr || rect.width <= 1.0f || rect.height <= 1.0f)
            {
                return;
            }
            ZufyUI::FontManager& manager = ZufyUI::FontManager::Instance();
            IDWriteFactory* factory = manager.GetFactory();
            IDWriteTextFormat* format = manager.GetFormat(font);
            if (factory == nullptr || format == nullptr)
            {
                return;
            }
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                format, rect.width, rect.height, layout.GetAddressOf())) || !layout)
            {
                return;
            }
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (FAILED(rt->CreateSolidColorBrush(color.ToD2D(), brush.GetAddressOf())) || !brush)
            {
                return;
            }
            rt->DrawTextLayout(D2D1::Point2F(rect.x, rect.y), layout.Get(), brush.Get());
        }

        ID2D1SolidColorBrush* EnsureBrush(ID2D1RenderTarget* rt,
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>& slot, const ZufyUI::Color& color)
        {
            if (!slot)
            {
                if (FAILED(rt->CreateSolidColorBrush(color.ToD2D(), slot.GetAddressOf())))
                {
                    return nullptr;
                }
            }
            else
            {
                slot->SetColor(color.ToD2D());
            }
            return slot.Get();
        }

        Microsoft::WRL::ComPtr<ID2D1StrokeStyle> CreateDashStyle(ID2D1Factory* factory)
        {
            Microsoft::WRL::ComPtr<ID2D1StrokeStyle> dashStyle;
            if (factory)
            {
                const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
                    D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                    D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_DASH, 0.0f);
                factory->CreateStrokeStyle(&props, nullptr, 0, dashStyle.GetAddressOf());
            }
            return dashStyle;
        }
    }

    MermaidDiagramPalette AppThemeMermaidPalette()
    {
        const ZufyUI::Theme& theme = ZufyUI::ThemeManager::AppTheme();
        MermaidDiagramPalette palette;
        palette.surface = PackColor(theme.Get(ZufyUI::ThemeRole::Surface));
        palette.text = PackColor(theme.Get(ZufyUI::ThemeRole::Text));
        palette.accent = PackColor(theme.Get(ZufyUI::ThemeRole::Accent));
        palette.border = PackColor(theme.Get(ZufyUI::ThemeRole::Border));
        return palette;
    }

    static void DrawDataChart(ID2D1RenderTarget* rt, const MermaidFlowchart& chart,
        const MermaidLayout& layout, float x, float y, const ZufyUI::Color& textColor,
        const ZufyUI::Color& accent)
    {
        DrawTextInRect(rt, chart.title, MakeDiagramFont(16), textColor,
            ZufyUI::Rect(x, y, layout.width, 28));
        const auto font = MakeDiagramFont(14);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
        if (chart.kind == MermaidChartKind::Gantt)
        {
            if (!EnsureBrush(rt, brush, accent)) return;
            for (size_t i = 0; i < chart.nodes.size(); ++i)
            {
                const auto& task = chart.nodes[i];
                const auto& bar = layout.nodes[i];
                const std::chrono::year_month_day date{std::chrono::sys_days{
                    std::chrono::days{static_cast<int>(task.start)}}};
                std::wostringstream caption;
                caption << task.label << L"   " << unsigned(date.month()) << L"/"
                    << unsigned(date.day()) << L" · " << task.value << L" 天";
                DrawTextInRect(rt, caption.str(), font, textColor,
                    ZufyUI::Rect(x, y + bar.y - 24, layout.width, 23));
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x + bar.x, y + bar.y,
                    x + bar.x + std::max(1.0f, bar.width), y + bar.y + bar.height), 3, 3), brush.Get());
            }
            return;
        }

        constexpr uint32_t colors[] = {0xFF3685CF, 0xFF20A487, 0xFFE29A38,
            0xFF9368C7, 0xFFDC6172, 0xFF42B8CA};
        Microsoft::WRL::ComPtr<ID2D1Factory> factory;
        rt->GetFactory(factory.GetAddressOf());
        const float radius = std::min(90.0f, layout.width * 0.5f - 4);
        const auto center = D2D1::Point2F(x + layout.width / 2,
            y + layout.nodes.front().y - 12 - radius);
        double total = 0;
        for (const auto& item : chart.nodes) total += item.value;
        float angle = -1.57079633f;
        const auto point = [&](float a)
        {
            return D2D1::Point2F(center.x + radius * std::cos(a), center.y + radius * std::sin(a));
        };
        for (size_t i = 0; i < chart.nodes.size(); ++i)
        {
            const auto& item = chart.nodes[i];
            const float row = y + layout.nodes[i].y;
            const double fraction = item.value / total;
            const float end = angle + static_cast<float>(fraction * 6.283185307);
            if (!EnsureBrush(rt, brush, ColorFromArgb(colors[i % std::size(colors)]))) return;
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + 12, row + 13), 6, 6), brush.Get());
            std::wostringstream caption;
            caption << item.label << L"   " << item.value << L"  (" << std::round(fraction * 1000) / 10 << L"%)";
            DrawTextInRect(rt, caption.str(), font, textColor,
                ZufyUI::Rect(x + 22, row, layout.width - 24, 26));
            if (fraction == 1)
                rt->FillEllipse(D2D1::Ellipse(center, radius, radius), brush.Get());
            else if (fraction > 0)
            {
                Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
                Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                if (FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) return;
                sink->BeginFigure(center, D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(point(angle));
                sink->AddArc(D2D1::ArcSegment(point(end), D2D1::SizeF(radius, radius), 0,
                    D2D1_SWEEP_DIRECTION_CLOCKWISE, fraction > 0.5 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                if (SUCCEEDED(sink->Close())) rt->FillGeometry(path.Get(), brush.Get());
            }
            angle = end;
        }
    }

    void DrawMermaidFlowchartDiagram(ID2D1RenderTarget* renderTarget,
        const MermaidFlowchart& chart, const MermaidLayout& layout,
        float originX, float originY, const MermaidDiagramPalette& palette)
    {
        if (renderTarget == nullptr || layout.nodes.empty())
        {
            return;
        }
        ID2D1RenderTarget* rt = renderTarget;
        const ZufyUI::Color surface = ColorFromArgb(palette.surface);
        const ZufyUI::Color textColor = ColorFromArgb(palette.text);
        const ZufyUI::Color accent = ColorFromArgb(palette.accent);
        const ZufyUI::Color border = ColorFromArgb(palette.border);
        if (chart.kind == MermaidChartKind::Pie || chart.kind == MermaidChartKind::Gantt)
        {
            DrawDataChart(rt, chart, layout, originX, originY, textColor, accent);
            return;
        }
        const ZufyUI::Color nodeFill = ZufyUI::Color::Lerp(surface, accent, 0.10f);
        const ZufyUI::Color nodeBorder = ZufyUI::Color::Lerp(accent, border, 0.45f);
        const ZufyUI::Color edgeColor = ZufyUI::Color::Lerp(border, accent, 0.45f);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> lineBrush;
        Microsoft::WRL::ComPtr<ID2D1StrokeStyle> dashStyle;
        Microsoft::WRL::ComPtr<ID2D1Factory> factory;
        rt->GetFactory(factory.GetAddressOf());
        dashStyle = CreateDashStyle(factory.Get());

        // 子图分组框绘制在最底层：淡色圆角底 + 细边框 + 顶部居中标题。
        if (!layout.subgraphs.empty())
        {
            ID2D1SolidColorBrush* subFill = EnsureBrush(rt, fillBrush,
                ZufyUI::Color::Lerp(surface, accent, 0.045f));
            ID2D1SolidColorBrush* subBorder = EnsureBrush(rt, lineBrush,
                ZufyUI::Color::Lerp(border, accent, 0.32f));
            const ZufyUI::FontSpec titleFont = MakeDiagramFont(13.0f);
            for (const MermaidLayoutSubgraph& sub : layout.subgraphs)
            {
                const D2D1_ROUNDED_RECT box = D2D1::RoundedRect(
                    D2D1::RectF(originX + sub.x, originY + sub.y,
                        originX + sub.x + sub.width, originY + sub.y + sub.height),
                    10.0f, 10.0f);
                if (subFill)
                {
                    rt->FillRoundedRectangle(box, subFill);
                }
                if (subBorder)
                {
                    rt->DrawRoundedRectangle(box, subBorder, 1.4f);
                }
                if (!sub.title.empty())
                {
                    DrawTextInRect(rt, sub.title, titleFont, textColor,
                        ZufyUI::Rect(originX + sub.x + 8.0f, originY + sub.y + 4.0f,
                            std::max(1.0f, sub.width - 16.0f), 22.0f));
                }
            }
        }

        ID2D1SolidColorBrush* edgeBrush = EnsureBrush(rt, lineBrush, edgeColor);
        if (edgeBrush)
        {
            const std::size_t edgeCount = std::min(chart.edges.size(), layout.edges.size());
            for (std::size_t i = 0; i < edgeCount; ++i)
            {
                const MermaidEdge& edge = chart.edges[i];
                const MermaidLayoutEdge& geom = layout.edges[i];
                const float x1 = originX + geom.x1;
                const float y1 = originY + geom.y1;
                const float x2 = originX + geom.x2;
                const float y2 = originY + geom.y2;
                const float dx = x2 - x1;
                const float dy = y2 - y1;
                const float length = std::hypot(dx, dy);
                const float width = edge.style == MermaidEdgeStyle::THICK ? 2.6f : 1.6f;
                ID2D1StrokeStyle* stroke = edge.style == MermaidEdgeStyle::DASHED
                    ? dashStyle.Get() : nullptr;
                // 平滑曲线连线：使用布局计算的独立端口与贝塞尔控制点。
                D2D1_POINT_2F control1 = D2D1::Point2F(
                    originX + geom.control1X, originY + geom.control1Y);
                D2D1_POINT_2F control2 = D2D1::Point2F(
                    originX + geom.control2X, originY + geom.control2Y);
                bool drewPath = false;
                if (factory)
                {
                    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
                    if (SUCCEEDED(factory->CreatePathGeometry(path.GetAddressOf())) && path)
                    {
                        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                        if (SUCCEEDED(path->Open(sink.GetAddressOf())) && sink)
                        {
                            sink->BeginFigure(D2D1::Point2F(x1, y1),
                                D2D1_FIGURE_BEGIN_HOLLOW);
                            sink->AddBezier(D2D1::BezierSegment(control1, control2,
                                D2D1::Point2F(x2, y2)));
                            sink->EndFigure(D2D1_FIGURE_END_OPEN);
                            sink->Close();
                            rt->DrawGeometry(path.Get(), edgeBrush, width, stroke);
                            drewPath = true;
                        }
                    }
                }
                if (!drewPath)
                {
                    rt->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2),
                        edgeBrush, width, stroke);
                }
                if (edge.directed && length > 0.5f)
                {
                    const float tangentX = x2 - control2.x;
                    const float tangentY = y2 - control2.y;
                    const float tangentLength = std::hypot(tangentX, tangentY);
                    const float ux = tangentLength > 0.01f ? tangentX / tangentLength : dx / length;
                    const float uy = tangentLength > 0.01f ? tangentY / tangentLength : dy / length;
                    const float headLength = 10.0f;
                    const float headWidth = 5.0f;
                    const D2D1_POINT_2F tip = D2D1::Point2F(x2, y2);
                    const D2D1_POINT_2F left = D2D1::Point2F(
                        x2 - ux * headLength - uy * headWidth,
                        y2 - uy * headLength + ux * headWidth);
                    const D2D1_POINT_2F right = D2D1::Point2F(
                        x2 - ux * headLength + uy * headWidth,
                        y2 - uy * headLength - ux * headWidth);
                    rt->DrawLine(tip, left, edgeBrush, width + 0.8f);
                    rt->DrawLine(tip, right, edgeBrush, width + 0.8f);
                }
                if (!edge.label.empty())
                {
                    const ZufyUI::FontSpec labelFont = MakeDiagramFont(14.0f);
                    const float textWidth = MeasureTextWidth(edge.label, labelFont);
                    const float pillWidth = std::min(textWidth + 16.0f,
                        std::max(28.0f, layout.width));
                    const float pillHeight = 24.0f;
                    // 标签放在连线上方，避免遮住短连线与箭头。
                    const float px = originX + geom.labelX - pillWidth * 0.5f;
                    const float py = originY + geom.labelY - (chart.kind == MermaidChartKind::Flow
                        ? pillHeight + 5.0f : pillHeight * 0.5f);
                    ID2D1SolidColorBrush* pillBrush = EnsureBrush(rt, fillBrush, surface);
                    if (pillBrush)
                    {
                        const D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
                            D2D1::RectF(px, py, px + pillWidth, py + pillHeight), 5.0f, 5.0f);
                        rt->FillRoundedRectangle(pill, pillBrush);
                    }
                    DrawTextInRect(rt, edge.label, labelFont, textColor,
                        ZufyUI::Rect(px + 4.0f, py, std::max(1.0f, pillWidth - 8.0f), pillHeight));
                }
            }
        }

        const ZufyUI::FontSpec nodeFont = MakeDiagramFont(17.0f);
        const std::size_t nodeCount = std::min(chart.nodes.size(), layout.nodes.size());
        for (std::size_t i = 0; i < nodeCount; ++i)
        {
            const MermaidNode& node = chart.nodes[i];
            const MermaidLayoutNode& geom = layout.nodes[i];
            const float x = originX + geom.x;
            const float y = originY + geom.y;
            ID2D1SolidColorBrush* nodeFillBrush = EnsureBrush(rt, fillBrush, nodeFill);
            ID2D1SolidColorBrush* nodeBorderBrush = EnsureBrush(rt, lineBrush, nodeBorder);
            if (nodeFillBrush == nullptr || nodeBorderBrush == nullptr)
            {
                continue;
            }
            if (node.shape == MermaidNodeShape::DIAMOND)
            {
                Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
                if (factory && SUCCEEDED(factory->CreatePathGeometry(path.GetAddressOf())) && path)
                {
                    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                    if (SUCCEEDED(path->Open(sink.GetAddressOf())) && sink)
                    {
                        sink->BeginFigure(D2D1::Point2F(x + geom.width * 0.5f, y),
                            D2D1_FIGURE_BEGIN_FILLED);
                        sink->AddLine(D2D1::Point2F(x + geom.width, y + geom.height * 0.5f));
                        sink->AddLine(D2D1::Point2F(x + geom.width * 0.5f, y + geom.height));
                        sink->AddLine(D2D1::Point2F(x, y + geom.height * 0.5f));
                        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                        sink->Close();
                        rt->FillGeometry(path.Get(), nodeFillBrush);
                        rt->DrawGeometry(path.Get(), nodeBorderBrush, 1.5f);
                    }
                }
            }
            else if (node.shape == MermaidNodeShape::CIRCLE)
            {
                const D2D1_ELLIPSE ellipse = D2D1::Ellipse(
                    D2D1::Point2F(x + geom.width * 0.5f, y + geom.height * 0.5f),
                    geom.width * 0.5f, geom.height * 0.5f);
                rt->FillEllipse(ellipse, nodeFillBrush);
                rt->DrawEllipse(ellipse, nodeBorderBrush, 1.5f);
            }
            else
            {
                const float radius = node.shape == MermaidNodeShape::STADIUM
                    ? geom.height * 0.5f : 7.0f;
                const D2D1_ROUNDED_RECT box = D2D1::RoundedRect(
                    D2D1::RectF(x, y, x + geom.width, y + geom.height), radius, radius);
                rt->FillRoundedRectangle(box, nodeFillBrush);
                rt->DrawRoundedRectangle(box, nodeBorderBrush, 1.5f);
            }
            DrawTextInRect(rt, node.label, nodeFont, textColor,
                ZufyUI::Rect(x + 8.0f, y + 4.0f, std::max(1.0f, geom.width - 16.0f),
                    std::max(1.0f, geom.height - 8.0f)));
        }
    }

    void DrawMermaidSequenceDiagram(ID2D1RenderTarget* renderTarget,
        const MermaidSequence& sequence, const MermaidSequenceLayout& layout,
        float originX, float originY, const MermaidDiagramPalette& palette)
    {
        if (renderTarget == nullptr || layout.centerX.empty())
        {
            return;
        }
        ID2D1RenderTarget* rt = renderTarget;
        const ZufyUI::Color surface = ColorFromArgb(palette.surface);
        const ZufyUI::Color textColor = ColorFromArgb(palette.text);
        const ZufyUI::Color accent = ColorFromArgb(palette.accent);
        const ZufyUI::Color border = ColorFromArgb(palette.border);
        const ZufyUI::Color boxFill = ZufyUI::Color::Lerp(surface, accent, 0.10f);
        const ZufyUI::Color boxBorder = ZufyUI::Color::Lerp(accent, border, 0.45f);
        const ZufyUI::Color lineColor = ZufyUI::Color::Lerp(border, accent, 0.40f);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> lineBrush;
        Microsoft::WRL::ComPtr<ID2D1StrokeStyle> dashStyle;
        Microsoft::WRL::ComPtr<ID2D1Factory> factory;
        rt->GetFactory(factory.GetAddressOf());
        dashStyle = CreateDashStyle(factory.Get());

        const float boxHeight = layout.boxHeight;
        const float labelFontSize = layout.fontSize > 0.0f ? layout.fontSize : 16.0f;
        const ZufyUI::FontSpec labelFont = MakeDiagramFont(labelFontSize);
        const float labelHeight = std::max(18.0f, labelFontSize * 1.45f);
        ID2D1SolidColorBrush* lifelineBrush = EnsureBrush(rt, lineBrush, lineColor);
        if (lifelineBrush)
        {
            const std::size_t participants = std::min(layout.centerX.size(),
                sequence.participants.size());
            for (std::size_t i = 0; i < participants; ++i)
            {
                const float cx = originX + layout.centerX[i];
                rt->DrawLine(D2D1::Point2F(cx, originY + boxHeight),
                    D2D1::Point2F(cx, originY + layout.bottomBoxY),
                    lifelineBrush, 1.2f);
            }
        }

        // 消息箭头与标签
        const std::size_t messageCount = std::min(sequence.messages.size(),
            layout.messageY.size());
        for (std::size_t i = 0; i < messageCount; ++i)
        {
            const MermaidMessage& message = sequence.messages[i];
            if (message.from < 0 || message.from >= static_cast<int>(layout.centerX.size())
                || message.to < 0 || message.to >= static_cast<int>(layout.centerX.size()))
            {
                continue;
            }
            const float y = originY + layout.messageY[i];
            const float x1 = originX + layout.centerX[static_cast<std::size_t>(message.from)];
            const float x2 = originX + layout.centerX[static_cast<std::size_t>(message.to)];
            ID2D1SolidColorBrush* arrowBrush = EnsureBrush(rt, lineBrush, boxBorder);
            if (arrowBrush == nullptr)
            {
                continue;
            }
            ID2D1StrokeStyle* stroke = message.style == MermaidMessageStyle::DASHED
                ? dashStyle.Get() : nullptr;
            if (message.from == message.to)
            {
                const float loopWidth = 22.0f;
                const float top = y - 7.0f;
                const float bottom = y + 9.0f;
                rt->DrawLine(D2D1::Point2F(x1, top), D2D1::Point2F(x1 + loopWidth, top),
                    arrowBrush, 1.4f, stroke);
                rt->DrawLine(D2D1::Point2F(x1 + loopWidth, top),
                    D2D1::Point2F(x1 + loopWidth, bottom), arrowBrush, 1.4f, stroke);
                rt->DrawLine(D2D1::Point2F(x1 + loopWidth, bottom),
                    D2D1::Point2F(x1, bottom), arrowBrush, 1.4f, stroke);
                if (message.arrow)
                {
                    rt->DrawLine(D2D1::Point2F(x1, bottom),
                        D2D1::Point2F(x1 + 6.0f, bottom - 3.5f), arrowBrush, 1.8f);
                    rt->DrawLine(D2D1::Point2F(x1, bottom),
                        D2D1::Point2F(x1 + 6.0f, bottom + 3.5f), arrowBrush, 1.8f);
                }
                if (!message.label.empty())
                {
                    const float labelWidth = MeasureTextWidth(message.label, labelFont);
                    const ZufyUI::Rect labelRect(x1 + loopWidth + 8.0f, y - labelHeight * 0.6f,
                        labelWidth + 8.0f, labelHeight);
                    if (ID2D1SolidColorBrush* bg = EnsureBrush(rt, fillBrush, surface))
                    {
                        rt->FillRoundedRectangle(D2D1::RoundedRect(
                            D2D1::RectF(labelRect.x, labelRect.y,
                                labelRect.x + labelRect.width, labelRect.y + labelRect.height),
                            4.0f, 4.0f), bg);
                    }
                    DrawTextInRect(rt, message.label, labelFont, textColor, labelRect);
                }
            }
            else
            {
                const float dx = x2 - x1;
                const float length = std::hypot(dx, 0.0f);
                rt->DrawLine(D2D1::Point2F(x1, y), D2D1::Point2F(x2, y),
                    arrowBrush, 1.4f, stroke);
                if (message.arrow && length > 0.5f)
                {
                    const float direction = dx >= 0.0f ? 1.0f : -1.0f;
                    rt->DrawLine(D2D1::Point2F(x2, y),
                        D2D1::Point2F(x2 - direction * 8.0f, y - 4.0f), arrowBrush, 1.8f);
                    rt->DrawLine(D2D1::Point2F(x2, y),
                        D2D1::Point2F(x2 - direction * 8.0f, y + 4.0f), arrowBrush, 1.8f);
                }
                if (!message.label.empty())
                {
                    const float midX = (x1 + x2) * 0.5f;
                    const float labelWidth = MeasureTextWidth(message.label, labelFont);
                    const ZufyUI::Rect labelRect(midX - labelWidth * 0.5f - 4.0f,
                        y - labelHeight - 4.0f, labelWidth + 8.0f, labelHeight);
                    if (ID2D1SolidColorBrush* bg = EnsureBrush(rt, fillBrush, surface))
                    {
                        rt->FillRoundedRectangle(D2D1::RoundedRect(
                            D2D1::RectF(labelRect.x, labelRect.y,
                                labelRect.x + labelRect.width, labelRect.y + labelRect.height),
                            4.0f, 4.0f), bg);
                    }
                    DrawTextInRect(rt, message.label, labelFont, textColor, labelRect);
                }
            }
        }

        // 参与者框（顶部与底部）
        const std::size_t participants = std::min(layout.centerX.size(),
            sequence.participants.size());
        for (std::size_t i = 0; i < participants; ++i)
        {
            const float cx = originX + layout.centerX[i];
            const float boxWidth = layout.boxWidth[i];
            ID2D1SolidColorBrush* fill = EnsureBrush(rt, fillBrush, boxFill);
            ID2D1SolidColorBrush* outline = EnsureBrush(rt, lineBrush, boxBorder);
            if (fill == nullptr || outline == nullptr)
            {
                continue;
            }
            const float left = cx - boxWidth * 0.5f;
            const D2D1_ROUNDED_RECT topBox = D2D1::RoundedRect(
                D2D1::RectF(left, originY, left + boxWidth, originY + boxHeight), 7.0f, 7.0f);
            rt->FillRoundedRectangle(topBox, fill);
            rt->DrawRoundedRectangle(topBox, outline, 1.3f);
            const D2D1_ROUNDED_RECT bottomBox = D2D1::RoundedRect(
                D2D1::RectF(left, originY + layout.bottomBoxY, left + boxWidth,
                    originY + layout.bottomBoxY + boxHeight), 7.0f, 7.0f);
            rt->FillRoundedRectangle(bottomBox, fill);
            rt->DrawRoundedRectangle(bottomBox, outline, 1.3f);
            const std::wstring& label = sequence.participants[i].label;
            DrawTextInRect(rt, label, labelFont, textColor,
                ZufyUI::Rect(left + 6.0f, originY, boxWidth - 12.0f, boxHeight));
            DrawTextInRect(rt, label, labelFont, textColor,
                ZufyUI::Rect(left + 6.0f, originY + layout.bottomBoxY,
                    boxWidth - 12.0f, boxHeight));
        }
    }
}
