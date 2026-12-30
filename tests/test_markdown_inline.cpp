#include "test_support.hpp"

TEST_CASE("Markdown 删除线：嵌套、单/双波浪线、转义、未闭合与代码隔离", "[markdown][inline]")
{
    using namespace easypad;

    const std::string markdown =
        "~~删除~~ 与 ~~**粗体** *斜体*~~ 以及 `~~代码内~~`\n\n"
        "单个 ~非删除~、\\~\\~转义\\~\\~ 与 ~~未闭合\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(document.lines.size() >= 2);

    bool strikeDelete = false;
    bool strongStrike = false;
    bool emphasisStrike = false;
    bool codeNoStrike = false;
    for (const PreviewRun& run : document.lines[0].runs)
    {
        if (run.style.strikethrough && run.text.find(L"删除") != std::wstring::npos)
        {
            strikeDelete = true;
        }
        if (run.style.strikethrough && run.style.strong
            && run.text.find(L"粗体") != std::wstring::npos)
        {
            strongStrike = true;
        }
        if (run.style.strikethrough && run.style.emphasis
            && run.text.find(L"斜体") != std::wstring::npos)
        {
            emphasisStrike = true;
        }
        if (run.style.code && run.text == L"~~代码内~~" && !run.style.strikethrough)
        {
            codeNoStrike = true;
        }
    }
    CHECK(strikeDelete);
    CHECK(strongStrike);
    CHECK(emphasisStrike);
    CHECK(codeNoStrike);

    std::wstring plain;
    bool singleTildeStrike = false;
    bool escapedStrike = false;
    bool unclosedFound = false;
    bool unclosedStrike = false;
    for (const PreviewRun& run : document.lines[2].runs)
    {
        plain += run.text;
        if (run.style.strikethrough && run.text.find(L"非删除") != std::wstring::npos)
        {
            singleTildeStrike = true;
        }
        if (run.style.strikethrough && run.text.find(L"转义") != std::wstring::npos)
        {
            escapedStrike = true;
        }
        if (run.text.find(L"未闭合") != std::wstring::npos)
        {
            unclosedFound = true;
            unclosedStrike = unclosedStrike || run.style.strikethrough;
        }
    }
    CHECK(singleTildeStrike);
    CHECK_FALSE(escapedStrike);
    CHECK(plain.find(L"~~转义~~") != std::wstring::npos);
    CHECK(unclosedFound);
    CHECK(plain.find(L"~~未闭合") != std::wstring::npos);
    CHECK_FALSE(unclosedStrike);
}

TEST_CASE("Markdown 行内代码：多反引号、嵌套、表格与未闭合回退", "[markdown][inline]")
{
    using namespace easypad;

    const std::string markdown =
        "`code` 与 ``a ` b`` 与 **`粗体内代码`**\n\n"
        "| 名称 | 值 |\n"
        "| --- | --- |\n"
        "| `x` | **`y`** |\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE_FALSE(document.lines.empty());

    bool simpleCode = false;
    bool doubleBacktick = false;
    bool strongCode = false;
    for (const PreviewRun& run : document.lines[0].runs)
    {
        if (run.style.code && !run.style.strong && run.text == L"code")
        {
            simpleCode = true;
        }
        if (run.style.code && run.text == L"a ` b")
        {
            doubleBacktick = true;
        }
        if (run.style.code && run.style.strong && run.text == L"粗体内代码")
        {
            strongCode = true;
        }
    }
    CHECK(simpleCode);
    CHECK(doubleBacktick);
    CHECK(strongCode);

    const PreviewDocument unclosed = buildMarkdownPreview("未闭合 `code 与文本\n");
    REQUIRE(unclosed.lines.size() == 1);
    std::wstring unclosedPlain;
    bool unclosedHasCode = false;
    for (const PreviewRun& run : unclosed.lines[0].runs)
    {
        unclosedPlain += run.text;
        unclosedHasCode = unclosedHasCode || run.style.code;
    }
    CHECK(unclosedPlain.find(L"`code") != std::wstring::npos);
    CHECK_FALSE(unclosedHasCode);

    const PreviewDocument escaped = buildMarkdownPreview("\\`转义\\` 与 \\`\\`\n");
    REQUIRE(escaped.lines.size() == 1);
    std::wstring escapedPlain;
    bool escapedHasCode = false;
    for (const PreviewRun& run : escaped.lines[0].runs)
    {
        escapedPlain += run.text;
        escapedHasCode = escapedHasCode || run.style.code;
    }
    CHECK(escapedPlain.find(L"`转义`") != std::wstring::npos);
    CHECK(escapedPlain.find(L"``") != std::wstring::npos);
    CHECK_FALSE(escapedHasCode);

    REQUIRE(document.tables.size() == 1);
    REQUIRE(document.tables[0].cells.size() >= 4);
    const PreviewTableCell& firstCell = document.tables[0].cells[2];
    const PreviewTableCell& secondCell = document.tables[0].cells[3];
    bool tableCode = false;
    bool tableStrongCode = false;
    for (const PreviewRun& run : firstCell.runs)
    {
        tableCode = tableCode || (run.style.code && run.text == L"x");
    }
    for (const PreviewRun& run : secondCell.runs)
    {
        tableStrongCode = tableStrongCode
            || (run.style.code && run.style.strong && run.text == L"y");
    }
    CHECK(tableCode);
    CHECK(tableStrongCode);
}

TEST_CASE("Markdown 链接：目标地址、标题、自动链接、引用与表格", "[markdown][link]")
{
    using namespace easypad;

    const std::string markdown =
        "[链接](https://example.com/path?x=1&y=2 \"标题\") 与 "
        "[**粗体** `code`](https://example.com/nested)\n\n"
        "自动链接 <https://example.com/a?b=1&c=2> 与 <user@example.com> 与 "
        "[引用][ref] 与 [空]() 与 \\[不是链接\\](https://example.com/x)\n\n"
        "[ref]: https://example.com/ref \"参考标题\"\n\n"
        "| 单元格 |\n"
        "| --- |\n"
        "| [表内链接](https://example.com/table) |\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);

    bool titledLink = false;
    bool nestedStrongLink = false;
    bool nestedCodeLink = false;
    for (const PreviewRun& run : document.lines[0].runs)
    {
        if (run.style.link && run.text == L"链接"
            && run.linkUrl == L"https://example.com/path?x=1&y=2"
            && run.linkTitle == L"标题")
        {
            titledLink = true;
        }
        if (run.style.link && run.style.strong && run.text == L"粗体"
            && run.linkUrl == L"https://example.com/nested")
        {
            nestedStrongLink = true;
        }
        if (run.style.link && run.style.code && run.text == L"code"
            && run.linkUrl == L"https://example.com/nested")
        {
            nestedCodeLink = true;
        }
    }
    CHECK(titledLink);
    CHECK(nestedStrongLink);
    CHECK(nestedCodeLink);

    bool autoLink = false;
    bool mailLink = false;
    bool referenceLink = false;
    bool emptyTarget = false;
    bool escapedNotLink = false;
    std::wstring plain;
    for (const PreviewRun& run : document.lines[2].runs)
    {
        plain += run.text;
        if (run.style.link && run.text == L"https://example.com/a?b=1&c=2"
            && run.linkUrl == L"https://example.com/a?b=1&c=2")
        {
            autoLink = true;
        }
        if (run.style.link && run.text == L"user@example.com"
            && run.linkUrl == L"mailto:user@example.com")
        {
            mailLink = true;
        }
        if (run.style.link && run.text == L"引用"
            && run.linkUrl == L"https://example.com/ref"
            && run.linkTitle == L"参考标题")
        {
            referenceLink = true;
        }
        if (run.style.link && run.text == L"空" && run.linkUrl.empty())
        {
            emptyTarget = true;
        }
        if (!run.linkUrl.empty() && run.text.find(L"不是链接") != std::wstring::npos)
        {
            escapedNotLink = true;
        }
    }
    CHECK(autoLink);
    CHECK(mailLink);
    CHECK(referenceLink);
    CHECK(emptyTarget);
    CHECK_FALSE(escapedNotLink);
    CHECK(plain.find(L"[不是链接](https://example.com/x)") != std::wstring::npos);

    REQUIRE(document.tables.size() == 1);
    REQUIRE(document.tables[0].cells.size() >= 2);
    bool tableLink = false;
    for (const PreviewRun& run : document.tables[0].cells[1].runs)
    {
        tableLink = tableLink || (run.style.link && run.text == L"表内链接"
            && run.linkUrl == L"https://example.com/table");
    }
    CHECK(tableLink);
}

TEST_CASE("Markdown 脚注：引用编号、定义区、重复引用与边界", "[markdown][footnote]")
{
    using namespace easypad;

    const std::string markdown =
        "正文[^note] 与重复[^note] 与第二[^2]。缺失[^missing]。\n\n"
        "[^2]: 第二个脚注，含 **粗体** 与 `code`。\n\n"
        "[^note]: 命名脚注内容，含 [链接](https://example.com/fn)。\n\n"
        "[^unused]: 未被引用。\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(document.lines.size() >= 5);

    int ref1 = 0;
    int ref2 = 0;
    int footnoteRefs = 0;
    std::wstring firstPlain;
    for (const PreviewRun& run : document.lines[0].runs)
    {
        firstPlain += run.text;
        if (run.style.footnoteRef)
        {
            ++footnoteRefs;
            if (run.text == L"[1]") ++ref1;
            if (run.text == L"[2]") ++ref2;
        }
    }
    CHECK(ref1 == 2);
    CHECK(ref2 == 1);
    CHECK(footnoteRefs == 3);
    CHECK(firstPlain.find(L"[^missing]") != std::wstring::npos);
    CHECK(firstPlain.find(L"[^note]:") == std::wstring::npos);
    CHECK(firstPlain.find(L"[3]") == std::wstring::npos);

    bool hasRule = false;
    std::vector<const PreviewLine*> definitions;
    for (const PreviewLine& line : document.lines)
    {
        hasRule = hasRule || line.style == PreviewLineStyle::HORIZONTAL_RULE;
        if (line.style == PreviewLineStyle::FOOTNOTE)
        {
            definitions.push_back(&line);
        }
    }
    CHECK(hasRule);
    REQUIRE(definitions.size() == 2);

    std::wstring def1Text;
    bool def1Label = false;
    bool def1Link = false;
    for (const PreviewRun& run : definitions[0]->runs)
    {
        def1Text += run.text;
        if (run.style.footnoteRef && run.text == L"[1] ")
        {
            def1Label = true;
        }
        if (run.style.link && run.text == L"链接"
            && run.linkUrl == L"https://example.com/fn")
        {
            def1Link = true;
        }
    }
    CHECK(def1Label);
    CHECK(def1Link);
    CHECK(def1Text.find(L"命名脚注内容") != std::wstring::npos);

    std::wstring def2Text;
    bool def2Label = false;
    bool def2Strong = false;
    bool def2Code = false;
    for (const PreviewRun& run : definitions[1]->runs)
    {
        def2Text += run.text;
        if (run.style.footnoteRef && run.text == L"[2] ")
        {
            def2Label = true;
        }
        if (run.style.strong && run.text == L"粗体")
        {
            def2Strong = true;
        }
        if (run.style.code && run.text == L"code")
        {
            def2Code = true;
        }
    }
    CHECK(def2Label);
    CHECK(def2Strong);
    CHECK(def2Code);
    CHECK(def2Text.find(L"第二个脚注") != std::wstring::npos);

    std::wstring allText;
    for (const PreviewLine& line : document.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            allText += run.text;
        }
    }
    CHECK(allText.find(L"未被引用") == std::wstring::npos);
    CHECK(allText.find(L"[^unused]") == std::wstring::npos);
}

TEST_CASE("任务列表：复选框渲染", "[markdown][tasklist]")
{
    using namespace easypad;

    const std::string markdown =
        "- [x] 已完成\n"
        "- [ ] 待办事项\n"
        "- [x] **加粗完成** 与 `行内代码`\n";
    const PreviewDocument enabled = buildMarkdownPreview(markdown);
    bool checkedBox = false;
    bool uncheckedBox = false;
    bool checkedText = false;
    bool uncheckedText = false;
    for (const PreviewLine& line : enabled.lines)
    {
        bool lineChecked = false;
        bool lineUnchecked = false;
        bool hasCheckbox = false;
        for (const PreviewRun& run : line.runs)
        {
            if (run.style.taskCheckbox && run.style.taskChecked)
            {
                checkedBox = true;
                lineChecked = true;
                hasCheckbox = true;
                CHECK(run.text.find_first_not_of(L' ') == std::wstring::npos);
                // 复选框占位需为正文留出清晰间隔（16px 方框之外至少再留一个空格宽）。
                CHECK(run.text.size() >= 6);
            }
            if (run.style.taskCheckbox && !run.style.taskChecked)
            {
                uncheckedBox = true;
                lineUnchecked = true;
                hasCheckbox = true;
                CHECK(run.text.find_first_not_of(L' ') == std::wstring::npos);
                CHECK(run.text.size() >= 6);
            }
        }
        if (!hasCheckbox)
        {
            continue;
        }
        for (const PreviewRun& run : line.runs)
        {
            if (run.style.taskCheckbox || run.style.marker)
            {
                continue;
            }
            if (lineChecked && run.text.find_first_not_of(L" \t\u3000") != std::wstring::npos)
            {
                checkedText = checkedText || run.style.strikethrough;
                CHECK(run.style.strikethrough);
            }
            if (lineUnchecked && run.text.find_first_not_of(L" \t\u3000") != std::wstring::npos)
            {
                uncheckedText = uncheckedText || run.text.size() > 0;
                CHECK_FALSE(run.style.strikethrough);
            }
        }
    }
    CHECK(checkedBox);
    CHECK(uncheckedBox);
    CHECK(checkedText);
    CHECK(uncheckedText);
}

TEST_CASE("任务列表：标记偏移与点击切换写回", "[markdown][tasklist]")
{
    using namespace easypad;

    std::string markdown = "- [ ] 待办一\n- [x] 已完成\n  - [ ] 嵌套待办\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    std::vector<std::size_t> offsets;
    for (const PreviewLine& line : document.lines)
    {
        if (line.taskMarkerOffset == std::string::npos)
        {
            continue;
        }
        REQUIRE(line.taskMarkerOffset + 1 < markdown.size());
        CHECK(markdown[line.taskMarkerOffset - 1] == '[');
        CHECK(markdown[line.taskMarkerOffset + 1] == ']');
        CHECK((markdown[line.taskMarkerOffset] == ' ' || markdown[line.taskMarkerOffset] == 'x'
            || markdown[line.taskMarkerOffset] == 'X'));
        offsets.push_back(line.taskMarkerOffset);
    }
    REQUIRE(offsets.size() == 3);
    CHECK(markdown[offsets[0]] == ' ');
    CHECK(markdown[offsets[1]] == 'x');
    CHECK(markdown[offsets[2]] == ' ');

    CHECK(toggleTaskMarkerAt(markdown, offsets[0]));
    CHECK(markdown[offsets[0]] == 'x');
    CHECK(toggleTaskMarkerAt(markdown, offsets[0]));
    CHECK(markdown[offsets[0]] == ' ');
    CHECK(toggleTaskMarkerAt(markdown, offsets[1]));
    CHECK(markdown[offsets[1]] == ' ');

    std::string upper = "- [X] 大写\n";
    const PreviewDocument upperDocument = buildMarkdownPreview(upper);
    std::size_t upperOffset = std::string::npos;
    for (const PreviewLine& line : upperDocument.lines)
    {
        if (line.taskMarkerOffset != std::string::npos)
        {
            upperOffset = line.taskMarkerOffset;
        }
    }
    REQUIRE(upperOffset != std::string::npos);
    CHECK(toggleTaskMarkerAt(upper, upperOffset));
    CHECK(upper[upperOffset] == ' ');

    std::string invalid = "- [ ] 保持\n";
    CHECK_FALSE(toggleTaskMarkerAt(invalid, invalid.size() + 10));
    CHECK_FALSE(toggleTaskMarkerAt(invalid, 0));
}

TEST_CASE("高亮写法：==文字== 基础、嵌套、未闭合与代码块隔离", "[markdown][highlight]")
{
    using namespace easypad;

    const PreviewDocument document = buildMarkdownPreview(
        "普通 ==高亮== 文字\n"
        "\n"
        "**粗体 ==内部高亮== 粗体**\n"
        "\n"
        "==**粗体高亮** 与 *斜体*==\n"
        "\n"
        "未闭合 ==保持原样\n"
        "\n"
        "a == b 不是高亮\n"
        "\n"
        "===三个等号===\n"
        "\n"
        "`==代码内不高亮==`\n"
        "\n"
        "| 列 |\n"
        "| --- |\n"
        "| ==单元格== |\n");

    REQUIRE(document.lines.size() >= 7);

    // 第 1 行：基础高亮，定界符不显示
    const PreviewLine& plainLine = document.lines[0];
    CHECK(JoinPreviewRuns(plainLine) == L"普通 高亮 文字");
    const PreviewRun* plainHighlight = FindRun(plainLine, L"高亮");
    REQUIRE(plainHighlight != nullptr);
    CHECK(plainHighlight->style.highlight);
    const PreviewRun* normalBefore = FindRun(plainLine, L"普通 ");
    REQUIRE(normalBefore != nullptr);
    CHECK_FALSE(normalBefore->style.highlight);

    // 第 2 行：**粗体 ==内部高亮== 粗体** —— 高亮与 strong 叠加
    const PreviewLine& strongLine = document.lines[2];
    const PreviewRun* innerHighlight = FindRun(strongLine, L"内部高亮");
    REQUIRE(innerHighlight != nullptr);
    CHECK(innerHighlight->style.highlight);
    CHECK(innerHighlight->style.strong);
    const PreviewRun* outerStrong = FindRun(strongLine, L"粗体 ");
    REQUIRE(outerStrong != nullptr);
    CHECK(outerStrong->style.strong);
    CHECK_FALSE(outerStrong->style.highlight);

    // 第 3 行：==**粗体高亮** 与 *斜体*== —— 高亮包裹 strong/emphasis
    const PreviewLine& nestedLine = document.lines[4];
    CHECK(JoinPreviewRuns(nestedLine) == L"粗体高亮 与 斜体");
    const PreviewRun* boldHighlight = FindRun(nestedLine, L"粗体高亮");
    REQUIRE(boldHighlight != nullptr);
    CHECK(boldHighlight->style.highlight);
    CHECK(boldHighlight->style.strong);
    const PreviewRun* italicHighlight = FindRun(nestedLine, L"斜体");
    REQUIRE(italicHighlight != nullptr);
    CHECK(italicHighlight->style.highlight);
    CHECK(italicHighlight->style.emphasis);

    // 第 4 行：未闭合 == 原样显示，不产生 highlight
    const PreviewLine& unclosedLine = document.lines[6];
    CHECK(JoinPreviewRuns(unclosedLine) == L"未闭合 ==保持原样");
    for (const PreviewRun& run : unclosedLine.runs)
    {
        CHECK_FALSE(run.style.highlight);
    }

    // 第 5 行：== 后面是空白，不是高亮
    const PreviewLine& spacedLine = document.lines[8];
    CHECK(JoinPreviewRuns(spacedLine) == L"a == b 不是高亮");
    for (const PreviewRun& run : spacedLine.runs)
    {
        CHECK_FALSE(run.style.highlight);
    }

    // 第 6 行：连续三个及以上等号不作定界符
    const PreviewLine& tripleLine = document.lines[10];
    CHECK(JoinPreviewRuns(tripleLine) == L"===三个等号===");
    for (const PreviewRun& run : tripleLine.runs)
    {
        CHECK_FALSE(run.style.highlight);
    }

    // 第 7 行：行内代码不解析 ==
    const PreviewLine& codeLine = document.lines[12];
    const PreviewRun* codeRun = FindRun(codeLine, L"==代码内不高亮==");
    REQUIRE(codeRun != nullptr);
    CHECK(codeRun->style.code);
    CHECK_FALSE(codeRun->style.highlight);

    // 表格单元格内的 ==高亮== 同样生效，且定界符不占列宽
    REQUIRE(document.tables.size() == 1);
    REQUIRE(!document.tables[0].cells.empty());
    bool tableCellHighlighted = false;
    for (const PreviewTableCell& cell : document.tables[0].cells)
    {
        for (const PreviewRun& run : cell.runs)
        {
            if (run.text == L"单元格" && run.style.highlight)
            {
                tableCellHighlighted = true;
            }
            CHECK(run.text.find(L"==") == std::wstring::npos);
        }
    }
    CHECK(tableCellHighlighted);
}

TEST_CASE("自定义文字颜色：<span style=color> 解析、嵌套与无效值回退", "[markdown][color]")
{
    using namespace easypad;

    const PreviewDocument document = buildMarkdownPreview(
        "前 <span style=\"color:#FF0000\">红色</span> 后\n"
        "\n"
        "<span style='color: blue'>蓝 <span style=\"color:#00ff00\">绿</span> 蓝</span>\n"
        "\n"
        "**<span style=\"color:#123456\">粗体着色</span>**\n"
        "\n"
        "<span>无色</span>\n"
        "\n"
        "<span style=\"color:nonsense\">无效色</span>\n"
        "\n"
        "`<span style=\"color:red\">代码</span>`\n"
        "\n"
        "==<span style=\"color:#abcdef\">高亮着色</span>==\n");

    REQUIRE(document.lines.size() >= 9);

    // 第 1 行：十六进制颜色生效，标签被剥离
    const PreviewLine& hexLine = document.lines[0];
    CHECK(JoinPreviewRuns(hexLine) == L"前 红色 后");
    const PreviewRun* redRun = FindRun(hexLine, L"红色");
    REQUIRE(redRun != nullptr);
    CHECK(redRun->style.textColor == 0xFF0000u);
    const PreviewRun* prefixRun = FindRun(hexLine, L"前 ");
    REQUIRE(prefixRun != nullptr);
    CHECK(prefixRun->style.textColor == 0u);

    // 第 2 行：命名色 + 嵌套 span（内层覆盖、退出恢复外层）
    const PreviewLine& nestedLine = document.lines[2];
    CHECK(JoinPreviewRuns(nestedLine) == L"蓝 绿 蓝");
    const PreviewRun* blueOuter = FindRun(nestedLine, L"蓝 ");
    REQUIRE(blueOuter != nullptr);
    CHECK(blueOuter->style.textColor == 0x0000FFu);
    const PreviewRun* greenInner = FindRun(nestedLine, L"绿");
    REQUIRE(greenInner != nullptr);
    CHECK(greenInner->style.textColor == 0x00FF00u);
    const PreviewRun* blueTail = FindRun(nestedLine, L" 蓝");
    REQUIRE(blueTail != nullptr);
    CHECK(blueTail->style.textColor == 0x0000FFu);

    // 第 3 行：强调样式与颜色叠加
    const PreviewLine& boldLine = document.lines[4];
    CHECK(JoinPreviewRuns(boldLine) == L"粗体着色");
    const PreviewRun* boldColored = FindRun(boldLine, L"粗体着色");
    REQUIRE(boldColored != nullptr);
    CHECK(boldColored->style.strong);
    CHECK(boldColored->style.textColor == 0x123456u);

    // 第 4 行：无 style 的 span 不产生颜色
    const PreviewLine& plainSpan = document.lines[6];
    CHECK(JoinPreviewRuns(plainSpan) == L"无色");
    const PreviewRun* plainRun = FindRun(plainSpan, L"无色");
    REQUIRE(plainRun != nullptr);
    CHECK(plainRun->style.textColor == 0u);

    // 第 5 行：无效颜色值按未指定处理，标签仍被剥离
    const PreviewLine& invalidLine = document.lines[8];
    CHECK(JoinPreviewRuns(invalidLine) == L"无效色");
    const PreviewRun* invalidRun = FindRun(invalidLine, L"无效色");
    REQUIRE(invalidRun != nullptr);
    CHECK(invalidRun->style.textColor == 0u);

    // 第 6 行：行内代码内不解析 span
    const PreviewLine& codeLine = document.lines[10];
    const PreviewRun* codeRun = FindRun(codeLine, L"<span style=\"color:red\">代码</span>");
    REQUIRE(codeRun != nullptr);
    CHECK(codeRun->style.code);
    CHECK(codeRun->style.textColor == 0u);

    // 第 7 行：高亮与颜色叠加
    const PreviewLine& mixedLine = document.lines[12];
    CHECK(JoinPreviewRuns(mixedLine) == L"高亮着色");
    const PreviewRun* mixedRun = FindRun(mixedLine, L"高亮着色");
    REQUIRE(mixedRun != nullptr);
    CHECK(mixedRun->style.highlight);
    CHECK(mixedRun->style.textColor == 0xABCDEFu);
}

TEST_CASE("Markdown 预览：连续待办项之间只夹空行占位", "[markdown][task]")
{
    using namespace easypad;

    const PreviewDocument document = buildMarkdownPreview(
        "# 待办\n\n"
        "- [x] 已完成\n"
        "- [ ] 未完成\n"
        "- [ ] 第三项\n\n"
        "- 普通列表项\n");

    std::vector<int> taskLines;
    for (int i = 0; i < static_cast<int>(document.lines.size()); ++i)
    {
        if (document.lines[static_cast<std::size_t>(i)].taskMarkerOffset != std::string::npos)
        {
            taskLines.push_back(i);
        }
    }
    REQUIRE(taskLines.size() == 3);
    for (std::size_t i = 1; i < taskLines.size(); ++i)
    {
        REQUIRE(taskLines[i] > taskLines[i - 1]);
        CHECK(document.lines[static_cast<std::size_t>(taskLines[i - 1] + 1)].style
            == PreviewLineStyle::BLANK);
        CHECK(taskLines[i] == taskLines[i - 1] + 2);
    }
}

