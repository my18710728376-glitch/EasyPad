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

        if (chart.kind == MermaidChartKind::Pie || chart.kind == MermaidChartKind::Gantt)
        {
            const bool pie = chart.kind == MermaidChartKind::Pie;
            layout.width = std::min(maxWidth, pie ? 340.0f : 760.0f);
            float y = chart.title.empty() ? 4.0f : 32.0f;
            if (pie) y += std::min(180.0f, layout.width - 8.0f) + 12.0f;
            double first = chart.nodes.front().start, last = first;
            for (const auto& entry : chart.nodes)
            {
                first = std::min(first, entry.start);
                last = std::max(last, entry.start + entry.value);
            }
            for (const auto& entry : chart.nodes)
            {
                if (pie) layout.nodes.push_back({0, y, layout.width, 26});
                else
                {
                    const double scale = (layout.width - 8) / std::max(1.0, last - first);
                    layout.nodes.push_back({4 + static_cast<float>((entry.start - first) * scale),
                        y + 24, static_cast<float>(entry.value * scale), 14});
                }
                y += pie ? 26 : 48;
            }
            layout.height = y + 4;
            return layout;
        }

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

        // 分层：先按 DFS 标记回边打破环路，再把回边反向用于分层 DAG，
        // 然后从源点按最长路径逐层展开。回边反向能让环路节点留在目标节点附近，
        // 避免只忽略回边导致环路起点（如「调整参数」「是否重试」）被甩到最底层。
        std::vector<std::vector<std::size_t>> outgoingEdges(static_cast<std::size_t>(nodeCount));
        for (std::size_t i = 0; i < chart.edges.size(); ++i)
        {
            const MermaidEdge& edge = chart.edges[i];
            if (edge.from < 0 || edge.from >= nodeCount || edge.to < 0 || edge.to >= nodeCount
                || edge.from == edge.to)
            {
                continue;
            }
            outgoingEdges[static_cast<std::size_t>(edge.from)].push_back(i);
        }
        std::vector<unsigned char> visitState(static_cast<std::size_t>(nodeCount), 0);
        std::vector<bool> feedbackEdge(chart.edges.size(), false);
        std::vector<bool> connected(static_cast<std::size_t>(nodeCount), false);
        std::vector<int> distToSink(static_cast<std::size_t>(nodeCount), 0);
        for (const MermaidEdge& edge : chart.edges)
        {
            if (edge.from < 0 || edge.from >= nodeCount || edge.to < 0 || edge.to >= nodeCount
                || edge.from == edge.to)
            {
                continue;
            }
            connected[static_cast<std::size_t>(edge.from)] = true;
            connected[static_cast<std::size_t>(edge.to)] = true;
        }
        const auto visit = [&](auto&& self, int node) -> void
        {
            visitState[static_cast<std::size_t>(node)] = 1;
            for (const std::size_t edgeIndex : outgoingEdges[static_cast<std::size_t>(node)])
            {
                const MermaidEdge& edge = chart.edges[edgeIndex];
                const int target = edge.to;
                if (visitState[static_cast<std::size_t>(target)] == 1)
                {
                    // 指向当前递归栈中的祖先：回边，在分层 DAG 中反向参与约束。
                    feedbackEdge[edgeIndex] = true;
                    continue;
                }
                if (visitState[static_cast<std::size_t>(target)] == 0)
                {
                    self(self, target);
                }
                if (!feedbackEdge[edgeIndex])
                {
                    distToSink[static_cast<std::size_t>(node)] = std::max(
                        distToSink[static_cast<std::size_t>(node)],
                        distToSink[static_cast<std::size_t>(target)] + 1);
                }
            }
            visitState[static_cast<std::size_t>(node)] = 2;
        };
        for (int node = 0; node < nodeCount; ++node)
        {
            if (visitState[static_cast<std::size_t>(node)] == 0)
            {
                visit(visit, node);
            }
        }

        std::vector<int> layers(static_cast<std::size_t>(nodeCount), 0);
        const bool hasFeedback = std::any_of(feedbackEdge.begin(), feedbackEdge.end(),
            [](bool value) { return value; });
        if (!hasFeedback)
        {
            int maxDist = 0;
            for (const int dist : distToSink)
            {
                maxDist = std::max(maxDist, dist);
            }
            for (int i = 0; i < nodeCount; ++i)
            {
                layers[static_cast<std::size_t>(i)] = connected[static_cast<std::size_t>(i)]
                    ? maxDist - distToSink[static_cast<std::size_t>(i)] : 0;
            }
        }
        else
        {
            std::vector<std::vector<int>> dagOut(static_cast<std::size_t>(nodeCount));
            std::vector<int> inDegree(static_cast<std::size_t>(nodeCount), 0);
            for (std::size_t i = 0; i < chart.edges.size(); ++i)
            {
                const MermaidEdge& edge = chart.edges[i];
                if (edge.from < 0 || edge.from >= nodeCount || edge.to < 0 || edge.to >= nodeCount
                    || edge.from == edge.to)
                {
                    continue;
                }
                int fromNode = edge.from;
                int toNode = edge.to;
                if (feedbackEdge[i])
                {
                    std::swap(fromNode, toNode);
                }
                dagOut[static_cast<std::size_t>(fromNode)].push_back(toNode);
                ++inDegree[static_cast<std::size_t>(toNode)];
            }
            std::vector<int> queue;
            queue.reserve(static_cast<std::size_t>(nodeCount));
            for (int node = 0; node < nodeCount; ++node)
            {
                if (inDegree[static_cast<std::size_t>(node)] == 0)
                {
                    queue.push_back(node);
                }
            }
            for (std::size_t head = 0; head < queue.size(); ++head)
            {
                const int node = queue[head];
                for (const int target : dagOut[static_cast<std::size_t>(node)])
                {
                    layers[static_cast<std::size_t>(target)] = std::max(
                        layers[static_cast<std::size_t>(target)],
                        layers[static_cast<std::size_t>(node)] + 1);
                    if (--inDegree[static_cast<std::size_t>(target)] == 0)
                    {
                        queue.push_back(target);
                    }
                }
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
        const bool reverseFlow = chart.direction == MermaidDirection::BT
            || chart.direction == MermaidDirection::RL;
        float totalWidth = 0.0f;
        float totalHeight = 0.0f;

        const auto assignPositions = [&]()
        {
            std::fill(placed.begin(), placed.end(), MermaidLayoutNode{});
            totalWidth = 0.0f;
            totalHeight = 0.0f;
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
        };
        assignPositions();

        // 层内排序：按相邻层连线重心收敛，再按交叉与中间节点遮挡代价做相邻交换
        const auto crossCenter = [&](int node) -> float
        {
            const MermaidLayoutNode& nodeGeom = placed[static_cast<std::size_t>(node)];
            return horizontal
                ? nodeGeom.y + nodeGeom.height * 0.5f
                : nodeGeom.x + nodeGeom.width * 0.5f;
        };
        for (int pass = 0; pass < 4; ++pass)
        {
            assignPositions();
            float minCross = 0.0f;
            float maxCross = 0.0f;
            for (int node = 0; node < nodeCount; ++node)
            {
                minCross = std::min(minCross, crossCenter(node));
                maxCross = std::max(maxCross, crossCenter(node));
            }
            const float span = std::max(1.0f, maxCross - minCross);
            const bool useUpstream = (pass % 2 == 0) != reverseFlow;
            for (std::vector<int>& row : layerNodes)
            {
                if (row.size() < 2)
                {
                    continue;
                }
                std::vector<std::pair<float, int>> scored;
                scored.reserve(row.size());
                float minScore = 0.0f;
                float maxScore = 0.0f;
                for (const int node : row)
                {
                    float sum = 0.0f;
                    float weight = 0.0f;
                    for (std::size_t edgeIndex = 0; edgeIndex < chart.edges.size(); ++edgeIndex)
                    {
                        const MermaidEdge& edge = chart.edges[edgeIndex];
                        if (feedbackEdge[edgeIndex]
                            || edge.from < 0 || edge.from >= nodeCount
                            || edge.to < 0 || edge.to >= nodeCount || edge.from == edge.to)
                        {
                            continue;
                        }
                        int neighbor = -1;
                        if (useUpstream)
                        {
                            neighbor = reverseFlow
                                ? (edge.from == node ? edge.to : -1)
                                : (edge.to == node ? edge.from : -1);
                        }
                        else
                        {
                            neighbor = reverseFlow
                                ? (edge.to == node ? edge.from : -1)
                                : (edge.from == node ? edge.to : -1);
                        }
                        if (neighbor < 0 || layers[static_cast<std::size_t>(neighbor)]
                            == layers[static_cast<std::size_t>(node)])
                        {
                            continue;
                        }
                        const float distance = static_cast<float>(
                            std::abs(layers[static_cast<std::size_t>(neighbor)]
                                - layers[static_cast<std::size_t>(node)]));
                        sum += (crossCenter(neighbor) - minCross) / span / distance;
                        weight += 1.0f / distance;
                    }
                    const float score = weight > 0.0f ? sum / weight
                        : (crossCenter(node) - minCross) / span;
                    minScore = std::min(minScore, score);
                    maxScore = std::max(maxScore, score);
                    scored.emplace_back(score, node);
                }
                if (maxScore - minScore < 0.001f)
                {
                    continue;
                }
                std::sort(scored.begin(), scored.end(),
                    [](const std::pair<float, int>& a, const std::pair<float, int>& b)
                    {
                        return a.first < b.first
                            || (a.first == b.first && a.second < b.second);
                    });
                for (std::size_t i = 0; i < row.size(); ++i)
                {
                    row[i] = scored[i].second;
                }
            }
        }

        // shortcut: 超过规模上限时跳过 O(E^2) 局部交换，保留重心排序结果。
        if (nodeCount <= 120 && chart.edges.size() <= 400)
        {
            const auto nodeCenter = [&](int node) -> std::pair<float, float>
            {
                const MermaidLayoutNode& nodeGeom = placed[static_cast<std::size_t>(node)];
                return { nodeGeom.x + nodeGeom.width * 0.5f,
                    nodeGeom.y + nodeGeom.height * 0.5f };
            };
            const auto orderCost = [&]() -> float
            {
                float cost = 0.0f;
                for (std::size_t i = 0; i < chart.edges.size(); ++i)
                {
                    const MermaidEdge& a = chart.edges[i];
                    if (feedbackEdge[i] || a.from < 0 || a.from >= nodeCount
                        || a.to < 0 || a.to >= nodeCount)
                    {
                        continue;
                    }
                    const auto [ax, ay] = nodeCenter(a.from);
                    const auto [bx, by] = nodeCenter(a.to);
                    for (std::size_t j = i + 1; j < chart.edges.size(); ++j)
                    {
                        const MermaidEdge& b = chart.edges[j];
                        if (feedbackEdge[j] || b.from < 0 || b.from >= nodeCount
                            || b.to < 0 || b.to >= nodeCount
                            || a.from == b.from || a.from == b.to || a.to == b.from
                            || a.to == b.to)
                        {
                            continue;
                        }
                        const auto [cx, cy] = nodeCenter(b.from);
                        const auto [dx, dy] = nodeCenter(b.to);
                        const auto orient = [](float px, float py, float qx, float qy,
                            float rx, float ry)
                        {
                            return (qx - px) * (ry - py) - (qy - py) * (rx - px);
                        };
                        const float o1 = orient(ax, ay, bx, by, cx, cy);
                        const float o2 = orient(ax, ay, bx, by, dx, dy);
                        const float o3 = orient(cx, cy, dx, dy, ax, ay);
                        const float o4 = orient(cx, cy, dx, dy, bx, by);
                        if (((o1 > 0.01f && o2 < -0.01f) || (o1 < -0.01f && o2 > 0.01f))
                            && ((o3 > 0.01f && o4 < -0.01f) || (o3 < -0.01f && o4 > 0.01f)))
                        {
                            cost += 10.0f;
                        }
                    }
                }
                for (const MermaidEdge& e : chart.edges)
                {
                    if (e.from < 0 || e.from >= nodeCount || e.to < 0 || e.to >= nodeCount)
                    {
                        continue;
                    }
                    const int fromLayer = layers[static_cast<std::size_t>(e.from)];
                    const int toLayer = layers[static_cast<std::size_t>(e.to)];
                    if (std::abs(fromLayer - toLayer) < 2)
                    {
                        continue;
                    }
                    const auto [x1, y1] = nodeCenter(e.from);
                    const auto [x2, y2] = nodeCenter(e.to);
                    const int low = std::min(fromLayer, toLayer);
                    const int high = std::max(fromLayer, toLayer);
                    for (int node = 0; node < nodeCount; ++node)
                    {
                        if (node == e.from || node == e.to)
                        {
                            continue;
                        }
                        const int nodeLayer = layers[static_cast<std::size_t>(node)];
                        if (nodeLayer <= low || nodeLayer >= high)
                        {
                            continue;
                        }
                        const MermaidLayoutNode& box = placed[static_cast<std::size_t>(node)];
                        for (int step = 1; step < 20; ++step)
                        {
                            const float t = step / 20.0f;
                            const float px = x1 + (x2 - x1) * t;
                            const float py = y1 + (y2 - y1) * t;
                            if (px > box.x + 4.0f && px < box.x + box.width - 4.0f
                                && py > box.y + 4.0f && py < box.y + box.height - 4.0f)
                            {
                                cost += 3.0f;
                                break;
                            }
                        }
                    }
                }
                return cost;
            };
            for (int pass = 0; pass < 8; ++pass)
            {
                assignPositions();
                float bestCost = orderCost();
                bool improved = false;
                for (std::vector<int>& row : layerNodes)
                {
                    for (std::size_t i = 0; i + 1 < row.size(); ++i)
                    {
                        std::swap(row[i], row[i + 1]);
                        assignPositions();
                        const float candidate = orderCost();
                        if (candidate + 0.001f < bestCost)
                        {
                            bestCost = candidate;
                            improved = true;
                        }
                        else
                        {
                            std::swap(row[i], row[i + 1]);
                            assignPositions();
                        }
                    }
                }
                if (!improved)
                {
                    break;
                }
            }
        }
        assignPositions();

        // 子图成员应被分组框完整包围，同层的外部节点不能落进分组框内部造成串框。
        // 在生成连线前先按成员包围盒做一次水平分离，把与分组框重叠的外部节点推到框外。
        {
            const float subTitleHeight = fontSize * 1.55f + 10.0f;
            const float subPadX = 18.0f;
            const float subPadBottom = 16.0f;
            const float subGap = 24.0f;
            for (const MermaidSubgraph& subgraph : chart.subgraphs)
            {
                if (subgraph.nodes.empty())
                {
                    continue;
                }
                std::vector<bool> isMember(static_cast<std::size_t>(nodeCount), false);
                bool hasAny = false;
                float minX = 0.0f;
                float minY = 0.0f;
                float maxX = 0.0f;
                float maxY = 0.0f;
                for (const int member : subgraph.nodes)
                {
                    if (member < 0 || member >= nodeCount)
                    {
                        continue;
                    }
                    isMember[static_cast<std::size_t>(member)] = true;
                    const MermaidLayoutNode& geom = placed[static_cast<std::size_t>(member)];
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
                const float boxLeft = minX - subPadX;
                const float boxRight = maxX + subPadX;
                const float boxTop = minY - subTitleHeight;
                const float boxBottom = maxY + subPadBottom;
                const float boxCenter = (boxLeft + boxRight) * 0.5f;
                for (int node = 0; node < nodeCount; ++node)
                {
                    if (isMember[static_cast<std::size_t>(node)])
                    {
                        continue;
                    }
                    MermaidLayoutNode& geom = placed[static_cast<std::size_t>(node)];
                    const bool verticalOverlap = geom.y < boxBottom && geom.y + geom.height > boxTop;
                    const bool horizontalOverlap = geom.x < boxRight && geom.x + geom.width > boxLeft;
                    if (!verticalOverlap || !horizontalOverlap)
                    {
                        continue;
                    }
                    const float centerX = geom.x + geom.width * 0.5f;
                    if (centerX < boxCenter)
                    {
                        geom.x = boxLeft - subGap - geom.width;
                    }
                    else
                    {
                        geom.x = boxRight + subGap;
                    }
                }
            }
            for (const MermaidLayoutNode& geom : placed)
            {
                totalWidth = std::max(totalWidth, geom.x + geom.width);
            }
        }

        layout.width = totalWidth;
        layout.height = totalHeight;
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

        std::vector<std::size_t> validEdges;
        std::vector<std::vector<std::size_t>> outgoing(static_cast<std::size_t>(nodeCount));
        std::vector<std::vector<std::size_t>> incoming(static_cast<std::size_t>(nodeCount));
        for (std::size_t i = 0; i < chart.edges.size(); ++i)
        {
            const MermaidEdge& edge = chart.edges[i];
            if (edge.from < 0 || edge.from >= nodeCount || edge.to < 0 || edge.to >= nodeCount)
            {
                continue;
            }
            validEdges.push_back(i);
            outgoing[static_cast<std::size_t>(edge.from)].push_back(i);
            incoming[static_cast<std::size_t>(edge.to)].push_back(i);
        }
        auto edgeCrossCenter = [&](std::size_t index, bool targetSide) -> float
        {
            const MermaidEdge& edge = chart.edges[index];
            return crossCenter(targetSide ? edge.to : edge.from);
        };
        std::vector<float> outOffsets(chart.edges.size(), 0.0f);
        std::vector<float> inOffsets(chart.edges.size(), 0.0f);
        const auto portOffset = [&](const MermaidLayoutNode& box, std::size_t rank,
            std::size_t count) -> float
        {
            if (count <= 1)
            {
                return 0.0f;
            }
            const float span = (horizontal ? box.height : box.width) * 0.72f;
            return ((rank + 0.5f) / static_cast<float>(count) - 0.5f) * span;
        };
        for (int node = 0; node < nodeCount; ++node)
        {
            std::vector<std::size_t>& outs = outgoing[static_cast<std::size_t>(node)];
            std::sort(outs.begin(), outs.end(), [&](std::size_t a, std::size_t b)
            {
                return edgeCrossCenter(a, true) < edgeCrossCenter(b, true);
            });
            for (std::size_t rank = 0; rank < outs.size(); ++rank)
            {
                outOffsets[outs[rank]] = portOffset(
                    placed[static_cast<std::size_t>(node)], rank, outs.size());
            }
            std::vector<std::size_t>& ins = incoming[static_cast<std::size_t>(node)];
            std::sort(ins.begin(), ins.end(), [&](std::size_t a, std::size_t b)
            {
                return edgeCrossCenter(a, false) < edgeCrossCenter(b, false);
            });
            for (std::size_t rank = 0; rank < ins.size(); ++rank)
            {
                inOffsets[ins[rank]] = portOffset(
                    placed[static_cast<std::size_t>(node)], rank, ins.size());
            }
        }

        for (const std::size_t edgeIndex : validEdges)
        {
            const MermaidEdge& edge = chart.edges[edgeIndex];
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
            result.control1X = cx1;
            result.control1Y = cy1;
            result.control2X = cx2;
            result.control2Y = cy2;
            if (std::abs(dx) > 0.01f || std::abs(dy) > 0.01f)
            {
                if (!horizontal)
                {
                    const float sign = dy >= 0.0f ? 1.0f : -1.0f;
                    const float outX = outOffsets[edgeIndex];
                    const float inX = inOffsets[edgeIndex];
                    const float outY = sign * source.height * 0.5f;
                    const float inY = -sign * target.height * 0.5f;
                    const float startT = boundaryScale(
                        chart.nodes[static_cast<std::size_t>(edge.from)].shape, source, outX, outY);
                    const float endT = boundaryScale(
                        chart.nodes[static_cast<std::size_t>(edge.to)].shape, target, inX, inY);
                    result.x1 = cx1 + outX * startT;
                    result.y1 = cy1 + outY * startT;
                    result.x2 = cx2 + inX * endT;
                    result.y2 = cy2 + inY * endT;
                    const float bend = std::max(24.0f,
                        std::abs(result.y2 - result.y1) * 0.5f) * sign;
                    result.control1X = result.x1;
                    result.control1Y = result.y1 + bend;
                    result.control2X = result.x2;
                    result.control2Y = result.y2 - bend;
                }
                else
                {
                    const float sign = dx >= 0.0f ? 1.0f : -1.0f;
                    const float outY = outOffsets[edgeIndex];
                    const float inY = inOffsets[edgeIndex];
                    const float outX = sign * source.width * 0.5f;
                    const float inX = -sign * target.width * 0.5f;
                    const float startT = boundaryScale(
                        chart.nodes[static_cast<std::size_t>(edge.from)].shape, source, outX, outY);
                    const float endT = boundaryScale(
                        chart.nodes[static_cast<std::size_t>(edge.to)].shape, target, inX, inY);
                    result.x1 = cx1 + outX * startT;
                    result.y1 = cy1 + outY * startT;
                    result.x2 = cx2 + inX * endT;
                    result.y2 = cy2 + inY * endT;
                    const float bend = std::max(24.0f,
                        std::abs(result.x2 - result.x1) * 0.5f) * sign;
                    result.control1X = result.x1 + bend;
                    result.control1Y = result.y1;
                    result.control2X = result.x2 - bend;
                    result.control2Y = result.y2;
                }
                result.labelX = (result.x1 + 3.0f * result.control1X
                    + 3.0f * result.control2X + result.x2) * 0.125f;
                result.labelY = (result.y1 + 3.0f * result.control1Y
                    + 3.0f * result.control2Y + result.y2) * 0.125f;
            }
            layout.edges.push_back(result);
        }

        const auto updateLabelAnchor = [](MermaidLayoutEdge& geom)
        {
            geom.labelX = (geom.x1 + 3.0f * geom.control1X
                + 3.0f * geom.control2X + geom.x2) * 0.125f;
            geom.labelY = (geom.y1 + 3.0f * geom.control1Y
                + 3.0f * geom.control2Y + geom.y2) * 0.125f;
        };
        // 回边与无法微调绕开的长边改走节点簇外侧的贝塞尔旁路：
        // 从节点侧边出线，沿外部通道绕行后从目标节点侧边进入。
        const auto sideRoute = [&](int fromNode, int toNode, MermaidLayoutEdge& out) -> bool
        {
            const MermaidLayoutNode& source = placed[static_cast<std::size_t>(fromNode)];
            const MermaidLayoutNode& target = placed[static_cast<std::size_t>(toNode)];
            const float cx1 = source.x + source.width * 0.5f;
            const float cy1 = source.y + source.height * 0.5f;
            const float cx2 = target.x + target.width * 0.5f;
            const float cy2 = target.y + target.height * 0.5f;
            const auto curveClear = [&](const MermaidLayoutEdge& geom) -> bool
            {
                constexpr int steps = 40;
                for (int step = 1; step < steps; ++step)
                {
                    const float t = static_cast<float>(step) / static_cast<float>(steps);
                    const float u = 1.0f - t;
                    const float px = u * u * u * geom.x1 + 3.0f * u * u * t * geom.control1X
                        + 3.0f * u * t * t * geom.control2X + t * t * t * geom.x2;
                    const float py = u * u * u * geom.y1 + 3.0f * u * u * t * geom.control1Y
                        + 3.0f * u * t * t * geom.control2Y + t * t * t * geom.y2;
                    for (int node = 0; node < nodeCount; ++node)
                    {
                        if (node == fromNode || node == toNode)
                        {
                            continue;
                        }
                        const MermaidLayoutNode& box = placed[static_cast<std::size_t>(node)];
                        // 留出 4px 间距，避免贴边擦过节点。
                        if (px > box.x - 4.0f && px < box.x + box.width + 4.0f
                            && py > box.y - 4.0f && py < box.y + box.height + 4.0f)
                        {
                            return false;
                        }
                    }
                }
                return true;
            };
            const auto routeLength = [](const MermaidLayoutEdge& geom) -> float
            {
                constexpr int steps = 24;
                float length = 0.0f;
                float prevX = geom.x1;
                float prevY = geom.y1;
                for (int step = 1; step <= steps; ++step)
                {
                    const float t = static_cast<float>(step) / static_cast<float>(steps);
                    const float u = 1.0f - t;
                    const float px = u * u * u * geom.x1 + 3.0f * u * u * t * geom.control1X
                        + 3.0f * u * t * t * geom.control2X + t * t * t * geom.x2;
                    const float py = u * u * u * geom.y1 + 3.0f * u * u * t * geom.control1Y
                        + 3.0f * u * t * t * geom.control2Y + t * t * t * geom.y2;
                    length += std::hypot(px - prevX, py - prevY);
                    prevX = px;
                    prevY = py;
                }
                return length;
            };
            std::vector<float> lanes;
            auto addLanes = [&](float boundary)
            {
                for (const float gap : {12.0f, 20.0f, 32.0f})
                {
                    lanes.push_back(boundary - gap);
                    lanes.push_back(boundary + gap);
                }
            };
            for (const MermaidLayoutNode& node : placed)
            {
                if (!horizontal)
                {
                    if (node.y + node.height < std::min(cy1, cy2) - 4.0f
                        || node.y > std::max(cy1, cy2) + 4.0f)
                    {
                        continue;
                    }
                    addLanes(node.x);
                    addLanes(node.x + node.width);
                }
                else
                {
                    if (node.x + node.width < std::min(cx1, cx2) - 4.0f
                        || node.x > std::max(cx1, cx2) + 4.0f)
                    {
                        continue;
                    }
                    addLanes(node.y);
                    addLanes(node.y + node.height);
                }
            }
            std::sort(lanes.begin(), lanes.end());
            lanes.erase(std::unique(lanes.begin(), lanes.end(), [](float a, float b)
            {
                return std::abs(a - b) < 0.01f;
            }), lanes.end());

            bool found = false;
            float bestLength = 0.0f;
            MermaidLayoutEdge best;
            const auto consider = [&](const MermaidLayoutEdge& candidate)
            {
                if (!curveClear(candidate))
                {
                    return;
                }
                const float length = routeLength(candidate);
                if (!found || length < bestLength)
                {
                    best = candidate;
                    bestLength = length;
                    found = true;
                }
            };
            if (!horizontal)
            {
                // 左侧旁路：左右端口分别从两节点左边缘出/入。
                const float leftX1 = source.x;
                const float leftX2 = target.x;
                const float leftLimit = std::min(leftX1, leftX2) - 4.0f;
                for (const float lane : lanes)
                {
                    if (lane > leftLimit)
                    {
                        continue;
                    }
                    MermaidLayoutEdge geom;
                    geom.x1 = leftX1;
                    geom.y1 = cy1;
                    geom.x2 = leftX2;
                    geom.y2 = cy2;
                    geom.control1X = lane;
                    geom.control1Y = cy1;
                    geom.control2X = lane;
                    geom.control2Y = cy2;
                    updateLabelAnchor(geom);
                    consider(geom);
                }
                // 右侧旁路。
                const float rightX1 = source.x + source.width;
                const float rightX2 = target.x + target.width;
                const float rightLimit = std::max(rightX1, rightX2) + 4.0f;
                for (const float lane : lanes)
                {
                    if (lane < rightLimit)
                    {
                        continue;
                    }
                    MermaidLayoutEdge geom;
                    geom.x1 = rightX1;
                    geom.y1 = cy1;
                    geom.x2 = rightX2;
                    geom.y2 = cy2;
                    geom.control1X = lane;
                    geom.control1Y = cy1;
                    geom.control2X = lane;
                    geom.control2Y = cy2;
                    updateLabelAnchor(geom);
                    consider(geom);
                }
            }
            else
            {
                // 上方旁路：上下端口分别从两节点上边缘出/入。
                const float topY1 = source.y;
                const float topY2 = target.y;
                const float topLimit = std::min(topY1, topY2) - 4.0f;
                for (const float lane : lanes)
                {
                    if (lane > topLimit)
                    {
                        continue;
                    }
                    MermaidLayoutEdge geom;
                    geom.x1 = cx1;
                    geom.y1 = topY1;
                    geom.x2 = cx2;
                    geom.y2 = topY2;
                    geom.control1X = cx1;
                    geom.control1Y = lane;
                    geom.control2X = cx2;
                    geom.control2Y = lane;
                    updateLabelAnchor(geom);
                    consider(geom);
                }
                // 下方旁路。
                const float bottomY1 = source.y + source.height;
                const float bottomY2 = target.y + target.height;
                const float bottomLimit = std::max(bottomY1, bottomY2) + 4.0f;
                for (const float lane : lanes)
                {
                    if (lane < bottomLimit)
                    {
                        continue;
                    }
                    MermaidLayoutEdge geom;
                    geom.x1 = cx1;
                    geom.y1 = bottomY1;
                    geom.x2 = cx2;
                    geom.y2 = bottomY2;
                    geom.control1X = cx1;
                    geom.control1Y = lane;
                    geom.control2X = cx2;
                    geom.control2Y = lane;
                    updateLabelAnchor(geom);
                    consider(geom);
                }
            }
            if (found)
            {
                out = best;
            }
            return found;
        };

        // 跨层长边若擦过中间节点，微调控制点绕开，避免连线被节点遮挡后看似粘连。
        const auto hitsObstacle = [&](const MermaidLayoutEdge& geom, int fromNode,
            int toNode) -> bool
        {
            const int low = std::min(layers[static_cast<std::size_t>(fromNode)],
                layers[static_cast<std::size_t>(toNode)]);
            const int high = std::max(layers[static_cast<std::size_t>(fromNode)],
                layers[static_cast<std::size_t>(toNode)]);
            for (int node = 0; node < nodeCount; ++node)
            {
                if (node == fromNode || node == toNode)
                {
                    continue;
                }
                const int nodeLayer = layers[static_cast<std::size_t>(node)];
                if (nodeLayer <= low || nodeLayer >= high)
                {
                    continue;
                }
                const MermaidLayoutNode& box = placed[static_cast<std::size_t>(node)];
                for (int step = 1; step < 20; ++step)
                {
                    const float t = step / 20.0f;
                    const float u = 1.0f - t;
                    const float px = u * u * u * geom.x1 + 3.0f * u * u * t * geom.control1X
                        + 3.0f * u * t * t * geom.control2X + t * t * t * geom.x2;
                    const float py = u * u * u * geom.y1 + 3.0f * u * u * t * geom.control1Y
                        + 3.0f * u * t * t * geom.control2Y + t * t * t * geom.y2;
                    if (px > box.x + 4.0f && px < box.x + box.width - 4.0f
                        && py > box.y + 4.0f && py < box.y + box.height - 4.0f)
                    {
                        return true;
                    }
                }
            }
            return false;
        };
        for (std::size_t k = 0; k < validEdges.size(); ++k)
        {
            const std::size_t edgeIndex = validEdges[k];
            const MermaidEdge& edge = chart.edges[edgeIndex];
            MermaidLayoutEdge& geom = layout.edges[k];
            // 回边从节点侧面绕行，避免向上穿越前驱节点。
            if (feedbackEdge[edgeIndex])
            {
                MermaidLayoutEdge routed;
                if (sideRoute(edge.from, edge.to, routed))
                {
                    geom = routed;
                    continue;
                }
            }
            if (!hitsObstacle(geom, edge.from, edge.to))
            {
                continue;
            }
            const MermaidLayoutEdge original = geom;
            bool avoided = false;
            for (const float delta : {16.0f, -16.0f, 32.0f, -32.0f, 48.0f, -48.0f,
                    72.0f, -72.0f})
            {
                geom = original;
                if (!horizontal)
                {
                    geom.control1X += delta;
                    geom.control2X += delta;
                    if (geom.control1X < 0.0f || geom.control2X < 0.0f
                        || geom.control1X > totalWidth || geom.control2X > totalWidth)
                    {
                        continue;
                    }
                }
                else
                {
                    geom.control1Y += delta;
                    geom.control2Y += delta;
                    if (geom.control1Y < 0.0f || geom.control2Y < 0.0f
                        || geom.control1Y > totalHeight || geom.control2Y > totalHeight)
                    {
                        continue;
                    }
                }
                if (!hitsObstacle(geom, edge.from, edge.to))
                {
                    updateLabelAnchor(geom);
                    avoided = true;
                    break;
                }
            }
            if (!avoided)
            {
                MermaidLayoutEdge routed;
                if (sideRoute(edge.from, edge.to, routed))
                {
                    geom = routed;
                }
                else
                {
                    geom = original;
                }
            }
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

        // 全局归一化：节点、子图框、连线控制点与标签都纳入边界，侧旁路可能产生负坐标。
        float contentMinX = 0.0f;
        float contentMinY = 0.0f;
        float contentMaxX = totalWidth;
        float contentMaxY = totalHeight;
        const auto includeX = [&](float value)
        {
            contentMinX = std::min(contentMinX, value);
            contentMaxX = std::max(contentMaxX, value);
        };
        const auto includeY = [&](float value)
        {
            contentMinY = std::min(contentMinY, value);
            contentMaxY = std::max(contentMaxY, value);
        };
        for (const MermaidLayoutNode& node : placed)
        {
            includeX(node.x);
            includeX(node.x + node.width);
            includeY(node.y);
            includeY(node.y + node.height);
        }
        for (const MermaidLayoutSubgraph& subLayout : subLayouts)
        {
            includeX(subLayout.x);
            includeX(subLayout.x + subLayout.width);
            includeY(subLayout.y);
            includeY(subLayout.y + subLayout.height);
        }
        for (const MermaidLayoutEdge& edge : layout.edges)
        {
            includeX(edge.x1);
            includeX(edge.x2);
            includeX(edge.control1X);
            includeX(edge.control2X);
            includeX(edge.labelX - 18.0f);
            includeX(edge.labelX + 18.0f);
            includeY(edge.y1);
            includeY(edge.y2);
            includeY(edge.control1Y);
            includeY(edge.control2Y);
            includeY(edge.labelY - 18.0f);
            includeY(edge.labelY + 18.0f);
        }
        const float shiftX = contentMinX < 0.0f ? -contentMinX : 0.0f;
        const float shiftY = contentMinY < 0.0f ? -contentMinY : 0.0f;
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
                // 贝塞尔控制点必须与端点同步平移，否则连线会相对节点扭曲偏移。
                edge.control1X += shiftX;
                edge.control1Y += shiftY;
                edge.control2X += shiftX;
                edge.control2Y += shiftY;
                edge.labelX += shiftX;
                edge.labelY += shiftY;
            }
            for (MermaidLayoutSubgraph& subLayout : subLayouts)
            {
                subLayout.x += shiftX;
                subLayout.y += shiftY;
            }
        }
        totalWidth = contentMaxX + shiftX + 6.0f;
        totalHeight = contentMaxY + shiftY + 6.0f;
        layout.width = totalWidth;
        layout.height = totalHeight;
        // 节点布局在子图归一化平移完成后回写，确保节点与连线、分组框处于同一坐标系。
        layout.nodes = placed;
        layout.subgraphs = std::move(subLayouts);
        return layout;
    }
}
