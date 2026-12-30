#include "test_support.hpp"

TEST_CASE("Markdown 预览：标题、任务、代码与内联样式", "[markdown]")
{
    using namespace easypad;

    const std::string markdown =
        "# 标题\n\n"
        "- [x] 已完成\n"
        "- [ ] 待办\n\n"
        "**粗体** 与 [链接](https://example.com) 以及 `code`\n\n"
        "```json\n"
        "{\"a\": 1}\n"
        "```\n\n"
        "- 一级\n"
        "  - 二级\n"
        "    - 三级\n"
        "      - 四级\n";

    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE_FALSE(document.lines.empty());
    REQUIRE(hasLineWith(document, PreviewLineStyle::HEADING_1, L"标题"));
    bool uncheckedItem = false;
    bool checkedItem = false;
    for (const PreviewLine& line : document.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            uncheckedItem = uncheckedItem || (run.style.taskCheckbox && !run.style.taskChecked);
            checkedItem = checkedItem || (run.style.taskCheckbox && run.style.taskChecked);
        }
    }
    REQUIRE(uncheckedItem);
    REQUIRE(checkedItem);
    REQUIRE(hasLineWith(document, PreviewLineStyle::CODE, L"\"a\""));

    // 无序列表按嵌套层级循环使用实心圆 / 空心圆 / 实心方块作为标记。
    std::vector<std::wstring> bulletPrefixes;
    for (const PreviewLine& line : document.lines)
    {
        if (line.style != PreviewLineStyle::LIST_ITEM || line.runs.empty()
            || !line.runs.front().style.marker)
        {
            continue;
        }
        std::wstring all;
        for (const PreviewRun& run : line.runs)
        {
            all += run.text;
        }
        if (all.find(L"一级") != std::wstring::npos
            || all.find(L"二级") != std::wstring::npos
            || all.find(L"三级") != std::wstring::npos
            || all.find(L"四级") != std::wstring::npos)
        {
            bulletPrefixes.push_back(line.runs.front().text);
        }
    }
    REQUIRE(bulletPrefixes.size() == 4);
    CHECK(bulletPrefixes[0].find(L"\u2022") != std::wstring::npos);
    CHECK(bulletPrefixes[1].find(L"\u25E6") != std::wstring::npos);
    CHECK(bulletPrefixes[2].find(L"\u25AA") != std::wstring::npos);
    CHECK(bulletPrefixes[3].find(L"\u2022") != std::wstring::npos);
    // 每层缩进至少 2 个全角字符宽度。
    for (std::size_t i = 0; i < bulletPrefixes.size(); ++i)
    {
        std::size_t indent = 0;
        while (indent < bulletPrefixes[i].size() && bulletPrefixes[i][indent] == L'\u3000')
        {
            ++indent;
        }
        CHECK(indent >= i * 2);
    }
    // 连续列表项在解析模型中必须相邻，预览层不应再插入空行造成双倍行距。
    bool hasAdjacentListItems = false;
    for (std::size_t i = 0; i + 1 < document.lines.size(); ++i)
    {
        if (document.lines[i].style == PreviewLineStyle::LIST_ITEM
            && document.lines[i + 1].style == PreviewLineStyle::LIST_ITEM)
        {
            hasAdjacentListItems = true;
            break;
        }
    }
    CHECK(hasAdjacentListItems);

    bool strongFound = false;
    bool linkFound = false;
    bool codeFound = false;
    for (const PreviewLine& line : document.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            strongFound = strongFound || (run.style.strong && run.text.find(L"粗体") != std::wstring::npos);
            linkFound = linkFound || (run.style.link && run.text.find(L"链接") != std::wstring::npos);
            codeFound = codeFound || (run.style.code && run.text.find(L"code") != std::wstring::npos);
        }
    }
    REQUIRE(strongFound);
    REQUIRE(linkFound);
    REQUIRE(codeFound);
}

TEST_CASE("Markdown 预览：标题后不追加空行以保持标准间距", "[markdown]")
{
    using namespace easypad;

    const PreviewDocument document = buildMarkdownPreview(
        "# 一级标题\n\n正文段落\n\n## 二级标题\n\n后续内容\n");

    int headingIndex = -1;
    int paragraphIndex = -1;
    for (int i = 0; i < static_cast<int>(document.lines.size()); ++i)
    {
        if (headingIndex < 0 && document.lines[static_cast<std::size_t>(i)].style
            == PreviewLineStyle::HEADING_1)
        {
            headingIndex = i;
        }
        if (headingIndex >= 0 && paragraphIndex < 0 && document.lines[static_cast<std::size_t>(i)].style
            == PreviewLineStyle::PARAGRAPH)
        {
            paragraphIndex = i;
        }
    }
    REQUIRE(headingIndex >= 0);
    REQUIRE(paragraphIndex == headingIndex + 1);

    int secondHeadingIndex = -1;
    int secondContentIndex = -1;
    for (int i = 0; i < static_cast<int>(document.lines.size()); ++i)
    {
        if (secondHeadingIndex < 0 && document.lines[static_cast<std::size_t>(i)].style
            == PreviewLineStyle::HEADING_2)
        {
            secondHeadingIndex = i;
        }
        if (secondHeadingIndex >= 0 && secondContentIndex < 0
            && i > secondHeadingIndex
            && document.lines[static_cast<std::size_t>(i)].style == PreviewLineStyle::PARAGRAPH)
        {
            secondContentIndex = i;
        }
    }
    REQUIRE(secondHeadingIndex >= 0);
    REQUIRE(secondContentIndex == secondHeadingIndex + 1);

    // 正文段落之间仍保留空行分隔，避免段落粘连。
    bool paragraphGapKept = false;
    for (std::size_t i = 0; i + 2 < document.lines.size(); ++i)
    {
        if (document.lines[i].style == PreviewLineStyle::PARAGRAPH
            && document.lines[i + 1].style == PreviewLineStyle::BLANK)
        {
            paragraphGapKept = true;
            break;
        }
    }
    CHECK(paragraphGapKept);
}

TEST_CASE("Markdown 预览：details/summary 折叠块", "[markdown][html]")
{
    using namespace easypad;

    const std::string markdown =
        "<details><summary>引用 11 篇资料作为参考</summary>\n\n"
        "1. [资料一](https://example.com/1)\n"
        "2. [资料二](https://example.com/2)\n\n"
        "</details>\n\n"
        "（注：文档部分内容可能由 AI 生成）\n";

    const PreviewDocument document = buildMarkdownPreview(markdown);
    // 裸 HTML 标签不得出现在渲染文本中
    for (const PreviewLine& line : document.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            CHECK(run.text.find(L"<details") == std::wstring::npos);
            CHECK(run.text.find(L"</details") == std::wstring::npos);
            CHECK(run.text.find(L"<summary") == std::wstring::npos);
            CHECK(run.text.find(L"</summary") == std::wstring::npos);
        }
    }
    REQUIRE(hasLineWith(document, PreviewLineStyle::DETAILS_SUMMARY, L"引用 11 篇资料作为参考"));
    // 折叠块内列表与后续正文保留
    REQUIRE(hasLineWith(document, PreviewLineStyle::LIST_ITEM, L"资料一"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::LIST_ITEM, L"资料二"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::PARAGRAPH, L"（注：文档部分内容可能由 AI 生成）"));
    bool markerFound = false;
    for (const PreviewLine& line : document.lines)
    {
        if (line.style != PreviewLineStyle::DETAILS_SUMMARY)
        {
            continue;
        }
        for (const PreviewRun& run : line.runs)
        {
            markerFound = markerFound
                || (run.style.marker && run.text.find(L"\u25BE") != std::wstring::npos);
        }
    }
    CHECK(markerFound);

    // 多行形式、open 属性与 summary 内联粗体
    const std::string multiline =
        "<details open>\n"
        "<summary>**多行**折叠标题</summary>\n\n"
        "折叠内容段落。\n\n"
        "</details>\n";
    const PreviewDocument nested = buildMarkdownPreview(multiline);
    REQUIRE(hasLineWith(nested, PreviewLineStyle::PARAGRAPH, L"折叠内容段落。"));
    bool summaryTextFound = false;
    for (const PreviewLine& line : nested.lines)
    {
        if (line.style != PreviewLineStyle::DETAILS_SUMMARY)
        {
            continue;
        }
        std::wstring text;
        for (const PreviewRun& run : line.runs)
        {
            text += run.text;
        }
        summaryTextFound = summaryTextFound || text.find(L"多行折叠标题") != std::wstring::npos;
    }
    REQUIRE(summaryTextFound);
    for (const PreviewLine& line : nested.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            CHECK(run.text.find(L'<') == std::wstring::npos);
            CHECK(run.text.find(L'>') == std::wstring::npos);
        }
    }
    bool strongKept = false;
    for (const PreviewLine& line : nested.lines)
    {
        if (line.style != PreviewLineStyle::DETAILS_SUMMARY)
        {
            continue;
        }
        for (const PreviewRun& run : line.runs)
        {
            strongKept = strongKept || (run.style.strong && run.text.find(L"多行") != std::wstring::npos);
        }
    }
    CHECK(strongKept);

    // 代码块内的 <details> 原样保留
    const std::string code = "```html\n<details><summary>x</summary></details>\n```\n";
    const PreviewDocument coded = buildMarkdownPreview(code);
    REQUIRE(hasLineWith(coded, PreviewLineStyle::CODE, L"<details><summary>x</summary></details>"));

    // 点击折叠：按 <details> 源码偏移折叠内容，标记变为 ▸，正文不出现在预览中
    const std::size_t detailsOffset = markdown.find("<details>");
    REQUIRE(detailsOffset != std::string::npos);
    MarkdownRenderOptions collapsedOptions;
    collapsedOptions.collapsedDetails.push_back(detailsOffset);
    const PreviewDocument collapsedDoc = buildMarkdownPreview(markdown, collapsedOptions);
    bool collapsedSummary = false;
    for (const PreviewLine& line : collapsedDoc.lines)
    {
        std::wstring plain;
        for (const PreviewRun& run : line.runs)
        {
            plain += run.text;
        }
        CHECK(plain.find(L"资料一") == std::wstring::npos);
        if (line.style != PreviewLineStyle::DETAILS_SUMMARY)
        {
            continue;
        }
        CHECK(line.detailsOffset == detailsOffset);
        for (const PreviewRun& run : line.runs)
        {
            if (run.style.marker && run.text.find(L"\u25B8") != std::wstring::npos)
            {
                collapsedSummary = true;
            }
        }
    }
    REQUIRE(collapsedSummary);
    bool expandedSummary = false;
    for (const PreviewLine& line : document.lines)
    {
        if (line.style != PreviewLineStyle::DETAILS_SUMMARY)
        {
            continue;
        }
        for (const PreviewRun& run : line.runs)
        {
            if (run.style.marker && run.text.find(L"\u25BE") != std::wstring::npos)
            {
                expandedSummary = true;
            }
        }
    }
    REQUIRE(expandedSummary);
    REQUIRE(hasLineWith(collapsedDoc, PreviewLineStyle::DETAILS_SUMMARY, L"引用 11 篇资料作为参考"));
    REQUIRE(hasLineWith(collapsedDoc, PreviewLineStyle::PARAGRAPH, L"（注：文档部分内容可能由 AI 生成）"));
    // 折叠后空行不残留：标题与后续正文紧邻，不插入空行
    int summaryIndex = -1;
    int noteIndex = -1;
    for (std::size_t i = 0; i < collapsedDoc.lines.size(); ++i)
    {
        if (collapsedDoc.lines[i].style == PreviewLineStyle::DETAILS_SUMMARY)
        {
            summaryIndex = static_cast<int>(i);
        }
        std::wstring plain;
        for (const PreviewRun& run : collapsedDoc.lines[i].runs)
        {
            plain += run.text;
        }
        if (plain.find(L"（注：文档部分内容可能由 AI 生成）") != std::wstring::npos)
        {
            noteIndex = static_cast<int>(i);
        }
    }
    REQUIRE(summaryIndex >= 0);
    REQUIRE(noteIndex > summaryIndex);
    CHECK(noteIndex - summaryIndex <= 1);
}

TEST_CASE("Markdown 预览：一级引用整块包裹与 details 偏移", "[markdown][quote]")
{
    using namespace easypad;

    const std::string markdown =
        "> 说明：第一行引用内容\n"
        "> 第二行引用内容\n"
        ">\n"
        "> > 嵌套引用\n\n"
        "正文段落。\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    std::vector<int> outerQuoteIds;
    bool nestedFound = false;
    bool legacyNestedMarker = false;
    std::wstring levelOnePrefix;
    std::wstring levelTwoPrefix;
    for (const PreviewLine& line : document.lines)
    {
        if (line.quoteId >= 0)
        {
            outerQuoteIds.push_back(line.quoteId);
            for (const PreviewRun& run : line.runs)
            {
                if (run.text.find(L"\u258E") != std::wstring::npos)
                {
                    legacyNestedMarker = true;
                }
            }
            if (line.style == PreviewLineStyle::QUOTE && line.quoteDepth == 1
                && !line.runs.empty() && line.runs.front().style.marker)
            {
                levelOnePrefix = line.runs.front().text;
            }
        }
        if (line.style == PreviewLineStyle::QUOTE && line.quoteDepth == 2)
        {
            nestedFound = true;
            if (!line.runs.empty() && line.runs.front().style.marker)
            {
                levelTwoPrefix = line.runs.front().text;
            }
        }
    }
    REQUIRE(outerQuoteIds.size() >= 2);
    CHECK_FALSE(legacyNestedMarker);
    CHECK_FALSE(levelOnePrefix.empty());
    for (int id : outerQuoteIds)
    {
        CHECK(id == outerQuoteIds.front());
    }
    CHECK(nestedFound);
    // 一级引用与嵌套引用共用主题风格；二级引用仅增加内缩（为嵌套引用线留位），不再叠加独立标记字符。
    CHECK_FALSE(levelTwoPrefix.empty());
    CHECK(levelOnePrefix.find_first_not_of(L' ') == std::wstring::npos);
    CHECK(levelOnePrefix.size() == 6);   // 与界面引用块 10 DIP 外留白、14 DIP 内边距配合
    CHECK(levelTwoPrefix.find_first_not_of(L' ') == std::wstring::npos);
    CHECK(levelTwoPrefix.size() > levelOnePrefix.size());
    CHECK(levelTwoPrefix.size() - levelOnePrefix.size() == 5);
    REQUIRE(hasLineWith(document, PreviewLineStyle::QUOTE, L"说明：第一行引用内容"));

    const std::string detailsMd =
        "<details><summary>折叠标题</summary>\n\n"
        "1. [资料](https://example.com)\n\n"
        "</details>\n";
    const PreviewDocument detailsDoc = buildMarkdownPreview(detailsMd);
    const std::size_t openOffset = detailsMd.find("<details>");
    REQUIRE(openOffset != std::string::npos);
    bool summaryOffsetFound = false;
    for (const PreviewLine& line : detailsDoc.lines)
    {
        if (line.style == PreviewLineStyle::DETAILS_SUMMARY
            && line.detailsOffset == openOffset)
        {
            summaryOffsetFound = true;
        }
    }
    REQUIRE(summaryOffsetFound);
    REQUIRE(hasLineWith(detailsDoc, PreviewLineStyle::LIST_ITEM, L"资料"));
}

TEST_CASE("Markdown 预览：嵌套引用与上一级引用之间保留空行间隔", "[markdown][quote]")
{
    using namespace easypad;

    const PreviewDocument document = buildMarkdownPreview(
        "> 一级引用\n"
        "> > 二级引用，可以嵌套\n"
        ">\n"
        "> 一级引用续行\n");
    int levelOneIndex = -1;
    int levelTwoIndex = -1;
    int levelOneTailIndex = -1;
    const auto lineText = [](const PreviewLine& line)
    {
        std::wstring joined;
        for (const PreviewRun& run : line.runs)
        {
            joined += run.text;
        }
        return joined;
    };
    for (int i = 0; i < static_cast<int>(document.lines.size()); ++i)
    {
        const PreviewLine& line = document.lines[static_cast<std::size_t>(i)];
        if (line.style == PreviewLineStyle::QUOTE && line.quoteDepth == 1
            && lineText(line).find(L"一级引用") != std::wstring::npos
            && lineText(line).find(L"续行") == std::wstring::npos)
        {
            levelOneIndex = i;
        }
        if (line.style == PreviewLineStyle::QUOTE && line.quoteDepth == 2
            && lineText(line).find(L"二级引用") != std::wstring::npos)
        {
            levelTwoIndex = i;
        }
        if (line.style == PreviewLineStyle::QUOTE && line.quoteDepth == 1
            && lineText(line).find(L"续行") != std::wstring::npos)
        {
            levelOneTailIndex = i;
        }
    }
    REQUIRE(levelOneIndex >= 0);
    REQUIRE(levelTwoIndex > levelOneIndex);
    REQUIRE(levelOneTailIndex > levelTwoIndex);
    // 二级引用前必须有一行属于一级引用块的 BLANK 空行。
    REQUIRE(levelTwoIndex - levelOneIndex >= 2);
    const PreviewLine& gapBefore = document.lines[static_cast<std::size_t>(levelTwoIndex - 1)];
    CHECK(gapBefore.style == PreviewLineStyle::BLANK);
    CHECK(gapBefore.quoteId == document.lines[static_cast<std::size_t>(levelOneIndex)].quoteId);
    CHECK(gapBefore.quoteDepth == 1);
    // 二级引用结束回到一级引用内容时同样保留空行。
    REQUIRE(levelOneTailIndex - levelTwoIndex >= 2);
    const PreviewLine& gapAfter = document.lines[static_cast<std::size_t>(levelOneTailIndex - 1)];
    CHECK(gapAfter.style == PreviewLineStyle::BLANK);
    CHECK(gapAfter.quoteDepth == 1);
}

TEST_CASE("Markdown 预览：标准语法与 Werfs 文档关键片段回归", "[markdown][regression]")
{
    using namespace easypad;

    const std::string markdown =
        "# 一级\n\n## 二级\n\n### 三级\n\n#### 四级\n\n##### 五级\n\n###### 六级\n\n"
        "Setext 一级\n===========\n\nSetext 二级\n-----------\n\n"
        "普通段落，含 **粗体**、*斜体*、~~删除线~~、`行内代码`、"
        "[链接](https://example.com \"标题\") 与 <https://autolink.example.com>。\n\n"
        "两空格换行  \n第二行。\n\n"
        "反斜杠换行\\\n第三行。\n\n"
        "> 引用第一行\n> 引用第二行\n>\n> > 嵌套引用\n\n"
        "- 无序项 1\n- 无序项 2\n  - 嵌套项 2.1\n\n"
        "1. 有序项 1\n2. 有序项 2\n   1. 嵌套有序 2.1\n\n"
        "3. 从 3 开始\n4. 下一项\n\n"
        "- [ ] 未完成\n- [x] 已完成\n\n"
        "```cpp\nint main() { return 42; }\n```\n\n"
        "| 左对齐 | 居中 | 右对齐 | 默认 |\n"
        "|:-------|:----:|-------:|------|\n"
        "| 左 | 中 | 右 | 默认 |\n"
        "| 转义 \\| 竖线 | 中文宽度测试 | 123 | 结束 |\n\n"
        "---\n\n"
        "（注：文档部分内容可能由 AI 生成）\n";

    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(hasLineWith(document, PreviewLineStyle::HEADING_1, L"一级"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::HEADING_2, L"二级"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::HEADING_3, L"三级"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::HEADING_4, L"四级"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::HEADING_5, L"五级"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::HEADING_6, L"六级"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::HEADING_1, L"Setext 一级"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::HEADING_2, L"Setext 二级"));
    bool uncheckedBox = false;
    bool checkedBox = false;
    for (const PreviewLine& line : document.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            uncheckedBox = uncheckedBox || (run.style.taskCheckbox && !run.style.taskChecked);
            checkedBox = checkedBox || (run.style.taskCheckbox && run.style.taskChecked);
        }
    }
    REQUIRE(uncheckedBox);
    REQUIRE(checkedBox);
    REQUIRE(hasLineWith(document, PreviewLineStyle::HORIZONTAL_RULE, L"\u2500"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::PARAGRAPH, L"第二行。"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::PARAGRAPH, L"第三行。"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::QUOTE, L"引用第一行 引用第二行"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::QUOTE, L"嵌套引用"));

    bool strongFound = false;
    bool emphasisFound = false;
    bool strikeFound = false;
    bool codeFound = false;
    bool linkFound = false;
    bool autolinkFound = false;
    bool keywordFound = false;
    bool numberFound = false;
    for (const PreviewLine& line : document.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            strongFound = strongFound || (run.style.strong && run.text.find(L"粗体") != std::wstring::npos);
            emphasisFound = emphasisFound || (run.style.emphasis && run.text.find(L"斜体") != std::wstring::npos);
            strikeFound = strikeFound
                || (run.style.strikethrough && run.text.find(L"删除线") != std::wstring::npos);
            codeFound = codeFound || (run.style.code && run.text.find(L"行内代码") != std::wstring::npos);
            linkFound = linkFound || (run.style.link && run.text.find(L"链接") != std::wstring::npos
                && run.linkUrl == L"https://example.com");
            autolinkFound = autolinkFound || (run.style.link
                && run.linkUrl == L"https://autolink.example.com");
            keywordFound = keywordFound || (run.style.codeKeyword && run.text.find(L"int") != std::wstring::npos);
            numberFound = numberFound || (run.style.codeNumber && run.text.find(L"42") != std::wstring::npos);
        }
    }
    REQUIRE(strongFound);
    REQUIRE(emphasisFound);
    REQUIRE(strikeFound);
    REQUIRE(codeFound);
    REQUIRE(linkFound);
    REQUIRE(autolinkFound);
    REQUIRE(keywordFound);
    REQUIRE(numberFound);

    REQUIRE(document.tables.size() == 1);
    const PreviewTableGrid& grid = document.tables.front();
    REQUIRE(grid.rowCount == 3);
    REQUIRE(grid.columnCount == 4);
    REQUIRE(grid.cells.size() == 12);
    CHECK(grid.cells[0].alignment == PreviewTableAlignment::LEFT);
    CHECK(grid.cells[1].alignment == PreviewTableAlignment::CENTER);
    CHECK(grid.cells[2].alignment == PreviewTableAlignment::RIGHT);
    CHECK(grid.cells[3].alignment == PreviewTableAlignment::DEFAULT);
    std::wstring escapedCell;
    for (const PreviewRun& run : grid.cells[8].runs)
    {
        escapedCell += run.text;
    }
    CHECK(escapedCell == L"转义 | 竖线");

    // Werfs 文档片段：转义下划线/星号保持字面量，粗体编号段与续行属于同一段落。
    const std::string werfs =
        "> 说明：资料（README/CODE\\_PLAN/官网）里没有明确写出这条。\n\n"
        "| 层 | Werfs（推测：脏瓦片） | KerneTile（瓦片渲染内核） |\n"
        "|---|---|---|\n"
        "| 瓦片干什么 | 标记“哪块区域要重画” | 场景图元先 **binning** 到瓦片 |\n\n"
        "**1. 没有场景图 / 图元分箱（binning）层**\n"
        "D2D 是“你调 DrawXxx 它立刻画”。\n\n"
        "- **WAML 加载期静态校验**（行列号+建议）更友好。\n"
        "- \\*\\*确定性渲染快照（SHA 一致）\\*\\*用于回归，这点很多自研引擎都没有。\n\n"
        "1. 把 `PaintCtx` 从“D2D 命令转发”升级为**图元 IR（中间表示）**。\n"
        "2. 在图元 IR 上加 **binning + 脏瓦片追踪**。\n\n"
        "<details><summary>引用 11 篇资料作为参考</summary>\n\n"
        "1. [GPU 渲染管线和硬件架构浅谈](https://cloud.tencent.com/developer/article/2016951)\n\n"
        "</details>\n";
    const PreviewDocument werfsDoc = buildMarkdownPreview(werfs);
    REQUIRE(hasLineWith(werfsDoc, PreviewLineStyle::QUOTE, L"CODE_PLAN"));
    REQUIRE(hasLineWith(werfsDoc, PreviewLineStyle::DETAILS_SUMMARY, L"引用 11 篇资料作为参考"));
    REQUIRE(hasLineWith(werfsDoc, PreviewLineStyle::LIST_ITEM, L"GPU 渲染管线和硬件架构浅谈"));
    // 独立成行的粗体编号标题单独成行，不与紧随的正文软换行合并
    bool boldTitleOwnLine = false;
    bool bodySeparateLine = false;
    for (const PreviewLine& line : werfsDoc.lines)
    {
        if (line.style != PreviewLineStyle::PARAGRAPH)
        {
            continue;
        }
        std::wstring text;
        bool strongTitle = false;
        for (const PreviewRun& run : line.runs)
        {
            text += run.text;
            strongTitle = strongTitle
                || (run.style.strong && run.text.find(L"1. 没有场景图") != std::wstring::npos);
        }
        if (strongTitle && text.find(L"D2D 是") == std::wstring::npos)
        {
            boldTitleOwnLine = true;
        }
        if (!strongTitle && text.find(L"D2D 是“你调 DrawXxx 它立刻画”。") != std::wstring::npos)
        {
            bodySeparateLine = true;
        }
    }
    REQUIRE(boldTitleOwnLine);
    REQUIRE(bodySeparateLine);
    // 转义星号显示为字面量 **...**，不能产生粗体 run
    bool escapedStarsFound = false;
    for (const PreviewLine& line : werfsDoc.lines)
    {
        if (line.style != PreviewLineStyle::LIST_ITEM)
        {
            continue;
        }
        std::wstring text;
        bool anyStrong = false;
        for (const PreviewRun& run : line.runs)
        {
            text += run.text;
            anyStrong = anyStrong || run.style.strong;
        }
        if (text.find(L"**确定性渲染快照（SHA 一致）**用于回归") != std::wstring::npos)
        {
            escapedStarsFound = true;
            CHECK_FALSE(anyStrong);
        }
    }
    REQUIRE(escapedStarsFound);
    // 列表项内的行内代码与粗体保留
    bool listCodeFound = false;
    bool listStrongFound = false;
    for (const PreviewLine& line : werfsDoc.lines)
    {
        if (line.style != PreviewLineStyle::LIST_ITEM)
        {
            continue;
        }
        for (const PreviewRun& run : line.runs)
        {
            listCodeFound = listCodeFound
                || (run.style.code && run.text.find(L"PaintCtx") != std::wstring::npos);
            listStrongFound = listStrongFound
                || (run.style.strong && run.text.find(L"图元 IR（中间表示）") != std::wstring::npos);
        }
    }
    REQUIRE(listCodeFound);
    REQUIRE(listStrongFound);
    REQUIRE(werfsDoc.tables.size() == 1);
    const PreviewTableGrid& werfsGrid = werfsDoc.tables.front();
    REQUIRE(werfsGrid.rowCount == 2);
    REQUIRE(werfsGrid.columnCount == 3);
    bool tableStrongFound = false;
    for (const PreviewRun& run : werfsGrid.cells[5].runs)
    {
        tableStrongFound = tableStrongFound
            || (run.style.strong && run.text.find(L"binning") != std::wstring::npos);
    }
    REQUIRE(tableStrongFound);
}

TEST_CASE("Markdown 大纲：标题层级、行号与代码块过滤", "[markdown]")
{
    using namespace easypad;

    const std::string markdown =
        "# 一级\n"
        "正文\n"
        "## 二级 ##\n"
        "```md\n"
        "### 代码块内不是标题\n"
        "```\n"
        "   ### 三级\n"
        "####### 七级不是标题\n"
        "####无空格不是标题\n"
        "###### 六级\n";

    const std::vector<MarkdownHeading> headings = extractMarkdownHeadings(markdown);
    REQUIRE(headings.size() == 4);

    REQUIRE(headings[0].level == 1);
    REQUIRE(headings[0].text == L"一级");
    REQUIRE(headings[0].line == 0);

    REQUIRE(headings[1].level == 2);
    REQUIRE(headings[1].text == L"二级");
    REQUIRE(headings[1].line == 2);

    REQUIRE(headings[2].level == 3);
    REQUIRE(headings[2].text == L"三级");
    REQUIRE(headings[2].line == 6);

    REQUIRE(headings[3].level == 6);
    REQUIRE(headings[3].text == L"六级");
    REQUIRE(headings[3].line == 9);

    REQUIRE(extractMarkdownHeadings("普通文本\n没有标题\n").empty());
}

TEST_CASE("Markdown 预览：表格与分隔线", "[markdown]"){
    using namespace easypad;

    const std::string markdown =
        "| A | B |\n"
        "|---|---|\n"
        "| 1 | 2 |\n\n"
        "---\n";

    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(hasLineWith(document, PreviewLineStyle::TABLE_HEADER, L"A"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::TABLE, L"1"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::HORIZONTAL_RULE, L"\u2500"));

    // 表格边框改为矢量网格：文本行不再包含制表符/横线字符
    bool hasBoxChar = false;
    for (const PreviewLine& line : document.lines)
    {
        if (line.style != PreviewLineStyle::TABLE && line.style != PreviewLineStyle::TABLE_HEADER)
        {
            continue;
        }
        for (const PreviewRun& run : line.runs)
        {
            hasBoxChar = hasBoxChar || run.text.find(L'\u2502') != std::wstring::npos
                || run.text.find(L'\u2500') != std::wstring::npos;
        }
    }
    REQUIRE_FALSE(hasBoxChar);

    REQUIRE(document.tables.size() == 1);
    const PreviewTableGrid& grid = document.tables.front();
    REQUIRE(grid.rowCount == 2);
    REQUIRE(grid.headerRows == 1);
    REQUIRE(grid.columnCount == 2);
    REQUIRE(grid.columnCells.size() == 3);
    REQUIRE(grid.horizontal.size() == 6);
    REQUIRE(grid.vertical.size() == 6);
    // 无合并：所有横线与竖线均连续可见
    REQUIRE(std::count(grid.horizontal.begin(), grid.horizontal.end(), 1) == 6);
    REQUIRE(std::count(grid.vertical.begin(), grid.vertical.end(), 1) == 6);
}

TEST_CASE("预览：CRLF 代码块行不含回车且每行一条", "[markdown]")
{
    using namespace easypad;

    const std::string markdown =
        "```cpp\r\n"
        "int a = 1;\r\n"
        "int b = 2;\r\n"
        "```\r\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);

    int codeLines = 0;
    for (const PreviewLine& line : document.lines)
    {
        if (line.style != PreviewLineStyle::CODE)
        {
            continue;
        }
        ++codeLines;
        for (const PreviewRun& run : line.runs)
        {
            CHECK(run.text.find(L'\r') == std::wstring::npos);
            CHECK(run.text.find(L'\n') == std::wstring::npos);
        }
    }
    // 语言标签行 + 两行代码；每行代码应各占一条预览行，不能被回车拆成双行。
    CHECK(codeLines == 3);
}

TEST_CASE("预览：合并单元格不绘制内部竖线", "[markdown]")
{
    using namespace easypad;

    const std::string markdown = "| A" + horizontalSpanMarker() + " |  |\n"
        "| --- | --- |\n"
        "| 1 | 2 |\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);

    REQUIRE(document.tables.size() == 1);
    const PreviewTableGrid& grid = document.tables.front();
    REQUIRE(grid.rowCount == 2);
    REQUIRE(grid.columnCount == 2);
    REQUIRE(grid.vertical.size() == 6);
    // 表头行横向合并：内部列边界不画竖线，左右外框保留
    REQUIRE(grid.vertical[0 * 3 + 0] == 1);
    REQUIRE(grid.vertical[0 * 3 + 1] == 0);
    REQUIRE(grid.vertical[0 * 3 + 2] == 1);
    // 数据行两列独立：内部竖线完整
    REQUIRE(grid.vertical[1 * 3 + 1] == 1);
}

TEST_CASE("预览：纵向合并单元格不绘制内部横线", "[markdown]")
{
    using namespace easypad;

    const std::string markdown = "| 姓名 | 科目 |\n"
        "| --- | --- |\n"
        "| 张三" + verticalSpanMarker() + " | 数学 |\n"
        "|  | 物理 |\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);

    REQUIRE(document.tables.size() == 1);
    const PreviewTableGrid& grid = document.tables.front();
    REQUIRE(grid.rowCount == 3);
    REQUIRE(grid.columnCount == 2);
    REQUIRE(grid.horizontal.size() == 8);
    // 两条数据行之间的横线：合并列(0)不画，未合并列(1)保留
    REQUIRE(grid.horizontal[2 * 2 + 0] == 0);
    REQUIRE(grid.horizontal[2 * 2 + 1] == 1);
}

TEST_CASE("Markdown 扩展渲染始终启用且设置不再持久化开关", "[settings][markdown]")
{
    using namespace easypad;

    ScopedEnvironmentVariable appData(L"APPDATA");
    const std::filesystem::path tempRoot =
        TestTempRoot() / "easypad-markdown-options-test";
    std::error_code ignored;
    std::filesystem::remove_all(tempRoot, ignored);
    std::filesystem::create_directories(tempRoot / L"EasyPad", ignored);
    _wputenv_s(L"APPDATA", tempRoot.wstring().c_str());

    // 旧版本遗留的 markdown 开关应被忽略，保存设置后不再写回配置文件。
    {
        std::ofstream stream(tempRoot / L"EasyPad" / L"settings.json",
            std::ios::binary | std::ios::trunc);
        stream << R"({"markdown":{"taskLists":false,"math":false,"images":false,"mermaid":false}})";
    }
    {
        ThemeSystem system;
        system.Load();
        system.SetWordWrap(true, true);
        std::ifstream stream(tempRoot / L"EasyPad" / L"settings.json", std::ios::binary);
        std::ostringstream content;
        content << stream.rdbuf();
        CHECK(content.str().find("\"markdown\"") == std::string::npos);
    }

    // 预览构建不再接受开关：任务列表、数学公式、图片与 Mermaid 始终渲染。
    const std::string markdown =
        "- [x] 已完成\n"
        "\n"
        "公式 $E = mc^2$\n"
        "\n"
        "![图片](images/demo.png)\n"
        "\n"
        "```mermaid\n"
        "flowchart TD\n"
        "  A[开始] --> B[结束]\n"
        "```\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    bool hasTask = false;
    bool hasMath = false;
    for (const PreviewLine& line : document.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            hasTask = hasTask || run.style.taskCheckbox;
            hasMath = hasMath || run.style.math;
        }
    }
    CHECK(hasTask);
    CHECK(hasMath);
    CHECK(document.images.size() == 1);
    CHECK(document.mermaid.size() == 1);

    std::filesystem::remove_all(tempRoot, ignored);
}

TEST_CASE("导出文档包：图片引用扫描与改写", "[markdown][assets]")
{
    using namespace easypad;

    const std::string text =
        "# 标题\n"
        "![图](images/a.png)\n"
        "![带空格](<images/带 空格.png> \"标题\")\n"
        "<img src=\"images/html.png\" width=\"10\">\n"
        "<IMG SRC='html2.jpg'>\n"
        "\\![转义](not-image.png)\n"
        "![链接](https://example.com/x.png?w=1)\n"
        "![内嵌](data:image/png;base64,AAAA)\n"
        "![未闭合](images/broken.png\n"
        "<img data-src=\"ignored.png\">\n";

    const std::vector<MarkdownImageRef> refs = FindImageReferences(text);
    REQUIRE(refs.size() == 6u);

    CHECK(refs[0].source == "images/a.png");
    CHECK_FALSE(refs[0].html);
    CHECK_FALSE(refs[0].angle);
    CHECK(text.substr(refs[0].start, refs[0].end - refs[0].start) == "images/a.png");

    CHECK(refs[1].source == "images/\xE5\xB8\xA6 \xE7\xA9\xBA\xE6\xA0\xBC.png");   // images/带 空格.png
    CHECK(refs[1].angle);
    CHECK(text.substr(refs[1].start, refs[1].end - refs[1].start)
        == "<images/\xE5\xB8\xA6 \xE7\xA9\xBA\xE6\xA0\xBC.png>");

    CHECK(refs[2].html);
    CHECK(refs[2].source == "images/html.png");
    CHECK(text.substr(refs[2].start, refs[2].end - refs[2].start) == "images/html.png");

    CHECK(refs[3].html);
    CHECK(refs[3].source == "html2.jpg");

    CHECK(refs[4].source == "https://example.com/x.png?w=1");
    CHECK(IsRemoteImageSource(refs[4].source));
    CHECK_FALSE(IsRemoteImageSource(refs[0].source));
    CHECK_FALSE(IsRemoteImageSource("HTTPX://example.com/a.png"));
    CHECK(IsRemoteImageSource("HTTP://example.com/a.png"));

    CHECK(IsDataImageSource(refs[5].source));
    CHECK_FALSE(IsDataImageSource(refs[0].source));

    // 目标格式：含空白/括号/尖括号时用 <...> 包裹
    CHECK(FormatMarkdownImageDestination("assets/a.png") == "assets/a.png");
    CHECK(FormatMarkdownImageDestination("assets/a b.png") == "<assets/a b.png>");
    CHECK(FormatMarkdownImageDestination("assets/(x).png") == "<assets/(x).png>");

    // 改写：全部替换为同一相对路径，原尖括号区间一并替换
    std::vector<std::string> replacements(refs.size(), "assets/img.png");
    const std::string rewritten = ReplaceImageReferences(text, refs, replacements);
    CHECK(rewritten.find("![图](assets/img.png)") != std::string::npos);
    CHECK(rewritten.find("![带空格](assets/img.png \"标题\")") != std::string::npos);
    CHECK(rewritten.find("<img src=\"assets/img.png\" width=\"10\">") != std::string::npos);
    CHECK(rewritten.find("<IMG SRC='assets/img.png'>") != std::string::npos);
    CHECK(rewritten.find("\\![转义](not-image.png)") != std::string::npos);
    CHECK(rewritten.find("![未闭合](images/broken.png") != std::string::npos);
    CHECK(rewritten.find("<img data-src=\"ignored.png\">") != std::string::npos);
    CHECK(rewritten.find("images/a.png") == std::string::npos);

    // 替换列表短于引用列表时，未覆盖的引用保持原样
    const std::string partial = ReplaceImageReferences(text, refs,
        std::vector<std::string>{ "assets/only.png" });
    CHECK(partial.find("![图](assets/only.png)") != std::string::npos);
    CHECK(partial.find("![链接](https://example.com/x.png?w=1)") != std::string::npos);
}

