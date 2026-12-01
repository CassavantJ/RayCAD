// Feature gap B9, reference geometry: the datum plane's modes (angle, three points, mid-plane, tangent), datum axes
// and datum points, checked through features that use them (a split by the plane, a pattern about the axis).
#include "parametric_test_util.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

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
    std::string fails(const Command& c)
    {
        const ICommandHandler* handler = builtinCommandRegistry()->find(c.name);
        REQUIRE(handler != nullptr);
        auto next = handler->apply(state, c.argsJson);
        if (next) {
            FAIL(c.name << " should have failed");
        }
        return next.error().message;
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

// Block 'b' 40 x 20 x 10 at the origin (features 2, 3).
void block(Model& m)
{
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 0, 0, 40, 20))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
}

std::string datum(std::uint64_t n)
{
    return R"({"datum":")" + uuid('f', n) + R"("})";
}

// Splits body 'b' by datum plane `plane` (feature 9) into 'b' and 'a'; returns the build.
BuildResultPtr splitBy(Model& m, std::uint64_t plane)
{
    m.run(addFeature("split_body", 9,
                     R"({"body":")" + uuid('b', 1) + R"(","plane":)" + datum(plane) + R"(,"newBody":")" + uuid('a', 1) +
                         R"("})"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 9).status == FeatureStatus::Ok);
    return b;
}

std::string xyz(double x, double y, double z)
{
    return R"({"xyz":[)" + num(x) + "," + num(y) + "," + num(z) + "]}";
}

} // namespace

TEST_CASE("datum plane through three points", "[doc][b9]")
{
    Model m;
    block(m);
    m.run(addFeature("datum_plane", 5,
                     R"({"mode":"three_points","points":[)" + xyz(0, 0, 4) + "," + xyz(1, 0, 4) + "," + xyz(0, 1, 4) +
                         "]}"));
    const BuildResultPtr b = splitBy(m, 5);
    CHECK(volumeOf(*b, 'a') == Catch::Approx(40 * 20 * 6).epsilon(1e-6));
    CHECK(kernel::bounds(bodyOf(*b, 'a').shape).min.z == Catch::Approx(4).margin(1e-6));
    // Three points on one line: the datum fails with a message (the points are only known at the rebuild).
    m.run(addFeature("datum_plane", 6,
                     R"({"mode":"three_points","points":[)" + xyz(0, 0, 4) + "," + xyz(1, 0, 4) + "," + xyz(2, 0, 4) +
                         "]}"));
    const BuildResultPtr bad = m.build();
    CHECK(report(*bad, 6).status == FeatureStatus::Failed);
    CHECK(report(*bad, 6).message.find("one line") != std::string::npos);
}

TEST_CASE("datum plane at an angle about a datum axis", "[doc][b9]")
{
    Model m;
    block(m);
    // A datum axis along Z through (20, 0): through two points.
    m.run(addFeature("datum_axis", 5, R"({"points":[)" + xyz(20, 0, 0) + "," + xyz(20, 0, 1) + "]}"));
    SECTION("0 degrees: the base's normal kept, through the axis")
    {
        m.run(addFeature("datum_plane", 6,
                         R"({"mode":"angle","base":{"principal":"yz"},"axis":)" + datum(5) + R"(,"angle":0})"));
        const BuildResultPtr b = splitBy(m, 6);
        CHECK(volumeOf(*b, 'a') == Catch::Approx(20 * 20 * 10).epsilon(1e-6));
    }
    SECTION("45 degrees")
    {
        m.run(addFeature("datum_plane", 6,
                         R"({"mode":"angle","base":{"principal":"yz"},"axis":)" + datum(5) + R"(,"angle":"45 deg"})"));
        const BuildResultPtr b = splitBy(m, 6);
        // In front: x + y > 20 over the 40 x 20 block, 800 - 200 mm2.
        CHECK(volumeOf(*b, 'a') == Catch::Approx(600 * 10).epsilon(1e-6));
    }
}

TEST_CASE("datum plane half way between two planes", "[doc][b9]")
{
    Model m;
    block(m);
    m.run(addFeature("datum_plane", 5, R"({"base":{"principal":"yz"},"offset":40})"));
    m.run(addFeature("datum_plane", 6, R"({"mode":"mid_plane","base":{"principal":"yz"},"base2":)" + datum(5) + "}"));
    const BuildResultPtr b = splitBy(m, 6);
    CHECK(volumeOf(*b, 'a') == Catch::Approx(20 * 20 * 10).epsilon(1e-6));
    CHECK(kernel::bounds(bodyOf(*b, 'a').shape).min.x == Catch::Approx(20).margin(1e-6));
}

TEST_CASE("datum plane tangent to a cylinder, then offset", "[doc][b9]")
{
    Model m;
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().circleAt(1, 0, 0, 10))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    const BuildResultPtr first = m.build();
    const auto wall = findFace(bodyOf(*first, 'b').shape,
                               [](const kernel::SurfaceInfo& s) { return s.type == kernel::SurfaceType::Cylinder; });
    REQUIRE(wall);
    const std::string face = refJson(refTo(*first, 'b', *wall));
    // Tangent at x = 10 (normal +x), moved 5 back along it: x = 5.
    m.run(addFeature("datum_plane", 5,
                     R"({"mode":"tangent","base":{"principal":"yz"},"face":)" + face + R"(,"offset":-5})"));
    const BuildResultPtr b = splitBy(m, 5);
    const double segment = 100 * std::acos(0.5) - 5 * std::sqrt(75.0);
    CHECK(volumeOf(*b, 'a') == Catch::Approx(segment * 10).epsilon(1e-6));
}

TEST_CASE("datum axis where two planes meet, and a datum point, drive a circular pattern", "[doc][b9]")
{
    Model m;
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().circleAt(1, 0, 0, 30))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    m.run(addFeature("datum_plane", 4, R"({"base":{"principal":"xy"},"offset":10})"));
    m.run(addFeature("sketch", 5, sketchProps(datum(4), SketchJson().point(1, 20, 0))));
    m.run(addFeature("hole", 6,
                     R"({"sketch":")" + uuid('f', 5) + R"(","target":")" + uuid('b', 1) +
                         R"(","kind":"simple","diameter":6,"end":"through"})"));
    // The Z axis as the line where XZ and YZ meet.
    m.run(addFeature("datum_axis", 7, R"({"planes":[{"principal":"xz"},{"principal":"yz"}]})"));
    m.run(addFeature("circular_pattern", 8,
                     R"({"axis":)" + datum(7) + R"(,"count":4,"features":[")" + uuid('f', 6) + R"("],"body":")" +
                         uuid('b', 1) + R"("})"));
    // A datum point at the centre of the disc's top edge, and an axis from it straight down.
    const BuildResultPtr first = m.build();
    INFO(reports(*first));
    REQUIRE(report(*first, 8).status == FeatureStatus::Ok);
    CHECK(volumeOf(*first, 'b') == Catch::Approx(kPi * 900 * 10 - 4 * kPi * 9 * 10).epsilon(1e-6));
    const auto rim = findEdge(bodyOf(*first, 'b').shape, [](const kernel::CurveInfo& c) {
        return c.type == kernel::CurveType::Circle && near(c.radius, 30) && near(c.center.z, 10);
    });
    REQUIRE(rim);
    m.run(addFeature("datum_point", 10, R"({"center":)" + refJson(refTo(*first, 'b', *rim)) + "}"));
    m.run(addFeature("datum_axis", 11, R"({"points":[)" + datum(10) + "," + xyz(0, 0, 0) + "]}"));
    m.run(editFeature("circular_pattern", 8, R"({"axis":)" + datum(7) + "}"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    CHECK(report(*b, 10).status == FeatureStatus::Ok);
    CHECK(report(*b, 11).status == FeatureStatus::Ok);
    // A datum point named before it exists is refused.
    CHECK_FALSE(
        m.fails(addFeature("datum_axis", 12, R"({"points":[)" + datum(20) + "," + xyz(0, 0, 0) + "]}")).empty());
}

TEST_CASE("an old datum plane (no mode) reads and builds as before", "[doc][b9]")
{
    Model m;
    block(m);
    m.run(addFeature("datum_plane", 5, R"({"base":{"principal":"yz"},"offset":15,"flip":true})"));
    const BuildResultPtr b = splitBy(m, 5);
    // Flipped: the normal points to -x, so the new body is the part below x = 15.
    CHECK(volumeOf(*b, 'a') == Catch::Approx(15 * 20 * 10).epsilon(1e-6));
}
