#include "MermaidSequence.h"

#include <algorithm>
#include <unordered_map>

#include "TextUtils.h"

namespace easypad
{
    namespace
    {
        std::string trimCopy(const std::string& value)
        {
            const std::size_t first = value.find_first_not_of(" \t\r\n");
            if (first == std::string::npos)
            {
                return {};
            }
            const std::size_t last = value.find_last_not_of(" \t\r\n");
            return value.substr(first, last - first + 1);
        }

        std::string lowerCopy(std::string value)
        {
            for (char& ch : value)
            {
                if (ch >= 'A' && ch <= 'Z')
                {
                    ch = static_cast<char>(ch - 'A' + 'a');
                }
            }
            return value;
        }

        std::vector<std::string> splitLines(const std::string& source)
        {
            std::vector<std::string> lines;
            std::string current;
            for (const char ch : source)
            {
                if (ch == '\n')
                {
                    lines.push_back(current);
                    current.clear();
                }
                else if (ch != '\r')
                {
                    current.push_back(ch);
                }
            }
            if (!current.empty())
            {
                lines.push_back(current);
            }
            return lines;
        }

        bool IsArrowChar(char ch)
        {
            return ch == '-' || ch == '>' || ch == '<' || ch == 'x' || ch == ')';
        }

        class SequenceParser
        {
        public:
            explicit SequenceParser(MermaidSequence& sequence) : sequence_(sequence) {}

            bool parse(const std::string& source)
            {
                bool headerSeen = false;
                for (const std::string& rawLine : splitLines(source))
                {
                    const std::string line = trimCopy(rawLine);
                    if (line.empty() || line.rfind("%%", 0) == 0)
                    {
                        continue;
                    }
                    const std::string lower = lowerCopy(line);
                    if (lower.rfind("sequencediagram", 0) == 0)
                    {
                        headerSeen = true;
                        continue;
                    }
                    if (lower.rfind("participant ", 0) == 0
                        || lower.rfind("actor ", 0) == 0)
                    {
                        const std::size_t space = line.find(' ');
                        parseParticipant(trimCopy(line.substr(space + 1)));
                        continue;
                    }
                    if (lower.rfind("note ", 0) == 0 || lower.rfind("autonumber", 0) == 0
                        || lower == "end" || lower.rfind("loop ", 0) == 0
                        || lower.rfind("alt ", 0) == 0 || lower == "else"
                        || lower.rfind("opt ", 0) == 0 || lower.rfind("par ", 0) == 0
                        || lower == "and" || lower.rfind("critical ", 0) == 0
                        || lower.rfind("break ", 0) == 0 || lower.rfind("rect ", 0) == 0
                        || lower.rfind("box ", 0) == 0)
                    {
                        continue;
                    }
                    parseMessage(line);
                }
                return headerSeen && !sequence_.participants.empty();
            }

        private:
            int participantIndex(const std::string& id)
            {
                const auto found = index_.find(id);
                if (found != index_.end())
                {
                    return found->second;
                }
                MermaidParticipant participant;
                participant.id = id;
                participant.label = text::utf8ToWide(id);
                const int index = static_cast<int>(sequence_.participants.size());
                sequence_.participants.push_back(std::move(participant));
                index_[id] = index;
                return index;
            }

            void parseParticipant(const std::string& body)
            {
                std::string id = body;
                std::string label = body;
                const std::string lower = lowerCopy(body);
                const std::size_t as = lower.find(" as ");
                if (as != std::string::npos)
                {
                    id = trimCopy(body.substr(0, as));
                    label = trimCopy(body.substr(as + 4));
                }
                id = trimCopy(id);
                if (id.empty())
                {
                    return;
                }
                const int index = participantIndex(id);
                if (label != id && !label.empty())
                {
                    sequence_.participants[static_cast<std::size_t>(index)].label =
                        text::utf8ToWide(label);
                }
            }

            void parseMessage(const std::string& line)
            {
                std::string left = line;
                std::string label;
                const std::size_t colon = line.find(':');
                if (colon != std::string::npos)
                {
                    left = line.substr(0, colon);
                    label = trimCopy(line.substr(colon + 1));
                    if (label.size() >= 2 && label.front() == '"' && label.back() == '"')
                    {
                        label = label.substr(1, label.size() - 2);
                    }
                }
                // 查找箭头字符区段
                std::size_t arrowStart = std::string::npos;
                std::size_t arrowEnd = std::string::npos;
                for (std::size_t i = 0; i < left.size();)
                {
                    if (IsArrowChar(left[i]) && left[i] != 'x' && left[i] != ')')
                    {
                        const std::size_t start = i;
                        while (i < left.size() && IsArrowChar(left[i]))
                        {
                            ++i;
                        }
                        if (left[i - 1] == '>')
                        {
                            arrowStart = start;
                            arrowEnd = i;
                            break;
                        }
                    }
                    else
                    {
                        ++i;
                    }
                }
                if (arrowStart == std::string::npos || arrowEnd == std::string::npos)
                {
                    return;
                }
                std::string from = trimCopy(left.substr(0, arrowStart));
                std::string to = trimCopy(left.substr(arrowEnd));
                // 去除激活后缀 + / -
                while (!to.empty() && (to.back() == '+' || to.back() == '-'))
                {
                    to.pop_back();
                }
                to = trimCopy(to);
                while (!to.empty() && (to.front() == '+' || to.front() == '-'))
                {
                    to.erase(0, 1);
                }
                to = trimCopy(to);
                while (!from.empty() && (from.back() == '+' || from.back() == '-'))
                {
                    from.pop_back();
                }
                from = trimCopy(from);
                if (from.empty() || to.empty())
                {
                    return;
                }
                const std::string arrow = left.substr(arrowStart, arrowEnd - arrowStart);
                MermaidMessage message;
                message.from = participantIndex(from);
                message.to = participantIndex(to);
                message.label = text::utf8ToWide(label);
                message.style = arrow.find("--") != std::string::npos
                    ? MermaidMessageStyle::DASHED : MermaidMessageStyle::SOLID;
                message.arrow = arrow.find('>') != std::string::npos;
                sequence_.messages.push_back(std::move(message));
            }

            MermaidSequence& sequence_;
            std::unordered_map<std::string, int> index_;
        };
    }

    bool parseMermaidSequence(const std::string& source, MermaidSequence& out)
    {
        out = MermaidSequence{};
        SequenceParser parser(out);
        return parser.parse(source);
    }

    MermaidSequenceLayout layoutMermaidSequence(const MermaidSequence& sequence, float maxWidth,
        float fontSize)
    {
        MermaidSequenceLayout layout;
        const int count = static_cast<int>(sequence.participants.size());
        if (count <= 0)
        {
            return layout;
        }
        maxWidth = std::max(120.0f, maxWidth);
        fontSize = std::max(8.0f, fontSize);
        layout.fontSize = fontSize;
        layout.boxHeight = std::max(34.0f, fontSize * 2.5f);

        std::vector<float> naturalWidths(static_cast<std::size_t>(count), 0.0f);
        for (int i = 0; i < count; ++i)
        {
            float textWidth = 0.0f;
            for (const wchar_t ch : sequence.participants[static_cast<std::size_t>(i)].label)
            {
                const bool wide = ch >= 0x2E80 && ch <= 0xA4CF;
                textWidth += wide ? fontSize : fontSize * 0.58f;
            }
            naturalWidths[static_cast<std::size_t>(i)] = std::clamp(
                textWidth + fontSize * 2.2f, fontSize * 4.5f, 220.0f);
        }
        float gap = fontSize * 2.25f;
        float total = gap * static_cast<float>(std::max(0, count - 1));
        for (const float width : naturalWidths)
        {
            total += width;
        }
        float scale = 1.0f;
        if (total < maxWidth && total > 0.0f)
        {
            // 短时序图默认铺开占用可用宽度，避免缩在预览区中央。
            const float grow = std::min(1.8f, maxWidth / total);
            for (float& width : naturalWidths)
            {
                width *= grow;
            }
            gap *= grow;
            total *= grow;
        }
        else if (total > maxWidth)
        {
            // 先压缩间距，再按比例缩放列宽
            gap = fontSize * 0.9f;
            float widthSum = 0.0f;
            for (const float width : naturalWidths)
            {
                widthSum += width;
            }
            const float availableForBoxes = maxWidth - gap * static_cast<float>(std::max(0, count - 1));
            if (availableForBoxes < widthSum && widthSum > 0.0f)
            {
                scale = std::max(0.35f, availableForBoxes / widthSum);
            }
            total = widthSum * scale + gap * static_cast<float>(std::max(0, count - 1));
        }
        if (total > maxWidth)
        {
            total = maxWidth;
        }

        layout.centerX.resize(static_cast<std::size_t>(count), 0.0f);
        layout.boxWidth.resize(static_cast<std::size_t>(count), 0.0f);
        float x = 0.0f;
        for (int i = 0; i < count; ++i)
        {
            const float width = std::max(fontSize * 2.25f,
                naturalWidths[static_cast<std::size_t>(i)] * scale);
            layout.boxWidth[static_cast<std::size_t>(i)] = width;
            layout.centerX[static_cast<std::size_t>(i)] = x + width * 0.5f;
            x += width + gap;
        }
        layout.width = std::min(maxWidth, std::max(total, x - gap));

        const float firstMessageY = layout.boxHeight + fontSize * 2.25f;
        const float rowHeight = fontSize * 3.0f;
        layout.messageY.resize(sequence.messages.size(), 0.0f);
        for (std::size_t i = 0; i < sequence.messages.size(); ++i)
        {
            layout.messageY[i] = firstMessageY + rowHeight * static_cast<float>(i);
        }
        const float lastMessageY = sequence.messages.empty()
            ? layout.boxHeight + fontSize * 2.0f
            : layout.messageY.back() + fontSize * 2.0f;
        layout.bottomBoxY = lastMessageY;
        layout.height = layout.bottomBoxY + layout.boxHeight;
        return layout;
    }
}
