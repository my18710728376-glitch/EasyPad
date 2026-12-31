#include "test_support.hpp"

TEST_CASE("Markdown 列表：切换、编号与嵌套", "[list]")
{
    using namespace easypad;

    const std::string plain = "a\nb";
    ListEditResult bullet = toggleList(plain, 0, plain.size(), MarkdownListKind::BULLET);
    std::string bulletText = applyTextChanges(plain, bullet.changes);
    REQUIRE(bulletText == "- a\n- b");

    ListEditResult remove = toggleList(bulletText, 0, bulletText.size(), MarkdownListKind::BULLET);
    REQUIRE(applyTextChanges(bulletText, remove.changes) == plain);

    const std::string nested = "a\n  b\nc";
    ListEditResult ordered = toggleList(nested, 0, nested.size(), MarkdownListKind::ORDERED);
    const std::string orderedText = applyTextChanges(nested, ordered.changes);
    REQUIRE(orderedText == "1. a\n  1. b\n2. c");

    ListEditResult task = toggleList("todo", 0, 4, MarkdownListKind::TASK);
    const std::string taskText = applyTextChanges("todo", task.changes);
    REQUIRE(taskText == "- [ ] todo");

    ListEditResult taskOff = toggleList(taskText, 0, taskText.size(), MarkdownListKind::TASK);
    REQUIRE(applyTextChanges(taskText, taskOff.changes) == "todo");
}

TEST_CASE("Markdown 列表：回车续写与空项退出", "[list]")
{
    using namespace easypad;

    const std::string bullet = "- foo";
    const ListEnterResult bulletEnter = continueListOnEnter(bullet, bullet.size());
    REQUIRE(bulletEnter.handled);
    REQUIRE(bulletEnter.insert == "\n- ");
    REQUIRE(applyTextChanges(bullet, { { bulletEnter.replaceFrom, bulletEnter.replaceTo, bulletEnter.insert } })
        == "- foo\n- ");

    const std::string ordered = "3. item";
    const ListEnterResult orderedEnter = continueListOnEnter(ordered, ordered.size());
    REQUIRE(orderedEnter.handled);
    REQUIRE(orderedEnter.insert == "\n4. ");

    const std::string task = "- [x] done";
    const ListEnterResult taskEnter = continueListOnEnter(task, task.size());
    REQUIRE(taskEnter.handled);
    REQUIRE(taskEnter.insert == "\n- [ ] ");

    const std::string emptyTask = "- [ ] ";
    const ListEnterResult exitEnter = continueListOnEnter(emptyTask, emptyTask.size());
    REQUIRE(exitEnter.handled);
    REQUIRE(exitEnter.replaceFrom == 0);
    REQUIRE(exitEnter.replaceTo == emptyTask.size());
    REQUIRE(exitEnter.insert == "\n");

    // 嵌套列表延续当前缩进层级，有序列表按当前项编号递增。
    const std::string nestedBullet = "    - 子项";
    const ListEnterResult nestedBulletEnter = continueListOnEnter(
        nestedBullet, nestedBullet.size());
    REQUIRE(nestedBulletEnter.handled);
    REQUIRE(nestedBulletEnter.insert == "\n    - ");

    const std::string nestedOrdered = "  3. 子项";
    const ListEnterResult nestedOrderedEnter = continueListOnEnter(
        nestedOrdered, nestedOrdered.size());
    REQUIRE(nestedOrderedEnter.handled);
    REQUIRE(nestedOrderedEnter.insert == "\n  4. ");

    // 空有序列表项退出列表模式，并保留原有缩进。
    const std::string emptyNested = "  - ";
    const ListEnterResult emptyNestedEnter = continueListOnEnter(
        emptyNested, emptyNested.size());
    REQUIRE(emptyNestedEnter.handled);
    REQUIRE(applyTextChanges(emptyNested, { { emptyNestedEnter.replaceFrom,
        emptyNestedEnter.replaceTo, emptyNestedEnter.insert } }) == "  \n  ");

    // 行中回车把后续文字带到新列表项，序号仍递增。
    const std::string midOrdered = "2. abcd";
    const ListEnterResult midEnter = continueListOnEnter(midOrdered, 5);
    REQUIRE(midEnter.handled);
    REQUIRE(applyTextChanges(midOrdered, { { midEnter.replaceFrom,
        midEnter.replaceTo, midEnter.insert } }) == "2. ab\n3. cd");

    REQUIRE_FALSE(continueListOnEnter("plain text", 5).handled);
}

TEST_CASE("Markdown 列表：缩进与反缩进", "[list]")
{
    using namespace easypad;

    const std::string text = "a\nb";
    ListEditResult indent = indentLines(text, 0, text.size(), true);
    REQUIRE(applyTextChanges(text, indent.changes) == "  a\n  b");

    const std::string indented = "  a\n  b";
    ListEditResult outdent = indentLines(indented, 0, indented.size(), false);
    REQUIRE(applyTextChanges(indented, outdent.changes) == "a\nb");
}

TEST_CASE("Markdown 列表：删除有序列表项后重排剩余编号", "[list]")
{
    using namespace easypad;

    // 删除第一项：原 2、3 变为 1、2
    {
        const std::string after = "2. b\n3. c\n";
        const ListEditResult result = renumberOrderedListAfterDelete(after, 0, "1. a\n");
        REQUIRE(applyTextChanges(after, result.changes) == "1. b\n2. c\n");
    }
    // 删除中间项：原 1、3 变为 1、2
    {
        const std::string after = "1. a\n3. c\n";
        const ListEditResult result = renumberOrderedListAfterDelete(after, 5, "2. b\n");
        REQUIRE(applyTextChanges(after, result.changes) == "1. a\n2. c\n");
    }
    // 删除连续多项
    {
        const std::string after = "1. a\n4. d\n";
        const ListEditResult result = renumberOrderedListAfterDelete(after, 5, "2. b\n3. c\n");
        REQUIRE(applyTextChanges(after, result.changes) == "1. a\n2. d\n");
    }
    // 删除最后一项：已有编号保持不变
    {
        const std::string after = "1. a\n2. b\n";
        const ListEditResult result = renumberOrderedListAfterDelete(after, after.size(), "3. c\n");
        REQUIRE(applyTextChanges(after, result.changes) == after);
    }
    // 自定义起始编号在删除首项 / 中项后保持
    {
        const std::string afterMid = "5. a\n7. c\n";
        const ListEditResult midResult = renumberOrderedListAfterDelete(afterMid, 5, "6. b\n");
        REQUIRE(applyTextChanges(afterMid, midResult.changes) == "5. a\n6. c\n");

        const std::string afterFirst = "6. b\n7. c\n";
        const ListEditResult firstResult = renumberOrderedListAfterDelete(afterFirst, 0, "5. a\n");
        REQUIRE(applyTextChanges(afterFirst, firstResult.changes) == "5. b\n6. c\n");
    }
    // 嵌套列表按缩进层级重排，保留缩进与分隔符
    {
        const std::string after = "1. a\n  1. x\n  3. z\n2. b\n";
        const ListEditResult result = renumberOrderedListAfterDelete(after, 12, "  2. y\n");
        REQUIRE(applyTextChanges(after, result.changes) == "1. a\n  1. x\n  2. z\n2. b\n");

        const std::string paren = "1) a\n3) c\n";
        const ListEditResult parenResult = renumberOrderedListAfterDelete(paren, 5, "2) b\n");
        REQUIRE(applyTextChanges(paren, parenResult.changes) == "1) a\n2) c\n");
    }
    // 删除内容不构成完整有序列表项行时不触发
    {
        const std::string after = "intro\n2. b\n4. d\n";
        const ListEditResult result = renumberOrderedListAfterDelete(after, 0, "plain\n");
        REQUIRE(result.changes.empty());

        const std::string partial = "1. a\n2. c\n";
        const ListEditResult partialResult = renumberOrderedListAfterDelete(partial, 5, "2. b");
        REQUIRE(partialResult.changes.empty());
    }
}

TEST_CASE("插入服务：生成与解析 Markdown 表格", "[insert]")
{
    using namespace easypad;

    TableSpec spec;
    spec.rows = 4;
    spec.columns = 3;
    spec.alignment = TableAlignment::CENTER;
    const std::string table = buildMarkdownTable(spec);

    REQUIRE(table.find("| 列 1 | 列 2 | 列 3 |") != std::string::npos);
    REQUIRE(table.find(":--:") != std::string::npos);
    REQUIRE(std::count(table.begin(), table.end(), '\n') == 4);

    const std::string document =
        "# 标题\n\n"
        "| A | B |\n"
        "| :--- | ---: |\n"
        "| 1 | 2 |\n"
        "| 3 | 4 |\n\n"
        "结尾";

    ParsedTable parsed;
    REQUIRE(parseMarkdownTableAt(document, document.find("| 1"), parsed));
    REQUIRE(parsed.rows.size() == 3);
    REQUIRE(parsed.rows[0][0] == "A");
    REQUIRE(parsed.rows[1][1] == "2");
    REQUIRE(parsed.alignments.size() == 2);
    REQUIRE(parsed.alignments[0] == TableAlignment::LEFT);
    REQUIRE(parsed.alignments[1] == TableAlignment::RIGHT);
    REQUIRE(parsed.caretRow == 1);
    REQUIRE(parsed.caretColumn == 0);

    std::vector<std::vector<std::string>> rows = parsed.rows;
    rows.insert(rows.begin() + 2, { "5", "6" });
    const std::string rebuilt = formatMarkdownTable(rows, parsed.alignments, parsed.eol);
    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(rebuilt, rebuilt.find("| 5"), reparsed));
    REQUIRE(reparsed.rows.size() == 4);
    REQUIRE(reparsed.rows[2][1] == "6");

    ParsedTable none;
    REQUIRE_FALSE(parseMarkdownTableAt("普通段落，没有表格。", 0, none));
}

TEST_CASE("插入服务：CSV/TSV 与 Markdown 表格互转", "[insert]")
{
    using namespace easypad;

    const std::string csv =
        "名称,数量,备注\n"
        "\"苹果, 红\",3,\"含 \"\"引号\"\"\"\n"
        "\n"
        "香蕉,5,普通\n";
    const std::string table = parseDelimitedToMarkdownTable(csv);
    ParsedTable parsed;
    REQUIRE(parseMarkdownTableAt(table, table.find("苹果"), parsed));
    REQUIRE(parsed.rows.size() == 3);
    CHECK(parsed.rows[0][0] == "名称");
    CHECK(parsed.rows[0][1] == "数量");
    CHECK(parsed.rows[0][2] == "备注");
    CHECK(parsed.rows[1][0] == "苹果, 红");
    CHECK(parsed.rows[1][1] == "3");
    CHECK(parsed.rows[1][2] == "含 \"引号\"");
    CHECK(parsed.rows[2][0] == "香蕉");

    const std::string exported = formatTableAsDelimited(parsed.rows, ',', "\r\n");
    CHECK(exported.find("\"苹果, 红\",3,\"含 \"\"引号\"\"\"") != std::string::npos);
    CHECK(exported.find("\r\n") != std::string::npos);

    const std::string tsv = "A\tB\n1\t2\n";
    const std::string tsvTable = parseDelimitedToMarkdownTable(tsv);
    ParsedTable tsvParsed;
    REQUIRE(parseMarkdownTableAt(tsvTable, tsvTable.find("| 1"), tsvParsed));
    CHECK(tsvParsed.rows.size() == 2);
    CHECK(tsvParsed.rows[0][0] == "A");
    CHECK(tsvParsed.rows[0][1] == "B");
    CHECK(tsvParsed.rows[1][1] == "2");
    const std::string tsvBack = formatTableAsDelimited(tsvParsed.rows, '\t', "\n");
    CHECK(tsvBack == "A\tB\n1\t2");

    const std::string pipeCsv = "a|b,c\n1,2\n";
    const std::string pipeTable = parseDelimitedToMarkdownTable(pipeCsv);
    CHECK(pipeTable.find("a\\|b") != std::string::npos);
    CHECK(parseDelimitedToMarkdownTable("  \n\t\n").empty());
    CHECK(formatTableAsDelimited({}).empty());
}

TEST_CASE("插入服务：图表模板统一包含现有与新增 Mermaid 图表", "[insert]")
{
    using namespace easypad;

    struct ExpectedDiagram
    {
        const wchar_t* label;
        const char* declaration;
    };
    const ExpectedDiagram expected[] = {
        { L"流程图", "flowchart TD" },
        { L"时序图", "sequenceDiagram" },
        { L"甘特图", "gantt" },
        { L"类图", "classDiagram" },
        { L"状态图", "stateDiagram-v2" },
        { L"饼图", "pie" },
        { L"思维导图", "mindmap" },
        { L"实体关系图", "erDiagram" }
    };
    const std::vector<DiagramTemplate>& templates = diagramTemplates();
    REQUIRE(templates.size() == std::size(expected));
    for (const ExpectedDiagram& item : expected)
    {
        const auto it = std::find_if(templates.begin(), templates.end(),
            [&item](const DiagramTemplate& definition)
            {
                return definition.label == item.label;
            });
        REQUIRE(it != templates.end());
        CHECK(it->source.rfind("```mermaid\n", 0) == 0);
        CHECK(it->source.find(std::string("\n") + item.declaration + "\n") != std::string::npos);
        CHECK(it->source.size() >= 6);
        CHECK(it->source.substr(it->source.size() - 3) == "```");
    }
}

TEST_CASE("插入服务：围栏代码块与缩进风格", "[insert]")
{
    using namespace easypad;

    const std::string code = "int main() {\n    return 0;\n}";
    REQUIRE(buildFencedCodeBlock("cpp", code, CodeIndentStyle::TAB)
        == "```cpp\nint main() {\n\treturn 0;\n}\n```");
    REQUIRE(buildFencedCodeBlock("json", "", CodeIndentStyle::KEEP) == "```json\n\n```");
    REQUIRE(buildFencedCodeBlock("cpp", "a\n  b", CodeIndentStyle::SPACES_4)
        == "```cpp\na\n    b\n```");
    REQUIRE(buildFencedCodeBlock(" cpp ` ", "x", CodeIndentStyle::KEEP)
        == "```cpp\nx\n```");
    REQUIRE(buildFencedCodeBlock("markdown", "```\n嵌套围栏\n```", CodeIndentStyle::KEEP)
        == "````markdown\n```\n嵌套围栏\n```\n````");
}

TEST_CASE("预览：代码块按语言着色", "[insert]")
{
    using namespace easypad;

    const std::string markdown =
        "```cpp\n"
        "int value = 42; // note\n"
        "```\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);

    bool hasKeyword = false;
    bool hasNumber = false;
    bool hasComment = false;
    bool hasLabel = false;
    for (const PreviewLine& line : document.lines)
    {
        if (line.style != PreviewLineStyle::CODE)
        {
            continue;
        }
        for (const PreviewRun& run : line.runs)
        {
            if (run.text.find(L"int") != std::wstring::npos && run.style.codeKeyword)
            {
                hasKeyword = true;
            }
            if (run.text.find(L"42") != std::wstring::npos && run.style.codeNumber)
            {
                hasNumber = true;
            }
            if (run.text.find(L"note") != std::wstring::npos && run.style.codeComment)
            {
                hasComment = true;
            }
            if (run.text == L"cpp" && run.style.codeLabel)
            {
                hasLabel = true;
            }
        }
    }
    REQUIRE(hasKeyword);
    REQUIRE(hasNumber);
    REQUIRE(hasComment);
    REQUIRE(hasLabel);
}

TEST_CASE("预览：代码块键名使用属性配色", "[insert]")
{
    using namespace easypad;

    const std::string markdown =
        "```yaml\n"
        "name: easypad\n"
        "version: 1\n"
        "```\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);

    bool hasProperty = false;
    bool hasString = false;
    for (const PreviewLine& line : document.lines)
    {
        if (line.style != PreviewLineStyle::CODE)
        {
            continue;
        }
        for (const PreviewRun& run : line.runs)
        {
            if (run.text.find(L"name") != std::wstring::npos && run.style.codeProperty)
            {
                hasProperty = true;
            }
            if (run.text.find(L"easypad") != std::wstring::npos && run.style.codeString)
            {
                hasString = true;
            }
        }
    }
    REQUIRE(hasProperty);
    REQUIRE_FALSE(hasString);
}

TEST_CASE("Markdown 对象编辑：公式与 Mermaid 范围可定位并精确重建", "[markdown][editor]")
{
    using namespace easypad;

    const std::string markdown =
        "# 标题\n\n"
        "行内 $E = mc^2$ 与 `$not math$`。\n\n"
        "$$\n"
        "\\frac{a}{b}\n"
        "$$\n\n"
        "```mermaid\n"
        "flowchart TD\n"
        "    A[开始] --> B[结束]\n"
        "```\n";

    const std::vector<MarkdownMathRange> mathRanges = scanMathRanges(markdown);
    REQUIRE(mathRanges.size() == 2);
    CHECK_FALSE(mathRanges[0].display);
    CHECK(markdown.substr(mathRanges[0].contentStart,
        mathRanges[0].contentEnd - mathRanges[0].contentStart) == "E = mc^2");
    CHECK(markdown.substr(mathRanges[0].start, 1) == "$");
    CHECK(mathRanges[1].display);
    CHECK(mathRanges[1].multiline);
    CHECK(markdown.substr(mathRanges[1].start, 2) == "$$");
    CHECK(markdown.substr(mathRanges[1].contentStart,
        mathRanges[1].contentEnd - mathRanges[1].contentStart) == "\n\\frac{a}{b}\n");

    const std::vector<MarkdownMermaidRange> mermaidRanges = scanMermaidBlocks(markdown);
    REQUIRE(mermaidRanges.size() == 1);
    CHECK(mermaidRanges[0].closed);
    CHECK(mermaidRanges[0].source == "flowchart TD\n    A[开始] --> B[结束]");
    CHECK(markdown.substr(mermaidRanges[0].contentStart,
        mermaidRanges[0].source.size()) == mermaidRanges[0].source);

    MarkdownMathRange mathAtCaret;
    REQUIRE(findMathRangeAt(markdown, markdown.find("mc^2") + 4, mathAtCaret));
    CHECK(mathAtCaret.start == mathRanges[0].start);
    MarkdownMermaidRange mermaidAtCaret;
    REQUIRE(findMermaidBlockAt(markdown, markdown.find("A[开始]"), mermaidAtCaret));
    CHECK(mermaidAtCaret.start == mermaidRanges[0].start);

    CHECK(formatMathSource("  \\frac{1}{2}  ", false, false) == "$\\frac{1}{2}$");
    CHECK(formatMathSource("x^2", true, true, "\r\n") == "$$\r\nx^2\r\n$$");
    const std::string rebuilt = rebuildMermaidBlock(markdown, mermaidRanges[0],
        "flowchart LR\n    A --> B");
    CHECK(rebuilt.find("```mermaid") != std::string::npos);
    CHECK(rebuilt.find("flowchart LR") != std::string::npos);
    CHECK((!rebuilt.empty() && rebuilt.back() == '\n'));
}

TEST_CASE("Markdown 对象编辑：多 Mermaid 图表边界定位与点击目标准确", "[markdown][editor]")
{
    using namespace easypad;

    // 连续插入多个图表时围栏块可能紧邻（无空行）：前一块的 end 就是后一块的 start。
    const std::string adjacent =
        "```mermaid\n"
        "flowchart LR\n"
        "    A1[第一图] --> B1[结束]\n"
        "```\n"
        "```mermaid\n"
        "sequenceDiagram\n"
        "    participant U as 用户\n"
        "    participant S as 系统\n"
        "    U->>S: 请求一\n"
        "```\n"
        "```mermaid\n"
        "classDiagram\n"
        "    class Animal\n"
        "    class Dog\n"
        "    Animal <|-- Dog\n"
        "```";
    const std::vector<MarkdownMermaidRange> blocks = scanMermaidBlocks(adjacent);
    REQUIRE(blocks.size() == 3);
    CHECK(blocks[1].start == blocks[0].end);
    CHECK(blocks[2].start == blocks[1].end);
    CHECK(blocks[0].source.find("flowchart LR") != std::string::npos);
    CHECK(blocks[1].source.find("sequenceDiagram") != std::string::npos);
    CHECK(blocks[2].source.find("classDiagram") != std::string::npos);

    // 预览模型的 sourceStart 应逐一命中各自图表，点击最后一个图表不能回落到前一个。
    const PreviewDocument preview = buildMarkdownPreview(adjacent);
    REQUIRE(preview.mermaid.size() == 3);
    for (std::size_t i = 0; i < blocks.size(); ++i)
    {
        CHECK(preview.mermaid[i].sourceStart == blocks[i].start);
        MarkdownMermaidRange hit;
        REQUIRE(findMermaidBlockAt(adjacent, preview.mermaid[i].sourceStart, hit));
        CHECK(hit.start == blocks[i].start);
        CHECK(hit.end == blocks[i].end);
        CHECK(hit.source == blocks[i].source);
    }

    // 编辑最后一个图表时重建范围只能替换它自身，前面两个图表和内容顺序保持不变。
    MarkdownMermaidRange lastBlock;
    REQUIRE(findMermaidBlockAt(adjacent, preview.mermaid[2].sourceStart, lastBlock));
    CHECK(lastBlock.start == blocks[2].start);
    const std::string newLastBlock = rebuildMermaidBlock(adjacent, lastBlock,
        "classDiagram\n    class Cat");
    const std::string rebuilt = adjacent.substr(0, lastBlock.start) + newLastBlock
        + adjacent.substr(lastBlock.end);
    CHECK(rebuilt.rfind("```mermaid\nflowchart LR", 0) == 0);
    CHECK(rebuilt.find("sequenceDiagram") < rebuilt.find("classDiagram\n    class Cat"));
    CHECK(rebuilt.find("classDiagram\n    class Cat") != std::string::npos);
    CHECK(rebuilt.find("Animal <|-- Dog") == std::string::npos);

    // 光标落在已闭合图表块之后的下一行行首时不应被识别为块内：
    // 这正是插入新图表必须走“在光标处插入”而不是“编辑已有图表”的边界。
    const std::string withNextLine = adjacent + "\n下一段内容";
    const std::vector<MarkdownMermaidRange> nextLineBlocks = scanMermaidBlocks(withNextLine);
    REQUIRE(nextLineBlocks.size() == 3);
    const std::size_t nextLineStart = nextLineBlocks.back().end;
    CHECK(nextLineStart == withNextLine.find("下一段内容"));
    MarkdownMermaidRange afterBlock;
    CHECK_FALSE(findMermaidBlockAt(withNextLine, nextLineStart, afterBlock));
    // 在图表之间/之前的行首插入同样不会被误判。
    const std::string betweenLine = "第一行\n```mermaid\nflowchart TD\n    A --> B\n```\n第二行";
    const std::vector<MarkdownMermaidRange> betweenBlocks = scanMermaidBlocks(betweenLine);
    REQUIRE(betweenBlocks.size() == 1);
    CHECK_FALSE(findMermaidBlockAt(betweenLine, betweenLine.find("第二行"), afterBlock));
    CHECK(betweenLine.find("第二行") == betweenBlocks[0].end);

    // 未闭合围栏在文档末尾仍应视为块内，便于继续编辑。
    const std::string unclosed = "```mermaid\nflowchart LR\n    A --> B";
    const std::vector<MarkdownMermaidRange> unclosedBlocks = scanMermaidBlocks(unclosed);
    REQUIRE(unclosedBlocks.size() == 1);
    CHECK_FALSE(unclosedBlocks[0].closed);
    MarkdownMermaidRange openHit;
    REQUIRE(findMermaidBlockAt(unclosed, unclosed.size(), openHit));
    CHECK(openHit.start == unclosedBlocks[0].start);
}

TEST_CASE("Markdown 对象编辑：公式与 Mermaid 语法校验提示", "[markdown][editor]")
{
    using namespace easypad;

    const LatexMathValidation validMath = validateLatexMath("\\frac{a}{b} + x^2");
    CHECK(validMath.valid);
    CHECK(validMath.message.empty());

    const LatexMathValidation missingBrace = validateLatexMath("\\frac{a}{b");
    CHECK_FALSE(missingBrace.valid);
    CHECK(missingBrace.message.find(L"缺少右花括号") != std::wstring::npos);

    const LatexMathValidation missingScript = validateLatexMath("x^");
    CHECK_FALSE(missingScript.valid);
    CHECK(missingScript.message.find(L"上下标缺少内容") != std::wstring::npos);

    const LatexMathValidation unsupported = validateLatexMath("\\unknowncmd{x}");
    CHECK(unsupported.valid);
    CHECK(unsupported.message.find(L"暂不支持") != std::wstring::npos);

    CHECK_FALSE(validateLatexMath("   ").valid);

    const MermaidValidationResult flowchart = validateMermaidSource(
        "flowchart TD\n    A[开始] --> B{判断}\n    B --> C[结束]\n");
    CHECK(flowchart.valid);
    CHECK(flowchart.flowchart);

    const MermaidValidationResult sequence = validateMermaidSource(
        "sequenceDiagram\n"
        "    participant U as 用户\n"
        "    participant E as 编辑器\n"
        "    U->>E: 你好\n");
    CHECK(sequence.valid);
    CHECK(sequence.sequence);

    const MermaidValidationResult missingHeader = validateMermaidSource("A --> B\n");
    CHECK_FALSE(missingHeader.valid);
    CHECK(missingHeader.message.find(L"缺少图表声明") != std::wstring::npos);

    const MermaidValidationResult brokenBracket = validateMermaidSource(
        "flowchart TD\n    A[开始 --> B[结束]\n");
    CHECK_FALSE(brokenBracket.valid);
    CHECK(brokenBracket.message.find(L"未闭合") != std::wstring::npos);

    CHECK_FALSE(validateMermaidSource("  \n").valid);
}

TEST_CASE("Markdown 预览：公式与 Mermaid 带源码范围", "[markdown][editor]")
{
    using namespace easypad;

    const std::string markdown =
        "公式 $E = mc^2$。\n\n"
        "$$\n\\frac{a}{b}\n$$\n\n"
        "```mermaid\nflowchart TD\n    A --> B\n```\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);

    bool inlineLocated = false;
    bool displayLocated = false;
    for (const PreviewLine& line : document.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            if (!run.style.math || run.mathSourceStart == std::string::npos)
            {
                continue;
            }
            REQUIRE(run.mathSourceEnd <= markdown.size());
            const std::string span = markdown.substr(run.mathSourceStart,
                run.mathSourceEnd - run.mathSourceStart);
            if (!run.mathDisplay && span == "$E = mc^2$")
            {
                inlineLocated = true;
            }
            if (run.mathDisplay && span.find("\\frac{a}{b}") != std::string::npos)
            {
                displayLocated = true;
            }
        }
    }
    CHECK(inlineLocated);
    CHECK(displayLocated);

    REQUIRE(document.mermaid.size() == 1);
    CHECK(document.mermaid[0].sourceStart != std::string::npos);
    CHECK(document.mermaid[0].contentStart != std::string::npos);
    REQUIRE(document.mermaid[0].sourceEnd <= markdown.size());
    const std::string block = markdown.substr(document.mermaid[0].sourceStart,
        document.mermaid[0].sourceEnd - document.mermaid[0].sourceStart);
    CHECK(block.find("```mermaid") != std::string::npos);
    CHECK(block.find("flowchart TD") != std::string::npos);
}

TEST_CASE("Markdown 所见即所得：预览行源偏移与可编辑源块定位", "[markdown][wysiwyg]")
{
    using namespace easypad;

    const std::string markdown =
        "# 标题\n"
        "\n"
        "第一段第一行\n"
        "第一段第二行\n"
        "\n"
        "- 项目一\n"
        "  - 子项\n"
        "- 项目二\n"
        "\n"
        "> 引用段落\n"
        "\n"
        "```cpp\n"
        "int x = 1;\n"
        "int y = 2;\n"
        "```\n"
        "\n"
        "| 列 | 值 |\n"
        "| --- | --- |\n"
        "| a | b |\n";

    const PreviewDocument document = buildMarkdownPreview(markdown);
    const auto findLine = [&document](PreviewLineStyle style, const std::wstring& token)
        -> const PreviewLine*
    {
        for (const PreviewLine& line : document.lines)
        {
            if (line.style != style)
            {
                continue;
            }
            std::wstring text;
            for (const PreviewRun& run : line.runs)
            {
                text += run.text;
            }
            if (text.find(token) != std::wstring::npos)
            {
                return &line;
            }
        }
        return nullptr;
    };

    const PreviewLine* heading = findLine(PreviewLineStyle::HEADING_1, L"标题");
    REQUIRE(heading != nullptr);
    REQUIRE(heading->sourceStart != std::string::npos);
    const MarkdownEditBlock headingBlock = findEditableMarkdownBlockAt(markdown, heading->sourceStart);
    CHECK(headingBlock.valid);
    CHECK(headingBlock.kind == MarkdownEditBlockKind::HEADING);
    CHECK(markdown.substr(headingBlock.start, headingBlock.end - headingBlock.start) == "# 标题");

    const PreviewLine* paragraph = findLine(PreviewLineStyle::PARAGRAPH, L"第一段第一行");
    REQUIRE(paragraph != nullptr);
    REQUIRE(paragraph->sourceStart != std::string::npos);
    CHECK(paragraph->sourceEnd > paragraph->sourceStart);
    const MarkdownEditBlock paragraphBlock = findEditableMarkdownBlockAt(markdown, paragraph->sourceStart);
    CHECK(paragraphBlock.kind == MarkdownEditBlockKind::PARAGRAPH);
    CHECK(markdown.substr(paragraphBlock.start, paragraphBlock.end - paragraphBlock.start)
        == "第一段第一行\n第一段第二行");

    const PreviewLine* listItem = findLine(PreviewLineStyle::LIST_ITEM, L"项目一");
    REQUIRE(listItem != nullptr);
    REQUIRE(listItem->sourceStart != std::string::npos);
    const MarkdownEditBlock listBlock = findEditableMarkdownBlockAt(markdown, listItem->sourceStart);
    CHECK(listBlock.kind == MarkdownEditBlockKind::LIST);
    CHECK(markdown.substr(listBlock.start, listBlock.end - listBlock.start)
        == "- 项目一\n  - 子项");

    const PreviewLine* quote = findLine(PreviewLineStyle::QUOTE, L"引用段落");
    REQUIRE(quote != nullptr);
    REQUIRE(quote->sourceStart != std::string::npos);
    const MarkdownEditBlock quoteBlock = findEditableMarkdownBlockAt(markdown, quote->sourceStart);
    CHECK(quoteBlock.kind == MarkdownEditBlockKind::QUOTE);
    CHECK(markdown.substr(quoteBlock.start, quoteBlock.end - quoteBlock.start) == "> 引用段落");

    const PreviewLine* codeLine = findLine(PreviewLineStyle::CODE, L"int x = 1;");
    REQUIRE(codeLine != nullptr);
    REQUIRE(codeLine->sourceStart != std::string::npos);
    const MarkdownEditBlock codeBlock = findEditableMarkdownBlockAt(markdown, codeLine->sourceStart);
    CHECK(codeBlock.kind == MarkdownEditBlockKind::CODE);
    CHECK(markdown.substr(codeBlock.start, codeBlock.end - codeBlock.start)
        == "```cpp\nint x = 1;\nint y = 2;\n```");

    const std::size_t tableOffset = markdown.find("| a | b |");
    REQUIRE(tableOffset != std::string::npos);
    const MarkdownEditBlock tableBlock = findEditableMarkdownBlockAt(markdown, tableOffset);
    CHECK(tableBlock.kind == MarkdownEditBlockKind::TABLE);
    CHECK(markdown.substr(tableBlock.start, tableBlock.end - tableBlock.start)
        == "| 列 | 值 |\n| --- | --- |\n| a | b |");

    // 替换块范围后保留块间空行：剩余源码仍能正常解析。
    const std::string updated = markdown.substr(0, paragraphBlock.start)
        + "更新后的段落" + markdown.substr(paragraphBlock.end);
    CHECK(updated.find("更新后的段落\n\n- 项目一") != std::string::npos);
    const PreviewDocument updatedDoc = buildMarkdownPreview(updated);
    bool hasUpdated = false;
    for (const PreviewLine& line : updatedDoc.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            hasUpdated = hasUpdated || run.text.find(L"更新后的段落") != std::wstring::npos;
        }
    }
    CHECK(hasUpdated);

    // CRLF 文档：源块范围不包含行尾 \r\n，行内容保持完整。
    const std::string crlf = "第一行\r\n第二行\r\n\r\n- 条目\r\n";
    const MarkdownEditBlock crlfParagraph = findEditableMarkdownBlockAt(crlf, 0);
    CHECK(crlfParagraph.kind == MarkdownEditBlockKind::PARAGRAPH);
    CHECK(crlf.substr(crlfParagraph.start, crlfParagraph.end - crlfParagraph.start)
        == "第一行\r\n第二行");
    const std::size_t crlfListOffset = crlf.find("- 条目");
    const MarkdownEditBlock crlfList = findEditableMarkdownBlockAt(crlf, crlfListOffset + 2);
    CHECK(crlfList.kind == MarkdownEditBlockKind::LIST);
    CHECK(crlf.substr(crlfList.start, crlfList.end - crlfList.start) == "- 条目");

    // Setext 标题、缩进代码块与脚注定义。
    const std::string special = "标题\n=====\n\n    code line\n\n[^1]: 脚注内容\n";
    CHECK(findEditableMarkdownBlockAt(special, 0).kind == MarkdownEditBlockKind::HEADING);
    CHECK(special.substr(findEditableMarkdownBlockAt(special, 0).start,
        findEditableMarkdownBlockAt(special, 0).end - findEditableMarkdownBlockAt(special, 0).start)
        == "标题\n=====");
    const std::size_t indentedOffset = special.find("code line");
    CHECK(findEditableMarkdownBlockAt(special, indentedOffset).kind == MarkdownEditBlockKind::CODE);
    const std::size_t footnoteOffset = special.find("脚注内容");
    CHECK(findEditableMarkdownBlockAt(special, footnoteOffset).kind == MarkdownEditBlockKind::FOOTNOTE);
}

TEST_CASE("Markdown 行内直接编辑：普通文本按单行定位并分离块级前缀", "[markdown][wysiwyg]")
{
    using namespace easypad;

    const std::string markdown =
        "# 标题\n"
        "\n"
        "第一段第一行\n"
        "第一段第二行\n"
        "\n"
        "- 项目一\n"
        "  - 子项\n"
        "- [x] 已完成\n"
        "\n"
        "> 引用段落\n"
        "> > 嵌套引用\n"
        "\n"
        "[^1]: 脚注内容\n"
        "\n"
        "```cpp\n"
        "int x = 1;\n"
        "```\n"
        "\n"
        "| 列 | 值 |\n"
        "| --- | --- |\n"
        "| a | b |\n"
        "\n"
        "---\n"
        "\n"
        "Setext\n"
        "===\n";
    const auto lineAt = [&](const std::string& token)
    {
        const std::size_t offset = markdown.find(token);
        REQUIRE(offset != std::string::npos);
        return findEditableMarkdownLineAt(markdown, offset);
    };
    const auto contentOf = [&](const MarkdownEditableLine& line)
    {
        return markdown.substr(line.contentStart, line.lineEnd - line.contentStart);
    };

    const MarkdownEditableLine heading = lineAt("标题");
    REQUIRE(heading.valid);
    CHECK(heading.kind == MarkdownEditBlockKind::HEADING);
    CHECK(heading.prefix == "# ");
    CHECK(contentOf(heading) == "标题");
    CHECK(markdown.substr(heading.lineStart, heading.contentStart - heading.lineStart) == "# ");

    // 多行段落不再整块分组：每行独立定位，前缀为空。
    const MarkdownEditableLine paragraphLine1 = lineAt("第一段第一行");
    REQUIRE(paragraphLine1.valid);
    CHECK(paragraphLine1.kind == MarkdownEditBlockKind::PARAGRAPH);
    CHECK(paragraphLine1.prefix.empty());
    CHECK(contentOf(paragraphLine1) == "第一段第一行");
    const MarkdownEditableLine paragraphLine2 = lineAt("第一段第二行");
    REQUIRE(paragraphLine2.valid);
    CHECK(contentOf(paragraphLine2) == "第一段第二行");
    CHECK(paragraphLine2.lineStart > paragraphLine1.lineEnd);

    const MarkdownEditableLine listItem = lineAt("项目一");
    REQUIRE(listItem.valid);
    CHECK(listItem.kind == MarkdownEditBlockKind::LIST);
    CHECK(listItem.prefix == "- ");
    CHECK(contentOf(listItem) == "项目一");
    const MarkdownEditableLine nestedItem = lineAt("子项");
    REQUIRE(nestedItem.valid);
    CHECK(nestedItem.prefix == "  - ");
    CHECK(contentOf(nestedItem) == "子项");
    const MarkdownEditableLine taskItem = lineAt("已完成");
    REQUIRE(taskItem.valid);
    CHECK(taskItem.prefix == "- [x] ");
    CHECK(contentOf(taskItem) == "已完成");

    const MarkdownEditableLine quote = lineAt("引用段落");
    REQUIRE(quote.valid);
    CHECK(quote.kind == MarkdownEditBlockKind::QUOTE);
    CHECK(quote.prefix == "> ");
    CHECK(contentOf(quote) == "引用段落");
    const MarkdownEditableLine nestedQuote = lineAt("嵌套引用");
    REQUIRE(nestedQuote.valid);
    CHECK(nestedQuote.prefix == "> > ");
    CHECK(contentOf(nestedQuote) == "嵌套引用");

    const MarkdownEditableLine footnote = lineAt("脚注内容");
    REQUIRE(footnote.valid);
    CHECK(footnote.kind == MarkdownEditBlockKind::FOOTNOTE);
    CHECK(footnote.prefix == "[^1]: ");
    CHECK(contentOf(footnote) == "脚注内容");

    // 代码块、表格、分隔线与 Setext 下划线不属于可内联编辑的普通文本行。
    CHECK_FALSE(lineAt("int x = 1;").valid);
    CHECK_FALSE(lineAt("| a | b |").valid);
    CHECK_FALSE(lineAt("---\n").valid);
    CHECK_FALSE(lineAt("===").valid);

    const std::string setextTitle = "Setext\n===\n";
    const MarkdownEditableLine setextLine = findEditableMarkdownLineAt(setextTitle, 0);
    REQUIRE(setextLine.valid);
    CHECK(setextLine.kind == MarkdownEditBlockKind::HEADING);
    CHECK(setextLine.prefix.empty());
    CHECK(setextTitle.substr(setextLine.contentStart,
        setextLine.lineEnd - setextLine.contentStart) == "Setext");

    // 替换单行正文并保留块级前缀后，其余行与空行结构不变。
    const std::string updated = markdown.substr(0, listItem.contentStart) + "更新项目"
        + markdown.substr(listItem.lineEnd);
    CHECK(updated.find("- 更新项目\n  - 子项") != std::string::npos);
}

TEST_CASE("Markdown 行内片段编辑：源码映射与点击片段精确定位", "[markdown][wysiwyg]")
{
    using namespace easypad;

    // 预览 Run 记录内容源码范围，可直接定位回 Markdown。
    const std::string inlineSource =
        "前 **粗体** 中 ==高亮== 后 [链接](https://example.com) 与 `代码` 和 CODE\\_PLAN\n";
    const PreviewDocument inlineDoc = buildMarkdownPreview(inlineSource);
    const PreviewLine* paragraph = nullptr;
    for (const PreviewLine& line : inlineDoc.lines)
    {
        if (line.style == PreviewLineStyle::PARAGRAPH)
        {
            paragraph = &line;
            break;
        }
    }
    REQUIRE(paragraph != nullptr);
    const auto findRun = [paragraph](const std::wstring& token) -> const PreviewRun*
    {
        for (const PreviewRun& run : paragraph->runs)
        {
            if (run.text.find(token) != std::wstring::npos)
            {
                return &run;
            }
        }
        return nullptr;
    };
    const PreviewRun* boldRun = findRun(L"粗体");
    REQUIRE(boldRun != nullptr);
    REQUIRE(boldRun->sourceStart != std::string::npos);
    CHECK(inlineSource.substr(boldRun->sourceStart, boldRun->sourceEnd - boldRun->sourceStart)
        == "粗体");
    const PreviewRun* highlightRun = findRun(L"高亮");
    REQUIRE(highlightRun != nullptr);
    CHECK(inlineSource.substr(highlightRun->sourceStart,
        highlightRun->sourceEnd - highlightRun->sourceStart) == "高亮");
    const PreviewRun* linkRun = findRun(L"链接");
    REQUIRE(linkRun != nullptr);
    CHECK(inlineSource.substr(linkRun->sourceStart, linkRun->sourceEnd - linkRun->sourceStart)
        == "链接");
    const PreviewRun* codeRun = findRun(L"代码");
    REQUIRE(codeRun != nullptr);
    CHECK(inlineSource.substr(codeRun->sourceStart, codeRun->sourceEnd - codeRun->sourceStart)
        == "代码");
    // 反斜杠转义合并为同风格 Run 时保留源码包络范围，点击映射跳过转义符。
    const PreviewRun* escapedRun = findRun(L"CODE_PLAN");
    REQUIRE(escapedRun != nullptr);
    const std::vector<std::size_t> escapedMap = mapRenderedTextToSource(inlineSource,
        escapedRun->sourceStart, escapedRun->sourceEnd, escapedRun->text);
    REQUIRE(escapedMap.size() == escapedRun->text.size() + 1);
    const std::size_t escapedAt = escapedRun->text.find(L"CODE_PLAN");
    REQUIRE(escapedAt != std::wstring::npos);
    CHECK(std::wstring(escapedRun->text.begin() + escapedAt,
        escapedRun->text.begin() + escapedAt + 9) == L"CODE_PLAN");
    CHECK(inlineSource[escapedMap[escapedAt + 4]] == '_');
    CHECK(inlineSource[escapedMap[escapedAt + 5]] == 'P');

    // 软换行 + 引用前缀合并 Run：两行文字都能定位到各自源行。
    const std::string quoteSource = "> 引用第一行\n> 引用第二行\n";
    const PreviewDocument quoteDoc = buildMarkdownPreview(quoteSource);
    const PreviewLine* quoteLine = nullptr;
    for (const PreviewLine& line : quoteDoc.lines)
    {
        if (line.style == PreviewLineStyle::QUOTE && !line.runs.empty()
            && line.runs.back().text.find(L"引用第一行 引用第二行") != std::wstring::npos)
        {
            quoteLine = &line;
            break;
        }
    }
    REQUIRE(quoteLine != nullptr);
    const PreviewRun& quoteRun = quoteLine->runs.back();
    const std::vector<std::size_t> quoteMap = mapRenderedTextToSource(quoteSource,
        quoteRun.sourceStart, quoteRun.sourceEnd, quoteRun.text);
    const std::size_t secondLineAt = quoteRun.text.find(L"引用第二行");
    REQUIRE(secondLineAt != std::wstring::npos);
    CHECK(quoteMap[secondLineAt] == quoteSource.rfind("引用第二行"));

    // 无前缀的软换行段落同样把渲染空格映射到换行符，第二行文字定位到第二行源码。
    const std::string softSource = "这是第一行软换行\n这是第二行软换行\n";
    const PreviewDocument softDoc = buildMarkdownPreview(softSource);
    const PreviewRun* softRun = nullptr;
    for (const PreviewLine& line : softDoc.lines)
    {
        if (line.style != PreviewLineStyle::PARAGRAPH)
        {
            continue;
        }
        for (const PreviewRun& run : line.runs)
        {
            if (run.text.find(L"这是第一行软换行 这是第二行软换行") != std::wstring::npos)
            {
                softRun = &run;
                break;
            }
        }
        if (softRun != nullptr)
        {
            break;
        }
    }
    REQUIRE(softRun != nullptr);
    const std::vector<std::size_t> softMap = mapRenderedTextToSource(softSource,
        softRun->sourceStart, softRun->sourceEnd, softRun->text);
    const std::size_t softSecondAt = softRun->text.find(L"这是第二行");
    REQUIRE(softSecondAt != std::wstring::npos);
    CHECK(softMap[softSecondAt] == softSource.rfind("这是第二行"));
    const MarkdownInlineEditSpan softFirstSpan = findMarkdownInlineEditSpanAt(softSource, 0);
    REQUIRE(softFirstSpan.valid);
    CHECK(softSource.substr(softFirstSpan.start, softFirstSpan.end - softFirstSpan.start)
        == "这是第一行软换行");
    const MarkdownInlineEditSpan softSecondSpan = findMarkdownInlineEditSpanAt(softSource,
        softSource.rfind("这是第二行"));
    REQUIRE(softSecondSpan.valid);
    CHECK(softSource.substr(softSecondSpan.start, softSecondSpan.end - softSecondSpan.start)
        == "这是第二行软换行");

    // 点击定位：普通文本只返回当前行内容范围。
    const std::string line = "第一段第一行\n第一段第二行\n";
    const MarkdownInlineEditSpan firstLineSpan = findMarkdownInlineEditSpanAt(line, 2);
    REQUIRE(firstLineSpan.valid);
    CHECK(firstLineSpan.kind == MarkdownInlineEditKind::PLAIN);
    CHECK(line.substr(firstLineSpan.start, firstLineSpan.end - firstLineSpan.start)
        == "第一段第一行");
    const std::size_t secondLineOffset = line.find("段第二");
    const MarkdownInlineEditSpan secondLineSpan = findMarkdownInlineEditSpanAt(line,
        secondLineOffset);
    REQUIRE(secondLineSpan.valid);
    CHECK(line.substr(secondLineSpan.start, secondLineSpan.end - secondLineSpan.start)
        == "第一段第二行");

    const std::string rich =
        "前 **粗体** 中 ==高亮== 后 [链接](https://example.com \"标题\") 与 `代码` "
        "和 <span style=\"color:#ff0000\">红字</span> 及 ~~删除~~ 和 *斜体*。\n";
    const auto spanAtText = [&rich](const std::string& token)
    {
        const std::size_t offset = rich.find(token);
        REQUIRE(offset != std::string::npos);
        return findMarkdownInlineEditSpanAt(rich, offset);
    };
    const auto spanText = [&rich](const MarkdownInlineEditSpan& span)
    {
        return span.start == std::string::npos ? std::string()
            : rich.substr(span.start, span.end - span.start);
    };

    const MarkdownInlineEditSpan plainSpan = spanAtText("中 ");
    REQUIRE(plainSpan.valid);
    CHECK(plainSpan.kind == MarkdownInlineEditKind::PLAIN);
    CHECK(spanText(plainSpan) == "中");

    const MarkdownInlineEditSpan boldSpan = spanAtText("粗体");
    REQUIRE(boldSpan.valid);
    CHECK(boldSpan.kind == MarkdownInlineEditKind::STRONG);
    CHECK(spanText(boldSpan) == "**粗体**");

    const MarkdownInlineEditSpan highlightSpan = spanAtText("高亮");
    REQUIRE(highlightSpan.valid);
    CHECK(highlightSpan.kind == MarkdownInlineEditKind::HIGHLIGHT);
    CHECK(spanText(highlightSpan) == "==高亮==");

    const MarkdownInlineEditSpan linkSpan = spanAtText("链接");
    REQUIRE(linkSpan.valid);
    CHECK(linkSpan.kind == MarkdownInlineEditKind::LINK);
    CHECK(spanText(linkSpan) == "[链接](https://example.com \"标题\")");

    const MarkdownInlineEditSpan codeSpan = spanAtText("代码");
    REQUIRE(codeSpan.valid);
    CHECK(codeSpan.kind == MarkdownInlineEditKind::CODE);
    CHECK(spanText(codeSpan) == "`代码`");

    const MarkdownInlineEditSpan colorSpan = spanAtText("红字");
    REQUIRE(colorSpan.valid);
    CHECK(colorSpan.kind == MarkdownInlineEditKind::TEXT_COLOR);
    CHECK(spanText(colorSpan) == "<span style=\"color:#ff0000\">红字</span>");

    const MarkdownInlineEditSpan strikeSpan = spanAtText("删除");
    REQUIRE(strikeSpan.valid);
    CHECK(strikeSpan.kind == MarkdownInlineEditKind::STRIKETHROUGH);
    CHECK(spanText(strikeSpan) == "~~删除~~");

    const MarkdownInlineEditSpan emSpan = spanAtText("斜体");
    REQUIRE(emSpan.valid);
    CHECK(emSpan.kind == MarkdownInlineEditKind::EMPHASIS);
    CHECK(spanText(emSpan) == "*斜体*");

    // 嵌套：高亮内点击返回高亮，粗体其他部分点击返回整个粗体区间。
    const std::string nested = "前 **粗体 ==高亮== 粗体** 后\n";
    const MarkdownInlineEditSpan nestedHighlight = findMarkdownInlineEditSpanAt(nested,
        nested.find("高亮"));
    REQUIRE(nestedHighlight.valid);
    CHECK(nestedHighlight.kind == MarkdownInlineEditKind::HIGHLIGHT);
    CHECK(nested.substr(nestedHighlight.start,
        nestedHighlight.end - nestedHighlight.start) == "==高亮==");
    const MarkdownInlineEditSpan nestedBold = findMarkdownInlineEditSpanAt(nested, 4);
    REQUIRE(nestedBold.valid);
    CHECK(nestedBold.kind == MarkdownInlineEditKind::STRONG);
    CHECK(nested.substr(nestedBold.start, nestedBold.end - nestedBold.start)
        == "**粗体 ==高亮== 粗体**");
    // 链接内粗体：点击粗体只切换粗体，点击普通链接文字切换整个链接。
    const std::string linkedBold = "[普通 **粗体** 链接](https://example.com)\n";
    const MarkdownInlineEditSpan innerBold = findMarkdownInlineEditSpanAt(linkedBold,
        linkedBold.find("粗体"));
    REQUIRE(innerBold.valid);
    CHECK(linkedBold.substr(innerBold.start, innerBold.end - innerBold.start) == "**粗体**");
    const MarkdownInlineEditSpan outerLink = findMarkdownInlineEditSpanAt(linkedBold,
        linkedBold.find("普通"));
    REQUIRE(outerLink.valid);
    CHECK(outerLink.kind == MarkdownInlineEditKind::LINK);
    CHECK(linkedBold.substr(outerLink.start, outerLink.end - outerLink.start)
        == "[普通 **粗体** 链接](https://example.com)");

    // 块级前缀不纳入编辑片段；标题、列表、引用只在正文范围内定位。
    const std::string prefixed = "# 标题 ==高亮==\n\n- [x] 列表 **粗体**\n\n> 引用 `代码`\n";
    const MarkdownInlineEditSpan headingSpan = findMarkdownInlineEditSpanAt(prefixed,
        prefixed.find("标题"));
    REQUIRE(headingSpan.valid);
    CHECK(prefixed.substr(headingSpan.start, headingSpan.end - headingSpan.start) == "标题");
    const MarkdownInlineEditSpan taskSpan = findMarkdownInlineEditSpanAt(prefixed,
        prefixed.find("列表"));
    REQUIRE(taskSpan.valid);
    CHECK(prefixed.substr(taskSpan.start, taskSpan.end - taskSpan.start) == "列表");
    const MarkdownInlineEditSpan quoteSpan = findMarkdownInlineEditSpanAt(prefixed,
        prefixed.find("引用"));
    REQUIRE(quoteSpan.valid);
    CHECK(prefixed.substr(quoteSpan.start, quoteSpan.end - quoteSpan.start) == "引用");
    CHECK_FALSE(findMarkdownInlineEditSpanAt(prefixed, prefixed.find("- [x]")).valid);

    // 转义标记符按普通文本处理。
    const std::string escaped = "字面 \\*星号\\* 与 ==高亮==\n";
    const MarkdownInlineEditSpan escapedSpan = findMarkdownInlineEditSpanAt(escaped,
        escaped.find("星号"));
    REQUIRE(escapedSpan.valid);
    CHECK(escapedSpan.kind == MarkdownInlineEditKind::PLAIN);
    CHECK(escaped.substr(escapedSpan.start, escapedSpan.end - escapedSpan.start)
        == "字面 \\*星号\\* 与");
}

TEST_CASE("预览行内编辑按命中字形展开，普通正文限于原折行", "[markdown][inline-edit]")
{
    using namespace easypad;
    std::size_t caret = 0;
    const std::string source = "前文==高亮==[链接](https://example.org/abc)正文继续\r\n";
    const auto plain = resolveMarkdownInlineEdit(source, 0, 6, L"前文", 1, 2, caret);
    REQUIRE(plain.valid);
    CHECK(plain.kind == MarkdownInlineEditKind::PLAIN);
    CHECK(plain.end == 6);
    CHECK(caret == 6);
    const auto highlight = resolveMarkdownInlineEdit(source, 8, 14, L"高亮", 1, 2, caret);
    REQUIRE(highlight.valid);
    CHECK(highlight.kind == MarkdownInlineEditKind::HIGHLIGHT);
    CHECK(source.substr(highlight.start, highlight.end - highlight.start) == "==高亮==");
    CHECK(caret == 14);
    const auto label = source.find("链接");
    const auto link = resolveMarkdownInlineEdit(source, label, label + 6, L"链接", 0, 1, caret);
    REQUIRE(link.valid);
    CHECK(link.kind == MarkdownInlineEditKind::LINK);
    CHECK(source.substr(link.start, link.end - link.start) == "[链接](https://example.org/abc)");
    const auto second = source.find("继续");
    const auto wrapped = resolveMarkdownInlineEdit(source, second, second + 6, L"继续", 0, 1, caret);
    REQUIRE(wrapped.valid);
    CHECK(wrapped.start == second);
    CHECK(wrapped.end == source.size() - 2);
    CHECK(caret == second + 3);
    CHECK_FALSE(resolveMarkdownInlineEdit(source, second, second + 6, L"继续", 2, 2, caret).valid);

    const std::string quote = "> > 引用 ==重点== 与正文";
    const auto prefix = resolveMarkdownInlineEdit(quote, 4, 11, L"引用 ", 0, 1, caret);
    REQUIRE(prefix.valid);
    CHECK(prefix.kind == MarkdownInlineEditKind::QUOTE);
    CHECK(quote.substr(prefix.start, prefix.end - prefix.start) == "> > 引用");
    const auto at = quote.find("重点");
    const auto nested = resolveMarkdownInlineEdit(quote, at, at + 6, L"重点", 0, 0, caret);
    REQUIRE(nested.valid);
    CHECK(nested.kind == MarkdownInlineEditKind::HIGHLIGHT);
    CHECK(nested.start == at - 2);

    const std::string soft = "第一行\r\n第二行";
    CHECK_FALSE(resolveMarkdownInlineEdit(soft, 0, soft.size(), L"第一行 第二行", 3, 3, caret).valid);
    const auto next = resolveMarkdownInlineEdit(soft, 0, soft.size(), L"第一行 第二行", 4, 5, caret);
    REQUIRE(next.valid);
    CHECK(next.start == soft.find("第二行"));
    CHECK(next.end == soft.size());

    const std::string escaped = "前\\*正文\\*后";
    const auto literal = resolveMarkdownInlineEdit(escaped, 0, escaped.size(), L"前*正文*后", 2, 3, caret);
    REQUIRE(literal.valid);
    CHECK(escaped.substr(literal.start, literal.end - literal.start) == "*正文");
    CHECK(caret == escaped.find("文"));
}

TEST_CASE("第三级及更深层级的无序列表可进入实时行内编辑", "[markdown][wysiwyg]")
{
    using namespace easypad;

    const std::string markdown = "- 一级\n  - 二级\n    - 三级\n      - 四级\n";
    const std::size_t third = markdown.find("三级");
    REQUIRE(third != std::string::npos);
    const MarkdownEditableLine thirdLine = findEditableMarkdownLineAt(markdown, third);
    REQUIRE(thirdLine.valid);
    CHECK(thirdLine.kind == MarkdownEditBlockKind::LIST);
    CHECK(thirdLine.prefix == "    - ");
    CHECK(markdown.substr(thirdLine.contentStart, thirdLine.lineEnd - thirdLine.contentStart)
        == "三级");
    const MarkdownInlineEditSpan thirdSpan = findMarkdownInlineEditSpanAt(markdown, third);
    REQUIRE(thirdSpan.valid);
    CHECK(thirdSpan.kind == MarkdownInlineEditKind::PLAIN);
    CHECK(markdown.substr(thirdSpan.start, thirdSpan.end - thirdSpan.start) == "三级");

    const std::size_t fourth = markdown.find("四级");
    REQUIRE(fourth != std::string::npos);
    const MarkdownEditableLine fourthLine = findEditableMarkdownLineAt(markdown, fourth);
    REQUIRE(fourthLine.valid);
    CHECK(fourthLine.kind == MarkdownEditBlockKind::LIST);
    CHECK(fourthLine.prefix == "      - ");

    // 空白行分隔的更深层级列表项仍属于列表；顶层 4 空格缩进的列表样式文本仍按缩进代码块处理。
    const std::string spaced = "- 一级\n  - 二级\n\n    - 三级\n";
    const MarkdownEditableLine spacedThird = findEditableMarkdownLineAt(spaced,
        spaced.find("三级"));
    REQUIRE(spacedThird.valid);
    CHECK(spacedThird.kind == MarkdownEditBlockKind::LIST);

    const std::string code = "    - 不是列表\n";
    const std::size_t codeOffset = code.find("- 不是");
    CHECK_FALSE(findEditableMarkdownLineAt(code, codeOffset).valid);
    CHECK(findEditableMarkdownBlockAt(code, codeOffset).kind == MarkdownEditBlockKind::CODE);
}

TEST_CASE("转义和软换行后的高亮保持原始字节范围", "[markdown][inline-edit]")
{
    using namespace easypad;
    const std::string source = "前\\*文\r\n继续 ==高亮== 后文😀\n";
    const auto preview = buildMarkdownPreview(source);
    REQUIRE_FALSE(preview.lines.empty());
    bool found = false;
    for (const auto& run : preview.lines.front().runs)
    {
        if (run.style.highlight)
        {
            found = true;
            REQUIRE(run.sourceStart == source.find("高亮"));
            CHECK(run.sourceEnd == run.sourceStart + 6);
        }
    }
    CHECK(found);
    const std::string emoji = "a😀文";
    const auto map = mapRenderedTextToSource(emoji, 0, emoji.size(), L"a😀文");
    CHECK(map.back() == emoji.size());
    CHECK(map[3] == emoji.find("文"));
}

TEST_CASE("预览脚注编号独立映射到对应的引用标签", "[markdown][inline-edit]")
{
    using namespace easypad;
    const std::string source = "正文[^first][^second]结束\n\n[^first]: 甲\n[^second]: 乙\n";
    const auto preview = buildMarkdownPreview(source);
    REQUIRE_FALSE(preview.lines.empty());
    std::vector<std::string> labels;
    for (const auto& run : preview.lines.front().runs)
    {
        if (!run.style.footnoteRef) continue;
        REQUIRE(run.sourceStart < run.sourceEnd);
        REQUIRE(run.sourceEnd <= source.size());
        const auto span = findMarkdownInlineEditSpanAt(source, run.sourceStart);
        REQUIRE(span.valid);
        CHECK(span.kind == MarkdownInlineEditKind::FOOTNOTE_REF);
        labels.push_back(source.substr(span.start, span.end - span.start));
    }
    REQUIRE(labels.size() == 2);
    CHECK(labels[0] == "[^first]");
    CHECK(labels[1] == "[^second]");
}

TEST_CASE("Markdown 预览行首退格：整行合并到上一行末尾的范围规划", "[markdown][wysiwyg]")
{
    using namespace easypad;

    const std::string markdown = "第一行\n第二行\n\n第三行\n";
    const std::size_t secondStart = markdown.find("第二行");
    const std::size_t secondEnd = secondStart + std::string("第二行").size();
    const MarkdownPreviousLineJoin join = findMarkdownPreviousLineJoin(markdown,
        secondStart, secondEnd);
    REQUIRE(join.valid);
    CHECK(join.from == markdown.find("第一行") + std::string("第一行").size());
    CHECK(join.to == secondEnd);
    CHECK(join.caret == join.from);
    const std::string merged = markdown.substr(0, join.from) + markdown.substr(join.to);
    CHECK(merged == "第一行\n\n第三行\n");

    // 第一行前面没有上一行，不能继续向上合并。
    CHECK_FALSE(findMarkdownPreviousLineJoin(markdown, 0,
        markdown.find('\n')).valid);
    // 片段只覆盖行内部分内容（同一行后面还有粗体等）时不能整行合并。
    const std::string mixed = "第一行\n前 **粗体** 后\n";
    const std::size_t mixedContent = findEditableMarkdownLineAt(mixed, mixed.find("前")).contentStart;
    const std::size_t prefixEnd = mixed.find(" **粗体**");
    CHECK_FALSE(findMarkdownPreviousLineJoin(mixed, mixedContent, prefixEnd).valid);
    // 行尾空白可随整行一起清除，合并范围覆盖到当前行尾。
    const std::string trailing = "第一行\n第二行   \n";
    const std::size_t trailingStart = trailing.find("第二行");
    const MarkdownPreviousLineJoin withSpaces = findMarkdownPreviousLineJoin(trailing,
        trailingStart, trailingStart + std::string("第二行").size());
    REQUIRE(withSpaces.valid);
    CHECK(withSpaces.to == trailingStart + std::string("第二行   ").size());
    // CRLF 文档删除 \r\n 与当前行，只留下上一行及其后的换行。
    const std::string crlf = "a\r\nb\r\n";
    const MarkdownPreviousLineJoin crlfJoin = findMarkdownPreviousLineJoin(crlf, 3, 4);
    REQUIRE(crlfJoin.valid);
    CHECK(crlfJoin.from == 1);
    CHECK(crlfJoin.to == 4);
    CHECK(crlfJoin.caret == 1);
    CHECK(crlf.substr(0, crlfJoin.from) + crlf.substr(crlfJoin.to) == "a\r\n");
    // 带块级前缀的列表行：从正文起点到行尾可整行合并，前缀随行一起移除。
    const std::string list = "上一行\n- 项目\n";
    const std::size_t itemStart = list.find("项目");
    const MarkdownEditableLine itemLine = findEditableMarkdownLineAt(list, itemStart);
    REQUIRE(itemLine.valid);
    const MarkdownPreviousLineJoin listJoin = findMarkdownPreviousLineJoin(list,
        itemStart, itemLine.lineEnd);
    REQUIRE(listJoin.valid);
    CHECK((list.substr(0, listJoin.from) + list.substr(listJoin.to)) == "上一行\n");
}

TEST_CASE("Live Markdown waits for complete inline delimiters", "[markdown][inline-edit]")
{
    using namespace easypad;
    CHECK(endsWithCompletedMarkdownSpan("中文 ==高亮=="));
    CHECK(endsWithCompletedMarkdownSpan("# **标题**"));
    CHECK(endsWithCompletedMarkdownSpan("[链接](https://example.com)"));
    CHECK(endsWithCompletedMarkdownSpan("`code`"));
    CHECK_FALSE(endsWithCompletedMarkdownSpan("**粗体*"));
    CHECK_FALSE(endsWithCompletedMarkdownSpan("==高亮="));
    CHECK_FALSE(endsWithCompletedMarkdownSpan("[链接](https://example.com"));
    CHECK_FALSE(endsWithCompletedMarkdownSpan("普通文字"));
}

TEST_CASE("Markdown 仅标记行：识别、行内编辑定位与预览占位", "[markdown][wysiwyg]")
{
    using namespace easypad;

    // 仅含标记符号（无正文）的行：引用、标题、无序 / 有序 / 任务列表符号。
    for (const char* line : { "-", "- ", "-   ", "*", "* ", "+", "+ ", "  - ", "\t- ",
        "1.", "1. ", "1)", "12. ", "- [ ]", "- [ ] ", "- [x] ", "- [X] ", ">", "> ",
        ">>", "> > ", "#", "# ", "##", "### ", " # " })
    {
        INFO("line = " << line);
        CHECK(isMarkdownMarkerOnlyLine(line));
    }
    for (const char* line : { "", "   ", "---", "***", "___", "- 项目", "1. 项目",
        "> 引用", "# 标题", "1.2", "- [ ]x", "#######", "普通文本", "- -", "#标签" })
    {
        INFO("line = " << line);
        CHECK_FALSE(isMarkdownMarkerOnlyLine(line));
    }

    // 仅标记行可定位到可编辑行：前缀保留，正文起点即行末（最后一个内容位置）。
    const std::string bullet = "- \n";
    const MarkdownEditableLine bulletLine = findEditableMarkdownLineAt(bullet, 0);
    REQUIRE(bulletLine.valid);
    CHECK(bulletLine.kind == MarkdownEditBlockKind::LIST);
    CHECK(bulletLine.prefix == "- ");
    CHECK(bulletLine.contentStart == 2);
    CHECK(bulletLine.lineEnd == 2);

    const std::string ordered = "1. \n";
    const MarkdownEditableLine orderedLine = findEditableMarkdownLineAt(ordered, 0);
    REQUIRE(orderedLine.valid);
    CHECK(orderedLine.prefix == "1. ");
    CHECK(orderedLine.contentStart == orderedLine.lineEnd);

    const std::string task = "- [ ] \n";
    const MarkdownEditableLine taskLine = findEditableMarkdownLineAt(task, 0);
    REQUIRE(taskLine.valid);
    CHECK(taskLine.prefix == "- [ ] ");
    CHECK(taskLine.contentStart == taskLine.lineEnd);

    const std::string dashOnly = "-\n";
    const MarkdownEditableLine dashLine = findEditableMarkdownLineAt(dashOnly, 0);
    REQUIRE(dashLine.valid);
    CHECK(dashLine.prefix.empty());
    CHECK(dashLine.lineStart == 0);
    CHECK(dashLine.lineEnd == 1);

    const std::string quoteOnly = ">\n";
    const MarkdownEditableLine quoteLine = findEditableMarkdownLineAt(quoteOnly, 0);
    REQUIRE(quoteLine.valid);
    CHECK(quoteLine.kind == MarkdownEditBlockKind::QUOTE);
    CHECK(quoteLine.prefix == ">");
    CHECK(quoteLine.contentStart == 1);

    const std::string headingOnly = "#\n";
    const MarkdownEditableLine headingLine = findEditableMarkdownLineAt(headingOnly, 0);
    REQUIRE(headingLine.valid);
    CHECK(headingLine.kind == MarkdownEditBlockKind::HEADING);
    CHECK(headingLine.prefix == "#");
    CHECK(headingLine.contentStart == 1);

    // 预览保留仅标记行占位，点击预览行能映射回该行行首而不是文档末尾。
    MarkdownRenderOptions options;
    options.preserveLineBreaks = true;
    const std::string mixed = ">\n第三行\n";
    const PreviewDocument quoteDoc = buildMarkdownPreview(mixed, options);
    REQUIRE(quoteDoc.lines.size() >= 2);
    CHECK(quoteDoc.lines[0].sourceStart == 0);
    CHECK(quoteDoc.lines[1].sourceStart == mixed.find("第三行"));

    const PreviewDocument quoteBlankDoc = buildMarkdownPreview(">\n\n第三行\n", options);
    REQUIRE(quoteBlankDoc.lines.size() >= 3);
    CHECK(quoteBlankDoc.lines[0].sourceStart == 0);   // ">" 占位行
    CHECK(quoteBlankDoc.lines[1].sourceStart == 2);   // 空行
    CHECK(quoteBlankDoc.lines[2].sourceStart == 3);   // 第三行

    const PreviewDocument noNewlineDoc = buildMarkdownPreview("- ", options);
    REQUIRE_FALSE(noNewlineDoc.lines.empty());
    CHECK(noNewlineDoc.lines[0].sourceStart == 0);

    const PreviewDocument dashDoc = buildMarkdownPreview("-\n", options);
    REQUIRE(dashDoc.lines.size() >= 2);
    CHECK(dashDoc.lines[0].sourceStart == 0);         // "-" 占位行
    CHECK(dashDoc.lines[1].sourceStart == 2);         // 末尾空行

    const PreviewDocument quoteOnlyDoc = buildMarkdownPreview(">\n", options);
    REQUIRE(quoteOnlyDoc.lines.size() >= 2);
    CHECK(quoteOnlyDoc.lines[0].sourceStart == 0);
    CHECK(quoteOnlyDoc.lines[1].sourceStart == 2);
}

TEST_CASE("Markdown 预览表格选区复制：保持行列结构与渲染文本", "[markdown][table]")
{
    using namespace easypad;

    const std::string md =
        "| A | **B** | C |\n| --- | --- | --- |\n| 1 | [链接](https://example.com) | 3 |\n";
    const PreviewDocument doc = buildMarkdownPreview(md);
    REQUIRE(doc.tables.size() == 1);
    const PreviewTableGrid& table = doc.tables[0];
    REQUIRE(table.rowCount == 2);
    REQUIRE(table.columnCount == 3);
    CHECK(buildPreviewTableCopyText(table, 0, 1, 0, 2) == L"A\tB\tC\r\n1\t链接\t3");
    CHECK(buildPreviewTableCopyText(table, 0, 0, 1, 1) == L"B");
    CHECK(buildPreviewTableCopyText(table, 0, 1, 1, 1) == L"B\r\n链接");
    CHECK(buildPreviewTableCopyText(table, 1, 1, 0, 2) == L"1\t链接\t3");
    CHECK(buildPreviewTableCopyText(table, 0, 1, 0, 0) == L"A\r\n1");
    CHECK(buildPreviewTableCopyText(table, -1, 99, -1, 99) == L"A\tB\tC\r\n1\t链接\t3");
    CHECK(buildPreviewTableCopyText(table, 1, 0, 0, 0).empty());

    // 合并单元格被覆盖槽位留空占位，保持行列对齐。
    PreviewTableGrid merged;
    merged.rowCount = 2;
    merged.columnCount = 2;
    merged.cells.resize(4);
    const auto setCell = [&merged](int r, int c, const std::wstring& text, bool covered)
    {
        PreviewTableCell cell;
        cell.covered = covered;
        if (!covered)
        {
            PreviewRun run;
            run.text = text;
            cell.runs.push_back(std::move(run));
        }
        merged.cells[static_cast<std::size_t>(r) * 2 + static_cast<std::size_t>(c)] = cell;
    };
    setCell(0, 0, L"合并", false);
    merged.cells[0].hspan = 2;
    setCell(0, 1, L"", true);
    setCell(1, 0, L"X", false);
    setCell(1, 1, L"Y", false);
    CHECK(buildPreviewTableCopyText(merged, 0, 1, 0, 1) == L"合并\t\r\nX\tY");
    CHECK(buildPreviewTableCopyText(merged, 0, 0, 0, 0) == L"合并");

    PreviewTableGrid empty;
    CHECK(buildPreviewTableCopyText(empty, 0, 0, 0, 0).empty());
}

