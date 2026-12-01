// The variable-radius fillet and the face fillet: volumes against closed forms, and the fillet face followed through
// an upstream edit.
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
    BuildResultPtr build() { return env.rebuild(state); }
};

// Block 'b' 40 x 20 x 10 at the origin.
BuildResultPtr block(Model& m, double length = 40)
{
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 0, 0, length, 20))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    return m.build();
}

std::string topFrontEdge(const BuildResult& b)
{
    const auto edge = findEdge(bodyOf(b, 'b').shape, [](const kernel::CurveInfo& c) {
        return c.type == kernel::CurveType::Line && near(c.start.y, 0) && near(c.end.y, 0) && near(c.start.z, 10) &&
               near(c.end.z, 10);
    });
    REQUIRE(edge);
    return refJson(refTo(b, 'b', *edge));
}

std::string faceAt(const BuildResult& b, const std::function<bool(const kernel::SurfaceInfo&)>& pred)
{
    const auto face = findFace(bodyOf(b, 'b').shape, pred);
    REQUIRE(face);
    return refJson(refTo(b, 'b', *face));
}

const double kCorner = 1 - kPi / 4; // the section a fillet of radius 1 takes off a right-angled edge

} // namespace

TEST_CASE("a variable-radius fillet from 1 to 3 mm along a 40 mm edge", "[doc][fillet][variable]")
{
    Model m;
    const BuildResultPtr b = block(m);
    m.run(addFeature("fillet", 4, R"({"edges":[)" + topFrontEdge(*b) + R"(],"radius":1,"radius2":3})"));
    const BuildResultPtr f = m.build();
    INFO(report(*f, 4).message);
    REQUIRE(report(*f, 4).status == FeatureStatus::Ok);
    // The radius runs linearly: the removed volume is (1 - pi/4) times the integral of r^2, 20 (3^3 - 1) / 3.
    CHECK(volumeOf(*f, 'b') == Catch::Approx(40 * 20 * 10 - kCorner * 20.0 * 26 / 3).epsilon(1e-4));
    // The fillet face follows a deeper block (its edge, and so the fillet, is unchanged).
    const auto blendFace = [](const kernel::SurfaceInfo& s) {
        return s.type != kernel::SurfaceType::Plane && s.centroid.y < 3 && s.centroid.z > 7;
    };
    const auto face = findFace(bodyOf(*f, 'b').shape, blendFace);
    REQUIRE(face);
    const naming::TopoRef ref = refTo(*f, 'b', *face);
    m.run(editFeature("sketch", 2, R"({"sketch":)" + SketchJson().rect(1, 0, 0, 40, 25).json() + "}"));
    const BuildResultPtr after = m.build();
    INFO(report(*after, 4).message);
    REQUIRE(report(*after, 4).status == FeatureStatus::Ok);
    const naming::Resolved r = resolveOn(*after, 'b', ref);
    INFO(static_cast<int>(r.state) << ": " << r.reason);
    CHECK(r.state == naming::ResolveState::Exact);
    REQUIRE(r.usable());
    for (const kernel::SubId& sub : r.elements) {
        auto info = kernel::surfaceInfo(bodyOf(*after, 'b').shape, sub);
        REQUIRE(info);
        CHECK(blendFace(*info));
    }
}

TEST_CASE("a face fillet rounds the edges between two sets of faces", "[doc][fillet][facefillet]")
{
    Model m;
    const BuildResultPtr b = block(m);
    const std::string top = faceAt(*b, [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.z, 10);
    });
    const std::string front = faceAt(
        *b, [](const kernel::SurfaceInfo& s) { return s.type == kernel::SurfaceType::Plane && near(s.centroid.y, 0); });
    const std::string back = faceAt(*b, [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.y, 20);
    });
    // The top against the front and the back: its two long edges.
    m.run(
        addFeature("fillet", 4, R"({"faces1":[)" + top + R"(],"faces2":[)" + front + "," + back + R"(],"radius":2})"));
    const BuildResultPtr f = m.build();
    INFO(report(*f, 4).message);
    REQUIRE(report(*f, 4).status == FeatureStatus::Ok);
    CHECK(volumeOf(*f, 'b') == Catch::Approx(40 * 20 * 10 - 2 * kCorner * 4 * 40).epsilon(1e-6));
    // Faces that share no edge are refused at the rebuild with a message.
    m.run(addFeature("fillet", 5, R"({"faces1":[)" + front + R"(],"faces2":[)" + back + R"(],"radius":2})"));
    const BuildResultPtr bad = m.build();
    CHECK(report(*bad, 5).status == FeatureStatus::Failed);
}
