#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "core/JsonService.h"
#include "core/MarkdownListService.h"
#include "core/MarkdownPreview.h"
#include "core/TextUtils.h"
#include "core/YamlService.h"

namespace
{
    bool hasRunWith(const notepad::PreviewLine& line, const std::wstring& text,
        bool (notepad::PreviewInlineStyle::*flag) = nullptr)
    {
        for (const notepad::PreviewRun& run : line.runs)
        {
            if (run.text.find(text) == std::wstring::npos)
            {
                continue;
            }
            if (flag == nullptr)
            {
                return true;
            }
            if (run.style.*flag)
            {
                return true;
            }
        }
        return false;
    }

    bool hasLineWith(const notepad::PreviewDocument& document, notepad::PreviewLineStyle style,
        const std::wstring& text)
    {
        for (const notepad::PreviewLine& line : document.lines)
        {
            if (line.style == style && hasRunWith(line, text))
            {
                return true;
            }
        }
        return false;
    }
}

TEST_CASE("文本工具：语言识别与位置换算", "[text]")
{
    using namespace notepad;

    REQUIRE(text::detectLanguageFromName("README.md") == TextLanguage::MARKDOWN);
    REQUIRE(text::detectLanguageFromName("config.yml") == TextLanguage::YAML);
    REQUIRE(text::detectLanguageFromName("data.JSON") == TextLanguage::JSON);
    REQUIRE(text::detectLanguageFromName("notes.txt") == TextLanguage::PLAIN_TEXT);

    const std::string value = "ab\n中文";
    const TextPosition atChinese = text::positionAt(value, 3);
    REQUIRE(atChinese.line == 2);
    REQUIRE(atChinese.column == 1);
    REQUIRE(text::offsetAt(value, { 2, 2 }) == 6);

    REQUIRE(text::detectEol("a\r\nb") == EolStyle::CRLF);
    REQUIRE(text::convertEol("a\r\nb", EolStyle::LF) == "a\nb");
    REQUIRE(text::countWords("hello 世界 123") == 4);
}

TEST_CASE("文本工具：UTF 编码往返", "[text]")
{
    using namespace notepad;

    const std::string original = "Hello 世界 😀";
    const std::string littleEndian = text::utf8ToUtf16(original, true, true);
    REQUIRE(littleEndian.size() >= 2);
    REQUIRE(text::utf16ToUtf8(littleEndian, true) == original);

    const std::string bigEndian = text::utf8ToUtf16(original, false, false);
    REQUIRE(text::utf16ToUtf8(bigEndian, false) == original);

    REQUIRE(text::wideToUtf8(text::utf8ToWide(original)) == original);
}

TEST_CASE("JSON：校验与错误位置", "[json]")
{
    using namespace notepad;

    REQUIRE(validateJson("{\"name\":\"test\",\"age\":30}").issues.empty());

    const std::string broken = "{\"a\": 1 \"b\": 2}";
    const ValidationResult result = validateJson(broken);
    REQUIRE(result.issues.size() == 1);
    REQUIRE(result.issues[0].severity == IssueSeverity::ERROR_LEVEL);
    REQUIRE(result.issues[0].start.line == 1);
    REQUIRE(result.issues[0].start.column == 11);
    REQUIRE(result.issues[0].from < result.issues[0].to);

    const ValidationResult emptyResult = validateJson("");
    REQUIRE(emptyResult.issues.size() == 1);

    const std::string trailingComma =
        "{\n"
        "  \"name\": \"Notepad Studio\",\n"
        "  \"features\": [\"Markdown\", \"JSON\", \"YAML\",]\n"
        "}";
    const ValidationResult trailingResult = validateJson(trailingComma);
    REQUIRE(trailingResult.issues.size() == 1);
    REQUIRE(trailingResult.issues[0].start.line == 3);
    REQUIRE(trailingResult.issues[0].start.column == 43);
    REQUIRE(trailingResult.issues[0].message.find("parse error at line") == std::string::npos);
}

TEST_CASE("JSON：格式化保留顺序与缩进", "[json]")
{
    using namespace notepad;

    const FormatResult result = formatJson("{\"b\":2,\"a\":[1,2]}");
    REQUIRE(result.ok);
    REQUIRE(result.text == "{\n  \"b\": 2,\n  \"a\": [\n    1,\n    2\n  ]\n}\n");

    const FormatResult invalid = formatJson("{\"a\":}");
    REQUIRE_FALSE(invalid.ok);
    REQUIRE_FALSE(invalid.issues.empty());
}

TEST_CASE("YAML：基本校验与 Tab 检测", "[yaml]")
{
    using namespace notepad;

    const std::string valid = "server:\n  host: localhost\n  port: 8080\n";
    REQUIRE(validateYaml(valid).issues.empty());

    const std::string tabbed = "server:\n\tport: 8080\n";
    const ValidationResult tabResult = validateYaml(tabbed);
    REQUIRE(tabResult.issues.size() == 1);
    REQUIRE(tabResult.issues[0].severity == IssueSeverity::ERROR_LEVEL);
    REQUIRE(tabResult.issues[0].start.line == 2);
    REQUIRE(tabResult.issues[0].message.find("Tab") != std::string::npos);

    const ValidationResult broken = validateYaml("a: [1, 2\n");
    REQUIRE_FALSE(broken.issues.empty());
    REQUIRE(broken.issues[0].message.find("YAML") != std::string::npos);
}

TEST_CASE("YAML：缩进规范化与注释、块标量保留", "[yaml]")
{
    using namespace notepad;

    const std::string source =
        "# 顶部注释\n"
        "server:\n"
        "    host: localhost\n"
        "    ports:\n"
        "        - 8080\n"
        "description: |\n"
        "    line one\n"
        "      line two\n";

    const FormatResult result = formatYaml(source);
    REQUIRE(result.ok);
    REQUIRE(result.text.find("# 顶部注释") != std::string::npos);
    REQUIRE(result.text.find("\n  host: localhost") != std::string::npos);
    REQUIRE(result.text.find("\n    - 8080") != std::string::npos);
    REQUIRE(result.text.find("    line one\n      line two") != std::string::npos);
}

TEST_CASE("YAML：奇数缩进给出警告", "[yaml]")
{
    using namespace notepad;

    const ValidationResult result = validateYaml("a:\n   b: 1\n");
    REQUIRE_FALSE(result.hasErrors());
    REQUIRE(result.issues.size() == 1);
    REQUIRE(result.issues[0].severity == IssueSeverity::WARNING_LEVEL);

    const FormatResult formatted = formatYaml("a:\n   b: 1\n");
    REQUIRE(formatted.ok);
    REQUIRE(formatted.text == "a:\n  b: 1\n");
}

TEST_CASE("Markdown 列表：切换、编号与嵌套", "[list]")
{
    using namespace notepad;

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
    using namespace notepad;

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

    REQUIRE_FALSE(continueListOnEnter("plain text", 5).handled);
}

TEST_CASE("Markdown 列表：缩进与反缩进", "[list]")
{
    using namespace notepad;

    const std::string text = "a\nb";
    ListEditResult indent = indentLines(text, 0, text.size(), true);
    REQUIRE(applyTextChanges(text, indent.changes) == "  a\n  b");

    const std::string indented = "  a\n  b";
    ListEditResult outdent = indentLines(indented, 0, indented.size(), false);
    REQUIRE(applyTextChanges(indented, outdent.changes) == "a\nb");
}

TEST_CASE("Markdown 预览：标题、任务、代码与内联样式", "[markdown]")
{
    using namespace notepad;

    const std::string markdown =
        "# 标题\n\n"
        "- [x] 已完成\n"
        "- [ ] 待办\n\n"
        "**粗体** 与 [链接](https://example.com) 以及 `code`\n\n"
        "```json\n"
        "{\"a\": 1}\n"
        "```\n";

    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE_FALSE(document.lines.empty());
    REQUIRE(hasLineWith(document, PreviewLineStyle::HEADING_1, L"标题"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::LIST_ITEM, L"\u2611"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::LIST_ITEM, L"\u2610"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::CODE, L"\"a\""));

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

TEST_CASE("Markdown 预览：表格与分隔线", "[markdown]")
{
    using namespace notepad;

    const std::string markdown =
        "| A | B |\n"
        "|---|---|\n"
        "| 1 | 2 |\n\n"
        "---\n";

    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(hasLineWith(document, PreviewLineStyle::TABLE_HEADER, L"A"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::TABLE, L"1"));
    REQUIRE(hasLineWith(document, PreviewLineStyle::HORIZONTAL_RULE, L"\u2500"));
}
