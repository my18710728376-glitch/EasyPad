#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>

#include "core/PrintLayout.h"

namespace easypad
{
    /** @brief 一次打印/导出任务的内容与版式参数。 */
    struct PrintJobOptions
    {
        std::wstring title;                 /**< 文档名，用作默认页眉与作业名。 */
        bool markdown = false;              /**< true 时按 Markdown 预览版式排版；否则按等宽文本排版。 */
        std::string text;                   /**< 待打印文本（UTF-8，整篇或选区）。 */
        std::wstring baseDir;               /**< 文档所在目录，用于解析相对图片路径。 */
        std::wstring bodyFontFamily;        /**< 正文字体与 Markdown 预览共用回退链。 */
        std::wstring codeFontFamily;        /**< 代码字体族；为空时使用 Consolas。 */
        PrintPageSettings settings;         /**< 纸张/边距/页眉页脚设置。 */
    };

    /**
     * @brief 弹出系统打印对话框并打印文档。
     * @return 打印作业成功提交返回 true；用户取消返回 false 且 error 为空。
     */
    bool PrintDocumentInteractive(HWND owner, const PrintJobOptions& options, std::wstring& error);

    /**
     * @brief 使用系统 "Microsoft Print to PDF" 驱动把文档导出为 PDF。
     * @param outputPath 目标 PDF 完整路径（建议以 .pdf 结尾）。
     * @return 成功返回 true；失败返回 false 并写入 error。
     */
    bool ExportDocumentToPdf(const PrintJobOptions& options, const std::wstring& outputPath,
        std::wstring& error);
}
