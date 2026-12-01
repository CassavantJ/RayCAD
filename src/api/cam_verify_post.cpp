// Verifying a posted program (feature B14): ray_api/cam_verify_post.h.
#include <ray_api/cam_verify_post.h>

#include <ray_api/cam_sim.h>
#include <ray_api/nc_program.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <sstream>

namespace ray::api::cam_verify_post {

namespace {

constexpr double kPi = 3.14159265358979323846;

using P3 = std::array<double, 3>;

P3 mmOf(Nm x, Nm y, Nm z)
{
    return {toMm(x), toMm(y), toMm(z)};
}
P3 p3(const Vec3& v)
{
    return {v.x, v.y, v.z};
}
double dist(const P3& a, const P3& b)
{
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

struct Axes {
    int a, b, n;
};
Axes axesOf(cam::ArcPlane p)
{
    switch (p) {
    case cam::ArcPlane::XY:
        return {0, 1, 2};
    case cam::ArcPlane::XZ:
        return {2, 0, 1};
    case cam::ArcPlane::YZ:
        return {1, 2, 0};
    }
    return {0, 1, 2};
}
Axes axesOf(gcode::Plane p)
{
    switch (p) {
    case gcode::Plane::XY:
        return {0, 1, 2};
    case gcode::Plane::ZX:
        return {2, 0, 1};
    case gcode::Plane::YZ:
        return {1, 2, 0};
    }
    return {0, 1, 2};
}

double wrap(double a)
{
    a = std::fmod(a, 2 * kPi);
    return a < 0 ? a + 2 * kPi : a;
}

// An arc from s to e about c (start radius), ccw or not, in axes ax: its sweep (2 pi when s == e in the plane).
double sweepOf(const P3& s, const P3& e, const P3& c, Axes ax, bool ccw)
{
    const double a0 = std::atan2(s[ax.b] - c[ax.b], s[ax.a] - c[ax.a]);
    const double a1 = std::atan2(e[ax.b] - c[ax.b], e[ax.a] - c[ax.a]);
    double sw = ccw ? wrap(a1 - a0) : wrap(a0 - a1);
    if (sw < 1e-12)
        sw = 2 * kPi;
    return sw;
}

P3 arcPoint(const P3& s, const P3& e, const P3& c, Axes ax, bool ccw, double sweep, double t)
{
    const double r = std::hypot(s[ax.a] - c[ax.a], s[ax.b] - c[ax.b]);
    const double a0 = std::atan2(s[ax.b] - c[ax.b], s[ax.a] - c[ax.a]);
    const double ang = a0 + (ccw ? 1 : -1) * sweep * t;
    P3 p = s;
    p[ax.a] = c[ax.a] + r * std::cos(ang);
    p[ax.b] = c[ax.b] + r * std::sin(ang);
    p[ax.n] = s[ax.n] + (e[ax.n] - s[ax.n]) * t;
    return p;
}

double segmentDistance(const P3& p, const P3& a, const P3& b)
{
    P3 d{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const double len2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    double t = 0;
    if (len2 > 0)
        t = std::clamp(((p[0] - a[0]) * d[0] + (p[1] - a[1]) * d[1] + (p[2] - a[2]) * d[2]) / len2, 0.0, 1.0);
    return dist(p, P3{a[0] + t * d[0], a[1] + t * d[1], a[2] + t * d[2]});
}

// Distance of p to the arc from s to e about c.
double arcDistance(const P3& p, const P3& s, const P3& e, const P3& c, Axes ax, bool ccw)
{
    const double r = std::hypot(s[ax.a] - c[ax.a], s[ax.b] - c[ax.b]);
    const double sweep = sweepOf(s, e, c, ax, ccw);
    const double a0 = std::atan2(s[ax.b] - c[ax.b], s[ax.a] - c[ax.a]);
    const double ap = std::atan2(p[ax.b] - c[ax.b], p[ax.a] - c[ax.a]);
    const double along = ccw ? wrap(ap - a0) : wrap(a0 - ap);
    const double rp = std::hypot(p[ax.a] - c[ax.a], p[ax.b] - c[ax.b]);
    if (along <= sweep + 1e-9 || std::abs(along - 2 * kPi) < 1e-6) {
        const double t = std::abs(along - 2 * kPi) < 1e-6 ? 0.0 : along / sweep;
        const double n = s[ax.n] + (e[ax.n] - s[ax.n]) * t;
        return std::hypot(rp - r, p[ax.n] - n);
    }
    return std::min(dist(p, s), dist(p, e));
}

bool isCycle(cam::MoveKind k)
{
    switch (k) {
    case cam::MoveKind::CycleDrill:
    case cam::MoveKind::CyclePeck:
    case cam::MoveKind::CycleChipBreak:
    case cam::MoveKind::CycleTap:
    case cam::MoveKind::CycleBore:
    case cam::MoveKind::CycleReam:
    case cam::MoveKind::CycleFineBore:
    case cam::MoveKind::CycleBackBore:
        return true;
    default:
        return false;
    }
}

// The end of move m from position cur (cam.h: a cycle ends at its return level over the hole).
P3 endOf(const cam::Move& m, const P3& cur)
{
    if (m.kind == cam::MoveKind::Dwell || m.kind == cam::MoveKind::CycleCancel)
        return cur;
    if (isCycle(m.kind))
        return mmOf(m.x, m.y, m.cycleReturn == cam::CycleReturn::Initial ? m.cycleClearance : m.cycleRetract);
    return mmOf(m.x, m.y, m.z);
}

// Sample points along a read motion (its quarter, half, three quarters and end).
std::vector<P3> samples(const gcode::Motion& m)
{
    std::vector<P3> out;
    const P3 s = p3(m.from), e = p3(m.to);
    const bool arc = m.kind == gcode::MotionKind::ArcCW || m.kind == gcode::MotionKind::ArcCCW;
    const Axes ax = axesOf(m.plane);
    const bool ccw = m.kind == gcode::MotionKind::ArcCCW;
    const double sweep = arc ? sweepOf(s, e, p3(m.centre), ax, ccw) : 0;
    for (const double t : {0.25, 0.5, 0.75, 1.0}) {
        if (arc) {
            out.push_back(arcPoint(s, e, p3(m.centre), ax, ccw, sweep, t));
        } else {
            out.push_back(P3{s[0] + (e[0] - s[0]) * t, s[1] + (e[1] - s[1]) * t, s[2] + (e[2] - s[2]) * t});
        }
    }
    return out;
}

// Cutter compensation by `radius` on the read motions of one section (XY moves; G41 left of travel, G42 right).
// Straight moves shift by the radius beside them; arcs change radius (left of a counter-clockwise arc is inside); a
// move that switches it on starts at its programmed point; the gaps at corners are joined by straight moves.
} // namespace

std::vector<gcode::Motion> compensated(const std::vector<gcode::Motion>& in, double radius)
{
    if (radius <= 0)
        return in;
    std::vector<gcode::Motion> out;
    out.reserve(in.size());
    bool haveLast = false;
    P3 last{};
    std::array<double, 2> lastNormal{0, 0};
    for (const gcode::Motion& m0 : in) {
        gcode::Motion m = m0;
        if (m.comp == 0 || m.kind == gcode::MotionKind::Dwell) {
            if (haveLast && m.kind != gcode::MotionKind::Dwell)
                m.from = Vec3{last[0], last[1], last[2]};
            out.push_back(m);
            haveLast = false;
            continue;
        }
        const double side = m.comp == 1 ? 1.0 : -1.0;
        P3 s = p3(m.from), e = p3(m.to);
        if (m.kind == gcode::MotionKind::ArcCW || m.kind == gcode::MotionKind::ArcCCW) {
            if (m.plane != gcode::Plane::XY) {
                out.push_back(m);
                continue;
            }
            const P3 c = p3(m.centre);
            const double rs = std::hypot(s[0] - c[0], s[1] - c[1]);
            const double re = std::hypot(e[0] - c[0], e[1] - c[1]);
            const bool ccw = m.kind == gcode::MotionKind::ArcCCW;
            // Left of travel is toward the centre on a counter-clockwise arc.
            const double dr = (ccw ? -1.0 : 1.0) * side * radius;
            if (rs + dr <= 0 || re + dr <= 0) {
                out.push_back(m);
                continue;
            }
            const P3 s2{c[0] + (s[0] - c[0]) * (rs + dr) / rs, c[1] + (s[1] - c[1]) * (rs + dr) / rs, s[2]};
            const P3 e2{c[0] + (e[0] - c[0]) * (re + dr) / re, c[1] + (e[1] - c[1]) * (re + dr) / re, e[2]};
            if (haveLast && dist(last, s2) > 1e-9) {
                gcode::Motion join = m;
                join.kind = gcode::MotionKind::Linear;
                join.from = Vec3{last[0], last[1], last[2]};
                join.to = Vec3{s2[0], s2[1], s2[2]};
                out.push_back(join);
            }
            m.from = Vec3{s2[0], s2[1], s2[2]};
            m.to = Vec3{e2[0], e2[1], e2[2]};
            out.push_back(m);
            last = e2;
            haveLast = true;
            // The normal at the arc's end, for a move along Z after it.
            const double ex = (e[0] - c[0]) / re, ey = (e[1] - c[1]) / re;
            lastNormal = {ex * dr / radius, ey * dr / radius};
            continue;
        }
        const double dx = e[0] - s[0], dy = e[1] - s[1];
        const double len = std::hypot(dx, dy);
        std::array<double, 2> normal = lastNormal;
        if (len > 1e-9)
            normal = {-dy / len * side, dx / len * side}; // left of travel times the side
        const P3 s2{s[0] + normal[0] * radius, s[1] + normal[1] * radius, s[2]};
        const P3 e2{e[0] + normal[0] * radius, e[1] + normal[1] * radius, e[2]};
        if (!haveLast) {
            m.to = Vec3{e2[0], e2[1], e2[2]}; // switched on: from the programmed point to the offset end
        } else {
            // An inside corner: the two offset lines cross; both stop at the crossing, as the control's do.
            gcode::Motion& prev = out.back();
            bool trimmed = false;
            if (prev.kind == gcode::MotionKind::Linear && prev.comp != 0 && len > 1e-9) {
                const P3 a = p3(prev.from);
                const double ux = last[0] - a[0], uy = last[1] - a[1];
                const double vx = e2[0] - s2[0], vy = e2[1] - s2[1];
                const double den = ux * vy - uy * vx;
                if (std::abs(den) > 1e-12) {
                    const double tp = ((s2[0] - a[0]) * vy - (s2[1] - a[1]) * vx) / den;
                    const double tc = ((s2[0] - a[0]) * uy - (s2[1] - a[1]) * ux) / den;
                    if (tp > 0 && tp <= 1 + 1e-9 && tc >= -1e-9 && tc < 1) {
                        const P3 x{a[0] + ux * tp, a[1] + uy * tp, last[2]};
                        prev.to = Vec3{x[0], x[1], x[2]};
                        m.from = Vec3{x[0], x[1], s2[2]};
                        m.to = Vec3{e2[0], e2[1], e2[2]};
                        trimmed = true;
                    }
                }
            }
            if (!trimmed) {
                if (dist(last, s2) > 1e-9) { // an outside corner: joined straight
                    gcode::Motion join = m;
                    join.from = Vec3{last[0], last[1], last[2]};
                    join.to = Vec3{s2[0], s2[1], s2[2]};
                    out.push_back(join);
                }
                m.from = Vec3{s2[0], s2[1], s2[2]};
                m.to = Vec3{e2[0], e2[1], e2[2]};
            }
        }
        out.push_back(m);
        last = e2;
        lastNormal = normal;
        haveLast = true;
    }
    return out;
}

namespace {

std::string lineOf(const std::string& text, int line)
{
    if (line < 0)
        return {};
    std::size_t at = 0;
    for (int l = 0; l < line; ++l) {
        at = text.find('\n', at);
        if (at == std::string::npos)
            return {};
        ++at;
    }
    std::size_t end = text.find('\n', at);
    std::string s = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
    if (!s.empty() && s.back() == '\r')
        s.pop_back();
    return s;
}

} // namespace

gcode::Dialect dialectOf(std::string_view postDialect)
{
    return postDialect.rfind("haas", 0) == 0 ? gcode::Dialect::Haas : gcode::Dialect::FanucLike;
}

Result<Report> verify(const cam_post::Posted& posted, const doc::DocStatePtr& state, const doc::BuildResultPtr& build,
                      const Options& options, IJobSystem& jobs, JobContext& ctx)
{
    Report report;
    report.dialect = dialectOf(posted.info.dialect);
    const std::string& text = posted.output.text;
    gcode::ReadOptions ro;
    ro.dialect = report.dialect;
    ro.defaultUnits = text.find("G20") != std::string::npos ? gcode::Units::Inch : gcode::Units::Mm;
    auto read = gcode::read(text, ro, ctx.cancel);
    if (!read)
        return tl::unexpected(read.error());
    const gcode::Program& program = *read;
    report.motionsRead = program.motions.size();
    report.readerErrors = program.summary.errors;
    report.unrecognisedLines = program.summary.unrecognisedLines;
    for (const gcode::Issue& i : program.issues) {
        if (i.severity == gcode::Severity::Note)
            continue;
        report.readerIssues.push_back("line " + std::to_string(i.line + 1) + ": " +
                                      (i.severity == gcode::Severity::Error ? "error: " : "warning: ") + i.message);
    }

    // Each line's section and move.
    const std::size_t sectionCount = posted.sectionToolpaths.size();
    std::vector<std::int64_t> sectionOfLine(program.lineFirstMotion.size(), -1), moveOfLine(sectionOfLine.size(), -1);
    for (const post::GcodeLineMap& lm : posted.output.lineMap) {
        if (lm.line < sectionOfLine.size()) {
            sectionOfLine[lm.line] = lm.sectionIndex;
            moveOfLine[lm.line] = lm.moveIndex;
        }
    }
    // The read motions of each (section, move), and every motion's section.
    std::map<std::pair<std::size_t, std::size_t>, std::vector<std::size_t>> byMove;
    std::vector<std::size_t> sectionOfMotion(program.motions.size(), 0);
    std::size_t current = 0;
    for (std::size_t k = 0; k < program.motions.size(); ++k) {
        const std::uint32_t line = program.motions[k].line;
        // In a subprogram (B14 item 2) the call says which section runs; the body line which move.
        const std::uint32_t call = program.motions[k].callLine;
        if (call != gcode::kNoMotion && call < sectionOfLine.size() && sectionOfLine[call] >= 0)
            current = static_cast<std::size_t>(sectionOfLine[call]);
        if (line < sectionOfLine.size() && sectionOfLine[line] >= 0) {
            if (call == gcode::kNoMotion)
                current = static_cast<std::size_t>(sectionOfLine[line]);
            byMove[{current, static_cast<std::size_t>(moveOfLine[line])}].push_back(k);
        }
        sectionOfMotion[k] = current;
    }

    // ---- comparison ----
    for (std::size_t s = 0; s < sectionCount; ++s) {
        SectionResult sr;
        sr.name = s < posted.sectionNames.size() ? posted.sectionNames[s] : "Section " + std::to_string(s + 1);
        const cam::Toolpath* tp = posted.sectionToolpaths[s].get();
        if (tp == nullptr) {
            report.sections.push_back(sr);
            continue;
        }
        sr.moves = tp->moves.size();
        P3 cur = mmOf(tp->startX, tp->startY, tp->startZ);
        for (std::size_t m = 0; m < tp->moves.size(); ++m) {
            if (auto st = ctx.cancel.check(); !st)
                return tl::unexpected(st.error());
            const cam::Move& mv = tp->moves[m];
            const P3 start = cur;
            const P3 end = endOf(mv, cur);
            cur = end;
            if (mv.kind == cam::MoveKind::Dwell || mv.kind == cam::MoveKind::CycleCancel)
                continue;
            const auto found = byMove.find({s, m});
            double dev = 0;
            int firstLine = -1;
            if (found == byMove.end()) {
                dev = dist(start, end); // nothing writes it: a move of length 0 is fine
                if (dev > options.toleranceMm)
                    report.notes.push_back(sr.name + ", move " + std::to_string(m + 1) +
                                           ": no line of the program writes it");
            } else {
                const std::vector<std::size_t>& ks = found->second;
                sr.motionsRead += ks.size();
                firstLine = static_cast<int>(program.motions[ks.front()].line);
                double endDev = std::numeric_limits<double>::infinity();
                for (const std::size_t k : ks)
                    endDev = std::min(endDev, dist(p3(program.motions[k].to), end));
                dev = endDev;
                if (isCycle(mv.kind)) {
                    // The lowest point reached, over the hole.
                    double lowest = std::numeric_limits<double>::infinity();
                    P3 at{};
                    for (const std::size_t k : ks) {
                        for (const Vec3& v : {program.motions[k].from, program.motions[k].to}) {
                            if (v.z < lowest) {
                                lowest = v.z;
                                at = p3(v);
                            }
                        }
                    }
                    const P3 bottom = mmOf(mv.x, mv.y, mv.z);
                    dev = std::max(dev, dist(at, bottom));
                } else if (mv.kind == cam::MoveKind::Linear || mv.kind == cam::MoveKind::ArcCW ||
                           mv.kind == cam::MoveKind::ArcCCW) {
                    const bool arc = mv.kind != cam::MoveKind::Linear;
                    const Axes ax = axesOf(mv.plane);
                    const P3 c = mmOf(mv.i, mv.j, mv.k);
                    for (const std::size_t k : ks) {
                        const gcode::Motion& rm = program.motions[k];
                        if (rm.kind == gcode::MotionKind::Rapid || rm.kind == gcode::MotionKind::Dwell)
                            continue;
                        for (const P3& p : samples(rm)) {
                            const double d = arc ? arcDistance(p, start, end, c, ax, mv.kind == cam::MoveKind::ArcCCW)
                                                 : segmentDistance(p, start, end);
                            dev = std::max(dev, d);
                        }
                    }
                }
            }
            if (dev > sr.maxDeviationMm)
                sr.maxDeviationMm = dev;
            if (dev > options.toleranceMm && firstLine >= 0 &&
                (sr.firstDifferingLine < 0 || firstLine < sr.firstDifferingLine))
                sr.firstDifferingLine = firstLine;
        }
        if (sr.maxDeviationMm > report.maxDeviationMm)
            report.maxDeviationMm = sr.maxDeviationMm;
        if (sr.firstDifferingLine >= 0 &&
            (report.firstDifferingLine < 0 || sr.firstDifferingLine < report.firstDifferingLine)) {
            report.firstDifferingLine = sr.firstDifferingLine;
            report.firstDifferingSection = sr.name;
        }
        report.sections.push_back(std::move(sr));
    }
    report.firstDifferingText = lineOf(text, report.firstDifferingLine);

    // ---- simulation ----
    if (!options.simulate || !state || !build || !state->cam)
        return report;
    const cam::CamState& cam = *state->cam;
    std::vector<std::shared_ptr<const cam::Toolpath>> readPaths, postedPaths;
    std::vector<std::size_t> simSections;
    for (std::size_t s = 0; s < sectionCount; ++s) {
        if (s < posted.sectionParts.size() && posted.sectionParts[s] != 0)
            continue;
        const OperationId opId = posted.sectionOps[s];
        const auto op = cam.operations.find(opId);
        double radius = 0;
        if (op != cam.operations.end() &&
            op->second.paramsJson.find("\"compensation\":\"wear\"") == std::string::npos) {
            const auto tool = cam.tools.find(op->second.tool.tool);
            if (tool != cam.tools.end())
                radius = tool->second.item.diameter / 2;
        }
        std::vector<gcode::Motion> mine;
        for (std::size_t k = 0; k < program.motions.size(); ++k)
            if (sectionOfMotion[k] == s)
                mine.push_back(program.motions[k]);
        gcode::Program sub;
        sub.motions = compensated(mine, radius);
        auto tp = std::make_shared<cam::Toolpath>(nc_program::toolpathOf(sub));
        tp->operation = opId;
        tp->inputHash = posted.sectionInputs[s];
        readPaths.push_back(std::move(tp));
        postedPaths.push_back(posted.sectionToolpaths[s]);
        simSections.push_back(s);
    }
    if (readPaths.empty())
        return report;
    cam_sim::ProgramOptions po;
    po.startStock = options.startStock.get();
    auto readProgram = cam_sim::buildSimProgram(state, build, posted.setup, readPaths, po, ctx);
    if (!readProgram)
        return tl::unexpected(readProgram.error());
    auto postedProgram = cam_sim::buildSimProgram(state, build, posted.setup, postedPaths, po, ctx);
    if (!postedProgram)
        return tl::unexpected(postedProgram.error());
    auto simulator = sim::makeSimulator(jobs, nullptr);
    auto readEvents = simulator->verifyFast(readProgram->program, ctx);
    if (!readEvents)
        return tl::unexpected(readEvents.error());
    auto postedEvents = simulator->verifyFast(postedProgram->program, ctx);
    if (!postedEvents)
        return tl::unexpected(postedEvents.error());
    std::set<std::pair<int, OperationId>> before;
    for (const sim::SimEvent& e : *postedEvents)
        before.insert({static_cast<int>(e.kind), e.operation});
    std::map<OperationId, std::string> names;
    for (const std::size_t s : simSections)
        names[posted.sectionOps[s]] = s < posted.sectionNames.size() ? posted.sectionNames[s] : std::string();
    for (const sim::SimEvent& e : *readEvents) {
        Event ev;
        ev.event = e;
        ev.section = names.count(e.operation) != 0 ? names[e.operation] : std::string();
        ev.isNew = before.count({static_cast<int>(e.kind), e.operation}) == 0;
        report.newEvents += ev.isNew ? 1 : 0;
        report.events.push_back(std::move(ev));
    }
    report.simulated = true;
    if (posted.sectionParts.size() == sectionCount &&
        std::any_of(posted.sectionParts.begin(), posted.sectionParts.end(), [](std::size_t p) { return p != 0; }))
        report.notes.push_back("The simulation runs the first part only; the other parts are compared, not simulated");
    return report;
}

std::string reportText(const Report& report, double toleranceMm)
{
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(4);
    out << (report.matches(toleranceMm) ? "The program matches its toolpaths"
                                        : "The program differs from its toolpaths")
        << ": largest deviation " << report.maxDeviationMm << " mm over " << report.motionsRead << " motions read\n";
    if (report.firstDifferingLine >= 0)
        out << "First differing block: line " << report.firstDifferingLine + 1 << " (" << report.firstDifferingSection
            << "): " << report.firstDifferingText << "\n";
    for (const SectionResult& s : report.sections)
        out << "  " << s.name << ": " << s.maxDeviationMm << " mm"
            << (s.firstDifferingLine >= 0 ? ", first at line " + std::to_string(s.firstDifferingLine + 1) : "") << "\n";
    if (report.readerErrors > 0 || !report.unrecognisedLines.empty())
        out << report.readerErrors << " lines the reader could not run, " << report.unrecognisedLines.size()
            << " not understood\n";
    for (const std::string& i : report.readerIssues)
        out << "  " << i << "\n";
    if (report.simulated) {
        out << report.events.size() << " simulation events, " << report.newEvents << " not among the toolpaths' own\n";
        for (const Event& e : report.events)
            if (e.isNew)
                out << "  new: " << e.section << ": " << e.event.message << "\n";
    }
    for (const std::string& n : report.notes)
        out << n << "\n";
    return out.str();
}

} // namespace ray::api::cam_verify_post
