#include "test_support.hpp"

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
        document.snapshot = std::make_shared<const std::string>("# 标题\n\n未保存的修改\n");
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
        document.baseline = std::make_shared<const std::string>("初始内容");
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

