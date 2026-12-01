// Feature gap A4: model edges projected into a sketch ("projections" props, sketch_feature.h) follow the model through
// the rebuild, and a reference that breaks fails the sketch instead of leaving the geometry where it was.
#include "parametric_test_util.h"
#include "rebuild_test_util.h"

#include "features/feature_props.h"
#include "features/sketch_feature.h"
#include "features/sketch_json.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <variant>

using namespace ray;
using namespace ray::doc;
using namespace ray::doc::test;
namespace fx = ray::doc::features;

namespace {

struct Model {
    DocStatePtr state = std::make_shared<const DocState>();
    RebuildEnv env;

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

const std::string kXY = R"({"principal":"xy"})";
const kernel::Plane kXYPlane{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};

SketchJson plate(double holeRadius)
{
    SketchJson s;
    s.rect(1, 0, 0, 60, 30);
    if (holeRadius > 0) {
        s.circleAt(10, 15, 15, holeRadius);
    }
    return s;
}

std::optional<kernel::SubId> topCircle(const kernel::Shape& shape, double r)
{
    return findEdge(shape, [&](const kernel::CurveInfo& c) {
        return c.type == kernel::CurveType::Circle && near(c.radius, r) && near(c.center.z, 10);
    });
}

double projectedRadius(const BuildResult& build, const DocState& state)
{
    const Feature& f = state.features.back();
    auto model = fx::sketchOfFeature(f, false);
    auto projections = fx::sketchProjections(f);
    REQUIRE(model);
    REQUIRE(projections);
    const BuiltBody& b = bodyOf(build, 'b');
    auto resolver = naming::makeResolver({naming::ResolverBody{bodyId('b'), b.map, b.shape}});
    std::vector<std::string> warnings;
    auto ok = fx::applyProjections(
        *model, *projections, kXYPlane, *resolver, [&](BodyId) -> Result<kernel::Shape> { return b.shape; },
        CancelToken{}, "test", &warnings);
    REQUIRE(ok);
    for (const sketch::Entity& e : model->entities) {
        if (const auto* c = std::get_if<sketch::Circle>(&e.geom)) {
            return c->radius;
        }
    }
    FAIL("no projected circle");
    return 0;
}

} // namespace

TEST_CASE("A projected hole edge follows the hole and breaks when it is gone", "[doc][sketch][projection]")
{
    Model m;
    m.run(addFeature("sketch", 2, sketchProps(kXY, plate(3))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    const BuildResultPtr b0 = m.build();
    INFO(report(*b0, 2).message << " / " << report(*b0, 3).message);
    REQUIRE(report(*b0, 3).status == FeatureStatus::Ok);
    const kernel::Shape& shape = bodyOf(*b0, 'b').shape;
    const auto edge = topCircle(shape, 3);
    REQUIRE(edge);

    auto projected = fx::projectElement(shape, *edge, kXYPlane);
    REQUIRE(projected);
    REQUIRE(projected->entities.size() == 2);
    const auto* centre = std::get_if<sketch::Point>(&projected->entities[0].geom);
    const auto* circle = std::get_if<sketch::Circle>(&projected->entities[1].geom);
    REQUIRE(centre != nullptr);
    REQUIRE(circle != nullptr);
    CHECK(near(centre->p.x, 15));
    CHECK(near(centre->p.y, 15));
    CHECK(near(circle->radius, 3));

    // Sketch 4 on XY holds the projection.
    sketch::Sketch model;
    model.entities = projected->entities;
    model.constraints = {projected->fix};
    std::sort(model.entities.begin(), model.entities.end(),
              [](const sketch::Entity& x, const sketch::Entity& y) { return x.id < y.id; });
    const std::string entities = "[\"" + projected->entities[0].id.value.toString() + "\",\"" +
                                 projected->entities[1].id.value.toString() + "\"]";
    const std::string props = R"({"plane":)" + kXY + R"(,"projections":[{"ref":)" + refJson(refTo(*b0, 'b', *edge)) +
                              R"(,"entities":)" + entities + R"(}],"sketch":)" + json::write(fx::sketchToJson(model)) +
                              "}";
    m.run(addFeature("sketch", 4, props));
    const BuildResultPtr b1 = m.build();
    CHECK(report(*b1, 4).status == FeatureStatus::Ok);

    // The hole grows to radius 5: the projection follows.
    m.run(editFeature("sketch", 2, sketchProps(kXY, plate(5))));
    const BuildResultPtr b2 = m.build();
    INFO(report(*b2, 3).message << " / " << report(*b2, 4).message);
    REQUIRE(report(*b2, 3).status == FeatureStatus::Ok);
    CHECK(report(*b2, 4).status == FeatureStatus::Ok);
    CHECK(near(projectedRadius(*b2, *m.state), 5));

    // The hole is gone: the sketch fails, naming the projected edge.
    m.run(editFeature("sketch", 2, sketchProps(kXY, plate(0))));
    const BuildResultPtr b3 = m.build();
    CHECK(report(*b3, 4).status == FeatureStatus::Failed);
    CHECK_THAT(report(*b3, 4).message, Catch::Matchers::ContainsSubstring("projected edge"));
}

TEST_CASE("Projections in sketch props are checked", "[doc][sketch][projection]")
{
    Model m;
    const std::string bad =
        R"({"plane":)" + kXY + R"(,"projections":[{"ref":{},"entities":[]}],"sketch":)" + plate(0).json() + "}";
    const ICommandHandler* handler = builtinCommandRegistry()->find("feature.sketch.add");
    REQUIRE(handler != nullptr);
    CHECK_FALSE(handler->apply(m.state, addFeature("sketch", 2, bad).argsJson).has_value());
}

TEST_CASE("Edges of an imported STEP body project and follow through their references", "[doc][sketch][projection]")
{
    DocEnv env;
    REQUIRE(env.import(dataFile("box_hole.step"), 1));
    REQUIRE(env.settle());
    const BuildResultPtr b0 = env.doc->build();
    REQUIRE(b0);
    REQUIRE_FALSE(b0->bodies.empty());
    const auto& [bodyIdOf, body] = *b0->bodies.begin();
    // Any line or circle of the body that is not along Z projects onto XY.
    std::optional<kernel::SubId> edge;
    for (std::uint32_t i = 0; i < body.shape.count(kernel::SubKind::Edge) && !edge; ++i) {
        const kernel::SubId e{kernel::SubKind::Edge, i};
        if (fx::projectElement(body.shape, e, kXYPlane)) {
            edge = e;
        }
    }
    REQUIRE(edge);
    auto projected = fx::projectElement(body.shape, *edge, kXYPlane);
    REQUIRE(projected);
    auto resolver = naming::makeResolver({naming::ResolverBody{bodyIdOf, body.map, body.shape}});
    const naming::TopoRef ref = resolver->makeRef(bodyIdOf, *edge);

    sketch::Sketch model;
    model.entities = projected->entities;
    model.constraints = {projected->fix};
    std::sort(model.entities.begin(), model.entities.end(),
              [](const sketch::Entity& x, const sketch::Entity& y) { return x.id < y.id; });
    std::string entities = "[";
    for (std::size_t i = 0; i < projected->entities.size(); ++i) {
        entities += (i ? ",\"" : "\"") + projected->entities[i].id.value.toString() + "\"";
    }
    entities += "]";
    const std::string props = R"({"plane":)" + kXY + R"(,"projections":[{"ref":)" + refJson(ref) + R"(,"entities":)" +
                              entities + R"(}],"sketch":)" + json::write(fx::sketchToJson(model)) + "}";
    REQUIRE(env.run(addFeature("sketch", 2, props)));
    REQUIRE(env.settle());
    const BuildResultPtr b1 = env.doc->build();
    INFO(reportOf(*b1, featureId(2)).message);
    // Built (a single projected line is an open curve: a warning, not a failure).
    CHECK(reportOf(*b1, featureId(2)).status != FeatureStatus::Failed);
    // Resolved again, the projection lands where it was made.
    const Feature& f = env.doc->state()->features.back();
    auto stored = fx::sketchOfFeature(f, false);
    auto projections = fx::sketchProjections(f);
    REQUIRE(stored);
    REQUIRE(projections);
    sketch::Sketch again = *stored;
    std::vector<std::string> warnings;
    REQUIRE(fx::applyProjections(
        again, *projections, kXYPlane, *resolver, [&](BodyId) -> Result<kernel::Shape> { return body.shape; },
        CancelToken{}, "test", &warnings));
    for (std::size_t i = 0; i < again.entities.size(); ++i) {
        if (const auto* p = std::get_if<sketch::Point>(&again.entities[i].geom)) {
            const auto* q = std::get_if<sketch::Point>(&stored->entities[i].geom);
            REQUIRE(q != nullptr);
            CHECK(near(p->p.x, q->p.x));
            CHECK(near(p->p.y, q->p.y));
        }
    }
}
