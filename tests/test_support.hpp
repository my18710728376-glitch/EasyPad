#pragma once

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
