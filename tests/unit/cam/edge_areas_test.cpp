// Areas bounded by picked edges, down to a height (gaps G1 and G2 of docs/proving/parts.md, after T-104;
// src/cam/ops/edge_areas.h): adaptive2d and pocket2d with "area": "outside", slot with "slotFrom": "edges", on parts
// that have no floor face for the area: a plate's outside down to a height on its side, a through slot. Each toolpath
// goes through the independent invariant checker (invariants/) with a coverage claim on the area. The refusals name
// the cause; the default ("floors") is the type as before.
#include "adaptive2d_test_util.h"

#include "cam/ops/edge_areas.h"
#include "cam/ops/pocket2d.h"
#include "cam/ops/slot.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <functional>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using namespace ray;
using namespace ray::cam;
using namespace ray::cam::test;

namespace {

// A 40 x 30 plate, Z -12..0, with a 6 mm wide slot through it from X 8 to 22 at Y 15 (round ends).
kernel::Shape plate()
{
    kernel::Shape s = box(Vec3{0, 0, -12}, Vec3{40, 30, 0});
    return cut(s, prism({obround(8, 12, 22, 18)}, -13, 14));
}

std::vector<kernel::SubId> edgesAt(const kernel::Shape& s, double z, const std::function<bool(double, double)>& pred)
{
    std::vector<kernel::SubId> out;
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Edge); ++i) {
        auto c = kernel::curveInfo(s, kernel::SubId{kernel::SubKind::Edge, i});
        if (!c || std::abs(c->start.z - z) > 1e-6 || std::abs(c->end.z - z) > 1e-6) {
            continue;
        }
        const double mx = c->type == kernel::CurveType::Line ? (c->start.x + c->end.x) / 2 : c->center.x;
        const double my = c->type == kernel::CurveType::Line ? (c->start.y + c->end.y) / 2 : c->center.y;
        if (pred(mx, my)) {
            out.push_back(kernel::SubId{kernel::SubKind::Edge, i});
        }
    }
    return out;
}

bool inSlot(double x, double y)
{
    return x > 7 && x < 23 && y > 11 && y < 19;
}

// The plate, its stock 5 mm beyond it at the sides and flush with it in Z (-12..0), the picked edges.
ResolvedGeometry plateGeometry(const std::vector<kernel::SubId>& edges)
{
    ResolvedGeometry g = geometryOn(plate(), edges, 5);
    g.stockBounds.min.z = -12;
    g.stockBounds.max.z = 0; // flush with the plate's top
    return g;
}

invariants::ClearClaim ring(const ResolvedGeometry& g, double floorZ)
{
    const Box3& b = g.stockBounds;
    invariants::ClearClaim k;
    k.region = invariants::Region::of({{{b.min.x, b.min.y}, {b.max.x, b.min.y}, {b.max.x, b.max.y}, {b.min.x, b.max.y}},
                                       {{0, 0}, {40, 0}, {40, 30}, {0, 30}}});
    k.floorZ = floorZ;
    k.allowedAbove = 0.01;
    return k;
}

double lowestCut(const Toolpath& tp)
{
    double z = 1e300;
    for (const Move& m : tp.moves) {
        if (m.role == MoveRole::Cut) {
            z = std::min(z, static_cast<double>(m.z) / 1e6);
        }
    }
    return z;
}

} // namespace

TEST_CASE("adaptive2d bounded by edges: the plate's outside, down to a height on its side", "[cam][edgeareas]")
{
    const kernel::Shape s = plate();
    AdaptiveCase c;
    c.tool = endMill(6);
    c.op = adaptiveOp(R"({"area":"outside","bottomOffset":4,"stepover":15,"stepdown":3})");
    c.geom = plateGeometry(edgesAt(s, -12, [](double x, double y) { return !inSlot(x, y); }));
    c.clears = {ring(c.geom, -8)};
    const Toolpath tp = c.path();
    CHECK(std::abs(lowestCut(tp) - (-8)) < 1e-6); // the floor: 4 mm above the bottom edges
    auto plan = c.plan();
    REQUIRE(plan);
    REQUIRE(plan->areas.size() == 1);
    CHECK(plan->areas[0].open);
    CHECK(plan->areas[0].depths.size() == 3);
}

TEST_CASE("bounded by edges: an opening in the outline below the floor leaves no skin across it", "[cam][edgeareas]")
{
    // A step cut into the plate's front (Y 0) from X 25 to 35, 8 mm deep (down to Z -8), the area's floor at Z -6:
    // the front wall across the step's mouth is gone above the floor, so the wall stock is not left there as a skin
    // (edge_areas.h THE OPEN RUNS); the claim runs up to the plate's front over the mouth.
    const kernel::Shape s = cut(plate(), box(Vec3{25, -1, -8}, Vec3{35, 6, 1}));
    const auto bottom = [](double x, double y) {
        return !inSlot(x, y);
    };
    invariants::ClearClaim k;
    k.floorZ = -6;
    k.allowedAbove = 0.01;
    SECTION("adaptive2d")
    {
        AdaptiveCase c;
        c.tool = endMill(6);
        c.op = adaptiveOp(R"({"area":"outside","bottomOffset":6,"stepover":15,"stepdown":3,"stockToLeaveWall":0.3})");
        c.geom = geometryOn(s, edgesAt(s, -12, bottom), 5);
        c.geom.stockBounds.min.z = -12;
        c.geom.stockBounds.max.z = 0;
        k.region = invariants::Region::of({{{25, -0.6}, {35, -0.6}, {35, 0}, {25, 0}}});
        c.clears = {ring(c.geom, -6), k};
        c.path();
    }
    SECTION("pocket2d")
    {
        Case c;
        c.tool = endMill(4);
        c.op = pocketOp(R"({"area":"outside","bottomOffset":6,"stepover":40,"stepdown":3,"stockToLeaveWall":0.3})");
        c.geom = geometryOn(s, edgesAt(s, -12, bottom), 5);
        c.geom.stockBounds.min.z = -12;
        c.geom.stockBounds.max.z = 0;
        k.region = invariants::Region::of({{{25, -0.6}, {35, -0.6}, {35, 0}, {25, 0}}});
        c.clears = {ring(c.geom, -6), k};
        c.path(c.claims(0.3));
    }
}

TEST_CASE("adaptive2d bounded by edges: a through slot, inside its outline", "[cam][edgeareas]")
{
    const kernel::Shape s = plate();
    AdaptiveCase c;
    c.tool = endMill(4);
    c.op = adaptiveOp(R"({"area":"outside","stepover":15,"stepdown":4})");
    c.geom = plateGeometry(edgesAt(s, -12, inSlot));
    invariants::ClearClaim k;
    k.region = invariants::Region::of({{{11, 12}, {19, 12}, {22, 15}, {19, 18}, {11, 18}, {8, 15}}});
    k.floorZ = -12;
    k.allowedAbove = 0.01;
    c.clears = {k};
    const Toolpath tp = c.path();
    CHECK(std::abs(lowestCut(tp) - (-12)) < 1e-6);
    auto plan = c.plan();
    REQUIRE(plan);
    REQUIRE(plan->areas.size() == 1);
    CHECK_FALSE(plan->areas[0].open);
}

TEST_CASE("adaptive2d bounded by edges: with carried stock only what is left is cut", "[cam][edgeareas]")
{
    const kernel::Shape s = plate();
    AdaptiveCase c;
    c.tool = endMill(6);
    c.op = adaptiveOp(R"({"area":"outside","bottomOffset":4,"stepover":15,"stepdown":3})");
    c.geom = plateGeometry(edgesAt(s, -12, [](double x, double y) { return !inSlot(x, y); }));
    auto whole = c.generate();
    REQUIRE(whole);
    // What is left: the plate and a 2 mm skin round it (the rest of the ring already gone), at every listed height.
    const std::vector<kernel::ProfileLoop> left = {roundedRect(-2, -2, 42, 32, 0)};
    c.geom.stockSlices =
        std::vector<std::pair<double, std::vector<kernel::ProfileLoop>>>{{0.0, left}, {-6.0, left}, {-12.0, left}};
    auto rest = c.generate();
    REQUIRE(rest);
    CHECK(rest->stats.cutLengthMm < 0.6 * whole->stats.cutLengthMm);
    invariants::Claims k = c.claims();
    k.clears.clear(); // the checker reads the stock box, not the slices (adaptive2d_test.cpp, stock slices)
    k.centreCutting = true;
    c.path(k);
}

TEST_CASE("pocket2d bounded by edges: the plate's outside and the through slot", "[cam][edgeareas]")
{
    const kernel::Shape s = plate();
    Case c;
    c.tool = endMill(4);
    c.op = pocketOp(R"({"area":"outside","bottomOffset":6,"stepover":40,"stepdown":3})");
    c.geom = plateGeometry(edgesAt(s, -12, [](double x, double y) { return !inSlot(x, y); }));
    c.clears = {ring(c.geom, -6)};
    const Toolpath outside = c.path();
    CHECK(std::abs(lowestCut(outside) - (-6)) < 1e-6);
    c.op = pocketOp(R"({"area":"outside","stepover":40,"stepdown":4})");
    c.geom = plateGeometry(edgesAt(s, -12, inSlot));
    invariants::ClearClaim k;
    k.region = invariants::Region::of({{{11, 12}, {19, 12}, {22, 15}, {19, 18}, {11, 18}, {8, 15}}});
    k.floorZ = -12;
    k.allowedAbove = 0.01;
    c.clears = {k};
    const Toolpath slot = c.path();
    CHECK(std::abs(lowestCut(slot) - (-12)) < 1e-6);
}

TEST_CASE("slot from its outline: a through slot cut down to its bottom edges", "[cam][edgeareas]")
{
    const kernel::Shape s = plate();
    Operation op = pocketOp(R"({"slotFrom":"edges","stepDown":2})");
    op.type = "slot";
    op.name = "Slot";
    const lib::Tool tool = endMill(6);
    const ResolvedGeometry g = plateGeometry(edgesAt(s, -12, inSlot));
    const lib::MachineDef m = test::machine();
    JobContext ctx;
    auto tp = ops::makeSlotOperationType()->generate(GenerateInput{op, tool, nullptr, m, g}, ctx);
    INFO((tp ? std::string() : tp.error().message));
    REQUIRE(tp);
    CHECK(std::abs(lowestCut(*tp) - (-12)) < 1e-6);
    invariants::Claims k = invariants::claimsFor(op, g);
    k.wcsInMachine = Vec3{100, 100, -400};
    k.maxRampAngleDeg = 3 + 1e-6;
    const auto found = invariants::check(invariants::CheckInput{*tp, g, tool, nullptr, &m, k});
    INFO(invariants::describe(found));
    CHECK(found.empty());
}

TEST_CASE("bounded by edges: the refusals name the cause", "[cam][edgeareas]")
{
    const kernel::Shape s = plate();
    const auto outline = edgesAt(s, -12, [](double x, double y) { return !inSlot(x, y); });
    AdaptiveCase c;
    c.tool = endMill(6);
    SECTION("an outline that does not close")
    {
        c.op = adaptiveOp(R"({"area":"outside"})");
        c.geom = plateGeometry({outline.begin(), outline.begin() + 2});
        auto r = c.generate();
        REQUIRE_FALSE(r);
        CHECK(r.error().code == ErrorCode::InvalidArgument);
        CHECK_THAT(r.error().message, ContainsSubstring("do not close"));
    }
    SECTION("a face where edges are wanted")
    {
        c.op = adaptiveOp(R"({"area":"outside"})");
        c.geom = geometryOn(s, {upFace(s, 0)}, 5);
        auto r = c.generate();
        REQUIRE_FALSE(r);
        CHECK_THAT(r.error().message, ContainsSubstring("is not an edge"));
    }
    SECTION("edges where the floors are wanted (the default)")
    {
        c.op = adaptiveOp(R"({})");
        c.geom = plateGeometry(outline);
        auto r = c.generate();
        REQUIRE_FALSE(r);
        CHECK_THAT(r.error().message, ContainsSubstring("is not a face"));
    }
    SECTION("a floor at or above the stock top")
    {
        c.op = adaptiveOp(R"({"area":"outside","bottomOffset":12})");
        c.geom = plateGeometry(outline);
        auto r = c.generate();
        REQUIRE_FALSE(r);
        CHECK_THAT(r.error().message, ContainsSubstring("is not below the stock top"));
    }
    SECTION("a slot from the part's outline")
    {
        Operation op = pocketOp(R"({"slotFrom":"edges"})");
        op.type = "slot";
        const lib::Tool tool = endMill(6);
        const ResolvedGeometry g = plateGeometry(outline);
        const lib::MachineDef m = test::machine();
        JobContext ctx;
        auto r = ops::makeSlotOperationType()->generate(GenerateInput{op, tool, nullptr, m, g}, ctx);
        REQUIRE_FALSE(r);
        CHECK_THAT(r.error().message, ContainsSubstring("an outline of the part, not of a slot"));
    }
}
