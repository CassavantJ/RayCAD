// Feature gap 7: how long large patterns take (hidden: run with "[gap7perf]"). A 10 x 10 linear pattern and a 36-count
// circular pattern of a boss on a plate whose corners and top edges are filleted.
#include "parametric_test_util.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <iostream>

using namespace ray;
using namespace ray::doc;
using namespace ray::doc::test;

namespace {

struct PerfModel {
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
};

// Fillets the edges of body 'b' that `pred` picks, as feature n.
void filletEdges(PerfModel& m, std::uint64_t n, double radius,
                 const std::function<bool(const kernel::CurveInfo&)>& pred)
{
    const BuildResultPtr b = m.env.rebuild(m.state);
    const kernel::Shape& shape = bodyOf(*b, 'b').shape;
    std::string edges;
    for (std::uint32_t i = 0; i < shape.count(kernel::SubKind::Edge); ++i) {
        auto info = kernel::curveInfo(shape, kernel::SubId{kernel::SubKind::Edge, i});
        if (info && pred(*info)) {
            edges += (edges.empty() ? "" : ",") + refJson(refTo(*b, 'b', kernel::SubId{kernel::SubKind::Edge, i}));
        }
    }
    REQUIRE_FALSE(edges.empty());
    m.run(addFeature("fillet", n, R"({"edges":[)" + edges + R"(],"radius":)" + num(radius) + "}"));
}

double seconds(const std::function<void()>& f)
{
    const auto start = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

TEST_CASE("a 10 x 10 linear pattern of a boss on a filleted plate", "[.gap7perf]")
{
    PerfModel m;
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 0, 0, 200, 200))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    filletEdges(m, 4, 5, [](const kernel::CurveInfo& c) {
        return c.type == kernel::CurveType::Line && std::abs(c.end.z - c.start.z) > 1;
    });
    filletEdges(m, 5, 1, [](const kernel::CurveInfo& c) {
        return near(c.start.z, 10, 1e-6) && near(c.end.z, 10, 1e-6) && c.type == kernel::CurveType::Line;
    });
    m.run(addFeature("datum_plane", 6, R"({"base":{"principal":"xy"},"offset":10})"));
    m.run(addFeature("sketch", 7,
                     sketchProps(R"({"datum":")" + uuid('f', 6) + R"("})", SketchJson().circleAt(1, 10, 10, 3))));
    m.run(addFeature("extrude", 8, extrudeProps(7, "5", "join", 'b')));
    m.run(addFeature("linear_pattern", 9,
                     R"({"direction":{"principal":"x"},"count":10,"spacing":19,"direction2":{"principal":"y"},)"
                     R"("count2":10,"spacing2":19,"features":[")" +
                         uuid('f', 8) + R"("],"body":")" + uuid('b', 1) + R"("})"));
    BuildResultPtr b;
    const double t = seconds([&] { b = m.env.rebuild(m.state); });
    INFO(report(*b, 9).message);
    REQUIRE(report(*b, 9).status == FeatureStatus::Ok);
    std::cout << "linear 10 x 10: " << t << " s, " << bodyOf(*b, 'b').shape.count(kernel::SubKind::Face) << " faces\n";
}

TEST_CASE("a 36-count circular pattern of a boss on a filleted disc", "[.gap7perf]")
{
    PerfModel m;
    m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().circleAt(1, 0, 0, 100))));
    m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    filletEdges(m, 4, 1, [](const kernel::CurveInfo& c) {
        return c.type == kernel::CurveType::Circle && near(c.center.z, 10, 1e-6);
    });
    m.run(addFeature("datum_plane", 6, R"({"base":{"principal":"xy"},"offset":10})"));
    m.run(addFeature("sketch", 7,
                     sketchProps(R"({"datum":")" + uuid('f', 6) + R"("})", SketchJson().circleAt(1, 80, 0, 4))));
    m.run(addFeature("extrude", 8, extrudeProps(7, "5", "join", 'b')));
    m.run(addFeature("circular_pattern", 9,
                     R"({"axis":{"principal":"z"},"count":36,"features":[")" + uuid('f', 8) + R"("],"body":")" +
                         uuid('b', 1) + R"("})"));
    BuildResultPtr b;
    const double t = seconds([&] { b = m.env.rebuild(m.state); });
    INFO(report(*b, 9).message);
    REQUIRE(report(*b, 9).status == FeatureStatus::Ok);
    std::cout << "circular 36: " << t << " s, " << bodyOf(*b, 'b').shape.count(kernel::SubKind::Face) << " faces\n";
}
