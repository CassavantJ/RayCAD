// How a control runs a toolpath (cutter compensation, rapids): ray_api/cam_control_motion.h.
#include <ray_api/cam_control_motion.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace ray::api::cam_control {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kEps = 1e-7; // mm: points this close are the same

struct P2 {
    double x = 0, y = 0;
};
P2 operator+(P2 a, P2 b)
{
    return {a.x + b.x, a.y + b.y};
}
P2 operator-(P2 a, P2 b)
{
    return {a.x - b.x, a.y - b.y};
}
P2 operator*(P2 a, double k)
{
    return {a.x * k, a.y * k};
}
double cross(P2 a, P2 b)
{
    return a.x * b.y - a.y * b.x;
}
double dot(P2 a, P2 b)
{
    return a.x * b.x + a.y * b.y;
}
double len(P2 a)
{
    return std::hypot(a.x, a.y);
}
P2 leftOf(P2 t)
{
    return {-t.y, t.x};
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

// The end of `m` from `cur` (cam.h: a cycle ends at its return level over the hole; a dwell where it is).
std::array<double, 3> endOf(const cam::Move& m, const std::array<double, 3>& cur)
{
    if (m.kind == cam::MoveKind::Dwell || m.kind == cam::MoveKind::CycleCancel)
        return cur;
    if (isCycle(m.kind))
        return {toMm(m.x), toMm(m.y),
                toMm(m.cycleReturn == cam::CycleReturn::Initial ? m.cycleClearance : m.cycleRetract)};
    return {toMm(m.x), toMm(m.y), toMm(m.z)};
}

bool isXyArc(const cam::Move& m)
{
    return (m.kind == cam::MoveKind::ArcCW || m.kind == cam::MoveKind::ArcCCW) && m.plane == cam::ArcPlane::XY;
}

// A move a compensated run can hold: a straight move or an XY arc with compensation on.
bool compensable(const cam::Move& m)
{
    return m.compensation != 0 && (m.kind == cam::MoveKind::Linear || m.kind == cam::MoveKind::Rapid || isXyArc(m));
}

// One XY move of a run: programmed and shifted.
struct Elem {
    std::size_t move = 0;
    bool arc = false, ccw = false, offset = true; // offset false: an arc that would vanish, kept as programmed
    P2 s, e, c;                                   // programmed start, end, arc centre
    double ro = 0;                                // shifted arc radius
    P2 os, oe;                                    // shifted start and end (corners move them)
    // Moves put in before this one, at the corner with the XY move before it (end points; arc: about `cornerAt`).
    std::vector<P2> before;
    bool beforeArc = false;
    P2 cornerAt;
};

P2 tangentAt(const Elem& el, P2 p)
{
    if (!el.arc) {
        const P2 d = el.e - el.s;
        const double l = len(d);
        return l > 0 ? d * (1.0 / l) : P2{1, 0};
    }
    const P2 r = p - el.c;
    const double l = len(r);
    if (l <= 0)
        return {1, 0};
    const P2 t{-r.y / l, r.x / l}; // counter-clockwise
    return el.ccw ? t : t * -1.0;
}

// The shifted path of `el` as an endless line or a whole circle, crossed with another's: the crossing nearest `near`.
std::optional<P2> crossing(const Elem& a, const Elem& b, P2 near)
{
    std::vector<P2> found;
    const auto lineLine = [&](P2 p, P2 u, P2 q, P2 v) {
        const double den = cross(u, v);
        if (std::abs(den) < 1e-12)
            return;
        const double t = cross(q - p, v) / den;
        found.push_back(p + u * t);
    };
    const auto lineCircle = [&](P2 p, P2 u, P2 c, double r) {
        // |p + t u - c|^2 = r^2, u a unit vector
        const P2 w = p - c;
        const double bb = dot(u, w), cc = dot(w, w) - r * r;
        const double disc = bb * bb - cc;
        if (disc < -1e-12)
            return;
        const double sq = std::sqrt(std::max(0.0, disc));
        found.push_back(p + u * (-bb + sq));
        found.push_back(p + u * (-bb - sq));
    };
    const auto circleCircle = [&](P2 c0, double r0, P2 c1, double r1) {
        const P2 d = c1 - c0;
        const double dd = len(d);
        if (dd < 1e-12 || dd > r0 + r1 + 1e-9 || dd < std::abs(r0 - r1) - 1e-9)
            return;
        const double a = (r0 * r0 - r1 * r1 + dd * dd) / (2 * dd);
        const double h = std::sqrt(std::max(0.0, r0 * r0 - a * a));
        const P2 m = c0 + d * (a / dd);
        const P2 n = leftOf(d * (1.0 / dd));
        found.push_back(m + n * h);
        found.push_back(m - n * h);
    };
    const P2 ua = tangentAt(a, a.oe), ub = tangentAt(b, b.os);
    if (!a.arc && !b.arc)
        lineLine(a.oe, ua, b.os, ub);
    else if (!a.arc && b.arc)
        lineCircle(a.oe, ua, b.c, b.ro);
    else if (a.arc && !b.arc)
        lineCircle(b.os, ub, a.c, a.ro);
    else
        circleCircle(a.c, a.ro, b.c, b.ro);
    if (found.empty())
        return std::nullopt;
    P2 best = found.front();
    for (const P2& f : found)
        if (len(f - near) < len(best - near))
            best = f;
    return best;
}

Nm nm(double mm)
{
    return toNm(mm);
}

} // namespace

CornerStyle cornerStyleOf(std::string_view dialect)
{
    if (dialect.rfind("generic", 0) == 0 || dialect.rfind("iso", 0) == 0 || dialect.rfind("rs274", 0) == 0)
        return CornerStyle::Arc;
    return CornerStyle::Fanuc;
}

cam::Toolpath compensate(const cam::Toolpath& path, double radius, CornerStyle style,
                         std::vector<std::uint32_t>* source)
{
    if (source != nullptr)
        source->clear();
    if (radius <= 0 ||
        std::none_of(path.moves.begin(), path.moves.end(), [](const cam::Move& m) { return m.compensation != 0; }))
        return path;
    cam::Toolpath out = path;
    out.moves.clear();
    out.moves.reserve(path.moves.size() + 16);
    // Every move put out, with the move of `path` it comes from.
    std::size_t from = 0;
    const auto put = [&](const cam::Move& m) {
        out.moves.push_back(m);
        if (source != nullptr)
            source->push_back(static_cast<std::uint32_t>(from));
    };
    // Programmed start of every move.
    std::vector<std::array<double, 3>> startOf(path.moves.size());
    {
        std::array<double, 3> cur{toMm(path.startX), toMm(path.startY), toMm(path.startZ)};
        for (std::size_t i = 0; i < path.moves.size(); ++i) {
            startOf[i] = cur;
            cur = endOf(path.moves[i], cur);
        }
    }
    std::size_t i = 0;
    while (i < path.moves.size()) {
        const cam::Move& first = path.moves[i];
        if (!compensable(first)) {
            from = i;
            put(first);
            ++i;
            continue;
        }
        // The run: compensable moves of the same side, with dwells among them.
        std::size_t end = i;
        while (end < path.moves.size() &&
               ((compensable(path.moves[end]) && path.moves[end].compensation == first.compensation) ||
                (path.moves[end].kind == cam::MoveKind::Dwell && end > i)))
            ++end;
        while (end > i + 1 && path.moves[end - 1].kind == cam::MoveKind::Dwell)
            --end;
        const double side = first.compensation == 1 ? 1.0 : -1.0;
        std::vector<Elem> elems;
        std::vector<int> elemOf(end - i, -1);
        for (std::size_t k = i; k < end; ++k) {
            const cam::Move& m = path.moves[k];
            if (m.kind == cam::MoveKind::Dwell)
                continue;
            const auto& s3 = startOf[k];
            const auto e3 = endOf(m, s3);
            Elem el;
            el.move = k;
            el.s = {s3[0], s3[1]};
            el.e = {e3[0], e3[1]};
            el.arc = isXyArc(m);
            if (!el.arc && len(el.e - el.s) < kEps)
                continue; // along Z only: keeps the shift it has
            if (el.arc) {
                el.ccw = m.kind == cam::MoveKind::ArcCCW;
                el.c = {toMm(m.i), toMm(m.j)};
                const double rs = len(el.s - el.c), re = len(el.e - el.c);
                const double dr = (el.ccw ? -1.0 : 1.0) * side * radius; // left of a ccw arc is inside
                if (rs <= 0 || re <= 0 || rs + dr <= kEps || re + dr <= kEps) {
                    el.offset = false;
                    el.os = el.s;
                    el.oe = el.e;
                } else {
                    el.ro = rs + dr;
                    el.os = el.c + (el.s - el.c) * ((rs + dr) / rs);
                    el.oe = el.c + (el.e - el.c) * ((re + dr) / re);
                }
            } else {
                const P2 n = leftOf(tangentAt(el, el.s)) * (side * radius);
                el.os = el.s + n;
                el.oe = el.e + n;
            }
            elemOf[k - i] = static_cast<int>(elems.size());
            elems.push_back(std::move(el));
        }
        // Start-up: the first XY move goes from its programmed start to its end shifted beside the next move's start.
        if (!elems.empty()) {
            Elem& e0 = elems.front();
            if (!e0.arc) {
                if (elems.size() > 1 && elems[1].offset) {
                    e0.oe = elems[1].os;
                } // else its own shifted end
                e0.os = e0.s;
            } else if (e0.offset) {
                e0.before.push_back(e0.os); // a straight move out to the shifted arc
            }
        }
        // Corners between XY moves (after the start-up).
        for (std::size_t k = 1; k < elems.size(); ++k) {
            if (k == 1 && !elems[0].arc) {
                // The start-up already ends at the next move's shifted start (or its own, before an arc kept as it is).
                if (!elems[1].offset)
                    elems[1].before.push_back(elems[1].os);
                continue;
            }
            Elem& a = elems[k - 1];
            Elem& b = elems[k];
            if (len(a.oe - b.os) < kEps)
                continue;
            const P2 corner = a.e;
            if (!a.offset || !b.offset) {
                b.before.push_back(b.os);
                continue;
            }
            const P2 t1 = tangentAt(a, a.e), t2 = tangentAt(b, b.s);
            const double cr = cross(t1, t2), dt = dot(t1, t2);
            const bool outside = cr * side < -1e-12 || (std::abs(cr) <= 1e-12 && dt < 0);
            if (!outside) {
                if (const auto x = crossing(a, b, corner)) {
                    a.oe = *x;
                    b.os = *x;
                } else {
                    b.before.push_back(b.os);
                }
                continue;
            }
            if (style == CornerStyle::Arc) {
                b.before.push_back(b.os);
                b.beforeArc = true;
                b.cornerAt = corner;
                continue;
            }
            const double turn = std::atan2(std::abs(cr), dt);
            if (turn <= kPi / 2 + 1e-9) {
                if (const auto x = crossing(a, b, corner); x && len(*x - corner) <= radius * 2.0 + 1e-6) {
                    a.oe = *x;
                    b.os = *x;
                    continue;
                }
            }
            const P2 p1 = a.oe + t1 * radius, p2 = b.os - t2 * radius;
            b.before.push_back(p1);
            b.before.push_back(p2);
            b.before.push_back(b.os);
        }
        // Emit.
        P2 at{startOf[i][0], startOf[i][1]};
        bool shifted = false;
        double z = startOf[i][2];
        for (std::size_t k = i; k < end; ++k) {
            from = k; // a corner's moves belong to the move after the corner
            cam::Move m = path.moves[k];
            const auto e3 = endOf(m, startOf[k]);
            const int ei = elemOf[k - i];
            if (ei < 0) {
                // A dwell, or a move along Z: where the tool is.
                if (m.kind != cam::MoveKind::Dwell && shifted) {
                    m.x = nm(at.x);
                    m.y = nm(at.y);
                }
                if (m.kind != cam::MoveKind::Dwell)
                    z = e3[2];
                put(m);
                continue;
            }
            const Elem& el = elems[static_cast<std::size_t>(ei)];
            for (std::size_t q = 0; q < el.before.size(); ++q) {
                // A copy of the XY move before the corner (its feed and role), else of this one.
                cam::Move c = ei > 0 ? path.moves[elems[static_cast<std::size_t>(ei) - 1].move] : m;
                const P2 p = el.before[q];
                if (el.beforeArc && c.kind != cam::MoveKind::Rapid) {
                    c.kind = side > 0 ? cam::MoveKind::ArcCW : cam::MoveKind::ArcCCW;
                    c.plane = cam::ArcPlane::XY;
                    c.i = nm(el.cornerAt.x);
                    c.j = nm(el.cornerAt.y);
                    c.k = nm(z);
                } else if (c.kind != cam::MoveKind::Rapid) {
                    c.kind = cam::MoveKind::Linear;
                    c.i = c.j = c.k = 0;
                }
                c.x = nm(p.x);
                c.y = nm(p.y);
                c.z = nm(z);
                put(c);
            }
            m.x = nm(el.oe.x);
            m.y = nm(el.oe.y);
            put(m);
            at = el.oe;
            shifted = true;
            z = e3[2];
        }
        i = end;
    }
    return out;
}

RapidMode rapidModeOf(const lib::MachineDef& machine, bool* known)
{
    const bool straight = machine.rapidMode == "straight";
    const bool dogleg = machine.rapidMode == "dogleg";
    if (known != nullptr)
        *known = straight || dogleg;
    return straight ? RapidMode::Straight : RapidMode::Dogleg;
}

std::vector<std::array<double, 3>> rapidPath(const std::array<double, 3>& from, const std::array<double, 3>& to,
                                             const lib::MachineDef& machine, RapidMode mode)
{
    std::vector<std::array<double, 3>> out{from};
    if (mode == RapidMode::Straight) {
        out.push_back(to);
        return out;
    }
    std::array<double, 3> rate{0, 0, 0};
    double fastest = 0;
    for (const lib::AxisDef& a : machine.axes) {
        const int k = a.letter == 'X' ? 0 : a.letter == 'Y' ? 1 : a.letter == 'Z' ? 2 : -1;
        if (k >= 0 && a.rapidMmMin > 0) {
            rate[static_cast<std::size_t>(k)] = a.rapidMmMin;
            fastest = std::max(fastest, a.rapidMmMin);
        }
    }
    if (fastest <= 0)
        fastest = 1;
    for (double& r : rate)
        if (r <= 0)
            r = fastest;
    std::vector<double> times;
    for (std::size_t k = 0; k < 3; ++k) {
        const double t = std::abs(to[k] - from[k]) / rate[k];
        if (t > 0)
            times.push_back(t);
    }
    std::sort(times.begin(), times.end());
    for (const double t : times) {
        std::array<double, 3> p{};
        for (std::size_t k = 0; k < 3; ++k) {
            const double d = to[k] - from[k];
            const double moved = std::min(rate[k] * t, std::abs(d));
            p[k] = std::abs(d) - moved <= 1e-9 ? to[k] : from[k] + (d < 0 ? -moved : moved);
        }
        const auto& last = out.back();
        if (std::abs(p[0] - last[0]) + std::abs(p[1] - last[1]) + std::abs(p[2] - last[2]) > 1e-9)
            out.push_back(p);
    }
    if (out.size() == 1)
        out.push_back(to);
    out.back() = to;
    return out;
}

cam::Toolpath expandRapids(const cam::Toolpath& path, const lib::MachineDef& machine, RapidMode mode,
                           std::vector<std::uint32_t>* source)
{
    if (source != nullptr)
        source->clear();
    if (mode == RapidMode::Straight)
        return path;
    cam::Toolpath out = path;
    out.moves.clear();
    out.moves.reserve(path.moves.size() + path.moves.size() / 2);
    std::array<double, 3> cur{toMm(path.startX), toMm(path.startY), toMm(path.startZ)};
    for (std::size_t i = 0; i < path.moves.size(); ++i) {
        const cam::Move& m = path.moves[i];
        const auto e = endOf(m, cur);
        if (m.kind == cam::MoveKind::Rapid) {
            const auto pts = rapidPath(cur, e, machine, mode);
            for (std::size_t k = 1; k + 1 < pts.size(); ++k) {
                cam::Move c = m;
                c.x = nm(pts[k][0]);
                c.y = nm(pts[k][1]);
                c.z = nm(pts[k][2]);
                out.moves.push_back(c);
                if (source != nullptr)
                    source->push_back(static_cast<std::uint32_t>(i));
            }
        }
        out.moves.push_back(m);
        if (source != nullptr)
            source->push_back(static_cast<std::uint32_t>(i));
        cur = e;
    }
    return out;
}

} // namespace ray::api::cam_control
