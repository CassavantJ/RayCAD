// Feature gap 7: mirror, linear and circular pattern, shell, draft and split body, through their commands and the
// rebuild: volumes against closed forms, the copies' names, and the messages of what they refuse.
#include "parametric_test_util.h"

#include "json.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace ray;
using namespace ray::doc;
using namespace ray::doc::test;

namespace {

struct Model {
    DocStatePtr state = std::make_shared<const DocState>();
    RebuildEnv env{4};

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

double cylinder(double r, double h)
{
    return kPi * r * r * h;
}

// Sketch 2: a 40 x 20 rectangle; extrude 3: 10 mm, body 'b' (x 0..40, y 0..20, z 0..10). Datum 4 at z = 10.
void block(Model& m)
{
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 0, 0, 40, 20))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    m.run(addFeature("datum_plane", 4, R"({"base":{"principal":"xy"},"offset":10})"));
}

// Sketch 5 on datum 4 with a point at (x, y); hole 6 through it, 6 mm through (tapped M6 when `tapped`).
void hole(Model& m, double x, double y, bool tapped = false)
{
    m.run(addFeature("sketch", 5, sketchProps(R"({"datum":")" + uuid('f', 4) + R"("})", SketchJson().point(1, x, y))));
    const std::string kind =
        tapped ? R"("kind":"tapped","end":"through","thread":{"designation":"M6x1","standard":"iso_metric_coarse",)"
                 R"("nominalDiameter":6,"pitch":1,"tapDrill":5})"
               : R"("kind":"simple","diameter":6,"end":"through")";
    m.run(
        addFeature("hole", 6, R"({"sketch":")" + uuid('f', 5) + R"(","target":")" + uuid('b', 1) + "\"," + kind + "}"));
}

std::optional<kernel::SubId> wallAt(const kernel::Shape& shape, double x, double y, double r)
{
    return findFace(shape, [&](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Cylinder && near(s.radius, r, 1e-6) && near(s.origin.x, x, 1e-6) &&
               near(s.origin.y, y, 1e-6);
    });
}

std::string roleOf(const BuiltBody& body, kernel::SubId sub)
{
    const auto names = body.map.namesOf(sub);
    if (names.empty()) {
        return {};
    }
    const naming::TopoName* record = body.map.record(names.front());
    return record ? record->role : std::string();
}

// Every report, for a failure message.
std::string reports(const BuildResult& b)
{
    std::string out;
    for (const FeatureReport& r : b.reports) {
        out += r.id.value.toString() + " " + std::to_string(static_cast<int>(r.status)) + " " + r.message + "\n";
    }
    return out;
}

std::string featureList(std::uint64_t n)
{
    return R"("features":[")" + uuid('f', n) + R"("],"body":")" + uuid('b', 1) + "\"";
}

} // namespace

TEST_CASE("mirror copies a hole across a datum plane", "[doc][gap7][mirror]")
{
    Model m;
    block(m);
    hole(m, 10, 10, true);
    m.run(addFeature("datum_plane", 7, R"({"base":{"principal":"yz"},"offset":20})"));
    m.run(addFeature("mirror", 8, R"({"plane":{"datum":")" + uuid('f', 7) + R"("},)" + featureList(6) + "}"));
    const BuildResultPtr b = m.build();
    INFO(report(*b, 8).message);
    REQUIRE(report(*b, 8).status == FeatureStatus::Ok);
    CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10 - 2 * cylinder(2.5, 10)).epsilon(1e-6));
    const BuiltBody& body = bodyOf(*b, 'b');
    const auto seed = wallAt(body.shape, 10, 10, 2.5);
    const auto copy = wallAt(body.shape, 30, 10, 2.5);
    REQUIRE(seed);
    REQUIRE(copy);
    // The copy's names are the mirror's own, of a role that CAM reads a hole thread through.
    CHECK(roleOf(body, *copy).rfind("hole.mirror", 0) == 0);
    CHECK(body.map.namesOf(*seed).front() != body.map.namesOf(*copy).front());
    // A reference to the copied wall resolves to it after a rebuild.
    const naming::TopoRef ref = refTo(*b, 'b', *copy);
    const BuildResultPtr again = m.build();
    const naming::Resolved r = resolveOn(*again, 'b', ref);
    CHECK(r.state == naming::ResolveState::Exact);
}

TEST_CASE("mirror of a whole body joins it or makes a new body", "[doc][gap7][mirror]")
{
    Model m;
    block(m);
    SECTION("joined: the image shares the face on the plane, one solid")
    {
        m.run(addFeature("mirror", 8, R"({"plane":{"principal":"yz"},"bodies":[")" + uuid('b', 1) + R"("]})"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 8).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'b') == Catch::Approx(2 * 40 * 20 * 10).epsilon(1e-6));
        CHECK(bodyOf(*b, 'b').shape.count(kernel::SubKind::Solid) == 1);
    }
    SECTION("kept apart: a new body")
    {
        m.run(addFeature("mirror", 8,
                         R"({"plane":{"principal":"yz"},"bodies":[")" + uuid('b', 1) +
                             R"("],"merge":false,)"
                             R"("newBodies":[")" +
                             uuid('a', 1) + R"("]})"));
        const BuildResultPtr b = m.build();
        INFO(report(*b, 8).message);
        REQUIRE(report(*b, 8).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'a') == Catch::Approx(40 * 20 * 10).epsilon(1e-6));
        CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10).epsilon(1e-6));
        const Box3 box = kernel::bounds(bodyOf(*b, 'a').shape);
        CHECK(box.max.x == Catch::Approx(0).margin(1e-6));
    }
}

TEST_CASE("mirror refuses what it cannot copy", "[doc][gap7][mirror]")
{
    Model m;
    block(m);
    const std::string message =
        m.fails(addFeature("mirror", 8, R"({"plane":{"principal":"yz"},)" + featureList(3) + "}"));
    CHECK(message.find("makes a new body") != std::string::npos);
    const std::string both = m.fails(addFeature(
        "mirror", 8, R"({"plane":{"principal":"yz"},"bodies":[")" + uuid('b', 1) + R"("],)" + featureList(3) + "}"));
    CHECK(both.find("not both") != std::string::npos);
}

TEST_CASE("linear pattern copies a hole in one and two directions", "[doc][gap7][pattern]")
{
    Model m;
    block(m);
    SECTION("one direction, the count an expression")
    {
        hole(m, 10, 10);
        m.run(
            addFeature("linear_pattern", 8,
                       R"({"direction":{"principal":"x"},"count":"2 + 1","spacing":"10 mm",)" + featureList(6) + "}"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 8).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10 - 3 * cylinder(3, 10)).epsilon(1e-6));
        const BuiltBody& body = bodyOf(*b, 'b');
        CHECK(wallAt(body.shape, 20, 10, 3));
        CHECK(wallAt(body.shape, 30, 10, 3));
    }
    SECTION("two directions")
    {
        hole(m, 10, 5);
        m.run(addFeature("linear_pattern", 8,
                         R"({"direction":{"principal":"x"},"count":3,"spacing":10,"direction2":{"principal":"y"},)"
                         R"("count2":2,"spacing2":10,)" +
                             featureList(6) + "}"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 8).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10 - 6 * cylinder(3, 10)).epsilon(1e-6));
        CHECK(wallAt(bodyOf(*b, 'b').shape, 30, 15, 3));
    }
    SECTION("a copy off the body fails with a message")
    {
        hole(m, 10, 10);
        m.run(addFeature("linear_pattern", 8,
                         R"({"direction":{"principal":"x"},"count":3,"spacing":20,)" + featureList(6) + "}"));
        const BuildResultPtr b = m.build();
        CHECK(report(*b, 8).status == FeatureStatus::Warning);
    }
}

TEST_CASE("circular pattern copies a hole about the Z axis", "[doc][gap7][pattern]")
{
    Model m;
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().circleAt(1, 0, 0, 30))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    m.run(addFeature("datum_plane", 4, R"({"base":{"principal":"xy"},"offset":10})"));
    hole(m, 20, 0);
    m.run(addFeature("circular_pattern", 8, R"({"axis":{"principal":"z"},"count":4,)" + featureList(6) + "}"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 8).status == FeatureStatus::Ok);
    CHECK(volumeOf(*b, 'b') == Catch::Approx(cylinder(30, 10) - 4 * cylinder(3, 10)).epsilon(1e-6));
    const BuiltBody& body = bodyOf(*b, 'b');
    CHECK(wallAt(body.shape, 0, 20, 3));
    CHECK(wallAt(body.shape, -20, 0, 3));
    CHECK(wallAt(body.shape, 0, -20, 3));
}

TEST_CASE("linear pattern of a whole body keeps separate solids in the body", "[doc][gap7][pattern]")
{
    Model m;
    block(m);
    m.run(addFeature("linear_pattern", 8,
                     R"({"direction":{"principal":"x"},"count":3,"spacing":50,"bodies":[")" + uuid('b', 1) + R"("]})"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 8).status != FeatureStatus::Failed);
    CHECK(volumeOf(*b, 'b') == Catch::Approx(3 * 40 * 20 * 10).epsilon(1e-6));
    CHECK(bodyOf(*b, 'b').shape.count(kernel::SubKind::Solid) == 3);
}

namespace {

// A reference to the planar face of body 'b' whose centroid is at `c`, in the build `b`.
std::string faceRefAt(const BuildResult& b, Vec3 c)
{
    const auto face = findFace(bodyOf(b, 'b').shape, [&](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.x, c.x, 1e-6) && near(s.centroid.y, c.y, 1e-6) &&
               near(s.centroid.z, c.z, 1e-6);
    });
    REQUIRE(face);
    return refJson(refTo(b, 'b', *face));
}

} // namespace

TEST_CASE("shell hollows a block open at its top", "[doc][gap7][shell]")
{
    Model m;
    block(m);
    const std::string top = faceRefAt(*m.build(), Vec3{20, 10, 10});
    SECTION("inward")
    {
        m.run(addFeature("shell", 8, R"({"faces":[)" + top + R"(],"thickness":"1 mm"})"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 8).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10 - 38 * 18 * 9).epsilon(1e-6));
    }
    SECTION("outward")
    {
        m.run(addFeature("shell", 8, R"({"faces":[)" + top + R"(],"thickness":1,"outward":true})"));
        const BuildResultPtr b = m.build();
        INFO(reports(*b));
        REQUIRE(report(*b, 8).status == FeatureStatus::Ok);
        CHECK(volumeOf(*b, 'b') > 40 * 20 * 10 * 0.1);
        const Box3 box = kernel::bounds(bodyOf(*b, 'b').shape);
        CHECK(box.max.x == Catch::Approx(41).margin(1e-6));
    }
    SECTION("too thick: a message, and the body as it was")
    {
        m.run(addFeature("shell", 8, R"({"faces":[)" + top + R"(],"thickness":15})"));
        const BuildResultPtr b = m.build();
        CHECK(report(*b, 8).status == FeatureStatus::Failed);
        CHECK(!report(*b, 8).message.empty());
        CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10).epsilon(1e-9));
    }
}

TEST_CASE("draft tilts a side face about the neutral plane", "[doc][gap7][draft]")
{
    Model m;
    block(m);
    const std::string side = faceRefAt(*m.build(), Vec3{40, 10, 5});
    const double wedge = 0.5 * 10 * 10 * std::tan(5 * kPi / 180) * 20;
    m.run(addFeature("draft", 8, R"({"faces":[)" + side + R"(],"neutral":{"principal":"xy"},"angle":"5 deg"})"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 8).status == FeatureStatus::Ok);
    CHECK(std::abs(volumeOf(*b, 'b') - 40 * 20 * 10) == Catch::Approx(wedge).epsilon(1e-4));
    // Pulled up from the bottom face's plane, the part narrows upwards: material comes off.
    CHECK(volumeOf(*b, 'b') < 40 * 20 * 10);
}

TEST_CASE("split body cuts a block in two along a datum plane", "[doc][gap7][split]")
{
    Model m;
    block(m);
    m.run(addFeature("datum_plane", 7, R"({"base":{"principal":"yz"},"offset":15})"));
    m.run(addFeature("split_body", 8,
                     R"({"body":")" + uuid('b', 1) + R"(","plane":{"datum":")" + uuid('f', 7) + R"("},"newBody":")" +
                         uuid('a', 1) + R"("})"));
    const BuildResultPtr b = m.build();
    INFO(reports(*b));
    REQUIRE(report(*b, 8).status == FeatureStatus::Ok);
    CHECK(volumeOf(*b, 'b') == Catch::Approx(15 * 20 * 10).epsilon(1e-6));
    CHECK(volumeOf(*b, 'a') == Catch::Approx(25 * 20 * 10).epsilon(1e-6));
    CHECK(kernel::bounds(bodyOf(*b, 'a').shape).min.x == Catch::Approx(15).margin(1e-6));
}

TEST_CASE("split body by a plane that misses the body says so", "[doc][gap7][split]")
{
    Model m;
    block(m);
    m.run(addFeature("datum_plane", 7, R"({"base":{"principal":"yz"},"offset":-5})"));
    m.run(addFeature("split_body", 8,
                     R"({"body":")" + uuid('b', 1) + R"(","plane":{"datum":")" + uuid('f', 7) + R"("},"newBody":")" +
                         uuid('a', 1) + R"("})"));
    const BuildResultPtr b = m.build();
    CHECK(report(*b, 8).status == FeatureStatus::Failed);
    CHECK(report(*b, 8).message.find("does not cut the body") != std::string::npos);
    CHECK(volumeOf(*b, 'b') == Catch::Approx(40 * 20 * 10).epsilon(1e-9));
}
