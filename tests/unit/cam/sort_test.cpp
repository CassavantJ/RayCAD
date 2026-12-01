// Sorting a setup's operations by tool (gap B6): the fewest tool changes the order machining depends on allows, applied
// as one cam.batch of reorders, and the advice while it would save changes.
#include "engine_test_util.h"

#include <ray_api/cam_sort.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using Catch::Matchers::ContainsSubstring;
using namespace ray;
using namespace ray::cam::test;
namespace cs = ray::api::cam_sort;

namespace {

// Operation 'c' n of `type` in setup 1 with tool 'd' tool (its default number is `tool`).
doc::Command op(std::uint64_t n, const std::string& type, std::uint64_t tool, const std::string& params = "{}",
                const std::string& geometry = "[]")
{
    return command("cam.operation.add", R"({"id":")" + id('c', n) + R"(","setup":")" + id('a', 1) + R"(","type":")" +
                                            type + R"(","name":"Op )" + std::to_string(n) + R"(","tool":{"tool":")" +
                                            id('d', tool) + R"("},"cutting":)" + kCutting + R"(,"heights":)" +
                                            kHeights + R"(,"geometry":)" + geometry + R"(,"params":)" + params + "}");
}

doc::DocStatePtr base()
{
    auto state = std::make_shared<const doc::DocState>();
    state = exec(state, command("body.set", R"({"id":")" + id('b', 1) + R"(","name":"B","role":"part"})"));
    state = exec(state, command("cam.library.embed",
                                library(toolJson(1) + "," + toolJson(2) + "," + toolJson(3) + "," + toolJson(4), {},
                                        machineJson(1))));
    return exec(state, setupAdd(1, "\"" + id('b', 1) + "\""));
}

std::vector<std::uint64_t> numbers(const std::vector<OperationId>& order)
{
    std::vector<std::uint64_t> out;
    for (const OperationId& o : order) {
        for (std::uint64_t n = 1; n <= 20; ++n) {
            if (o == opId(n))
                out.push_back(n);
        }
    }
    return out;
}

} // namespace

TEST_CASE("sort by tool groups tools where nothing forbids it", "[cam][sort]")
{
    // Engraving with T1, T2, T1, T2 on edges of their own: free to group.
    auto s = base();
    s = exec(s, op(1, "engrave", 1));
    s = exec(s, op(2, "engrave", 2));
    s = exec(s, op(3, "engrave", 1));
    s = exec(s, op(4, "engrave", 2));
    // Engrave with no geometry counts as working the whole part: give each an edge of its own.
    auto sorted = cs::sortByTool(*s->cam, SetupId{Uuid::fromString(id('a', 1))});
    REQUIRE(sorted);
    CHECK(sorted->changesBefore == 4);
    CHECK_FALSE(sorted->changed()); // no picks: each works the whole part, so nothing moves
    CHECK(numbers(sorted->order) == std::vector<std::uint64_t>{1, 2, 3, 4});
}

TEST_CASE("sort by tool keeps roughing, holes, rest machining and chamfers in their order", "[cam][sort]")
{
    auto s = base();
    // 1 pocket T1, 2 drill T2, 3 contour T1, 4 drill T3 (tap after drill), 5 chamfer T4, 6 contour T2.
    s = exec(s, op(1, "pocket2d", 1));
    s = exec(s, op(2, "drill", 2));
    s = exec(s, op(3, "contour2d", 1));
    s = exec(s, op(4, "drill", 3));
    s = exec(s, op(5, "chamfer2d", 4));
    s = exec(s, op(6, "contour2d", 2));
    auto sorted = cs::sortByTool(*s->cam, SetupId{Uuid::fromString(id('a', 1))});
    REQUIRE(sorted);
    // Every one here has no geometry, so all are "whole part" but the hole operations; the order stays.
    CHECK(numbers(sorted->order) == std::vector<std::uint64_t>{1, 2, 3, 4, 5, 6});
}

TEST_CASE("sort by tool moves operations on separate geometry, applied as one undo step", "[cam][sort]")
{
    auto s = base();
    // Contours and engravings with geometry of their own: references to distinct (made-up) names on body 1.
    const auto ref = [](int k) {
        return R"([{"body":")" + id('b', 1) + R"(","kind":"edge","names":[")" + std::string(64, char('0' + k)) +
               R"("]}])";
    };
    s = exec(s, op(1, "contour2d", 1, "{}", ref(1)));
    s = exec(s, op(2, "engrave", 2, "{}", ref(2)));
    s = exec(s, op(3, "contour2d", 1, "{}", ref(3)));
    s = exec(s, op(4, "engrave", 2, "{}", ref(4)));
    s = exec(s, op(5, "contour2d", 1, "{}", ref(2))); // shares op 2's edge: stays after it
    const SetupId setup{Uuid::fromString(id('a', 1))};
    auto sorted = cs::sortByTool(*s->cam, setup);
    REQUIRE(sorted);
    CHECK(sorted->changesBefore == 5);
    CHECK(sorted->changesAfter == 3);
    CHECK(numbers(sorted->order) == std::vector<std::uint64_t>{1, 3, 2, 4, 5});
    const auto advice = cs::toolChangeAdvice(*s->cam, setup);
    REQUIRE(advice);
    CHECK_THAT(*advice, ContainsSubstring("save 2 tool changes"));
    // Applied: the cam.batch the tree runs.
    for (std::size_t k = 0; k < sorted->order.size(); ++k) {
        s = exec(s, command("cam.operation.reorder", R"({"id":")" + sorted->order[k].value.toString() +
                                                         R"(","index":)" + std::to_string(k) + "}"));
    }
    CHECK(s->cam->setups.front().operations == sorted->order);
    CHECK_FALSE(cs::toolChangeAdvice(*s->cam, setup));
    CHECK_THAT(cs::reorderBatchJson(sorted->order), ContainsSubstring("cam.operation.reorder"));
}

// Testing pass: sort by tool with repeated and mirrored operations and with operations on sketch curves (gap B7). A
// sketch operation works its curves, not the whole part; two on the same curve keep their order; a pattern changes
// nothing (the copies are the operation's own).
TEST_CASE("sort by tool with repeated, mirrored and sketch-curve operations", "[cam][sort][sketch]")
{
    auto s = base();
    const Uuid sketch = Uuid::fromString("f5000000-0000-4000-8000-000000000001");
    {
        auto withSketch = std::make_shared<doc::DocState>(*s);
        withSketch->features.push_back(doc::Feature{FeatureId{sketch}, "sketch", "Sketch 1", "{}", false, ""});
        s = withSketch;
    }
    const auto curve = [](int k) {
        return Uuid::fromString("e5000000-0000-4000-8000-00000000000" + std::to_string(k)).toString();
    };
    const auto onSketch = [&](std::uint64_t n, const std::string& type, std::uint64_t tool, int k,
                              const std::string& extra = "") {
        return command("cam.operation.add", R"({"id":")" + id('c', n) + R"(","setup":")" + id('a', 1) +
                                                R"(","type":")" + type + R"(","name":"Op )" + std::to_string(n) +
                                                R"(","tool":{"tool":")" + id('d', tool) + R"("},"cutting":)" +
                                                kCutting + R"(,"heights":)" + kHeights +
                                                R"(,"params":{},"sketchGeometry":[{"sketch":")" + sketch.toString() +
                                                R"(","entities":[")" + curve(k) + R"("]}])" + extra + "}");
    };
    const auto ref = [](int k) {
        return R"([{"body":")" + id('b', 1) + R"(","kind":"edge","names":[")" + std::string(64, char('0' + k)) +
               R"("]}])";
    };
    // 1 engrave T1 on curve 1, repeated on a grid; 2 contour T2 on a model edge, mirrored; 3 engrave T1 on curve 2;
    // 4 contour T2 on curve 1 (shares op 1's curve: stays after it); 5 engrave T1 on curve 3, round a centre.
    s = exec(s, onSketch(1, "engrave", 1, 1, R"(,"pattern":{"mode":"linear","countX":3,"pitchX":20})"));
    s = exec(s, command("cam.operation.add", R"({"id":")" + id('c', 2) + R"(","setup":")" + id('a', 1) +
                                                 R"(","type":"contour2d","name":"Op 2","tool":{"tool":")" + id('d', 2) +
                                                 R"("},"cutting":)" + kCutting + R"(,"heights":)" + kHeights +
                                                 R"(,"geometry":)" + ref(1) +
                                                 R"(,"params":{},"pattern":{"mode":"mirror","axis":"x","at":50}})"));
    s = exec(s, onSketch(3, "engrave", 1, 2));
    s = exec(s, onSketch(4, "contour2d", 2, 1));
    s = exec(s, onSketch(5, "engrave", 1, 3, R"(,"pattern":{"mode":"circular","count":4,"centerX":50,"centerY":30})"));
    REQUIRE(s->cam->operations.at(opId(1)).pattern.has_value());
    REQUIRE(s->cam->operations.at(opId(2)).pattern.has_value());
    const SetupId setup{Uuid::fromString(id('a', 1))};
    auto sorted = cs::sortByTool(*s->cam, setup);
    REQUIRE(sorted);
    CHECK(sorted->changesBefore == 5);
    CHECK(sorted->changesAfter == 2);
    // T1's three engravings first (none shares a curve with op 2), then T2's: op 2 and op 4 (after op 1, as it shares
    // its curve).
    CHECK(numbers(sorted->order) == std::vector<std::uint64_t>{1, 3, 5, 2, 4});
    // A facing pass (the whole part) added last stays last: nothing moves past it.
    s = exec(s, op(6, "face", 3));
    sorted = cs::sortByTool(*s->cam, setup);
    REQUIRE(sorted);
    CHECK(numbers(sorted->order).back() == 6);
}
