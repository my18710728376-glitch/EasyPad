#include "test_support.hpp"

TEST_CASE("Search cursor preserves Unicode columns and bounded matches", "[text]")
{
    using namespace easypad::text;
    const std::string value = "a中🙂\r\na中\nabc";
    PositionCursor cursor;
    for (std::size_t offset : {0, 1, 4, 8, 10, 11, 15, 100, 1})
    {
        const auto actual = cursor.advance(value, offset);
        const auto expected = positionAt(value, offset);
        CHECK(actual.line == expected.line);
        CHECK(actual.column == expected.column);
    }
    for (bool regex : {false, true})
    {
        CHECK(findAllMatches("aa a a", "a", true, true, regex, 0).empty());
        auto hits = findAllMatches("aa a a", "a", true, true, regex, 1);
        REQUIRE(hits.size() == 1);
        CHECK(hits.front().first == 3);
    }
    CHECK(findAllMatches(std::string(10000, '!'), "!", true, false, false, 2000).size() == 2000);
}

TEST_CASE("文本工具：真实内容变更判定忽略换行风格差异", "[text]")
{
    using namespace easypad;

    REQUIRE(text::sameTextIgnoringEol("a\nb\n", "a\r\nb\r\n"));
    REQUIRE(text::sameTextIgnoringEol("a\rb", "a\nb"));
    REQUIRE(text::sameTextIgnoringEol("", ""));
    REQUIRE(text::sameTextIgnoringEol("\r\n", "\n"));
    REQUIRE_FALSE(text::sameTextIgnoringEol("a\nb", "a\nc"));
    REQUIRE_FALSE(text::sameTextIgnoringEol("a\nb", "a\nb\n"));
    REQUIRE_FALSE(text::sameTextIgnoringEol("abc", "ab"));
}

TEST_CASE("文本工具：语言识别与位置换算", "[text]")
{
    using namespace easypad;

    REQUIRE(text::detectLanguageFromName("README.md") == TextLanguage::MARKDOWN);
    REQUIRE(text::detectLanguageFromName("config.yml") == TextLanguage::YAML);
    REQUIRE(text::detectLanguageFromName("data.JSON") == TextLanguage::JSON);
    REQUIRE(text::detectLanguageFromName("notes.txt") == TextLanguage::PLAIN_TEXT);
    REQUIRE(text::detectLanguageFromName("app.js") == TextLanguage::JAVASCRIPT);
    REQUIRE(text::detectLanguageFromName("module.mjs") == TextLanguage::JAVASCRIPT);
    REQUIRE(text::detectLanguageFromName("main.py") == TextLanguage::PYTHON);
    REQUIRE(text::detectLanguageFromName("Service.java") == TextLanguage::JAVA);
    REQUIRE(text::detectLanguageFromName("main.cpp") == TextLanguage::CPP);
    REQUIRE(text::detectLanguageFromName("widget.h") == TextLanguage::CPP);
    REQUIRE(std::string(text::languageDisplayName(TextLanguage::PYTHON)) == "Python");
    REQUIRE(std::string(text::languageExtension(TextLanguage::JAVA)) == ".java");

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
    using namespace easypad;

    const std::string original = "Hello 世界 😀";
    const std::string littleEndian = text::utf8ToUtf16(original, true, true);
    REQUIRE(littleEndian.size() >= 2);
    REQUIRE(text::utf16ToUtf8(littleEndian, true) == original);

    const std::string bigEndian = text::utf8ToUtf16(original, false, false);
    REQUIRE(text::utf16ToUtf8(bigEndian, false) == original);

    REQUIRE(text::wideToUtf8(text::utf8ToWide(original)) == original);
}

TEST_CASE("文本搜索：全字匹配与替换", "[text][search]")
{
    using namespace easypad;

    const std::string latin = "cat category cat scatter";
    REQUIRE(text::findAllMatches(latin, "cat", false, false).size() == 4);
    const auto wholeLatin = text::findAllMatches(latin, "cat", false, true);
    REQUIRE(wholeLatin.size() == 2);   // 仅开头的 cat 与独立单词 cat
    REQUIRE(text::replaceAllMatches(latin, "cat", "dog", false, true)
        == "dog category dog scatter");

    // 大小写不敏感时全字匹配仍需检查边界。
    REQUIRE(text::findAllMatches("Cat cat_ cat", "cat", false, true).size() == 2);
    REQUIRE(text::findAllMatches("Cat cat", "cat", true, true).size() == 1);

    // 中文按“字符序列”匹配：后接中文文字视为同一词组，标点/空白视为边界。
    const std::string chinese = "测试，测试用例。测试";
    REQUIRE(text::findAllMatches(chinese, "测试", false, false).size() == 3);
    REQUIRE(text::findAllMatches(chinese, "测试", false, true).size() == 2);

    // 不同文件类型的文本共用同一套匹配规则。
    REQUIRE(text::findAllMatches("{\"key\": \"value\"}", "key", false, true).size() == 1);
    REQUIRE(text::findAllMatches("key: value\nkeyword: x\n", "key", false, true).size() == 1);
    REQUIRE(text::findAllMatches("# key\nkey word", "key", false, true).size() == 2);
}

TEST_CASE("正则查找：合法性校验、匹配选项与分组替换", "[search]")
{
    using namespace easypad;

    std::string error;
    CHECK(text::isValidRegex("\\d+"));
    CHECK_FALSE(text::isValidRegex("(", &error));
    CHECK_FALSE(error.empty());

    const std::string text = "foo123 bar456 FOO789";
    const auto insensitive = text::findAllMatches(text, "foo\\d+", false, false, true);
    REQUIRE(insensitive.size() == 2);
    CHECK(text.substr(insensitive[0].first, insensitive[0].second - insensitive[0].first) == "foo123");
    CHECK(text.substr(insensitive[1].first, insensitive[1].second - insensitive[1].first) == "FOO789");
    const auto sensitive = text::findAllMatches(text, "foo\\d+", true, false, true);
    REQUIRE(sensitive.size() == 1);
    CHECK(text.substr(sensitive[0].first, sensitive[0].second - sensitive[0].first) == "foo123");

    const std::string replaced = text::replaceAllMatches(text, "(foo)(\\d+)", "$2-$1",
        false, false, true);
    CHECK(replaced == "123-foo bar456 789-FOO");

    const auto digits = text::findAllMatches(text, "\\d+", true, false, true);
    REQUIRE(digits.size() == 3);
    const auto whole = text::findAllMatches("10 20 30", "\\d+", true, true, true);
    REQUIRE(whole.size() == 3);
    CHECK(text::findAllMatches(text, "\\d+", true, true, true).empty());   // foo123 中的 123 不是全字
    CHECK(text::findAllMatches("abc abc", "abc", true, true, true).size() == 2);
    CHECK(text::findAllMatches("xabc abc", "abc", true, true, true).size() == 1);
    CHECK(text::findAllMatches("aaaa", "aa", true, false).size() == 2);
    CHECK(text::findAllMatches("abc", "", true, false, true).empty());
    CHECK(text::findAllMatches("abc", "x*", true, false, true).empty());
    CHECK(text::replaceAllMatches("a1b2", "(\\d)", "[$1]", true, false, true) == "a[1]b[2]");
}


TEST_CASE("Replacement count follows matched ranges including unchanged replacements", "[search]")
{
    using namespace easypad;
    std::size_t count = 99;
    CHECK(text::replaceAllMatches("one ONE stone", "one", "one", false, true, false, &count) == "one one stone");
    CHECK(count == 2);
    CHECK(text::replaceAllMatches("abc", "z", "", false, false, false, &count) == "abc");
    CHECK(count == 0);
    CHECK(text::replaceAllMatches("a1b2", "(\\d)", "[$1]", true, false, true, &count) == "a[1]b[2]");
    CHECK(count == 2);
}
