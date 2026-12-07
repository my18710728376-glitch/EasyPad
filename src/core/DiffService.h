#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace easypad
{
    /** @brief 差异块的变更类型。 */
    enum class DiffChangeKind
    {
        MODIFIED,   /**< 两侧都存在该段内容，但内容被修改。 */
        ADDED,      /**< 仅右侧文件存在该段内容。 */
        REMOVED     /**< 仅左侧文件存在该段内容。 */
    };

    /**
     * @brief 行内变更区间。
     * @note start 为相对行首的 UTF-8 字节偏移，length 为字节长度。
     */
    struct DiffRange
    {
        std::size_t start = 0;
        std::size_t length = 0;
    };

    /** @brief 差异块内的一行说明（含字符级变更区间）。 */
    struct DiffLinePair
    {
        int leftLine = -1;    /**< 左侧行号（0 基）；-1 表示该行仅在右侧存在。 */
        int rightLine = -1;   /**< 右侧行号（0 基）；-1 表示该行仅在左侧存在。 */
        DiffChangeKind kind = DiffChangeKind::MODIFIED;
        std::vector<DiffRange> leftRanges;    /**< 左侧行内变更区间（可为空）。 */
        std::vector<DiffRange> rightRanges;   /**< 右侧行内变更区间（可为空）。 */
    };

    /** @brief 一段连续的差异行。 */
    struct DiffHunk
    {
        DiffChangeKind kind = DiffChangeKind::MODIFIED;
        int leftStartLine = 0;    /**< 左侧起始行号（0 基）。 */
        int leftLineCount = 0;    /**< 左侧涉及行数，可为 0（纯新增）。 */
        int rightStartLine = 0;   /**< 右侧起始行号（0 基）。 */
        int rightLineCount = 0;   /**< 右侧涉及行数，可为 0（纯删除）。 */
        std::vector<DiffLinePair> lines;
    };

    /** @brief 两个文本的对比结果。 */
    struct DiffResult
    {
        std::vector<DiffHunk> hunks;
        int leftLineCount = 0;
        int rightLineCount = 0;
        int modifiedHunks = 0;
        int addedHunks = 0;
        int removedHunks = 0;
        bool identical = true;
    };

    /**
     * @brief 把文本拆分为行（兼容 LF / CRLF / CR）。
     * @note 末尾换行不会产生额外的空行。
     */
    std::vector<std::string> splitLines(const std::string& utf8Text);

    /**
     * @brief 计算两个 UTF-8 文本的行级差异，并对修改块内的配对行计算字符级差异。
     * @param leftUtf8 左侧文本（建议已统一为 LF）。
     * @param rightUtf8 右侧文本（建议已统一为 LF）。
     */
    DiffResult computeDiff(const std::string& leftUtf8, const std::string& rightUtf8);
}
