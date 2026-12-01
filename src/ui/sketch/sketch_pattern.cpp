#include "sketch_pattern.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <type_traits>
#include <variant>

namespace ray::ui::sketchui {

namespace {

using sketch::ConstraintType;

constexpr double kEps = 1e-9;

SketchEntId freshId()
{
    return SketchEntId{Uuid::generate()};
}

struct Builder {
    Batch b;
    SketchEntId point(Vec2 p, bool construction)
    {
        const SketchEntId id = freshId();
        b.entities.push_back(sketch::Entity{id, sketch::Point{p}, construction});
        return id;
    }
    SketchEntId line(const SketchEntId& from, const SketchEntId& to, bool construction = true)
    {
        const SketchEntId id = freshId();
        b.entities.push_back(sketch::Entity{id, sketch::Line{from, to}, construction});
        return id;
    }
    SketchEntId circle(const SketchEntId& center, double r, bool construction)
    {
        const SketchEntId id = freshId();
        b.entities.push_back(sketch::Entity{id, sketch::Circle{center, r}, construction});
        return id;
    }
    void constraint(ConstraintType type, std::vector<SketchEntId> refs, double value = 0)
    {
        sketch::Constraint c;
        c.id = Uuid::generate();
        c.type = type;
        c.refs = std::move(refs);
        c.value = value;
        b.constraints.push_back(std::move(c));
    }
};

std::vector<SketchEntId> refsOf(const sketch::Entity& e)
{
    std::vector<SketchEntId> out;
    std::visit(
        [&](const auto& g) {
            using T = std::decay_t<decltype(g)>;
            if constexpr (std::is_same_v<T, sketch::Line> || std::is_same_v<T, sketch::Slot>) {
                out = {g.a, g.b};
            } else if constexpr (std::is_same_v<T, sketch::Arc>) {
                out = {g.center, g.start, g.end};
            } else if constexpr (std::is_same_v<T, sketch::Circle>) {
                out = {g.center};
            } else if constexpr (std::is_same_v<T, sketch::Ellipse>) {
                out = {g.center, g.majorEnd};
            } else if constexpr (std::is_same_v<T, sketch::EllipseArc>) {
                out = {g.center, g.majorEnd, g.start, g.end};
            } else if constexpr (std::is_same_v<T, sketch::Spline>) {
                out = g.controlPoints;
            }
        },
        e.geom);
    return out;
}

// What a selection copies: its points (with every point its curves use) and its curves.
struct Source {
    std::map<SketchEntId, Vec2> pos; // every point of the model
    std::map<SketchEntId, bool> construction;
    std::set<SketchEntId> usedByCurves; // by any curve of the model
    std::vector<SketchEntId> points;    // to copy, in model order
    std::vector<const sketch::Entity*> curves;

    // A point no curve uses that is not construction: what the hole feature drills at.
    bool lone(const SketchEntId& id) const
    {
        const auto it = construction.find(id);
        return it != construction.end() && !it->second && usedByCurves.count(id) == 0;
    }
};

Source collect(const sketch::Sketch& model, const std::set<SketchEntId>& selection, const std::set<SketchEntId>& skip,
               const SketchEntId& origin)
{
    Source s;
    s.pos[origin] = Vec2{0, 0};
    s.construction[origin] = true;
    for (const sketch::Entity& e : model.entities) {
        if (const auto* p = std::get_if<sketch::Point>(&e.geom)) {
            s.pos[e.id] = p->p;
            s.construction[e.id] = e.construction;
        } else {
            for (const SketchEntId& r : refsOf(e))
                s.usedByCurves.insert(r);
        }
    }
    std::set<SketchEntId> want;
    for (const sketch::Entity& e : model.entities) {
        if (selection.count(e.id) == 0 || skip.count(e.id) != 0)
            continue;
        if (std::holds_alternative<sketch::Point>(e.geom)) {
            want.insert(e.id);
        } else {
            s.curves.push_back(&e);
            for (const SketchEntId& r : refsOf(e))
                want.insert(r);
        }
    }
    for (const sketch::Entity& e : model.entities) {
        if (std::holds_alternative<sketch::Point>(e.geom) && want.count(e.id) != 0)
            s.points.push_back(e.id);
    }
    if (want.count(origin) != 0 && std::find(s.points.begin(), s.points.end(), origin) == s.points.end())
        s.points.push_back(origin); // a selected curve that starts at the origin (not stored yet)
    return s;
}

// The one selected construction entity of type T (a line or a point), or none when there is not exactly one.
template <typename T>
std::optional<SketchEntId> selectedConstruction(const sketch::Sketch& model, const std::set<SketchEntId>& selection)
{
    std::optional<SketchEntId> found;
    for (const sketch::Entity& e : model.entities) {
        if (selection.count(e.id) != 0 && e.construction && std::holds_alternative<T>(e.geom)) {
            if (found)
                return std::nullopt;
            found = e.id;
        }
    }
    return found;
}

const sketch::Line* lineOf(const sketch::Sketch& model, const SketchEntId& id)
{
    for (const sketch::Entity& e : model.entities) {
        if (e.id == id)
            return std::get_if<sketch::Line>(&e.geom);
    }
    return nullptr;
}

// The copies of the source's curves on the copied points (`ids`: source point -> copy; missing: the same point).
// A mirrored arc runs the other way round. A copied circle is Equal to its source (its radius is not held by points).
void copyCurves(Builder& B, const Source& s, const std::map<SketchEntId, SketchEntId>& ids, bool mirrored)
{
    const auto m = [&](const SketchEntId& id) {
        const auto it = ids.find(id);
        return it == ids.end() ? id : it->second;
    };
    for (const sketch::Entity* e : s.curves) {
        sketch::Entity copy = *e;
        copy.id = freshId();
        bool circle = false;
        std::visit(
            [&](auto& g) {
                using T = std::decay_t<decltype(g)>;
                if constexpr (std::is_same_v<T, sketch::Line> || std::is_same_v<T, sketch::Slot>) {
                    g.a = m(g.a);
                    g.b = m(g.b);
                } else if constexpr (std::is_same_v<T, sketch::Arc>) {
                    g.center = m(g.center);
                    g.start = m(g.start);
                    g.end = m(g.end);
                    if (mirrored)
                        g.ccw = !g.ccw;
                } else if constexpr (std::is_same_v<T, sketch::Circle>) {
                    g.center = m(g.center);
                    circle = true;
                } else if constexpr (std::is_same_v<T, sketch::Ellipse>) {
                    g.center = m(g.center);
                    g.majorEnd = m(g.majorEnd);
                    circle = true; // its minor radius: Equal to the source's
                } else if constexpr (std::is_same_v<T, sketch::EllipseArc>) {
                    g.center = m(g.center);
                    g.majorEnd = m(g.majorEnd);
                    g.start = m(g.start);
                    g.end = m(g.end);
                    if (mirrored)
                        g.ccw = !g.ccw;
                    circle = true;
                } else if constexpr (std::is_same_v<T, sketch::Spline>) {
                    for (SketchEntId& p : g.controlPoints)
                        p = m(p);
                }
            },
            copy.geom);
        B.b.entities.push_back(copy);
        if (circle)
            B.constraint(ConstraintType::Equal, {copy.id, e->id});
    }
}

// Where a construction line meets point `id` (at p): the point itself, or for a lone point a construction point
// Coincident to it, so the point stays lone (the hole feature skips the ends of curves).
SketchEntId anchor(Builder& B, const Source& s, const SketchEntId& source, const SketchEntId& id, Vec2 p)
{
    if (!s.lone(source))
        return id;
    const SketchEntId a = B.point(p, true);
    B.constraint(ConstraintType::Coincident, {a, id});
    return a;
}

Vec2 reflect(Vec2 p, Vec2 a, Vec2 b)
{
    const Vec2 u = unit(sub(b, a));
    const Vec2 d = sub(p, a);
    const Vec2 along = mul(u, dot(d, u));
    return add(a, sub(along, sub(d, along)));
}

Vec2 rotate(Vec2 p, Vec2 c, double angle)
{
    const Vec2 d = sub(p, c);
    const double cs = std::cos(angle), sn = std::sin(angle);
    return add(c, Vec2{d.x * cs - d.y * sn, d.x * sn + d.y * cs});
}

PatternResult failed(std::string why)
{
    PatternResult r;
    r.error = std::move(why);
    return r;
}

} // namespace

PatternResult mirrorSelection(const sketch::Sketch& model, const std::set<SketchEntId>& selection,
                              const SketchEntId& origin, const std::string& axis)
{
    std::set<SketchEntId> skip{origin};
    std::optional<SketchEntId> axisLine;
    if (axis == "line") {
        axisLine = selectedConstruction<sketch::Line>(model, selection);
        if (!axisLine)
            return failed("Select one construction line to mirror about, or mirror about the X or Y axis");
        skip.insert(*axisLine);
    }
    const Source s = collect(model, selection, skip, origin);
    if (s.points.empty())
        return failed("Select the geometry to mirror");
    Builder B;
    Vec2 a0{0, 0}, a1{0, 0};
    SketchEntId axisId;
    if (axisLine) {
        const sketch::Line* l = lineOf(model, *axisLine);
        a0 = s.pos.at(l->a);
        a1 = s.pos.at(l->b);
        axisId = *axisLine;
    } else {
        // The origin's axis as a construction line: from the origin to a fixed point on the axis.
        double extent = 10;
        for (const SketchEntId& p : s.points)
            extent = std::max(extent, std::max(std::abs(s.pos.at(p).x), std::abs(s.pos.at(p).y)) + 10);
        a1 = axis == "y" ? Vec2{0, extent} : Vec2{extent, 0};
        const SketchEntId end = B.point(a1, true);
        axisId = B.line(origin, end, true);
        B.constraint(ConstraintType::Fix, {end});
    }
    if (distance(a0, a1) < kEps)
        return failed("The mirror line has no length");
    std::map<SketchEntId, SketchEntId> ids;
    for (const SketchEntId& p : s.points) {
        const Vec2 q = s.pos.at(p);
        const Vec2 m = reflect(q, a0, a1);
        if (distance(q, m) < kEps)
            continue; // on the axis: its own mirror image
        ids[p] = B.point(m, s.construction.at(p));
        B.constraint(ConstraintType::Symmetric, {p, ids[p], axisId});
    }
    copyCurves(B, s, ids, true);
    PatternResult r;
    r.batch = std::move(B.b);
    r.label = "Mirror";
    return r;
}

PatternResult linearPattern(const sketch::Sketch& model, const std::set<SketchEntId>& selection,
                            const SketchEntId& origin, const std::string& direction, int count, double spacingMm)
{
    if (count < 2)
        return failed("A pattern has at least 2 instances");
    if (!(spacingMm > kEps))
        return failed("The spacing must be more than 0");
    std::set<SketchEntId> skip{origin};
    std::optional<SketchEntId> dirLine;
    if (direction == "line") {
        dirLine = selectedConstruction<sketch::Line>(model, selection);
        if (!dirLine)
            return failed("Select one construction line for the direction, or pattern along X or Y");
        skip.insert(*dirLine);
    }
    const Source s = collect(model, selection, skip, origin);
    if (s.points.empty())
        return failed("Select the geometry to pattern");
    Vec2 u{1, 0};
    if (direction == "y") {
        u = {0, 1};
    } else if (dirLine) {
        const sketch::Line* l = lineOf(model, *dirLine);
        u = unit(sub(s.pos.at(l->b), s.pos.at(l->a)));
        if (length(u) < 0.5)
            return failed("The direction line has no length");
    }
    const auto at = [&](const SketchEntId& p, int k) {
        return add(s.pos.at(p), mul(u, k * spacingMm));
    };

    Builder B;
    std::vector<std::map<SketchEntId, SketchEntId>> ids(static_cast<std::size_t>(count));
    for (const SketchEntId& p : s.points)
        ids[0][p] = p;
    for (int k = 1; k < count; ++k) {
        for (const SketchEntId& p : s.points)
            ids[k][p] = B.point(at(p, k), s.construction.at(p));
    }
    const SketchEntId q = s.points.front();
    // The step: its direction and the spacing (the dimension to edit).
    const SketchEntId stepFrom = anchor(B, s, q, q, at(q, 0));
    const SketchEntId stepTo = anchor(B, s, q, ids[1][q], at(q, 1));
    const SketchEntId step = B.line(stepFrom, stepTo, true);
    if (direction == "y")
        B.constraint(ConstraintType::Vertical, {step});
    else if (dirLine)
        B.constraint(ConstraintType::Parallel, {step, *dirLine});
    else
        B.constraint(ConstraintType::Horizontal, {step});
    B.constraint(ConstraintType::Distance, {step}, spacingMm);
    for (int k = 2; k < count; ++k)
        B.constraint(ConstraintType::Symmetric, {ids[k - 2][q], ids[k][q], ids[k - 1][q]});
    // Every other point keeps its offset from q: a parallelogram (both diagonals share their midpoint).
    for (const SketchEntId& p : s.points) {
        if (p == q)
            continue;
        for (int k = 1; k < count; ++k) {
            const SketchEntId m = B.point(mul(add(at(p, k - 1), at(q, k)), 0.5), true);
            B.constraint(ConstraintType::Symmetric, {ids[k - 1][p], ids[k][q], m});
            B.constraint(ConstraintType::Symmetric, {ids[k - 1][q], ids[k][p], m});
        }
    }
    for (int k = 1; k < count; ++k)
        copyCurves(B, s, ids[k], false);
    PatternResult r;
    r.batch = std::move(B.b);
    r.label = "Linear Pattern";
    return r;
}

PatternResult circularPattern(const sketch::Sketch& model, const std::set<SketchEntId>& selection,
                              const SketchEntId& origin, const std::string& center, int count, double totalAngle)
{
    if (count < 2)
        return failed("A pattern has at least 2 instances");
    if (!(totalAngle > kEps) || totalAngle > 2 * kPi + kEps)
        return failed("The angle must be more than 0 and at most 360 degrees");
    std::set<SketchEntId> skip{origin};
    SketchEntId cId = origin;
    if (center == "point") {
        const auto cp = selectedConstruction<sketch::Point>(model, selection);
        if (!cp)
            return failed("Select one construction point as the centre, or turn about the origin");
        cId = *cp;
        skip.insert(*cp);
    }
    const Source s = collect(model, selection, skip, origin);
    if (s.points.empty())
        return failed("Select the geometry to pattern");
    const Vec2 c = s.pos.at(cId);
    const bool full = std::abs(totalAngle - 2 * kPi) < 1e-9;
    const double step = full ? totalAngle / count : totalAngle / (count - 1);
    SketchEntId q = s.points.front();
    for (const SketchEntId& p : s.points) {
        if (distance(s.pos.at(p), c) > distance(s.pos.at(q), c))
            q = p;
    }
    if (distance(s.pos.at(q), c) < kEps)
        return failed("Everything selected lies on the centre");
    const auto at = [&](const SketchEntId& p, int k) {
        return rotate(s.pos.at(p), c, k * step);
    };
    const auto onCenter = [&](const SketchEntId& p) {
        return distance(s.pos.at(p), c) < kEps;
    };

    Builder B;
    std::vector<std::map<SketchEntId, SketchEntId>> ids(static_cast<std::size_t>(count));
    for (const SketchEntId& p : s.points)
        ids[0][p] = p;
    for (int k = 1; k < count; ++k) {
        for (const SketchEntId& p : s.points) {
            if (onCenter(p))
                ids[k][p] = p == cId ? cId : p; // on the centre: its own copy
            else
                ids[k][p] = B.point(at(p, k), s.construction.at(p));
        }
    }
    // The radial lines to q's copies: the first two Equal at the step angle (the dimension to edit); each further
    // copy the mirror image of the one two steps back about the radial line between.
    std::vector<SketchEntId> radial(static_cast<std::size_t>(count));
    for (int k = 0; k < count; ++k)
        radial[k] = B.line(cId, anchor(B, s, q, ids[k][q], at(q, k)), true);
    B.constraint(ConstraintType::Equal, {radial[1], radial[0]});
    B.constraint(ConstraintType::Angle, {radial[0], radial[1]}, step);
    for (int k = 2; k < count; ++k)
        B.constraint(ConstraintType::Symmetric, {ids[k - 2][q], ids[k][q], radial[k - 1]});
    // The other points turn with q: a turn is two mirror images, about lines at half the angle apart.
    const bool halfTurn = std::abs(step - kPi) < 1e-9;
    std::optional<SketchEntId> bisector;
    for (const SketchEntId& p : s.points) {
        if (p == q || onCenter(p))
            continue;
        if (halfTurn) { // only 2 instances: the copy is the point's image through the centre
            B.constraint(ConstraintType::Symmetric, {p, ids[1][p], cId});
            continue;
        }
        if (!bisector) {
            const SketchEntId m = B.point(mul(add(at(q, 0), at(q, 1)), 0.5), true);
            B.constraint(ConstraintType::Symmetric, {q, ids[1][q], m});
            bisector = B.line(cId, m, true);
        }
        const SketchEntId t1 = B.point(reflect(at(p, 0), c, at(q, 0)), true);
        B.constraint(ConstraintType::Symmetric, {p, t1, radial[0]});
        B.constraint(ConstraintType::Symmetric, {t1, ids[1][p], *bisector});
        for (int k = 2; k < count; ++k) {
            const SketchEntId t = B.point(reflect(at(p, k - 2), c, at(q, k - 1)), true);
            B.constraint(ConstraintType::Symmetric, {ids[k - 2][p], t, radial[k - 1]});
            B.constraint(ConstraintType::Symmetric, {t, ids[k][p], radial[k]});
        }
    }
    for (int k = 1; k < count; ++k)
        copyCurves(B, s, ids[k], false);
    PatternResult r;
    r.batch = std::move(B.b);
    r.label = "Circular Pattern";
    return r;
}

namespace {

std::vector<Vec2> polygonCorners(Vec2 center, Vec2 at, int sides, bool inscribed)
{
    std::vector<Vec2> out;
    if (sides < 3)
        return out;
    const double d = distance(center, at);
    const double a = angleOf(sub(at, center));
    const double r = inscribed ? d : d / std::cos(kPi / sides);
    const double a0 = inscribed ? a : a - kPi / sides;
    for (int i = 0; i < sides; ++i)
        out.push_back(polar(center, r, a0 + i * 2 * kPi / sides));
    return out;
}

} // namespace

std::vector<Vec2> polygonOutline(Vec2 center, Vec2 at, int sides, bool inscribed)
{
    std::vector<Vec2> out = polygonCorners(center, at, sides, inscribed);
    if (!out.empty())
        out.push_back(out.front());
    return out;
}

Batch polygonBatch(const SketchEntId& centerId, Vec2 center, Vec2 at, int sides, bool inscribed, bool construction,
                   std::optional<double> diameter)
{
    const std::vector<Vec2> corners = polygonCorners(center, at, sides, inscribed);
    const double d = distance(center, at);
    if (corners.empty() || d < kEps)
        return {};
    Builder B;
    const SketchEntId outer = B.circle(centerId, distance(center, corners.front()), true);
    std::vector<SketchEntId> v, sidesIds;
    for (const Vec2& p : corners)
        v.push_back(B.point(p, construction));
    for (int i = 0; i < sides; ++i)
        sidesIds.push_back(B.line(v[i], v[(i + 1) % sides], construction));
    for (const SketchEntId& p : v)
        B.constraint(ConstraintType::PointOnCurve, {p, outer});
    for (int i = 1; i < sides; ++i)
        B.constraint(ConstraintType::Equal, {sidesIds[i], sidesIds[0]});
    SketchEntId sized = outer;
    if (!inscribed) {
        sized = B.circle(centerId, d, true);
        B.constraint(ConstraintType::Tangent, {sidesIds[0], sized});
    }
    if (diameter && *diameter > 0)
        B.constraint(ConstraintType::Diameter, {sized}, *diameter);
    return std::move(B.b);
}

} // namespace ray::ui::sketchui
