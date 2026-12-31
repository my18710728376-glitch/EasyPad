#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "TextTypes.h"

namespace easypad::text
{
    /** @brief 返回 UTF-8 首字节对应的码点字节长度（非法首字节返回 1）。 */
    std::size_t utf8CodePointLength(std::uint8_t leadByte);

    /** @brief 计算字节偏移处的 1 基行列（列按 Unicode 码点计数）。 */
    TextPosition positionAt(const std::string& utf8Text, std::size_t offset);

    /** @brief 把 1 基行列转换为字节偏移（越界时夹到文本末尾）。 */
    std::size_t offsetAt(const std::string& utf8Text, TextPosition position);

    /** @brief 检测文本的主要换行符风格。 */
    EolStyle detectEol(const std::string& text);

    /** @brief 把所有换行符统一为 LF。 */
    std::string normalizeToLf(const std::string& text);

    /** @brief 忽略换行风格差异（CRLF / LF / CR）比较两段文本内容是否一致。 */
    bool sameTextIgnoringEol(const std::string& a, const std::string& b);

    /** @brief 把文本换行符统一为指定风格。 */
    std::string convertEol(const std::string& text, EolStyle eol);

    /** @brief 粗略判断内容是否为二进制（前 4KB 出现 NUL 即视为二进制）。 */
    bool isProbablyBinary(const std::string& text);

    /** @brief UTF-8 转 UTF-16 wstring（非法序列替换为 U+FFFD）。 */
    std::wstring utf8ToWide(const std::string& utf8Text);

    /** @brief UTF-16 wstring 转 UTF-8。 */
    std::string wideToUtf8(const std::wstring& wideText);

    /** @brief UTF-16 字节流（含/不含 BOM）转 UTF-8。 */
    std::string utf16ToUtf8(const std::string& bytes, bool littleEndian);

    /** @brief UTF-8 转 UTF-16 字节流，可选择写入 BOM。 */
    std::string utf8ToUtf16(const std::string& utf8Text, bool littleEndian, bool withBom);

    /** @brief 根据文件名后缀判断文档语言。 */
    TextLanguage detectLanguageFromName(const std::string& fileName);

    /** @brief 语言的中文显示名称。 */
    const char* languageDisplayName(TextLanguage language);

    /** @brief 语言对应的默认扩展名（含点号）。 */
    const char* languageExtension(TextLanguage language);

    /** @brief 把字节数格式化为易读文本。 */
    std::string formatByteSize(std::uintmax_t bytes);

    /** @brief 统计中英文混合文本的字数（CJK 每字计 1，拉丁/数字连续串计 1）。 */
    std::size_t countWords(const std::string& utf8Text);

    /** @brief [start, end) 处的匹配前后均不连接单词字符时返回 true（全字匹配）。 */
    bool isWholeWordMatch(const std::string& utf8Text, std::size_t start, std::size_t end);

    /** @brief 校验 ECMAScript 正则表达式是否合法；失败时可选返回错误描述。 */
    bool isValidRegex(const std::string& pattern, std::string* error = nullptr);

    /** @brief 收集全部匹配区间；支持区分大小写、全字匹配与正则模式（useRegex=true）。 */
    std::vector<std::pair<std::size_t, std::size_t>> findAllMatches(
        const std::string& utf8Text, const std::string& query,
        bool matchCase, bool wholeWord, bool useRegex = false,
        std::size_t maxMatches = std::string::npos);

    // Reuse the decoded prefix for ordered offsets in one document.
    struct PositionCursor
    {
        std::size_t index = 0;
        TextPosition position;
        TextPosition advance(const std::string& text, std::size_t offset);
    };

    using MatchRanges = std::vector<std::pair<std::size_t, std::size_t>>;
    struct SearchPosition
    {
        int document = -1;
        int index = -1;
        int current = 0;
        int total = 0;
    };

    // 按标签顺序编号。刷新保留当前命中，下一处从选区末尾开始，最后一个文件之后回绕。
    SearchPosition locateMatch(const std::vector<MatchRanges>& files, int active,
        std::size_t start, std::size_t end, bool advance);

    /** @brief 替换全部匹配并返回新文本；正则模式替换串支持 $1..$9 / $& / $$。 */
    std::string replaceAllMatches(const std::string& utf8Text, const std::string& query,
        const std::string& replacement, bool matchCase, bool wholeWord, bool useRegex = false,
        std::size_t* replaced = nullptr);
}
