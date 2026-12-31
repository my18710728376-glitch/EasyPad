#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "TextTypes.h"

namespace easypad
{
    /** @brief 会话中单个文档的完整状态（含未保存内容）。 */
    struct SessionDocumentState
    {
        std::wstring path;                         // 完整路径，空表示未命名文档
        std::wstring name;                         // 标签显示名
        TextLanguage language = TextLanguage::PLAIN_TEXT;
        TextEncoding encoding = TextEncoding::UTF8;
        EolStyle eol = EolStyle::CRLF;
        std::string text;                          // 完整 UTF-8 文本（包含未保存修改）
        /** @brief 未命名文档的内容基线：重启后仍可按真实内容判断是否存在未保存修改。 */
        std::string savedText;
        bool hasSavedText = false;
        std::size_t caret = 0;                     // 关闭前的字节偏移
        bool dirty = false;
        // Writer shares the immutable editor buffer. Restored sessions use text.
        std::shared_ptr<const std::string> snapshot;
        std::shared_ptr<const std::string> baseline;
        uint32_t tabColor = 0;                     // 0xRRGGBB 标签颜色，0 = 跟随主题默认
    };

    /** @brief 一次会话的完整快照。 */
    struct SessionState
    {
        int activeIndex = -1;
        std::vector<SessionDocumentState> documents;
        /** @brief 最近打开过的磁盘文件路径（最新在前）；旧会话文件缺少该字段时为空。 */
        std::vector<std::wstring> recentFiles;
    };

    /** @brief 单线程串行保存独立会话快照，仅保留最新待写快照；析构时排空。 */
    class SessionWriter
    {
    public:
        explicit SessionWriter(std::wstring filePath);
        ~SessionWriter();

        SessionWriter(const SessionWriter&) = delete;
        SessionWriter& operator=(const SessionWriter&) = delete;

        void Submit(SessionState state);
        /** @brief 等待写入排空并返回最近一次保存结果；未提交过快照时返回成功。 */
        bool Flush(std::string& error);
        std::optional<bool> LastResult()
        {
            std::lock_guard lock(mutex_);
            if (pending_ || writing_) return std::nullopt;
            return saved_;
        }

    private:
        void Run();

        std::wstring filePath_;
        std::mutex mutex_;
        std::condition_variable condition_;
        std::optional<SessionState> pending_;
        bool writing_ = false;
        bool stopping_ = false;
        bool saved_ = true;
        std::string error_;
        std::thread worker_;
    };

    /** @brief 默认会话文件路径：%APPDATA%\\EasyPad\\session.json。 */
    std::wstring DefaultSessionFilePath();

    /**
     * @brief 原子写入会话文件：先写临时文件，再替换目标文件。
     * @details 写入中断时旧文件保持有效，避免异常退出损坏会话记录。
     */
    bool SaveSessionState(const SessionState& state, const std::wstring& filePath, std::string& error);

    /** @brief 读取会话文件；文件缺失或内容损坏时返回 false，且不修改 state。 */
    bool LoadSessionState(const std::wstring& filePath, SessionState& state, std::string& error);
}
