#include "test_support.hpp"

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

