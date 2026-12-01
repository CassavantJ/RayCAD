// Feature gap A3: sketch mirror, linear and circular patterns and the polygon (sketch_pattern.h), without a window:
// the copies land where they should, the solver keeps them there, an edited step dimension moves them, and a
// 24-instance pattern solves in reasonable time.
#include "sketch/sketch_pattern.h"

#include <ray_api/sketch_edit.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <set>
#include <variant>

using namespace ray;
using namespace ray::ui::sketchui;

namespace {

const FeatureId kFeature{Uuid::generate()};

SketchEntId origin()
{
    return api::sketch_edit::originIdOf(kFeature);
}

SketchEntId addPoint(sketch::Sketch& s, Vec2 p, bool construction = false)
{
    const SketchEntId id{Uuid::generate()};
    s.entities.push_back(sketch::Entity{id, sketch::Point{p}, construction});
    return id;
}

SketchEntId addEntity(sketch::Sketch& s, sketch::Entity e)
{
    e.id = SketchEntId{Uuid::generate()};
    s.entities.push_back(e);
    return e.id;
}

sketch::Sketch withBatch(sketch::Sketch s, const Batch& b)
{
    s.entities.insert(s.entities.end(), b.entities.begin(), b.entities.end());
    s.constraints.insert(s.constraints.end(), b.constraints.begin(), b.constraints.end());
    std::sort(s.entities.begin(), s.entities.end(),
              [](const sketch::Entity& x, const sketch::Entity& y) { return x.id < y.id; });
    return api::sketch_edit::withOriginIfUsed(std::move(s), kFeature);
}

sketch::SolveResult solve(const sketch::Sketch& s, double* ms = nullptr)
{
    JobContext ctx;
    const auto t0 = std::chrono::steady_clock::now();
    auto r = api::sketch_edit::makeSolver()->solve(s, ctx);
    if (ms != nullptr)
        *ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    REQUIRE(r.has_value());
    return *r;
}

bool solvedOk(const sketch::SolveResult& r)
{
    return r.status != sketch::SolveStatus::Failed && r.status != sketch::SolveStatus::Conflicting;
}

std::vector<Vec2> lonePoints(const sketch::Sketch& s)
{
    std::set<SketchEntId> used;
    for (const sketch::Entity& e : s.entities) {
        if (const auto* l = std::get_if<sketch::Line>(&e.geom)) {
            used.insert(l->a);
            used.insert(l->b);
        } else if (const auto* c = std::get_if<sketch::Circle>(&e.geom)) {
            used.insert(c->center);
        } else if (const auto* a = std::get_if<sketch::Arc>(&e.geom)) {
            used.insert({a->center, a->start, a->end});
        }
    }
    std::vector<Vec2> out;
    for (const sketch::Entity& e : s.entities) {
        if (const auto* p = std::get_if<sketch::Point>(&e.geom); p && !e.construction && used.count(e.id) == 0)
            out.push_back(p->p);
    }
    return out;
}

bool hasPointNear(const std::vector<Vec2>& pts, Vec2 q, double tol = 1e-6)
{
    for (const Vec2& p : pts) {
        if (std::hypot(p.x - q.x, p.y - q.y) < tol)
            return true;
    }
    return false;
}

} // namespace

TEST_CASE("Mirror about the Y axis keeps the copy symmetric", "[sketch][pattern]")
{
    sketch::Sketch s;
    const SketchEntId a = addPoint(s, {5, 0}), b = addPoint(s, {15, 10});
    const SketchEntId line = addEntity(s, sketch::Entity{{}, sketch::Line{a, b}, false});
    const PatternResult r = mirrorSelection(s, {line}, origin(), "y");
    REQUIRE(r.error.empty());
    const sketch::Sketch all = withBatch(s, r.batch);
    const auto solved = solve(all);
    REQUIRE(solvedOk(solved));
    std::vector<Vec2> pts;
    for (const sketch::Entity& e : solved.solved.entities) {
        if (const auto* p = std::get_if<sketch::Point>(&e.geom))
            pts.push_back(p->p);
    }
    CHECK(hasPointNear(pts, {-5, 0}));
    CHECK(hasPointNear(pts, {-15, 10}));
    // Without a construction line selected, "line" says why.
    CHECK_FALSE(mirrorSelection(s, {line}, origin(), "line").error.empty());
}

TEST_CASE("A bolt circle of 24 points is one pattern the hole feature sees", "[sketch][pattern]")
{
    sketch::Sketch s;
    const SketchEntId p = addPoint(s, {40, 0});
    const SketchEntId d = addPoint(s, {0, 0});
    // Hold the source point (the rest follows the pattern's constraints).
    sketch::Constraint fix;
    fix.id = Uuid::generate();
    fix.type = sketch::ConstraintType::Fix;
    fix.refs = {p};
    s.constraints.push_back(fix);
    (void)d;
    const PatternResult r = circularPattern(s, {p}, origin(), "origin", 24, 2 * kPi);
    REQUIRE(r.error.empty());
    sketch::Sketch all = withBatch(s, r.batch);
    double ms = 0;
    const auto solved = solve(all, &ms);
    std::printf("circular pattern of 24 points: %zu entities, %zu constraints, solve %.1f ms, status %d, dof %d\n",
                all.entities.size(), all.constraints.size(), ms, static_cast<int>(solved.status), solved.freeDof);
    REQUIRE(solvedOk(solved));
    CHECK(ms < 5000);
    const auto lone = lonePoints(solved.solved);
    for (int k = 0; k < 24; ++k) {
        const double a = k * 2 * kPi / 24;
        CHECK(hasPointNear(lone, {40 * std::cos(a), 40 * std::sin(a)}));
    }
    // The step angle is a dimension: 10 degrees instead of 15 moves the copies.
    for (sketch::Constraint& c : all.constraints) {
        if (c.type == sketch::ConstraintType::Angle)
            c.value = 10 * kPi / 180;
    }
    const auto moved = solve(all);
    REQUIRE(solvedOk(moved));
    const auto lone2 = lonePoints(moved.solved);
    CHECK(hasPointNear(lone2, {40 * std::cos(10 * kPi / 180), 40 * std::sin(10 * kPi / 180)}, 1e-5));
    CHECK(hasPointNear(lone2, {40 * std::cos(230 * kPi / 180), 40 * std::sin(230 * kPi / 180)}, 1e-5));
}

TEST_CASE("Linear and circular patterns of a rectangle and a circle", "[sketch][pattern]")
{
    sketch::Sketch s;
    const SketchEntId c0 = addPoint(s, {10, 0}), c1 = addPoint(s, {14, 0}), c2 = addPoint(s, {14, 3}),
                      c3 = addPoint(s, {10, 3});
    std::set<SketchEntId> sel;
    sel.insert(addEntity(s, sketch::Entity{{}, sketch::Line{c0, c1}, false}));
    sel.insert(addEntity(s, sketch::Entity{{}, sketch::Line{c1, c2}, false}));
    sel.insert(addEntity(s, sketch::Entity{{}, sketch::Line{c2, c3}, false}));
    sel.insert(addEntity(s, sketch::Entity{{}, sketch::Line{c3, c0}, false}));
    const SketchEntId cc = addPoint(s, {12, 8});
    sel.insert(addEntity(s, sketch::Entity{{}, sketch::Circle{cc, 1.5}, false}));

    SECTION("linear, 24 along Y")
    {
        const PatternResult r = linearPattern(s, sel, origin(), "y", 24, 12);
        REQUIRE(r.error.empty());
        const sketch::Sketch all = withBatch(s, r.batch);
        double ms = 0;
        const auto solved = solve(all, &ms);
        std::printf("linear pattern of a rectangle and circle x24: %zu entities, %zu constraints, solve %.1f ms\n",
                    all.entities.size(), all.constraints.size(), ms);
        REQUIRE(solvedOk(solved));
        CHECK(ms < 5000);
        std::vector<Vec2> pts;
        for (const sketch::Entity& e : solved.solved.entities) {
            if (const auto* p = std::get_if<sketch::Point>(&e.geom))
                pts.push_back(p->p);
        }
        CHECK(hasPointNear(pts, {14, 3 + 23 * 12}));
        CHECK(hasPointNear(pts, {12, 8 + 23 * 12}));
    }
    SECTION("circular, 6 about the origin")
    {
        const PatternResult r = circularPattern(s, sel, origin(), "origin", 6, 2 * kPi);
        REQUIRE(r.error.empty());
        const auto solved = solve(withBatch(s, r.batch));
        REQUIRE(solvedOk(solved));
        std::vector<Vec2> pts;
        for (const sketch::Entity& e : solved.solved.entities) {
            if (const auto* p = std::get_if<sketch::Point>(&e.geom))
                pts.push_back(p->p);
        }
        const double a = 2 * kPi / 6 * 2; // the third instance
        CHECK(hasPointNear(pts, {14 * std::cos(a) - 3 * std::sin(a), 14 * std::sin(a) + 3 * std::cos(a)}, 1e-6));
    }
}

TEST_CASE("A polygon is one regular shape", "[sketch][pattern]")
{
    for (const bool inscribed : {true, false}) {
        sketch::Sketch s;
        const SketchEntId c = addPoint(s, {0, 0});
        const Batch b = polygonBatch(c, {0, 0}, {10, 0}, 6, inscribed, false, 20.0);
        REQUIRE_FALSE(b.empty());
        const auto solved = solve(withBatch(s, b));
        REQUIRE(solvedOk(solved));
        CHECK(solved.freeDof == 3); // the centre and the turn (the size is dimensioned)
        std::vector<Vec2> corners;
        for (const sketch::Entity& e : solved.solved.entities) {
            if (const auto* p = std::get_if<sketch::Point>(&e.geom); p && e.id != c)
                corners.push_back(p->p);
        }
        REQUIRE(corners.size() == 6);
        const double r = inscribed ? 10 : 10 / std::cos(kPi / 6);
        for (const Vec2& q : corners)
            CHECK(std::abs(std::hypot(q.x, q.y) - r) < 1e-6);
    }
}
