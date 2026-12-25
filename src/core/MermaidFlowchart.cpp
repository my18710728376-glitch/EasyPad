#include "MermaidFlowchart.h"

#include <algorithm>
#include <cmath>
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

        bool startsWithWord(const std::string& text, const char* word)
        {
            const std::size_t length = std::char_traits<char>::length(word);
            if (text.size() < length)
            {
                return false;
            }
            for (std::size_t i = 0; i < length; ++i)
            {
                char a = text[i];
                char b = word[i];
                if (a >= 'A' && a <= 'Z')
                {
                    a = static_cast<char>(a - 'A' + 'a');
                }
                if (a != b)
                {
                    return false;
                }
            }
            return text.size() == length || text[length] == ' ' || text[length] == '\t'
                || text[length] == ';';
        }

        std::wstring cleanLabel(const std::string& raw)
        {
            std::string value = trimCopy(raw);
            if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            {
                value = value.substr(1, value.size() - 2);
            }
            // <br/> / <br> 转为换行
            std::string normalized;
            normalized.reserve(value.size());
            for (std::size_t i = 0; i < value.size();)
            {
                if (value.compare(i, 5, "<br/>") == 0)
                {
                    normalized.push_back(' ');
                    i += 5;
                }
                else if (value.compare(i, 4, "<br>") == 0)
                {
                    normalized.push_back(' ');
                    i += 4;
                }
                else
                {
                    normalized.push_back(value[i]);
                    ++i;
                }
            }
            return text::utf8ToWide(normalized);
        }

        std::vector<std::string> splitStatements(const std::string& source)
        {
            std::vector<std::string> statements;
            std::string current;
            int bracketDepth = 0;
            bool quote = false;
            for (const char ch : source)
            {
                if (ch == '"')
                {
                    quote = !quote;
                }
                if (!quote)
                {
                    if (ch == '[' || ch == '(' || ch == '{')
                    {
                        ++bracketDepth;
                    }
                    else if ((ch == ']' || ch == ')' || ch == '}') && bracketDepth > 0)
                    {
                        --bracketDepth;
                    }
                }
                if (!quote && bracketDepth == 0 && (ch == '\n' || ch == '\r' || ch == ';'))
                {
                    if (!current.empty())
                    {
                        statements.push_back(current);
                        current.clear();
                    }
                    continue;
                }
                current.push_back(ch);
            }
            if (!current.empty())
            {
                statements.push_back(current);
            }
            return statements;
        }

        class FlowchartParser
        {
        public:
            explicit FlowchartParser(MermaidFlowchart& chart) : chart_(chart) {}

            bool parse(const std::string& source)
            {
                bool headerSeen = false;
                for (const std::string& rawStatement : splitStatements(source))
                {
                    const std::string statement = trimCopy(rawStatement);
                    if (statement.empty() || statement.rfind("%%", 0) == 0)
                    {
                        continue;
                    }
                    if (startsWithWord(statement, "flowchart") || startsWithWord(statement, "graph"))
                    {
                        parseHeader(statement);
                        headerSeen = true;
                        continue;
                    }
                    const std::string lower = lowerCopy(statement);
                    if (startsWithWord(statement, "subgraph"))
                    {
                        parseSubgraph(statement);
                        continue;
                    }
                    if (lower == "end")
                    {
                        if (!subgraphStack_.empty())
                        {
                            subgraphStack_.pop_back();
                        }
                        continue;
                    }
                    if (lower.rfind("direction ", 0) == 0
                        || lower.rfind("style ", 0) == 0 || lower.rfind("classdef ", 0) == 0
                        || lower.rfind("class ", 0) == 0 || lower.rfind("linkstyle", 0) == 0
                        || lower.rfind("click ", 0) == 0)
                    {
                        continue;
                    }
                    parseChain(statement);
                }
                return headerSeen && !chart_.nodes.empty();
            }

        private:
            void parseHeader(const std::string& statement)
            {
                std::size_t pos = 0;
                while (pos < statement.size()
                    && (statement[pos] == ' ' || statement[pos] == '\t'))
                {
                    ++pos;
                }
                // 跳过 flowchart / graph 关键字
                while (pos < statement.size()
                    && ((statement[pos] >= 'a' && statement[pos] <= 'z')
                        || (statement[pos] >= 'A' && statement[pos] <= 'Z')))
                {
                    ++pos;
                }
                while (pos < statement.size()
                    && (statement[pos] == ' ' || statement[pos] == '\t'))
                {
                    ++pos;
                }
                std::string direction;
                while (pos < statement.size()
                    && ((statement[pos] >= 'a' && statement[pos] <= 'z')
                        || (statement[pos] >= 'A' && statement[pos] <= 'Z')))
                {
                    direction.push_back(statement[pos]);
                    ++pos;
                }
                direction = lowerCopy(direction);
                if (direction == "lr")
                {
                    chart_.direction = MermaidDirection::LR;
                }
                else if (direction == "rl")
                {
                    chart_.direction = MermaidDirection::RL;
                }
                else if (direction == "bt")
                {
                    chart_.direction = MermaidDirection::BT;
                }
                else
                {
                    chart_.direction = MermaidDirection::TD;
                }
            }

            void registerInSubgraphs(int nodeIndexValue)
            {
                for (const int sgIndex : subgraphStack_)
                {
                    if (sgIndex < 0 || sgIndex >= static_cast<int>(chart_.subgraphs.size()))
                    {
                        continue;
                    }
                    std::vector<int>& members = chart_.subgraphs[static_cast<std::size_t>(sgIndex)].nodes;
                    if (std::find(members.begin(), members.end(), nodeIndexValue) == members.end())
                    {
                        members.push_back(nodeIndexValue);
                    }
                }
            }

            void parseSubgraph(const std::string& statement)
            {
                if (statement.size() < 8)
                {
                    return;
                }
                const std::string rest = trimCopy(statement.substr(8));
                MermaidSubgraph subgraph;
                subgraph.parent = subgraphStack_.empty() ? -1 : subgraphStack_.back();
                const std::size_t open = rest.find('[');
                if (open != std::string::npos)
                {
                    const std::size_t close = rest.rfind(']');
                    if (close != std::string::npos && close > open)
                    {
                        subgraph.id = trimCopy(rest.substr(0, open));
                        subgraph.title = cleanLabel(rest.substr(open + 1, close - open - 1));
                    }
                    else
                    {
                        subgraph.id = trimCopy(rest.substr(0, open));
                    }
                }
                else
                {
                    std::string value = rest;
                    if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
                    {
                        subgraph.title = cleanLabel(value);
                        value = trimCopy(value.substr(1, value.size() - 2));
                    }
                    else if (!value.empty())
                    {
                        subgraph.title = text::utf8ToWide(value);
                    }
                    subgraph.id = value;
                }
                if (subgraph.id.empty())
                {
                    subgraph.id = "subgraph-" + std::to_string(chart_.subgraphs.size());
                }
                if (subgraph.title.empty())
                {
                    subgraph.title = text::utf8ToWide(subgraph.id);
                }
                const int index = static_cast<int>(chart_.subgraphs.size());
                chart_.subgraphs.push_back(std::move(subgraph));
                subgraphStack_.push_back(index);
            }

            int addNode(const std::string& id, const std::wstring& label, bool hasLabel,
                MermaidNodeShape shape)
            {
                const auto found = nodeIndex_.find(id);
                if (found != nodeIndex_.end())
                {
                    const int existing = found->second;
                    MermaidNode& node = chart_.nodes[static_cast<std::size_t>(existing)];
                    if (hasLabel && !label.empty())
                    {
                        node.label = label;
                        node.shape = shape;
                    }
                    registerInSubgraphs(existing);
                    return existing;
                }
                MermaidNode node;
                node.id = id;
                node.label = hasLabel && !label.empty() ? label : text::utf8ToWide(id);
                node.shape = shape;
                const int index = static_cast<int>(chart_.nodes.size());
                chart_.nodes.push_back(std::move(node));
                nodeIndex_[id] = index;
                registerInSubgraphs(index);
                return index;
            }

            bool parseNode(const std::string& statement, std::size_t& pos, int& nodeIndex)
            {
                skipSpace(statement, pos);
                if (pos >= statement.size())
                {
                    return false;
                }
                const std::size_t idStart = pos;
                while (pos < statement.size())
                {
                    const char ch = statement[pos];
                    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                        || (ch >= '0' && ch <= '9') || ch == '_')
                    {
                        ++pos;
                    }
                    else
                    {
                        break;
                    }
                }
                if (pos == idStart)
                {
                    return false;
                }
                const std::string id = statement.substr(idStart, pos - idStart);
                skipSpace(statement, pos);

                bool hasLabel = false;
                MermaidNodeShape shape = MermaidNodeShape::RECT;
                std::string labelRaw;
                const char closingChar = pos < statement.size() ? statement[pos] : '\0';
                if (startsWithAt(statement, pos, "(("))
                {
                    if (readDelimited(statement, pos, "((", "))", labelRaw))
                    {
                        shape = MermaidNodeShape::CIRCLE;
                        hasLabel = true;
                    }
                }
                else if (startsWithAt(statement, pos, "(["))
                {
                    if (readDelimited(statement, pos, "([", "])", labelRaw))
                    {
                        shape = MermaidNodeShape::STADIUM;
                        hasLabel = true;
                    }
                }
                else if (startsWithAt(statement, pos, "[/") || startsWithAt(statement, pos, "[\\"))
                {
                    const std::string close = startsWithAt(statement, pos, "[/") ? "/]" : "\\]";
                    const std::string open = statement.substr(pos, 2);
                    if (readDelimited(statement, pos, open, close, labelRaw))
                    {
                        shape = MermaidNodeShape::RECT;
                        hasLabel = true;
                    }
                }
                else if (closingChar == '[')
                {
                    if (readDelimited(statement, pos, "[", "]", labelRaw))
                    {
                        shape = MermaidNodeShape::RECT;
                        hasLabel = true;
                    }
                }
                else if (closingChar == '(')
                {
                    if (readDelimited(statement, pos, "(", ")", labelRaw))
                    {
                        shape = MermaidNodeShape::ROUND;
                        hasLabel = true;
                    }
                }
                else if (closingChar == '{')
                {
                    if (readDelimited(statement, pos, "{", "}", labelRaw))
                    {
                        shape = MermaidNodeShape::DIAMOND;
                        hasLabel = true;
                    }
                }
                else if (closingChar == '>')
                {
                    if (readDelimited(statement, pos, ">", "]", labelRaw))
                    {
                        shape = MermaidNodeShape::RECT;
                        hasLabel = true;
                    }
                }
                skipSpace(statement, pos);
                nodeIndex = addNode(id, hasLabel ? cleanLabel(labelRaw) : std::wstring{}, hasLabel, shape);
                return true;
            }

            bool parseEdge(const std::string& statement, std::size_t& pos, std::wstring& label,
                MermaidEdgeStyle& style, bool& directed)
            {
                skipSpace(statement, pos);
                if (pos >= statement.size())
                {
                    return false;
                }
                label.clear();
                style = MermaidEdgeStyle::SOLID;
                directed = true;
                if (startsWithAt(statement, pos, "<-->"))
                {
                    pos += 4;
                    directed = true;
                }
                else if (startsWithAt(statement, pos, "-->"))
                {
                    pos += 3;
                }
                else if (startsWithAt(statement, pos, "---"))
                {
                    pos += 3;
                    directed = false;
                }
                else if (startsWithAt(statement, pos, "-.->"))
                {
                    pos += 4;
                    style = MermaidEdgeStyle::DASHED;
                }
                else if (startsWithAt(statement, pos, "-.-"))
                {
                    pos += 3;
                    style = MermaidEdgeStyle::DASHED;
                    directed = false;
                }
                else if (startsWithAt(statement, pos, "==>"))
                {
                    pos += 3;
                    style = MermaidEdgeStyle::THICK;
                }
                else if (startsWithAt(statement, pos, "==="))
                {
                    pos += 3;
                    style = MermaidEdgeStyle::THICK;
                    directed = false;
                }
                else if (startsWithAt(statement, pos, "--"))
                {
                    if (!readInlineEdgeLabel(statement, pos, 2, "--", label, directed))
                    {
                        return false;
                    }
                }
                else if (startsWithAt(statement, pos, "-."))
                {
                    if (!readInlineEdgeLabel(statement, pos, 2, ".", label, directed))
                    {
                        return false;
                    }
                    style = MermaidEdgeStyle::DASHED;
                }
                else if (startsWithAt(statement, pos, "=="))
                {
                    if (!readInlineEdgeLabel(statement, pos, 2, "=", label, directed))
                    {
                        return false;
                    }
                    style = MermaidEdgeStyle::THICK;
                }
                else
                {
                    return false;
                }

                skipSpace(statement, pos);
                if (pos < statement.size() && statement[pos] == '|')
                {
                    ++pos;
                    const std::size_t end = statement.find('|', pos);
                    if (end == std::string::npos)
                    {
                        return false;
                    }
                    label = cleanLabel(statement.substr(pos, end - pos));
                    pos = end + 1;
                    skipSpace(statement, pos);
                }
                return true;
            }

            /** @brief 解析 `-- label -->` / `-. label .->` / `== label ==>` 形式。 */
            bool readInlineEdgeLabel(const std::string& statement, std::size_t& pos,
                std::size_t prefixLength, const std::string& marker, std::wstring& label,
                bool& directed)
            {
                const std::size_t labelStart = pos + prefixLength;
                std::size_t search = labelStart;
                while (search < statement.size())
                {
                    const std::size_t found = statement.find(marker, search);
                    if (found == std::string::npos)
                    {
                        return false;
                    }
                    const std::size_t after = found + marker.size();
                    if (after < statement.size()
                        && (statement[after] == '>' || statement[after] == marker[0]
                            || statement[after] == '-'))
                    {
                        std::size_t consume = after + 1;
                        bool isDirected = statement[after] == '>';
                        if (!isDirected && statement[after] == '-'
                            && after + 1 < statement.size() && statement[after + 1] == '>')
                        {
                            isDirected = true;
                            consume = after + 2;
                        }
                        label = cleanLabel(statement.substr(labelStart, found - labelStart));
                        pos = consume;
                        directed = isDirected;
                        return true;
                    }
                    search = found + marker.size();
                }
                return false;
            }

            void parseChain(const std::string& statement)
            {
                std::size_t pos = 0;
                int previous = -1;
                if (!parseNode(statement, pos, previous))
                {
                    return;
                }
                for (int guard = 0; guard < 128; ++guard)
                {
                    const std::size_t beforeEdge = pos;
                    std::wstring label;
                    MermaidEdgeStyle style = MermaidEdgeStyle::SOLID;
                    bool directed = true;
                    if (!parseEdge(statement, pos, label, style, directed))
                    {
                        pos = beforeEdge;
                        break;
                    }
                    int next = -1;
                    if (!parseNode(statement, pos, next))
                    {
                        break;
                    }
                    MermaidEdge edge;
                    edge.from = previous;
                    edge.to = next;
                    edge.label = std::move(label);
                    edge.style = style;
                    edge.directed = directed;
                    chart_.edges.push_back(std::move(edge));
                    previous = next;
                }
            }

            static void skipSpace(const std::string& statement, std::size_t& pos)
            {
                while (pos < statement.size()
                    && (statement[pos] == ' ' || statement[pos] == '\t'))
                {
                    ++pos;
                }
            }

            static bool startsWithAt(const std::string& statement, std::size_t pos,
                const std::string& token)
            {
                return statement.compare(pos, token.size(), token) == 0;
            }

            static bool readDelimited(const std::string& statement, std::size_t& pos,
                const std::string& open, const std::string& close, std::string& content)
            {
                if (!startsWithAt(statement, pos, open))
                {
                    return false;
                }
                const std::size_t start = pos + open.size();
                const std::size_t end = statement.find(close, start);
                if (end == std::string::npos)
                {
                    return false;
                }
                content = statement.substr(start, end - start);
                pos = end + close.size();
                return true;
            }

            MermaidFlowchart& chart_;
            std::unordered_map<std::string, int> nodeIndex_;
            std::vector<int> subgraphStack_;
        };

        float ApproximateTextWidth(const std::wstring& text, float fontSize)
        {
            float maxWidth = 0.0f;
            float current = 0.0f;
            for (const wchar_t ch : text)
            {
                if (ch == L'\n')
                {
                    maxWidth = std::max(maxWidth, current);
                    current = 0.0f;
                    continue;
                }
                const bool wide = ch >= 0x2E80 && ch <= 0xA4CF;
                current += wide ? fontSize : fontSize * 0.58f;
            }
            return std::max(maxWidth, current);
        }

        int LineCountOf(const std::wstring& text)
        {
            int lines = 1;
            for (const wchar_t ch : text)
            {
                if (ch == L'\n')
                {
                    ++lines;
                }
            }
            return lines;
        }
    }

    bool parseMermaidFlowchart(const std::string& source, MermaidFlowchart& out)
    {
        out = MermaidFlowchart{};
        FlowchartParser parser(out);
        return parser.parse(source);
    }

    MermaidLayout layoutMermaidFlowchart(const MermaidFlowchart& chart, float maxWidth,
        float fontSize)
    {
        MermaidLayout layout;
        const int nodeCount = static_cast<int>(chart.nodes.size());
        if (nodeCount == 0)
        {
            return layout;
        }
        maxWidth = std::max(80.0f, maxWidth);
        fontSize = std::max(8.0f, fontSize);

        // 节点尺寸估算
        std::vector<float> nodeWidths(static_cast<std::size_t>(nodeCount), 0.0f);
        std::vector<float> nodeHeights(static_cast<std::size_t>(nodeCount), 0.0f);
        for (int i = 0; i < nodeCount; ++i)
        {
            const MermaidNode& node = chart.nodes[static_cast<std::size_t>(i)];
            const float textWidth = std::min(ApproximateTextWidth(node.label, fontSize),
                std::max(60.0f, maxWidth - 40.0f));
            const int lines = std::max(1, LineCountOf(node.label));
            const float labelHeight = static_cast<float>(lines) * fontSize * 1.45f;
            float width = std::clamp(textWidth + 36.0f, 64.0f, std::max(68.0f, maxWidth - 12.0f));
            float height = std::max(42.0f, labelHeight + 24.0f);
            if (node.shape == MermaidNodeShape::DIAMOND)
            {
                width = std::min(std::max(width + 30.0f, 88.0f), std::max(92.0f, maxWidth - 12.0f));
                height = std::max(60.0f, height + 18.0f);
            }
            else if (node.shape == MermaidNodeShape::CIRCLE)
            {
                const float side = std::max(56.0f, std::max(width, height) - 8.0f);
                width = side;
                height = side;
            }
            nodeWidths[static_cast<std::size_t>(i)] = width;
            nodeHeights[static_cast<std::size_t>(i)] = height;
        }

        // 分层：最长路径（迭代次数限制避免环导致死循环）
        std::vector<int> layers(static_cast<std::size_t>(nodeCount), 0);
        for (int pass = 0; pass < nodeCount; ++pass)
        {
            bool changed = false;
            for (const MermaidEdge& edge : chart.edges)
            {
                if (edge.from < 0 || edge.from >= nodeCount || edge.to < 0 || edge.to >= nodeCount
                    || edge.from == edge.to)
                {
                    continue;
                }
                const int candidate = layers[static_cast<std::size_t>(edge.from)] + 1;
                if (candidate < nodeCount
                    && layers[static_cast<std::size_t>(edge.to)] < candidate)
                {
                    layers[static_cast<std::size_t>(edge.to)] = candidate;
                    changed = true;
                }
            }
            if (!changed)
            {
                break;
            }
        }
        int maxLayer = 0;
        for (const int layer : layers)
        {
            maxLayer = std::max(maxLayer, layer);
        }
        std::vector<std::vector<int>> layerNodes(static_cast<std::size_t>(maxLayer) + 1);
        for (int i = 0; i < nodeCount; ++i)
        {
            layerNodes[static_cast<std::size_t>(layers[static_cast<std::size_t>(i)])].push_back(i);
        }

        std::vector<MermaidLayoutNode> placed(static_cast<std::size_t>(nodeCount));
        constexpr float kNodeGapX = 56.0f;
        constexpr float kNodeGapY = 34.0f;
        constexpr float kLayerGap = 58.0f;
        const bool horizontal = chart.direction == MermaidDirection::LR
            || chart.direction == MermaidDirection::RL;
        float totalWidth = 0.0f;
        float totalHeight = 0.0f;

        if (!horizontal)
        {
            // TD / BT：每层一行（超宽时层内换行），各行水平居中
            struct SubRow
            {
                std::vector<int> nodes;
                float width = 0.0f;
                float height = 0.0f;
            };
            std::vector<std::vector<SubRow>> layerRows(layerNodes.size());
            for (std::size_t layer = 0; layer < layerNodes.size(); ++layer)
            {
                if (layerNodes[layer].empty())
                {
                    continue;
                }
                SubRow current;
                float x = 0.0f;
                for (const int index : layerNodes[layer])
                {
                    const float w = nodeWidths[static_cast<std::size_t>(index)];
                    const float h = nodeHeights[static_cast<std::size_t>(index)];
                    if (!current.nodes.empty() && x + w > maxWidth)
                    {
                        current.width = x - kNodeGapX;
                        layerRows[layer].push_back(std::move(current));
                        current = SubRow{};
                        x = 0.0f;
                    }
                    current.nodes.push_back(index);
                    current.height = std::max(current.height, h);
                    x += w + kNodeGapX;
                }
                if (!current.nodes.empty())
                {
                    current.width = std::max(0.0f, x - kNodeGapX);
                    layerRows[layer].push_back(std::move(current));
                }
                for (const SubRow& row : layerRows[layer])
                {
                    totalWidth = std::max(totalWidth, row.width);
                }
            }
            float cursorY = 0.0f;
            for (std::size_t layer = 0; layer < layerRows.size(); ++layer)
            {
                for (const SubRow& row : layerRows[layer])
                {
                    float x = std::max(0.0f, (totalWidth - row.width) * 0.5f);
                    for (const int index : row.nodes)
                    {
                        const float w = nodeWidths[static_cast<std::size_t>(index)];
                        MermaidLayoutNode& node = placed[static_cast<std::size_t>(index)];
                        node.x = x;
                        node.y = cursorY;
                        node.width = w;
                        node.height = nodeHeights[static_cast<std::size_t>(index)];
                        x += w + kNodeGapX;
                    }
                    cursorY += row.height + kNodeGapY;
                }
                if (!layerRows[layer].empty())
                {
                    cursorY += kLayerGap - kNodeGapY;
                }
            }
            totalHeight = std::max(0.0f, cursorY - kLayerGap);
        }
        else
        {
            // LR / RL：每层一列（超宽时按列分带换行），列内节点垂直居中
            struct Column
            {
                std::vector<int> nodes;
                float width = 0.0f;
                float height = 0.0f;
            };
            struct Band
            {
                std::vector<Column> columns;
                float width = 0.0f;
                float height = 0.0f;
            };
            std::vector<Band> bands;
            Band currentBand;
            float cursorX = 0.0f;
            for (std::size_t layer = 0; layer < layerNodes.size(); ++layer)
            {
                if (layerNodes[layer].empty())
                {
                    continue;
                }
                Column column;
                for (const int index : layerNodes[layer])
                {
                    column.nodes.push_back(index);
                    column.width = std::max(column.width, nodeWidths[static_cast<std::size_t>(index)]);
                    column.height += nodeHeights[static_cast<std::size_t>(index)] + kNodeGapY;
                }
                column.height = std::max(0.0f, column.height - kNodeGapY);
                if (!currentBand.columns.empty() && cursorX + column.width > maxWidth)
                {
                    currentBand.width = std::max(0.0f, cursorX - kNodeGapX);
                    bands.push_back(std::move(currentBand));
                    currentBand = Band{};
                    cursorX = 0.0f;
                }
                currentBand.columns.push_back(std::move(column));
                currentBand.height = std::max(currentBand.height, currentBand.columns.back().height);
                cursorX += currentBand.columns.back().width + kNodeGapX;
            }
            if (!currentBand.columns.empty())
            {
                currentBand.width = std::max(0.0f, cursorX - kNodeGapX);
                bands.push_back(std::move(currentBand));
            }
            float bandTop = 0.0f;
            for (const Band& band : bands)
            {
                totalWidth = std::max(totalWidth, band.width);
                float columnX = 0.0f;
                for (const Column& column : band.columns)
                {
                    float y = bandTop + (band.height - column.height) * 0.5f;
                    for (const int index : column.nodes)
                    {
                        const float w = nodeWidths[static_cast<std::size_t>(index)];
                        const float h = nodeHeights[static_cast<std::size_t>(index)];
                        MermaidLayoutNode& node = placed[static_cast<std::size_t>(index)];
                        node.x = columnX + (column.width - w) * 0.5f;
                        node.y = y;
                        node.width = w;
                        node.height = h;
                        y += h + kNodeGapY;
                    }
                    columnX += column.width + kNodeGapX;
                }
                bandTop += band.height + kLayerGap;
            }
            totalHeight = std::max(0.0f, bandTop - kLayerGap);
        }

        // 方向翻转：BT 纵向镜像，RL 横向镜像
        if (chart.direction == MermaidDirection::BT)
        {
            for (MermaidLayoutNode& node : placed)
            {
                node.y = totalHeight - node.y - node.height;
            }
        }
        else if (chart.direction == MermaidDirection::RL)
        {
            for (MermaidLayoutNode& node : placed)
            {
                node.x = totalWidth - node.x - node.width;
            }
        }

        layout.width = totalWidth;
        layout.height = totalHeight;
        layout.nodes = placed;
        layout.edges.reserve(chart.edges.size());
        const auto boundaryScale = [](MermaidNodeShape shape, const MermaidLayoutNode& geom,
            float dx, float dy) -> float
        {
            const float halfWidth = std::max(0.01f, geom.width * 0.5f);
            const float halfHeight = std::max(0.01f, geom.height * 0.5f);
            if (shape == MermaidNodeShape::DIAMOND)
            {
                const float denominator = std::abs(dx) / halfWidth + std::abs(dy) / halfHeight;
                return denominator > 0.0001f ? std::min(1.0f, 1.0f / denominator) : 1.0f;
            }
            if (shape == MermaidNodeShape::CIRCLE)
            {
                const float nx = dx / halfWidth;
                const float ny = dy / halfHeight;
                const float length = std::hypot(nx, ny);
                return length > 0.0001f ? std::min(1.0f, 1.0f / length) : 1.0f;
            }
            const float tx = std::abs(dx) > 0.01f ? halfWidth / std::abs(dx) : 1.0e9f;
            const float ty = std::abs(dy) > 0.01f ? halfHeight / std::abs(dy) : 1.0e9f;
            return std::min(std::min(tx, ty), 1.0f);
        };
        for (const MermaidEdge& edge : chart.edges)
        {
            if (edge.from < 0 || edge.from >= nodeCount || edge.to < 0 || edge.to >= nodeCount)
            {
                continue;
            }
            const MermaidLayoutNode& source = placed[static_cast<std::size_t>(edge.from)];
            const MermaidLayoutNode& target = placed[static_cast<std::size_t>(edge.to)];
            const float cx1 = source.x + source.width * 0.5f;
            const float cy1 = source.y + source.height * 0.5f;
            const float cx2 = target.x + target.width * 0.5f;
            const float cy2 = target.y + target.height * 0.5f;
            const float dx = cx2 - cx1;
            const float dy = cy2 - cy1;
            MermaidLayoutEdge result;
            result.x1 = cx1;
            result.y1 = cy1;
            result.x2 = cx2;
            result.y2 = cy2;
            if (std::abs(dx) > 0.01f || std::abs(dy) > 0.01f)
            {
                const float startT = boundaryScale(
                    chart.nodes[static_cast<std::size_t>(edge.from)].shape, source, dx, dy);
                result.x1 = cx1 + dx * startT;
                result.y1 = cy1 + dy * startT;

                const float endT = boundaryScale(
                    chart.nodes[static_cast<std::size_t>(edge.to)].shape, target, dx, dy);
                result.x2 = cx2 - dx * endT;
                result.y2 = cy2 - dy * endT;
                result.labelX = (result.x1 + result.x2) * 0.5f;
                result.labelY = (result.y1 + result.y2) * 0.5f;
            }
            layout.edges.push_back(result);
        }

        // 子图分组框：按成员节点包围盒生成，顶部预留标题区域，并归一化到非负坐标。
        std::vector<MermaidLayoutSubgraph> subLayouts;
        const float subPadX = 18.0f;
        const float subPadBottom = 16.0f;
        const float subTitleHeight = fontSize * 1.55f + 10.0f;
        for (std::size_t s = 0; s < chart.subgraphs.size(); ++s)
        {
            const MermaidSubgraph& subgraph = chart.subgraphs[s];
            if (subgraph.nodes.empty())
            {
                continue;
            }
            bool hasAny = false;
            float minX = 0.0f;
            float minY = 0.0f;
            float maxX = 0.0f;
            float maxY = 0.0f;
            for (const int nodeIndexValue : subgraph.nodes)
            {
                if (nodeIndexValue < 0 || nodeIndexValue >= nodeCount)
                {
                    continue;
                }
                const MermaidLayoutNode& geom = placed[static_cast<std::size_t>(nodeIndexValue)];
                if (!hasAny)
                {
                    minX = geom.x;
                    minY = geom.y;
                    maxX = geom.x + geom.width;
                    maxY = geom.y + geom.height;
                    hasAny = true;
                }
                else
                {
                    minX = std::min(minX, geom.x);
                    minY = std::min(minY, geom.y);
                    maxX = std::max(maxX, geom.x + geom.width);
                    maxY = std::max(maxY, geom.y + geom.height);
                }
            }
            if (!hasAny)
            {
                continue;
            }
            MermaidLayoutSubgraph subLayout;
            subLayout.index = static_cast<int>(s);
            subLayout.title = subgraph.title;
            subLayout.x = minX - subPadX;
            subLayout.y = minY - subTitleHeight;
            subLayout.width = (maxX - minX) + subPadX * 2.0f;
            subLayout.height = (maxY - minY) + subTitleHeight + subPadBottom;
            subLayouts.push_back(std::move(subLayout));
        }

        if (!subLayouts.empty())
        {
            float minX = 0.0f;
            float minY = 0.0f;
            for (const MermaidLayoutNode& node : placed)
            {
                minX = std::min(minX, node.x);
                minY = std::min(minY, node.y);
            }
            for (const MermaidLayoutSubgraph& subLayout : subLayouts)
            {
                minX = std::min(minX, subLayout.x);
                minY = std::min(minY, subLayout.y);
            }
            const float shiftX = minX < 0.0f ? -minX : 0.0f;
            const float shiftY = minY < 0.0f ? -minY : 0.0f;
            if (shiftX > 0.0f || shiftY > 0.0f)
            {
                for (MermaidLayoutNode& node : placed)
                {
                    node.x += shiftX;
                    node.y += shiftY;
                }
                for (MermaidLayoutEdge& edge : layout.edges)
                {
                    edge.x1 += shiftX;
                    edge.y1 += shiftY;
                    edge.x2 += shiftX;
                    edge.y2 += shiftY;
                    edge.labelX += shiftX;
                    edge.labelY += shiftY;
                }
                for (MermaidLayoutSubgraph& subLayout : subLayouts)
                {
                    subLayout.x += shiftX;
                    subLayout.y += shiftY;
                }
                totalWidth += shiftX;
                totalHeight += shiftY;
            }
            for (const MermaidLayoutSubgraph& subLayout : subLayouts)
            {
                totalWidth = std::max(totalWidth, subLayout.x + subLayout.width);
                totalHeight = std::max(totalHeight, subLayout.y + subLayout.height);
            }
            totalWidth += 6.0f;
            totalHeight += 6.0f;
        }
        layout.width = totalWidth;
        layout.height = totalHeight;
        layout.subgraphs = std::move(subLayouts);
        return layout;
    }
}
