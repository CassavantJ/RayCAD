// The geometry of dimensions (dimgeom.h).
#include "dimgeom.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ray::drawing::dimgeom {
namespace {

constexpr double kPi = std::numbers::pi;

tl::unexpected<Error> invalid(std::string what)
{
    return tl::unexpected(Error{ErrorCode::InvalidArgument, std::move(what), {}});
}

Vec2 sub(Vec2 a, Vec2 b)
{
    return {a.x - b.x, a.y - b.y};
}
double dot(Vec2 a, Vec2 b)
{
    return a.x * b.x + a.y * b.y;
}
double cross(Vec2 a, Vec2 b)
{
    return a.x * b.y - a.y * b.x;
}
double len(Vec2 a)
{
    return std::hypot(a.x, a.y);
}
Vec2 unit(Vec2 a)
{
    const double n = len(a);
    return n > 0 ? Vec2{a.x / n, a.y / n} : Vec2{1, 0};
}

// Square to an axis within 1e-6 of its length.
bool squareTo(const RefGeom& line, bool x)
{
    const Vec2 d = sub(line.b, line.a);
    return std::abs(x ? d.x : d.y) <= 1e-6 * std::max(1.0, len(d));
}

Vec2 nearestEnd(const RefGeom& line, Vec2 to)
{
    return len(sub(line.a, to)) <= len(sub(line.b, to)) ? line.a : line.b;
}

// A point-like reference: a point, or a circle's centre.
std::optional<Vec2> pointOf(const RefGeom& g)
{
    if (g.kind == RefGeom::Kind::Point) {
        return g.p;
    }
    if (g.kind == RefGeom::Kind::Circle) {
        return g.centre;
    }
    return std::nullopt;
}

Vec2 nearestOnSegment(Vec2 a, Vec2 b, Vec2 p)
{
    const Vec2 d = sub(b, a);
    const double l2 = dot(d, d);
    const double t = l2 > 0 ? std::clamp(dot(sub(p, a), d) / l2, 0.0, 1.0) : 0.0;
    return {a.x + t * d.x, a.y + t * d.y};
}

double angleOf(Vec2 v)
{
    return std::atan2(v.y, v.x);
}
double wrap(double a)
{
    a = std::fmod(a, 2 * kPi);
    return a < 0 ? a + 2 * kPi : a;
}

} // namespace

Result<double> coordinate(const RefGeom& g, bool x)
{
    if (auto p = pointOf(g)) {
        return x ? p->x : p->y;
    }
    if (g.kind == RefGeom::Kind::Line) {
        if (!squareTo(g, x)) {
            return invalid(x ? "A line measured horizontally must be vertical in the view"
                             : "A line measured vertically must be horizontal in the view");
        }
        return x ? (g.a.x + g.b.x) / 2 : (g.a.y + g.b.y) / 2;
    }
    return invalid("A dimension needs points, lines, circles or arcs");
}

Result<LinearGeom> edgeLength(const RefGeom& g, LinearDir dir, Vec2)
{
    if (g.kind != RefGeom::Kind::Line) {
        return invalid("A length needs a line edge (or two references)");
    }
    LinearGeom out;
    out.p1 = g.a;
    out.p2 = g.b;
    const Vec2 d = sub(g.b, g.a);
    if (dir == LinearDir::Horizontal) {
        out.u = {1, 0};
        out.value = std::abs(d.x);
    } else if (dir == LinearDir::Vertical) {
        out.u = {0, 1};
        out.value = std::abs(d.y);
    } else {
        out.u = unit(d);
        out.value = len(d);
    }
    if (!(out.value > 1e-9)) {
        return invalid("The line has no length in that direction");
    }
    return out;
}

Result<LinearGeom> linearPair(const RefGeom& g1, const RefGeom& g2, LinearDir dir, Vec2 textAt)
{
    for (const RefGeom* g : {&g1, &g2}) {
        if (g->kind != RefGeom::Kind::Point && g->kind != RefGeom::Kind::Circle && g->kind != RefGeom::Kind::Line) {
            return invalid("A distance needs points, lines, circles or arcs");
        }
    }
    auto origin = [&](const RefGeom& g) {
        if (auto p = pointOf(g)) {
            return *p;
        }
        return nearestEnd(g, textAt);
    };
    LinearGeom out;
    out.p1 = origin(g1);
    out.p2 = origin(g2);
    if (dir != LinearDir::Aligned) {
        const bool x = dir == LinearDir::Horizontal;
        auto c1 = coordinate(g1, x);
        if (!c1) {
            return tl::unexpected(c1.error());
        }
        auto c2 = coordinate(g2, x);
        if (!c2) {
            return tl::unexpected(c2.error());
        }
        out.u = x ? Vec2{1, 0} : Vec2{0, 1};
        out.value = std::abs(*c2 - *c1);
        return out;
    }
    const bool line1 = g1.kind == RefGeom::Kind::Line, line2 = g2.kind == RefGeom::Kind::Line;
    if (!line1 && !line2) {
        const Vec2 d = sub(out.p2, out.p1);
        out.value = len(d);
        if (!(out.value > 1e-9)) {
            return invalid("The two points are the same");
        }
        out.u = unit(d);
        return out;
    }
    // A line and a point, or two parallel lines: square to the (first) line.
    const RefGeom& line = line1 ? g1 : g2;
    const RefGeom& other = line1 ? g2 : g1;
    const Vec2 t = unit(sub(line.b, line.a));
    if (line1 && line2) {
        const Vec2 t2 = unit(sub(g2.b, g2.a));
        if (std::abs(cross(t, t2)) > 1e-6) {
            return invalid("An aligned distance between lines needs parallel lines");
        }
    }
    const Vec2 n{-t.y, t.x};
    const Vec2 q = other.kind == RefGeom::Kind::Line ? other.a : *pointOf(other);
    const double d = dot(sub(q, line.a), n);
    out.value = std::abs(d);
    if (!(out.value > 1e-9)) {
        return invalid("The references are in line");
    }
    out.u = d >= 0 ? n : Vec2{-n.x, -n.y};
    if (!line1) {
        out.u = {-out.u.x, -out.u.y};
    }
    return out;
}

Result<Sector> angleSector(const RefGeom& g1, const RefGeom& g2, Vec2 textAt)
{
    if (g1.kind != RefGeom::Kind::Line || g2.kind != RefGeom::Kind::Line) {
        return invalid("An angle needs two line edges");
    }
    const Vec2 d1 = unit(sub(g1.b, g1.a)), d2 = unit(sub(g2.b, g2.a));
    const double c = cross(d1, d2);
    if (std::abs(c) < 1e-9) {
        return invalid("The lines are parallel");
    }
    // The crossing of the two lines.
    const double t = cross(sub(g2.a, g1.a), d2) / c;
    Sector out;
    out.centre = {g1.a.x + t * d1.x, g1.a.y + t * d1.y};
    Vec2 w = sub(textAt, out.centre);
    if (!(len(w) > 1e-12)) {
        w = {d1.x + d2.x, d1.y + d2.y};
    }
    const double aw = angleOf(w);
    const Vec2 rays[4][2] = {{d1, d2}, {d2, {-d1.x, -d1.y}}, {{-d1.x, -d1.y}, {-d2.x, -d2.y}}, {{-d2.x, -d2.y}, d1}};
    for (const auto& r : rays) {
        double start = angleOf(r[0]);
        double sweep = wrap(angleOf(r[1]) - start);
        if (sweep > kPi) {
            start = angleOf(r[1]);
            sweep = 2 * kPi - sweep;
        }
        if (wrap(aw - start) <= sweep + 1e-12) {
            out.start = start;
            out.sweep = sweep;
            return out;
        }
    }
    out.start = angleOf(d1);
    out.sweep = std::acos(std::clamp(dot(d1, d2), -1.0, 1.0));
    return out;
}

Vec2 nearestOn(const RefGeom& g, Vec2 to)
{
    switch (g.kind) {
    case RefGeom::Kind::Point:
    case RefGeom::Kind::Free:
        return g.p;
    case RefGeom::Kind::Line:
        return nearestOnSegment(g.a, g.b, to);
    case RefGeom::Kind::Circle:
        if (g.endOn && g.whole) {
            const Vec2 d = unit(sub(to, g.centre));
            return {g.centre.x + g.radius * d.x, g.centre.y + g.radius * d.y};
        }
        [[fallthrough]];
    case RefGeom::Kind::Curve: {
        if (g.pts.empty()) {
            return g.centre;
        }
        Vec2 best = g.pts[0];
        double bestD = len(sub(best, to));
        for (std::size_t i = 0; i + 1 < g.pts.size(); ++i) {
            const Vec2 q = nearestOnSegment(g.pts[i], g.pts[i + 1], to);
            if (len(sub(q, to)) < bestD) {
                bestD = len(sub(q, to));
                best = q;
            }
        }
        return best;
    }
    case RefGeom::Kind::None:
        break;
    }
    return to;
}

} // namespace ray::drawing::dimgeom
