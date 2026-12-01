// Feature gap A4: projecting model edges into a sketch that is not last in the history (api sketch_edit
// projectPicksInto). The picks are made in the model shown (the latest build); the ones that exist before the sketch
// are found again there, projected and referenced there, and follow an upstream edit; the ones a later feature made
// are refused with a message.
#include "api_test_util.h"

#include <ray_api/sketch_edit.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using ray::api::Caller;
using ray::test::kWait;
using ray::test::makeTestApp;
namespace se = ray::api::sketch_edit;
namespace kernel = ray::kernel;

namespace {

std::string id(char kind, int n)
{
    char tail[13];
    std::snprintf(tail, sizeof tail, "%012x", n);
    return std::string(1, kind) + "0000000-0000-4000-8000-" + tail;
}

void invoke(ray::api::HeadlessApp& app, const std::string& action, const std::string& args)
{
    auto done = app.wait(app.actions().invoke(action, args, Caller::User), kWait);
    if (!done) {
        FAIL(action << " failed: " << done.error().message);
    }
}

std::string pt(int n, double x, double y)
{
    return R"({"id":")" + id('e', n) + R"(","type":"point","x":)" + std::to_string(x) + R"(,"y":)" + std::to_string(y) +
           "}";
}
std::string line(int n, int a, int b)
{
    return R"({"id":")" + id('e', n) + R"(","type":"line","a":")" + id('e', a) + R"(","b":")" + id('e', b) + R"("})";
}
std::string circle(int n, int centre, double r)
{
    return R"({"id":")" + id('e', n) + R"(","type":"circle","center":")" + id('e', centre) + R"(","radius":)" +
           std::to_string(r) + "}";
}

// A 40 x 20 plate with a hole of radius `r` at (30, 10).
std::string plate(double r)
{
    return R"({"schema":1,"entities":[)" + pt(1, 0, 0) + "," + pt(2, 40, 0) + "," + pt(3, 40, 20) + "," + pt(4, 0, 20) +
           "," + line(5, 1, 2) + "," + line(6, 2, 3) + "," + line(7, 3, 4) + "," + line(8, 4, 1) + "," + pt(9, 30, 10) +
           "," + circle(10, 9, r) + R"(],"constraints":[]})";
}

std::string sketchAdd(int feature, const std::string& sketch)
{
    return R"({"id":")" + id('f', feature) + R"(","props":{"plane":{"principal":"xy"},"sketch":)" + sketch + "}}";
}

const kernel::Plane kXY{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};

// Features: 1 the plate's sketch, 2 its extrude (body b1), 3 sketch A (empty, on XY), 4 a sketch of a second hole,
// 5 its extrude cutting the plate (the later feature), 6 sketch B (empty).
struct Doc {
    std::unique_ptr<ray::api::HeadlessApp> app = makeTestApp("");
    ray::api::OpenDocument* od = nullptr;
    const std::string body = id('b', 1);

    Doc()
    {
        invoke(*app, "file.new", "{}");
        invoke(*app, "feature.sketch.add", sketchAdd(1, plate(4)));
        invoke(*app, "feature.extrude.add",
               R"({"id":")" + id('f', 2) + R"(","props":{"sketch":")" + id('f', 1) +
                   R"(","distance":"10 mm","operation":"new","target":")" + body + R"("}})");
        invoke(*app, "feature.sketch.add", sketchAdd(3, R"({"schema":1,"entities":[],"constraints":[]})"));
        invoke(*app, "feature.sketch.add",
               sketchAdd(4, R"({"schema":1,"entities":[)" + pt(20, 10, 10) + "," + circle(21, 20, 3) +
                                R"(],"constraints":[]})"));
        invoke(*app, "feature.extrude.add",
               R"({"id":")" + id('f', 5) + R"(","props":{"sketch":")" + id('f', 4) +
                   R"(","distance":"10 mm","operation":"cut","target":")" + body + R"("}})");
        invoke(*app, "feature.sketch.add", sketchAdd(6, R"({"schema":1,"entities":[],"constraints":[]})"));
        od = app->active();
        REQUIRE(od != nullptr);
        settle();
    }
    void settle()
    {
        REQUIRE(app->waitForBuild(*od, kWait));
        for (const auto& r : od->document->build()->reports) {
            INFO(r.message);
            REQUIRE(r.status != ray::doc::FeatureStatus::Failed);
        }
    }
    const ray::doc::BuiltBody& built() const
    {
        return od->document->build()->bodies.at(ray::BodyId{ray::Uuid::fromString(body)});
    }
    // The top circular edge of radius r (z = 10), in the latest build.
    kernel::SubId topCircle(double r) const
    {
        const kernel::Shape& shape = built().shape;
        for (std::uint32_t i = 0; i < shape.count(kernel::SubKind::Edge); ++i) {
            const kernel::SubId e{kernel::SubKind::Edge, i};
            auto c = kernel::curveInfo(shape, e);
            if (c && c->type == kernel::CurveType::Circle && std::abs(c->radius - r) < 1e-6 &&
                std::abs(c->center.z - 10) < 1e-6) {
                return e;
            }
        }
        FAIL_CHECK("no top circle of radius " << r); // FAIL here would leave the return unreachable (C4702)
        return {};
    }
    se::ProjectPick pick(kernel::SubId e) const
    {
        return se::ProjectPick{ray::BodyId{ray::Uuid::fromString(body)}, built().shape, built().map, e};
    }
};

std::optional<double> circleRadius(const ray::sketch::Sketch& s)
{
    for (const ray::sketch::Entity& e : s.entities) {
        if (const auto* c = std::get_if<ray::sketch::Circle>(&e.geom)) {
            return c->radius;
        }
    }
    return std::nullopt;
}

} // namespace

TEST_CASE("Project into an earlier sketch: what exists before it is taken and follows, a later feature's is refused",
          "[sketch][projection]")
{
    Doc d;
    const ray::FeatureId sketchA{ray::Uuid::fromString(id('f', 3))};
    ray::JobContext ctx;
    auto projected = se::projectPicksInto(*d.app, d.od->id, d.od->document->state(), sketchA,
                                          {d.pick(d.topCircle(4)), d.pick(d.topCircle(3))}, kXY, ctx);
    REQUIRE(projected);
    // The plate's hole: a centre and a circle, held by a Fix.
    REQUIRE(projected->entities.size() == 2);
    REQUIRE(projected->constraints.size() == 1);
    // The second hole is cut by feature 5, after sketch A.
    REQUIRE(projected->refused.size() == 1);
    CHECK_THAT(projected->refused.front(), ContainsSubstring("after this sketch"));

    invoke(*d.app, "sketch.entity.add",
           se::entityAddArgs(sketchA, projected->entities, projected->constraints, projected->projectionsJson));
    d.settle();
    auto model = se::modelOf(*d.od->document->state(), sketchA);
    REQUIRE(model);
    REQUIRE(circleRadius(*model));
    CHECK(std::abs(*circleRadius(*model) - 4) < 1e-6);

    // The plate's hole grows to radius 5: the projection follows (the rebuild, and the stored geometry refreshed).
    invoke(*d.app, "sketch.set", R"({"id":")" + id('f', 1) + R"(","sketch":)" + plate(5) + "}");
    d.settle();
    ray::JobContext ctx2;
    auto refreshed = se::refreshedProjections(*d.app, d.od->id, d.od->document->state(), sketchA, ctx2);
    REQUIRE(refreshed);
    REQUIRE(refreshed->has_value());
    REQUIRE(circleRadius(**refreshed));
    CHECK(std::abs(*circleRadius(**refreshed) - 5) < 1e-6);
}
