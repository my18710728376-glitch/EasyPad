// 内部实现片段：由 MarkdownPreview.cpp 在 namespace easypad 的匿名命名空间内按序包含。
// 不要单独编译此文件。
        bool IsInlineTextRun(const PreviewRun& run)
        {
            if (!run.mathSource.empty())
            {
                return false;
            }
            const PreviewInlineStyle& s = run.style;
            return !(s.code || s.math || s.marker || s.taskCheckbox || s.codeLabel
                || s.codeKeyword || s.codeString || s.codeComment || s.codeNumber
                || s.codeProperty);
        }

        bool CanMergePreviewRun(const PreviewRun& existing, const PreviewRun& candidate)
        {
            return existing.style == candidate.style && !existing.style.footnoteRef
                && existing.mathSource.empty() && candidate.mathSource.empty()
                && existing.linkUrl == candidate.linkUrl
                && existing.linkTitle == candidate.linkTitle;
        }

        /** @brief 合并同风格 Run 时把源码范围扩展为包络区间，保留合并前覆盖的全部源位置。 */
        void MergePreviewRunSource(PreviewRun& target, const PreviewRun& candidate)
        {
            if (candidate.sourceStart == std::string::npos
                || candidate.sourceEnd == std::string::npos)
            {
                return;
            }
            if (target.sourceStart == std::string::npos || target.sourceEnd == std::string::npos)
            {
                target.sourceStart = candidate.sourceStart;
                target.sourceEnd = candidate.sourceEnd;
                return;
            }
            target.sourceStart = std::min(target.sourceStart, candidate.sourceStart);
            target.sourceEnd = std::max(target.sourceEnd, candidate.sourceEnd);
        }

        // 同一个 Run 可能包含转义或软换行。拆分样式时按原始字符边界定位，并复用映射。
        struct RunSourceMap
        {
            const std::string* markdown;
            const PreviewRun* current = nullptr;
            std::vector<std::size_t> boundaries;

            std::size_t at(const PreviewRun& run, std::size_t index)
            {
                if (!markdown || run.sourceStart >= run.sourceEnd || run.sourceEnd > markdown->size())
                    return std::string::npos;
                if (current != &run)
                {
                    current = &run;
                    boundaries = mapRenderedTextToSource(*markdown, run.sourceStart,
                        run.sourceEnd, run.text);
                }
                return boundaries[index];
            }

            PreviewRun slice(const PreviewRun& run, std::size_t from, std::size_t count)
            {
                PreviewRun piece = run;
                if (from || count != run.text.size())
                {
                    piece.text = run.text.substr(from, count);
                    piece.sourceStart = at(run, from);
                    piece.sourceEnd = at(run, from + count);
                }
                return piece;
            }
        };

        bool IsInlineSpace(wchar_t ch)
        {
            return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n'
                || ch == 0x00A0 || ch == 0x3000;
        }

        int HexDigit(wchar_t ch)
        {
            if (ch >= L'0' && ch <= L'9') return ch - L'0';
            if (ch >= L'a' && ch <= L'f') return ch - L'a' + 10;
            if (ch >= L'A' && ch <= L'F') return ch - L'A' + 10;
            return -1;
        }

        std::wstring AsciiLowerWide(std::wstring value)
        {
            for (wchar_t& ch : value)
            {
                if (ch >= L'A' && ch <= L'Z')
                {
                    ch = static_cast<wchar_t>(ch - L'A' + L'a');
                }
            }
            return value;
        }

        /** @brief 解析 CSS 颜色值（#RGB / #RRGGBB / 常见命名色），无效返回 0。 */
        uint32_t ParseCssColor(const std::wstring& raw)
        {
            std::size_t begin = 0;
            while (begin < raw.size() && IsInlineSpace(raw[begin])) ++begin;
            std::size_t end = raw.size();
            while (end > begin && IsInlineSpace(raw[end - 1])) --end;
            const std::wstring value = AsciiLowerWide(raw.substr(begin, end - begin));
            if (value.empty())
            {
                return 0;
            }
            if (value[0] == L'#')
            {
                if (value.size() == 4)
                {
                    const int r = HexDigit(value[1]);
                    const int g = HexDigit(value[2]);
                    const int b = HexDigit(value[3]);
                    if (r < 0 || g < 0 || b < 0) return 0;
                    return (static_cast<uint32_t>(r * 17) << 16)
                        | (static_cast<uint32_t>(g * 17) << 8)
                        | static_cast<uint32_t>(b * 17);
                }
                if (value.size() == 7)
                {
                    uint32_t rgb = 0;
                    for (std::size_t i = 1; i < 7; ++i)
                    {
                        const int digit = HexDigit(value[i]);
                        if (digit < 0) return 0;
                        rgb = (rgb << 4) | static_cast<uint32_t>(digit);
                    }
                    return rgb;
                }
                return 0;
            }
            static const std::pair<const wchar_t*, uint32_t> kNamed[] = {
                { L"black", 0x000000 }, { L"white", 0xFFFFFF }, { L"red", 0xFF0000 },
                { L"green", 0x008000 }, { L"blue", 0x0000FF }, { L"yellow", 0xFFFF00 },
                { L"orange", 0xFFA500 }, { L"purple", 0x800080 }, { L"gray", 0x808080 },
                { L"grey", 0x808080 }, { L"pink", 0xFFC0CB }, { L"brown", 0xA52A2A },
                { L"cyan", 0x00FFFF }, { L"aqua", 0x00FFFF }, { L"magenta", 0xFF00FF },
                { L"teal", 0x008080 }, { L"navy", 0x000080 }, { L"olive", 0x808000 },
                { L"maroon", 0x800000 }, { L"lime", 0x00FF00 }, { L"silver", 0xC0C0C0 },
                { L"gold", 0xFFD700 }, { L"indigo", 0x4B0082 }, { L"violet", 0xEE82EE },
                { L"coral", 0xFF7F50 }, { L"tomato", 0xFF6347 }, { L"crimson", 0xDC143C },
                { L"salmon", 0xFA8072 }, { L"skyblue", 0x87CEEB },
            };
            for (const auto& entry : kNamed)
            {
                if (value == entry.first)
                {
                    return entry.second;
                }
            }
            return 0;
        }

        /** @brief 从 <span ...> 的属性文本里取 style="color:..." 的颜色值。 */
        uint32_t ParseSpanColor(const std::wstring& attrs)
        {
            std::size_t pos = 0;
            while (pos < attrs.size())
            {
                while (pos < attrs.size() && IsInlineSpace(attrs[pos])) ++pos;
                if (pos >= attrs.size()) break;
                const std::size_t nameBegin = pos;
                while (pos < attrs.size() && attrs[pos] != L'=' && !IsInlineSpace(attrs[pos])) ++pos;
                const std::wstring name = AsciiLowerWide(attrs.substr(nameBegin, pos - nameBegin));
                while (pos < attrs.size() && IsInlineSpace(attrs[pos])) ++pos;
                if (pos >= attrs.size() || attrs[pos] != L'=')
                {
                    if (pos == nameBegin) ++pos;   // 无属性名时防死循环
                    continue;
                }
                ++pos;
                while (pos < attrs.size() && IsInlineSpace(attrs[pos])) ++pos;
                if (pos >= attrs.size()) break;
                std::wstring value;
                if (attrs[pos] == L'"' || attrs[pos] == L'\'')
                {
                    const wchar_t quote = attrs[pos++];
                    const std::size_t close = attrs.find(quote, pos);
                    if (close == std::wstring::npos) break;
                    value = attrs.substr(pos, close - pos);
                    pos = close + 1;
                }
                else
                {
                    const std::size_t begin = pos;
                    while (pos < attrs.size() && !IsInlineSpace(attrs[pos])) ++pos;
                    value = attrs.substr(begin, pos - begin);
                }
                if (name != L"style") continue;
                std::size_t declStart = 0;
                while (declStart < value.size())
                {
                    std::size_t declEnd = value.find(L';', declStart);
                    if (declEnd == std::wstring::npos) declEnd = value.size();
                    const std::wstring decl = value.substr(declStart, declEnd - declStart);
                    const std::size_t colon = decl.find(L':');
                    if (colon != std::wstring::npos)
                    {
                        std::wstring prop = decl.substr(0, colon);
                        std::size_t b = 0;
                        while (b < prop.size() && IsInlineSpace(prop[b])) ++b;
                        std::size_t e = prop.size();
                        while (e > b && IsInlineSpace(prop[e - 1])) --e;
                        prop = AsciiLowerWide(prop.substr(b, e - b));
                        if (prop == L"color")
                        {
                            const uint32_t rgb = ParseCssColor(decl.substr(colon + 1));
                            if (rgb != 0)
                            {
                                return rgb;
                            }
                        }
                    }
                    declStart = declEnd + 1;
                }
            }
            return 0;
        }

        /** @brief 解析 <span style="color:..."> / </span>：标签从文本中剥离并给范围内 run 写入 textColor。 */
        void ApplySpanColors(std::vector<PreviewRun>& runs, const std::string* markdown)
        {
            RunSourceMap sourceMap{ markdown };
            std::vector<PreviewRun> output;
            output.reserve(runs.size());
            std::vector<uint32_t> colors{ 0 };   // 栈顶为当前覆盖色，0 表示无
            auto emit = [&output, &colors, &sourceMap](const PreviewRun& source, std::size_t from,
                std::size_t count)
            {
                if (count == 0) return;
                PreviewRun candidate = sourceMap.slice(source, from, count);
                candidate.style.textColor = colors.back();
                if (!output.empty() && CanMergePreviewRun(output.back(), candidate))
                {
                    output.back().text += candidate.text;
                    MergePreviewRunSource(output.back(), candidate);
                }
                else
                {
                    output.push_back(std::move(candidate));
                }
            };

            for (const PreviewRun& run : runs)
            {
                if (!IsInlineTextRun(run))
                {
                    output.push_back(run);
                    continue;
                }
                const std::wstring& text = run.text;
                std::size_t start = 0;
                std::size_t i = 0;
                while (i < text.size())
                {
                    if (text[i] != L'<')
                    {
                        ++i;
                        continue;
                    }
                    if (i + 1 < text.size() && text[i + 1] == L'/')
                    {
                        std::size_t j = i + 2;
                        std::wstring name;
                        while (j < text.size() && ((text[j] >= L'a' && text[j] <= L'z')
                            || (text[j] >= L'A' && text[j] <= L'Z')))
                        {
                            name += text[j++];
                        }
                        while (j < text.size() && IsInlineSpace(text[j])) ++j;
                        if (AsciiLowerWide(name) == L"span" && j < text.size() && text[j] == L'>')
                        {
                            emit(run, start, i - start);
                            if (colors.size() > 1) colors.pop_back();
                            i = j + 1;
                            start = i;
                            continue;
                        }
                        ++i;
                        continue;
                    }
                    std::size_t j = i + 1;
                    std::wstring name;
                    while (j < text.size() && ((text[j] >= L'a' && text[j] <= L'z')
                        || (text[j] >= L'A' && text[j] <= L'Z')))
                    {
                        name += text[j++];
                    }
                    if (AsciiLowerWide(name) != L"span")
                    {
                        ++i;
                        continue;
                    }
                    if (j < text.size() && text[j] == '>')
                    {
                        emit(run, start, i - start);
                        colors.push_back(0);
                        i = j + 1;
                        start = i;
                        continue;
                    }
                    if (j < text.size() && IsInlineSpace(text[j]))
                    {
                        const std::size_t close = text.find(L'>', j);
                        if (close != std::wstring::npos)
                        {
                            emit(run, start, i - start);
                            colors.push_back(ParseSpanColor(text.substr(j, close - j)));
                            i = close + 1;
                            start = i;
                            continue;
                        }
                    }
                    ++i;
                }
                emit(run, start, text.size() - start);
            }
            runs = std::move(output);
        }

        /** @brief 把 ==文字== 转为 highlight 标记（可嵌套其他行内样式）；未闭合的 == 还原为普通文本。 */
        void ApplyHighlightMarks(std::vector<PreviewRun>& runs, const std::string* markdown)
        {
            RunSourceMap sourceMap{ markdown };
            auto nextCharFrom = [&runs](std::size_t runIndex, std::size_t index) -> wchar_t
            {
                for (std::size_t r = runIndex; r < runs.size(); ++r)
                {
                    const std::wstring& t = runs[r].text;
                    const std::size_t pos = (r == runIndex) ? index : 0;
                    if (pos < t.size()) return t[pos];
                }
                return 0;
            };
            auto prevCharBefore = [&runs](std::size_t runIndex, std::size_t index) -> wchar_t
            {
                for (std::size_t r = runIndex + 1; r-- > 0;)
                {
                    const std::wstring& t = runs[r].text;
                    const std::size_t pos = (r == runIndex) ? index : t.size();
                    if (pos > 0 && pos <= t.size()) return t[pos - 1];
                }
                return 0;
            };

            std::vector<PreviewRun> output;
            output.reserve(runs.size());
            bool open = false;
            std::size_t openOutIndex = 0;
            PreviewRun openRun;
            std::size_t openSourceStart = std::string::npos;
            auto emit = [&output, &sourceMap](const PreviewRun& source, std::size_t from,
                std::size_t count, bool highlight)
            {
                if (count == 0) return;
                PreviewRun candidate = sourceMap.slice(source, from, count);
                candidate.style.highlight = highlight;
                if (!output.empty() && CanMergePreviewRun(output.back(), candidate))
                {
                    output.back().text += candidate.text;
                    MergePreviewRunSource(output.back(), candidate);
                }
                else
                {
                    output.push_back(std::move(candidate));
                }
            };

            for (std::size_t ri = 0; ri < runs.size(); ++ri)
            {
                const PreviewRun& run = runs[ri];
                if (!IsInlineTextRun(run))
                {
                    output.push_back(run);
                    continue;
                }
                const std::wstring& text = run.text;
                std::size_t segmentStart = 0;
                std::size_t i = 0;
                while (i < text.size())
                {
                    if (text[i] != L'=' || i + 1 >= text.size() || text[i + 1] != L'=')
                    {
                        ++i;
                        continue;
                    }
                    const wchar_t prevCh = (i > 0) ? text[i - 1] : prevCharBefore(ri, i);
                    const wchar_t nextCh = (i + 2 < text.size()) ? text[i + 2] : nextCharFrom(ri, i + 2);
                    if (prevCh == L'=' || nextCh == L'=')
                    {
                        ++i;   // 三个及以上连续的 = 不是定界符
                        continue;
                    }
                    if (!open)
                    {
                        if (nextCh == 0 || IsInlineSpace(nextCh))
                        {
                            i += 2;   // 后面无内容或空白：按普通文本
                            continue;
                        }
                        emit(run, segmentStart, i - segmentStart, false);
                        openOutIndex = output.size();
                        openRun = run;
                        openSourceStart = sourceMap.at(run, i);
                        open = true;
                        i += 2;
                        segmentStart = i;
                        continue;
                    }
                    if (prevCh == 0 || IsInlineSpace(prevCh))
                    {
                        i += 2;   // 高亮内部前面是空白的 == 不闭合
                        continue;
                    }
                    emit(run, segmentStart, i - segmentStart, true);
                    open = false;
                    i += 2;
                    segmentStart = i;
                }
                emit(run, segmentStart, text.size() - segmentStart, open);
            }

            if (open)
            {
                // 未闭合：恢复字面 "==" 并清除该段 highlight
                std::vector<PreviewRun> fixed;
                fixed.reserve(output.size() + 1);
                auto pushMerged = [&fixed](PreviewRun candidate)
                {
                    if (!fixed.empty() && CanMergePreviewRun(fixed.back(), candidate))
                    {
                        fixed.back().text += candidate.text;
                        MergePreviewRunSource(fixed.back(), candidate);
                    }
                    else
                    {
                        fixed.push_back(std::move(candidate));
                    }
                };
                for (std::size_t k = 0; k < openOutIndex && k < output.size(); ++k)
                {
                    pushMerged(std::move(output[k]));
                }
                PreviewRun literalRun = openRun;
                literalRun.text = L"==";
                literalRun.style.highlight = false;
                literalRun.mathSource.clear();
                if (openSourceStart != std::string::npos)
                {
                    literalRun.sourceStart = openSourceStart;
                    literalRun.sourceEnd = openSourceStart + 2;
                }
                else
                {
                    literalRun.sourceStart = std::string::npos;
                    literalRun.sourceEnd = std::string::npos;
                }
                pushMerged(std::move(literalRun));
                for (std::size_t k = openOutIndex; k < output.size(); ++k)
                {
                    PreviewRun restored = std::move(output[k]);
                    restored.style.highlight = false;
                    pushMerged(std::move(restored));
                }
                output = std::move(fixed);
            }
            runs = std::move(output);
        }

        void ApplyInlineExtensions(std::vector<PreviewRun>& runs, const std::string* markdown)
        {
            ApplySpanColors(runs, markdown);
            ApplyHighlightMarks(runs, markdown);
        }

        /**
         * @brief 解析 <details>/<summary>/</details>：剥离标签，summary 行转为折叠块标题行。
         * @details md4c 启用 NOHTML 后这些标签会作为普通文本输出，导致预览里出现裸标签；
         *          这里把纯标签行转为空行丢弃，summary 行标记为 DETAILS_SUMMARY 并加折叠前缀。
         * @return 是否生成了 DETAILS_SUMMARY 行。
         */
        bool ApplyDetailsTags(PreviewLine& line, bool collapsed)
        {
            bool hasCandidate = false;
            for (const PreviewRun& run : line.runs)
            {
                if (IsInlineTextRun(run) && run.text.find(L'<') != std::wstring::npos)
                {
                    hasCandidate = true;
                    break;
                }
            }
            if (!hasCandidate)
            {
                return false;
            }
            bool hasDetailsTag = false;
            bool hasSummaryTag = false;
            std::vector<PreviewRun> output;
            output.reserve(line.runs.size());
            for (PreviewRun& run : line.runs)
            {
                if (!IsInlineTextRun(run))
                {
                    output.push_back(std::move(run));
                    continue;
                }
                const std::wstring& text = run.text;
                std::wstring remaining;
                remaining.reserve(text.size());
                std::size_t i = 0;
                bool strippedTag = false;
                while (i < text.size())
                {
                    if (text[i] != L'<')
                    {
                        remaining += text[i++];
                        continue;
                    }
                    std::size_t j = i + 1;
                    const bool closing = j < text.size() && text[j] == L'/';
                    if (closing)
                    {
                        ++j;
                    }
                    std::wstring name;
                    while (j < text.size() && ((text[j] >= L'a' && text[j] <= L'z')
                        || (text[j] >= L'A' && text[j] <= L'Z')))
                    {
                        name += text[j++];
                    }
                    const std::wstring lower = AsciiLowerWide(name);
                    if (lower != L"details" && lower != L"summary")
                    {
                        remaining += text[i++];
                        continue;
                    }
                    std::size_t close = j;
                    if (!closing && close < text.size() && text[close] != L'>'
                        && !IsInlineSpace(text[close]))
                    {
                        remaining += text[i++];
                        continue;
                    }
                    while (close < text.size() && text[close] != L'>')
                    {
                        ++close;
                    }
                    if (close >= text.size())
                    {
                        remaining += text[i++];
                        continue;
                    }
                    hasDetailsTag = hasDetailsTag || lower == L"details";
                    hasSummaryTag = hasSummaryTag || lower == L"summary";
                    strippedTag = true;
                    i = close + 1;
                    // 标签位于行首或空白之后时吞掉紧随的一个空白，避免残留行首空格。
                    if (i < text.size() && IsInlineSpace(text[i])
                        && ((output.empty() && remaining.empty())
                            || (!remaining.empty() && IsInlineSpace(remaining.back()))))
                    {
                        ++i;
                    }
                }
                if (!remaining.empty())
                {
                    run.text = std::move(remaining);
                    if (strippedTag)
                    {
                        // 剥离 HTML 标签后文本与源偏移不再一一对应，走整行回退编辑。
                        run.sourceStart = std::string::npos;
                        run.sourceEnd = std::string::npos;
                    }
                    output.push_back(std::move(run));
                }
            }
            if (!hasDetailsTag && !hasSummaryTag)
            {
                // 没有命中 details/summary 标签：原样写回（上面已把 run 移入 output）。
                line.runs = std::move(output);
                return false;
            }
            if (hasSummaryTag)
            {
                while (!output.empty() && IsInlineTextRun(output.front()))
                {
                    const std::size_t begin = output.front().text.find_first_not_of(L" \t");
                    if (begin == std::wstring::npos)
                    {
                        output.erase(output.begin());
                        continue;
                    }
                    output.front().text.erase(0, begin);
                    break;
                }
                if (output.empty())
                {
                    line.runs.clear();
                    line.style = PreviewLineStyle::BLANK;
                    return false;
                }
                PreviewRun marker;
                // 与 HTML <details> 一致：折叠时右向箭头 ▸，展开时下向箭头 ▾
                marker.text = collapsed ? L"\u25B8 " : L"\u25BE ";
                marker.style.marker = true;
                output.insert(output.begin(), std::move(marker));
                line.style = PreviewLineStyle::DETAILS_SUMMARY;
                line.runs = std::move(output);
                return true;
            }
            if (output.empty())
            {
                line.runs.clear();
                line.style = PreviewLineStyle::BLANK;
                return false;
            }
            line.runs = std::move(output);
            return false;
        }

