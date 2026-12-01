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

namespace {

std::string ref(const BuildResult& b, char body, kernel::SubId sub)
{
    return refJson(refTo(b, body, sub));
}

kernel::SubId planarFaceAt(const BuildResult& b, char body, const std::function<bool(const kernel::SurfaceInfo&)>& p)
{
    const auto face = findFace(bodyOf(b, body).shape, [&](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && p(s);
    });
    REQUIRE(face);
    return *face;
}

// Block 'b' (z 0..10) and a plate 'c' above it (z 20..25), with a datum at z = 10 (4) and one at z = 20 (5).
void blockAndPlate(Model& m)
{
    block(m);
    m.run(addFeature("datum_plane", 4, R"({"base":{"principal":"xy"},"offset":10})"));
    m.run(addFeature("datum_plane", 5, R"({"base":{"principal":"xy"},"offset":20})"));
    m.run(addFeature("sketch", 6, sketchProps(datum(5), SketchJson().rect(1, 0, 0, 40, 20))));
    m.run(addFeature("extrude", 7, extrudeProps(6, "5", "new", 'c')));
    m.run(addFeature("sketch", 8, sketchProps(datum(4), SketchJson().circleAt(1, 20, 10, 3))));
}

std::string bossProps(const std::string& extent)
{
    return R"({"sketch":")" + uuid('f', 8) + R"(","operation":"join","target":")" + uuid('b', 1) + R"(",)" + extent +
           "}";
}

const double kBoss = kPi * 9; // the boss's section

} // namespace

TEST_CASE("extrude up to a face, short of it, and up to a vertex", "[doc][b9][extent]")
{
    Model m;
    blockAndPlate(m);
    const BuildResultPtr before = m.build();
    const std::string under = ref(
        *before, 'c', planarFaceAt(*before, 'c', [](const kernel::SurfaceInfo& s) { return near(s.centroid.z, 20); }));
    SECTION("up to face")
    {
        m.run(addFeature("extrude", 9, bossProps(R"("extent":"up_to_face","to":)" + under)));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 9).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10 + kBoss * 10).epsilon(1e-6));
    }
    SECTION("offset from face")
    {
        m.run(addFeature("extrude", 9, bossProps(R"("extent":"offset_from_face","offset":2,"to":)" + under)));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 9).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10 + kBoss * 8).epsilon(1e-6));
    }
    SECTION("up to vertex")
    {
        const auto corner = [&] {
            const kernel::Shape& c = bodyOf(*before, 'c').shape;
            for (std::uint32_t i = 0; i < c.count(kernel::SubKind::Vertex); ++i) {
                auto p = kernel::vertexPoint(c, kernel::SubId{kernel::SubKind::Vertex, i});
                if (p && near(p->z, 20)) {
                    return kernel::SubId{kernel::SubKind::Vertex, i};
                }
            }
            FAIL_CHECK("no vertex at z = 20");
            return kernel::SubId{};
        }();
        m.run(addFeature("extrude", 9, bossProps(R"("extent":"up_to_vertex","to":)" + ref(*before, 'c', corner))));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 9).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10 + kBoss * 10).epsilon(1e-6));
    }
}

TEST_CASE("extrude up to next, and two directions", "[doc][b9][extent]")
{
    Model m;
    blockAndPlate(m);
    SECTION("a cut from above the block goes through its first run of material")
    {
        m.run(addFeature("sketch", 10, sketchProps(datum(5), SketchJson().circleAt(1, 20, 10, 3))));
        m.run(addFeature("extrude", 11,
                         R"({"sketch":")" + uuid('f', 10) + R"(","operation":"cut","target":")" + uuid('b', 1) +
                             R"(","direction":"reverse","extent":"up_to_next"})"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 11).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10 - kBoss * 10).epsilon(1e-6));
        // COMPATIBILITY: the run ends on a plane square to the cut, so the cut is built as before the exact end: the
        // same shape, and the same names, as the cut 20 mm down.
        Model same;
        blockAndPlate(same);
        same.run(addFeature("sketch", 10, sketchProps(datum(5), SketchJson().circleAt(1, 20, 10, 3))));
        same.run(addFeature("extrude", 11,
                            R"({"sketch":")" + uuid('f', 10) + R"(","operation":"cut","target":")" + uuid('b', 1) +
                                R"(","direction":"reverse","distance":20})"));
        const BuildResultPtr d = same.build();
        REQUIRE(report(*d, 11).status == FeatureStatus::Ok);
        const BuiltBody& got = bodyOf(*b, 'b');
        const BuiltBody& want = bodyOf(*d, 'b');
        CHECK(got.shape.contentHash() == want.shape.contentHash());
        for (std::uint32_t i = 0; i < got.shape.count(kernel::SubKind::Face); ++i) {
            const kernel::SubId f{kernel::SubKind::Face, i};
            const auto a = got.map.namesOf(f);
            const auto w = want.map.namesOf(f);
            CHECK(std::vector<Hash256>(a.begin(), a.end()) == std::vector<Hash256>(w.begin(), w.end()));
        }
    }
    SECTION("a join with nothing of its body in the way says so")
    {
        m.run(addFeature("extrude", 9, bossProps(R"("extent":"up_to_next")")));
        const BuildResultPtr b = m.build();
        CHECK(report(*b, 9).status == FeatureStatus::Failed);
        CHECK(report(*b, 9).message.find("nothing in the way") != std::string::npos);
    }
    SECTION("two directions")
    {
        m.run(addFeature("extrude", 9,
                         R"({"sketch":")" + uuid('f', 8) + R"(","operation":"new","target":")" + uuid('d', 1) +
                             R"(","distance":5,"distance2":3})"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 9).status == FeatureStatus::Ok);
        const Box3 box = kernel::bounds(bodyOf(*b, 'd').shape);
        CHECK(box.min.z == Catch::Approx(7).margin(1e-6));
        CHECK(box.max.z == Catch::Approx(15).margin(1e-6));
    }
}

TEST_CASE("extrude up to a face at an angle", "[doc][b9][extent]")
{
    Model m;
    // A wedge 'c': the triangle (0, 20), (40, 40), (0, 40) in X and Z, 30 deep across Y; its sloped face faces down.
    m.run(addFeature(
        "sketch", 2,
        sketchProps(
            R"({"principal":"xz"})",
            SketchJson().point(1, 0, 20).point(2, 40, 40).point(3, 0, 40).line(4, 1, 2).line(5, 2, 3).line(6, 3, 1))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "30", "new", 'c', R"(,"symmetric":true)")));
    const BuildResultPtr before = m.build();
    INFO(reports(*before));
    const std::string slope = ref(*before, 'c', planarFaceAt(*before, 'c', [](const kernel::SurfaceInfo& s) {
        return near(s.centroid.x, 20, 1e-3) && near(s.centroid.z, 30, 1e-3);
    }));
    m.run(addFeature("sketch", 4, sketchProps(R"({"principal":"xy"})", SketchJson().circleAt(1, 20, 0, 3))));
    m.run(addFeature("extrude", 5,
                     R"({"sketch":")" + uuid('f', 4) + R"(","operation":"new","target":")" + uuid('d', 1) +
                         R"(","extent":"up_to_face","to":)" + slope + "}"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 5).status == FeatureStatus::Ok);
    // Up to z = 20 + x / 2 over the disc about x = 20: its mean height, 30.
    CHECK(volumeOf(*b, 'd') == Catch::Approx(kBoss * 30).epsilon(1e-6));
}

TEST_CASE("revolve mid-plane and up to a face", "[doc][b9][extent]")
{
    Model m;
    // A 10 x 10 square from x = 10 to 20 on the XZ plane, turned about Z.
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xz"})", SketchJson().rect(1, 10, 0, 20, 10))));
    const std::string revolve = R"({"sketch":")" + uuid('f', 2) +
                                R"(","axis":{"principal":"z"},"operation":"new",)"
                                R"("target":")" +
                                uuid('b', 1) + "\"";
    const double ring = kPi * (400 - 100) * 10; // the full turn
    SECTION("mid-plane: 90 degrees, half each side")
    {
        m.run(addFeature("revolve", 3, revolve + R"(,"angle":"90 deg","symmetric":true})"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 3).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'b') == Catch::Approx(ring / 4).epsilon(1e-6));
        // Symmetric about the sketch plane (XZ): as far to -Y as to +Y.
        const Box3 box = kernel::bounds(bodyOf(*b, 'b').shape);
        CHECK(box.min.y == Catch::Approx(-box.max.y).margin(1e-6));
    }
    SECTION("up to a face through the axis")
    {
        // A plate 'c' on the YZ plane (x = 0 face holds the Z axis), reaching along +Y.
        m.run(addFeature("sketch", 4, sketchProps(R"({"principal":"yz"})", SketchJson().rect(1, 5, 0, 30, 10))));
        m.run(addFeature("extrude", 5, extrudeProps(4, "2", "new", 'c')));
        const BuildResultPtr before = m.build();
        const std::string face =
            ref(*before, 'c',
                planarFaceAt(*before, 'c', [](const kernel::SurfaceInfo& s) { return near(s.centroid.x, 0, 1e-6); }));
        m.run(addFeature("revolve", 6, revolve + R"(,"extent":"up_to_face","to":)" + face + "}"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 6).status == FeatureStatus::Ok);
        // From the +X side of the XZ plane to the +Y half of the YZ plane: a quarter turn.
        CHECK(volumeOf(*b, 'b') == Catch::Approx(ring / 4).epsilon(1e-6));
    }
}

namespace {

// A cylinder 'c' of radius `r` along X (x 0..40) about the line y = 0, z = 30 (features 2, 3).
void cylinder(Model& m, double r = 10)
{
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"yz"})", SketchJson().circleAt(1, 0, 30, r))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "40", "new", 'c')));
}

std::string cylinderFace(const BuildResult& b)
{
    const auto face = findFace(bodyOf(b, 'c').shape, [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Cylinder && near(s.origin.y, 0, 1e-6) && near(s.origin.z, 30, 1e-6);
    });
    REQUIRE(face);
    return ref(b, 'c', *face);
}

// The area under a chord of a circle of radius r, from -h to h across: the integral of sqrt(r^2 - y^2).
double underArc(double r, double h)
{
    return h * std::sqrt(r * r - h * h) + r * r * std::asin(h / r);
}

} // namespace

TEST_CASE("extrude up to a cylindrical face, from outside, short of it and from inside", "[doc][b9][extent]")
{
    Model m;
    cylinder(m);
    const BuildResultPtr before = m.build();
    INFO(reports(*before));
    const std::string face = cylinderFace(*before);
    const auto bar = [&](const std::string& plane, const std::string& extent) {
        m.run(addFeature("sketch", 4, sketchProps(plane, SketchJson().rect(1, 5, -3, 15, 3))));
        m.run(addFeature("extrude", 5,
                         R"({"sketch":")" + uuid('f', 4) + R"(","operation":"new","target":")" + uuid('d', 1) +
                             R"(",)" + extent + R"(,"to":)" + face + "}"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 5).status == FeatureStatus::Ok);
        return b;
    };
    SECTION("from below, up to the underside")
    {
        // A 10 x 6 bar from z = 0 to 30 - sqrt(100 - y^2).
        const BuildResultPtr b = bar(R"({"principal":"xy"})", R"("extent":"up_to_face")");
        CHECK(volumeOf(*b, 'd') == Catch::Approx(10 * (6 * 30 - underArc(10, 3))).epsilon(1e-6));
        // Its end is the cylinder's: a cylindrical face of radius 10.
        const auto end = findFace(bodyOf(*b, 'd').shape, [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Cylinder && near(s.radius, 10, 1e-6);
        });
        CHECK(end);
    }
    SECTION("2 mm short of it")
    {
        const BuildResultPtr b = bar(R"({"principal":"xy"})", R"("extent":"offset_from_face","offset":2)");
        CHECK(volumeOf(*b, 'd') == Catch::Approx(10 * (6 * 30 - underArc(12, 3))).epsilon(1e-6));
    }
    SECTION("from inside, up to the top")
    {
        m.run(addFeature("datum_plane", 6, R"({"base":{"principal":"xy"},"offset":30})"));
        m.run(addFeature("sketch", 4, sketchProps(datum(6), SketchJson().rect(1, 5, -3, 15, 3))));
        m.run(addFeature("extrude", 5,
                         R"({"sketch":")" + uuid('f', 4) + R"(","operation":"new","target":")" + uuid('d', 1) +
                             R"(","extent":"up_to_face","to":)" + face + "}"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 5).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'd') == Catch::Approx(10 * underArc(10, 3)).epsilon(1e-6));
    }
    SECTION("a profile wider than the cylinder is refused")
    {
        m.run(addFeature("sketch", 4, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 5, -15, 15, 15))));
        m.run(addFeature("extrude", 5,
                         R"({"sketch":")" + uuid('f', 4) + R"(","operation":"new","target":")" + uuid('d', 1) +
                             R"(","extent":"up_to_face","to":)" + face + "}"));
        const BuildResultPtr b = m.build();
        CHECK(report(*b, 5).status == FeatureStatus::Failed);
        CHECK(report(*b, 5).message.find("does not stop the whole profile") != std::string::npos);
    }
}

TEST_CASE("the faces of an extrusion up to a cylinder follow an upstream edit", "[doc][b9][extent][naming]")
{
    Model m;
    cylinder(m);
    const BuildResultPtr before = m.build();
    const std::string face = cylinderFace(*before);
    m.run(addFeature("sketch", 4, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 5, -3, 15, 3))));
    m.run(addFeature("extrude", 5,
                     R"({"sketch":")" + uuid('f', 4) + R"(","operation":"new","target":")" + uuid('d', 1) +
                         R"(","extent":"up_to_face","to":)" + face + "}"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 5).status == FeatureStatus::Ok);
    const kernel::Shape& bar = bodyOf(*b, 'd').shape;
    const auto end =
        findFace(bar, [](const kernel::SurfaceInfo& s) { return s.type == kernel::SurfaceType::Cylinder; });
    const auto side = findFace(bar, [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.x, 5, 1e-6);
    });
    REQUIRE(end);
    REQUIRE(side);
    const naming::TopoRef endRef = refTo(*b, 'd', *end);
    const naming::TopoRef sideRef = refTo(*b, 'd', *side);
    // The cylinder grows to radius 12 (its sketch edited): the bar's end follows it, its side stays at x = 5.
    m.run(editFeature("sketch", 2, R"({"sketch":)" + SketchJson().circleAt(1, 0, 30, 12).json() + "}"));
    const BuildResultPtr after = m.build();
    INFO(reports(*after));
    REQUIRE(report(*after, 5).status == FeatureStatus::Ok);
    CHECK(volumeOf(*after, 'd') == Catch::Approx(10 * (6 * 30 - underArc(12, 3))).epsilon(1e-6));
    const kernel::Shape& moved = bodyOf(*after, 'd').shape;
    for (const auto& [r, cylindrical] : {std::pair{endRef, true}, std::pair{sideRef, false}}) {
        const naming::Resolved got = resolveOn(*after, 'd', r);
        INFO("cylindrical " << cylindrical);
        INFO(static_cast<int>(got.state) << ": " << got.reason);
        CHECK(got.state == naming::ResolveState::Exact);
        REQUIRE(got.usable());
        for (const kernel::SubId& sub : got.elements) {
            auto info = kernel::surfaceInfo(moved, sub);
            REQUIRE(info);
            if (cylindrical) {
                CHECK(info->type == kernel::SurfaceType::Cylinder);
                CHECK(info->radius == Catch::Approx(12));
            } else {
                CHECK(info->type == kernel::SurfaceType::Plane);
                CHECK(info->centroid.x == Catch::Approx(5));
            }
        }
    }
}

TEST_CASE("a cut up to next ends on the curved face its run of material ends at", "[doc][b9][extent]")
{
    Model m;
    // The cylinder (z 20..40 about y = 0), a foot under its far half (x 20..40) and a ledge along y 7..10 up to
    // z = 22.5, joined through the foot: under the near half (x < 20) the ledge stays clear of the cylinder (its
    // underside is above z = 22.86 for y >= 7).
    cylinder(m);
    m.run(addFeature("sketch", 4, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 20, -10, 40, 10))));
    m.run(addFeature("extrude", 5, extrudeProps(4, "25", "join", 'c')));
    m.run(addFeature("sketch", 6, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 0, 7, 40, 10))));
    m.run(addFeature("extrude", 7, extrudeProps(6, "22.5", "join", 'c')));
    m.run(addFeature("datum_plane", 8, R"({"base":{"principal":"xy"},"offset":50})"));
    const BuildResultPtr before = m.build();
    INFO(reports(*before));
    REQUIRE(report(*before, 7).status == FeatureStatus::Ok);
    const double whole = volumeOf(*before, 'c');
    // Down from z = 50 over x 5..15, y -9..9: the first run is the cylinder, whose underside reaches z = 20 at y = 0;
    // the ledge (z up to 22.5) is the next run and keeps its material.
    m.run(addFeature("sketch", 9, sketchProps(datum(8), SketchJson().rect(1, 5, -9, 15, 9))));
    m.run(addFeature("extrude", 10,
                     R"({"sketch":")" + uuid('f', 9) + R"(","operation":"cut","target":")" + uuid('c', 1) +
                         R"(","direction":"reverse","extent":"up_to_next"})"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 10).status == FeatureStatus::Ok);
    CHECK(volumeOf(*b, 'c') == Catch::Approx(whole - 10 * 2 * underArc(10, 9)).epsilon(1e-6));
    // A wall of the cut follows a wider profile.
    const auto wall = findFace(bodyOf(*b, 'c').shape, [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.x, 5, 1e-6);
    });
    REQUIRE(wall);
    const naming::TopoRef wallRef = refTo(*b, 'c', *wall);
    m.run(editFeature("sketch", 9, R"({"sketch":)" + SketchJson().rect(1, 3, -9, 15, 9).json() + "}"));
    const BuildResultPtr after = m.build();
    INFO(reports(*after));
    REQUIRE(report(*after, 10).status == FeatureStatus::Ok);
    CHECK(volumeOf(*after, 'c') == Catch::Approx(whole - 12 * 2 * underArc(10, 9)).epsilon(1e-6));
    const naming::Resolved got = resolveOn(*after, 'c', wallRef);
    INFO(static_cast<int>(got.state) << ": " << got.reason);
    CHECK(got.state == naming::ResolveState::Exact);
    REQUIRE(got.usable());
    for (const kernel::SubId& sub : got.elements) {
        auto info = kernel::surfaceInfo(bodyOf(*after, 'c').shape, sub);
        REQUIRE(info);
        CHECK(info->centroid.x == Catch::Approx(3));
    }
}

TEST_CASE("the faces of the B9 extents follow upstream edits", "[doc][b9][extent][naming]")
{
    Model m;
    const auto exact = [&](const BuildResult& b, char body, const naming::TopoRef& r,
                           const std::function<bool(const kernel::SurfaceInfo&)>& where) {
        const naming::Resolved got = resolveOn(b, body, r);
        INFO(static_cast<int>(got.state) << ": " << got.reason);
        CHECK(got.state == naming::ResolveState::Exact);
        REQUIRE(got.usable());
        for (const kernel::SubId& sub : got.elements) {
            auto info = kernel::surfaceInfo(bodyOf(b, body).shape, sub);
            REQUIRE(info);
            CHECK(where(*info));
        }
    };
    SECTION("up to a face at an angle: the slope made steeper")
    {
        const auto wedge = [](double top) {
            return SketchJson()
                .point(1, 0, 20)
                .point(2, 40, top)
                .point(3, 0, top)
                .line(4, 1, 2)
                .line(5, 2, 3)
                .line(6, 3, 1);
        };
        m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xz"})", wedge(40))));
        m.run(addFeature("extrude", 3, extrudeProps(2, "30", "new", 'c', R"(,"symmetric":true)")));
        const BuildResultPtr before = m.build();
        const std::string slope = ref(*before, 'c', planarFaceAt(*before, 'c', [](const kernel::SurfaceInfo& s) {
            return near(s.centroid.x, 20, 1e-3) && near(s.centroid.z, 30, 1e-3);
        }));
        m.run(addFeature("sketch", 4, sketchProps(R"({"principal":"xy"})", SketchJson().circleAt(1, 20, 0, 3))));
        m.run(addFeature("extrude", 5,
                         R"({"sketch":")" + uuid('f', 4) + R"(","operation":"new","target":")" + uuid('d', 1) +
                             R"(","extent":"up_to_face","to":)" + slope + "}"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 5).status == FeatureStatus::Ok);
        const kernel::Shape& rod = bodyOf(*b, 'd').shape;
        const auto end = findFace(
            rod, [](const kernel::SurfaceInfo& s) { return s.type == kernel::SurfaceType::Plane && s.centroid.z > 1; });
        const auto side =
            findFace(rod, [](const kernel::SurfaceInfo& s) { return s.type == kernel::SurfaceType::Cylinder; });
        REQUIRE(end);
        REQUIRE(side);
        const naming::TopoRef endRef = refTo(*b, 'd', *end), sideRef = refTo(*b, 'd', *side);
        // The slope now rises 30 over 40: the rod's end is at z = 20 + 30 * 20 / 40 = 35 over its centre.
        m.run(editFeature("sketch", 2, R"({"sketch":)" + wedge(50).json() + "}"));
        const BuildResultPtr after = m.build();
        INFO(reports(*after));
        REQUIRE(report(*after, 5).status == FeatureStatus::Ok);
        CHECK(volumeOf(*after, 'd') == Catch::Approx(kBoss * 35).epsilon(1e-6));
        exact(*after, 'd', endRef, [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Plane && near(s.centroid.z, 35, 1e-3);
        });
        exact(*after, 'd', sideRef, [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Cylinder && near(s.radius, 3, 1e-6);
        });
    }
    SECTION("two directions: both distances edited")
    {
        blockAndPlate(m);
        m.run(addFeature("extrude", 9,
                         R"({"sketch":")" + uuid('f', 8) + R"(","operation":"new","target":")" + uuid('d', 1) +
                             R"(","distance":5,"distance2":3})"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 9).status == FeatureStatus::Ok);
        const kernel::Shape& rod = bodyOf(*b, 'd').shape;
        const auto top = findFace(rod, [](const kernel::SurfaceInfo& s) { return near(s.centroid.z, 15, 1e-6); });
        const auto bottom = findFace(rod, [](const kernel::SurfaceInfo& s) { return near(s.centroid.z, 7, 1e-6); });
        REQUIRE(top);
        REQUIRE(bottom);
        const naming::TopoRef topRef = refTo(*b, 'd', *top), bottomRef = refTo(*b, 'd', *bottom);
        m.run(editFeature("extrude", 9,
                          R"({"sketch":")" + uuid('f', 8) + R"(","operation":"new","target":")" + uuid('d', 1) +
                              R"(","distance":6,"distance2":4})"));
        const BuildResultPtr after = m.build();
        INFO(reports(*after));
        REQUIRE(report(*after, 9).status == FeatureStatus::Ok);
        exact(*after, 'd', topRef, [](const kernel::SurfaceInfo& s) { return near(s.centroid.z, 16, 1e-6); });
        exact(*after, 'd', bottomRef, [](const kernel::SurfaceInfo& s) { return near(s.centroid.z, 6, 1e-6); });
    }
    SECTION("revolve up to a face: the profile made wider")
    {
        m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xz"})", SketchJson().rect(1, 10, 0, 20, 10))));
        m.run(addFeature("sketch", 4, sketchProps(R"({"principal":"yz"})", SketchJson().rect(1, 5, 0, 30, 10))));
        m.run(addFeature("extrude", 5, extrudeProps(4, "2", "new", 'c')));
        const BuildResultPtr before = m.build();
        const std::string face =
            ref(*before, 'c',
                planarFaceAt(*before, 'c', [](const kernel::SurfaceInfo& s) { return near(s.centroid.x, 0, 1e-6); }));
        m.run(addFeature("revolve", 6,
                         R"({"sketch":")" + uuid('f', 2) +
                             R"(","axis":{"principal":"z"},"operation":"new","target":")" + uuid('b', 1) +
                             R"(","extent":"up_to_face","to":)" + face + "}"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 6).status == FeatureStatus::Ok);
        // The end of the quarter turn lies on the YZ plane (x = 0).
        const auto end =
            planarFaceAt(*b, 'b', [](const kernel::SurfaceInfo& s) { return near(s.centroid.x, 0, 1e-6); });
        const naming::TopoRef endRef = refTo(*b, 'b', end);
        m.run(editFeature("sketch", 2, R"({"sketch":)" + SketchJson().rect(1, 10, 0, 25, 10).json() + "}"));
        const BuildResultPtr after = m.build();
        INFO(reports(*after));
        REQUIRE(report(*after, 6).status == FeatureStatus::Ok);
        CHECK(volumeOf(*after, 'b') == Catch::Approx(kPi * (625 - 100) * 10 / 4).epsilon(1e-6));
        exact(*after, 'b', endRef, [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Plane && near(s.centroid.x, 0, 1e-6) &&
                   near(s.centroid.y, 17.5, 1e-6);
        });
    }
}

namespace {

// Simpson's rule over [a, b], 2000 intervals.
double integral(const std::function<double(double)>& f, double a, double b)
{
    const int n = 2000;
    const double h = (b - a) / n;
    double s = f(a) + f(b);
    for (int i = 1; i < n; ++i) {
        s += f(a + i * h) * (i % 2 == 1 ? 4 : 2);
    }
    return s * h / 3;
}

} // namespace

TEST_CASE("revolve up to a planar face off the axis, and up to a cylindrical face", "[doc][b9][extent]")
{
    Model m;
    // The 10 x 10 square from x = 10 to 20 on the XZ plane, turned about Z from the +X side.
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xz"})", SketchJson().rect(1, 10, 0, 20, 10))));
    const auto revolveTo = [&](const std::string& face) {
        m.run(addFeature("revolve", 6,
                         R"({"sketch":")" + uuid('f', 2) +
                             R"(","axis":{"principal":"z"},"operation":"new","target":")" + uuid('b', 1) +
                             R"(","extent":"up_to_face","to":)" + face + "}"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 6).status == FeatureStatus::Ok);
        return b;
    };
    SECTION("the plane y = 5")
    {
        // A plate 'c' far off whose face lies on y = 5.
        m.run(addFeature("sketch", 4, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, -40, 5, -30, 7))));
        m.run(addFeature("extrude", 5, extrudeProps(4, "10", "new", 'c')));
        const BuildResultPtr before = m.build();
        const std::string face =
            ref(*before, 'c',
                planarFaceAt(*before, 'c', [](const kernel::SurfaceInfo& s) { return near(s.centroid.y, 5, 1e-6); }));
        const BuildResultPtr b = revolveTo(face);
        // Each radius r turns until y = 5: asin(5 / r).
        const double expected = 10 * integral([](double r) { return r * std::asin(5 / r); }, 10, 20);
        CHECK(volumeOf(*b, 'b') == Catch::Approx(expected).epsilon(1e-6));
        const auto end =
            planarFaceAt(*b, 'b', [](const kernel::SurfaceInfo& s) { return near(s.centroid.y, 5, 1e-6); });
        // Its end follows a taller profile.
        const naming::TopoRef endRef = refTo(*b, 'b', end);
        m.run(editFeature("sketch", 2, R"({"sketch":)" + SketchJson().rect(1, 10, 0, 20, 12).json() + "}"));
        const BuildResultPtr after = m.build();
        INFO(reports(*after));
        REQUIRE(report(*after, 6).status == FeatureStatus::Ok);
        CHECK(volumeOf(*after, 'b') == Catch::Approx(expected * 1.2).epsilon(1e-6));
        const naming::Resolved got = resolveOn(*after, 'b', endRef);
        INFO(static_cast<int>(got.state) << ": " << got.reason);
        CHECK(got.state == naming::ResolveState::Exact);
    }
    SECTION("a cylinder about the vertical line x = 0, y = 22, radius 14")
    {
        m.run(addFeature("sketch", 4, sketchProps(R"({"principal":"xy"})", SketchJson().circleAt(1, 0, 22, 14))));
        m.run(addFeature("extrude", 5, extrudeProps(4, "10", "new", 'c')));
        const BuildResultPtr before = m.build();
        const auto cylFace = findFace(bodyOf(*before, 'c').shape, [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Cylinder;
        });
        REQUIRE(cylFace);
        const BuildResultPtr b = revolveTo(ref(*before, 'c', *cylFace));
        // Radius r meets the circle where r^2 + 22^2 - 44 r sin(t) = 14^2.
        const double expected = 10 * integral([](double r) { return r * std::asin((r * r + 288) / (44 * r)); }, 10, 20);
        CHECK(volumeOf(*b, 'b') == Catch::Approx(expected).epsilon(1e-6));
        const auto end = findFace(bodyOf(*b, 'b').shape, [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Cylinder && near(s.radius, 14, 1e-6);
        });
        CHECK(end);
    }
    SECTION("a plane that leaves part of the profile unstopped is refused")
    {
        m.run(addFeature("sketch", 4, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, -40, 15, -30, 17))));
        m.run(addFeature("extrude", 5, extrudeProps(4, "10", "new", 'c')));
        const BuildResultPtr before = m.build();
        const std::string face =
            ref(*before, 'c',
                planarFaceAt(*before, 'c', [](const kernel::SurfaceInfo& s) { return near(s.centroid.y, 15, 1e-6); }));
        m.run(addFeature("revolve", 6,
                         R"({"sketch":")" + uuid('f', 2) +
                             R"(","axis":{"principal":"z"},"operation":"new","target":")" + uuid('b', 1) +
                             R"(","extent":"up_to_face","to":)" + face + "}"));
        const BuildResultPtr b = m.build();
        CHECK(report(*b, 6).status == FeatureStatus::Failed);
        CHECK(report(*b, 6).message.find("does not stop the whole profile") != std::string::npos);
    }
}
