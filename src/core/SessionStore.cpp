#include "SessionStore.h"

#include <filesystem>
#include <fstream>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#include <windows.h>
#endif

#include "SyntaxHighlight.h"
#include "TextUtils.h"

namespace easypad
{
    namespace
    {
        using OrderedJson = nlohmann::ordered_json;

        constexpr int kSessionVersion = 1;

        const char* LanguageName(TextLanguage language)
        {
            return syntax::LanguageId(language);
        }

        TextLanguage ParseLanguage(const std::string& value)
        {
            const std::optional<TextLanguage> parsed = syntax::ParseLanguageId(value);
            return parsed.value_or(TextLanguage::PLAIN_TEXT);
        }

        const char* EncodingName(TextEncoding encoding)
        {
            switch (encoding)
            {
            case TextEncoding::UTF8_BOM:
                return "utf8_bom";
            case TextEncoding::UTF16_LE:
                return "utf16_le";
            case TextEncoding::UTF16_BE:
                return "utf16_be";
            case TextEncoding::UTF8:
            default:
                return "utf8";
            }
        }

        TextEncoding ParseEncoding(const std::string& value)
        {
            if (value == "utf8_bom")
            {
                return TextEncoding::UTF8_BOM;
            }
            if (value == "utf16_le")
            {
                return TextEncoding::UTF16_LE;
            }
            if (value == "utf16_be")
            {
                return TextEncoding::UTF16_BE;
            }
            return TextEncoding::UTF8;
        }

        const char* EolName(EolStyle eol)
        {
            return eol == EolStyle::CRLF ? "crlf" : "lf";
        }

        EolStyle ParseEol(const std::string& value)
        {
            return value == "crlf" ? EolStyle::CRLF : EolStyle::LF;
        }

        std::string ReadFile(const std::filesystem::path& path, bool& ok)
        {
            ok = false;
            std::ifstream input(path, std::ios::binary);
            if (!input)
            {
                return {};
            }
            std::string content((std::istreambuf_iterator<char>(input)),
                std::istreambuf_iterator<char>());
            if (input.bad())
            {
                return {};
            }
            ok = true;
            return content;
        }

        bool ReplaceFile(const std::filesystem::path& from, const std::filesystem::path& to,
            std::string& error)
        {
#ifdef _WIN32
            if (!MoveFileExW(from.c_str(), to.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            {
                error = "替换会话文件失败（错误码 " + std::to_string(GetLastError()) + "）";
                return false;
            }
            return true;
#else
            std::error_code code;
            std::filesystem::rename(from, to, code);
            if (code)
            {
                error = "替换会话文件失败：" + code.message();
                return false;
            }
            return true;
#endif
        }
    }

    SessionWriter::SessionWriter(std::wstring filePath)
        : filePath_(std::move(filePath)), worker_(&SessionWriter::Run, this)
    {
    }

    SessionWriter::~SessionWriter()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        condition_.notify_all();
        worker_.join();
    }

    void SessionWriter::Submit(SessionState state)
    {
        std::optional<SessionState> incoming(std::move(state));
        {
            std::lock_guard<std::mutex> lock(mutex_);
            pending_.swap(incoming);
        }
        condition_.notify_all();
    }

    bool SessionWriter::Flush(std::string& error)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        condition_.wait(lock, [this] { return !pending_ && !writing_; });
        error = error_;
        return saved_;
    }

    void SessionWriter::Run()
    {
        for (;;)
        {
            SessionState state;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                condition_.wait(lock, [this] { return stopping_ || pending_.has_value(); });
                if (!pending_)
                {
                    return;
                }
                state = std::move(*pending_);
                pending_.reset();
                writing_ = true;
            }

            bool saved = false;
            std::string error;
            try
            {
                saved = SaveSessionState(state, filePath_, error);
            }
            catch (const std::exception& exception)
            {
                error = exception.what();
            }
            catch (...)
            {
                error = "保存会话时发生未知异常";
            }
#ifdef _WIN32
            if (!saved)
            {
                OutputDebugStringA("SessionWriter: ");
                OutputDebugStringA(error.c_str());
                OutputDebugStringA("\n");
            }
#endif

            {
                std::lock_guard<std::mutex> lock(mutex_);
                saved_ = saved;
                error_.swap(error);
                writing_ = false;
            }
            condition_.notify_all();
        }
    }

    std::wstring DefaultSessionFilePath()
    {
        std::wstring base;
#ifdef _WIN32
        wchar_t buffer[MAX_PATH] = {};
        const DWORD length = GetEnvironmentVariableW(L"APPDATA", buffer, MAX_PATH);
        if (length > 0 && length < MAX_PATH)
        {
            base.assign(buffer, length);
        }
#endif
        if (base.empty())
        {
            std::error_code code;
            base = std::filesystem::current_path(code).wstring();
        }
        return (std::filesystem::path(base) / L"EasyPad" / L"session.json").wstring();
    }

    bool SaveSessionState(const SessionState& state, const std::wstring& filePath, std::string& error)
    {
        error.clear();
        if (filePath.empty())
        {
            error = "会话文件路径为空";
            return false;
        }

        try
        {
            OrderedJson root;
            root["version"] = kSessionVersion;
            root["activeIndex"] = state.activeIndex;
            OrderedJson documents = OrderedJson::array();
            for (const SessionDocumentState& document : state.documents)
            {
                OrderedJson item;
                item["path"] = text::wideToUtf8(document.path);
                item["name"] = text::wideToUtf8(document.name);
                item["language"] = LanguageName(document.language);
                item["encoding"] = EncodingName(document.encoding);
                item["eol"] = EolName(document.eol);
                item["caret"] = document.caret;
                item["dirty"] = document.dirty;
                item["tabColor"] = document.tabColor;
                if (document.hasSavedText)
                {
                    item["hasSavedText"] = true;
                    item["savedText"] = document.baseline ? *document.baseline : document.savedText;
                }
                item["text"] = document.snapshot ? *document.snapshot : document.text;
                documents.push_back(std::move(item));
            }
            root["documents"] = std::move(documents);
            OrderedJson recentFiles = OrderedJson::array();
            for (const std::wstring& path : state.recentFiles)
            {
                if (!path.empty())
                {
                    recentFiles.push_back(text::wideToUtf8(path));
                }
            }
            root["recentFiles"] = std::move(recentFiles);
            const std::string payload = root.dump();

            const std::filesystem::path target(filePath);
            std::error_code code;
            if (target.has_parent_path())
            {
                std::filesystem::create_directories(target.parent_path(), code);
            }
            const std::filesystem::path temp = target.wstring() + L".tmp";
            {
                std::ofstream output(temp, std::ios::binary | std::ios::trunc);
                if (!output)
                {
                    error = "无法写入会话临时文件";
                    return false;
                }
                output.write(payload.data(), static_cast<std::streamsize>(payload.size()));
                output.flush();
                if (!output)
                {
                    error = "写入会话临时文件失败";
                    output.close();
                    std::filesystem::remove(temp, code);
                    return false;
                }
            }
            if (!ReplaceFile(temp, target, error))
            {
                std::filesystem::remove(temp, code);
                return false;
            }
            return true;
        }
        catch (const std::exception& exception)
        {
            error = std::string("序列化会话失败：") + exception.what();
            return false;
        }
    }

    bool LoadSessionState(const std::wstring& filePath, SessionState& state, std::string& error)
    {
        error.clear();
        if (filePath.empty())
        {
            error = "会话文件路径为空";
            return false;
        }

        const std::filesystem::path path(filePath);
        std::error_code code;
        if (!std::filesystem::exists(path, code))
        {
            error = "会话文件不存在";
            return false;
        }

        bool readOk = false;
        const std::string payload = ReadFile(path, readOk);
        if (!readOk)
        {
            error = "读取会话文件失败";
            return false;
        }

        try
        {
            const OrderedJson root = OrderedJson::parse(payload);
            if (!root.is_object())
            {
                error = "会话文件格式无效";
                return false;
            }
            if (root.value("version", 0) != kSessionVersion)
            {
                error = "会话文件版本不兼容";
                return false;
            }
            const auto found = root.find("documents");
            if (found == root.end() || !found->is_array())
            {
                error = "会话文件缺少文档列表";
                return false;
            }

            SessionState loaded;
            for (const OrderedJson& item : *found)
            {
                if (!item.is_object())
                {
                    continue;
                }
                SessionDocumentState document;
                document.path = text::utf8ToWide(item.value("path", std::string()));
                document.name = text::utf8ToWide(item.value("name", std::string()));
                document.language = ParseLanguage(item.value("language", std::string()));
                document.encoding = ParseEncoding(item.value("encoding", std::string()));
                document.eol = ParseEol(item.value("eol", std::string()));
                document.text = item.value("text", std::string());
                document.caret = item.value("caret", std::size_t{ 0 });
                document.dirty = item.value("dirty", false);
                // 基线字段为后续新增：旧会话文件缺失时保持无基线，沿用脏标记判断。
                document.hasSavedText = item.value("hasSavedText", false);
                if (document.hasSavedText)
                {
                    document.savedText = item.value("savedText", std::string());
                }
                // 旧会话文件无该字段时默认为 0（跟随主题）。
                // 真实颜色编码为 0xFFRRGGBB（前缀区分黑色与"默认"），非法值回退为默认。
                const uint64_t rawColor = item.value("tabColor", uint64_t{ 0 });
                document.tabColor = (rawColor == 0
                    || (rawColor <= 0xFFFFFFFFu && (rawColor >> 24) == 0xFF))
                    ? static_cast<uint32_t>(rawColor) : 0;
                if (document.caret > document.text.size())
                {
                    document.caret = document.text.size();
                }
                loaded.documents.push_back(std::move(document));
            }

            // 最近文件为后续新增字段：旧会话文件缺失时保持空列表。
            if (const auto recent = root.find("recentFiles");
                recent != root.end() && recent->is_array())
            {
                for (const OrderedJson& item : *recent)
                {
                    if (!item.is_string())
                    {
                        continue;
                    }
                    const std::wstring recentPath = text::utf8ToWide(item.get<std::string>());
                    if (!recentPath.empty())
                    {
                        loaded.recentFiles.push_back(recentPath);
                    }
                }
            }

            loaded.activeIndex = root.value("activeIndex", -1);
            if (loaded.activeIndex < 0
                || loaded.activeIndex >= static_cast<int>(loaded.documents.size()))
            {
                loaded.activeIndex = loaded.documents.empty() ? -1 : 0;
            }
            state = std::move(loaded);
            return true;
        }
        catch (const std::exception& exception)
        {
            error = std::string("解析会话文件失败：") + exception.what();
            return false;
        }
    }
}
