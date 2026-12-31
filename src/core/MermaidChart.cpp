#include "MermaidFlowchart.h"
#include "TextUtils.h"

#include <charconv>
#include <chrono>
#include <cmath>
#include <sstream>
#include <unordered_map>

namespace easypad
{
    namespace
    {
        std::string trim(const std::string& s)
        {
            const auto begin = s.find_first_not_of(" \t\r");
            return begin == s.npos ? "" : s.substr(begin, s.find_last_not_of(" \t\r") - begin + 1);
        }

        template<typename T>
        bool number(const std::string& s, T& value)
        {
            const auto end = s.data() + s.size();
            const auto result = std::from_chars(s.data(), end, value);
            return result.ec == std::errc{} && result.ptr == end;
        }

        bool parseTask(const std::string& line, std::unordered_map<std::string, int>& ends,
            MermaidNode& task)
        {
            const auto colon = line.find(':');
            if (colon == line.npos || colon == 0) return false;
            std::istringstream stream(line.substr(colon + 1));
            std::vector<std::string> fields;
            for (std::string part; std::getline(stream, part, ',');)
            {
                part = trim(part);
                if (part != "done" && part != "active" && part != "crit")
                    fields.push_back(part);
            }
            if (fields.size() < 2 || fields.size() > 3 || !fields.back().ends_with('d'))
                return false;
            int days = 0, start = 0;
            fields.back().pop_back();
            if (!number(fields.back(), days) || days <= 0 || days > 365000) return false;
            const auto& date = fields[fields.size() - 2];
            if (date.starts_with("after "))
            {
                const auto it = ends.find(trim(date.substr(6)));
                if (it == ends.end()) return false;
                start = it->second;
            }
            else
            {
                using namespace std::chrono;
                int y = 0;
                unsigned m = 0, d = 0;
                if (date.size() != 10 || date[4] != '-' || date[7] != '-'
                    || !number(date.substr(0, 4), y) || !number(date.substr(5, 2), m)
                    || !number(date.substr(8), d)) return false;
                const year_month_day dayValue{year{y}, month{m}, day{d}};
                if (!dayValue.ok()) return false;
                start = static_cast<int>(sys_days(dayValue).time_since_epoch().count());
            }
            task.label = text::utf8ToWide(trim(line.substr(0, colon)));
            task.start = start;
            task.value = days;
            if (fields.size() == 3)
            {
                task.id = fields.front();
                if (start > 10000000) return false;
                ends[task.id] = start + days;
            }
            return true;
        }
    }

    bool parseMermaidChart(const std::string& source, MermaidFlowchart& out)
    {
        using Kind = MermaidChartKind;
        out = {};
        std::istringstream input(source);
        std::unordered_map<std::string, int> indices;
        std::vector<std::pair<size_t, int>> parents;
        int block = -1;
        double total = 0;
        std::wstring section;
        auto node = [&](const std::string& id)
        {
            auto [it, added] = indices.emplace(id, static_cast<int>(out.nodes.size()));
            if (added) out.nodes.push_back({id, text::utf8ToWide(id)});
            return it->second;
        };

        for (std::string raw; std::getline(input, raw);)
        {
            const auto line = trim(raw);
            if (line.empty() || line.starts_with("%%")) continue;
            if (out.kind == Kind::Flow)
            {
                if (line == "classDiagram") out.kind = Kind::Class;
                else if (line == "erDiagram") out.kind = Kind::Entity;
                else if (line == "stateDiagram-v2" || line == "stateDiagram") out.kind = Kind::State;
                else if (line == "mindmap")
                {
                    out.kind = Kind::Mindmap;
                    out.direction = MermaidDirection::LR;
                }
                else if (line == "gantt") out.kind = Kind::Gantt;
                else if (line == "pie" || line.starts_with("pie "))
                {
                    out.kind = Kind::Pie;
                    const auto title = line.find("title ");
                    if (title != line.npos) out.title = text::utf8ToWide(line.substr(title + 6));
                }
                else return parseMermaidFlowchart(source, out);
                continue;
            }
            if (out.kind == Kind::Mindmap)
            {
                const auto indent = raw.find_first_not_of(" \t");
                while (!parents.empty() && parents.back().first >= indent) parents.pop_back();
                const int index = static_cast<int>(out.nodes.size());
                std::string label = line;
                const auto open = line.find_first_of("([{");
                if (open != line.npos && line.find_last_of(")]}") == line.size() - 1)
                {
                    label = line.substr(open + 1, line.size() - open - 2);
                    if (label.starts_with('(') && label.ends_with(')'))
                        label = label.substr(1, label.size() - 2);
                }
                out.nodes.push_back({std::to_string(index), text::utf8ToWide(label),
                    index == 0 ? MermaidNodeShape::CIRCLE : MermaidNodeShape::ROUND});
                if (!parents.empty())
                    out.edges.push_back({parents.back().second, index, {}, MermaidEdgeStyle::SOLID, false});
                parents.emplace_back(indent, index);
                continue;
            }
            if (out.kind == Kind::Pie || out.kind == Kind::Gantt)
            {
                if (line.starts_with("title "))
                {
                    out.title = text::utf8ToWide(line.substr(6));
                    continue;
                }
                MermaidNode entry;
                if (out.kind == Kind::Pie)
                {
                    const auto colon = line.rfind(':');
                    if (colon == line.npos || !number(trim(line.substr(colon + 1)), entry.value)
                        || !std::isfinite(entry.value) || entry.value < 0) return false;
                    const auto name = trim(line.substr(0, colon));
                    if (name.size() < 3 || name.front() != '"' || name.back() != '"') return false;
                    entry.label = text::utf8ToWide(name.substr(1, name.size() - 2));
                    total += entry.value;
                }
                else
                {
                    if (line.starts_with("dateFormat ") || line.starts_with("axisFormat ")) continue;
                    if (line.starts_with("section "))
                    {
                        section = text::utf8ToWide(line.substr(8));
                        continue;
                    }
                    if (!parseTask(line, indices, entry)) return false;
                    if (!section.empty()) entry.label = section + L" / " + entry.label;
                }
                out.nodes.push_back(std::move(entry));
                continue;
            }
            if (block >= 0)
            {
                if (line == "}") block = -1;
                else out.nodes[block].label += L"\n" + text::utf8ToWide(line);
                continue;
            }
            if (line.starts_with("class ") || line.ends_with('{'))
            {
                auto name = line.starts_with("class ") ? line.substr(6) : line;
                if (name.ends_with('{')) name.pop_back();
                const int index = node(trim(name));
                if (line.ends_with('{')) block = index;
                continue;
            }
            const auto colon = line.find(':');
            std::istringstream relation(line.substr(0, colon));
            std::string from, op, to;
            if (!(relation >> from >> op >> to)) return false;
            if (op.find("--") == op.npos && op.find("..") == op.npos) return false;
            std::wstring label = colon == line.npos ? L"" : text::utf8ToWide(trim(line.substr(colon + 1)));
            if (out.kind == Kind::Entity)
            {
                // 用紧凑的基数标注保留关系两端的约束。
                const auto cardinality = [](const std::string& symbol) -> std::wstring
                {
                    if (symbol == "||") return L"1";
                    if (symbol == "o{" || symbol == "}o") return L"0..*";
                    if (symbol == "|{" || symbol == "}|") return L"1..*";
                    if (symbol == "o|" || symbol == "|o") return L"0..1";
                    return text::utf8ToWide(symbol);
                };
                label = cardinality(op.substr(0, 2)) + L"  " + label + L"  "
                    + cardinality(op.substr(op.size() - 2));
            }
            if (op == "<|--" || op == "<--") std::swap(from, to);
            const int a = node(from == "[*]" ? "#start" : from);
            const int b = node(to == "[*]" ? "#end" : to);
            if (from == "[*]") out.nodes[a].label = L"●";
            if (to == "[*]") out.nodes[b].label = L"◉";
            if (out.kind == Kind::State)
                out.nodes[a].shape = out.nodes[b].shape = MermaidNodeShape::ROUND;
            out.edges.push_back({a, b, label, op.find("..") == op.npos
                ? MermaidEdgeStyle::SOLID : MermaidEdgeStyle::DASHED,
                out.kind != Kind::Entity && op != "--"});
        }
        return block < 0 && !out.nodes.empty()
            && (out.kind != Kind::Pie || (total > 0 && std::isfinite(total)));
    }
}
