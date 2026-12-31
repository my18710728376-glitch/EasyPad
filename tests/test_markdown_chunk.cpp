#include "test_support.hpp"
#include "core/MarkdownPrefetch.h"

TEST_CASE("Background preview retains source and cross-chunk footnotes", "[markdown][chunk]")
{
    using namespace easypad;
    MarkdownPrefetch parser;
    auto source = std::make_shared<const std::string>("first[^abc]\n\nsecond\n\n[^abc]: note\n");
    MarkdownFootnoteState notes;
    scanMarkdownFootnoteDefinitions(*source, notes.defs);
    const auto ranges = planMarkdownPreviewChunks(*source, 8);
    REQUIRE(!ranges.empty());
    const auto expected = buildMarkdownPreviewChunk(*source, ranges.front().start,
        ranges.front().end, {}, 3, 5, &notes);
    MarkdownFootnoteState initial;
    initial.defs = notes.defs;
    auto task = parser.Submit(source, ranges.front(), {}, 3, 5, std::move(initial));
    source.reset();
    auto parsed = task.get();
    CHECK(parsed.footnotes.order == notes.order);
    CHECK(parsed.chunk.nextBlockId == expected.nextBlockId);
    CHECK(parsed.chunk.nextQuoteId == expected.nextQuoteId);
    CHECK(NonBlankSignatures(parsed.chunk.document) == NonBlankSignatures(expected.document));
}

TEST_CASE("Markdown 分块：小块流式渲染与整篇渲染内容一致", "[markdown][chunk]")
{
    using namespace easypad;

    const std::string markdown =
        "# 总览\n\n"
        "开头段落，含脚注[^a]与脚注[^b]。\n\n"
        "## 列表\n\n"
        "1. 第一项\n"
        "2. 第二项\n\n"
        "- 无序一\n"
        "- 无序二\n\n"
        "```cpp\nint main() {\n\n    return 0;\n}\n```\n\n"
        "| 名称 | 数值 |\n| --- | --- |\n| alpha | 1 |\n| beta | 2 |\n\n"
        "> 引用第一段\n>\n> 引用第二段\n\n"
        "### 小结\n\n"
        "结尾段落[^c]，其中 [^c] 定义在文末。\n\n"
        "---\n\n"
        "[^a]: 脚注 A 正文。\n\n"
        "[^b]: 脚注 B 正文，含 **强调**。\n\n"
        "[^c]: 脚注 C 正文。\n";

    const PreviewDocument full = buildMarkdownPreview(markdown);
    const std::vector<std::wstring> expected = NonBlankSignatures(full);
    REQUIRE(!expected.empty());

    for (const std::size_t target : { std::size_t{ 32 }, std::size_t{ 64 }, std::size_t{ 128 },
             std::size_t{ 256 }, std::size_t{ 1024 } })
    {
        const PreviewDocument streamed = BuildStreamedPreview(markdown, target);
        const std::vector<std::wstring> actual = NonBlankSignatures(streamed);
        INFO("targetChunkBytes = " << target);
        REQUIRE(actual.size() == expected.size());
        for (std::size_t i = 0; i < expected.size(); ++i)
        {
            if (actual[i] != expected[i])
            {
                INFO("first mismatch at non-blank line " << i);
                CHECK(actual[i] == expected[i]);
                break;
            }
        }
    }
}

TEST_CASE("Markdown 分块：跨分块脚注引用编号与文末汇总一致", "[markdown][chunk][footnote]")
{
    using namespace easypad;

    std::string markdown;
    markdown += "正文先引用[^late]。\n\n";
    for (int i = 0; i < 40; ++i)
    {
        markdown += "填充段落 " + std::to_string(i) + "，用于把脚注定义推到后续分块。\n\n";
    }
    markdown += "再引用[^early]与[^late]。\n\n";
    markdown += "[^early]: 靠前的定义。\n\n";
    for (int i = 0; i < 40; ++i)
    {
        markdown += "更多填充 " + std::to_string(i) + "。\n\n";
    }
    markdown += "[^late]: 靠后的定义。\n";

    const PreviewDocument full = buildMarkdownPreview(markdown);
    const std::vector<std::wstring> expected = NonBlankSignatures(full);
    const PreviewDocument streamed = BuildStreamedPreview(markdown, 96);
    const std::vector<std::wstring> actual = NonBlankSignatures(streamed);
    REQUIRE(actual.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i)
    {
        if (actual[i] != expected[i])
        {
            INFO("first mismatch at non-blank line " << i);
            CHECK(actual[i] == expected[i]);
            break;
        }
    }
    // 引用按首次出现顺序编号：先 [1] 后 [2]。
    bool hasFirst = false;
    bool hasSecond = false;
    for (const PreviewLine& line : streamed.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            if (run.style.footnoteRef && run.text == L"[1]")
            {
                hasFirst = true;
            }
            if (run.style.footnoteRef && run.text == L"[2]")
            {
                hasSecond = true;
            }
        }
    }
    CHECK(hasFirst);
    CHECK(hasSecond);
}

TEST_CASE("Markdown 分块：10MB 文档分块覆盖连续且流式渲染与整篇一致", "[markdown][chunk][large]")
{
    using namespace easypad;

    const std::string markdown = MakeLargeMarkdown(10 * 1024 * 1024);
    REQUIRE(markdown.size() >= 10 * 1024 * 1024);

    const std::vector<MarkdownPreviewChunkRange> ranges = planMarkdownPreviewChunks(markdown, 64 * 1024);
    REQUIRE(ranges.size() > 50);
    CHECK(ranges.front().start == 0);
    CHECK(ranges.back().end == markdown.size());
    for (std::size_t i = 0; i < ranges.size(); ++i)
    {
        CHECK(ranges[i].start < ranges[i].end);
        if (i > 0)
        {
            CHECK(ranges[i].start == ranges[i - 1].end);
        }
    }

    const PreviewDocument full = buildMarkdownPreview(markdown);
    const std::vector<std::wstring> expected = NonBlankSignatures(full);
    const PreviewDocument streamed = BuildStreamedPreview(markdown, 64 * 1024);
    const std::vector<std::wstring> actual = NonBlankSignatures(streamed);
    REQUIRE(actual.size() == expected.size());
    std::size_t mismatches = 0;
    std::size_t firstMismatch = 0;
    for (std::size_t i = 0; i < expected.size(); ++i)
    {
        if (actual[i] != expected[i])
        {
            if (mismatches == 0)
            {
                firstMismatch = i;
            }
            ++mismatches;
        }
    }
    INFO("first mismatch at non-blank line " << firstMismatch);
    CHECK(mismatches == 0);
}


TEST_CASE("Plain preview copy includes unloaded tail without editor layout", "[markdown]")
{
    using namespace easypad;
    std::string source = "# Heading\n\n";
    const std::string paragraph(4096, 'a');
    for (int i = 0; i < 515; ++i) source += paragraph + "\n\n";
    source += "**LastMarker**";
    auto plain = markdownPlainText(source, {}, 16384);
    CHECK(plain.find(L"Heading") != std::wstring::npos);
    CHECK(plain.ends_with(L"LastMarker"));
    CHECK(plain.find(L"**") == std::wstring::npos);
    CHECK(std::count(plain.begin(), plain.end(), L'a') == 515 * 4096 + 3);
}

TEST_CASE("Plain tail reuse requires a stable prefix and no Markdown syntax", "[markdown]")
{
    using namespace easypad;
    std::string before = "# Title\n\nHello";
    auto model = buildMarkdownPreview(before);
    CHECK_FALSE(updatePlainTail(model, before, "# Changed\n\nHello"));
    CHECK_FALSE(updatePlainTail(model, before, before + "**x**"));
    REQUIRE(updatePlainTail(model, before, before + "World"));
    CHECK(model.lines.back().runs.front().text == L"HelloWorld");
    CHECK(model.lines.back().runs.front().sourceEnd == before.size() + 5);
}
