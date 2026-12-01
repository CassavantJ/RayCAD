// Rib, sweep and loft: volumes against closed forms, the cut variants, and references to their faces followed through
// an upstream edit (judged by geometry: the right face, or Broken or Repaired, never a wrong one).
#include "parametric_test_util.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>

using namespace ray;
using namespace ray::doc;
using namespace ray::doc::test;

namespace {

struct Model {
    DocStatePtr state = std::make_shared<const DocState>();
    RebuildEnv env{2};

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
    BuildResultPtr build() { return env.rebuild(state); }
};

std::string reports(const BuildResult& b)
{
    std::string out;
    for (const FeatureReport& r : b.reports) {
        out += r.id.value.toString() + " " + std::to_string(static_cast<int>(r.status)) + " " + r.message + "\n";
    }
    return out;
}

std::string datum(std::uint64_t n)
{
    return R"({"datum":")" + uuid('f', n) + R"("})";
}

using FacePred = std::function<bool(const kernel::SurfaceInfo&)>;

// A reference to the one face `pred` picks, resolved after the edit: right (the face `after` picks), or not usable.
void followed(const BuildResult& before, const BuildResult& after, char body, const FacePred& pred,
              const FacePred& afterPred, const char* what, bool exact = true)
{
    INFO(what);
    const auto face = findFace(bodyOf(before, body).shape, pred);
    REQUIRE(face);
    const naming::TopoRef ref = refTo(before, body, *face);
    const naming::Resolved r = resolveOn(after, body, ref);
    INFO("state " << static_cast<int>(r.state) << ": " << r.reason);
    if (exact) {
        CHECK(r.state == naming::ResolveState::Exact);
    }
    if (r.usable()) {
        REQUIRE_FALSE(r.elements.empty());
        for (const kernel::SubId& sub : r.elements) {
            auto info = kernel::surfaceInfo(bodyOf(after, body).shape, sub);
            REQUIRE(info);
            CHECK(afterPred(*info));
        }
    }
}

// An L bracket 'b': a base 40 x 20 x 5 and a wall 5 thick, `wall` high above it, at x 0..5. Datum 5: the XZ plane
// moved to y = 10 (its sketch coordinates are x and z).
void bracket(Model& m, double wall = 30)
{
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 0, 0, 40, 20))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "5", "new", 'b')));
    m.run(addFeature("datum_plane", 4, R"({"base":{"principal":"xy"},"offset":5})"));
    m.run(addFeature("sketch", 6, sketchProps(datum(4), SketchJson().rect(1, 0, 0, 5, 20))));
    m.run(addFeature("extrude", 7, extrudeProps(6, num(wall), "join", 'b')));
    m.run(addFeature("datum_plane", 5, R"({"base":{"principal":"xz"},"offset":-10})"));
}

} // namespace

TEST_CASE("a rib fills the corner of an L bracket and follows an edit of the wall", "[doc][rib]")
{
    Model m;
    bracket(m);
    // From the wall at (5, 25) down to the base at (30, 5), in the plane y = 10.
    m.run(addFeature("sketch", 8, sketchProps(datum(5), SketchJson().point(1, 5, 25).point(2, 30, 5).line(3, 1, 2))));
    m.run(addFeature("rib", 9,
                     R"({"sketch":")" + uuid('f', 8) + R"(","thickness":4,"target":")" + uuid('b', 1) + R"("})"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 9).status == FeatureStatus::Ok);
    const double before = 40 * 20 * 5 + 5 * 20 * 30;
    CHECK(volumeOf(*b, 'b') == Catch::Approx(before + 0.5 * 25 * 20 * 4).epsilon(1e-6));
    // Its sloped face and one side follow an edit of the wall's height (the rib does not change).
    const FacePred slope = [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && s.centroid.y > 8 && s.centroid.y < 12 &&
               std::abs(s.axis.y) < 0.1 && std::abs(s.axis.z) > 0.3 && std::abs(s.axis.x) > 0.3;
    };
    const FacePred side = [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.y, 12, 1e-6) && s.centroid.x > 5;
    };
    m.run(editFeature("extrude", 7, R"({"distance":35})"));
    const BuildResultPtr after = m.build();
    INFO(reports(*after));
    REQUIRE(report(*after, 9).status == FeatureStatus::Ok);
    followed(*b, *after, 'b', slope, slope, "the rib's sloped face");
    followed(*b, *after, 'b', side, side, "the rib's side");
}

TEST_CASE("a rib normal to its sketch grows down onto the block and follows its height", "[doc][rib]")
{
    Model m;
    // Block 'b' 40 x 20 x 10; a datum plane at z = 20 with a line along X at y = 10, from x = 10 to 30.
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 0, 0, 40, 20))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    m.run(addFeature("datum_plane", 4, R"({"base":{"principal":"xy"},"offset":20})"));
    m.run(addFeature("sketch", 5, sketchProps(datum(4), SketchJson().point(1, 10, 10).point(2, 30, 10).line(3, 1, 2))));
    const auto rib = [&](const std::string& sides) {
        return R"({"sketch":")" + uuid('f', 5) + R"(","thickness":4,"direction":"normal","sides":")" + sides +
               R"(","target":")" + uuid('b', 1) + R"("})";
    };
    SECTION("centred on the line")
    {
        m.run(addFeature("rib", 6, rib("both")));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 6).status == FeatureStatus::Ok);
        // 20 long, 4 wide (y 8..12), from z = 20 down to the top at z = 10.
        CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10 + 20 * 4 * 10).epsilon(1e-6));
        const Box3 box = kernel::bounds(bodyOf(*b, 'b').shape);
        CHECK(box.max.z == Catch::Approx(20).margin(1e-6));
        // Its side at y = 12 and its top follow a taller block (the rib gets shorter).
        const FacePred side = [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Plane && near(s.centroid.y, 12, 1e-6) && s.centroid.z > 10;
        };
        const FacePred top = [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Plane && near(s.centroid.z, 20, 1e-6);
        };
        m.run(editFeature("extrude", 3, R"({"distance":12})"));
        const BuildResultPtr after = m.build();
        INFO(reports(*after));
        REQUIRE(report(*after, 6).status == FeatureStatus::Ok);
        CHECK(volumeOf(*after, 'b') == Catch::Approx(40 * 20 * 12 + 20 * 4 * 8).epsilon(1e-6));
        followed(*b, *after, 'b', side, side, "the rib's side");
        followed(*b, *after, 'b', top, top, "the rib's top");
    }
    SECTION("on the first side: left of the line seen down the normal (+Y here)")
    {
        m.run(addFeature("rib", 6, rib("first")));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 6).status == FeatureStatus::Ok);
        const auto face = findFace(bodyOf(*b, 'b').shape, [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Plane && near(s.centroid.y, 14, 1e-6) && s.centroid.z > 10;
        });
        CHECK(face);
    }
}

TEST_CASE("a rib that never meets the body says so", "[doc][rib]")
{
    Model m;
    bracket(m);
    // A line in the air above and beyond the bracket: square to it, up or down, there is nothing to meet.
    m.run(addFeature("sketch", 8, sketchProps(datum(5), SketchJson().point(1, 50, 40).point(2, 60, 40).line(3, 1, 2))));
    m.run(addFeature("rib", 9,
                     R"({"sketch":")" + uuid('f', 8) + R"(","thickness":4,"target":")" + uuid('b', 1) + R"("})"));
    const BuildResultPtr b = m.build();
    CHECK(report(*b, 9).status == FeatureStatus::Failed);
    CHECK_FALSE(report(*b, 9).message.empty());
}

TEST_CASE("sweep a circle along a sketch path, and cut along a model edge", "[doc][sweep]")
{
    Model m;
    // The profile: a circle of radius 2 on the YZ plane at the origin; the path: X from 0 to 30 on the XY plane.
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"yz"})", SketchJson().circleAt(1, 0, 0, 2))));
    m.run(addFeature("sketch", 3,
                     sketchProps(R"({"principal":"xy"})", SketchJson().point(1, 0, 0).point(2, 30, 0).line(3, 1, 2))));
    m.run(addFeature("sweep", 4,
                     R"({"sketch":")" + uuid('f', 2) + R"(","path":{"sketch":")" + uuid('f', 3) +
                         R"("},"operation":"new","target":")" + uuid('a', 1) + R"("})"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 4).status == FeatureStatus::Ok);
    CHECK(volumeOf(*b, 'a') == Catch::Approx(kPi * 4 * 30).epsilon(1e-6));
    // The swept wall follows a longer path.
    const FacePred wall = [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Cylinder && near(s.radius, 2, 1e-6);
    };
    m.run(editFeature("sketch", 3,
                      R"({"sketch":)" + SketchJson().point(1, 0, 0).point(2, 40, 0).line(3, 1, 2).json() + "}"));
    const BuildResultPtr after = m.build();
    INFO(reports(*after));
    REQUIRE(report(*after, 4).status == FeatureStatus::Ok);
    CHECK(volumeOf(*after, 'a') == Catch::Approx(kPi * 4 * 40).epsilon(1e-6));
    followed(*b, *after, 'a', wall, wall, "the swept wall");

    SECTION("cut along a model edge")
    {
        // A block 'b' 40 x 20 x 10 with an edge along X at y = 0, z = 0; the circle centred on it cuts a quarter.
        m.run(addFeature("sketch", 5, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 0, 0, 40, 20))));
        m.run(addFeature("extrude", 6, extrudeProps(5, "10", "new", 'b')));
        const BuildResultPtr block = m.build();
        const auto edge = findEdge(bodyOf(*block, 'b').shape, [](const kernel::CurveInfo& c) {
            return c.type == kernel::CurveType::Line && near(c.start.y, 0) && near(c.end.y, 0) && near(c.start.z, 0) &&
                   near(c.end.z, 0);
        });
        REQUIRE(edge);
        m.run(addFeature("sweep", 7,
                         R"({"sketch":")" + uuid('f', 2) + R"(","path":{"edges":[)" +
                             refJson(refTo(*block, 'b', *edge)) + R"(]},"operation":"cut","target":")" + uuid('b', 1) +
                             R"("})"));
        const BuildResultPtr cut = m.build();
        INFO(reports(*cut));
        REQUIRE(report(*cut, 7).status == FeatureStatus::Ok);
        CHECK(volumeOf(*cut, 'b') == Catch::Approx(40 * 20 * 10 - kPi * 4 * 40 / 4).epsilon(1e-6));
    }
}

TEST_CASE("loft a square into a smaller square, and cut with a loft", "[doc][loft]")
{
    Model m;
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, -10, -10, 10, 10))));
    m.run(addFeature("datum_plane", 3, R"({"base":{"principal":"xy"},"offset":10})"));
    m.run(addFeature("sketch", 4, sketchProps(datum(3), SketchJson().rect(1, -5, -5, 5, 5))));
    m.run(addFeature("loft", 5,
                     R"({"sections":[{"sketch":")" + uuid('f', 2) + R"("},{"sketch":")" + uuid('f', 4) +
                         R"("}],"ruled":true,"operation":"new","target":")" + uuid('a', 1) + R"("})"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 5).status == FeatureStatus::Ok);
    // A frustum of a square pyramid: h / 3 (A1 + A2 + sqrt(A1 A2)).
    CHECK(volumeOf(*b, 'a') == Catch::Approx(10.0 / 3 * (400 + 100 + 200)).epsilon(1e-6));
    // A side face follows a taller loft.
    const FacePred side = [](const kernel::SurfaceInfo& s) {
        return s.centroid.x > 5 && std::abs(s.centroid.y) < 1 && s.centroid.z > 0.5 && s.centroid.z < 14.5;
    };
    m.run(editFeature("datum_plane", 3, R"({"offset":15})"));
    const BuildResultPtr after = m.build();
    INFO(reports(*after));
    REQUIRE(report(*after, 5).status == FeatureStatus::Ok);
    CHECK(volumeOf(*after, 'a') == Catch::Approx(15.0 / 3 * (400 + 100 + 200)).epsilon(1e-6));
    // The far section moved: the side tilts, and the resolver cannot confirm it (Broken or Repaired, never wrong).
    followed(*b, *after, 'a', side, side, "a side of the loft (tilted)", false);

    SECTION("cut")
    {
        // A block 'b' from z = 2 to 8 cut by the same loft: the frustum's slice there.
        m.run(addFeature("datum_plane", 6, R"({"base":{"principal":"xy"},"offset":2})"));
        m.run(addFeature("sketch", 7, sketchProps(datum(6), SketchJson().rect(1, -20, -20, 20, 20))));
        m.run(addFeature("extrude", 8, extrudeProps(7, "6", "new", 'b')));
        m.run(addFeature("loft", 9,
                         R"({"sections":[{"sketch":")" + uuid('f', 2) + R"("},{"sketch":")" + uuid('f', 4) +
                             R"("}],"ruled":true,"operation":"cut","target":")" + uuid('b', 1) + R"("})"));
        const BuildResultPtr cut = m.build();
        INFO(reports(*cut));
        REQUIRE(report(*cut, 9).status == FeatureStatus::Ok);
        // The loft runs z 0..15, half-width 10 - 5 z / 15; between z = 2 and 8 its volume is the integral of (2w)^2.
        const auto area = [](double z) {
            const double w = 10 - 5 * z / 15;
            return 4 * w * w;
        };
        double sliced = 0;
        for (int i = 0; i < 6000; ++i) {
            sliced += area(2 + (i + 0.5) * 0.001) * 0.001;
        }
        CHECK(volumeOf(*cut, 'b') == Catch::Approx(40 * 40 * 6 - sliced).epsilon(1e-5));
    }
}

TEST_CASE("a loft joined to a base keeps its faces' names through an edit of the base", "[doc][loft]")
{
    Model m;
    // A base 'a' from z = -5 to 0, and a loft from z = 0 to 10 joined to it.
    m.run(addFeature("datum_plane", 1, R"({"base":{"principal":"xy"},"offset":-5})"));
    m.run(addFeature("sketch", 6, sketchProps(datum(1), SketchJson().rect(1, -20, -20, 20, 20))));
    m.run(addFeature("extrude", 7, extrudeProps(6, "5", "new", 'a')));
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, -10, -10, 10, 10))));
    m.run(addFeature("datum_plane", 3, R"({"base":{"principal":"xy"},"offset":10})"));
    m.run(addFeature("sketch", 4, sketchProps(datum(3), SketchJson().rect(1, -5, -5, 5, 5))));
    m.run(addFeature("loft", 5,
                     R"({"sections":[{"sketch":")" + uuid('f', 2) + R"("},{"sketch":")" + uuid('f', 4) +
                         R"("}],"ruled":true,"operation":"join","target":")" + uuid('a', 1) + R"("})"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 5).status == FeatureStatus::Ok);
    const FacePred side = [](const kernel::SurfaceInfo& s) {
        return s.centroid.x > 5 && std::abs(s.centroid.y) < 1 && s.centroid.z > 0.5 && s.centroid.z < 9.5;
    };
    const FacePred top = [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.z, 10, 1e-6);
    };
    // The base made deeper (down to z = -8): the loft is untouched.
    m.run(editFeature("datum_plane", 1, R"({"offset":-8})"));
    m.run(editFeature("extrude", 7, R"({"distance":8})"));
    const BuildResultPtr after = m.build();
    INFO(reports(*after));
    REQUIRE(report(*after, 5).status == FeatureStatus::Ok);
    followed(*b, *after, 'a', side, side, "a side of the loft");
    followed(*b, *after, 'a', top, top, "the loft's top");
}

TEST_CASE("a twisted sweep and a sweep along a guide", "[doc][sweep][twist]")
{
    Model m;
    // The path: X from 0 to 40 on the XY plane.
    m.run(addFeature("sketch", 3,
                     sketchProps(R"({"principal":"xy"})", SketchJson().point(1, 0, 0).point(2, 40, 0).line(3, 1, 2))));
    SECTION("a 4 x 2 bar turned a quarter, with a hole")
    {
        m.run(addFeature(
            "sketch", 2,
            sketchProps(R"({"principal":"yz"})", SketchJson().rect(1, -2, -1, 2, 1).circleAt(10, 0, 0, 0.5))));
        m.run(addFeature("sweep", 4,
                         R"({"sketch":")" + uuid('f', 2) + R"(","path":{"sketch":")" + uuid('f', 3) +
                             R"("},"twist":"90 deg","operation":"new","target":")" + uuid('a', 1) + R"("})"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 4).status == FeatureStatus::Ok);
        // A twist keeps every section's area (Cavalieri).
        CHECK(volumeOf(*b, 'a') == Catch::Approx((8 - kPi * 0.25) * 40).epsilon(1e-5));
        // The end cap is the section turned a quarter: 2 wide in Y, 4 tall in Z.
        const auto end = findFace(bodyOf(*b, 'a').shape, [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Plane && near(s.centroid.x, 40, 1e-6);
        });
        REQUIRE(end);
        const auto info = kernel::surfaceInfo(bodyOf(*b, 'a').shape, *end);
        REQUIRE(info);
        CHECK(info->bounds.max.y - info->bounds.min.y == Catch::Approx(2).margin(1e-5));
        CHECK(info->bounds.max.z - info->bounds.min.z == Catch::Approx(4).margin(1e-5));
        // A longer path: the end cap follows. (The twisted sides change shape with the rate of turn: the resolver
        // cannot tell them the same, and says so.)
        const FacePred cap = [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Plane && s.centroid.x > 1;
        };
        m.run(editFeature("sketch", 3,
                          R"({"sketch":)" + SketchJson().point(1, 0, 0).point(2, 50, 0).line(3, 1, 2).json() + "}"));
        const BuildResultPtr after = m.build();
        INFO(reports(*after));
        REQUIRE(report(*after, 4).status == FeatureStatus::Ok);
        CHECK(volumeOf(*after, 'a') == Catch::Approx((8 - kPi * 0.25) * 50).epsilon(1e-5));
        followed(*b, *after, 'a', cap, cap, "the twisted sweep's end cap");
        // A larger hole leaves the outer twisted sides as they were: they follow.
        const FacePred side = [](const kernel::SurfaceInfo& s) {
            return s.type != kernel::SurfaceType::Plane && std::hypot(s.centroid.y, s.centroid.z) > 0.3;
        };
        m.run(editFeature("sketch", 2,
                          R"({"sketch":)" + SketchJson().rect(1, -2, -1, 2, 1).circleAt(10, 0, 0, 0.6).json() + "}"));
        const BuildResultPtr wider = m.build();
        INFO(reports(*wider));
        REQUIRE(report(*wider, 4).status == FeatureStatus::Ok);
        CHECK(volumeOf(*wider, 'a') == Catch::Approx((8 - kPi * 0.36) * 50).epsilon(1e-5));
        followed(*after, *wider, 'a', side, side, "a twisted side");
    }
    SECTION("a twist along a bent path is refused")
    {
        m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"yz"})", SketchJson().rect(1, -2, -1, 2, 1))));
        m.run(addFeature(
            "sketch", 5,
            sketchProps(R"({"principal":"xy"})",
                        SketchJson().point(1, 0, 0).point(2, 40, 0).point(3, 40, 20).line(4, 1, 2).line(5, 2, 3))));
        m.run(addFeature("sweep", 6,
                         R"({"sketch":")" + uuid('f', 2) + R"(","path":{"sketch":")" + uuid('f', 5) +
                             R"("},"twist":"90 deg","operation":"new","target":")" + uuid('a', 1) + R"("})"));
        const BuildResultPtr b = m.build();
        CHECK(report(*b, 6).status == FeatureStatus::Failed);
        CHECK(report(*b, 6).message.find("straight path") != std::string::npos);
    }
    SECTION("a circle along a guide that moves away from the path: a frustum")
    {
        // The circle of radius 2 about the path; the guide from its edge at (0, 2, 0) to (40, 4, 0).
        m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"yz"})", SketchJson().circleAt(1, 0, 0, 2))));
        m.run(addFeature(
            "sketch", 5,
            sketchProps(R"({"principal":"xy"})", SketchJson().point(1, 40, 4).point(2, 0, 2).line(3, 1, 2))));
        m.run(addFeature("sweep", 6,
                         R"({"sketch":")" + uuid('f', 2) + R"(","path":{"sketch":")" + uuid('f', 3) +
                             R"("},"guide":{"sketch":")" + uuid('f', 5) + R"("},"operation":"new","target":")" +
                             uuid('a', 1) + R"("})"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 6).status == FeatureStatus::Ok);
        // The radius grows from 2 to 4: pi L (r0^2 + r0 r1 + r1^2) / 3.
        CHECK(volumeOf(*b, 'a') == Catch::Approx(kPi * 40 * (4 + 8 + 16) / 3).epsilon(1e-4));
        // A square along a guide from its corner: OCCT cannot follow it, and the message says so.
        m.run(addFeature("sketch", 7, sketchProps(R"({"principal":"yz"})", SketchJson().rect(1, -2, -2, 2, 2))));
        m.run(addFeature(
            "sketch", 8,
            sketchProps(R"({"principal":"xy"})", SketchJson().point(1, 0, 2).point(2, 40, 4).line(3, 1, 2))));
        m.run(addFeature("sweep", 9,
                         R"({"sketch":")" + uuid('f', 7) + R"(","path":{"sketch":")" + uuid('f', 3) +
                             R"("},"guide":{"sketch":")" + uuid('f', 8) + R"("},"operation":"new","target":")" +
                             uuid('c', 1) + R"("})"));
        const BuildResultPtr square = m.build();
        CHECK(report(*square, 9).status == FeatureStatus::Failed);
        INFO(report(*square, 9).message);
        CHECK(report(*square, 9).message.find("guide") != std::string::npos);
    }
}

TEST_CASE("a loft through sections with holes", "[doc][loft][holes]")
{
    Model m;
    // A 20 x 20 square with a hole of radius 4 at its centre, to a 12 x 12 square 20 above with a hole of radius 2.
    m.run(
        addFeature("sketch", 2,
                   sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, -10, -10, 10, 10).circleAt(10, 0, 0, 4))));
    m.run(addFeature("datum_plane", 3, R"({"base":{"principal":"xy"},"offset":20})"));
    m.run(addFeature("sketch", 4, sketchProps(datum(3), SketchJson().rect(1, -6, -6, 6, 6).circleAt(10, 0, 0, 2))));
    const auto loft = [&](bool ruled) {
        return R"({"sections":[{"sketch":")" + uuid('f', 2) + R"("},{"sketch":")" + uuid('f', 4) + R"("}],"ruled":)" +
               (ruled ? std::string("true") : std::string("false")) + R"(,"operation":"new","target":")" +
               uuid('a', 1) + R"("})";
    };
    m.run(addFeature("loft", 5, loft(true)));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 5).status == FeatureStatus::Ok);
    // The square frustum less the conical one: h / 3 (A1 + A2 + sqrt(A1 A2)) each.
    const double outer = 20.0 / 3 * (400 + 144 + 240);
    const double hole = kPi * 20.0 / 3 * (16 + 4 + 8);
    CHECK(volumeOf(*b, 'a') == Catch::Approx(outer - hole).epsilon(1e-6));
    // The hole's wall is named from the first section's circle: it follows a wider outline at the top (a wider
    // hole changes the wall's cone, and the resolver says it cannot tell it the same).
    const FacePred wall = [](const kernel::SurfaceInfo& s) {
        return s.type != kernel::SurfaceType::Plane && std::abs(s.centroid.x) < 1e-6 && std::abs(s.centroid.y) < 1e-6;
    };
    m.run(editFeature("sketch", 4,
                      R"({"sketch":)" + SketchJson().rect(1, -7, -7, 7, 7).circleAt(10, 0, 0, 2).json() + "}"));
    const BuildResultPtr after = m.build();
    INFO(reports(*after));
    REQUIRE(report(*after, 5).status == FeatureStatus::Ok);
    CHECK(volumeOf(*after, 'a') == Catch::Approx(20.0 / 3 * (400 + 196 + 280) - hole).epsilon(1e-6));
    followed(*b, *after, 'a', wall, wall, "the hole's wall");
    // A section without the hole is refused with a message.
    m.run(editFeature("sketch", 4, R"({"sketch":)" + SketchJson().rect(1, -6, -6, 6, 6).json() + "}"));
    const BuildResultPtr bad = m.build();
    CHECK(report(*bad, 5).status == FeatureStatus::Failed);
    CHECK(report(*bad, 5).message.find("as many in every section") != std::string::npos);
}
