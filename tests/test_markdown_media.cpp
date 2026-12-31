#include "test_support.hpp"
#include "core/PreviewImageLoader.h"
#include <atomic>
#include <semaphore>

TEST_CASE("Image cache evicts least recently used entries by byte and item limits", "[image]")
{
    easypad::ImageCache<int> cache(10, 3);
    cache.Put(L"a", 1, 4);
    cache.Put(L"b", 2, 4);
    CHECK(cache.Find(L"a") == 1);
    cache.Put(L"c", 3, 5);
    CHECK(cache.Find(L"b") == 0);
    CHECK(cache.Find(L"a") == 1);
    cache.Put(L"c", 4, 1);
    cache.Put(L"d", 5, 1);
    cache.Put(L"e", 6, 1);
    CHECK(cache.Find(L"a") == 0);
    CHECK(cache.Find(L"c") == 4);
    cache.Put(L"huge", 7, 11);
    CHECK(cache.Find(L"huge") == 0);
    CHECK(cache.Find(L"e") == 6);
}

TEST_CASE("Preview image pipeline limits concurrency, deduplicates and reuses bytes", "[image]")
{
    using Loader = easypad::PreviewImageLoader<int>;
    using namespace std::chrono_literals;
    std::counting_semaphore<16> started(0), gate(0), ready(0);
    std::atomic<int> calls{0};
    Loader loader([&](const std::wstring&, std::stop_token stop)
    {
        ++calls;
        started.release();
        while (!gate.try_acquire_for(10ms) && !stop.stop_requested()) {}
        return Loader::Bytes{42};
    }, [](const auto& bytes) { return bytes.front(); }, [&] { ready.release(); });
    for (int i = 0; i < 8; ++i) REQUIRE(loader.Request(std::to_wstring(i)));
    for (int i = 0; i < 4; ++i) REQUIRE(started.try_acquire_for(3s));
    CHECK(calls.load() == 4);
    CHECK_FALSE(loader.Request(L"0"));
    loader.ClearPending();
    gate.release(4);
    Loader::Result result;
    for (int i = 0; i < 4; ++i)
    {
        REQUIRE(ready.try_acquire_for(3s));
        REQUIRE(loader.Take(result));
        CHECK(result.image == 42);
    }
    REQUIRE(loader.Request(L"0"));
    REQUIRE(ready.try_acquire_for(3s));
    REQUIRE(loader.Take(result));
    CHECK(calls.load() == 4);
    CHECK(result.url == L"0");
}

TEST_CASE("Image failure notifies the preview and manual retry clears backoff", "[image]")
{
    using namespace std::chrono_literals;
    using Loader = easypad::PreviewImageLoader<int>;
    std::binary_semaphore ready(0);
    std::atomic<int> calls{0};
    Loader loader([&](const std::wstring&, std::stop_token) {
        return ++calls == 1 ? Loader::Bytes{} : Loader::Bytes{7};
    }, [](const auto& bytes) { return bytes.front(); }, [&] { ready.release(); });
    REQUIRE(loader.Request(L"image"));
    REQUIRE(ready.try_acquire_for(3s));
    Loader::Result result;
    REQUIRE(loader.Take(result));
    CHECK_FALSE(result.image);
    CHECK(loader.Failed(L"image"));
    CHECK_FALSE(loader.Request(L"image"));
    loader.RetryFailures();
    REQUIRE(loader.Request(L"image"));
    REQUIRE(ready.try_acquire_for(3s));
    REQUIRE(loader.Take(result));
    CHECK(result.image == 7);
    CHECK_FALSE(loader.Failed(L"image"));
}

TEST_CASE("数学公式：LaTeX 转 Unicode 与 Markdown 预览渲染", "[markdown][math]")
{
    using namespace easypad;

    CHECK(renderLatexFormula("E = mc^2") == L"E = mc\u00B2");
    CHECK(renderLatexFormula("x_1 + x_2") == L"x\u2081 + x\u2082");
    CHECK(renderLatexFormula("\\frac{a+b}{c}") == L"(a+b)/c");
    CHECK(renderLatexFormula("\\frac{1}{2}") == L"1/2");
    CHECK(renderLatexFormula("\\sqrt{x^2 + y^2}") == L"\u221A(x\u00B2 + y\u00B2)");
    CHECK(renderLatexFormula("\\alpha + \\beta \\leq \\gamma") == L"\u03B1 + \u03B2 \u2264 \u03B3");

    const std::string markdown =
        "公式 $E = mc^2$ 结束\n\n$$\n\\frac{a+b}{c}\n$$\n";
    const PreviewDocument enabled = buildMarkdownPreview(markdown);
    bool inlineMath = false;
    bool displayMath = false;
    for (const PreviewLine& line : enabled.lines)
    {
        if (line.style == PreviewLineStyle::MATH_DISPLAY)
        {
            for (const PreviewRun& run : line.runs)
            {
                if (run.style.math && run.text.find(L"(a+b)/c") != std::wstring::npos)
                {
                    displayMath = true;
                }
            }
        }
        for (const PreviewRun& run : line.runs)
        {
            if (run.style.math && run.text.find(L"E = mc\u00B2") != std::wstring::npos)
            {
                inlineMath = true;
            }
        }
    }
    CHECK(inlineMath);
    CHECK(displayMath);
}

TEST_CASE("图片：解析图片块信息", "[markdown][image]")
{
    using namespace easypad;

    const std::string markdown = "![替代文本](images/demo.png \"示例标题\")\n";
    const PreviewDocument enabled = buildMarkdownPreview(markdown);
    REQUIRE(enabled.images.size() == 1);
    CHECK(enabled.images[0].source == "images/demo.png");
    CHECK(enabled.images[0].title == "示例标题");
    CHECK(enabled.images[0].alt == L"替代文本");
    REQUIRE(enabled.images[0].line >= 0);
    REQUIRE(enabled.images[0].line < static_cast<int>(enabled.lines.size()));
    CHECK(enabled.lines[static_cast<std::size_t>(enabled.images[0].line)].style
        == PreviewLineStyle::IMAGE);
}

TEST_CASE("Image source ranges preserve surrounding text and reference definitions", "[markdown][image]")
{
    using namespace easypad;
    const std::string prefix = "# 标题\n\n";
    const std::string first = "![图](a(b).png \"标题\")";
    const std::string second = "![][id]";
    const std::string source = prefix + "左" + first + second + "右\n\n[id]: demo.png\n";
    for (const auto& preview : {buildMarkdownPreview(source),
             buildMarkdownPreviewChunk(source, prefix.size(), source.size()).document})
    {
        REQUIRE(preview.images.size() == 2);
        const auto& a = preview.lines.at(preview.images[0].line);
        const auto& b = preview.lines.at(preview.images[1].line);
        REQUIRE(a.sourceStart == source.find(first));
        CHECK(a.sourceEnd == a.sourceStart + first.size());
        REQUIRE(b.sourceStart == source.find(second));
        CHECK(b.sourceEnd == b.sourceStart + second.size());
        auto edited = source;
        edited.erase(b.sourceStart, b.sourceEnd - b.sourceStart);
        CHECK(edited == prefix + "左" + first + "右\n\n[id]: demo.png\n");
    }
}

TEST_CASE("Mermaid：流程图解析、布局与预览渲染", "[markdown][mermaid]")
{
    using namespace easypad;

    const std::string source =
        "flowchart TD\n"
        "  A[开始] --> B{是否通过}\n"
        "  B -->|是| C([结束])\n"
        "  B -. 否 .-> D((重试))\n";
    MermaidFlowchart chart;
    REQUIRE(parseMermaidFlowchart(source, chart));
    CHECK(chart.direction == MermaidDirection::TD);
    REQUIRE(chart.nodes.size() == 4);
    CHECK(chart.nodes[0].id == "A");
    CHECK(chart.nodes[0].label == L"开始");
    CHECK(chart.nodes[0].shape == MermaidNodeShape::RECT);
    CHECK(chart.nodes[1].shape == MermaidNodeShape::DIAMOND);
    CHECK(chart.nodes[2].shape == MermaidNodeShape::STADIUM);
    CHECK(chart.nodes[3].shape == MermaidNodeShape::CIRCLE);
    REQUIRE(chart.edges.size() == 3);
    CHECK(chart.edges[1].label == L"是");
    CHECK(chart.edges[1].directed);
    CHECK(chart.edges[2].style == MermaidEdgeStyle::DASHED);
    CHECK(chart.edges[2].label == L"否");

    const MermaidLayout layout = layoutMermaidFlowchart(chart, 480.0f, 13.0f);
    REQUIRE(layout.nodes.size() == 4);
    CHECK(layout.width > 0.0f);
    CHECK(layout.height > 0.0f);
    CHECK(layout.nodes[0].y < layout.nodes[1].y);

    MermaidFlowchart lrChart;
    REQUIRE(parseMermaidFlowchart("graph LR\nA --> B --> C\n", lrChart));
    CHECK(lrChart.direction == MermaidDirection::LR);
    const MermaidLayout lrLayout = layoutMermaidFlowchart(lrChart, 480.0f, 13.0f);
    REQUIRE(lrLayout.nodes.size() == 3);
    CHECK(lrLayout.nodes[0].x < lrLayout.nodes[1].x);
    CHECK(lrLayout.nodes[1].x < lrLayout.nodes[2].x);

    MermaidFlowchart invalid;
    CHECK_FALSE(parseMermaidFlowchart("这不是流程图", invalid));

    const std::string markdown =
        "```mermaid\n" + source + "```\n";
    const PreviewDocument enabled = buildMarkdownPreview(markdown);
    REQUIRE(enabled.mermaid.size() == 1);
    CHECK(enabled.mermaid[0].source.find("flowchart TD") != std::string::npos);
    REQUIRE(enabled.mermaid[0].line >= 0);
    CHECK(enabled.lines[static_cast<std::size_t>(enabled.mermaid[0].line)].style
        == PreviewLineStyle::MERMAID);
}

TEST_CASE("Mermaid 子图：解析分组框、布局包围盒与校验器注释/front-matter", "[markdown][mermaid]")
{
    using namespace easypad;

    const std::string source =
        "flowchart TD\n"
        "  Start([开始]) --> A[初始化]\n"
        "  subgraph Core [核心处理]\n"
        "    direction TB\n"
        "    A --> B[执行]\n"
        "    B --> C[汇总]\n"
        "  end\n"
        "  C --> End([结束])\n";
    MermaidFlowchart chart;
    REQUIRE(parseMermaidFlowchart(source, chart));
    REQUIRE(chart.subgraphs.size() == 1);
    CHECK(chart.subgraphs[0].id == "Core");
    CHECK(chart.subgraphs[0].title == L"核心处理");
    REQUIRE(chart.subgraphs[0].nodes.size() == 3);

    const MermaidLayout layout = layoutMermaidFlowchart(chart, 520.0f, 14.0f);
    REQUIRE(layout.subgraphs.size() == 1);
    const MermaidLayoutSubgraph& sub = layout.subgraphs[0];
    CHECK(sub.title == L"核心处理");
    CHECK(sub.x >= 0.0f);
    CHECK(sub.y >= 0.0f);
    CHECK(sub.width > 0.0f);
    CHECK(sub.height > 0.0f);
    CHECK(sub.x + sub.width <= layout.width + 0.01f);
    CHECK(sub.y + sub.height <= layout.height + 0.01f);
    for (const int nodeIndex : chart.subgraphs[0].nodes)
    {
        const MermaidLayoutNode& node = layout.nodes[static_cast<std::size_t>(nodeIndex)];
        CHECK(node.x >= sub.x);
        CHECK(node.y >= sub.y);
        CHECK(node.x + node.width <= sub.x + sub.width + 0.01f);
        CHECK(node.y + node.height <= sub.y + sub.height + 0.01f);
    }

    // 回归：子图归一化平移后，节点、连线端点、控制点与标签必须处于同一坐标系。
    {
        const std::string shiftedSource =
            "flowchart TD\n"
            "  Start([开始]) --> A[执行]\n"
            "  subgraph Core [核心处理]\n"
            "    direction TB\n"
            "    A --> B[校验]\n"
            "    B --> C[汇总]\n"
            "  end\n"
            "  C --> End([结束])\n";
        MermaidFlowchart shifted;
        REQUIRE(parseMermaidFlowchart(shiftedSource, shifted));
        const float fontSize = 16.0f;
        const MermaidLayout shiftedLayout = layoutMermaidFlowchart(shifted, 520.0f, fontSize);
        REQUIRE(shiftedLayout.subgraphs.size() == 1);
        const MermaidLayoutSubgraph& box = shiftedLayout.subgraphs[0];
        for (const int nodeIndex : shifted.subgraphs[0].nodes)
        {
            const MermaidLayoutNode& node = shiftedLayout.nodes[static_cast<std::size_t>(nodeIndex)];
            // 成员节点应让开分组框顶部的标题区，并保留左右内边距
            CHECK(node.y >= box.y + fontSize * 1.4f);
            CHECK(node.x >= box.x + 8.0f);
            CHECK(node.x + node.width <= box.x + box.width - 8.0f + 0.01f);
        }
        const auto onNodeBoundary = [](MermaidNodeShape shape, const MermaidLayoutNode& node,
            float px, float py)
        {
            const float cx = node.x + node.width * 0.5f;
            const float cy = node.y + node.height * 0.5f;
            const float hw = std::max(0.01f, node.width * 0.5f);
            const float hh = std::max(0.01f, node.height * 0.5f);
            const float dx = std::abs(px - cx);
            const float dy = std::abs(py - cy);
            if (dx > hw + 0.75f || dy > hh + 0.75f)
            {
                return false;
            }
            if (shape == MermaidNodeShape::DIAMOND)
            {
                return std::abs(dx / hw + dy / hh - 1.0f) < 0.03f;
            }
            if (shape == MermaidNodeShape::CIRCLE)
            {
                return std::abs((dx / hw) * (dx / hw) + (dy / hh) * (dy / hh) - 1.0f) < 0.05f;
            }
            return std::min(hw - dx, hh - dy) <= 0.75f;
        };
        REQUIRE(shiftedLayout.edges.size() == shifted.edges.size());
        for (std::size_t i = 0; i < shifted.edges.size(); ++i)
        {
            const MermaidEdge& edge = shifted.edges[i];
            const MermaidLayoutEdge& geom = shiftedLayout.edges[i];
            const MermaidLayoutNode& sourceNode = shiftedLayout.nodes[static_cast<std::size_t>(edge.from)];
            const MermaidLayoutNode& targetNode = shiftedLayout.nodes[static_cast<std::size_t>(edge.to)];
            CHECK(onNodeBoundary(shifted.nodes[static_cast<std::size_t>(edge.from)].shape,
                sourceNode, geom.x1, geom.y1));
            CHECK(onNodeBoundary(shifted.nodes[static_cast<std::size_t>(edge.to)].shape,
                targetNode, geom.x2, geom.y2));
            // 标签锚点应与控制点形成的贝塞尔曲线中点一致（控制点未被平移时会错位）
            const float midX = (geom.x1 + 3.0f * geom.control1X + 3.0f * geom.control2X
                + geom.x2) * 0.125f;
            const float midY = (geom.y1 + 3.0f * geom.control1Y + 3.0f * geom.control2Y
                + geom.y2) * 0.125f;
            CHECK(geom.labelX == Approx(midX).margin(0.05f));
            CHECK(geom.labelY == Approx(midY).margin(0.05f));
        }
    }

    const MermaidValidationResult commentQuote = validateMermaidSource(
        "flowchart TD\n    %% 注释包含 \" 引号\n    A --> B\n");
    CHECK(commentQuote.valid);
    const MermaidValidationResult commentBrackets = validateMermaidSource(
        "flowchart TD\n    %% 注释 ( [ {\n    A[开始] --> B{判断}\n");
    CHECK(commentBrackets.valid);
    const MermaidValidationResult frontMatter = validateMermaidSource(
        "---\nconfig:\n  theme: dark\n---\nflowchart TD\n    A --> B\n");
    CHECK(frontMatter.valid);
    const MermaidValidationResult realBroken = validateMermaidSource(
        "flowchart TD\n    A[\"未闭合] --> B\n");
    CHECK_FALSE(realBroken.valid);
    CHECK(realBroken.message.find(L"引号未闭合") != std::wstring::npos);
}

TEST_CASE("Mermaid 流程图：含重试回边时分层不塌陷", "[markdown][mermaid][layout]")
{
    using namespace easypad;

    const std::string source =
        "flowchart TD\n"
        "  Start([开始]) --> A[读取原始数据]\n"
        "  A --> B{数据是否有效}\n"
        "  B -->|是| C[执行处理]\n"
        "  B -->|否| D[记录错误日志]\n"
        "  D --> E{是否重试}\n"
        "  E -->|是| A\n"
        "  E -->|否| F[结束]\n"
        "  C --> F\n";
    MermaidFlowchart chart;
    REQUIRE(parseMermaidFlowchart(source, chart));
    const MermaidLayout layout = layoutMermaidFlowchart(chart, 640.0f, 16.0f);
    REQUIRE(layout.nodes.size() == chart.nodes.size());

    const auto centerY = [&](const char* id)
    {
        for (std::size_t i = 0; i < chart.nodes.size(); ++i)
        {
            if (chart.nodes[i].id == id)
            {
                return layout.nodes[i].y + layout.nodes[i].height * 0.5f;
            }
        }
        return -1.0f;
    };
    // 主链路应逐层向下排列；回边 E --> A 不应把各层压平到同一行。
    CHECK(centerY("Start") < centerY("A"));
    CHECK(centerY("A") < centerY("B"));
    CHECK(centerY("B") < centerY("C"));
    CHECK(centerY("B") < centerY("D"));
    CHECK(centerY("D") < centerY("E"));
    CHECK(centerY("E") < centerY("F"));
    CHECK(centerY("C") < centerY("F"));
    // 回边仍需真实连回目标节点：端点应落在来源与目标节点边界上。
    REQUIRE(layout.edges.size() == chart.edges.size());
    for (std::size_t i = 0; i < chart.edges.size(); ++i)
    {
        const MermaidEdge& edge = chart.edges[i];
        const MermaidLayoutEdge& geom = layout.edges[i];
        const MermaidLayoutNode& from = layout.nodes[static_cast<std::size_t>(edge.from)];
        const MermaidLayoutNode& to = layout.nodes[static_cast<std::size_t>(edge.to)];
        const bool fromInside = geom.x1 >= from.x - 0.75f && geom.x1 <= from.x + from.width + 0.75f
            && geom.y1 >= from.y - 0.75f && geom.y1 <= from.y + from.height + 0.75f;
        const bool toInside = geom.x2 >= to.x - 0.75f && geom.x2 <= to.x + to.width + 0.75f
            && geom.y2 >= to.y - 0.75f && geom.y2 <= to.y + to.height + 0.75f;
        CHECK(fromInside);
        CHECK(toInside);
    }
}

TEST_CASE("数学公式：预览保留原始 LaTeX 供排版引擎使用", "[markdown][math]")
{
    using namespace easypad;

    const std::string markdown = "质能方程 $E = mc^2$，块级：\n\n$$\n\\int_{-\\infty}^{\\infty} e^{-x^2} dx = \\sqrt{\\pi}\n$$\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    bool inlineRaw = false;
    bool displayRaw = false;
    for (const PreviewLine& line : document.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            if (run.style.math && run.mathSource.find(L"E = mc^2") != std::wstring::npos)
            {
                inlineRaw = true;
            }
            if (run.style.math
                && run.mathSource.find(L"\\int_{-\\infty}^{\\infty}") != std::wstring::npos)
            {
                displayRaw = true;
            }
        }
    }
    CHECK(inlineRaw);
    CHECK(displayRaw);

    std::wstring symbol;
    bool italic = false;
    bool bigOperator = false;
    bool limitsAbove = false;
    CHECK(lookupLatexMathSymbol(L"alpha", symbol, italic, bigOperator, limitsAbove));
    CHECK(symbol == L"\u03B1");
    CHECK(italic);
    CHECK(lookupLatexMathSymbol(L"int", symbol, italic, bigOperator, limitsAbove));
    CHECK(symbol == L"\u222B");
    CHECK(bigOperator);
    CHECK_FALSE(limitsAbove);
    CHECK(lookupLatexMathSymbol(L"sum", symbol, italic, bigOperator, limitsAbove));
    CHECK(bigOperator);
    CHECK(limitsAbove);
}

TEST_CASE("Mermaid 时序图：参与者、消息解析与布局", "[markdown][mermaid]")
{
    using namespace easypad;

    const std::string source =
        "sequenceDiagram\n"
        "    participant U as 用户\n"
        "    participant E as 编辑器\n"
        "    participant F as 本地文件\n"
        "    U->>E: 按下 Ctrl+S\n"
        "    E->>F: 写入 .md 文件\n"
        "    F-->>E: 保存成功\n"
        "    E-->>U: 标题栏去掉未保存标记\n";
    MermaidSequence sequence;
    REQUIRE(parseMermaidSequence(source, sequence));
    REQUIRE(sequence.participants.size() == 3);
    CHECK(sequence.participants[0].label == L"用户");
    CHECK(sequence.participants[1].label == L"编辑器");
    CHECK(sequence.participants[2].label == L"本地文件");
    REQUIRE(sequence.messages.size() == 4);
    CHECK(sequence.messages[0].from == 0);
    CHECK(sequence.messages[0].to == 1);
    CHECK(sequence.messages[0].label == L"按下 Ctrl+S");
    CHECK(sequence.messages[0].style == MermaidMessageStyle::SOLID);
    CHECK(sequence.messages[2].style == MermaidMessageStyle::DASHED);
    CHECK(sequence.messages[3].from == 1);
    CHECK(sequence.messages[3].to == 0);

    const MermaidSequenceLayout layout = layoutMermaidSequence(sequence, 560.0f, 13.0f);
    REQUIRE(layout.centerX.size() == 3);
    REQUIRE(layout.messageY.size() == 4);
    CHECK(layout.width > 0.0f);
    CHECK(layout.height > layout.bottomBoxY);
    CHECK(layout.bottomBoxY > layout.messageY.back());
    CHECK(layout.centerX[0] < layout.centerX[1]);
    CHECK(layout.centerX[1] < layout.centerX[2]);
    CHECK(layout.messageY[0] < layout.messageY[1]);
    CHECK(layout.messageY[1] < layout.messageY[2]);

    MermaidSequence invalid;
    CHECK_FALSE(parseMermaidSequence("flowchart TD\nA --> B\n", invalid));

    const std::string markdown = "```mermaid\n" + source + "```\n";
    const PreviewDocument preview = buildMarkdownPreview(markdown);
    REQUIRE(preview.mermaid.size() == 1);
    CHECK(preview.mermaid[0].source.find("sequenceDiagram") != std::string::npos);
    REQUIRE(preview.mermaid[0].line >= 0);
    CHECK(preview.lines[static_cast<std::size_t>(preview.mermaid[0].line)].style
        == PreviewLineStyle::MERMAID);
}

TEST_CASE("Mermaid 流程图：inline 标签连线完整与菱形端点", "[markdown][mermaid]")
{
    using namespace easypad;

    const std::string source =
        "graph LR\n"
        "  A[开始] --> B{有未保存修改?}\n"
        "  B -- 是 --> C[弹出确认]\n"
        "  B -- 否 --> D[直接关闭]\n"
        "  C --> E[保存并退出]\n"
        "  C --> F[放弃修改]\n";
    MermaidFlowchart chart;
    REQUIRE(parseMermaidFlowchart(source, chart));
    REQUIRE(chart.nodes.size() == 6);
    REQUIRE(chart.edges.size() == 5);
    CHECK(chart.nodes[1].shape == MermaidNodeShape::DIAMOND);
    CHECK(chart.edges[1].from == 1);
    CHECK(chart.edges[1].to == 2);
    CHECK(chart.edges[1].label == L"是");
    CHECK(chart.edges[2].to == 3);
    CHECK(chart.edges[2].label == L"否");
    CHECK(chart.edges[4].from == 2);
    CHECK(chart.edges[4].to == 5);

    const MermaidLayout layout = layoutMermaidFlowchart(chart, 900.0f, 13.0f);
    REQUIRE(layout.nodes.size() == 6);
    REQUIRE(layout.edges.size() == 5);
    // 菱形节点到子节点的连线端点应位于菱形边界上，而不是外接矩形角上。
    const MermaidLayoutNode& diamond = layout.nodes[1];
    const MermaidLayoutEdge& labeled = layout.edges[1];
    const float cx = diamond.x + diamond.width * 0.5f;
    const float cy = diamond.y + diamond.height * 0.5f;
    const float diamondDistance = std::abs(labeled.x1 - cx) / (diamond.width * 0.5f)
        + std::abs(labeled.y1 - cy) / (diamond.height * 0.5f);
    CHECK(std::abs(diamondDistance - 1.0f) < 0.05f);
    CHECK(std::hypot(labeled.x2 - labeled.x1, labeled.y2 - labeled.y1) > 30.0f);
    // 检查所有连线端点均不重合且长度有效。
    for (const MermaidLayoutEdge& edge : layout.edges)
    {
        CHECK(std::hypot(edge.x2 - edge.x1, edge.y2 - edge.y1) > 10.0f);
    }
}

TEST_CASE("Mermaid 流程图：分叉汇合连线不交叉且不穿过节点", "[markdown][mermaid][layout]")
{
    using namespace easypad;

    const std::string source =
        "flowchart TD\n"
        "  A[Base 新建 K3s] --> C[集群能力检查]\n"
        "  B[现场已有 K3s] --> C\n"
        "  C --> D[预置引导镜像和站点证书]\n"
        "  D --> E[启动 Harbor 及其依赖]\n"
        "  E --> F[导入平台镜像并验证节点拉取]\n"
        "  F --> G[Keycloak 与数据库]\n"
        "  F --> H[Prometheus]\n"
        "  F --> I[Rancher 与 kkrepo]\n"
        "  H --> K[Perses 与看板]\n"
        "  G --> J[Manager 与 Dashboard]\n"
        "  G --> L[配置已确认的 SSO 客户端]\n"
        "  J --> L\n"
        "  K --> L\n"
        "  I --> L\n"
        "  L --> M[离线业务验收]\n";
    MermaidFlowchart chart;
    REQUIRE(parseMermaidFlowchart(source, chart));
    const MermaidLayout layout = layoutMermaidFlowchart(chart, 720.0f, 16.0f);
    REQUIRE(layout.nodes.size() == chart.nodes.size());
    REQUIRE(layout.edges.size() == chart.edges.size());

    const auto cubicAt = [](const MermaidLayoutEdge& edge, float t)
    {
        const float u = 1.0f - t;
        return std::pair<float, float>(
            u * u * u * edge.x1 + 3.0f * u * u * t * edge.control1X
                + 3.0f * u * t * t * edge.control2X + t * t * t * edge.x2,
            u * u * u * edge.y1 + 3.0f * u * u * t * edge.control1Y
                + 3.0f * u * t * t * edge.control2Y + t * t * t * edge.y2);
    };
    const auto orient = [](float ax, float ay, float bx, float by, float cx, float cy)
    {
        return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    };
    for (std::size_t a = 0; a < layout.edges.size(); ++a)
    {
        for (std::size_t b = a + 1; b < layout.edges.size(); ++b)
        {
            const MermaidEdge& ea = chart.edges[a];
            const MermaidEdge& eb = chart.edges[b];
            if (ea.from == eb.from || ea.from == eb.to || ea.to == eb.from || ea.to == eb.to)
            {
                continue;
            }
            bool crossed = false;
            for (int i = 1; i < 20 && !crossed; ++i)
            {
                for (int j = 1; j < 20 && !crossed; ++j)
                {
                    const auto p1 = cubicAt(layout.edges[a], (i - 1) / 20.0f);
                    const auto p2 = cubicAt(layout.edges[a], i / 20.0f);
                    const auto p3 = cubicAt(layout.edges[b], (j - 1) / 20.0f);
                    const auto p4 = cubicAt(layout.edges[b], j / 20.0f);
                    const float o1 = orient(p1.first, p1.second, p2.first, p2.second,
                        p3.first, p3.second);
                    const float o2 = orient(p1.first, p1.second, p2.first, p2.second,
                        p4.first, p4.second);
                    const float o3 = orient(p3.first, p3.second, p4.first, p4.second,
                        p1.first, p1.second);
                    const float o4 = orient(p3.first, p3.second, p4.first, p4.second,
                        p2.first, p2.second);
                    crossed = ((o1 > 0.01f && o2 < -0.01f) || (o1 < -0.01f && o2 > 0.01f))
                        && ((o3 > 0.01f && o4 < -0.01f) || (o3 < -0.01f && o4 > 0.01f));
                }
            }
            CHECK_FALSE(crossed);
        }
    }
    for (std::size_t i = 0; i < layout.edges.size(); ++i)
    {
        const MermaidEdge& edge = chart.edges[i];
        for (std::size_t node = 0; node < layout.nodes.size(); ++node)
        {
            if (static_cast<int>(node) == edge.from || static_cast<int>(node) == edge.to)
            {
                continue;
            }
            const MermaidLayoutNode& box = layout.nodes[node];
            bool inside = false;
            for (int step = 1; step < 20; ++step)
            {
                const auto p = cubicAt(layout.edges[i], step / 20.0f);
                if (p.first > box.x + 4.0f && p.first < box.x + box.width - 4.0f
                    && p.second > box.y + 4.0f && p.second < box.y + box.height - 4.0f)
                {
                    inside = true;
                    break;
                }
            }
            CHECK_FALSE(inside);
        }
    }
    int ssoNode = -1;
    for (std::size_t i = 0; i < chart.nodes.size(); ++i)
    {
        if (chart.nodes[i].label == L"配置已确认的 SSO 客户端")
        {
            ssoNode = static_cast<int>(i);
        }
    }
    REQUIRE(ssoNode >= 0);
    std::vector<float> ssoPorts;
    for (std::size_t i = 0; i < layout.edges.size(); ++i)
    {
        if (chart.edges[i].to == ssoNode)
        {
            ssoPorts.push_back(layout.edges[i].x2);
        }
    }
    REQUIRE(ssoPorts.size() == 4);
    std::sort(ssoPorts.begin(), ssoPorts.end());
    for (std::size_t i = 1; i < ssoPorts.size(); ++i)
    {
        CHECK(ssoPorts[i] - ssoPorts[i - 1] > 4.0f);
    }
}

TEST_CASE("Mermaid 流程图：放大字号与间距后渲染尺寸增大", "[markdown][mermaid]")
{
    using namespace easypad;

    MermaidFlowchart chart;
    REQUIRE(parseMermaidFlowchart(
        "flowchart TD\n  A[开始] --> B{是否通过}\n  B -->|是| C[完成]\n", chart));
    const MermaidLayout compact = layoutMermaidFlowchart(chart, 480.0f, 13.0f);
    const MermaidLayout enlarged = layoutMermaidFlowchart(chart, 480.0f, 16.0f);
    REQUIRE(compact.nodes.size() == 3);
    REQUIRE(enlarged.nodes.size() == 3);
    CHECK(enlarged.nodes[0].height > compact.nodes[0].height);
    CHECK(enlarged.nodes[0].width >= compact.nodes[0].width);
    CHECK(enlarged.width >= compact.width);
    CHECK(enlarged.height > compact.height);
    CHECK(enlarged.nodes[0].y < enlarged.nodes[1].y);
}

TEST_CASE("Mermaid 时序图：默认字号与可用宽度放大渲染尺寸", "[markdown][mermaid]")
{
    using namespace easypad;

    MermaidSequence sequence;
    REQUIRE(parseMermaidSequence(
        "sequenceDiagram\n"
        "  participant U as 用户\n"
        "  participant E as 编辑器\n"
        "  participant F as 本地文件\n"
        "  U->>E: 按下 Ctrl+S\n"
        "  E->>F: 写入 .md 文件\n"
        "  F-->>E: 保存成功\n", sequence));
    const MermaidSequenceLayout compact = layoutMermaidSequence(sequence, 600.0f, 13.0f);
    const MermaidSequenceLayout enlarged = layoutMermaidSequence(sequence, 600.0f);
    REQUIRE(enlarged.centerX.size() == 3);
    REQUIRE(enlarged.messageY.size() == 3);
    CHECK(enlarged.fontSize > compact.fontSize);
    CHECK(enlarged.boxHeight > compact.boxHeight);
    CHECK(enlarged.width > compact.width);
    CHECK(enlarged.width > 450.0f);
    CHECK(enlarged.width <= 600.0f);
    CHECK(enlarged.height > compact.height);
    CHECK(enlarged.boxWidth[0] > compact.boxWidth[0]);
    CHECK(enlarged.messageY[1] - enlarged.messageY[0]
        > compact.messageY[1] - compact.messageY[0]);
}

TEST_CASE("Mermaid：打印尺寸下的流程图 / 时序图布局与非法源码回退", "[markdown][mermaid][print]")
{
    using namespace easypad;

    const float printWidth = 600.0f;
    const std::string flowchartSource =
        "flowchart TD\n"
        "  A[开始导出] --> B{解析图表}\n"
        "  B -->|是| C[渲染流程图]\n";
    MermaidFlowchart chart;
    REQUIRE(parseMermaidFlowchart(flowchartSource, chart));
    const MermaidLayout layout = layoutMermaidFlowchart(chart, printWidth, 16.0f);
    REQUIRE(layout.nodes.size() == 3);
    CHECK(layout.width > 0.0f);
    CHECK(layout.width <= printWidth);
    CHECK(layout.height > 0.0f);

    const std::string sequenceSource =
        "sequenceDiagram\n"
        "  participant U as 用户\n"
        "  participant P as 导出器\n"
        "  U->>P: 导出 Markdown\n"
        "  P-->>U: 渲染后的图表\n";
    MermaidFlowchart notFlowchart;
    CHECK_FALSE(parseMermaidFlowchart(sequenceSource, notFlowchart));
    MermaidSequence sequence;
    REQUIRE(parseMermaidSequence(sequenceSource, sequence));
    const MermaidSequenceLayout sequenceLayout = layoutMermaidSequence(sequence, printWidth, 13.0f);
    REQUIRE(sequenceLayout.centerX.size() == 2);
    REQUIRE(sequenceLayout.messageY.size() == 2);
    CHECK(sequenceLayout.width > 0.0f);
    CHECK(sequenceLayout.width <= printWidth);
    CHECK(sequenceLayout.height > sequenceLayout.boxHeight);

    MermaidFlowchart invalidFlowchart;
    MermaidSequence invalidSequence;
    CHECK_FALSE(parseMermaidFlowchart("not a supported diagram", invalidFlowchart));
    CHECK_FALSE(parseMermaidSequence("not a supported diagram", invalidSequence));
}


TEST_CASE("Mermaid 插入模板经 Markdown 预览后可校验和布局", "[markdown][mermaid]")
{
    using namespace easypad;
    using Kind = MermaidChartKind;
    int count = 0;
    for (const auto& item : diagramTemplates())
    {
        INFO(item.source);
        const auto doc = buildMarkdownPreview(item.source);
        REQUIRE(doc.mermaid.size() == 1);
        const auto& source = doc.mermaid.front().source;
        const auto validation = validateMermaidSource(source);
        REQUIRE(validation.valid);
        if (validation.sequence) continue;
        MermaidFlowchart chart;
        REQUIRE(parseMermaidChart(source, chart));
        const auto layout = layoutMermaidFlowchart(chart, 620);
        REQUIRE(layout.nodes.size() == chart.nodes.size());
        CHECK(layout.height > 0);
        CHECK(layout.width <= 620);
        if (chart.kind == Kind::Flow) continue;
        ++count;
        if (chart.kind == Kind::Gantt)
        {
            REQUIRE(chart.nodes.size() == 4);
            CHECK(chart.nodes[3].start - chart.nodes[0].start == 15);
            CHECK(layout.nodes[2].width > layout.nodes[1].width);
        }
        else if (chart.kind == Kind::Pie)
        {
            REQUIRE(chart.nodes.size() == 3);
            CHECK(chart.nodes.front().value == 45);
        }
        else
        {
            CHECK(layout.edges.size() == chart.edges.size());
            if (chart.kind == Kind::Class) CHECK(chart.nodes.front().label.find(L"+eat()") != std::wstring::npos);
            if (chart.kind == Kind::State) CHECK(chart.edges.size() == 6);
            if (chart.kind == Kind::Mindmap) CHECK(chart.edges.size() == 5);
            if (chart.kind == Kind::Entity) CHECK(chart.nodes.size() == 3);
        }
    }
    CHECK(count == 6);
    CHECK_FALSE(validateMermaidSource("pie\n\"A\" : 0").valid);
    CHECK_FALSE(validateMermaidSource("gantt\nA :after unknown, 4d").valid);
    CHECK_FALSE(validateMermaidSource("classDiagram\nclass Foo {").valid);
}

TEST_CASE("Mermaid 流程图：子图与回边布局不穿节点且不串框", "[markdown][mermaid][layout]")
{
    using namespace easypad;

    const std::string src =
        "flowchart TD\n"
        "    StartNode([开始]) --> Input[/读取原始数据/]\n"
        "    Input --> Validate[校验数据格式]\n"
        "    Validate --> Valid{数据是否有效}\n"
        "    Valid -->|是| Init[初始化任务]\n"
        "    Valid -->|否| LogError[记录错误日志]\n"
        "    LogError --> Retry{是否重试}\n"
        "    Retry -->|是| Input\n"
        "    Retry -->|否| EndNode([结束])\n"
        "    subgraph CoreFlow [核心处理子流程]\n"
        "        direction TB\n"
        "        Init --> StepA[执行第一步处理]\n"
        "        StepA --> StepB[执行第二步处理]\n"
        "        StepB --> Check{结果是否达标}\n"
        "        Check -->|是| Merge((汇总结果))\n"
        "        Check -->|否| Adjust[调整参数]\n"
        "        Adjust --> StepA\n"
        "    end\n"
        "    Merge --> Save[保存并输出结果]\n"
        "    Save --> EndNode\n";
    MermaidFlowchart chart;
    REQUIRE(parseMermaidFlowchart(src, chart));
    const MermaidLayout layout = layoutMermaidFlowchart(chart, 720.0f, 16.0f);
    REQUIRE(layout.nodes.size() == chart.nodes.size());
    REQUIRE(layout.edges.size() == chart.edges.size());
    REQUIRE(layout.subgraphs.size() == 1);

    const auto nodeOf = [&](const char* id) -> int
    {
        for (std::size_t i = 0; i < chart.nodes.size(); ++i)
        {
            if (chart.nodes[i].id == id)
            {
                return static_cast<int>(i);
            }
        }
        return -1;
    };
    const auto centerY = [&](const char* id) -> float
    {
        const int index = nodeOf(id);
        REQUIRE(index >= 0);
        const MermaidLayoutNode& node = layout.nodes[static_cast<std::size_t>(index)];
        return node.y + node.height * 0.5f;
    };

    // 分组框只包裹成员节点；记录错误日志 / 是否重试等外部节点应被推到框外。
    const MermaidLayoutSubgraph& box = layout.subgraphs[0];
    std::vector<bool> member(chart.nodes.size(), false);
    for (const int index : chart.subgraphs[0].nodes)
    {
        member[static_cast<std::size_t>(index)] = true;
        const MermaidLayoutNode& node = layout.nodes[static_cast<std::size_t>(index)];
        CHECK(node.x >= box.x);
        CHECK(node.y >= box.y);
        CHECK(node.x + node.width <= box.x + box.width + 0.01f);
        CHECK(node.y + node.height <= box.y + box.height + 0.01f);
    }
    for (std::size_t i = 0; i < layout.nodes.size(); ++i)
    {
        if (member[i])
        {
            continue;
        }
        const MermaidLayoutNode& node = layout.nodes[i];
        const bool overlapX = node.x < box.x + box.width && node.x + node.width > box.x;
        const bool overlapY = node.y < box.y + box.height && node.y + node.height > box.y;
        CHECK_FALSE((overlapX && overlapY));
    }

    // 主链路与分支应逐层向下，回边不会把节点压平或甩到底部。
    CHECK(centerY("StartNode") < centerY("Input"));
    CHECK(centerY("Input") < centerY("Validate"));
    CHECK(centerY("Validate") < centerY("Valid"));
    CHECK(centerY("Valid") < centerY("Init"));
    CHECK(centerY("Valid") < centerY("LogError"));
    CHECK(centerY("LogError") < centerY("Retry"));
    CHECK(centerY("Init") < centerY("StepA"));
    CHECK(centerY("StepA") < centerY("StepB"));
    CHECK(centerY("StepB") < centerY("Check"));
    CHECK(centerY("Check") < centerY("Merge"));
    CHECK(centerY("Check") < centerY("Adjust"));
    CHECK(centerY("Merge") < centerY("Save"));
    CHECK(centerY("Save") < centerY("EndNode"));

    const auto onNodeBoundary = [](MermaidNodeShape shape, const MermaidLayoutNode& node,
        float px, float py)
    {
        const float cx = node.x + node.width * 0.5f;
        const float cy = node.y + node.height * 0.5f;
        const float hw = std::max(0.01f, node.width * 0.5f);
        const float hh = std::max(0.01f, node.height * 0.5f);
        const float dx = std::abs(px - cx);
        const float dy = std::abs(py - cy);
        if (dx > hw + 0.75f || dy > hh + 0.75f)
        {
            return false;
        }
        if (shape == MermaidNodeShape::DIAMOND)
        {
            return std::abs(dx / hw + dy / hh - 1.0f) < 0.03f;
        }
        if (shape == MermaidNodeShape::CIRCLE)
        {
            return std::abs((dx / hw) * (dx / hw) + (dy / hh) * (dy / hh) - 1.0f) < 0.05f;
        }
        return std::min(hw - dx, hh - dy) <= 0.75f;
    };

    for (std::size_t i = 0; i < layout.edges.size(); ++i)
    {
        const MermaidEdge& edge = chart.edges[i];
        const MermaidLayoutEdge& geom = layout.edges[i];
        const MermaidLayoutNode& sourceNode = layout.nodes[static_cast<std::size_t>(edge.from)];
        const MermaidLayoutNode& targetNode = layout.nodes[static_cast<std::size_t>(edge.to)];
        CHECK(onNodeBoundary(chart.nodes[static_cast<std::size_t>(edge.from)].shape,
            sourceNode, geom.x1, geom.y1));
        CHECK(onNodeBoundary(chart.nodes[static_cast<std::size_t>(edge.to)].shape,
            targetNode, geom.x2, geom.y2));
        const float midX = (geom.x1 + 3.0f * geom.control1X + 3.0f * geom.control2X
            + geom.x2) * 0.125f;
        const float midY = (geom.y1 + 3.0f * geom.control1Y + 3.0f * geom.control2Y
            + geom.y2) * 0.125f;
        CHECK(geom.labelX == Approx(midX).margin(0.05f));
        CHECK(geom.labelY == Approx(midY).margin(0.05f));

        // 连线采样不可穿过非端点节点。
        for (int step = 1; step < 40; ++step)
        {
            const float t = static_cast<float>(step) / 40.0f;
            const float u = 1.0f - t;
            const float px = u * u * u * geom.x1 + 3.0f * u * u * t * geom.control1X
                + 3.0f * u * t * t * geom.control2X + t * t * t * geom.x2;
            const float py = u * u * u * geom.y1 + 3.0f * u * u * t * geom.control1Y
                + 3.0f * u * t * t * geom.control2Y + t * t * t * geom.y2;
            for (int node = 0; node < static_cast<int>(layout.nodes.size()); ++node)
            {
                if (node == edge.from || node == edge.to)
                {
                    continue;
                }
                const MermaidLayoutNode& boxNode = layout.nodes[static_cast<std::size_t>(node)];
                const bool inside = px > boxNode.x + 3.0f
                    && px < boxNode.x + boxNode.width - 3.0f
                    && py > boxNode.y + 3.0f
                    && py < boxNode.y + boxNode.height - 3.0f;
                CHECK_FALSE(inside);
            }
        }
    }

    // 回边与跨层长边应走节点外侧旁路，控制点位于端点列之外。
    const auto edgeGeometry = [&](const char* fromId, const char* toId) -> const MermaidLayoutEdge*
    {
        for (std::size_t i = 0; i < chart.edges.size(); ++i)
        {
            if (chart.edges[i].from == nodeOf(fromId) && chart.edges[i].to == nodeOf(toId))
            {
                return &layout.edges[i];
            }
        }
        return nullptr;
    };
    const MermaidLayoutEdge* retryInput = edgeGeometry("Retry", "Input");
    REQUIRE(retryInput != nullptr);
    CHECK(retryInput->control1X <= layout.nodes[static_cast<std::size_t>(nodeOf("Retry"))].x + 0.01f);
    CHECK(retryInput->control2X <= layout.nodes[static_cast<std::size_t>(nodeOf("Input"))].x + 0.01f);
    const MermaidLayoutEdge* adjustStep = edgeGeometry("Adjust", "StepA");
    REQUIRE(adjustStep != nullptr);
    CHECK(adjustStep->control1X <= layout.nodes[static_cast<std::size_t>(nodeOf("Adjust"))].x + 0.01f);
    CHECK(adjustStep->control2X <= layout.nodes[static_cast<std::size_t>(nodeOf("StepA"))].x + 0.01f);
    const MermaidLayoutEdge* retryEnd = edgeGeometry("Retry", "EndNode");
    REQUIRE(retryEnd != nullptr);
    CHECK(retryEnd->control1X <= layout.nodes[static_cast<std::size_t>(nodeOf("Retry"))].x + 0.01f);
    CHECK(retryEnd->control2X <= layout.nodes[static_cast<std::size_t>(nodeOf("EndNode"))].x + 0.01f);
}
