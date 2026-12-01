// More sketch tools, without a window: the three-point arc, the chamfer tool's command, the centre-point and arc
// slots (and that they solve in PlaneGCS), and sketch text (sketch_text.h: closed contours, exact Bezier pieces).
#include "sketch/sketch_geom.h"
#include "sketch/sketch_text.h"
#include "sketch/sketch_tools.h"

#include <ray_api/sketch_edit.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <map>

using namespace ray;
using namespace ray::ui::sketchui;
using Catch::Approx;

namespace {

int count(const Batch& b, sketch::ConstraintType type)
{
    int n = 0;
    for (const sketch::Constraint& c : b.constraints)
        n += c.type == type ? 1 : 0;
    return n;
}

template <class T>
int countOf(const Batch& b)
{
    int n = 0;
    for (const sketch::Entity& e : b.entities)
        n += std::holds_alternative<T>(e.geom) ? 1 : 0;
    return n;
}

Vec2 pointIn(const sketch::Sketch& s, const SketchEntId& id)
{
    for (const sketch::Entity& e : s.entities) {
        if (e.id == id)
            return std::get<sketch::Point>(e.geom).p;
    }
    FAIL("no point " << id.value.toString());
    return {};
}

sketch::Sketch sketchOf(const Batch& b)
{
    sketch::Sketch s;
    s.entities = b.entities;
    s.constraints = b.constraints;
    std::sort(s.entities.begin(), s.entities.end(),
              [](const sketch::Entity& x, const sketch::Entity& y) { return x.id < y.id; });
    return s;
}

sketch::SolveResult solve(const sketch::Sketch& s)
{
    JobContext ctx;
    auto r = api::sketch_edit::makeSolver()->solve(s, ctx);
    REQUIRE(r.has_value());
    return *r;
}

const char* statusName(sketch::SolveStatus s)
{
    switch (s) {
    case sketch::SolveStatus::FullyConstrained:
        return "fully constrained";
    case sketch::SolveStatus::UnderConstrained:
        return "under-constrained";
    case sketch::SolveStatus::OverConstrained:
        return "over-constrained";
    case sketch::SolveStatus::Conflicting:
        return "conflicting";
    case sketch::SolveStatus::Failed:
        return "failed";
    }
    return "";
}

void clickAt(ToolEngine& t, const SketchView& view, Vec2 p)
{
    t.hover(view, p, 0.1, true);
    t.click(view);
}

} // namespace

TEST_CASE("the three-point arc tool commits an arc through its three points", "[sketch][tools][newtools]")
{
    const sketch::Sketch empty;
    const SketchView view(empty);
    ToolEngine t;
    t.setKind(toolFromName("arc3"));
    REQUIRE(t.kind() == ToolKind::Arc3);
    clickAt(t, view, {10, 0});
    clickAt(t, view, {-6, 8});
    t.hover(view, {6, 8}, 0.1, true);
    const Action a = t.click(view);
    REQUIRE(a.kind == Action::Kind::Add);
    const sketch::Sketch s = sketchOf(a.batch);
    REQUIRE(countOf<sketch::Arc>(a.batch) == 1);
    for (const sketch::Entity& e : s.entities) {
        if (const auto* arc = std::get_if<sketch::Arc>(&e.geom)) {
            const Vec2 c = pointIn(s, arc->center);
            CHECK(c.x == Approx(0).margin(1e-9));
            CHECK(c.y == Approx(0).margin(1e-9));
            CHECK(pointIn(s, arc->start).x == Approx(10));
            CHECK(pointIn(s, arc->end).x == Approx(-6));
            CHECK(pointIn(s, arc->end).y == Approx(8));
            CHECK(arc->ccw);                          // from (10, 0) over (6, 8) to (-6, 8)
            CHECK(distance(c, {6, 8}) == Approx(10)); // the third point is on it
        }
    }
}

TEST_CASE("the chamfer tool runs sketch.chamfer on the corner clicked", "[sketch][tools][newtools]")
{
    sketch::Sketch s;
    const SketchEntId p0{Uuid::generate()}, p1{Uuid::generate()}, p2{Uuid::generate()};
    s.entities.push_back(sketch::Entity{p0, sketch::Point{{0, 0}}, false});
    s.entities.push_back(sketch::Entity{p1, sketch::Point{{20, 0}}, false});
    s.entities.push_back(sketch::Entity{p2, sketch::Point{{20, 20}}, false});
    s.entities.push_back(sketch::Entity{SketchEntId{Uuid::generate()}, sketch::Line{p0, p1}, false});
    s.entities.push_back(sketch::Entity{SketchEntId{Uuid::generate()}, sketch::Line{p1, p2}, false});
    const SketchView view(s);
    ToolEngine t;
    t.setKind(toolFromName("chamfer"));
    REQUIRE(t.kind() == ToolKind::Chamfer);
    REQUIRE(t.fields().size() == 2);
    // Not a corner: nothing.
    t.hover(view, {0.1, 0.1}, 0.5, true);
    CHECK(t.click(view).kind == Action::Kind::None);
    t.setTyped("distance", 3.0);
    t.hover(view, {20.1, 0.1}, 0.5, true);
    const Action equal = t.click(view);
    REQUIRE(equal.kind == Action::Kind::Command);
    CHECK(equal.command == "sketch.chamfer");
    CHECK(equal.argsJson.find("\"point\":\"" + p1.value.toString() + "\"") != std::string::npos);
    CHECK(equal.argsJson.find("\"distance\":3") != std::string::npos);
    CHECK(equal.argsJson.find("distance2") == std::string::npos);
    CHECK(t.chamferDistance() == 3); // carries over
    t.setTyped("distance2", 1.5);
    t.hover(view, {20.1, 0.1}, 0.5, true);
    const Action two = t.click(view);
    CHECK(two.argsJson.find("\"distance\":3") != std::string::npos);
    CHECK(two.argsJson.find("\"distance2\":1.5") != std::string::npos);
}

TEST_CASE("the centre-point slot: a Slot mirrored through a construction centre that stays in the middle",
          "[sketch][tools][newtools]")
{
    const sketch::Sketch empty;
    const SketchView view(empty);
    ToolEngine t;
    t.setKind(toolFromName("slotCenter"));
    REQUIRE(t.kind() == ToolKind::SlotCenter);
    clickAt(t, view, {5, 5});
    clickAt(t, view, {15, 5.05}); // horizontal from the centre
    t.hover(view, {10, 8}, 0.1, true);
    const Action a = t.click(view);
    REQUIRE(a.kind == Action::Kind::Add);
    const sketch::Sketch s = sketchOf(a.batch);
    const sketch::Slot* slot = nullptr;
    for (const sketch::Entity& e : s.entities) {
        if (const auto* sl = std::get_if<sketch::Slot>(&e.geom))
            slot = sl;
    }
    REQUIRE(slot != nullptr);
    CHECK(slot->width == Approx(6));
    CHECK(pointIn(s, slot->a).x == Approx(-5));
    CHECK(pointIn(s, slot->a).y == Approx(5));
    CHECK(pointIn(s, slot->b).x == Approx(15));
    REQUIRE(count(a.batch, sketch::ConstraintType::Symmetric) == 1);
    CHECK(count(a.batch, sketch::ConstraintType::Horizontal) == 1);
    const sketch::Constraint* sym = nullptr;
    for (const sketch::Constraint& c : a.batch.constraints) {
        if (c.type == sketch::ConstraintType::Symmetric)
            sym = &c;
    }
    REQUIRE(sym->refs.size() == 3);
    const Vec2 centre = pointIn(s, sym->refs[2]);
    CHECK(centre.x == Approx(5));
    for (const sketch::Entity& e : s.entities) {
        if (e.id == sym->refs[2])
            CHECK(e.construction);
    }
    const sketch::SolveResult r = solve(s);
    INFO(statusName(r.status));
    CHECK(r.status == sketch::SolveStatus::UnderConstrained);
    CHECK(pointIn(r.solved, slot->a).x == Approx(-5));
    CHECK(pointIn(r.solved, sym->refs[2]).x == Approx(5));
}

TEST_CASE("the arc slot: centre arc, concentric outer and inner arcs, tangent caps; it solves",
          "[sketch][tools][newtools]")
{
    const sketch::Sketch empty;
    const SketchView view(empty);
    for (const bool ccw : {true, false}) {
        INFO((ccw ? "counter-clockwise" : "clockwise"));
        ToolEngine t;
        t.setKind(toolFromName("slotArc"));
        REQUIRE(t.kind() == ToolKind::SlotArc);
        clickAt(t, view, {0, 0});
        clickAt(t, view, {10, 0});
        // Round the way the arc goes, to a quarter turn.
        const double sign = ccw ? 1 : -1;
        for (int i = 1; i <= 9; ++i)
            t.hover(view, polar({0, 0}, 10, sign * kPi / 2 * i / 9), 0.1, true);
        t.click(view);
        t.hover(view, {0, sign * 12}, 0.1, true); // half width 2
        const Action a = t.click(view);
        REQUIRE(a.kind == Action::Kind::Add);
        CHECK(countOf<sketch::Arc>(a.batch) == 5);
        CHECK(count(a.batch, sketch::ConstraintType::Tangent) == 4);
        // No Equal between the caps: tangent at both ends of concentric arcs, each cap's radius is half the outer
        // radius minus the inner already, and the solver would call an Equal redundant (over-constrained).
        CHECK(count(a.batch, sketch::ConstraintType::Equal) == 0);
        const sketch::Sketch s = sketchOf(a.batch);
        int construction = 0;
        std::map<SketchEntId, int> ends; // how many arcs end at each point (each joint: two)
        for (const sketch::Entity& e : s.entities) {
            if (const auto* arc = std::get_if<sketch::Arc>(&e.geom)) {
                construction += e.construction ? 1 : 0;
                if (!e.construction) {
                    ++ends[arc->start];
                    ++ends[arc->end];
                }
                // Every arc's ends are on its circle.
                const Vec2 c = pointIn(s, arc->center);
                CHECK(distance(c, pointIn(s, arc->start)) == Approx(distance(c, pointIn(s, arc->end))));
            }
        }
        CHECK(construction == 1);
        CHECK(ends.size() == 4);
        for (const auto& [id, n] : ends)
            CHECK(n == 2);
        const sketch::SolveResult r = solve(s);
        INFO(statusName(r.status) << ", free " << r.freeDof << ", redundant " << r.redundant.size() << ", partly "
                                  << r.partiallyRedundant.size());
        CHECK((r.status == sketch::SolveStatus::UnderConstrained || r.status == sketch::SolveStatus::FullyConstrained));
        CHECK(r.freeDof == 6); // centre, radius, two angles, width
        // Nothing moves: the shape drawn holds every constraint.
        for (const sketch::Entity& e : s.entities) {
            if (const auto* p = std::get_if<sketch::Point>(&e.geom)) {
                const Vec2 q = pointIn(r.solved, e.id);
                CHECK(distance(p->p, q) < 1e-6);
            }
        }
        // Dimensioned: the outer radius made 13 (it was 12) and the centre arc's 10 kept, the slot widens evenly.
        sketch::Sketch dimensioned = s;
        SketchEntId outer, centre;
        std::vector<SketchEntId> caps;
        for (const sketch::Entity& e : s.entities) {
            if (const auto* arc = std::get_if<sketch::Arc>(&e.geom)) {
                const double rr = distance(pointIn(s, arc->center), pointIn(s, arc->start));
                if (e.construction)
                    centre = e.id;
                else if (std::abs(rr - 12) < 1e-9)
                    outer = e.id;
                else if (std::abs(rr - 2) < 1e-9)
                    caps.push_back(e.id);
            }
        }
        REQUIRE(caps.size() == 2);
        for (const auto& [id, value] : {std::pair{outer, 13.0}, std::pair{centre, 10.0}}) {
            sketch::Constraint k;
            k.id = Uuid::generate();
            k.type = sketch::ConstraintType::Radius;
            k.refs = {id};
            k.value = value;
            dimensioned.constraints.push_back(k);
        }
        const sketch::SolveResult d = solve(dimensioned);
        INFO(statusName(d.status));
        REQUIRE(
            (d.status == sketch::SolveStatus::UnderConstrained || d.status == sketch::SolveStatus::FullyConstrained));
        for (const SketchEntId& cap : caps) {
            for (const sketch::Entity& e : d.solved.entities) {
                if (e.id == cap) {
                    const auto& arc = std::get<sketch::Arc>(e.geom);
                    CHECK(distance(pointIn(d.solved, arc.center), pointIn(d.solved, arc.start)) == Approx(3));
                    CHECK(distance(pointIn(d.solved, arc.center), pointIn(d.solved, arc.end)) == Approx(3));
                }
            }
        }
    }
}

TEST_CASE("sketch text: closed contours of lines and exact Bezier splines", "[sketch][tools][newtools][text]")
{
    const QString family = defaultTextFamily();
    INFO(family.toStdString());
    REQUIRE(!family.isEmpty());
    CHECK(textOutline(QStringLiteral("   "), family, 10).contours.empty());
    CHECK(textOutline(QStringLiteral("A"), family, 0).contours.empty());

    // A capital H: its capitals are as high as asked, from the baseline up (y up).
    const TextOutline h = textOutline(QStringLiteral("H"), family, 10);
    REQUIRE(!h.contours.empty());
    double top = -1e9, bottom = 1e9;
    for (const auto& c : h.contours) {
        for (const TextOutline::Segment& s : c) {
            top = std::max({top, s.start().y, s.end().y});
            bottom = std::min({bottom, s.start().y, s.end().y});
        }
    }
    CHECK(top == Approx(10).margin(1e-6));
    CHECK(bottom == Approx(0).margin(0.05));

    // "So": curves; the o has a hole (two contours).
    const TextOutline so = textOutline(QStringLiteral("So"), family, 8);
    REQUIRE(so.contours.size() >= 3);
    int cubics = 0;
    for (const auto& c : so.contours) {
        REQUIRE(c.size() >= 2);
        // Closed exactly, and joined end to start.
        CHECK(c.back().end().x == c.front().start().x);
        CHECK(c.back().end().y == c.front().start().y);
        for (std::size_t i = 0; i + 1 < c.size(); ++i) {
            CHECK(c[i].end().x == c[i + 1].start().x);
            CHECK(c[i].end().y == c[i + 1].start().y);
        }
        for (const TextOutline::Segment& s : c)
            cubics += s.cubic ? 1 : 0;
    }
    CHECK(cubics > 0);

    // As sketch entities: every end point is shared by exactly two curves (closed loops), each cubic a degree-3
    // spline of 4 control points that the sketch draws as that very Bezier.
    const Vec2 at{30, -4};
    const Batch b = textBatch(so, at, false);
    CHECK(b.constraints.empty());
    const sketch::Sketch s = sketchOf(b);
    std::map<SketchEntId, int> ends;
    double worst = 0;
    for (const sketch::Entity& e : s.entities) {
        if (const auto* l = std::get_if<sketch::Line>(&e.geom)) {
            ++ends[l->a];
            ++ends[l->b];
        } else if (const auto* sp = std::get_if<sketch::Spline>(&e.geom)) {
            REQUIRE(sp->controlPoints.size() == 4);
            CHECK(sp->degree == 3);
            CHECK(!sp->closed);
            ++ends[sp->controlPoints.front()];
            ++ends[sp->controlPoints.back()];
            std::vector<Vec2> cps;
            for (const SketchEntId& id : sp->controlPoints)
                cps.push_back(pointIn(s, id));
            const std::vector<Vec2> poly = splinePolyline(cps, sp->degree, sp->closed);
            for (std::size_t k = 0; k < poly.size(); ++k) {
                const double t = static_cast<double>(k) / static_cast<double>(poly.size() - 1), u = 1 - t;
                const Vec2 bz{
                    u * u * u * cps[0].x + 3 * u * u * t * cps[1].x + 3 * u * t * t * cps[2].x + t * t * t * cps[3].x,
                    u * u * u * cps[0].y + 3 * u * u * t * cps[1].y + 3 * u * t * t * cps[2].y + t * t * t * cps[3].y};
                worst = std::max(worst, distance(bz, poly[k]));
            }
        }
    }
    CHECK(worst < 1e-9);
    REQUIRE(!ends.empty());
    for (const auto& [id, n] : ends)
        CHECK(n == 2);
    // Placed at `at`: the S starts right of it, on the baseline.
    bool near = false;
    for (const sketch::Entity& e : s.entities) {
        if (const auto* p = std::get_if<sketch::Point>(&e.geom))
            near = near || (p->p.x >= at.x - 1 && p->p.x < at.x + 12 && p->p.y > at.y - 1 && p->p.y < at.y + 10);
    }
    CHECK(near);
    // The solver takes it (free geometry).
    const sketch::SolveResult r = solve(s);
    CHECK(r.status == sketch::SolveStatus::UnderConstrained);

    // The preview: one polyline per contour.
    CHECK(outlinePolylines(so).size() == so.contours.size());
}
