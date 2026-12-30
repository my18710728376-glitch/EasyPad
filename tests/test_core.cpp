#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "BuiltinThemes.h"
#include "OutlineToggleStyle.h"
#include "SidebarState.h"
#include "WorkspaceStyle.h"
#include "ThemeSystem.h"
#include "core/FunctionListService.h"
#include "ZufyUITableSelection.h"
#include "core/DiffService.h"
#include "core/DocumentIO.h"
#include "core/ExtensionRegistry.h"
#include "core/HtmlExport.h"
#include "core/InstanceIpc.h"
#include "core/ObservationMetrics.h"
#include "core/JsonService.h"
#include "core/MarkdownInsertService.h"
#include "core/MarkdownListService.h"
#include "core/MarkdownAssets.h"
#include "core/MarkdownObjectRanges.h"
#include "core/MarkdownPreview.h"
#include "core/PrintLayout.h"
#include "core/MathFormula.h"
#include "core/MermaidFlowchart.h"
#include "core/MermaidSequence.h"
#include "core/MermaidValidation.h"
#include "core/ScrollSync.h"
#include "core/SessionStore.h"
#include "core/SyntaxHighlight.h"
#include "core/TabReorder.h"
#include "core/TextUtils.h"
#include "core/YamlService.h"

namespace
{
    double RelativeLuminance(uint32_t rgb)
    {
        const auto linear = [](uint32_t channel)
        {
            const double value = channel / 255.0;
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        const double red = linear((rgb >> 16) & 0xFF);
        const double green = linear((rgb >> 8) & 0xFF);
        const double blue = linear(rgb & 0xFF);
        return 0.2126 * red + 0.7152 * green + 0.0722 * blue;
    }

    double ContrastRatio(uint32_t first, uint32_t second)
    {
        const double a = RelativeLuminance(first);
        const double b = RelativeLuminance(second);
        return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
    }

    bool hasRunWith(const easypad::PreviewLine& line, const std::wstring& text,
        bool (easypad::PreviewInlineStyle::*flag) = nullptr)
    {
        for (const easypad::PreviewRun& run : line.runs)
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

    bool hasLineWith(const easypad::PreviewDocument& document, easypad::PreviewLineStyle style,
        const std::wstring& text)
    {
        for (const easypad::PreviewLine& line : document.lines)
        {
            if (line.style == style && hasRunWith(line, text))
            {
                return true;
            }
        }
        return false;
    }

    /** @brief 测试期间临时改写环境变量，析构时恢复原值。 */
    class ScopedEnvironmentVariable
    {
    public:
        explicit ScopedEnvironmentVariable(const wchar_t* name) : name_(name)
        {
            wchar_t* value = nullptr;
            std::size_t length = 0;
            if (_wdupenv_s(&value, &length, name) == 0 && value != nullptr)
            {
                value_ = value;
            }
            std::free(value);
        }

        ~ScopedEnvironmentVariable()
        {
            _wputenv_s(name_.c_str(), value_.c_str());
        }

        ScopedEnvironmentVariable(const ScopedEnvironmentVariable&) = delete;
        ScopedEnvironmentVariable& operator=(const ScopedEnvironmentVariable&) = delete;

    private:
        std::wstring name_;
        std::wstring value_;
    };

    /** @brief 测试临时目录：放在构建目录内，避免依赖系统 TEMP 的外部写权限。 */
    const std::filesystem::path& TestTempRoot()
    {
        static const std::filesystem::path root = []()
        {
            std::error_code error;
            std::filesystem::path dir = std::filesystem::current_path(error) / "easypad-test-temp";
            if (error)
            {
                dir = std::filesystem::path(L"easypad-test-temp");
            }
            std::filesystem::create_directories(dir, error);
            return dir;
        }();
        return root;
    }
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

TEST_CASE("单实例：文件路径载荷往返", "[ipc]")
{
    using namespace easypad;

    const std::vector<std::wstring> paths = {
        L"C:\\Program Files\\EasyPad\\a.txt",
        L"D:\\笔记\\中文 路径.md",
        L"\\\\server\\share\\b.json",
    };
    const std::string payload = ipc::encodeOpenPaths(paths);
    REQUIRE_FALSE(payload.empty());
    REQUIRE(payload.size() <= ipc::kMaxPayloadBytes);
    REQUIRE(ipc::decodeOpenPaths(payload.data(), payload.size()) == paths);

    const std::string empty = ipc::encodeOpenPaths({});
    REQUIRE(empty.size() == sizeof(wchar_t) * 2);
    REQUIRE(ipc::decodeOpenPaths(empty.data(), empty.size()).empty());
}

TEST_CASE("单实例：非法路径载荷安全回退", "[ipc]")
{
    using namespace easypad;

    const std::wstring path = L"a.txt";
    std::string oddBytes(reinterpret_cast<const char*>(path.data()),
        path.size() * sizeof(wchar_t));
    oddBytes.push_back('\0');
    REQUIRE(ipc::decodeOpenPaths(oddBytes.data(), oddBytes.size()).empty());
    REQUIRE(ipc::decodeOpenPaths(nullptr, 0).empty());

    std::string oversized(ipc::kMaxPayloadBytes + sizeof(wchar_t) * 2, '\0');
    REQUIRE(ipc::decodeOpenPaths(oversized.data(), oversized.size()).empty());
}

TEST_CASE("JSON：校验与错误位置", "[json]")
{
    using namespace easypad;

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
        "  \"name\": \"EasyPad\",\n"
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
    using namespace easypad;

    const FormatResult result = formatJson("{\"b\":2,\"a\":[1,2]}");
    REQUIRE(result.ok);
    REQUIRE(result.text == "{\n  \"b\": 2,\n  \"a\": [\n    1,\n    2\n  ]\n}\n");

    const FormatResult invalid = formatJson("{\"a\":}");
    REQUIRE_FALSE(invalid.ok);
    REQUIRE_FALSE(invalid.issues.empty());
}

TEST_CASE("YAML：基本校验与 Tab 检测", "[yaml]")
{
    using namespace easypad;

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
    using namespace easypad;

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
    using namespace easypad;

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

TEST_CASE("表格网格：合并与拆分单元格", "[table]")
{
    using namespace easypad;

    const std::string markdown =
        "| A | B | C |\n"
        "| --- | --- | --- |\n"
        "| 1 | 2 | 3 |\n"
        "| 4 | 5 | 6 |\n";

    ParsedTable parsed;
    REQUIRE(parseMarkdownTableAt(markdown, markdown.find('1'), parsed));
    TableGrid grid = buildTableGrid(parsed);
    REQUIRE(grid.columns == 3);
    REQUIRE(grid.cells.size() == 3);

    REQUIRE(mergeTableGridCells(grid, 0, 0, 0, 1));
    const std::string serialized = serializeTableGrid(grid, "\n");
    REQUIRE(serialized.find(horizontalSpanMarker()) != std::string::npos);

    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(serialized, 0, reparsed));
    TableGrid roundTrip = buildTableGrid(reparsed);
    REQUIRE(roundTrip.cells[0][0].text == "A");
    REQUIRE(roundTrip.cells[0][0].hspan == 2);
    REQUIRE(roundTrip.cells[0][1].covered);
    REQUIRE(roundTrip.cells[0][2].text == "C");

    REQUIRE(splitTableGridCell(roundTrip, 0, 1));
    REQUIRE(roundTrip.cells[0][0].hspan == 1);
    REQUIRE_FALSE(roundTrip.cells[0][1].covered);
}

TEST_CASE("表格网格：跨行合并与删除行列", "[table]")
{
    using namespace easypad;

    const std::string markdown =
        "| A | B |\n"
        "| --- | --- |\n"
        "| 1 | 2 |\n"
        "| 3 | 4 |\n";

    ParsedTable parsed;
    REQUIRE(parseMarkdownTableAt(markdown, markdown.find('1'), parsed));
    TableGrid grid = buildTableGrid(parsed);
    REQUIRE(mergeTableGridCells(grid, 0, 0, 1, 0));

    const std::string serialized = serializeTableGrid(grid, "\n");
    REQUIRE(serialized.find(verticalSpanMarker()) != std::string::npos);

    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(serialized, 0, reparsed));
    TableGrid roundTrip = buildTableGrid(reparsed);
    REQUIRE(roundTrip.cells[0][0].vspan == 2);
    REQUIRE(roundTrip.cells[1][0].covered);
    REQUIRE(roundTrip.cells[1][1].text == "2");

    REQUIRE(eraseTableGridRows(roundTrip, 1, 1));
    REQUIRE(roundTrip.cells.size() == 2);
    REQUIRE(roundTrip.cells[0][0].vspan == 1);

    REQUIRE(eraseTableGridColumns(roundTrip, 1, 1));
    REQUIRE(roundTrip.columns == 1);
    REQUIRE(roundTrip.cells[0][0].text == "A");
}

TEST_CASE("表格网格：选中行列删除与边界", "[table]")
{
    using namespace easypad;

    const auto buildGrid = []()
    {
        ParsedTable parsed;
        const std::string source =
            "| A | B | C |\n"
            "| --- | --- | --- |\n"
            "| 1 | 2 | 3 |\n"
            "| 4 | 5 | 6 |\n";
        REQUIRE(parseMarkdownTableAt(source, source.find('1'), parsed));
        return buildTableGrid(parsed);
    };

    // 单行删除
    TableGrid singleRow = buildGrid();
    REQUIRE(eraseTableGridSelection(singleRow, 1, 1, -1, -1));
    REQUIRE(singleRow.cells.size() == 2);
    REQUIRE(singleRow.cells[1][0].text == "4");

    // 多行删除：删掉全部数据行后仅保留表头，序列化仍是合法表格
    TableGrid allRows = buildGrid();
    REQUIRE(eraseTableGridSelection(allRows, 1, 2, -1, -1));
    REQUIRE(allRows.cells.size() == 1);
    const std::string headerOnly = serializeTableGrid(allRows, "\n");
    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(headerOnly, 0, reparsed));
    const PreviewDocument preview = buildMarkdownPreview(headerOnly);
    REQUIRE(preview.tables.size() == 1);
    REQUIRE(preview.tables.front().rowCount == 1);
    REQUIRE(preview.tables.front().columnCount == 3);
    // 空表（只剩表头）再次删除行应无改动，不产生非法表格
    REQUIRE_FALSE(eraseTableGridSelection(allRows, 1, 1, -1, -1));
    REQUIRE(serializeTableGrid(allRows, "\n") == headerOnly);

    // 多列删除
    TableGrid columns = buildGrid();
    REQUIRE(eraseTableGridSelection(columns, -1, -1, 1, 2));
    REQUIRE(columns.columns == 1);
    REQUIRE(columns.cells[0][0].text == "A");
    REQUIRE(columns.cells[2][0].text == "4");

    // 混合删除：同时删第 1 行与第 1 列
    TableGrid mixed = buildGrid();
    REQUIRE(eraseTableGridSelection(mixed, 1, 1, 1, 1));
    REQUIRE(mixed.cells.size() == 2);
    REQUIRE(mixed.columns == 2);
    REQUIRE(mixed.cells[0][0].text == "A");
    REQUIRE(mixed.cells[0][1].text == "C");
    REQUIRE(mixed.cells[1][0].text == "4");
    REQUIRE(mixed.cells[1][1].text == "6");

    // 边界：表头行不可删、全部列选中被拒绝且不修改网格
    TableGrid headerOnlySelection = buildGrid();
    REQUIRE_FALSE(eraseTableGridSelection(headerOnlySelection, 0, 0, -1, -1));
    REQUIRE(headerOnlySelection.cells.size() == 3);

    TableGrid allColumns = buildGrid();
    REQUIRE_FALSE(eraseTableGridSelection(allColumns, -1, -1, 0, 2));
    REQUIRE(allColumns.columns == 3);
    REQUIRE(allColumns.cells.size() == 3);

    // 混合选择中包含全部列时整体拒绝，避免只删行造成误解
    TableGrid mixedAllColumns = buildGrid();
    REQUIRE_FALSE(eraseTableGridSelection(mixedAllColumns, 1, 1, 0, 2));
    REQUIRE(mixedAllColumns.cells.size() == 3);
    REQUIRE(mixedAllColumns.columns == 3);
}

TEST_CASE("表格网格：大量数据删除保持结构", "[table]")
{
    using namespace easypad;

    // 200 行数据 × 8 列，验证批量删除后行号/列号与序列化仍然有效。
    std::string markdown = "|";
    for (int column = 0; column < 8; ++column)
    {
        markdown += " C" + std::to_string(column) + " |";
    }
    markdown += "\n|";
    for (int column = 0; column < 8; ++column)
    {
        markdown += " --- |";
    }
    markdown += "\n";
    for (int row = 0; row < 200; ++row)
    {
        markdown += "|";
        for (int column = 0; column < 8; ++column)
        {
            markdown += " r" + std::to_string(row) + "c" + std::to_string(column) + " |";
        }
        markdown += "\n";
    }

    ParsedTable parsed;
    REQUIRE(parseMarkdownTableAt(markdown, markdown.find("r0c0"), parsed));
    TableGrid grid = buildTableGrid(parsed);
    REQUIRE(grid.columns == 8);
    REQUIRE(grid.cells.size() == 201);

    REQUIRE(eraseTableGridSelection(grid, 100, 150, -1, -1));
    REQUIRE(grid.cells.size() == 150);
    REQUIRE(grid.cells[100][0].text == "r150c0");

    REQUIRE(eraseTableGridSelection(grid, -1, -1, 2, 4));
    REQUIRE(grid.columns == 5);
    REQUIRE(grid.cells[0][2].text == "C5");

    const std::string rebuilt = serializeTableGrid(grid, "\n");
    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(rebuilt, rebuilt.find("r0c0"), reparsed));
    const PreviewDocument preview = buildMarkdownPreview(rebuilt);
    REQUIRE(preview.tables.size() == 1);
    REQUIRE(preview.tables.front().rowCount == 150);
    REQUIRE(preview.tables.front().columnCount == 5);
}

TEST_CASE("表格选择：右键菜单触发的行/列选择状态", "[table][contextmenu]")
{
    using namespace ZufyUI;

    const auto bodyHit = [](int row, int column)
    {
        TableSelectionHit hit;
        hit.tableId = 0;
        hit.row = row;
        hit.column = column;
        return hit;
    };
    const auto headerHit = [](int column)
    {
        TableSelectionHit hit;
        hit.tableId = 0;
        hit.row = 0;
        hit.column = column;
        hit.header = true;
        return hit;
    };

    // 单行、单列：右键应能拿到非空选择并弹菜单。
    const TableSelection singleRow = ExtendTableSelection(TableSelection{}, bodyHit(2, 1), false);
    CHECK(singleRow.HasRows());
    CHECK_FALSE(singleRow.HasColumns());
    CHECK(singleRow.firstRow == 2);
    CHECK(singleRow.lastRow == 2);
    CHECK_FALSE(singleRow.Empty());

    const TableSelection singleColumn = ExtendTableSelection(TableSelection{}, headerHit(1), false);
    CHECK_FALSE(singleColumn.HasRows());
    CHECK(singleColumn.HasColumns());
    CHECK(singleColumn.firstColumn == 1);
    CHECK(singleColumn.lastColumn == 1);
    CHECK_FALSE(singleColumn.Empty());

    // 多行：拖拽/追加同轴扩展为连续范围。
    TableSelection multiRow = ExtendTableSelection(singleRow, bodyHit(4, 1), true);
    CHECK(multiRow.firstRow == 2);
    CHECK(multiRow.lastRow == 4);
    CHECK_FALSE(multiRow.HasColumns());

    // 多列：Ctrl 追加列扩展为连续范围。
    TableSelection multiColumn = ExtendTableSelection(singleColumn, headerHit(3), true);
    CHECK(multiColumn.firstColumn == 1);
    CHECK(multiColumn.lastColumn == 3);
    CHECK_FALSE(multiColumn.HasRows());

    // 混合：行选择上 Ctrl 追加列，两个轴同时保留。
    const TableSelection mixed = ExtendTableSelection(multiRow, headerHit(2), true);
    CHECK(mixed.HasRows());
    CHECK(mixed.HasColumns());
    CHECK(mixed.firstRow == 2);
    CHECK(mixed.lastRow == 4);
    CHECK(mixed.firstColumn == 2);
    CHECK(mixed.lastColumn == 2);

    // 混合：列选择上 Ctrl 追加行。
    const TableSelection mixedReverse = ExtendTableSelection(multiColumn, bodyHit(1, 0), true);
    CHECK(mixedReverse.HasRows());
    CHECK(mixedReverse.HasColumns());
    CHECK(mixedReverse.firstRow == 1);
    CHECK(mixedReverse.lastRow == 1);
    CHECK(mixedReverse.firstColumn == 1);
    CHECK(mixedReverse.lastColumn == 3);

    // 跨表 Ctrl 追加应重置到新表，避免删错表。
    TableSelectionHit otherTable = bodyHit(1, 1);
    otherTable.tableId = 1;
    const TableSelection crossTable = ExtendTableSelection(mixed, otherTable, true);
    CHECK(crossTable.tableId == 1);
    CHECK(crossTable.HasRows());
    CHECK_FALSE(crossTable.HasColumns());

    // 右键点是否已在选区内：决定保留多选还是重新定位。
    CHECK(TableSelectionContains(mixed, bodyHit(3, 0)));
    CHECK(TableSelectionContains(mixed, headerHit(2)));
    CHECK_FALSE(TableSelectionContains(mixed, bodyHit(0, 0)));
    CHECK_FALSE(TableSelectionContains(mixed, headerHit(0)));
    TableSelectionHit outsideTable = bodyHit(3, 2);
    outsideTable.tableId = 2;
    CHECK_FALSE(TableSelectionContains(mixed, outsideTable));
    CHECK(TableSelection{}.Empty());
    CHECK_FALSE(TableSelectionContains(TableSelection{}, bodyHit(1, 1)));
}

TEST_CASE("表格追加按钮：仅命中加号本体，不误触最后一行或最后一列", "[table]")
{
    using namespace ZufyUI;

    constexpr float left = 100.0f;
    constexpr float top = 100.0f;
    constexpr float right = 500.0f;
    constexpr float bottom = 300.0f;
    constexpr float inset = 8.0f;
    constexpr float extent = 16.0f;
    const auto hit = [&](float x, float y)
    {
        return TableAppendButtonAxisAt(x, y, left, top, right, bottom, inset, extent);
    };

    // 表格内部（含最后一行、最后一列及右下角）不触发追加。
    CHECK(hit(300.0f, 280.0f) == -1);
    CHECK(hit(300.0f, 299.0f) == -1);
    CHECK(hit(499.0f, 200.0f) == -1);
    CHECK(hit(499.0f, 299.0f) == -1);
    CHECK(hit(300.0f, 307.0f) == -1);

    // 右侧加列按钮：x=[right+inset, right+inset+extent]，垂直居中。
    CHECK(hit(516.0f, 200.0f) == 1);
    CHECK(hit(508.0f, 192.0f) == 1);
    CHECK(hit(524.0f, 208.0f) == 1);
    // 底部加行按钮：水平居中，y=[bottom+inset, bottom+inset+extent]。
    CHECK(hit(300.0f, 316.0f) == 0);
    CHECK(hit(292.0f, 308.0f) == 0);
    CHECK(hit(308.0f, 324.0f) == 0);

    // 按钮矩形之外的边距与邻近区域不触发追加。
    CHECK(hit(507.0f, 200.0f) == -1);
    CHECK(hit(516.0f, 191.0f) == -1);
    CHECK(hit(291.0f, 316.0f) == -1);
    CHECK(hit(300.0f, 325.0f) == -1);
}

TEST_CASE("表格：按文本选区定位行列矩形", "[table]")
{
    using namespace easypad;

    const std::string document =
        "前言\n\n"
        "| A | B | C |\n"
        "| --- | --- | --- |\n"
        "| 1 | 2 | 3 |\n"
        "| 4 | 5 | 6 |\n";

    ParsedTable table;
    REQUIRE(parseMarkdownTableForSelection(document, document.find('1'),
        document.find('5') + 1, table));
    REQUIRE(table.hasSelection);
    REQUIRE(table.selectionFirstRow == 1);
    REQUIRE(table.selectionLastRow == 2);
    REQUIRE(table.selectionFirstColumn == 0);
    REQUIRE(table.selectionLastColumn == 1);

    ParsedTable caretOnly;
    REQUIRE(parseMarkdownTableForSelection(document, document.find('2'),
        document.find('2'), caretOnly));
    REQUIRE_FALSE(caretOnly.hasSelection);
    REQUIRE(caretOnly.caretRow == 1);
    REQUIRE(caretOnly.caretColumn == 1);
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

TEST_CASE("预览表格：结构化单元格与源码范围可定位", "[markdown][table]")
{
    using namespace easypad;

    const std::string markdown =
        "# 标题\n\n"
        "| 场景 | 说明 |\n"
        "| --- | :---: |\n"
        "| 配置 | JSON |\n\n"
        "```\n"
        "| 代码 | 块 |\n"
        "| --- | --- |\n"
        "```\n\n"
        "| A | B |\n"
        "| --- | --- |\n"
        "| 1 | 2 |\n";

    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(document.tables.size() == 2);

    const PreviewTableGrid& first = document.tables[0];
    REQUIRE(first.cells.size() == 4);
    REQUIRE(first.cells[0].runs.size() == 1);
    REQUIRE(first.cells[0].runs[0].text == L"场景");
    REQUIRE(first.cells[0].alignment == PreviewTableAlignment::DEFAULT);
    REQUIRE(first.cells[1].alignment == PreviewTableAlignment::CENTER);
    const std::size_t expectedStart = markdown.find("| 场景");
    const std::string lastRow = "| 配置 | JSON |";
    REQUIRE(first.sourceStart == expectedStart);
    REQUIRE(first.sourceEnd == markdown.find(lastRow) + lastRow.size());

    // 代码块中的伪表格不参与配对，之后的真实表格仍能正确定位
    const PreviewTableGrid& second = document.tables[1];
    REQUIRE(second.sourceStart == markdown.find("| A | B |"));
    REQUIRE(second.cells.size() == 4);
    REQUIRE(second.cells[0].runs[0].text == L"A");
}

TEST_CASE("预览表格列宽按内容分配", "[markdown][table]")
{
    using namespace easypad;

    const std::string markdown =
        "| Scene | Description |\n"
        "| --- | :---: |\n"
        "| Config editing | JSON / YAML highlighting, formatting and validation |\n"
        "| Markdown writing | Editor and preview split with tables and code blocks |\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(document.tables.size() == 1);
    const PreviewTableGrid& grid = document.tables.front();
    REQUIRE(grid.columnCells.size() == 3);
    const int firstWidth = grid.columnCells[1] - grid.columnCells[0];
    const int secondWidth = grid.columnCells[2] - grid.columnCells[1];
    INFO("column units: " << firstWidth << " vs " << secondWidth);
    REQUIRE(secondWidth > firstWidth);

    REQUIRE(grid.cells.size() == 6);
    REQUIRE(grid.cells[0].runs.size() == 1);
    REQUIRE(grid.cells[0].runs[0].text == L"Scene");
    REQUIRE(grid.cells[1].runs.size() == 1);
    REQUIRE(grid.cells[1].runs[0].text == L"Description");
}

TEST_CASE("预览表格空表头列仍可定位源码", "[markdown][table]")
{
    using namespace easypad;

    const std::string markdown =
        "| Scene | Description |  |\n"
        "| --- | :---: | :-: |\n"
        "| A | B |  |\n";
    const PreviewDocument document = buildMarkdownPreview(markdown);
    REQUIRE(document.tables.size() == 1);
    REQUIRE(document.tables.front().columnCount == 3);
    REQUIRE(document.tables.front().sourceStart == 0);
    REQUIRE(document.tables.front().sourceEnd == markdown.size() - 1);
}

TEST_CASE("预览表格追加行列：格式与对齐保持", "[markdown][table]")
{
    using namespace easypad;

    const std::string markdown = "| 场景 | 说明 |\n| --- | :---: |\n| A | B |\n";
    ParsedTable parsed;
    REQUIRE(parseMarkdownTableAt(markdown, markdown.find("| A"), parsed));

    TableGrid grid = buildTableGrid(parsed);
    insertTableGridRow(grid, static_cast<int>(grid.cells.size()));
    const TableAlignment inherited = grid.alignments.back();
    insertTableGridColumn(grid, grid.columns);
    grid.alignments.back() = inherited;

    const std::string rebuilt = serializeTableGrid(grid, "\n");
    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(rebuilt, rebuilt.find("| A"), reparsed));
    REQUIRE(reparsed.rows.size() == 3);
    REQUIRE(reparsed.alignments.size() == 3);
    REQUIRE(reparsed.alignments[1] == TableAlignment::CENTER);
    // 新列沿用最后一列的对齐方式，分隔行不会退化为默认格式
    REQUIRE(reparsed.alignments[2] == TableAlignment::CENTER);
    REQUIRE(reparsed.rows[0].size() == 3);
    REQUIRE(reparsed.rows[2].size() == 3);
    REQUIRE(reparsed.rows[2][2].empty());
}

TEST_CASE("表格网格：任意行列位置插入与删除", "[table]")
{
    using namespace easypad;

    const std::string source =
        "| A | B | C |\n"
        "| --- | :---: | ---: |\n"
        "| 1 | 2 | 3 |\n"
        "| 4 | 5 | 6 |\n";
    const auto makeGrid = [&]()
    {
        ParsedTable parsed;
        REQUIRE(parseMarkdownTableAt(source, source.find("| 1"), parsed));
        return buildTableGrid(parsed);
    };

    // 表头之前插入：新行成为表头，原表头顺延为数据行。
    TableGrid beforeHeader = makeGrid();
    insertTableGridRow(beforeHeader, 0);
    REQUIRE(beforeHeader.cells.size() == 4);
    CHECK(beforeHeader.cells[0][0].text.empty());
    CHECK(beforeHeader.cells[1][0].text == "A");
    CHECK(beforeHeader.cells[2][0].text == "1");

    // 两行数据之间插入与末尾插入。
    TableGrid middleRow = makeGrid();
    insertTableGridRow(middleRow, 2);
    REQUIRE(middleRow.cells.size() == 4);
    CHECK(middleRow.cells[1][0].text == "1");
    CHECK(middleRow.cells[2][0].text.empty());
    CHECK(middleRow.cells[3][0].text == "4");
    TableGrid endRow = makeGrid();
    insertTableGridRow(endRow, 3);
    REQUIRE(endRow.cells.size() == 4);
    CHECK(endRow.cells[3][0].text.empty());
    const std::string rowRebuilt = serializeTableGrid(endRow, "\n");
    ParsedTable rowReparsed;
    REQUIRE(parseMarkdownTableAt(rowRebuilt, 0, rowReparsed));
    CHECK(rowReparsed.rows.size() == 4);
    CHECK(rowReparsed.rows[2][0] == "4");

    // 最左侧、两列之间与最右侧插入列，所有单元格与对齐数量同步扩展。
    for (const int index : { 0, 2, 3 })
    {
        TableGrid columns = makeGrid();
        insertTableGridColumn(columns, index);
        REQUIRE(columns.columns == 4);
        REQUIRE(columns.alignments.size() == 4);
        for (const auto& row : columns.cells)
        {
            REQUIRE(static_cast<int>(row.size()) == 4);
            CHECK(row[static_cast<std::size_t>(index)].text.empty());
        }
        ParsedTable reparsed;
        const std::string rebuilt = serializeTableGrid(columns, "\n");
        REQUIRE(parseMarkdownTableAt(rebuilt, 0, reparsed));
        CHECK(reparsed.rows[0].size() == 4);
        CHECK(reparsed.rows[2].size() == 4);
        const PreviewDocument preview = buildMarkdownPreview(rebuilt);
        REQUIRE(preview.tables.size() == 1);
        CHECK(preview.tables.front().columnCount == 4);
    }

    // 删除任意数据行与首尾列。
    TableGrid removeRows = makeGrid();
    REQUIRE(eraseTableGridSelection(removeRows, 1, 1, -1, -1));
    REQUIRE(removeRows.cells.size() == 2);
    CHECK(removeRows.cells[1][0].text == "4");
    REQUIRE(eraseTableGridSelection(removeRows, 1, 1, -1, -1));
    CHECK(removeRows.cells.size() == 1);

    TableGrid removeFirstColumn = makeGrid();
    REQUIRE(eraseTableGridSelection(removeFirstColumn, -1, -1, 0, 0));
    CHECK(removeFirstColumn.columns == 2);
    CHECK(removeFirstColumn.cells[0][0].text == "B");
    CHECK(removeFirstColumn.cells[2][1].text == "6");

    TableGrid removeLastColumn = makeGrid();
    REQUIRE(eraseTableGridSelection(removeLastColumn, -1, -1, 2, 2));
    CHECK(removeLastColumn.columns == 2);
    CHECK(removeLastColumn.cells[0][1].text == "B");
    CHECK(removeLastColumn.cells[2][1].text == "5");

    // 合并区域跨越插入边界时自动扩展跨度，结构仍可重新解析。
    TableGrid merged = makeGrid();
    REQUIRE(mergeTableGridCells(merged, 1, 0, 1, 1));
    insertTableGridColumn(merged, 1);
    REQUIRE(merged.columns == 4);
    CHECK(merged.cells[1][0].hspan == 3);
    CHECK(merged.cells[1][1].covered);
    CHECK(merged.cells[1][3].text == "3");
    ParsedTable mergedReparsed;
    const std::string mergedRebuilt = serializeTableGrid(merged, "\n");
    REQUIRE(parseMarkdownTableAt(mergedRebuilt, 0, mergedReparsed));
    CHECK(mergedReparsed.rows.size() == 3);
    CHECK(mergedReparsed.rows[1].size() == 4);
}

TEST_CASE("会话：多文档与未保存内容可完整还原", "[session]")
{
    using namespace easypad;

    const std::filesystem::path path =
        TestTempRoot() / "easypad-session-roundtrip.json";

    SessionState state;
    state.activeIndex = 1;
    {
        SessionDocumentState document;
        document.path = L"C:\\docs\\a.md";
        document.name = L"a.md";
        document.language = TextLanguage::MARKDOWN;
        document.encoding = TextEncoding::UTF8_BOM;
        document.eol = EolStyle::CRLF;
        document.text = "# 标题\n\n未保存的修改\n";
        document.caret = 7;
        document.dirty = true;
        document.tabColor = 0xFF18BDB3u;
        state.documents.push_back(document);
    }
    {
        SessionDocumentState document;
        document.name = L"未命名-1.txt";
        document.language = TextLanguage::PLAIN_TEXT;
        document.text = "草稿内容";
        document.savedText = "初始内容";
        document.hasSavedText = true;
        document.caret = 6;
        document.dirty = true;
        document.tabColor = 0xFF000000u;  // 黑色须与"默认 0"区分
        state.documents.push_back(document);
    }

    std::string error;
    REQUIRE(SaveSessionState(state, path.wstring(), error));

    SessionState loaded;
    REQUIRE(LoadSessionState(path.wstring(), loaded, error));
    REQUIRE(loaded.activeIndex == 1);
    REQUIRE(loaded.documents.size() == 2);
    REQUIRE(loaded.documents[0].path == L"C:\\docs\\a.md");
    REQUIRE(loaded.documents[0].language == TextLanguage::MARKDOWN);
    REQUIRE(loaded.documents[0].encoding == TextEncoding::UTF8_BOM);
    REQUIRE(loaded.documents[0].eol == EolStyle::CRLF);
    REQUIRE(loaded.documents[0].text == "# 标题\n\n未保存的修改\n");
    REQUIRE(loaded.documents[0].caret == 7);
    REQUIRE(loaded.documents[0].dirty);
    REQUIRE(loaded.documents[0].tabColor == 0xFF18BDB3u);
    REQUIRE(loaded.documents[1].path.empty());
    REQUIRE(loaded.documents[1].text == "草稿内容");
    REQUIRE(loaded.documents[1].hasSavedText);
    REQUIRE(loaded.documents[1].savedText == "初始内容");
    REQUIRE(loaded.documents[1].dirty);
    REQUIRE(loaded.documents[1].tabColor == 0xFF000000u);

    // 模拟跨重启：再次读取同一文件，内容保持一致
    SessionState restarted;
    REQUIRE(LoadSessionState(path.wstring(), restarted, error));
    REQUIRE(restarted.documents.size() == 2);
    REQUIRE(restarted.documents[1].text == "草稿内容");

    std::error_code code;
    std::filesystem::remove(path, code);
}

TEST_CASE("会话：损坏文件不破坏旧快照且可覆盖保存", "[session]")
{
    using namespace easypad;

    const std::filesystem::path path =
        TestTempRoot() / "easypad-session-corrupt.json";

    SessionState first;
    first.activeIndex = 0;
    SessionDocumentState document;
    document.name = L"未命名-1.txt";
    document.text = "旧内容";
    document.caret = 3;
    first.documents.push_back(document);

    std::string error;
    REQUIRE(SaveSessionState(first, path.wstring(), error));

    // 模拟异常退出导致的半截/损坏文件
    {
        std::ofstream broken(path, std::ios::binary | std::ios::trunc);
        broken << "{\"version\":1,\"documents\":[{\"text\":";
    }

    SessionState untouched;
    untouched.activeIndex = 42;
    REQUIRE_FALSE(LoadSessionState(path.wstring(), untouched, error));
    REQUIRE(untouched.activeIndex == 42);
    REQUIRE(untouched.documents.empty());

    // 损坏后仍可原子覆盖为新的有效快照
    SessionState second;
    second.activeIndex = 0;
    SessionDocumentState replacement;
    replacement.name = L"未命名-2.txt";
    replacement.text = "新内容";
    replacement.caret = 2;
    second.documents.push_back(replacement);
    REQUIRE(SaveSessionState(second, path.wstring(), error));

    SessionState loaded;
    REQUIRE(LoadSessionState(path.wstring(), loaded, error));
    REQUIRE(loaded.documents.size() == 1);
    REQUIRE(loaded.documents[0].text == "新内容");
    REQUIRE(loaded.documents[0].caret == 2);

    std::error_code code;
    std::filesystem::remove(path, code);
}

TEST_CASE("会话：标签颜色缺失或非法时回退默认", "[session]")
{
    using namespace easypad;

    const std::filesystem::path path =
        TestTempRoot() / "easypad-session-tabcolor.json";

    // 旧版本会话文件没有 tabColor 字段，应回退为默认 0。
    {
        std::ofstream legacy(path, std::ios::binary | std::ios::trunc);
        legacy << "{\"version\":1,\"activeIndex\":0,\"documents\":["
               << "{\"path\":\"\",\"name\":\"a.txt\",\"language\":\"纯文本\","
               << "\"encoding\":\"UTF-8\",\"eol\":\"CRLF\",\"caret\":0,"
               << "\"dirty\":false,\"text\":\"x\"}]}";
    }
    std::string error;
    SessionState loaded;
    REQUIRE(LoadSessionState(path.wstring(), loaded, error));
    REQUIRE(loaded.documents.size() == 1);
    REQUIRE(loaded.documents[0].tabColor == 0);

    // 非法色值（未带 0xFF 前缀）同样回退为默认。
    {
        std::ofstream invalid(path, std::ios::binary | std::ios::trunc);
        invalid << "{\"version\":1,\"activeIndex\":0,\"documents\":["
                << "{\"name\":\"a.txt\",\"text\":\"x\",\"tabColor\":123}]}";
    }
    SessionState reloaded;
    REQUIRE(LoadSessionState(path.wstring(), reloaded, error));
    REQUIRE(reloaded.documents.size() == 1);
    REQUIRE(reloaded.documents[0].tabColor == 0);

    std::error_code code;
    std::filesystem::remove(path, code);
}

TEST_CASE("会话：最近文件列表往返保留顺序且旧文件默认空", "[session]")
{
    using namespace easypad;

    const std::filesystem::path path =
        TestTempRoot() / "easypad-session-recent.json";

    SessionState state;
    state.activeIndex = 0;
    SessionDocumentState document;
    document.name = L"a.md";
    document.text = "x";
    state.documents.push_back(document);
    state.recentFiles = {
        L"C:\\docs\\最新.md",
        L"C:\\docs\\with space\\b.md",
        L"",
        L"D:\\work\\c.md",
    };

    std::string error;
    REQUIRE(SaveSessionState(state, path.wstring(), error));

    SessionState loaded;
    REQUIRE(LoadSessionState(path.wstring(), loaded, error));
    REQUIRE(loaded.recentFiles.size() == 3);
    REQUIRE(loaded.recentFiles[0] == L"C:\\docs\\最新.md");
    REQUIRE(loaded.recentFiles[1] == L"C:\\docs\\with space\\b.md");
    REQUIRE(loaded.recentFiles[2] == L"D:\\work\\c.md");

    // 旧版本会话文件缺少 recentFiles 字段时保持空列表。
    {
        std::ofstream legacy(path, std::ios::binary | std::ios::trunc);
        legacy << "{\"version\":1,\"activeIndex\":0,\"documents\":["
               << "{\"name\":\"a.txt\",\"text\":\"x\"}]}";
    }
    SessionState legacyLoaded;
    REQUIRE(LoadSessionState(path.wstring(), legacyLoaded, error));
    REQUIRE(legacyLoaded.recentFiles.empty());

    std::error_code code;
    std::filesystem::remove(path, code);
}

TEST_CASE("会话：文件缺失返回失败且活动索引越界自动回退", "[session]")
{
    using namespace easypad;

    const std::filesystem::path missing =
        TestTempRoot() / "easypad-session-missing.json";
    std::error_code code;
    std::filesystem::remove(missing, code);

    SessionState state;
    std::string error;
    REQUIRE_FALSE(LoadSessionState(missing.wstring(), state, error));

    const std::filesystem::path path =
        TestTempRoot() / "easypad-session-active-index.json";
    SessionState saved;
    saved.activeIndex = 9;
    SessionDocumentState document;
    document.name = L"未命名-1.txt";
    document.text = "x";
    saved.documents.push_back(document);
    REQUIRE(SaveSessionState(saved, path.wstring(), error));

    SessionState loaded;
    REQUIRE(LoadSessionState(path.wstring(), loaded, error));
    REQUIRE(loaded.activeIndex == 0);
    std::filesystem::remove(path, code);
}

TEST_CASE("会话写入器：快速提交保留最新独立快照且 Flush 排空", "[session]")
{
    using namespace easypad;

    const std::filesystem::path path =
        TestTempRoot() / "easypad-session-writer-latest.json";
    std::error_code code;
    std::filesystem::remove(path, code);

    SessionWriter writer(path.wstring());
    std::string error = "旧错误";
    REQUIRE(writer.Flush(error));
    REQUIRE(error.empty());
    REQUIRE_FALSE(std::filesystem::exists(path));

    SessionState state;
    state.activeIndex = 0;
    state.documents.resize(1);
    state.documents[0].name = L"草稿.txt";
    state.documents[0].dirty = true;
    for (int index = 0; index < 500; ++index)
    {
        state.documents[0].text = "snapshot-" + std::to_string(index);
        writer.Submit(state);
    }
    state.documents[0].text = "提交后修改不应影响快照";
    REQUIRE(writer.Flush(error));
    REQUIRE(error.empty());

    SessionState loaded;
    REQUIRE(LoadSessionState(path.wstring(), loaded, error));
    REQUIRE(loaded.activeIndex == 0);
    REQUIRE(loaded.documents.size() == 1);
    REQUIRE(loaded.documents[0].text == "snapshot-499");
    REQUIRE(loaded.documents[0].dirty);
    REQUIRE_FALSE(std::filesystem::exists(path.wstring() + L".tmp"));

    state.documents[0].text = "Flush 后仍可继续提交";
    writer.Submit(std::move(state));
    REQUIRE(writer.Flush(error));
    REQUIRE(LoadSessionState(path.wstring(), loaded, error));
    REQUIRE(loaded.documents[0].text == "Flush 后仍可继续提交");
    REQUIRE(writer.Flush(error));
    REQUIRE(error.empty());
    std::filesystem::remove(path, code);
}

TEST_CASE("会话写入器：析构排空最后一次提交", "[session]")
{
    using namespace easypad;

    const std::filesystem::path path =
        TestTempRoot() / "easypad-session-writer-destructor.json";
    std::error_code code;
    std::filesystem::remove(path, code);
    {
        SessionWriter writer(path.wstring());
        for (int index = 0; index < 100; ++index)
        {
            SessionState state;
            state.activeIndex = 0;
            state.documents.resize(1);
            state.documents[0].text = "destructor-" + std::to_string(index);
            writer.Submit(std::move(state));
        }
    }

    SessionState loaded;
    std::string error;
    REQUIRE(LoadSessionState(path.wstring(), loaded, error));
    REQUIRE(loaded.documents.size() == 1);
    REQUIRE(loaded.documents[0].text == "destructor-99");
    REQUIRE_FALSE(std::filesystem::exists(path.wstring() + L".tmp"));
    std::filesystem::remove(path, code);
}

TEST_CASE("会话写入器：写入失败可查询且后续提交可恢复", "[session]")
{
    using namespace easypad;

    const std::filesystem::path parent =
        TestTempRoot() / "easypad-session-writer-blocked";
    const std::filesystem::path path = parent / "session.json";
    std::error_code code;
    std::filesystem::remove_all(parent, code);
    {
        std::ofstream blocker(parent, std::ios::binary);
        blocker << "普通文件不能作为父目录";
        REQUIRE(blocker.good());
    }

    SessionWriter writer(path.wstring());
    SessionState state;
    state.activeIndex = 0;
    state.documents.resize(1);
    state.documents[0].text = "失败的快照";
    writer.Submit(state);
    std::string error;
    REQUIRE_FALSE(writer.Flush(error));
    REQUIRE_FALSE(error.empty());
    const std::string failedError = error;
    error.clear();
    REQUIRE_FALSE(writer.Flush(error));
    REQUIRE(error == failedError);

    REQUIRE(std::filesystem::remove(parent));
    state.documents[0].text = "恢复后的最新快照";
    writer.Submit(std::move(state));
    REQUIRE(writer.Flush(error));
    REQUIRE(error.empty());
    SessionState loaded;
    REQUIRE(LoadSessionState(path.wstring(), loaded, error));
    REQUIRE(loaded.documents.size() == 1);
    REQUIRE(loaded.documents[0].text == "恢复后的最新快照");
    REQUIRE_FALSE(std::filesystem::exists(path.wstring() + L".tmp"));
    std::filesystem::remove_all(parent, code);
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

TEST_CASE("文档对比：相同内容与空行拆分", "[diff]")
{
    using namespace easypad;

    const DiffResult same = computeDiff("alpha\nbeta\n", "alpha\nbeta\n");
    REQUIRE(same.identical);
    REQUIRE(same.hunks.empty());
    REQUIRE(same.leftLineCount == 2);
    REQUIRE(same.rightLineCount == 2);

    REQUIRE(splitLines("").empty());
    REQUIRE(splitLines("a\r\nb\r\n") == std::vector<std::string>{ "a", "b" });
    REQUIRE(splitLines("a\n\nb") == std::vector<std::string>{ "a", "", "b" });
}

TEST_CASE("文档对比：新增与删除行", "[diff]")
{
    using namespace easypad;

    const DiffResult added = computeDiff("a\nb\n", "a\nx\nb\n");
    REQUIRE_FALSE(added.identical);
    REQUIRE(added.addedHunks == 1);
    REQUIRE(added.hunks.size() == 1);
    const DiffHunk& addedHunk = added.hunks[0];
    REQUIRE(addedHunk.kind == DiffChangeKind::ADDED);
    REQUIRE(addedHunk.leftStartLine == 1);
    REQUIRE(addedHunk.leftLineCount == 0);
    REQUIRE(addedHunk.rightStartLine == 1);
    REQUIRE(addedHunk.rightLineCount == 1);
    REQUIRE(addedHunk.lines.size() == 1);
    REQUIRE(addedHunk.lines[0].leftLine == -1);
    REQUIRE(addedHunk.lines[0].rightLine == 1);
    REQUIRE(addedHunk.lines[0].kind == DiffChangeKind::ADDED);

    const DiffResult removed = computeDiff("a\nx\nb\n", "a\nb\n");
    REQUIRE_FALSE(removed.identical);
    REQUIRE(removed.removedHunks == 1);
    REQUIRE(removed.hunks.size() == 1);
    REQUIRE(removed.hunks[0].kind == DiffChangeKind::REMOVED);
    REQUIRE(removed.hunks[0].leftLineCount == 1);
    REQUIRE(removed.hunks[0].rightLineCount == 0);
    REQUIRE(removed.hunks[0].lines[0].leftLine == 1);
    REQUIRE(removed.hunks[0].lines[0].rightLine == -1);
}

TEST_CASE("文档对比：行内字符级差异", "[diff]")
{
    using namespace easypad;

    const std::string left = "hello world";
    const std::string right = "hello brave world";
    const DiffResult modified = computeDiff(left, right);
    REQUIRE_FALSE(modified.identical);
    REQUIRE(modified.modifiedHunks == 1);
    REQUIRE(modified.hunks.size() == 1);
    const DiffHunk& hunk = modified.hunks[0];
    REQUIRE(hunk.kind == DiffChangeKind::MODIFIED);
    REQUIRE(hunk.leftLineCount == 1);
    REQUIRE(hunk.rightLineCount == 1);
    REQUIRE(hunk.lines.size() == 1);
    REQUIRE(hunk.lines[0].kind == DiffChangeKind::MODIFIED);
    REQUIRE(hunk.lines[0].leftRanges.empty());
    REQUIRE(hunk.lines[0].rightRanges.size() == 1);
    REQUIRE(right.substr(hunk.lines[0].rightRanges[0].start,
        hunk.lines[0].rightRanges[0].length) == "brave ");

    // UTF-8 中文按码点比较，区间保持完整字符边界。
    const std::string chineseLeft = "你好世界";
    const std::string chineseRight = "你好新世界";
    const DiffResult chinese = computeDiff(chineseLeft, chineseRight);
    REQUIRE(chinese.hunks.size() == 1);
    REQUIRE(chinese.hunks[0].lines.size() == 1);
    REQUIRE(chinese.hunks[0].lines[0].leftRanges.empty());
    REQUIRE(chinese.hunks[0].lines[0].rightRanges.size() == 1);
    const DiffRange& chineseRange = chinese.hunks[0].lines[0].rightRanges[0];
    REQUIRE(chineseRight.substr(chineseRange.start, chineseRange.length) == "新");

    const DiffResult replaced = computeDiff("abc", "axc");
    REQUIRE(replaced.hunks.size() == 1);
    REQUIRE(replaced.hunks[0].lines[0].leftRanges.size() == 1);
    REQUIRE(replaced.hunks[0].lines[0].rightRanges.size() == 1);
    REQUIRE(replaced.hunks[0].lines[0].leftRanges[0].start == 1);
    REQUIRE(replaced.hunks[0].lines[0].rightRanges[0].start == 1);
}

TEST_CASE("文档对比：多个差异与修改块内配对", "[diff]")
{
    using namespace easypad;

    const DiffResult result = computeDiff("one\ntwo\nthree\nfour\n",
        "one\nTWO\nthree\nfour\nfive\n");
    REQUIRE(result.hunks.size() == 2);
    REQUIRE(result.modifiedHunks == 1);
    REQUIRE(result.addedHunks == 1);
    REQUIRE(result.hunks[0].kind == DiffChangeKind::MODIFIED);
    REQUIRE(result.hunks[0].leftStartLine == 1);
    REQUIRE(result.hunks[0].rightStartLine == 1);
    REQUIRE(result.hunks[1].kind == DiffChangeKind::ADDED);
    REQUIRE(result.hunks[1].rightStartLine == 4);

    // 变更块内行数不一致时：相似行配对为修改，多出的行拆成独立的删除差异点。
    const DiffResult uneven = computeDiff("a\nb\nc", "a\nx");
    REQUIRE(uneven.hunks.size() == 2);
    REQUIRE(uneven.hunks[0].kind == DiffChangeKind::MODIFIED);
    REQUIRE(uneven.hunks[0].leftStartLine == 1);
    REQUIRE(uneven.hunks[0].rightStartLine == 1);
    REQUIRE(uneven.hunks[0].leftLineCount == 1);
    REQUIRE(uneven.hunks[0].rightLineCount == 1);
    REQUIRE(uneven.hunks[0].lines[0].leftLine == 1);
    REQUIRE(uneven.hunks[0].lines[0].rightLine == 1);
    REQUIRE(uneven.hunks[1].kind == DiffChangeKind::REMOVED);
    REQUIRE(uneven.hunks[1].leftStartLine == 2);
    REQUIRE(uneven.hunks[1].leftLineCount == 1);
    REQUIRE(uneven.hunks[1].lines[0].leftLine == 2);
    REQUIRE(uneven.hunks[1].lines[0].rightLine == -1);
}

TEST_CASE("文档对比：修改、新增、删除混合场景", "[diff]")
{
    using namespace easypad;

    const std::string leftText =
        "alpha\nbeta\ngamma\ndelta\nepsilon\ngreeting: hello\n";
    const std::string rightText =
        "alpha\nbeta\ndelta\nepsilon\nzeta\ngreeting: hello world\n";
    const DiffResult result = computeDiff(leftText, rightText);

    REQUIRE(result.hunks.size() == 3);
    REQUIRE(result.removedHunks == 1);
    REQUIRE(result.addedHunks == 1);
    REQUIRE(result.modifiedHunks == 1);

    REQUIRE(result.hunks[0].kind == DiffChangeKind::REMOVED);
    REQUIRE(result.hunks[0].leftStartLine == 2);
    REQUIRE(result.hunks[0].leftLineCount == 1);

    REQUIRE(result.hunks[1].kind == DiffChangeKind::ADDED);
    REQUIRE(result.hunks[1].rightStartLine == 4);
    REQUIRE(result.hunks[1].rightLineCount == 1);

    REQUIRE(result.hunks[2].kind == DiffChangeKind::MODIFIED);
    REQUIRE(result.hunks[2].leftStartLine == 5);
    REQUIRE(result.hunks[2].rightStartLine == 5);
    REQUIRE(result.hunks[2].lines.size() == 1);
    REQUIRE(result.hunks[2].lines[0].leftRanges.empty());
    REQUIRE(result.hunks[2].lines[0].rightRanges.size() == 1);
    const DiffRange& range = result.hunks[2].lines[0].rightRanges[0];
    REQUIRE(range.start == 15);
    REQUIRE(range.length == 6);
}

TEST_CASE("标签排序：槽位计算与高频快速拖动稳定性", "[tab]")
{
    using namespace easypad;

    // 基本落点：拖到中间 / 最前 / 末尾
    REQUIRE(taborder::buildOrder(4, 0, 2) == std::vector<int>{ 1, 2, 0, 3 });
    REQUIRE(taborder::buildOrder(4, 3, 0) == std::vector<int>{ 3, 0, 1, 2 });
    REQUIRE(taborder::buildOrder(1, 0, 0) == std::vector<int>{ 0 });

    // 越过首尾的落点被夹取，保证拖到标签栏外也能得到确定结果
    REQUIRE(taborder::buildOrder(3, 2, 99) == std::vector<int>{ 0, 1, 2 });
    REQUIRE(taborder::buildOrder(3, 0, -5) == std::vector<int>{ 0, 1, 2 });
    REQUIRE(taborder::buildOrder(3, 1, -1) == std::vector<int>{ 1, 0, 2 });

    // 非法的被拖动下标返回空顺序（调用方应视为无操作）
    REQUIRE(taborder::buildOrder(3, -1, 0).empty());
    REQUIRE(taborder::buildOrder(3, 3, 0).empty());
    REQUIRE(taborder::buildOrder(0, 0, 0).empty());

    // 排列校验必须拒绝重复与越界，避免重排下标错乱
    REQUIRE(taborder::isPermutation({ 2, 0, 3, 1 }, 4));
    REQUIRE_FALSE(taborder::isPermutation({ 2, 0, 2, 1 }, 4));
    REQUIRE_FALSE(taborder::isPermutation({ 0, 1, 2 }, 4));
    REQUIRE_FALSE(taborder::isPermutation({ 0, 1, 4, 3 }, 4));
    REQUIRE(taborder::isPermutation({}, 0));
    REQUIRE(taborder::slotOf({ 2, 0, 3, 1 }, 3) == 2);
    REQUIRE(taborder::slotOf({ 2, 0, 3, 1 }, 9) == -1);

    // 高频 / 快速拖动模拟：相邻互换、首尾甩动与随机落点交替 2000 次，
    // 每一步都必须是合法排列，且被拖动标签恰好出现在落点槽位。
    constexpr int kCount = 8;
    std::vector<int> current;
    current.reserve(kCount);
    for (int index = 0; index < kCount; ++index)
    {
        current.push_back(index);
    }

    unsigned seed = 0x12345678u;
    const auto nextRandom = [&seed]()
    {
        seed = seed * 1664525u + 1013904223u;
        return seed;
    };

    for (int step = 0; step < 2000; ++step)
    {
        const int fromSlot = static_cast<int>(nextRandom() % kCount);
        int toSlot = static_cast<int>(nextRandom() % kCount);
        if (step % 3 == 0)
        {
            // 快速小幅拖动：只与相邻槽位互换，最容易触发连续落位
            toSlot = std::min(kCount - 1, std::max(0, fromSlot + ((step & 2) ? 1 : -1)));
        }
        const int draggedDoc = current[static_cast<std::size_t>(fromSlot)];
        const std::vector<int> result = taborder::buildOrder(kCount, draggedDoc, toSlot);
        INFO("step=" << step << " from=" << fromSlot << " to=" << toSlot);
        REQUIRE(taborder::isPermutation(result, kCount));
        REQUIRE(result[static_cast<std::size_t>(std::clamp(toSlot, 0, kCount - 1))] == draggedDoc);
        current = result;
    }

    for (int slot = 0; slot < kCount; ++slot)
    {
        REQUIRE(taborder::slotOf(current, current[static_cast<std::size_t>(slot)]) == slot);
    }
}

TEST_CASE("分屏滚动同步：进度换算、速度与边界", "[scrollsync]")
{
    using namespace easypad::scrollSync;

    const auto nearlyEqual = [](float value, float expected)
    {
        return std::fabs(value - expected) <= 1e-5f;
    };

    // 不同内容长度：编辑区按行、预览区按像素，同一进度映射到各自范围。
    REQUIRE(ratioFromOffset(0.0f, 1000.0f) == 0.0f);
    REQUIRE(nearlyEqual(ratioFromOffset(500.0f, 1000.0f), 0.5f));
    REQUIRE(nearlyEqual(ratioFromOffset(9000.0f, 10000.0f), 0.9f));
    REQUIRE(nearlyEqual(ratioFromOffset(250.0f, 500.0f), 0.5f));
    REQUIRE(nearlyEqual(offsetFromRatio(0.5f, 300.0f), 150.0f));
    REQUIRE(nearlyEqual(offsetFromRatio(0.5f, 12000.0f), 6000.0f));

    // 越界输入统一收敛到 [0, 1]，避免两侧出现负偏移或越过底部。
    REQUIRE(ratioFromOffset(-20.0f, 100.0f) == 0.0f);
    REQUIRE(ratioFromOffset(200.0f, 100.0f) == 1.0f);
    REQUIRE(clampRatio(1.5f) == 1.0f);
    REQUIRE(clampRatio(-0.5f) == 0.0f);
    REQUIRE(nearlyEqual(offsetFromRatio(2.0f, 300.0f), 300.0f));
    REQUIRE(offsetFromRatio(-1.0f, 300.0f) == 0.0f);

    // 不同滚动速度：1/4 格、1 格、3 格，步长固定时进度增量成比例。
    REQUIRE(nearlyEqual(advanceRatio(0.5f, 1.0f, 3.0f, 300.0f), 0.49f));
    REQUIRE(nearlyEqual(advanceRatio(0.5f, 3.0f, 3.0f, 300.0f), 0.47f));
    REQUIRE(nearlyEqual(advanceRatio(0.5f, 0.25f, 3.0f, 300.0f), 0.4975f));
    REQUIRE(nearlyEqual(advanceRatio(0.5f, 1.0f, 3.0f, 1000.0f), 0.497f));

    // 反向滚动（滚轮向上）进度增加。
    REQUIRE(nearlyEqual(advanceRatio(0.5f, -1.0f, 3.0f, 300.0f), 0.51f));

    // 边界：到顶/到底后继续滚动保持不动，两侧因此同步停止。
    REQUIRE(advanceRatio(0.0f, 1.0f, 3.0f, 300.0f) == 0.0f);
    REQUIRE(advanceRatio(1.0f, -1.0f, 3.0f, 300.0f) == 1.0f);
    REQUIRE(advanceRatio(0.99f, -1.0f, 30.0f, 300.0f) == 1.0f);

    // 不可滚动（范围为 0）时保持进度不变；非法数值按边界处理。
    REQUIRE(nearlyEqual(advanceRatio(0.5f, 1.0f, 3.0f, 0.0f), 0.5f));
    REQUIRE(ratioFromOffset(10.0f, 0.0f) == 0.0f);
    REQUIRE(offsetFromRatio(0.5f, 0.0f) == 0.0f);
    REQUIRE(clampRatio(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
}

TEST_CASE("预览滚动锚点：跳过空白/公式占位行且匹配最近可见行", "[scrollsync]")
{
    using namespace easypad::scrollSync;

    // 空白、NBSP 占位行不可作为锚点文本；普通文字才可见。
    REQUIRE_FALSE(hasVisibleAnchorText(L""));
    REQUIRE_FALSE(hasVisibleAnchorText(L" "));
    REQUIRE_FALSE(hasVisibleAnchorText(L"\u00A0 \t"));
    REQUIRE(hasVisibleAnchorText(L"正文段落"));
    REQUIRE(hasVisibleAnchorText(L" \u00A0 公式说明"));

    // 复现点击数学公式时的预览行模型：块级公式占位行在 plainLines 中只是单个空格，
    // 与内联卡片占位行 / 空白行完全相同。
    const std::vector<std::wstring> before = {
        L"数学公式交互验证",
        L"正文段落一",
        L" ",
        L" ",
        L"正文段落二",
        L" ",
    };
    const int topLine = 3;   // 滚轮向上动画停在公式占位行
    const int anchorLine = findAnchorLine(before, topLine);
    REQUIRE(anchorLine == 1);   // 向上取最近可见文本，不取重复空格占位行
    REQUIRE(before[static_cast<std::size_t>(anchorLine)] == L"正文段落一");

    // 点击公式后该占位行被内联卡片占位行替换，紧邻正文行位置不变：
    // 新预览中应命中原锚点行（或其最近同文本行），而不是文档顶部第一处空格。
    const std::vector<std::wstring> after = {
        L"数学公式交互验证",
        L"正文段落一",
        L" ",
        L" ",
        L" ",
        L"正文段落二",
        L" ",
    };
    const int match = findNearestAnchorMatch(after, anchorLine, before[1], 32);
    REQUIRE(match == 1);
    REQUIRE(match != 0);

    // 仅含占位行的文档没有可用文本锚点，不返回任何行（调用方回退到比例恢复）。
    const std::vector<std::wstring> onlyPlaceholders = { L" ", L"\u00A0", L"  " };
    REQUIRE(findAnchorLine(onlyPlaceholders, 1) == -1);
    REQUIRE(findNearestAnchorMatch(after, 4, L" ", 32) == -1);
    REQUIRE(findNearestAnchorMatch(after, 4, L"\u00A0", 32) == -1);

    // 重复可见文本也应选择距离锚点最近的一行，而非最近邻搜索窗口的第一行。
    const std::vector<std::wstring> repeated = {
        L"重复段落", L"其他内容", L"重复段落", L"其他内容",
        L"重复段落", L"其他内容", L"唯一结尾",
    };
    REQUIRE(findNearestAnchorMatch(repeated, 4, L"重复段落", 32) == 4);
    // 等距 2 / 4 时优先下方行（内容新增通常使后续行下移）。
    REQUIRE(findNearestAnchorMatch(repeated, 3, L"重复段落", 1) == 4);
    REQUIRE(findNearestAnchorMatch(repeated, 5, L"重复段落", 1) == 4);

    // 顶行为占位行且文档开头无可见行时，向下取最近可见行；全空列表安全返回 -1。
    const std::vector<std::wstring> leadingPlaceholder = { L" ", L" ", L"标题" };
    REQUIRE(findAnchorLine(leadingPlaceholder, 0) == 2);
    REQUIRE(findAnchorLine({}, 0) == -1);
    REQUIRE(findAnchorLine(leadingPlaceholder, 5) == -1);
}

TEST_CASE("主题：midnight 为默认深色主题且切换可持久化", "[theme]")
{
    using namespace easypad;

    // 内置目录：midnight 必须是首项，所有内置主题 JSON 均可解析且 ID 唯一。
    std::vector<std::string> ids;
    ThemeConfig midnight;
    ThemeConfig forest;
    for (const std::string& json : BuiltinThemeJson())
    {
        ThemeConfig config;
        std::string error;
        INFO(error);
        REQUIRE(ParseThemeConfig(json, config, error));
        if (config.id == kDefaultThemeId)
        {
            midnight = config;
        }
        if (config.id == "forest")
        {
            forest = config;
        }
        ids.push_back(config.id);
    }
    REQUIRE(!ids.empty());
    CHECK(ids.front() == kDefaultThemeId);
    CHECK(kDefaultThemeId == std::string("midnight"));
    const std::set<std::string> uniqueIds(ids.begin(), ids.end());
    CHECK(uniqueIds.size() == ids.size());

    // midnight 作为默认深色主题：基础色与语法色与任务书配色一致。
    CHECK(midnight.name == "Midnight");
    CHECK(midnight.dark);
    CHECK(midnight.background == 0x171D27u);
    CHECK(midnight.surface == 0x202936u);
    CHECK(midnight.text == 0xD6DEEBu);
    CHECK(midnight.textSecondary == 0x8795A8u);
    CHECK(midnight.border == 0x303A49u);
    CHECK(midnight.selection == 0x344966u);
    CHECK(midnight.gutterForeground == 0x68778Bu);
    CHECK(midnight.currentLine == 0x222B38u);
    CHECK(midnight.indentGuide == 0x344050u);
    CHECK(midnight.editorBackground == 0x171D27u);
    CHECK(midnight.editorText == 0xD6DEEBu);
    CHECK(midnight.syntax.keyword == 0xC792EAu);
    CHECK(midnight.syntax.function == 0x82AAFFu);
    CHECK(midnight.syntax.string == 0xC3E88Du);
    CHECK(midnight.syntax.number == 0xF78C6Cu);
    CHECK(midnight.syntax.comment == 0x78869Bu);
    CHECK(midnight.syntax.type == 0xFFCB6Bu);
    CHECK(midnight.syntax.op == 0x89DDFFu);
    CHECK(midnight.syntax.error == 0xF07178u);

    // forest 的关键配色与 Velora 参考一致，保证全局样式变量完整。
    CHECK(forest.name == "Forest");
    CHECK_FALSE(forest.dark);
    CHECK(forest.accent == 0x287A3Du);
    CHECK(forest.background == 0xFDFFFCu);
    CHECK(forest.surface == 0xF5F8F3u);
    CHECK(forest.surfaceAlt == 0xE8F0E3u);
    CHECK(forest.text == 0x303831u);
    CHECK(forest.textSecondary == 0x56635Au);
    CHECK(forest.border == 0xDDE7D8u);
    CHECK(forest.selection == 0xDCECD6u);
    CHECK(forest.editorBackground == 0xFDFFFCu);
    CHECK(forest.editorText == 0x303831u);
    CHECK(forest.gutterForeground == 0x5F7266u);
    CHECK(forest.syntax.comment == 0x64776Bu);
    CHECK(forest.syntax.keyword == 0x1D4ED8u);
    CHECK(forest.syntax.type == 0x0F766Eu);
    CHECK(forest.syntax.control == 0x7C3AEDu);
    CHECK(forest.syntax.property == 0x3D5A80u);
    CHECK(forest.syntax.string == 0xB45309u);
    CHECK(forest.syntax.number == 0xBE185Du);
    CHECK(forest.syntax.code == 0x4A6352u);
    CHECK(forest.softSage == 0xDCE7DFu);
    CHECK(forest.softBlue == 0xDCE6ECu);
    CHECK(forest.softRose == 0xEBDDDDu);
    CHECK(forest.softSand == 0xEAE3D4u);

    ThemeConfig softRoundTrip;
    std::string softRoundTripError;
    REQUIRE(ParseThemeConfig(SerializeThemeConfig(forest), softRoundTrip, softRoundTripError));
    CHECK(softRoundTrip.softSageTextOnLight == 0x41594Bu);
    CHECK(softRoundTrip.softSageTextOnDark == 0xDEEAE1u);
    CHECK(softRoundTrip.softBlueTextOnLight == 0x405B6Au);
    CHECK(softRoundTrip.softBlueTextOnDark == 0xDFEAF0u);
    CHECK(softRoundTrip.softRoseTextOnLight == 0x704C50u);
    CHECK(softRoundTrip.softRoseTextOnDark == 0xF0E0E0u);
    CHECK(softRoundTrip.softSandTextOnLight == 0x66583Eu);
    CHECK(softRoundTrip.softSandTextOnDark == 0xEFE6D6u);
    for (const auto colors : {
        std::pair{softRoundTrip.softSageTextOnLight, softRoundTrip.softSageTextOnDark},
        std::pair{softRoundTrip.softBlueTextOnLight, softRoundTrip.softBlueTextOnDark},
        std::pair{softRoundTrip.softRoseTextOnLight, softRoundTrip.softRoseTextOnDark},
        std::pair{softRoundTrip.softSandTextOnLight, softRoundTrip.softSandTextOnDark}})
    {
        CHECK(ContrastRatio(colors.first, 0xF8F8F8u) >= 4.5);
        CHECK(ContrastRatio(colors.second, 0x202522u) >= 4.5);
    }

    // 隔离 APPDATA：无设置文件时默认 forest，切换后写盘并在下次加载时生效。
    ScopedEnvironmentVariable appData(L"APPDATA");
    const std::filesystem::path tempRoot =
        TestTempRoot() / "easypad-theme-test";
    std::error_code ignored;
    std::filesystem::remove_all(tempRoot, ignored);
    std::filesystem::create_directories(tempRoot, ignored);
    _wputenv_s(L"APPDATA", tempRoot.wstring().c_str());

    ThemeSystem system;
    system.Load();
    CHECK(system.ActiveId() == kDefaultThemeId);
    CHECK(system.Active().id == kDefaultThemeId);
    CHECK(system.Active().dark);
    CHECK(system.IndexOf(kDefaultThemeId) == 0);

    REQUIRE(system.SetActiveId("dracula", true));
    ThemeSystem reloaded;
    reloaded.Load();
    CHECK(reloaded.ActiveId() == "dracula");
    CHECK(reloaded.Active().dark);

    REQUIRE(reloaded.SetActiveId(kDefaultThemeId, true));
    ThemeSystem restored;
    restored.Load();
    CHECK(restored.ActiveId() == kDefaultThemeId);
    CHECK(restored.Active().accent == 0x82AAFFu);

    std::filesystem::remove_all(tempRoot, ignored);
}

TEST_CASE("主题：柔色强调色文字色满足 WCAG AA", "[theme]")
{
    using namespace easypad;

    // 默认柔色、极端色与高饱和色都应能推导出浅 / 深背景下可读的文字色。
    const uint32_t fills[] = { 0xDCE7DFu, 0xDCE6ECu, 0xEAE3D4u, 0xEBDDDDu,
        0xFFFFFFu, 0x000000u, 0x3B82F6u };
    for (uint32_t fill : fills)
    {
        CHECK(ContrastRatio(DeriveSoftAccentText(fill, false), 0xF8F8F8u) >= 4.5);
        CHECK(ContrastRatio(DeriveSoftAccentText(fill, true), 0x202522u) >= 4.5);
        CHECK(ContrastRatio(DeriveSoftAccentFillText(fill, 0x41594Bu), fill) >= 4.5);
    }
}

TEST_CASE("设置持久化：柔色强调色开关与自定义填充色", "[theme][settings]")
{
    using namespace easypad;

    ScopedEnvironmentVariable appData(L"APPDATA");
    const std::filesystem::path tempRoot =
        TestTempRoot() / "easypad-soft-accent-test";
    std::error_code ignored;
    std::filesystem::remove_all(tempRoot, ignored);
    std::filesystem::create_directories(tempRoot, ignored);
    _wputenv_s(L"APPDATA", tempRoot.wstring().c_str());

    {
        ThemeSystem system;
        system.Load();
        CHECK(system.SoftAccent(SoftAccentRole::SAGE).enabled);
        CHECK(system.SoftAccent(SoftAccentRole::SAGE).fill == 0xDCE7DFu);
        CHECK(system.SoftAccent(SoftAccentRole::SAGE).overrideFill == 0u);

        system.SetSoftAccentEnabled(SoftAccentRole::SAGE, false, false);
        system.SetSoftAccentFill(SoftAccentRole::BLUE, 0xC9D8E4u, true);

        const ThemeConfig resolved = system.Resolved();
        CHECK_FALSE(resolved.softSageEnabled);
        CHECK(resolved.softBlue == 0xC9D8E4u);
        CHECK(ContrastRatio(resolved.softBlueTextOnLight, 0xF8F8F8u) >= 4.5);
        CHECK(ContrastRatio(resolved.softBlueTextOnDark, 0x202522u) >= 4.5);
    }
    {
        ThemeSystem reloaded;
        reloaded.Load();
        CHECK_FALSE(reloaded.SoftAccent(SoftAccentRole::SAGE).enabled);
        CHECK(reloaded.SoftAccent(SoftAccentRole::BLUE).fill == 0xC9D8E4u);
        CHECK(reloaded.SoftAccent(SoftAccentRole::BLUE).overrideFill == 0xC9D8E4u);

        // 恢复主题默认（填充色传 0）后不再保留自定义覆盖。
        reloaded.SetSoftAccentFill(SoftAccentRole::BLUE, 0, true);
        ThemeSystem restored;
        restored.Load();
        CHECK(restored.SoftAccent(SoftAccentRole::BLUE).fill == 0xDCE6ECu);
        CHECK(restored.SoftAccent(SoftAccentRole::BLUE).overrideFill == 0u);
    }

    std::filesystem::remove_all(tempRoot, ignored);
}

TEST_CASE("设置持久化：自动换行保存、重载与损坏回退", "[settings]")
{
    using namespace easypad;

    ScopedEnvironmentVariable appData(L"APPDATA");
    const std::filesystem::path tempRoot =
        TestTempRoot() / "easypad-settings-test";
    std::error_code ignored;
    std::filesystem::remove_all(tempRoot, ignored);
    std::filesystem::create_directories(tempRoot, ignored);
    _wputenv_s(L"APPDATA", tempRoot.wstring().c_str());

    {
        ThemeSystem system;
        system.Load();
        CHECK_FALSE(system.WordWrap());
        REQUIRE(system.SetActiveId("nord", true));
        system.SetWordWrap(true, true);
    }
    {
        // 重启后：自动换行与主题选择都应恢复，且互不影响。
        ThemeSystem reloaded;
        reloaded.Load();
        CHECK(reloaded.WordWrap());
        CHECK(reloaded.ActiveId() == "nord");
        reloaded.SetWordWrap(false, true);
    }
    {
        ThemeSystem reloaded;
        reloaded.Load();
        CHECK_FALSE(reloaded.WordWrap());
    }

    // 配置损坏时回退默认值，不抛异常、不阻止启动。
    {
        std::ofstream stream(tempRoot / L"EasyPad" / L"settings.json",
            std::ios::binary | std::ios::trunc);
        stream << "{ corrupted";
    }
    {
        ThemeSystem corrupted;
        corrupted.Load();
        CHECK_FALSE(corrupted.WordWrap());
        CHECK(corrupted.ActiveId() == kDefaultThemeId);
    }

    std::filesystem::remove_all(tempRoot, ignored);
}

TEST_CASE("主题：类型与控制流配色兼容旧主题", "[theme]")
{
    using namespace easypad;

    ThemeConfig config;
    std::string error;
    const std::string legacy =
        R"({"id":"legacy","name":"Legacy","syntax":{"keyword":"#112233","property":"#445566"}})";
    REQUIRE(ParseThemeConfig(legacy, config, error));
    REQUIRE(config.syntax.type == config.syntax.property);
    REQUIRE(config.syntax.control == config.syntax.keyword);
    REQUIRE(config.syntax.type == 0x445566u);
    REQUIRE(config.syntax.control == 0x112233u);

    ThemeConfig reparsed;
    REQUIRE(ParseThemeConfig(SerializeThemeConfig(config), reparsed, error));
    REQUIRE(reparsed.syntax.type == config.syntax.type);
    REQUIRE(reparsed.syntax.control == config.syntax.control);
}

TEST_CASE("主题与排版：语法配色可读性与缩进宽度", "[theme][syntax]")
{
    using namespace easypad;

    // 每个内置主题：语法角色需在编辑区背景上达到 WCAG AA，并保持角色间可区分。
    for (const std::string& json : BuiltinThemeJson())
    {
        ThemeConfig config;
        std::string error;
        INFO(error);
        REQUIRE(ParseThemeConfig(json, config, error));
        INFO("theme=" << config.id);

        const std::pair<const char*, uint32_t> roles[] = {
            { "comment", config.syntax.comment },
            { "keyword", config.syntax.keyword },
            { "type", config.syntax.type },
            { "control", config.syntax.control },
            { "property", config.syntax.property },
            { "string", config.syntax.string },
            { "number", config.syntax.number },
            { "operator", config.syntax.op },
            { "error", config.syntax.error },
        };
        for (const auto& role : roles)
        {
            INFO("role=" << role.first);
            CHECK(ContrastRatio(role.second, config.editorBackground) >= 4.5);
        }
        CHECK(config.syntax.keyword != config.syntax.control);
        CHECK(config.syntax.type != config.syntax.property);
        CHECK(config.syntax.keyword != config.syntax.string);
        CHECK(config.syntax.comment != config.syntax.string);
        CHECK(config.syntax.string != config.syntax.number);
        CHECK(config.gutterForeground != config.gutterBackground);
    }

    CHECK(syntax::IndentWidth(TextLanguage::CPP) == 4);
    CHECK(syntax::IndentWidth(TextLanguage::PYTHON) == 4);
    CHECK(syntax::IndentWidth(TextLanguage::CSHARP) == 4);
    CHECK(syntax::IndentWidth(TextLanguage::JSON) == 2);
    CHECK(syntax::IndentWidth(TextLanguage::YAML) == 2);
    CHECK(syntax::IndentWidth(TextLanguage::MARKDOWN) == 2);
    CHECK(syntax::IndentWidth(TextLanguage::PLAIN_TEXT) == 2);
}

TEST_CASE("设置持久化：代码高亮规则、配色与字体", "[settings][syntax]")
{
    using namespace easypad;

    ScopedEnvironmentVariable appData(L"APPDATA");
    const std::filesystem::path tempRoot =
        TestTempRoot() / "easypad-highlight-settings-test";
    std::error_code ignored;
    std::filesystem::remove_all(tempRoot, ignored);
    std::filesystem::create_directories(tempRoot, ignored);
    _wputenv_s(L"APPDATA", tempRoot.wstring().c_str());

    syntax::SyntaxHighlightSettings settings;
    syntax::SyntaxRuleOverrides rules;
    rules.keywords = { "my_kw", "other" };
    rules.types = { "MyType" };
    rules.controlFlow = { "foreach" };
    settings.rules["cpp"] = rules;
    settings.colors.keyword = 0x112233;
    settings.colors.type = 0x445566;
    settings.colors.control = 0x778899;
    settings.codeFont = "Cascadia Mono";
    settings.codeFontSize = 15;

    {
        ThemeSystem system;
        system.Load();
        CHECK(system.HighlightSettings().codeFontSize == 14);
        system.SetHighlightSettings(settings, true);
        const ThemeConfig resolved = system.Resolved();
        CHECK(resolved.syntax.keyword == 0x112233u);
        CHECK(resolved.syntax.type == 0x445566u);
        CHECK(resolved.syntax.control == 0x778899u);
    }
    {
        ThemeSystem reloaded;
        reloaded.Load();
        const syntax::SyntaxHighlightSettings& loaded = reloaded.HighlightSettings();
        REQUIRE(loaded.rules.count("cpp") == 1);
        CHECK(loaded.rules.at("cpp").keywords == rules.keywords);
        CHECK(loaded.rules.at("cpp").types == rules.types);
        CHECK(loaded.rules.at("cpp").controlFlow == rules.controlFlow);
        CHECK(loaded.colors.keyword == 0x112233u);
        CHECK(loaded.colors.type == 0x445566u);
        CHECK(loaded.colors.control == 0x778899u);
        CHECK(loaded.codeFont == "Cascadia Mono");
        CHECK(loaded.codeFontSize == 15);
        REQUIRE(reloaded.SetActiveId("dracula", true));
        CHECK(reloaded.Resolved().syntax.keyword == 0x112233u);
        CHECK(reloaded.HighlightSettings().colors.type == 0x445566u);
    }
    {
        ThemeSystem clamped;
        clamped.Load();
        syntax::SyntaxHighlightSettings huge = clamped.HighlightSettings();
        huge.codeFontSize = 99;
        clamped.SetHighlightSettings(huge, false);
        CHECK(clamped.HighlightSettings().codeFontSize == 32);
        clamped.SetHighlightSettings(huge, true);
    }
    {
        ThemeSystem reloaded;
        reloaded.Load();
        CHECK(reloaded.HighlightSettings().codeFontSize == 32);
    }

    std::filesystem::remove_all(tempRoot, ignored);
}

TEST_CASE("会话：代码语言可保存并恢复", "[session][syntax]")
{
    using namespace easypad;

    const std::filesystem::path tempRoot =
        TestTempRoot() / "easypad-session-code-language-test";
    std::error_code ignored;
    std::filesystem::remove_all(tempRoot, ignored);
    std::filesystem::create_directories(tempRoot, ignored);
    const std::wstring path = (tempRoot / L"session.json").wstring();

    SessionState state;
    state.activeIndex = 1;
    SessionDocumentState python;
    python.name = L"main.py";
    python.path = L"C:\\docs\\main.py";
    python.language = TextLanguage::PYTHON;
    python.text = "print('ok')\n";
    SessionDocumentState script;
    script.name = L"app.js";
    script.path = L"C:\\docs\\app.js";
    script.language = TextLanguage::JAVASCRIPT;
    script.text = "const x = 1;\n";
    state.documents = { python, script };

    std::string error;
    REQUIRE(SaveSessionState(state, path, error));
    SessionState loaded;
    REQUIRE(LoadSessionState(path, loaded, error));
    REQUIRE(loaded.documents.size() == 2);
    CHECK(loaded.documents[0].language == TextLanguage::PYTHON);
    CHECK(loaded.documents[1].language == TextLanguage::JAVASCRIPT);
    CHECK(loaded.activeIndex == 1);

    std::filesystem::remove_all(tempRoot, ignored);
}

TEST_CASE("主题：四种必需主题 Token 完整且可读", "[theme]")
{
    using namespace easypad;

    std::set<std::string> builtinIds;
    for (const std::string& json : BuiltinThemeJson())
    {
        ThemeConfig config;
        std::string error;
        INFO(error);
        REQUIRE(ParseThemeConfig(json, config, error));
        builtinIds.insert(config.id);

        // 所有内置主题的代码语义 Token 与完整语法角色都必须有值。
        INFO("theme=" << config.id);
        CHECK(config.gutterActive != 0u);
        CHECK(config.indentGuide != 0u);
        CHECK(config.ruler != 0u);
        CHECK(config.codeBorder != 0u);
        CHECK(config.scrollbar != 0u);
        CHECK(config.syntax.function != 0u);
        CHECK(config.syntax.variable != 0u);
        CHECK(config.syntax.macro != 0u);
        CHECK(config.syntax.builtin != 0u);
        CHECK(config.syntax.constant != 0u);
        CHECK(config.syntax.punctuation != 0u);
        CHECK(config.indentGuide != config.editorBackground);
    }
    CHECK(builtinIds.count("midnight") == 1);
    CHECK(builtinIds.count("paper") == 1);
    CHECK(builtinIds.count("violet") == 1);
    CHECK(builtinIds.count("forest") == 1);

    // 四种必需主题：语法色在编辑区背景上达到 WCAG AA，角色间可区分，状态色互不相同。
    const char* required[] = { "midnight", "paper", "violet", "forest" };
    for (const char* id : required)
    {
        ThemeConfig config;
        bool found = false;
        for (const std::string& json : BuiltinThemeJson())
        {
            ThemeConfig candidate;
            std::string error;
            if (ParseThemeConfig(json, candidate, error) && candidate.id == id)
            {
                config = candidate;
                found = true;
                break;
            }
        }
        REQUIRE(found);
        INFO("theme=" << id);
        if (std::string(id) == "midnight" || std::string(id) == "violet")
        {
            CHECK(config.dark);
        }
        if (std::string(id) == "paper" || std::string(id) == "forest")
        {
            CHECK_FALSE(config.dark);
        }
        const std::pair<const char*, uint32_t> roles[] = {
            { "comment", config.syntax.comment },
            { "keyword", config.syntax.keyword },
            { "type", config.syntax.type },
            { "control", config.syntax.control },
            { "property", config.syntax.property },
            { "string", config.syntax.string },
            { "number", config.syntax.number },
            { "operator", config.syntax.op },
            { "error", config.syntax.error },
            { "function", config.syntax.function },
            { "variable", config.syntax.variable },
            { "macro", config.syntax.macro },
            { "builtin", config.syntax.builtin },
            { "constant", config.syntax.constant },
            { "punctuation", config.syntax.punctuation },
        };
        for (const auto& role : roles)
        {
            INFO("role=" << role.first);
            CHECK(ContrastRatio(role.second, config.editorBackground) >= 4.5);
        }
        CHECK(config.syntax.keyword != config.syntax.control);
        CHECK(config.syntax.type != config.syntax.property);
        CHECK(config.syntax.keyword != config.syntax.string);
        CHECK(config.syntax.comment != config.syntax.string);
        CHECK(config.syntax.string != config.syntax.number);
        CHECK(config.syntax.error != config.warning);
        CHECK(config.warning != config.success);
        CHECK(config.success != config.info);
    }
}

TEST_CASE("主题：新增语义色对旧主题安全回退", "[theme]")
{
    using namespace easypad;

    ThemeConfig config;
    std::string error;
    const std::string legacy = R"({
        "id": "legacy", "name": "Legacy",
        "editorBackground": "#101010", "editorText": "#EEEEEE",
        "gutterForeground": "#888888", "border": "#333333",
        "syntax": { "keyword": "#112233", "property": "#445566",
                    "control": "#778899", "type": "#AABBCC",
                    "number": "#DDEEFF", "operator": "#010203" }
    })";
    REQUIRE(ParseThemeConfig(legacy, config, error));
    CHECK(config.syntax.function == 0x778899u);
    CHECK(config.syntax.variable == 0xEEEEEEu);
    CHECK(config.syntax.macro == 0x445566u);
    CHECK(config.syntax.builtin == 0xAABBCCu);
    CHECK(config.syntax.constant == 0xDDEEFFu);
    CHECK(config.syntax.punctuation == 0x010203u);
    CHECK(config.gutterActive == 0xEEEEEEu);
    CHECK(config.ruler == 0x333333u);
    CHECK(config.codeBorder == 0x333333u);
    CHECK(config.indentGuide != 0u);
    CHECK(config.scrollbar != 0u);

    // 新增字段可完整往返序列化。
    ThemeConfig reparsed;
    REQUIRE(ParseThemeConfig(SerializeThemeConfig(config), reparsed, error));
    CHECK(reparsed.syntax.function == config.syntax.function);
    CHECK(reparsed.syntax.variable == config.syntax.variable);
    CHECK(reparsed.syntax.macro == config.syntax.macro);
    CHECK(reparsed.syntax.builtin == config.syntax.builtin);
    CHECK(reparsed.syntax.constant == config.syntax.constant);
    CHECK(reparsed.syntax.punctuation == config.syntax.punctuation);
    CHECK(reparsed.gutterActive == config.gutterActive);
    CHECK(reparsed.indentGuide == config.indentGuide);
    CHECK(reparsed.ruler == config.ruler);
    CHECK(reparsed.codeBorder == config.codeBorder);
    CHECK(reparsed.scrollbar == config.scrollbar);
}

TEST_CASE("代码排版：默认参数、持久化与主题解耦", "[settings][theme]")
{
    using namespace easypad;

    ScopedEnvironmentVariable appData(L"APPDATA");
    const std::filesystem::path tempRoot =
        TestTempRoot() / "easypad-editor-typography-test";
    std::error_code ignored;
    std::filesystem::remove_all(tempRoot, ignored);
    std::filesystem::create_directories(tempRoot, ignored);
    _wputenv_s(L"APPDATA", tempRoot.wstring().c_str());

    {
        ThemeSystem system;
        system.Load();
        const syntax::SyntaxHighlightSettings& defaults = system.HighlightSettings();
        CHECK(defaults.codeFontSize == 14);
        CHECK(defaults.lineNumberFontSize == 12);
        CHECK(std::abs(defaults.lineHeightRatio - 1.35f) < 0.001f);
        CHECK(defaults.showLineNumbers);
        CHECK(defaults.indentGuides);
        CHECK(defaults.highlightCurrentLine);
        CHECK(defaults.tabSize == 0);
        CHECK(defaults.insertSpaces);
        CHECK(defaults.wrapMode == 0);
        CHECK(defaults.rulerColumn == 100);
        CHECK_FALSE(defaults.showRuler);
        CHECK(defaults.paddingLeft == 8);
        CHECK(defaults.paddingRight == 16);

        syntax::SyntaxHighlightSettings custom = defaults;
        custom.codeFont = "Cascadia Mono";
        custom.codeFontSize = 16;
        custom.lineNumberFontSize = 15;
        custom.lineHeightRatio = 1.8f;
        custom.showLineNumbers = false;
        custom.indentGuides = false;
        custom.highlightCurrentLine = false;
        custom.tabSize = 2;
        custom.wrapMode = static_cast<int>(syntax::WrapMode::BOUNDED);
        custom.rulerColumn = 120;
        custom.showRuler = true;
        custom.paddingLeft = 12;
        custom.paddingRight = 20;
        system.SetHighlightSettings(custom, true);
        system.SetWrapMode(2, true);

        // 切换主题不得改动排版配置。
        REQUIRE(system.SetActiveId("paper", true));
        const syntax::SyntaxHighlightSettings& afterTheme = system.HighlightSettings();
        CHECK(afterTheme.codeFont == "Cascadia Mono");
        CHECK(afterTheme.codeFontSize == 16);
        CHECK(afterTheme.lineNumberFontSize == 15);
        CHECK(std::abs(afterTheme.lineHeightRatio - 1.8f) < 0.001f);
        CHECK_FALSE(afterTheme.showLineNumbers);
        CHECK_FALSE(afterTheme.indentGuides);
        CHECK_FALSE(afterTheme.highlightCurrentLine);
        CHECK(afterTheme.tabSize == 2);
        CHECK(afterTheme.wrapMode == 2);
        CHECK(afterTheme.rulerColumn == 120);
        CHECK(afterTheme.showRuler);
        CHECK(afterTheme.paddingLeft == 12);
        CHECK(afterTheme.paddingRight == 20);
    }
    {
        ThemeSystem reloaded;
        reloaded.Load();
        CHECK(reloaded.ActiveId() == "paper");
        const syntax::SyntaxHighlightSettings& loaded = reloaded.HighlightSettings();
        CHECK(loaded.codeFont == "Cascadia Mono");
        CHECK(loaded.codeFontSize == 16);
        CHECK(loaded.lineNumberFontSize == 15);
        CHECK(std::abs(loaded.lineHeightRatio - 1.8f) < 0.001f);
        CHECK_FALSE(loaded.showLineNumbers);
        CHECK_FALSE(loaded.indentGuides);
        CHECK_FALSE(loaded.highlightCurrentLine);
        CHECK(loaded.tabSize == 2);
        CHECK(loaded.wrapMode == 2);
        CHECK(reloaded.WrapMode() == 2);
        CHECK(reloaded.WordWrap());
        CHECK(loaded.rulerColumn == 120);
        CHECK(loaded.showRuler);
        CHECK(loaded.paddingLeft == 12);
        CHECK(loaded.paddingRight == 20);

        // 非法数值被夹取到安全范围。
        syntax::SyntaxHighlightSettings invalid = loaded;
        invalid.lineHeightRatio = 9.0f;
        invalid.tabSize = 99;
        invalid.rulerColumn = 5;
        invalid.wrapMode = 9;
        invalid.lineNumberFontSize = 99;
        reloaded.SetHighlightSettings(invalid, false);
        const syntax::SyntaxHighlightSettings& clamped = reloaded.HighlightSettings();
        CHECK(std::abs(clamped.lineHeightRatio - 2.5f) < 0.001f);
        CHECK(clamped.tabSize == 8);
        CHECK(clamped.rulerColumn == 20);
        CHECK(clamped.wrapMode == 2);
        CHECK(clamped.lineNumberFontSize == 32);
    }
    {
        // 旧版设置文件只有 wordWrap 字段时按视口换行兼容加载；旧默认行高比例 1.57 迁移为 1.35。
        std::ofstream stream(tempRoot / L"EasyPad" / "settings.json",
            std::ios::binary | std::ios::trunc);
        stream << R"({"theme":"violet","wordWrap":true,"lineHeightRatio":1.57})";
    }
    {
        ThemeSystem legacy;
        legacy.Load();
        CHECK(legacy.ActiveId() == "violet");
        CHECK(legacy.HighlightSettings().wrapMode == 1);
        CHECK(legacy.WordWrap());
        CHECK(std::abs(legacy.HighlightSettings().lineHeightRatio - 1.35f) < 0.001f);
    }

    std::filesystem::remove_all(tempRoot, ignored);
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

TEST_CASE("大纲折叠按钮：常态/悬浮/按下三态视觉参数区分清晰", "[theme][outline]")
{
    using namespace easypad;

    // VS Code 风格：常态透明，悬浮/按下仅加深中性圆角底；不描边、不缩放、线宽保持恒定。
    const OutlineToggleVisual normal = ComputeOutlineToggleVisual(0.0f, 0.0f, false);
    const OutlineToggleVisual hover = ComputeOutlineToggleVisual(1.0f, 0.0f, false);
    const OutlineToggleVisual pressed = ComputeOutlineToggleVisual(1.0f, 1.0f, false);
    CHECK(normal.fillAlpha == 0.0f);
    CHECK(normal.accentMix == 0.0f);
    CHECK(normal.strokeWidth == 1.6f);
    CHECK(hover.fillAlpha > normal.fillAlpha);
    CHECK(hover.accentMix == 0.0f);
    CHECK(hover.fillAlpha < 0.2f);
    CHECK(pressed.fillAlpha > hover.fillAlpha);
    CHECK(hover.strokeWidth == normal.strokeWidth);
    CHECK(pressed.strokeWidth == normal.strokeWidth);

    // 当前章节常态带淡强调色底纹，悬浮/按下依次加深且保持强调色底。
    const OutlineToggleVisual currentNormal = ComputeOutlineToggleVisual(0.0f, 0.0f, true);
    const OutlineToggleVisual currentHover = ComputeOutlineToggleVisual(1.0f, 0.0f, true);
    const OutlineToggleVisual currentPressed = ComputeOutlineToggleVisual(1.0f, 1.0f, true);
    CHECK(currentNormal.fillAlpha > 0.0f);
    CHECK(currentNormal.accentMix == 1.0f);
    CHECK(currentHover.fillAlpha > currentNormal.fillAlpha);
    CHECK(currentPressed.fillAlpha > currentHover.fillAlpha);
    CHECK(currentHover.accentMix == 1.0f);
    CHECK(currentPressed.accentMix == 1.0f);
    CHECK(currentHover.strokeWidth == currentNormal.strokeWidth);

    // 越界输入夹取到 [0,1]，不会产生超界底色。
    const OutlineToggleVisual clampedLow = ComputeOutlineToggleVisual(-2.0f, -1.0f, false);
    CHECK(clampedLow.fillAlpha == 0.0f);
    const OutlineToggleVisual clampedHigh = ComputeOutlineToggleVisual(3.0f, 3.0f, true);
    CHECK(clampedHigh.fillAlpha <= 0.3f);
    CHECK(clampedHigh.strokeWidth == 1.6f);

    // 悬浮意图延迟低于 100ms 上限，其余过渡时长为正。
    CHECK(OutlineToggleTiming::kHoverDelay < 0.1f);
    CHECK(OutlineToggleTiming::kHoverDuration > 0.0f);
    CHECK(OutlineToggleTiming::kPressDuration > 0.0f);
    CHECK(OutlineToggleTiming::kReleaseDuration > 0.0f);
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

TEST_CASE("函数列表：常见语言函数提取与边界", "[functionlist]")
{
    using namespace easypad;

    // C++：普通函数、类成员函数、静态修饰函数；控制流与结构体声明不应误报。
    const std::string cpp = R"(#include <vector>

struct Point { int x; int y; };

int add(int a, int b) {
    return a + b;
}

void Point::move(int dx, int dy) {
    if (dx > 0) {
        x += dx;
    }
}

static inline double scale(double v) {
    return v * 2.0;
}
)";
    std::vector<FunctionEntry> funcs = ExtractFunctions(cpp, TextLanguage::CPP);
    REQUIRE(funcs.size() == 3);
    CHECK(funcs[0].name == "add");
    CHECK(funcs[0].line == 4);
    CHECK(funcs[1].name == "move");
    CHECK(funcs[1].line == 8);
    CHECK(funcs[2].name == "scale");
    CHECK(funcs[2].line == 14);

    // Go：方法接收者与普通函数。
    const std::string go = R"(package main

func (s *Server) Start(port int) error {
    return nil
}

func main() {
    fmt.Println("hi")
}
)";
    funcs = ExtractFunctions(go, TextLanguage::GO);
    REQUIRE(funcs.size() == 2);
    CHECK(funcs[0].name == "Start");
    CHECK(funcs[0].line == 2);
    CHECK(funcs[1].name == "main");
    CHECK(funcs[1].line == 6);

    // Python：函数、类方法与 async 函数。
    const std::string py = R"(import os

def load(path):
    return open(path)

class Parser:
    def parse(self, text):
        return text

async def fetch(url):
    pass
)";
    funcs = ExtractFunctions(py, TextLanguage::PYTHON);
    REQUIRE(funcs.size() == 4);
    CHECK(funcs[0].name == "load");
    CHECK(funcs[0].line == 2);
    CHECK(funcs[0].kind == FunctionKind::FUNCTION);
    CHECK(funcs[0].depth == 0);
    CHECK(funcs[1].name == "Parser");
    CHECK(funcs[1].line == 5);
    CHECK(funcs[1].kind == FunctionKind::CLASS);
    CHECK(funcs[1].childCount == 1);
    CHECK(funcs[2].name == "parse");
    CHECK(funcs[2].line == 6);
    CHECK(funcs[2].kind == FunctionKind::METHOD);
    CHECK(funcs[2].depth == 1);
    CHECK(funcs[2].parent == 1);
    CHECK(funcs[3].name == "fetch");
    CHECK(funcs[3].line == 9);
    CHECK(funcs[3].kind == FunctionKind::FUNCTION);
    CHECK(funcs[3].depth == 0);

    // JavaScript：function 声明、箭头函数、导出异步函数与类方法。
    const std::string js = R"(function greet(name) {
  return name;
}

const add = (a, b) => a + b;

export async function fetchData(url) {
  return url;
}

class Api {
  request(path) {
    return path;
  }
}
)";
    funcs = ExtractFunctions(js, TextLanguage::JAVASCRIPT);
    REQUIRE(funcs.size() == 4);
    CHECK(funcs[0].name == "greet");
    CHECK(funcs[0].line == 0);
    CHECK(funcs[1].name == "add");
    CHECK(funcs[1].line == 4);
    CHECK(funcs[2].name == "fetchData");
    CHECK(funcs[2].line == 6);
    CHECK(funcs[3].name == "request");
    CHECK(funcs[3].line == 11);

    // Rust：pub fn 与 impl 内方法。
    const std::string rs = R"(pub fn add(a: i32, b: i32) -> i32 {
    a + b
}

impl Calc {
    fn mul(&self, x: i32) -> i32 {
        x * 2
    }
}
)";
    funcs = ExtractFunctions(rs, TextLanguage::RUST);
    REQUIRE(funcs.size() == 2);
    CHECK(funcs[0].name == "add");
    CHECK(funcs[0].line == 0);
    CHECK(funcs[1].name == "mul");
    CHECK(funcs[1].line == 5);

    // 未知 / 非代码语言与空文本安全返回空列表。
    CHECK(ExtractFunctions("hello world", TextLanguage::PLAIN_TEXT).empty());
    CHECK(ExtractFunctions("", TextLanguage::CPP).empty());
}

TEST_CASE("函数列表：Python 识别完整与信息无缺失", "[functionlist][python]")
{
    using namespace easypad;

    const std::string py = R"PY(# -*- coding: utf-8 -*-
"""模块文档字符串
def fake_in_docstring(x):
    pass
"""

import os
from typing import Optional, Callable

@decorator(arg=1)
def 计算平均值(数据: list[float], *, 权重: dict[str, float] = None) -> float:
    """计算加权平均值"""
    return 0.0

async def fetch_data(
    url: str,
    timeout: float = 5.0,
    headers: dict[str, str] = None,  # 请求头
) -> Optional[bytes]:
    return None

def generic_first[T](items: list[T]) -> T:
    return items[0]

def long_signature(alpha: int, beta: str = "x, y", gamma: tuple[int, int] = (1, 2), delta: list[int] = [1, 2, 3], epsilon: dict[str, int] = {"a": 1, "b": 2}) -> bool:
    return True

class Service:
    @staticmethod
    def create(name: str = "default") -> "Service":
        return Service()

    async   def spaced(self, value: int = 0) -> None:
        pass

def positional(a: int, /, b: str = "hi", *args: float, flag: bool = True, **kwargs: object) -> Callable[[int], str]:
    def nested(x: int) -> int:
        return x
    return nested

def no_params():
    pass
)PY";

    const std::vector<FunctionEntry> funcs = ExtractFunctions(py, TextLanguage::PYTHON);
    REQUIRE(funcs.size() == 10);

    // 1) docstring 中的伪定义不得被识别；Unicode 函数名可识别，参数 / 返回 / 完整定义齐全。
    CHECK(funcs[0].name == "计算平均值");
    CHECK(funcs[0].line == 10);
    CHECK(funcs[0].endLine == 10);
    CHECK(funcs[0].bodyEndLine == 12);
    CHECK(funcs[0].kind == FunctionKind::FUNCTION);
    CHECK(funcs[0].depth == 0);
    CHECK(funcs[0].parent == -1);
    CHECK(funcs[0].childCount == 0);
    CHECK(funcs[0].structured);
    REQUIRE(funcs[0].parameters.size() == 3);
    CHECK(funcs[0].parameters[0].name == "数据");
    CHECK(funcs[0].parameters[0].hasAnnotation);
    CHECK(funcs[0].parameters[0].annotation == "list[float]");
    CHECK_FALSE(funcs[0].parameters[0].hasDefault);
    CHECK(funcs[0].parameters[1].name == "*");
    CHECK_FALSE(funcs[0].parameters[1].hasAnnotation);
    CHECK(funcs[0].parameters[2].name == "权重");
    CHECK(funcs[0].parameters[2].annotation == "dict[str, float]");
    CHECK(funcs[0].parameters[2].hasDefault);
    CHECK(funcs[0].parameters[2].defaultValue == "None");
    CHECK(funcs[0].hasReturnType);
    CHECK(funcs[0].returnType == "float");
    CHECK(funcs[0].signature
        == "def 计算平均值(数据: list[float], *, 权重: dict[str, float] = None) -> float:");

    // 2) 多行 async def：完整定义跨行保留，参数与返回类型解析正确（含行内注释）。
    CHECK(funcs[1].name == "fetch_data");
    CHECK(funcs[1].line == 14);
    CHECK(funcs[1].endLine == 18);
    CHECK(funcs[1].bodyEndLine == 19);
    CHECK(funcs[1].depth == 0);
    CHECK(funcs[1].parent == -1);
    REQUIRE(funcs[1].parameters.size() == 3);
    CHECK(funcs[1].parameters[0].name == "url");
    CHECK(funcs[1].parameters[0].annotation == "str");
    CHECK(funcs[1].parameters[1].name == "timeout");
    CHECK(funcs[1].parameters[1].annotation == "float");
    CHECK(funcs[1].parameters[1].hasDefault);
    CHECK(funcs[1].parameters[1].defaultValue == "5.0");
    CHECK(funcs[1].parameters[2].name == "headers");
    CHECK(funcs[1].parameters[2].annotation == "dict[str, str]");
    CHECK(funcs[1].parameters[2].defaultValue == "None");
    CHECK(funcs[1].returnType == "Optional[bytes]");
    CHECK(funcs[1].signature.find("async def fetch_data(") == 0);
    CHECK(funcs[1].signature.find("timeout: float = 5.0") != std::string::npos);
    CHECK(funcs[1].signature.find(") -> Optional[bytes]:") != std::string::npos);

    // 3) PEP 695 泛型函数：def f[T](...) 可识别。
    CHECK(funcs[2].name == "generic_first");
    CHECK(funcs[2].line == 21);
    REQUIRE(funcs[2].parameters.size() == 1);
    CHECK(funcs[2].parameters[0].name == "items");
    CHECK(funcs[2].parameters[0].annotation == "list[T]");
    CHECK(funcs[2].returnType == "T");

    // 4) 超长单行定义：不截断、不省略；含逗号/括号/字符串/字典的默认值完整保留。
    CHECK(funcs[3].name == "long_signature");
    CHECK(funcs[3].signature.size() > 100);
    CHECK(funcs[3].signature ==
        "def long_signature(alpha: int, beta: str = \"x, y\", gamma: tuple[int, int] = (1, 2), "
        "delta: list[int] = [1, 2, 3], epsilon: dict[str, int] = {\"a\": 1, \"b\": 2}) -> bool:");
    REQUIRE(funcs[3].parameters.size() == 5);
    CHECK(funcs[3].parameters[1].name == "beta");
    CHECK(funcs[3].parameters[1].defaultValue == "\"x, y\"");
    CHECK(funcs[3].parameters[2].name == "gamma");
    CHECK(funcs[3].parameters[2].defaultValue == "(1, 2)");
    CHECK(funcs[3].parameters[3].name == "delta");
    CHECK(funcs[3].parameters[3].defaultValue == "[1, 2, 3]");
    CHECK(funcs[3].parameters[4].name == "epsilon");
    CHECK(funcs[3].parameters[4].defaultValue == "{\"a\": 1, \"b\": 2}");
    CHECK(funcs[3].returnType == "bool");

    // 5) 类容器与类方法 / 静态方法 / 多空白 async def：层级、父级、子节点数与体结束行准确。
    CHECK(funcs[4].name == "Service");
    CHECK(funcs[4].line == 27);
    CHECK(funcs[4].kind == FunctionKind::CLASS);
    CHECK(funcs[4].depth == 0);
    CHECK(funcs[4].parent == -1);
    CHECK(funcs[4].childCount == 2);
    CHECK(funcs[4].bodyEndLine == 33);
    CHECK(funcs[5].name == "create");
    CHECK(funcs[5].line == 29);
    CHECK(funcs[5].kind == FunctionKind::METHOD);
    CHECK(funcs[5].depth == 1);
    CHECK(funcs[5].parent == 4);
    CHECK(funcs[5].bodyEndLine == 30);
    CHECK(funcs[5].hasReturnType);
    CHECK(funcs[5].returnType == "\"Service\"");
    CHECK(funcs[6].name == "spaced");
    CHECK(funcs[6].line == 32);
    CHECK(funcs[6].kind == FunctionKind::METHOD);
    CHECK(funcs[6].depth == 1);
    CHECK(funcs[6].parent == 4);
    CHECK(funcs[6].bodyEndLine == 33);
    REQUIRE(funcs[6].parameters.size() == 2);
    CHECK(funcs[6].parameters[0].name == "self");
    CHECK(funcs[6].parameters[1].name == "value");
    CHECK(funcs[6].parameters[1].defaultValue == "0");
    CHECK(funcs[6].returnType == "None");

    // 6) 位置参数分隔符 /、关键字分隔符 *、*args、**kwargs 与嵌套函数（嵌套函数作为子节点）。
    CHECK(funcs[7].name == "positional");
    CHECK(funcs[7].kind == FunctionKind::FUNCTION);
    CHECK(funcs[7].depth == 0);
    CHECK(funcs[7].childCount == 1);
    CHECK(funcs[7].bodyEndLine == 38);
    REQUIRE(funcs[7].parameters.size() == 6);
    CHECK(funcs[7].parameters[0].name == "a");
    CHECK(funcs[7].parameters[1].name == "/");
    CHECK(funcs[7].parameters[2].name == "b");
    CHECK(funcs[7].parameters[2].defaultValue == "\"hi\"");
    CHECK(funcs[7].parameters[3].name == "*args");
    CHECK(funcs[7].parameters[3].annotation == "float");
    CHECK(funcs[7].parameters[4].name == "flag");
    CHECK(funcs[7].parameters[4].defaultValue == "True");
    CHECK(funcs[7].parameters[5].name == "**kwargs");
    CHECK(funcs[7].parameters[5].annotation == "object");
    CHECK(funcs[7].returnType == "Callable[[int], str]");
    CHECK(funcs[8].name == "nested");
    CHECK(funcs[8].line == 36);
    CHECK(funcs[8].kind == FunctionKind::FUNCTION);
    CHECK(funcs[8].depth == 1);
    CHECK(funcs[8].parent == 7);
    CHECK(funcs[8].returnType == "int");
    CHECK(funcs[8].bodyEndLine == 37);

    // 7) 无参数、无返回标注的函数：结构化信息仍完整（参数为空、未标注返回类型）。
    CHECK(funcs[9].name == "no_params");
    CHECK(funcs[9].line == 40);
    CHECK(funcs[9].structured);
    CHECK(funcs[9].parameters.empty());
    CHECK_FALSE(funcs[9].hasReturnType);
    CHECK(funcs[9].returnType.empty());
    CHECK(funcs[9].signature == "def no_params():");
    CHECK(funcs[9].bodyEndLine == 41);
}

TEST_CASE("函数列表：Python 顶层 / 类方法 / 嵌套函数层级完整且不重复", "[functionlist][python]")
{
    using namespace easypad;

    const std::string py = R"PY(
def top_a():
    pass

class Outer:
    def method_a(self):
        def inner_a():
            pass
        return inner_a

    class Inner:
        def deep(self):
            pass

    @property
    def value(self):
        return 1

def top_b():
    def inner_b():
        pass

async def top_c():
    pass
)PY";
    const std::vector<FunctionEntry> funcs = ExtractFunctions(py, TextLanguage::PYTHON);
    REQUIRE(funcs.size() == 10);

    // 无重复识别：名称 + 行号唯一。
    std::set<std::pair<std::string, int>> seen;
    for (const FunctionEntry& entry : funcs)
    {
        CHECK(seen.insert({ entry.name, entry.line }).second);
    }

    // 顶层函数。
    CHECK(funcs[0].name == "top_a");
    CHECK(funcs[0].line == 1);
    CHECK(funcs[0].kind == FunctionKind::FUNCTION);
    CHECK(funcs[0].depth == 0);
    CHECK(funcs[0].parent == -1);
    CHECK(funcs[0].childCount == 0);
    CHECK(funcs[0].bodyEndLine == 2);

    // 类容器与类方法、嵌套类、嵌套函数。
    CHECK(funcs[1].name == "Outer");
    CHECK(funcs[1].line == 4);
    CHECK(funcs[1].kind == FunctionKind::CLASS);
    CHECK(funcs[1].depth == 0);
    CHECK(funcs[1].childCount == 3);   // method_a / Inner / value
    CHECK(funcs[1].bodyEndLine == 16);

    CHECK(funcs[2].name == "method_a");
    CHECK(funcs[2].line == 5);
    CHECK(funcs[2].kind == FunctionKind::METHOD);
    CHECK(funcs[2].depth == 1);
    CHECK(funcs[2].parent == 1);
    CHECK(funcs[2].childCount == 1);
    CHECK(funcs[2].bodyEndLine == 8);

    CHECK(funcs[3].name == "inner_a");
    CHECK(funcs[3].line == 6);
    CHECK(funcs[3].kind == FunctionKind::FUNCTION);
    CHECK(funcs[3].depth == 2);
    CHECK(funcs[3].parent == 2);
    CHECK(funcs[3].bodyEndLine == 7);

    CHECK(funcs[4].name == "Inner");
    CHECK(funcs[4].line == 10);
    CHECK(funcs[4].kind == FunctionKind::CLASS);
    CHECK(funcs[4].depth == 1);
    CHECK(funcs[4].parent == 1);
    CHECK(funcs[4].childCount == 1);
    CHECK(funcs[4].bodyEndLine == 12);

    CHECK(funcs[5].name == "deep");
    CHECK(funcs[5].line == 11);
    CHECK(funcs[5].kind == FunctionKind::METHOD);
    CHECK(funcs[5].depth == 2);
    CHECK(funcs[5].parent == 4);
    CHECK(funcs[5].bodyEndLine == 12);

    CHECK(funcs[6].name == "value");
    CHECK(funcs[6].line == 15);
    CHECK(funcs[6].kind == FunctionKind::METHOD);
    CHECK(funcs[6].depth == 1);
    CHECK(funcs[6].parent == 1);
    CHECK(funcs[6].bodyEndLine == 16);

    // 顶层函数与嵌套函数。
    CHECK(funcs[7].name == "top_b");
    CHECK(funcs[7].line == 18);
    CHECK(funcs[7].kind == FunctionKind::FUNCTION);
    CHECK(funcs[7].depth == 0);
    CHECK(funcs[7].parent == -1);
    CHECK(funcs[7].childCount == 1);
    CHECK(funcs[7].bodyEndLine == 20);

    CHECK(funcs[8].name == "inner_b");
    CHECK(funcs[8].line == 19);
    CHECK(funcs[8].kind == FunctionKind::FUNCTION);
    CHECK(funcs[8].depth == 1);
    CHECK(funcs[8].parent == 7);
    CHECK(funcs[8].bodyEndLine == 20);

    CHECK(funcs[9].name == "top_c");
    CHECK(funcs[9].line == 22);
    CHECK(funcs[9].kind == FunctionKind::FUNCTION);
    CHECK(funcs[9].depth == 0);
    CHECK(funcs[9].parent == -1);
    CHECK(funcs[9].bodyEndLine == 23);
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

namespace
{
    std::wstring JoinPreviewRuns(const easypad::PreviewLine& line)
    {
        std::wstring text;
        for (const easypad::PreviewRun& run : line.runs)
        {
            text += run.text;
        }
        return text;
    }

    const easypad::PreviewRun* FindRun(const easypad::PreviewLine& line, const std::wstring& text)
    {
        for (const easypad::PreviewRun& run : line.runs)
        {
            if (run.text == text)
            {
                return &run;
            }
        }
        return nullptr;
    }

    double TestLinearChannel(uint32_t channel)
    {
        const double value = channel / 255.0;
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    }

    double TestContrast(uint32_t first, uint32_t second)
    {
        const auto luminance = [](uint32_t rgb)
        {
            return 0.2126 * TestLinearChannel((rgb >> 16) & 0xFF)
                + 0.7152 * TestLinearChannel((rgb >> 8) & 0xFF)
                + 0.0722 * TestLinearChannel(rgb & 0xFF);
        };
        const double a = luminance(first);
        const double b = luminance(second);
        return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
    }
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

TEST_CASE("自定义文字颜色：EnsureReadableContrast 自动调整对比度", "[theme][contrast]")
{
    using namespace easypad;

    // 深底上的白字与浅底上的黑字已达标，原样返回
    CHECK(EnsureReadableContrast(0xFFFFFFu, 0x1E1E1E, 4.5) == 0xFFFFFFu);
    CHECK(EnsureReadableContrast(0x000000u, 0xFDFFFC, 4.5) == 0x000000u);

    // 浅底上的白字必须被压暗到 4.5:1 以上
    const uint32_t adjustedLight = EnsureReadableContrast(0xFFFFFFu, 0xFDFFFC, 4.5);
    CHECK(adjustedLight != 0xFFFFFFu);
    CHECK(TestContrast(adjustedLight, 0xFDFFFC) >= 4.5);

    // 深底上的黑字必须被提亮到 4.5:1 以上
    const uint32_t adjustedDark = EnsureReadableContrast(0x000000u, 0x1E1E1E, 4.5);
    CHECK(adjustedDark != 0x000000u);
    CHECK(TestContrast(adjustedDark, 0x1E1E1E) >= 4.5);

    // 中灰底上的红色可调到达标
    const uint32_t adjustedGray = EnsureReadableContrast(0xFF0000u, 0x808080, 4.5);
    CHECK(TestContrast(adjustedGray, 0x808080) >= 4.5);

    // 已达到要求的自定义色不被改动
    CHECK(EnsureReadableContrast(0x1A7F37u, 0xFFFFFFu, 4.5) == 0x1A7F37u);
}

TEST_CASE("打印分页与版式工具", "[print]")
{
    using namespace easypad;

    CHECK(GetPaperDimensionsMm(PrintPaperSize::A4).width == 210.0);
    CHECK(GetPaperDimensionsMm(PrintPaperSize::A4).height == 297.0);
    CHECK(GetPaperDimensionsMm(PrintPaperSize::A5).height == 210.0);
    CHECK(std::wstring(PrintPaperDisplayName(PrintPaperSize::LETTER)).find(L"Letter") != std::wstring::npos);
    CHECK(FormatPageNumberLabel(1, 3) == L"第 1 / 3 页");
    CHECK(FormatPageNumberLabel(1, 0) == L"第 1 / 1 页");

    const auto emptyPages = PaginatePrintItems({}, 100.0);
    REQUIRE(emptyPages.size() == 1u);
    CHECK(emptyPages[0].itemCount == 0u);

    const auto pages = PaginatePrintItems({ 40.0, 40.0, 40.0, 30.0 }, 100.0);
    REQUIRE(pages.size() == 2u);
    CHECK(pages[0].firstItem == 0u);
    CHECK(pages[0].itemCount == 2u);
    CHECK(pages[1].firstItem == 2u);
    CHECK(pages[1].itemCount == 2u);

    const auto tall = PaginatePrintItems({ 10.0, 300.0, 10.0 }, 100.0);
    REQUIRE(tall.size() == 3u);
    CHECK(tall[0].itemCount == 1u);
    CHECK(tall[1].firstItem == 1u);
    CHECK(tall[1].itemCount == 1u);
    CHECK(tall[2].firstItem == 2u);

    const auto exact = PaginatePrintItems({ 50.0, 50.0 }, 100.0);
    REQUIRE(exact.size() == 1u);
    CHECK(exact[0].itemCount == 2u);

    const PrintPageSettings defaults;
    CHECK(defaults.paper == PrintPaperSize::A4);
    CHECK(defaults.headerEnabled);
    CHECK(defaults.pageNumbersEnabled);
    CHECK(defaults.marginLeftMm > 0.0);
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

namespace
{
    bool IsPureBlankPreviewLine(const easypad::PreviewLine& line)
    {
        return line.style == easypad::PreviewLineStyle::BLANK && line.runs.empty();
    }

    /** @brief 预览行签名：块样式 + 引用深度 + 每个 Run 的文本与内联样式（忽略源码偏移）。 */
    std::wstring PreviewLineSignature(const easypad::PreviewLine& line)
    {
        std::wstring sig = std::to_wstring(static_cast<int>(line.style));
        sig += L"|q";
        sig += std::to_wstring(line.quoteDepth);
        sig += L"|";
        for (const easypad::PreviewRun& run : line.runs)
        {
            const easypad::PreviewInlineStyle& s = run.style;
            sig += L"[";
            sig += run.text;
            sig += L",";
            sig += s.strong ? L'B' : L'-';
            sig += s.emphasis ? L'I' : L'-';
            sig += s.code ? L'C' : L'-';
            sig += s.link ? L'L' : L'-';
            sig += s.strikethrough ? L'S' : L'-';
            sig += s.marker ? L'M' : L'-';
            sig += s.footnoteRef ? L'F' : L'-';
            sig += s.highlight ? L'H' : L'-';
            sig += L"]";
        }
        return sig;
    }

    std::vector<std::wstring> NonBlankSignatures(const easypad::PreviewDocument& doc)
    {
        std::vector<std::wstring> result;
        result.reserve(doc.lines.size());
        for (const easypad::PreviewLine& line : doc.lines)
        {
            if (!IsPureBlankPreviewLine(line))
            {
                result.push_back(PreviewLineSignature(line));
            }
        }
        return result;
    }

    /** @brief 按 App 懒加载相同的方式逐块解析并拼接，得到流式渲染的预览文档。 */
    easypad::PreviewDocument BuildStreamedPreview(const std::string& markdown, std::size_t targetBytes)
    {
        using namespace easypad;
        PreviewDocument streamed;
        MarkdownFootnoteState footnotes;
        scanMarkdownFootnoteDefinitions(markdown, footnotes.defs);
        const std::vector<MarkdownPreviewChunkRange> ranges =
            planMarkdownPreviewChunks(markdown, targetBytes);
        int nextBlockId = 1;
        int nextQuoteId = 1;
        for (std::size_t i = 0; i < ranges.size(); ++i)
        {
            MarkdownPreviewChunkModel chunk = buildMarkdownPreviewChunk(markdown,
                ranges[i].start, ranges[i].end, MarkdownRenderOptions{}, nextBlockId, nextQuoteId,
                &footnotes);
            nextBlockId = chunk.nextBlockId;
            nextQuoteId = chunk.nextQuoteId;
            trimPreviewDocumentBlanks(chunk.document, i > 0, i + 1 == ranges.size());
            streamed.lines.insert(streamed.lines.end(),
                chunk.document.lines.begin(), chunk.document.lines.end());
        }
        if (!footnotes.order.empty())
        {
            const PreviewDocument section = buildMarkdownFootnoteSection(footnotes, {});
            streamed.lines.insert(streamed.lines.end(), section.lines.begin(), section.lines.end());
        }
        return streamed;
    }

    /** @brief 生成指定规模的 Markdown 测试文档（段落 / 标题 / 列表 / 代码块 / 表格 / 引用 / 脚注混合）。 */
    std::string MakeLargeMarkdown(std::size_t minBytes)
    {
        std::string markdown;
        markdown.reserve(minBytes + 2048);
        int section = 0;
        while (markdown.size() < minBytes)
        {
            ++section;
            markdown += "## 章节 " + std::to_string(section) + "\n\n";
            markdown += "这是第 " + std::to_string(section) + " 节正文，包含 **加粗**、*斜体*、`行内代码` 与 [链接](https://example.com)。\n\n";
            markdown += "- 列表项 A" + std::to_string(section) + "\n- 列表项 B" + std::to_string(section) + "\n\n";
            markdown += "```cpp\nint value" + std::to_string(section) + " = " + std::to_string(section) + ";\n\nint twice = value" + std::to_string(section) + " * 2;\n```\n\n";
            markdown += "| 列一 | 列二 |\n| --- | --- |\n| a" + std::to_string(section) + " | b" + std::to_string(section) + " |\n\n";
            markdown += "> 引用段落 " + std::to_string(section) + "\n\n";
            if (section % 7 == 0)
            {
                markdown += "脚注引用[^n" + std::to_string(section) + "]。\n\n";
                markdown += "[^n" + std::to_string(section) + "]: 脚注内容 " + std::to_string(section) + "。\n\n";
            }
        }
        return markdown;
    }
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

TEST_CASE("扩展注册中心：校验、去重、能力查询与 JSON 快照", "[extension]")
{
    using namespace easypad;

    ExtensionRegistry& registry = ExtensionRegistry::Instance();
    registry.Clear();
    CHECK(IsValidExtensionId("vendor.math-pack"));
    CHECK(IsValidExtensionId("easypad.core_v2"));
    CHECK_FALSE(IsValidExtensionId(""));
    CHECK_FALSE(IsValidExtensionId("含中文"));
    CHECK_FALSE(IsValidExtensionId("has space"));
    CHECK(IsValidExtensionVersion("1.0.0"));
    CHECK_FALSE(IsValidExtensionVersion("1.0"));
    CHECK_FALSE(IsValidExtensionVersion("v1.0.0"));

    ExtensionDescriptor first;
    first.id = "vendor.math-pack";
    first.name = "数学扩展包";
    first.version = "1.2.0";
    first.description = "扩展块级公式环境";
    first.capabilities = { extension::kCapabilityMarkdownBlock, extension::kCapabilityMarkdownBlock };
    std::string error;
    CHECK(registry.RegisterExtension(first, &error));
    CHECK(first.capabilities.size() == 2);   // 传入副本不受去重影响
    const ExtensionDescriptor* stored = registry.FindExtension("vendor.math-pack");
    REQUIRE(stored != nullptr);
    CHECK(stored->capabilities.size() == 1);
    CHECK_FALSE(registry.RegisterExtension(first, &error));
    CHECK(error.find("已存在") != std::string::npos);

    ExtensionDescriptor invalid = first;
    invalid.id = "bad id";
    CHECK_FALSE(registry.RegisterExtension(invalid, &error));
    invalid.id = "vendor.bad-version";
    invalid.version = "1.0";
    CHECK_FALSE(registry.RegisterExtension(invalid, &error));

    ExtensionDescriptor second;
    second.id = "vendor.export-html";
    second.version = "1.0.0";
    second.capabilities = { extension::kCapabilityExport };
    CHECK(registry.RegisterExtension(second));
    const auto markdownExtensions =
        registry.ExtensionsWithCapability(extension::kCapabilityMarkdownBlock);
    REQUIRE(markdownExtensions.size() == 1);
    CHECK(markdownExtensions[0].id == "vendor.math-pack");
    const auto exports = registry.ExtensionsWithCapability(extension::kCapabilityExport);
    REQUIRE(exports.size() == 1);
    CHECK(exports[0].id == "vendor.export-html");

    CommandDescriptor command{ "vendor.math.insertMatrix", "插入矩阵", "Markdown", "", true };
    CHECK(registry.RegisterCommand(command));
    CHECK_FALSE(registry.RegisterCommand(command));
    REQUIRE(registry.FindCommand("vendor.math.insertMatrix") != nullptr);
    CHECK(registry.Commands().size() == 1);
    const std::string json = registry.ToJson();
    CHECK(json.find("\"schemaVersion\": 1") != std::string::npos);
    CHECK(json.find("vendor.math-pack") != std::string::npos);
    CHECK(json.find("vendor.math.insertMatrix") != std::string::npos);
    CHECK(registry.UnregisterCommand("vendor.math.insertMatrix"));
    CHECK(registry.UnregisterExtension("vendor.math-pack"));
    CHECK(registry.FindExtension("vendor.math-pack") == nullptr);
    registry.Clear();
}

TEST_CASE("观察指标：计数、JSON 导出与原子写盘", "[metrics]")
{
    using namespace easypad;

    ObservationMetrics& metrics = ObservationMetrics::Instance();
    metrics.Reset();
    metrics.RecordAppStart();
    metrics.RecordDocumentOpened();
    metrics.RecordDocumentOpened();
    metrics.RecordDocumentSaved(12.5, true);
    metrics.RecordDocumentSaved(4.0, false);
    metrics.RecordPreviewBuild(8.0);
    metrics.RecordCommand("builtin.file.save");
    metrics.RecordRemoteImageRetry();
    const ObservationSnapshot snapshot = metrics.Snapshot();
    CHECK(snapshot.appStarts == 1);
    CHECK(snapshot.documentsOpened == 2);
    CHECK(snapshot.documentsSaved == 1);
    CHECK(snapshot.saveFailures == 1);
    CHECK(snapshot.previewBuilds == 1);
    CHECK(snapshot.commandsExecuted == 1);
    CHECK(snapshot.remoteImageRetries == 1);
    CHECK(snapshot.totalSaveMs == 12.5);
    CHECK(snapshot.totalPreviewBuildMs == 8.0);
    CHECK(snapshot.lastCommandId == "builtin.file.save");

    const std::filesystem::path output = std::filesystem::temp_directory_path()
        / L"easypad-metrics-test" / L"metrics.json";
    std::error_code ignored;
    std::filesystem::remove_all(output.parent_path(), ignored);
    std::string error;
    REQUIRE(metrics.SaveToFile(output, &error));
    std::ifstream in(output, std::ios::binary);
    const std::string written((std::istreambuf_iterator<char>(in)),
        std::istreambuf_iterator<char>());
    CHECK(written.find("\"documentsSaved\": 1") != std::string::npos);
    CHECK(written.find("builtin.file.save") != std::string::npos);
    CHECK(written.find("AUTO-SAVE") == std::string::npos);   // 不含文档内容
    metrics.Reset();
    CHECK(metrics.Snapshot().appStarts == 0);
    std::filesystem::remove_all(output.parent_path(), ignored);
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

TEST_CASE("表格实时编辑：权限判定、单元格规范化与网格写回", "[markdown][table][edit]")
{
    using namespace easypad;

    TableEditContext context;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::PERMITTED);

    context.markdownDocument = false;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::UNSUPPORTED_DOCUMENT);
    context.markdownDocument = true;

    context.documentLocked = true;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::DOCUMENT_IS_LOCKED);
    context.documentLocked = false;

    // 未关联磁盘文件（未保存文档）不检查文件权限。
    context.hasFilePath = true;
    context.fileReadOnly = true;
    context.fileWritable = false;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::FILE_IS_READ_ONLY);

    context.fileReadOnly = false;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::FILE_IS_NOT_WRITABLE);

    context.fileWritable = true;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::PERMITTED);

    context.hasFilePath = false;
    context.fileReadOnly = true;
    context.fileWritable = false;
    CHECK(evaluateTableEditPermission(context) == TableEditPermission::PERMITTED);

    CHECK(normalizeTableCellText("  新内容  ") == "新内容");
    CHECK(normalizeTableCellText("第一行\r\n第二行\n\t第三列") == "第一行 第二行 第三列");
    CHECK(normalizeTableCellText("a | b") == "a \\| b");
    CHECK(normalizeTableCellText("a \\| b") == "a \\| b");
    CHECK(normalizeTableCellText("a \\\\| b") == "a \\\\\\| b");
    CHECK(normalizeTableCellText("   ") == "");

    const std::string markdown =
        "| 名称 | 值 |\n"
        "| --- | ---: |\n"
        "| 甲 | 1 |\n";
    ParsedTable table;
    REQUIRE(parseMarkdownTableAt(markdown, 0, table));
    TableGrid grid = buildTableGrid(table);
    std::string updated;
    REQUIRE(updateTableGridCell(grid, 1, 1, "2 | 3\n4", &updated));
    CHECK(updated == "2 \\| 3 4");
    CHECK(grid.cells[1][1].text == "2 \\| 3 4");
    CHECK_FALSE(updateTableGridCell(grid, -1, 0, "x"));
    CHECK_FALSE(updateTableGridCell(grid, 0, 9, "x"));
    grid.cells[1][0].covered = true;
    CHECK_FALSE(updateTableGridCell(grid, 1, 0, "x"));
    grid.cells[1][0].covered = false;

    const std::string rebuilt = serializeTableGrid(grid, table.eol);
    ParsedTable reparsed;
    REQUIRE(parseMarkdownTableAt(rebuilt, 0, reparsed));
    REQUIRE(reparsed.rows.size() == 2);
    CHECK(reparsed.rows[0][0] == "名称");
    CHECK(reparsed.rows[1][0] == "甲");
    CHECK(reparsed.rows[1][1] == "2 | 3 4");
    CHECK(reparsed.alignments[1] == TableAlignment::RIGHT);

    // 预览模型能重新解析修改后的单元格文本，无需重新加载文档。
    const PreviewDocument preview = buildMarkdownPreview(rebuilt);
    bool foundUpdated = false;
    for (const PreviewLine& line : preview.lines)
    {
        for (const PreviewRun& run : line.runs)
        {
            foundUpdated = foundUpdated || run.text.find(L"2 | 3 4") != std::wstring::npos;
        }
    }
    CHECK(foundUpdated);
}

TEST_CASE("Workspace keeps readable accent labels across themes", "[ui][theme]")
{
    using namespace easypad;
    for (const auto& json : BuiltinThemeJson())
    {
        ThemeConfig config;
        std::string error;
        REQUIRE(ParseThemeConfig(json, config, error));
        INFO(config.id);
        auto ink = workspace::OnAccent(config.accent);
        CHECK(EnsureReadableContrast(ink, config.accent, 4.5) == ink);
    }
    CHECK(workspace::OnAccent(0x121212) == 0xFFFFFF);
    CHECK(workspace::OnAccent(0xFFFF00) != 0xFFFFFF);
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

TEST_CASE("Search position follows source ranges and wraps across tabs")
{
    using namespace easypad;
    const std::vector<text::MatchRanges> files = {
        text::findAllMatches("**中文** [中文](url)", "中文", true, false),
        {}, {{3, 6}}
    };
    auto hit = text::locateMatch(files, 0, 0, 0, false);
    CHECK(hit.total == 3);
    CHECK(hit.current == 1);
    const auto first = files[0].front();
    CHECK(text::locateMatch(files, 0, first.first, first.second, false).current == 1);
    CHECK(text::locateMatch(files, 0, first.first, first.second, true).current == 2);
    hit = text::locateMatch(files, 0, 0, files[0].back().second, true);
    CHECK(hit.document == 2);
    CHECK(hit.current == 3);
    CHECK(text::locateMatch(files, 2, 3, 6, true).current == 1);
    CHECK(text::locateMatch(files, 1, 0, 0, false).current == 0);
    CHECK(text::locateMatch({{}}, 0, 0, 0, true).total == 0);
    CHECK(text::locateMatch({{{2, 4}, {6, 8}}}, 0, 2, 2, true).current == 1);
}

TEST_CASE("Live Markdown keeps soft breaks and editable empty lines at physical offsets")
{
    using namespace easypad;
    MarkdownRenderOptions live;
    live.preserveLineBreaks = true;
    for (const auto& eol : { std::string("\n"), std::string("\r\n") })
    {
        const auto source = eol + "甲" + eol + "乙" + eol + eol + eol + "丙" + eol + eol;
        const auto doc = buildMarkdownPreview(source, live);
        REQUIRE(doc.lines.size() == 8);
        std::size_t start = 0;
        for (const auto& line : doc.lines)
        {
            CHECK(line.sourceStart == start);
            if (line.runs.empty()) CHECK(line.sourceEnd == start);
            const auto next = source.find('\n', start);
            start = next == std::string::npos ? source.size() : next + 1;
        }
        const auto compact = buildMarkdownPreview("a" + eol + "b");
        CHECK(compact.lines.size() == 1);
        const auto tail = buildMarkdownPreview("abc" + eol, live);
        REQUIRE(tail.lines.size() == 2);
        CHECK(tail.lines.back().sourceStart == 3 + eol.size());
    }
    CHECK(buildMarkdownPreview("", live).lines.size() == 1);
    CHECK(buildMarkdownPreview("\n\n", live).lines.size() == 3);
    const std::string table = "a\n\n\n| x | y |\n|---|---|\n| a | b |\n\nend";
    const auto model = buildMarkdownPreview(table, live);
    REQUIRE(model.tables.size() == 1);
    CHECK(model.lines.at(model.tables.front().firstLine).style == PreviewLineStyle::TABLE_HEADER);
    const std::string source = "abc\n\nxyz\n\n";
    const auto first = buildMarkdownPreviewChunk(source, 0, 5, live);
    const auto last = buildMarkdownPreviewChunk(source, 5, source.size(), live);
    REQUIRE(first.document.lines.size() == 2);
    REQUIRE(last.document.lines.size() == 3);
    CHECK(last.document.lines.front().sourceStart == 5);
    CHECK(last.document.lines.back().sourceStart == source.size());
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

TEST_CASE("Markdown table at EOF has one editable landing line in live preview", "[markdown][table]")
{
    using namespace easypad;
    MarkdownRenderOptions options;
    options.preserveLineBreaks = true;
    for (const auto& eol : { std::string("\n"), std::string("\r\n") })
    {
        const auto table = buildMarkdownTable({}, eol);
        const auto following = buildMarkdownPreview(table + eol + "正文", options);
        REQUIRE(following.tables.size() == 1);
        CHECK(following.tables.front().rowCount == 3);
        REQUIRE_FALSE(following.lines.empty());
        CHECK(following.lines.back().sourceStart == table.size() + eol.size());
        for (const auto& source : { table, table + eol })
        {
            const auto preview = buildMarkdownPreview(source, options);
            REQUIRE(preview.tables.size() == 1);
            REQUIRE_FALSE(preview.lines.empty());
            CHECK(preview.lines.back().sourceStart == source.size());
            CHECK(preview.lines.back().sourceEnd == source.size());
            CHECK(preview.lines.back().runs.empty());
        }
    }
}
