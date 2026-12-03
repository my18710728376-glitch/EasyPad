#pragma once

#include <cstddef>
#include <string>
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
        std::size_t caret = 0;                     // 关闭前的字节偏移
        bool dirty = false;
    };

    /** @brief 一次会话的完整快照。 */
    struct SessionState
    {
        int activeIndex = -1;
        std::vector<SessionDocumentState> documents;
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
