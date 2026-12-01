// Feature gap A3: a sketch ellipse is a closed region; extruded, it makes a solid of the ellipse's area.
#include "parametric_test_util.h"

#include "features/sketch_feature.h"
#include "features/sketch_json.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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
};

} // namespace

TEST_CASE("An extruded ellipse has the ellipse's area times its height", "[doc][sketch][ellipse]")
{
    sketch::Sketch s;
    const SketchEntId c{Uuid::generate()}, m{Uuid::generate()}, e{Uuid::generate()};
    s.entities.push_back(sketch::Entity{c, sketch::Point{{10, 5}}, false});
    s.entities.push_back(sketch::Entity{m, sketch::Point{{10 + 20 * 0.6, 5 + 20 * 0.8}}, true});
    s.entities.push_back(sketch::Entity{e, sketch::Ellipse{c, m, 8}, false});
    std::sort(s.entities.begin(), s.entities.end(),
              [](const sketch::Entity& x, const sketch::Entity& y) { return x.id < y.id; });
    Model md;
    md.run(
        addFeature("sketch", 2, R"({"plane":{"principal":"xy"},"sketch":)" + json::write(fx::sketchToJson(s)) + "}"));
    md.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    const BuildResultPtr b = md.env.rebuild(md.state);
    INFO(report(*b, 2).message << " / " << report(*b, 3).message);
    REQUIRE(report(*b, 2).status == FeatureStatus::Ok);
    REQUIRE(report(*b, 3).status == FeatureStatus::Ok);
    CHECK(volumeOf(*b, 'b') == Catch::Approx(kPi * 20 * 8 * 10).epsilon(1e-6));
    // The stored model reads back with its ellipse.
    auto back = fx::sketchOfFeature(md.state->features.front(), true);
    REQUIRE(back);
    int ellipses = 0;
    for (const sketch::Entity& x : back->entities) {
        ellipses += std::holds_alternative<sketch::Ellipse>(x.geom) ? 1 : 0;
    }
    CHECK(ellipses == 1);
}
