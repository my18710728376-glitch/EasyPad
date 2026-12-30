#pragma once

#include "AppUi.h"

namespace easypad
{
    namespace PreviewDetail
    {
        /** @brief 预览内联编辑卡片：源码编辑框在上方，实时渲染结果在下方。 */
        struct PreviewInlineCard
        {
            int line = -1;              /**< 卡片占用的预览输出行。 */
            bool math = false;          /**< true = 数学公式，false = Mermaid 图表。 */
            bool blockEdit = false;     /**< true = 所见即所得 Markdown 块源码编辑卡片。 */
            bool valid = false;         /**< 源码是否通过语法校验。 */
            bool empty = false;         /**< 公式内容已删空：不显示校验错误，也不渲染任何内容。 */
            bool hasRenderable = false; /**< 是否具备可绘制的排版 / 图表数据。 */
            bool isFlowchart = false;
            std::wstring label;
            std::wstring statusText;
            float editorHeight = 0.0f;
            float previewHeight = 0.0f;
            float height = 0.0f;
            MathTypeset formula;
            MermaidFlowchart chart;
            MermaidLayout flowLayout;
            MermaidSequence sequence;
            MermaidSequenceLayout sequenceLayout;
        };

        constexpr float kInlineCardPadX = 14.0f;
        constexpr float kInlineCardPadTop = 12.0f;
        constexpr float kInlineCardPadBottom = 14.0f;
        constexpr float kInlineHeaderHeight = 24.0f;
        constexpr float kInlineDividerGap = 8.0f;
        constexpr float kInlinePreviewGap = 10.0f;
        constexpr float kInlineCardLinePad = 4.0f;
        constexpr float kInlineEditorLineHeight = 24.0f;
        constexpr float kInlineCopyButtonWidth = 46.0f;
        constexpr float kInlineCopyButtonHeight = 20.0f;

        struct InlineCardGeometry
        {
            float editorY = 0.0f;
            float dividerY = 0.0f;
            float previewY = 0.0f;
            float height = 0.0f;
        };

        inline InlineCardGeometry ComputeInlineCardGeometry(float editorHeight, float previewHeight)
        {
            InlineCardGeometry geometry;
            geometry.editorY = kInlineCardPadTop + kInlineHeaderHeight;
            geometry.dividerY = geometry.editorY + editorHeight + kInlineDividerGap;
            geometry.previewY = geometry.dividerY + 1.0f + kInlinePreviewGap;
            geometry.height = geometry.previewY + previewHeight + kInlineCardPadBottom;
            return geometry;
        }

        /** @brief 由内联源码草稿计算校验结果、实时预览内容与卡片尺寸。 */
        inline PreviewInlineCard BuildInlineCardForSource(const std::wstring& source, MarkdownObjectKind kind,
            float innerWidth, int line)
        {
            PreviewInlineCard card;
            card.line = line;
            card.math = kind != MarkdownObjectKind::MERMAID;
            card.label = card.math ? L"数学公式" : L"mermaid";
            const std::string sourceUtf8 = text::wideToUtf8(source);
            const std::string trimmed = trimMarkdownObjectSource(sourceUtf8);

            int lineCount = 1;
            for (const wchar_t ch : source)
            {
                if (ch == L'\n')
                {
                    ++lineCount;
                }
            }
            card.editorHeight = std::clamp(12.0f + static_cast<float>(lineCount)
                * kInlineEditorLineHeight, 48.0f, 220.0f);

            if (card.math)
            {
                if (trimmed.empty())
                {
                    // 内容删空：不再提示“公式不能为空”，也不渲染公式；提交时由宿主移除该公式节点。
                    card.valid = true;
                    card.empty = true;
                    card.previewHeight = 44.0f;
                }
                else
                {
                    const LatexMathValidation validation = validateLatexMath(sourceUtf8);
                    card.valid = validation.valid;
                    card.statusText = validation.message;
                    if (card.valid)
                    {
                        const float fontSize = kind == MarkdownObjectKind::MATH_DISPLAY ? 19.0f : 18.0f;
                        MathTypeset formula = typesetLatexMath(text::utf8ToWide(trimmed), fontSize);
                        if (formula.valid() && formula.width > 0.0f)
                        {
                            card.formula = std::move(formula);
                            card.hasRenderable = true;
                            card.previewHeight = std::max(28.0f, card.formula.ascent
                                + card.formula.descent + 6.0f);
                        }
                        else
                        {
                            card.valid = false;
                            card.statusText = L"公式暂时无法排版，请检查 LaTeX 写法。";
                            card.previewHeight = 40.0f;
                        }
                    }
                    else
                    {
                        card.previewHeight = 44.0f;
                    }
                }
            }
            else
            {
                const MermaidValidationResult validation = validateMermaidSource(sourceUtf8);
                card.valid = validation.valid;
                card.statusText = validation.message;
                if (validation.valid)
                {
                    const float maxWidth = std::max(80.0f, innerWidth);
                    bool rendered = false;
                    if (validation.flowchart)
                    {
                        MermaidFlowchart chart;
                        if (parseMermaidFlowchart(sourceUtf8, chart))
                        {
                            MermaidLayout layout = layoutMermaidFlowchart(chart, maxWidth);
                            if (layout.width > 0.0f && !layout.nodes.empty())
                            {
                                card.chart = std::move(chart);
                                card.flowLayout = std::move(layout);
                                card.isFlowchart = true;
                                card.hasRenderable = true;
                                card.previewHeight = std::max(40.0f, card.flowLayout.height + 4.0f);
                                rendered = true;
                            }
                        }
                    }
                    else
                    {
                        MermaidSequence sequence;
                        if (parseMermaidSequence(sourceUtf8, sequence))
                        {
                            MermaidSequenceLayout layout = layoutMermaidSequence(sequence, maxWidth);
                            if (layout.width > 0.0f && !layout.centerX.empty())
                            {
                                card.sequence = std::move(sequence);
                                card.sequenceLayout = std::move(layout);
                                card.isFlowchart = false;
                                card.hasRenderable = true;
                                card.previewHeight = std::max(40.0f,
                                    card.sequenceLayout.height + 4.0f);
                                rendered = true;
                            }
                        }
                    }
                    if (!rendered)
                    {
                        card.valid = false;
                        card.statusText = L"图表解析失败，请检查节点与连线语法。";
                        card.previewHeight = 44.0f;
                    }
                }
                else
                {
                    card.previewHeight = 44.0f;
                }
            }
            card.height = ComputeInlineCardGeometry(card.editorHeight, card.previewHeight).height;
            return card;
        }

        /** @brief 所见即所得块编辑卡片：上方为 Markdown 源码编辑框，下方提示完成方式。 */
        inline PreviewInlineCard BuildBlockEditCard(const std::wstring& source, const std::wstring& label,
            int line)
        {
            PreviewInlineCard card;
            card.line = line;
            card.math = false;
            card.blockEdit = true;
            card.label = label;
            card.valid = true;
            card.hasRenderable = false;
            int lineCount = 1;
            for (const wchar_t ch : source)
            {
                if (ch == L'\n')
                {
                    ++lineCount;
                }
            }
            card.editorHeight = std::clamp(12.0f + static_cast<float>(lineCount)
                * kInlineEditorLineHeight, 48.0f, 320.0f);
            card.previewHeight = 26.0f;
            card.height = ComputeInlineCardGeometry(card.editorHeight, card.previewHeight).height;
            return card;
        }

        /** @brief 可编辑源块类型对应的卡片标题。 */
        inline std::wstring EditableBlockCardLabel(MarkdownEditBlockKind kind)
        {
            switch (kind)
            {
            case MarkdownEditBlockKind::HEADING:
                return L"Markdown \u00B7 \u6807\u9898";
            case MarkdownEditBlockKind::LIST:
                return L"Markdown \u00B7 \u5217\u8868\u9879";
            case MarkdownEditBlockKind::QUOTE:
                return L"Markdown \u00B7 \u5F15\u7528\u5757";
            case MarkdownEditBlockKind::CODE:
                return L"Markdown \u00B7 \u4EE3\u7801\u5757";
            case MarkdownEditBlockKind::TABLE:
                return L"Markdown \u00B7 \u8868\u683C";
            case MarkdownEditBlockKind::HORIZONTAL_RULE:
                return L"Markdown \u00B7 \u5206\u5272\u7EBF";
            case MarkdownEditBlockKind::FOOTNOTE:
                return L"Markdown \u00B7 \u811A\u6CE8";
            case MarkdownEditBlockKind::PARAGRAPH:
            default:
                return L"Markdown \u00B7 \u6BB5\u843D";
            }
        }

        /** @brief 表格编辑权限检查结果对应的中文提示。 */
        inline std::wstring TableEditPermissionMessage(TableEditPermission permission)
        {
            switch (permission)
            {
            case TableEditPermission::UNSUPPORTED_DOCUMENT:
                return L"无法修改表格：仅 Markdown 文档支持表格编辑。";
            case TableEditPermission::DOCUMENT_IS_LOCKED:
                return L"无法修改表格：当前文档已锁定为只读。";
            case TableEditPermission::FILE_IS_READ_ONLY:
                return L"无法修改表格：当前文件为只读，未获得写入权限。";
            case TableEditPermission::FILE_IS_NOT_WRITABLE:
                return L"无法修改表格：当前用户没有该文件的写入权限。";
            case TableEditPermission::PERMITTED:
            default:
                return {};
            }
        }

        /** @brief 预览中的嵌入图片（按占位行定位绘制）。 */
        struct PreviewEmbeddedImage
        {
            int line = 0;
            std::shared_ptr<ZufyUI::Image> image;
            float width = 0.0f;
            float height = 0.0f;
            std::wstring alt;
        };

        /** @brief 预览中的代码块（用于右上角复制 / 折叠按钮与底部展开提示）。 */
        struct PreviewEmbeddedCode
        {
            int firstLine = 0;
            int lastLine = 0;
            std::wstring text;
            int blockId = -1;
            bool folded = false;
            bool foldable = false;
            int totalLineCount = 0;
            int hiddenLineCount = 0;
            int footerLine = -1;   // 折叠状态下底部「展开全部」提示占据的预览行，-1 表示无
            std::wstring headerLabel;   // 代码语言标识（点击代码块时在左上角圆点右侧徽标中显示）
            ZufyUI::Color cardFill = ZufyUI::Color::FromArgb(255, 0xEF, 0xF5, 0xEA);
            ZufyUI::Color cardBorder = ZufyUI::Color::FromArgb(255, 0xDD, 0xE7, 0xD8);
        };

        // 代码块卡片与头部栏尺寸（BuildPreview 背景带与 PreviewTextEdit 叠绘共用同一组常量，保证几何严格一致）。
        constexpr float kCodeCardInsetLeft = 4.0f;
        constexpr float kCodeCardInsetRight = 6.0f;
        constexpr float kCodeCardPadTop = 2.0f;
        constexpr float kCodeCardPadBottom = 10.0f;
        constexpr float kCodeCardRadius = 10.0f;
        // 引用块：底色相对正文列左右各留对称外留白，块内文字再留内边距，不贴满容器边界。
        constexpr float kQuoteOuterInset = 10.0f;
        constexpr float kQuoteInnerPadX = 14.0f;
        constexpr float kQuoteTextLeft = 4.0f;      // 文本列左缘（与 TextEdit originX 一致）
        constexpr float kQuoteTextRight = 12.0f;    // 文本列右缘（与通用折行宽度 arrangedWidth - 16 一致）
        constexpr float kCodeHeaderLineMinHeight = 38.0f;
        constexpr float kCodeDotRadius = 4.5f;
        constexpr float kCodeDotSpacing = 15.0f;
        constexpr float kCodeDotFirstOffsetX = 18.0f;
        constexpr float kCodeBadgeOffsetX = 62.0f;
        constexpr float kCodeBadgeHeight = 28.0f;

        /** @brief 远程图片后台下载结果；析构函数省略：detached 线程可能在退出时仍写入。 */
        struct RemoteImageEntry
        {
            bool done = false;
            std::vector<unsigned char> bytes;
            int failedAttempts = 0;
            std::chrono::steady_clock::time_point retryAfter{};
        };

        inline std::mutex& RemoteImageMutex()
        {
            static std::mutex* mutex = new std::mutex();
            return *mutex;
        }

        inline std::unordered_map<std::wstring, RemoteImageEntry>& RemoteImageEntries()
        {
            static std::unordered_map<std::wstring, RemoteImageEntry>* entries =
                new std::unordered_map<std::wstring, RemoteImageEntry>();
            return *entries;
        }

        /** @brief 写入剪贴板（UTF-16 文本），返回是否成功。 */
        inline bool CopyTextToClipboard(const std::wstring& text)
        {
            if (!OpenClipboard(nullptr))
            {
                return false;
            }
            EmptyClipboard();
            const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
            HGLOBAL handle = GlobalAlloc(GMEM_MOVEABLE, bytes);
            bool copied = false;
            if (handle != nullptr)
            {
                if (void* data = GlobalLock(handle))
                {
                    std::memcpy(data, text.c_str(), bytes);
                    GlobalUnlock(handle);
                    copied = SetClipboardData(CF_UNICODETEXT, handle) != nullptr;
                }
                if (!copied)
                {
                    GlobalFree(handle);
                }
            }
            CloseClipboard();
            return copied;
        }

        /** @brief 读取剪贴板中的 Unicode 文本；无文本或打开失败时返回 false。 */
        inline bool ReadTextFromClipboard(std::wstring& text)
        {
            text.clear();
            if (!OpenClipboard(nullptr))
            {
                return false;
            }
            HANDLE handle = GetClipboardData(CF_UNICODETEXT);
            if (handle != nullptr)
            {
                if (const wchar_t* data = static_cast<const wchar_t*>(GlobalLock(handle)))
                {
                    text = data;
                    GlobalUnlock(handle);
                }
            }
            CloseClipboard();
            return handle != nullptr;
        }

        /** @brief 解码路径中的百分号转义（%20 等），非法转义原样保留。 */
        inline std::string PercentDecodePath(const std::string& input)
        {
            const auto hexValue = [](char ch) -> int
            {
                if (ch >= '0' && ch <= '9') return ch - '0';
                if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
                if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
                return -1;
            };
            std::string output;
            output.reserve(input.size());
            for (std::size_t i = 0; i < input.size(); ++i)
            {
                if (input[i] == '%' && i + 2 < input.size())
                {
                    const int high = hexValue(input[i + 1]);
                    const int low = hexValue(input[i + 2]);
                    if (high >= 0 && low >= 0)
                    {
                        output.push_back(static_cast<char>((high << 4) | low));
                        i += 2;
                        continue;
                    }
                }
                output.push_back(input[i]);
            }
            return output;
        }

        /** @brief 用 WinHTTP 同步下载 http/https 图片到内存；失败、非 200 或超限返回空。 */
        inline std::vector<unsigned char> DownloadRemoteImage(const std::wstring& url)
        {
            std::vector<unsigned char> result;
            URL_COMPONENTS parts{};
            parts.dwStructSize = sizeof(parts);
            wchar_t host[256] = {};
            wchar_t path[4096] = {};
            parts.lpszHostName = host;
            parts.dwHostNameLength = static_cast<DWORD>(std::size(host) - 1);
            parts.lpszUrlPath = path;
            parts.dwUrlPathLength = static_cast<DWORD>(std::size(path) - 1);
            if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &parts))
            {
                return result;
            }
            HINTERNET session = WinHttpOpen(L"EasyPad/2.8.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (session == nullptr)
            {
                session = WinHttpOpen(L"EasyPad/2.8.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            }
            if (session == nullptr)
            {
                return result;
            }
            WinHttpSetTimeouts(session, 4000, 4000, 8000, 12000);
            HINTERNET connection = WinHttpConnect(session, host, parts.nPort, 0);
            if (connection != nullptr)
            {
                const DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
                HINTERNET request = WinHttpOpenRequest(connection, L"GET", path, nullptr,
                    WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
                if (request != nullptr)
                {
                    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
                    WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirect,
                        sizeof(redirect));
                    if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
                        && WinHttpReceiveResponse(request, nullptr))
                    {
                        DWORD status = 0;
                        DWORD statusSize = sizeof(status);
                        WinHttpQueryHeaders(request,
                            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
                        if (status == HTTP_STATUS_OK)
                        {
                            bool valid = true;
                            for (;;)
                            {
                                DWORD available = 0;
                                if (!WinHttpQueryDataAvailable(request, &available) || available == 0)
                                {
                                    break;
                                }
                                if (result.size() + available > kRemoteImageMaxBytes)
                                {
                                    valid = false;
                                    break;
                                }
                                const std::size_t offset = result.size();
                                result.resize(offset + available);
                                DWORD read = 0;
                                if (!WinHttpReadData(request, result.data() + offset, available, &read))
                                {
                                    valid = false;
                                    break;
                                }
                                result.resize(offset + read);
                                if (read == 0)
                                {
                                    break;
                                }
                            }
                            if (!valid)
                            {
                                result.clear();
                            }
                        }
                    }
                    WinHttpCloseHandle(request);
                }
                WinHttpCloseHandle(connection);
            }
            WinHttpCloseHandle(session);
            return result;
        }

        /** @brief 在后台线程下载远程图片；完成后向主窗口投递 kRemoteImageMessage。 */
        inline void RequestRemoteImage(const std::wstring& url, HWND notifyWindow)
        {
            {
                std::lock_guard<std::mutex> lock(RemoteImageMutex());
                auto& entries = RemoteImageEntries();
                const auto existing = entries.find(url);
                if (existing != entries.end())
                {
                    const bool canRetry = existing->second.done && existing->second.bytes.empty()
                        && std::chrono::steady_clock::now() >= existing->second.retryAfter;
                    if (!canRetry)
                    {
                        return;
                    }
                    entries.erase(existing);
                }
                RemoteImageEntries().emplace(url, RemoteImageEntry{});
            }
            std::thread([url, notifyWindow]()
            {
                std::vector<unsigned char> bytes = DownloadRemoteImage(url);
                {
                    std::lock_guard<std::mutex> lock(RemoteImageMutex());
                    RemoteImageEntry& entry = RemoteImageEntries()[url];
                    entry.bytes = std::move(bytes);
                    entry.done = true;
                    if (entry.bytes.empty())
                    {
                        entry.failedAttempts = std::min(entry.failedAttempts + 1, 4);
                        entry.retryAfter = std::chrono::steady_clock::now()
                            + std::chrono::seconds(3 * entry.failedAttempts);
                    }
                }
                if (notifyWindow != nullptr)
                {
                    PostMessageW(notifyWindow, kRemoteImageMessage, 0, 0);
                }
            }).detach();
        }

        /** @brief 预览中的 Mermaid 流程图（按占位行定位绘制）。 */
        struct PreviewEmbeddedDiagram
        {
            int line = 0;
            MermaidFlowchart chart;
            MermaidLayout layout;
        };

        /** @brief 预览中的 Mermaid 时序图（按占位行定位绘制）。 */
        struct PreviewEmbeddedSequence
        {
            int line = 0;
            MermaidSequence sequence;
            MermaidSequenceLayout layout;
        };

        /** @brief 预览中的数学公式（行内或块级）。 */
        struct PreviewEmbeddedMath
        {
            int line = 0;
            float x = 0.0f;      /**< 行内公式相对内容左边界的偏移；块级公式忽略。 */
            bool display = false;
            MathTypeset formula;
        };

        /** @brief 无序列表项目符号：按整行文字的垂直中心叠绘，避免基线对齐造成偏上。 */
        struct PreviewEmbeddedBullet
        {
            int line = 0;
            float x = 0.0f;      /**< 相对内容左边界的偏移，由占位 Run 的宽度累加得到。 */
            float width = 0.0f;  /**< 构建预览时缓存的符号宽度，避免滚动时每帧重新测量。 */
            std::wstring glyph;
            ZufyUI::FontSpec font;
            ZufyUI::Color color;
        };

        /** @brief 任务列表复选框：按固定尺寸矢量叠绘，勾选前后不改变字体与行高。 */
        struct PreviewEmbeddedCheckbox
        {
            int line = 0;
            float x = 0.0f;
            float size = 0.0f;
            bool checked = false;
        };

        /** @brief 代码块 / 表格的渐显区域：按行范围绘制与背景同色的淡出遮罩。 */
        struct PreviewRevealBlock
        {
            int key = 0;
            int firstLine = 0;
            int lastLine = 0;
            float padTop = 0.0f;
            float padBottom = 0.0f;
            float radius = 4.0f;
        };

        /** @brief 在指定矩形内居中绘制单段文本（用于节点标签与连线标签）。 */
        inline void DrawPreviewTextInRect(ID2D1RenderTarget* rt, const std::wstring& text,
            const ZufyUI::FontSpec& font, const ZufyUI::Color& color,
            const ZufyUI::Rect& rect)
        {
            if (text.empty() || rt == nullptr || rect.width <= 1.0f || rect.height <= 1.0f)
            {
                return;
            }
            ZufyUI::FontManager& manager = ZufyUI::FontManager::Instance();
            IDWriteFactory* factory = manager.GetFactory();
            IDWriteTextFormat* format = manager.GetFormat(font);
            if (factory == nullptr || format == nullptr)
            {
                return;
            }
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                format, rect.width, rect.height, layout.GetAddressOf())) || !layout)
            {
                return;
            }
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
            if (FAILED(rt->CreateSolidColorBrush(color.ToD2D(), brush.GetAddressOf())) || !brush)
            {
                return;
            }
            rt->DrawTextLayout(D2D1::Point2F(rect.x, rect.y), layout.Get(), brush.Get());
        }
    }
    using namespace PreviewDetail;
}
