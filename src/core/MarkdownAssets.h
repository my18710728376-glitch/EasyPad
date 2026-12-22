#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace easypad
{
    /** @brief 文本中的图片引用：start/end 为可替换 src 在源码中的字节区间（Markdown 含尖括号包裹时一并包含）。 */
    struct MarkdownImageRef
    {
        std::size_t start = 0;
        std::size_t end = 0;
        std::string source;      // 原始地址：Markdown 语法去掉尖括号，HTML 保持引号内原文
        bool html = false;       // 来自 <img ... src="...">
        bool angle = false;      // Markdown 目标使用 <...> 包裹
    };

    /**
     * @brief 扫描 Markdown 图片语法 ![alt](src "title") 与 HTML <img ... src="...">。
     * @param text UTF-8 文本（Markdown 或纯文本）。
     * @return 按出现顺序排列的图片引用；start/end 指向源码中 src 的字节区间。
     */
    std::vector<MarkdownImageRef> FindImageReferences(const std::string& text);

    /** @brief src 是否 http:// 或 https:// 远程地址。 */
    bool IsRemoteImageSource(const std::string& source);

    /** @brief src 是否 data: 内嵌数据。 */
    bool IsDataImageSource(const std::string& source);

    /** @brief 生成 Markdown 图片目标文本：路径含空白、括号或尖括号时用 <...> 包裹。 */
    std::string FormatMarkdownImageDestination(const std::string& path);

    /**
     * @brief 依次用 replacements 替换 text 中 refs 的 src 区间（与 refs 等长）。
     * @return 替换后的新文本；区间非法或越界时跳过该项。
     */
    std::string ReplaceImageReferences(const std::string& text,
        const std::vector<MarkdownImageRef>& refs,
        const std::vector<std::string>& replacements);
}
