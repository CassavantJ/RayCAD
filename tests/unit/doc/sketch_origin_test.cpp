// The sketch's origin (sketch_feature.h sketchOriginId): a fixed construction point at the plane's (0, 0) that the
// sketch commands bring into a sketch when their arguments name it, so a profile can be constrained and dimensioned
// to it; a sketch that never names it, and every file from before, is stored as it was.
#include "parametric_test_util.h"

#include "features/feature_props.h"
#include "features/sketch_feature.h"
#include "features/sketch_json.h"

#include <ray/sketch.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>

using namespace ray;
using namespace ray::doc;
using namespace ray::doc::test;
using Catch::Approx;

namespace {

struct Model {
    DocStatePtr state = std::make_shared<const DocState>();

    void run(const Command& c)
    {
        const ICommandHandler* handler = builtinCommandRegistry()->find(c.name);
        REQUIRE(handler != nullptr);
        auto next = handler->apply(state, c.argsJson);
        if (!next) {
            FAIL(c.name << " failed: " << next.error().message);
        }
        state = *next;
    }
    sketch::Sketch sketch() const
    {
        auto s = features::sketchOfFeature(state->features.back(), true);
        REQUIRE(s);
        return *s;
    }
};

FeatureId sketchFeature()
{
    return FeatureId{Uuid::fromString(uuid('f', 2))};
}

std::string originText()
{
    return features::sketchOriginId(sketchFeature()).value.toString();
}

// A 40 x 20 rectangle away from the origin, its sides horizontal and vertical and its size dimensioned: two degrees of
// freedom left (where it is).
SketchJson rectangle()
{
    SketchJson s;
    s.rect(1, 5, 5, 45, 25)
        .constraint(1, "horizontal", {5})
        .constraint(2, "vertical", {6})
        .constraint(3, "horizontal", {7})
        .constraint(4, "vertical", {8})
        .constraint(5, "distance", {5}, {}, 40.0)
        .constraint(6, "distance", {6}, {}, 20.0);
    return s;
}

std::string constraintTo(std::uint64_t id, const std::string& type, const std::string& refsJson)
{
    return R"({"id":")" + uuid('f', 2) + R"(","constraints":[{"id":")" + uuid('c', id) + R"(","type":")" + type +
           R"(","refs":)" + refsJson + "}]}";
}

sketch::SolveResult solve(const sketch::Sketch& s)
{
    JobContext ctx;
    auto r = sketch::makePlaneGcsSolver()->solve(s, ctx);
    REQUIRE(r);
    return *r;
}

std::optional<Vec2> pointAt(const sketch::Sketch& s, const SketchEntId& id)
{
    for (const sketch::Entity& e : s.entities) {
        if (e.id == id) {
            if (const auto* p = std::get_if<sketch::Point>(&e.geom)) {
                return p->p;
            }
        }
    }
    return std::nullopt;
}

} // namespace

TEST_CASE("the sketch's origin has ids of its own, derived from the sketch", "[doc][sketch][origin]")
{
    const FeatureId a = sketchFeature();
    const FeatureId b{Uuid::fromString(uuid('f', 3))};
    CHECK(features::sketchOriginId(a) == features::sketchOriginId(a));
    CHECK(features::sketchOriginId(a) != features::sketchOriginId(b));
    CHECK(features::sketchOriginFixId(a) != features::sketchOriginId(a).value);

    const sketch::Sketch with = features::withSketchOrigin(sketch::Sketch{}, a);
    REQUIRE(with.entities.size() == 1);
    CHECK(with.entities[0].id == features::sketchOriginId(a));
    CHECK(with.entities[0].construction);
    CHECK(std::get<sketch::Point>(with.entities[0].geom).p.x == 0);
    CHECK(std::get<sketch::Point>(with.entities[0].geom).p.y == 0);
    REQUIRE(with.constraints.size() == 1);
    CHECK(with.constraints[0].type == sketch::ConstraintType::Fix);
    CHECK(features::hasSketchOrigin(with, a));
    CHECK(!features::sketchOriginUsed(with, a)); // its own Fix does not count
    // Adding it again changes nothing.
    CHECK(features::withSketchOrigin(with, a).entities.size() == 1);
}

TEST_CASE("a sketch that never names its origin is stored as it was", "[doc][sketch][origin]")
{
    Model m;
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", rectangle())));
    const std::string before = m.state->features.back().propsJson;
    // Commands that do not name the origin leave it out (an existing document edited as before).
    m.run(cmd("sketch.dimension.place",
              R"({"id":")" + uuid('f', 2) + R"(","constraint":")" + uuid('c', 5) + R"(","offset":{"x":0,"y":-4}})"));
    m.run(cmd("sketch.constraint.remove",
              R"({"id":")" + uuid('f', 2) + R"(","constraints":[")" + uuid('c', 6) + R"("]})"));
    const sketch::Sketch s = m.sketch();
    CHECK(!features::hasSketchOrigin(s, sketchFeature()));
    CHECK(s.entities.size() == 8);
    CHECK(s.constraints.size() == 5);
    // The model before these steps had no origin either: the props a file from before holds open unchanged.
    CHECK(before.find(originText()) == std::string::npos);
}

TEST_CASE("a coincident constraint to the origin fully constrains a profile", "[doc][sketch][origin]")
{
    Model m;
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", rectangle())));
    const sketch::SolveResult before = solve(m.sketch());
    CHECK(before.status == sketch::SolveStatus::UnderConstrained);
    CHECK(before.freeDof == 2);

    // The bottom-left corner to the origin: the origin comes in (fixed, construction) and the corner moves onto it.
    m.run(cmd("sketch.constraint.add",
              constraintTo(7, "coincident", R"([")" + ent(1) + R"(",")" + originText() + R"("])")));
    const sketch::Sketch s = m.sketch();
    const SketchEntId origin = features::sketchOriginId(sketchFeature());
    REQUIRE(features::hasSketchOrigin(s, sketchFeature()));
    CHECK(features::sketchOriginUsed(s, sketchFeature()));
    REQUIRE(pointAt(s, origin));
    CHECK(pointAt(s, origin)->x == Approx(0).margin(1e-12)); // held by its Fix (the solve's rounding only)
    CHECK(pointAt(s, origin)->y == Approx(0).margin(1e-12));
    const auto corner = pointAt(s, SketchEntId{Uuid::fromString(ent(1))});
    REQUIRE(corner);
    CHECK(corner->x == Approx(0).margin(1e-9));
    CHECK(corner->y == Approx(0).margin(1e-9));
    CHECK(std::any_of(s.constraints.begin(), s.constraints.end(), [&](const sketch::Constraint& c) {
        return c.type == sketch::ConstraintType::Fix && c.refs == std::vector<SketchEntId>{origin};
    }));
    const sketch::SolveResult after = solve(s);
    CHECK(after.status == sketch::SolveStatus::FullyConstrained);
    CHECK(after.freeDof == 0);
    // The profile is still the rectangle (the origin is a construction point: no curve, no region of its own).
    const auto regions = features::sketchRegions(after.solved, nullptr);
    CHECK(regions.size() == 1);
}

TEST_CASE("the origin's axes and dimensions from it", "[doc][sketch][origin]")
{
    Model m;
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", rectangle())));
    SECTION("a corner on the x axis (horizontal with the origin), and its distance along x")
    {
        m.run(cmd("sketch.constraint.add",
                  constraintTo(7, "horizontal", R"([")" + ent(1) + R"(",")" + originText() + R"("])")));
        m.run(cmd("sketch.constraint.add", R"({"id":")" + uuid('f', 2) + R"(","constraints":[{"id":")" + uuid('c', 8) +
                                               R"(","type":"distanceX","refs":[")" + originText() + R"(",")" + ent(1) +
                                               R"("],"value":12}]})"));
        const sketch::Sketch s = m.sketch();
        const auto corner = pointAt(s, SketchEntId{Uuid::fromString(ent(1))});
        REQUIRE(corner);
        CHECK(corner->x == Approx(12).margin(1e-9));
        CHECK(corner->y == Approx(0).margin(1e-9));
        CHECK(solve(s).status == sketch::SolveStatus::FullyConstrained);
    }
    SECTION("drawn from the origin: sketch.entity.add with a coincident constraint to it")
    {
        m.run(cmd("sketch.entity.add",
                  R"({"id":")" + uuid('f', 2) + R"(","entities":[{"id":")" + ent(20) +
                      R"(","type":"point","x":0.2,"y":-0.1},{"id":")" + ent(21) +
                      R"(","type":"point","x":30,"y":0},{"id":")" + ent(22) + R"(","type":"line","a":")" + ent(20) +
                      R"(","b":")" + ent(21) + R"("}],"constraints":[{"id":")" + uuid('c', 9) +
                      R"(","type":"coincident","refs":[")" + ent(20) + R"(",")" + originText() + R"("]}]})"));
        const sketch::Sketch s = m.sketch();
        CHECK(features::hasSketchOrigin(s, sketchFeature()));
        const auto start = pointAt(s, SketchEntId{Uuid::fromString(ent(20))});
        REQUIRE(start);
        CHECK(start->x == Approx(0).margin(1e-9));
        CHECK(start->y == Approx(0).margin(1e-9));
    }
    SECTION("a caller's solved form without the origin is taken (the origin stays at 0, 0)")
    {
        const json::Value solved = features::sketchToJson(m.sketch());
        m.run(cmd("sketch.constraint.add", R"({"id":")" + uuid('f', 2) + R"(","constraints":[{"id":")" + uuid('c', 7) +
                                               R"(","type":"coincident","refs":[")" + ent(1) + R"(",")" + originText() +
                                               R"("]}],"solved":)" + json::write(solved) + "}"));
        const sketch::Sketch s = m.sketch();
        CHECK(features::hasSketchOrigin(s, sketchFeature()));
        CHECK(solve(s).status == sketch::SolveStatus::FullyConstrained);
    }
}
