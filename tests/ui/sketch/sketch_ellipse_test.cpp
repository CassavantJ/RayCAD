// The sketch ellipse (feature gap A3): the solver holds its major end on it and dimensions its minor radius, points and
// lines constrained to it land on it, the ellipse tool commits it with its major axis, and a DXF round trip keeps it.
#include "sketch/sketch_geom.h"
#include "sketch/sketch_tools.h"

#include <ray_api/sketch_edit.h>

#include <catch2/catch_test_macros.hpp>

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>

#include <cmath>
#include <variant>

using namespace ray;
using namespace ray::ui::sketchui;

namespace {

SketchEntId addPoint(sketch::Sketch& s, Vec2 p, bool construction = false)
{
    const SketchEntId id{Uuid::generate()};
    s.entities.push_back(sketch::Entity{id, sketch::Point{p}, construction});
    return id;
}

SketchEntId addEntity(sketch::Sketch& s, decltype(sketch::Entity::geom) g, bool construction = false)
{
    const SketchEntId id{Uuid::generate()};
    s.entities.push_back(sketch::Entity{id, std::move(g), construction});
    return id;
}

void constrain(sketch::Sketch& s, sketch::ConstraintType t, std::vector<SketchEntId> refs, double v = 0)
{
    sketch::Constraint c;
    c.id = Uuid::generate();
    c.type = t;
    c.refs = std::move(refs);
    c.value = v;
    s.constraints.push_back(std::move(c));
}

sketch::SolveResult solve(const sketch::Sketch& s)
{
    JobContext ctx;
    auto r = api::sketch_edit::makeSolver()->solve(s, ctx);
    REQUIRE(r.has_value());
    return *r;
}

const sketch::Entity& entity(const sketch::Sketch& s, const SketchEntId& id)
{
    for (const sketch::Entity& e : s.entities) {
        if (e.id == id)
            return e;
    }
    FAIL("no entity");
    return s.entities.front();
}

Vec2 pointOf(const sketch::Sketch& s, const SketchEntId& id)
{
    return std::get<sketch::Point>(entity(s, id).geom).p;
}

// (x/a)^2 + (y/b)^2 in the ellipse's own frame.
double onEllipse(Vec2 c, Vec2 m, double b, Vec2 p)
{
    const double a = std::hypot(m.x - c.x, m.y - c.y);
    const Vec2 ux{(m.x - c.x) / a, (m.y - c.y) / a};
    const Vec2 d{p.x - c.x, p.y - c.y};
    const double x = d.x * ux.x + d.y * ux.y;
    const double y = -d.x * ux.y + d.y * ux.x;
    return (x / a) * (x / a) + (y / b) * (y / b);
}

} // namespace

TEST_CASE("An ellipse solves: five freedoms, its minor radius dimensioned, a point and a line on it",
          "[sketch][ellipse]")
{
    sketch::Sketch s;
    const SketchEntId c = addPoint(s, {0, 0});
    const SketchEntId m = addPoint(s, {20, 0}, true);
    const SketchEntId el = addEntity(s, sketch::Ellipse{c, m, 10});
    {
        const auto free = solve(s);
        CHECK(free.status == sketch::SolveStatus::UnderConstrained);
        CHECK(free.freeDof == 5);
    }
    // Held: centre fixed, the major end on +X at 30, the minor radius 12.
    constrain(s, sketch::ConstraintType::Fix, {c});
    constrain(s, sketch::ConstraintType::DistanceX, {c, m}, 30);
    constrain(s, sketch::ConstraintType::DistanceY, {c, m}, 0);
    constrain(s, sketch::ConstraintType::Radius, {el}, 12);
    // A point on it, near the top; a line tangent to it, near the right.
    const SketchEntId p = addPoint(s, {5, 9});
    constrain(s, sketch::ConstraintType::PointOnCurve, {p, el});
    const SketchEntId la = addPoint(s, {31, -10}), lb = addPoint(s, {29, 10});
    const SketchEntId line = addEntity(s, sketch::Line{la, lb});
    constrain(s, sketch::ConstraintType::Tangent, {line, el});
    const auto r = solve(s);
    REQUIRE(r.status != sketch::SolveStatus::Failed);
    REQUIRE(r.status != sketch::SolveStatus::Conflicting);
    const Vec2 cc = pointOf(r.solved, c), mm = pointOf(r.solved, m);
    CHECK(std::abs(mm.x - 30) < 1e-6);
    CHECK(std::abs(mm.y) < 1e-6);
    CHECK(std::abs(std::get<sketch::Ellipse>(entity(r.solved, el).geom).minorRadius - 12) < 1e-6);
    CHECK(std::abs(onEllipse(cc, mm, 12, pointOf(r.solved, p)) - 1) < 1e-6);
    // The tangent line touches it once: its distance from the centre along its normal equals the support function.
    const Vec2 a = pointOf(r.solved, la), b = pointOf(r.solved, lb);
    const Vec2 dir{(b.x - a.x) / std::hypot(b.x - a.x, b.y - a.y), (b.y - a.y) / std::hypot(b.x - a.x, b.y - a.y)};
    const Vec2 n{-dir.y, dir.x};
    const double dist = std::abs((a.x - cc.x) * n.x + (a.y - cc.y) * n.y);
    const double support = std::sqrt(30 * 30 * n.x * n.x + 12 * 12 * n.y * n.y);
    CHECK(std::abs(dist - support) < 1e-6);
}

TEST_CASE("The ellipse tool commits an ellipse with its major axis as a construction line", "[sketch][ellipse]")
{
    const sketch::Sketch model;
    const SketchView view(model);
    ToolEngine engine;
    engine.setKind(ToolKind::Ellipse);
    engine.hover(view, {10, 10}, 0.01, false);
    CHECK(engine.click(view).kind == Action::Kind::None);
    engine.hover(view, {35, 10}, 0.01, false);
    CHECK(engine.click(view).kind == Action::Kind::None);
    engine.hover(view, {15, 18}, 0.01, false);
    const Action a = engine.click(view);
    REQUIRE(a.kind == Action::Kind::Add);
    const sketch::Ellipse* el = nullptr;
    int axes = 0;
    for (const sketch::Entity& e : a.batch.entities) {
        if (const auto* x = std::get_if<sketch::Ellipse>(&e.geom))
            el = x;
        if (std::holds_alternative<sketch::Line>(e.geom) && e.construction)
            ++axes;
    }
    REQUIRE(el != nullptr);
    CHECK(axes == 1);
    CHECK(std::abs(el->minorRadius - 8) < 1e-9);
    // It solves as drawn.
    sketch::Sketch s;
    s.entities = a.batch.entities;
    s.constraints = a.batch.constraints;
    const auto r = solve(s);
    CHECK(r.status != sketch::SolveStatus::Failed);
    CHECK(r.status != sketch::SolveStatus::Conflicting);
}

TEST_CASE("An ellipse goes out to DXF and comes back an ellipse", "[sketch][ellipse][dxf]")
{
    sketch::Sketch s;
    const SketchEntId c = addPoint(s, {5, -3});
    const SketchEntId m = addPoint(s, {5 + 16 * std::cos(0.5), -3 + 16 * std::sin(0.5)}, true);
    addEntity(s, sketch::Ellipse{c, m, 6});
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string path = QDir(dir.path()).filePath(QStringLiteral("ellipse.dxf")).toStdString();
    REQUIRE(sketch::exportDxf(path, s, UnitSystem::Metric));
    const auto read = api::sketch_edit::readDxf(path, UnitSystem::Metric, true);
    REQUIRE(read);
    const sketch::Ellipse* el = nullptr;
    for (const sketch::Entity& e : read->sketch.entities) {
        if (const auto* x = std::get_if<sketch::Ellipse>(&e.geom))
            el = x;
    }
    REQUIRE(el != nullptr);
    CHECK(std::abs(el->minorRadius - 6) < 1e-6);
    const Vec2 cc = pointOf(read->sketch, el->center), mm = pointOf(read->sketch, el->majorEnd);
    CHECK(std::abs(cc.x - 5) < 1e-6);
    CHECK(std::abs(cc.y + 3) < 1e-6);
    CHECK(std::abs(std::hypot(mm.x - cc.x, mm.y - cc.y) - 16) < 1e-6);
    CHECK(std::abs(std::atan2(mm.y - cc.y, mm.x - cc.x) - 0.5) < 1e-6);
}

TEST_CASE("An elliptical arc solves with seven freedoms and goes through DXF", "[sketch][ellipse][dxf]")
{
    sketch::Sketch s;
    const SketchEntId c = addPoint(s, {0, 0});
    const SketchEntId m = addPoint(s, {20, 0}, true);
    const SketchEntId a = addPoint(s, {0, -10});
    const SketchEntId b = addPoint(s, {20 * std::cos(0.5), 10 * std::sin(0.5)});
    addEntity(s, sketch::EllipseArc{c, m, a, b, 10, true});
    const auto r = solve(s);
    CHECK(r.status == sketch::SolveStatus::UnderConstrained);
    CHECK(r.freeDof == 7);
    CHECK(std::abs(pointOf(r.solved, b).x - 20 * std::cos(0.5)) < 1e-9);
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string path = QDir(dir.path()).filePath(QStringLiteral("arc.dxf")).toStdString();
    REQUIRE(sketch::exportDxf(path, s, UnitSystem::Metric));
    const auto read = api::sketch_edit::readDxf(path, UnitSystem::Metric, true);
    REQUIRE(read);
    const sketch::EllipseArc* arc = nullptr;
    for (const sketch::Entity& e : read->sketch.entities) {
        if (const auto* x = std::get_if<sketch::EllipseArc>(&e.geom))
            arc = x;
    }
    REQUIRE(arc != nullptr);
    CHECK(std::abs(arc->minorRadius - 10) < 1e-6);
    const Vec2 st = pointOf(read->sketch, arc->start), en = pointOf(read->sketch, arc->end);
    // Counter-clockwise from (0, -10) to the end, as written (or the same arc the other way round).
    const Vec2 from = arc->ccw ? st : en, to = arc->ccw ? en : st;
    CHECK(std::abs(from.x) < 1e-6);
    CHECK(std::abs(from.y + 10) < 1e-6);
    CHECK(std::abs(to.x - 20 * std::cos(0.5)) < 1e-6);
    CHECK(std::abs(to.y - 10 * std::sin(0.5)) < 1e-6);
}
