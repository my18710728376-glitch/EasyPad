#include "test_support.hpp"

TEST_CASE("语言注册表：覆盖全部目标语言", "[syntax][languages]")
{
    using namespace easypad;

    const std::vector<std::string> targetIds = {
        "c", "cpp", "csharp",
        "java", "javascript", "typescript",
        "python", "ruby", "perl", "php",
        "go", "rust", "swift", "kotlin",
        "objective_c", "pascal", "d",
        "vb", "vbscript", "asp", "jsp",
        "html", "css", "scss", "xml", "json", "json5", "yaml",
        "batch", "powershell", "shell", "autoit", "nsis",
        "ini", "properties", "makefile", "cmake", "sql", "mssql",
    };
    REQUIRE(targetIds.size() == 39);
    for (const std::string& id : targetIds)
    {
        INFO("language id: " << id);
        REQUIRE(syntax::ParseLanguageId(id).has_value());
    }

    std::set<std::string> ids;
    for (const syntax::LanguageDefinition& definition : syntax::Languages())
    {
        REQUIRE(ids.insert(definition.id).second);
        REQUIRE(definition.lexer != nullptr);
        REQUIRE(definition.displayName != nullptr);
    }

    struct DetectionCase
    {
        const char* fileName;
        TextLanguage language;
    };
    const DetectionCase cases[] = {
        { "main.c", TextLanguage::C },
        { "main.cpp", TextLanguage::CPP },
        { "Program.cs", TextLanguage::CSHARP },
        { "Main.java", TextLanguage::JAVA },
        { "app.js", TextLanguage::JAVASCRIPT },
        { "app.ts", TextLanguage::TYPESCRIPT },
        { "main.py", TextLanguage::PYTHON },
        { "main.rb", TextLanguage::RUBY },
        { "script.pl", TextLanguage::PERL },
        { "index.php", TextLanguage::PHP },
        { "main.go", TextLanguage::GO },
        { "main.rs", TextLanguage::RUST },
        { "main.swift", TextLanguage::SWIFT },
        { "Main.kt", TextLanguage::KOTLIN },
        { "View.m", TextLanguage::OBJECTIVE_C },
        { "Unit1.pas", TextLanguage::PASCAL_LANG },
        { "main.d", TextLanguage::D },
        { "Form.vb", TextLanguage::VB },
        { "script.vbs", TextLanguage::VBSCRIPT },
        { "page.asp", TextLanguage::ASP },
        { "page.jsp", TextLanguage::JSP },
        { "index.html", TextLanguage::HTML },
        { "style.css", TextLanguage::CSS },
        { "style.scss", TextLanguage::SCSS },
        { "data.xml", TextLanguage::XML },
        { "data.json", TextLanguage::JSON },
        { "data.json5", TextLanguage::JSON5 },
        { "config.yaml", TextLanguage::YAML },
        { "build.bat", TextLanguage::BATCH },
        { "script.ps1", TextLanguage::POWERSHELL },
        { "run.sh", TextLanguage::SHELL },
        { "script.au3", TextLanguage::AUTOIT },
        { "installer.nsi", TextLanguage::NSIS },
        { "app.ini", TextLanguage::INI },
        { "app.properties", TextLanguage::PROPERTIES },
        { "Makefile", TextLanguage::MAKEFILE },
        { "CMakeLists.txt", TextLanguage::CMAKE },
        { "query.sql", TextLanguage::SQL },
        { "query.mssql", TextLanguage::MSSQL },
    };
    for (const DetectionCase& test : cases)
    {
        INFO("file: " << test.fileName);
        REQUIRE(text::detectLanguageFromName(test.fileName) == test.language);
    }

    const std::vector<TextLanguage> configurable = syntax::CodeLanguages();
    const auto hasConfigurable = [&configurable](TextLanguage language)
    {
        return std::find(configurable.begin(), configurable.end(), language)
            != configurable.end();
    };
    REQUIRE(hasConfigurable(TextLanguage::CSHARP));
    REQUIRE(hasConfigurable(TextLanguage::TYPESCRIPT));
    REQUIRE(hasConfigurable(TextLanguage::RUST));
    REQUIRE(hasConfigurable(TextLanguage::PHP));
    REQUIRE(hasConfigurable(TextLanguage::SQL));
    REQUIRE_FALSE(syntax::BuiltinRules(TextLanguage::CSHARP).keywords.empty());
    REQUIRE_FALSE(syntax::BuiltinRules(TextLanguage::RUST).types.empty());
    REQUIRE_FALSE(syntax::BuiltinRules(TextLanguage::SQL).types.empty());
    REQUIRE_FALSE(syntax::BuiltinRules(TextLanguage::SWIFT).controlFlow.empty());
}

TEST_CASE("代码高亮：内置规则与自定义词表合并", "[syntax]")
{
    using namespace easypad;

    REQUIRE(syntax::IsCodeLanguage(TextLanguage::CPP));
    REQUIRE(syntax::IsCodeLanguage(TextLanguage::JAVASCRIPT));
    REQUIRE_FALSE(syntax::IsCodeLanguage(TextLanguage::MARKDOWN));
    REQUIRE(std::string(syntax::LanguageId(TextLanguage::JAVA)) == "java");
    REQUIRE(syntax::ParseLanguageId("python") == TextLanguage::PYTHON);
    REQUIRE_FALSE(syntax::ParseLanguageId("cobol").has_value());

    const syntax::SyntaxRuleSet cpp = syntax::BuiltinRules(TextLanguage::CPP);
    REQUIRE(std::find(cpp.keywords.begin(), cpp.keywords.end(), "constexpr") != cpp.keywords.end());
    REQUIRE(std::find(cpp.types.begin(), cpp.types.end(), "int") != cpp.types.end());
    REQUIRE(std::find(cpp.controlFlow.begin(), cpp.controlFlow.end(), "for")
        != cpp.controlFlow.end());

    syntax::SyntaxRuleOverrides overrides;
    overrides.keywords = syntax::SplitKeywordInput("my_kw, my_kw; customType  foo");
    REQUIRE(overrides.keywords.size() == 3);
    REQUIRE(overrides.keywords[0] == "my_kw");
    overrides.types = { "MyType" };
    overrides.controlFlow = { "foreach" };
    const syntax::SyntaxRuleSet merged = syntax::MergeRules(TextLanguage::CPP, overrides);
    REQUIRE(std::count(merged.keywords.begin(), merged.keywords.end(), "my_kw") == 1);
    REQUIRE(std::find(merged.keywords.begin(), merged.keywords.end(), "foo") != merged.keywords.end());
    REQUIRE(std::find(merged.types.begin(), merged.types.end(), "MyType") != merged.types.end());
    REQUIRE(std::find(merged.controlFlow.begin(), merged.controlFlow.end(), "foreach")
        != merged.controlFlow.end());

    std::vector<std::string> many;
    for (int i = 0; i < 2000; ++i)
    {
        many.push_back("user_kw_" + std::to_string(i));
    }
    syntax::SyntaxRuleOverrides largeOverrides;
    largeOverrides.keywords = std::move(many);
    const syntax::SyntaxRuleSet large = syntax::MergeRules(TextLanguage::JAVASCRIPT, largeOverrides);
    REQUIRE(large.keywords.size() >= 2000);
    REQUIRE(syntax::JoinWordList(large.keywords).find("user_kw_1999") != std::string::npos);

    REQUIRE(syntax::ClampCodeFontSize(1) == 9);
    REQUIRE(syntax::ClampCodeFontSize(99) == 32);
}

TEST_CASE("代码排版：语言默认缩进规则", "[syntax]")
{
    using namespace easypad;

    CHECK(syntax::IndentWidth(TextLanguage::GO) == 4);
    CHECK(syntax::UseTabs(TextLanguage::GO));
    CHECK_FALSE(syntax::UseTabs(TextLanguage::CPP));
    CHECK(syntax::IndentWidth(TextLanguage::CPP) == 4);
    CHECK(syntax::IndentWidth(TextLanguage::RUST) == 4);
    CHECK(syntax::IndentWidth(TextLanguage::JAVA) == 4);
    CHECK(syntax::IndentWidth(TextLanguage::PYTHON) == 4);
    CHECK(syntax::IndentWidth(TextLanguage::JAVASCRIPT) == 2);
    CHECK(syntax::IndentWidth(TextLanguage::TYPESCRIPT) == 2);
    CHECK(syntax::IndentWidth(TextLanguage::HTML) == 2);
    CHECK(syntax::IndentWidth(TextLanguage::CSS) == 2);
    CHECK(syntax::IndentWidth(TextLanguage::JSON) == 2);
}

TEST_CASE("侧边栏状态：默认隐藏且显隐与面板切换互不影响", "[sidebar]")
{
    using namespace easypad;

    SidebarState state;
    // 默认状态：隐藏 + 激活大纲面板。
    CHECK_FALSE(state.IsVisible());
    CHECK(state.ActivePanel() == SidebarPanel::OUTLINE);

    // 显隐切换独立于面板状态。
    state.ToggleVisible();
    CHECK(state.IsVisible());
    state.ToggleVisible();
    CHECK_FALSE(state.IsVisible());
    state.SetVisible(true);
    CHECK(state.IsVisible());

    // 面板切换：返回是否变化，重复设置无变化，且不改变显隐状态。
    CHECK(state.SetPanel(SidebarPanel::FUNCTIONS));
    CHECK(state.ActivePanel() == SidebarPanel::FUNCTIONS);
    CHECK_FALSE(state.SetPanel(SidebarPanel::FUNCTIONS));
    CHECK(state.IsVisible());

    // 隐藏后再显示，仍保持上次激活的面板。
    state.SetVisible(false);
    CHECK_FALSE(state.IsVisible());
    CHECK(state.ActivePanel() == SidebarPanel::FUNCTIONS);
    state.SetVisible(true);
    CHECK(state.ActivePanel() == SidebarPanel::FUNCTIONS);

    CHECK(state.SetPanel(SidebarPanel::OUTLINE));
    CHECK(state.ActivePanel() == SidebarPanel::OUTLINE);
    CHECK(state.IsVisible());
}

TEST_CASE("文档 I/O：UTF-8/UTF-16 编码与 LF/CRLF 保存往返及原子替换清理", "[documentio]")
{
    using namespace easypad;

    const std::filesystem::path dir = TestTempRoot() / "easypad-documentio-roundtrip";
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
    std::filesystem::create_directories(dir, ignored);
    const std::string logical = "line1\nline2\n中文第三行\n";

    struct Case
    {
        const char* name;
        TextEncoding encoding;
        EolStyle eol;
        bool utf16;
        bool littleEndian;
    };
    const Case cases[] = {
        { "utf8_lf", TextEncoding::UTF8, EolStyle::LF, false, true },
        { "utf8_crlf", TextEncoding::UTF8, EolStyle::CRLF, false, true },
        { "utf8bom_crlf", TextEncoding::UTF8_BOM, EolStyle::CRLF, false, true },
        { "utf16le_lf", TextEncoding::UTF16_LE, EolStyle::LF, true, true },
        { "utf16le_crlf", TextEncoding::UTF16_LE, EolStyle::CRLF, true, true },
        { "utf16be_crlf", TextEncoding::UTF16_BE, EolStyle::CRLF, true, false },
    };
    for (const Case& item : cases)
    {
        const std::string eolText = text::convertEol(logical, item.eol);
        std::string raw;
        if (item.utf16)
        {
            raw = text::utf8ToUtf16(eolText, item.littleEndian, true);
        }
        else if (item.encoding == TextEncoding::UTF8_BOM)
        {
            raw = std::string("\xEF\xBB\xBF", 3) + eolText;
        }
        else
        {
            raw = eolText;
        }
        const std::filesystem::path input = dir / (std::string(item.name) + "_in.txt");
        {
            std::ofstream out(input, std::ios::binary | std::ios::trunc);
            out.write(raw.data(), static_cast<std::streamsize>(raw.size()));
        }
        DecodedText first;
        std::string error;
        REQUIRE(loadTextFile(input, first, error));
        CHECK(first.encoding == item.encoding);
        CHECK(first.eol == item.eol);
        CHECK(first.text == logical);

        const std::filesystem::path output = dir / (std::string(item.name) + "_out.txt");
        // 先写一次目标已存在的情况，再覆盖写一次，验证临时文件替换路径。
        REQUIRE(saveTextFile(output, first.text, first.encoding, first.eol, error));
        REQUIRE(saveTextFile(output, first.text, first.encoding, first.eol, error));
        CHECK_FALSE(std::filesystem::exists(output.wstring() + L".easypad.tmp"));

        DecodedText second;
        REQUIRE(loadTextFile(output, second, error));
        CHECK(second.encoding == item.encoding);
        CHECK(second.eol == item.eol);
        CHECK(second.text == logical);

        std::ifstream in(output, std::ios::binary);
        const std::string saved((std::istreambuf_iterator<char>(in)),
            std::istreambuf_iterator<char>());
        if (item.utf16)
        {
            const std::string crlf = item.littleEndian
                ? std::string("\r\0\n\0", 4) : std::string("\0\r\0\n", 4);
            const std::string lf = item.littleEndian
                ? std::string("\n\0", 2) : std::string("\0\n", 2);
            int crlfCount = 0;
            const int lfCount = [&saved, &lf]()
            {
                int count = 0;
                for (std::size_t pos = 0; (pos = saved.find(lf, pos)) != std::string::npos;
                    pos += lf.size())
                {
                    ++count;
                }
                return count;
            }();
            for (std::size_t pos = 0; (pos = saved.find(crlf, pos)) != std::string::npos;
                pos += crlf.size())
            {
                ++crlfCount;
            }
            if (item.eol == EolStyle::CRLF)
            {
                CHECK(crlfCount == 3);
                CHECK(lfCount == 3);
            }
            else
            {
                CHECK(crlfCount == 0);
                CHECK(lfCount == 3);
            }
        }
        else
        {
            CHECK(saved == (item.encoding == TextEncoding::UTF8_BOM
                ? std::string("\xEF\xBB\xBF", 3) : std::string()) + eolText);
        }
    }
    std::filesystem::remove_all(dir, ignored);
}

TEST_CASE("HTML 导出：语义结构、表格、图片与文本转义", "[export]")
{
    using namespace easypad;

    const std::string markdown =
        "# 导出标题\n\n"
        "**粗体** *斜体* ~~删除~~ `code` [链接](https://example.com) "
        "[危险](javascript:alert(1)) <script>alert(1)</script>\n\n"
        "- 列表项一\n- 列表项二\n\n"
        "> 引用内容\n\n"
        "```cpp\nint x = 1;\n```\n\n"
        "| 名称 | 数量 |\n| :--- | ---: |\n| 苹果 | 3 |\n\n"
        "---\n\n"
        "![示例图](https://example.com/a.png \"图片标题\")\n\n"
        "$$\n\\frac{1}{2}\n$$\n\n"
        "```mermaid\nflowchart TD\n    A --> B\n```\n";
    const std::string html = exportMarkdownToHtml(markdown);
    CHECK(html.find("<!DOCTYPE html>") == 0);
    CHECK(html.find("<meta charset=\"utf-8\">") != std::string::npos);
    CHECK(html.find("<title>导出标题</title>") != std::string::npos);
    CHECK(html.find("<h1>导出标题</h1>") != std::string::npos);
    CHECK(html.find("<strong>粗体</strong>") != std::string::npos);
    CHECK(html.find("<em>斜体</em>") != std::string::npos);
    CHECK(html.find("<del>删除</del>") != std::string::npos);
    CHECK(html.find("<code>code</code>") != std::string::npos);
    CHECK(html.find("<a href=\"https://example.com\">链接</a>") != std::string::npos);
    CHECK(html.find("href=\"javascript:") == std::string::npos);
    CHECK(html.find("<script>alert(1)</script>") == std::string::npos);
    CHECK(html.find("&lt;script&gt;alert(1)&lt;/script&gt;") != std::string::npos);
    CHECK(html.find("<div class=\"list-item\"") != std::string::npos);
    CHECK(html.find("<blockquote>引用内容</blockquote>") != std::string::npos);
    CHECK(html.find("<pre><code>") != std::string::npos);
    CHECK(html.find("int x = 1;") != std::string::npos);
    CHECK(html.find("<table>") != std::string::npos);
    CHECK(html.find("<th style=\"text-align:left\">名称</th>") != std::string::npos);
    CHECK(html.find("<td style=\"text-align:right\">3</td>") != std::string::npos);
    CHECK(html.find("<hr>") != std::string::npos);
    CHECK(html.find("<img src=\"https://example.com/a.png\" alt=\"示例图\" title=\"图片标题\">")
        != std::string::npos);
    CHECK(html.find("class=\"math-block\"") != std::string::npos);
    CHECK(html.find("class=\"mermaid-source\"") != std::string::npos);
    CHECK(html.find("flowchart TD") != std::string::npos);
    CHECK(html.find("<footer>由 EasyPad 导出</footer>") != std::string::npos);
    HtmlExportOptions options;
    options.title = "自定义标题";
    options.dark = true;
    options.includeFooter = false;
    const std::string darkHtml = exportMarkdownToHtml("普通段落", options);
    CHECK(darkHtml.find("<title>自定义标题</title>") != std::string::npos);
    CHECK(darkHtml.find("color-scheme:dark") != std::string::npos);
    CHECK(darkHtml.find("<footer>") == std::string::npos);
}

TEST_CASE("Narrow split and sidebar easing have stable endpoints", "[ui][layout]")
{
    using namespace easypad::workspace;
    CHECK(PaneWidth(460, 0.8f) == 230);
    CHECK(PaneWidth(800, 0.1f) == 280);
    CHECK(PaneWidth(800, 0.9f) == 520);
    CHECK(PaneWidth(1000, 0.6f) == Approx(600));
    CHECK(ReadingInset(300, true) == 0);
    CHECK(ReadingInset(1200, false) == 170);
    CHECK(ReadingInset(500, true) < ReadingInset(500, false));
    CHECK(SidebarProgress(0) == 0);
    CHECK(SidebarProgress(0.09f) == Approx(0.875));
    CHECK(SidebarProgress(0.18f) == 1);
    CHECK(SidebarProgress(1) == 1);
}

