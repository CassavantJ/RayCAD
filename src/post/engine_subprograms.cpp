// Repeated work as subprograms (feature B14 item 2): engine_program.h extractSubprograms.
#include "engine_program.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace ray::post::detail {

namespace {

bool isEndLine(std::string_view line)
{
    // A block that holds M30 or M2 (M02) as a word.
    std::string upper;
    for (const char c : line)
        upper += (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
    for (const std::string_view w : {"M30", "M02", "M2"}) {
        std::size_t at = 0;
        while ((at = upper.find(w, at)) != std::string::npos) {
            const std::size_t end = at + w.size();
            const bool before = at == 0 || upper[at - 1] == ' ';
            const bool after = end == upper.size() || upper[end] == ' ' || upper[end] == '(';
            if (before && after)
                return true;
            at = end;
        }
    }
    return false;
}

} // namespace

std::size_t extractSubprograms(PostOutput& out, const std::vector<BodyLines>& bodies, std::string_view dialect,
                               int programNumber, bool crlf)
{
    // The lines, without their endings.
    std::vector<std::string> lines;
    {
        std::size_t at = 0;
        const std::string& t = out.text;
        while (at < t.size()) {
            std::size_t nl = t.find('\n', at);
            if (nl == std::string::npos)
                nl = t.size();
            std::string l = t.substr(at, nl - at);
            if (!l.empty() && l.back() == '\r')
                l.pop_back();
            lines.push_back(std::move(l));
            at = nl + 1;
        }
    }
    const auto bodyText = [&](const BodyLines& b) {
        std::string s;
        for (std::uint32_t l = b.first; l < b.last && l < lines.size(); ++l)
            s += lines[l] + "\n";
        return s;
    };
    // Groups of two or more sections with the same body text; one subprogram each, in program order.
    std::map<std::string, std::vector<std::size_t>> groups;
    std::vector<std::string> order;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        if (bodies[i].last <= bodies[i].first)
            continue;
        const std::string key = bodyText(bodies[i]);
        auto [it, added] = groups.try_emplace(key);
        if (added)
            order.push_back(key);
        it->second.push_back(i);
    }
    struct Sub {
        std::size_t firstSection;
        std::vector<std::size_t> sections;
        int label;
    };
    std::vector<Sub> subs;
    std::vector<int> subOfSection(bodies.size(), -1);
    const bool haas = dialect.rfind("haas", 0) == 0;
    for (const std::string& key : order) {
        const auto& members = groups[key];
        if (members.size() < 2)
            continue;
        const int k = static_cast<int>(subs.size()) + 1;
        int label = haas ? 90000 + k : (programNumber + k) % 10000;
        if (!haas && label == 0)
            label = 9999;
        for (const std::size_t m : members)
            subOfSection[m] = static_cast<int>(subs.size());
        subs.push_back(Sub{members.front(), members, label});
    }
    if (subs.empty())
        return 0;

    // The line map by old line.
    std::map<std::uint32_t, GcodeLineMap> mapOf;
    for (const GcodeLineMap& m : out.lineMap)
        mapOf[m.line] = m;
    // Where each old line starts a body.
    std::map<std::uint32_t, std::size_t> bodyAt;
    for (std::size_t i = 0; i < bodies.size(); ++i)
        if (subOfSection[i] >= 0)
            bodyAt[bodies[i].first] = i;
    // The main program's end: after the last M30 or M2 block.
    std::uint32_t endLine = static_cast<std::uint32_t>(lines.size());
    for (std::size_t l = lines.size(); l-- > 0;) {
        if (isEndLine(lines[l])) {
            endLine = static_cast<std::uint32_t>(l + 1);
            break;
        }
    }
    std::vector<std::string> outLines;
    std::vector<GcodeLineMap> outMap;
    const auto push = [&](std::string line, const GcodeLineMap* m) {
        if (m != nullptr) {
            GcodeLineMap e = *m;
            e.line = static_cast<std::uint32_t>(outLines.size());
            outMap.push_back(e);
        }
        outLines.push_back(std::move(line));
    };
    const auto writeSubprograms = [&] {
        for (const Sub& s : subs) {
            const BodyLines& b = bodies[s.firstSection];
            std::string number = std::to_string(s.label);
            if (!haas && number.size() < 4)
                number.insert(0, 4 - number.size(), '0');
            push((haas ? "N" : "O") + number, nullptr);
            for (std::uint32_t l = b.first; l < b.last; ++l) {
                const auto m = mapOf.find(l);
                push(lines[l], m != mapOf.end() ? &m->second : nullptr);
            }
            push("M99", nullptr);
        }
    };
    for (std::uint32_t l = 0; l < lines.size();) {
        if (l == endLine)
            writeSubprograms();
        const auto body = bodyAt.find(l);
        if (body != bodyAt.end()) {
            const Sub& s = subs[static_cast<std::size_t>(subOfSection[body->second])];
            const auto m = mapOf.find(l);
            push(std::string(haas ? "M97 P" : "M98 P") + std::to_string(s.label),
                 m != mapOf.end() ? &m->second : nullptr);
            l = bodies[body->second].last;
            continue;
        }
        const auto m = mapOf.find(l);
        push(lines[l], m != mapOf.end() ? &m->second : nullptr);
        ++l;
    }
    if (endLine == lines.size())
        writeSubprograms();
    std::string text;
    for (const std::string& l : outLines)
        text += l + (crlf ? "\r\n" : "\n");
    out.text = std::move(text);
    out.lineMap = std::move(outMap);
    return subs.size();
}

} // namespace ray::post::detail
