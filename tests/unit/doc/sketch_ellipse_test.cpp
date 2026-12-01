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

namespace {

const sketch::Entity* findEntity(const sketch::Sketch& s, const SketchEntId& id)
{
    for (const sketch::Entity& e : s.entities) {
        if (e.id == id) {
            return &e;
        }
    }
    return nullptr;
}

Vec2 pos(const sketch::Sketch& s, const SketchEntId& id)
{
    return std::get<sketch::Point>(findEntity(s, id)->geom).p;
}

std::string sketchProps(sketch::Sketch s)
{
    std::sort(s.entities.begin(), s.entities.end(),
              [](const sketch::Entity& x, const sketch::Entity& y) { return x.id < y.id; });
    return R"({"plane":{"principal":"xy"},"sketch":)" + json::write(fx::sketchToJson(s)) + "}";
}

} // namespace

TEST_CASE("Trimming an ellipse leaves an elliptical arc; extending one reaches the next curve",
          "[doc][sketch][ellipse]")
{
    // An ellipse 20 x 10 about the origin and a line along y = 0 through it.
    sketch::Sketch s;
    const SketchEntId c{Uuid::generate()}, m{Uuid::generate()}, el{Uuid::generate()};
    const SketchEntId la{Uuid::generate()}, lb{Uuid::generate()}, line{Uuid::generate()};
    s.entities.push_back(sketch::Entity{c, sketch::Point{{0, 0}}, false});
    s.entities.push_back(sketch::Entity{m, sketch::Point{{20, 0}}, true});
    s.entities.push_back(sketch::Entity{el, sketch::Ellipse{c, m, 10}, false});
    s.entities.push_back(sketch::Entity{la, sketch::Point{{-30, 0}}, false});
    s.entities.push_back(sketch::Entity{lb, sketch::Point{{30, 0}}, false});
    s.entities.push_back(sketch::Entity{line, sketch::Line{la, lb}, false});
    Model md;
    md.run(addFeature("sketch", 2, sketchProps(s)));
    const std::string sk = md.state->features.front().id.value.toString();
    // Trim the upper half (picked at its top).
    md.run(
        cmd("sketch.trim", R"({"id":")" + sk + R"(","entity":")" + el.value.toString() + R"(","at":{"x":0,"y":10}})"));
    auto t = fx::sketchOfFeature(md.state->features.front(), true);
    REQUIRE(t);
    const sketch::Entity* e = findEntity(*t, el);
    REQUIRE(e != nullptr);
    const auto* arc = std::get_if<sketch::EllipseArc>(&e->geom);
    REQUIRE(arc != nullptr);
    const Vec2 a = pos(*t, arc->start), b = pos(*t, arc->end);
    CHECK(std::abs(std::abs(a.x) - 20) < 1e-6);
    CHECK(std::abs(a.y) < 1e-6);
    CHECK(std::abs(std::abs(b.x) - 20) < 1e-6);
    CHECK(std::abs(b.y) < 1e-6);
    CHECK(std::abs(a.x + b.x) < 1e-6);
    // What is kept is the lower half: counter-clockwise from (-20, 0) to (20, 0).
    CHECK(arc->ccw);
    CHECK(a.x < 0);

    // A quarter elliptical arc from (0, -10) to (20, 0) and a line along y = 5: extending its end reaches the line.
    sketch::Sketch q;
    const SketchEntId qc{Uuid::generate()}, qm{Uuid::generate()}, qs{Uuid::generate()}, qe{Uuid::generate()};
    const SketchEntId qarc{Uuid::generate()}, wa{Uuid::generate()}, wb{Uuid::generate()}, wall{Uuid::generate()};
    q.entities.push_back(sketch::Entity{qc, sketch::Point{{0, 0}}, false});
    q.entities.push_back(sketch::Entity{qm, sketch::Point{{20, 0}}, true});
    q.entities.push_back(sketch::Entity{qs, sketch::Point{{0, -10}}, false});
    q.entities.push_back(sketch::Entity{qe, sketch::Point{{20, 0}}, false});
    q.entities.push_back(sketch::Entity{qarc, sketch::EllipseArc{qc, qm, qs, qe, 10, true}, false});
    q.entities.push_back(sketch::Entity{wa, sketch::Point{{-50, 5}}, false});
    q.entities.push_back(sketch::Entity{wb, sketch::Point{{50, 5}}, false});
    q.entities.push_back(sketch::Entity{wall, sketch::Line{wa, wb}, false});
    md.run(addFeature("sketch", 3, sketchProps(q)));
    const std::string sk2 = md.state->features.back().id.value.toString();
    md.run(cmd("sketch.extend",
               R"({"id":")" + sk2 + R"(","entity":")" + qarc.value.toString() + R"(","at":{"x":20,"y":0}})"));
    auto u = fx::sketchOfFeature(md.state->features.back(), true);
    REQUIRE(u);
    const auto& grown = std::get<sketch::EllipseArc>(findEntity(*u, qarc)->geom);
    const Vec2 end = pos(*u, grown.end);
    CHECK(std::abs(end.y - 5) < 1e-6);
    CHECK(std::abs(end.x - 20 * std::sqrt(0.75)) < 1e-6);
}

TEST_CASE("A half ellipse closed by a line extrudes to half the ellipse's area", "[doc][sketch][ellipse]")
{
    sketch::Sketch s;
    const SketchEntId c{Uuid::generate()}, m{Uuid::generate()}, a{Uuid::generate()}, b{Uuid::generate()};
    s.entities.push_back(sketch::Entity{c, sketch::Point{{0, 0}}, true});
    s.entities.push_back(sketch::Entity{m, sketch::Point{{20, 0}}, true});
    s.entities.push_back(sketch::Entity{a, sketch::Point{{20, 0}}, false});
    s.entities.push_back(sketch::Entity{b, sketch::Point{{-20, 0}}, false});
    s.entities.push_back(
        sketch::Entity{SketchEntId{Uuid::generate()}, sketch::EllipseArc{c, m, a, b, 10, true}, false});
    s.entities.push_back(sketch::Entity{SketchEntId{Uuid::generate()}, sketch::Line{b, a}, false});
    Model md;
    md.run(addFeature("sketch", 2, sketchProps(s)));
    md.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    const BuildResultPtr build = md.env.rebuild(md.state);
    INFO(report(*build, 2).message << " / " << report(*build, 3).message);
    REQUIRE(report(*build, 3).status == FeatureStatus::Ok);
    CHECK(volumeOf(*build, 'b') == Catch::Approx(kPi * 20 * 10 / 2 * 10).epsilon(1e-6));
}
