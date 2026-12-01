// Machining sketch curves directly (gap B7): an operation's sketchGeometry stored and read back, resolved into edges
// the generators take (contour2d on a sketch rectangle above a box), its input hash following the sketch, and a curve
// that is gone making the reference broken.
#include "engine_test_util.h"

#include "commands/cam_json.h"
#include "test_dispatcher.h"

#include <ray_api/cam_sketch.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <chrono>
#include <thread>

using Catch::Matchers::ContainsSubstring;
using namespace ray;
using namespace ray::cam;
using namespace ray::cam::test;

namespace {

const Uuid kSketch = Uuid::fromString("f5000000-0000-4000-8000-000000000001");
Uuid curve(int k)
{
    return Uuid::fromString("e5000000-0000-4000-8000-00000000000" + std::to_string(k));
}

// The sketch: a 60 x 30 rectangle from (20, 15), on the box's top (model z 20).
SketchCurves rectangle(double x0 = 20)
{
    SketchCurves s;
    s.plane = kernel::Plane{Vec3{0, 0, 20}, Vec3{0, 0, 1}, Vec3{1, 0, 0}};
    using K = kernel::ProfileCurve::Kind;
    const Vec2 a{x0, 15}, b{x0 + 60, 15}, c{x0 + 60, 45}, d{x0, 45};
    s.curves[curve(1)] = kernel::ProfileCurve{K::Line, {a, b}};
    s.curves[curve(2)] = kernel::ProfileCurve{K::Line, {b, c}};
    s.curves[curve(3)] = kernel::ProfileCurve{K::Line, {c, d}};
    s.curves[curve(4)] = kernel::ProfileCurve{K::Line, {d, a}};
    return s;
}

struct Env {
    ray::test::TestDispatcher ui;
    std::unique_ptr<IJobSystem> jobs = makeJobSystem(ui, 2);
    std::shared_ptr<OperationRegistry> types = [] {
        auto r = std::make_shared<OperationRegistry>();
        registerBuiltinOperationTypes(*r);
        return r;
    }();
    SketchCurves sketch = rectangle();
    std::unique_ptr<ICamEngine> engine =
        makeCamEngine(*jobs, types, [this](const doc::DocStatePtr& s, const doc::BuildResultPtr& b) {
            CamSnapshot snap = doc::camSnapshot(s, b);
            snap.sketches[FeatureId{kSketch}] = sketch;
            return snap;
        });
    doc::DocStatePtr state = std::make_shared<const doc::DocState>();
    doc::BuildResultPtr build;

    Env()
    {
        // A box body, and a sketch feature for the command's check (its props are not read here: the snapshot
        // function gives the curves).
        state = exec(state, command("body.set", R"({"id":")" + id('b', 1) + R"(","name":"Plate","role":"part"})"));
        auto withSketch = std::make_shared<doc::DocState>(*state);
        withSketch->features.push_back(doc::Feature{FeatureId{kSketch}, "sketch", "Sketch 1", "{}", false, ""});
        state = withSketch;
        auto b = std::make_shared<doc::BuildResult>();
        auto box = kernel::makeBox(Vec3{0, 0, 0}, Vec3{100, 60, 20});
        REQUIRE(box);
        b->bodies[body('b', 1)] =
            doc::BuiltBody{*box, naming::nameImported(FeatureId{Uuid::fromString(id('f', 1))}, *box)};
        build = b;
        state = exec(state, command("cam.library.embed", library(toolJson(1), {}, machineJson(1))));
        state = exec(state, setupAdd(1, "\"" + id('b', 1) + "\""));
        std::string entities;
        for (int k = 1; k <= 4; ++k)
            entities += std::string(k > 1 ? "," : "") + "\"" + curve(k).toString() + "\"";
        state = exec(state, command("cam.operation.add",
                                    R"({"id":")" + id('c', 1) + R"(","setup":")" + id('a', 1) +
                                        R"(","type":"contour2d","name":"Sketch contour","tool":{"tool":")" +
                                        id('d', 1) + R"("},"cutting":)" + kCutting + R"(,"heights":)" + kHeights +
                                        R"(,"params":{"side":"outside"},"sketchGeometry":[{"sketch":")" +
                                        kSketch.toString() + R"(","entities":[)" + entities + "]}]}"));
    }
    ~Env()
    {
        engine.reset();
        jobs.reset();
    }
    template <class Done>
    bool until(Done done)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (std::chrono::steady_clock::now() < deadline) {
            ui.runPending();
            if (done())
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return done();
    }
    Result<std::shared_ptr<const Toolpath>> generate()
    {
        auto job = engine->generate(state, build, opId(1));
        std::optional<Result<std::shared_ptr<const Toolpath>>> result;
        job.then([&](Result<std::shared_ptr<const Toolpath>> r) { result = std::move(r); });
        REQUIRE(until([&] { return result.has_value(); }));
        return *result;
    }
};

} // namespace

TEST_CASE("sketch curves are stored with the operation and only when there are any", "[cam][sketch]")
{
    Env e;
    const Operation& op = e.state->cam->operations.at(opId(1));
    REQUIRE(op.sketchGeometry.size() == 1);
    CHECK(op.sketchGeometry[0].entities.size() == 4);
    const std::string stored = doc::json::write(doc::camjson::toJson(op));
    CHECK_THAT(stored, ContainsSubstring("\"sketchGeometry\""));
    auto parsed = doc::json::parse(stored);
    REQUIRE(parsed);
    auto back = doc::camjson::readOperation(*parsed, doc::camjson::Source{doc::camjson::Source::Kind::Stored, "t"});
    REQUIRE(back);
    CHECK(back->sketchGeometry.size() == 1);
    // A sketch that is not in the document is refused by the command.
    (void)applyFails(e.state, command("cam.operation.edit", R"({"id":")" + id('c', 1) +
                                                                R"(","sketchGeometry":[{"sketch":")" + id('f', 9) +
                                                                R"(","entities":[")" + curve(1).toString() + "\"]}]}"));
}

TEST_CASE("a contour along sketch curves: generated beside them, following the sketch", "[cam][sketch]")
{
    Env e;
    auto tp = e.generate();
    INFO((tp ? std::string() : tp.error().message));
    REQUIRE(tp);
    // The tool (6 mm) runs 3 mm beside the rectangle (WCS = model here, Z 0 at the box top), at the bottom 5 below it.
    Nm minX = std::numeric_limits<Nm>::max(), maxX = std::numeric_limits<Nm>::min(), minZ = 0;
    for (const Move& m : (*tp)->moves) {
        if (m.role != MoveRole::Cut)
            continue;
        minX = std::min(minX, m.x);
        maxX = std::max(maxX, m.x);
        minZ = std::min(minZ, m.z);
    }
    // Outside the rectangle, the tool's 3 mm radius off it.
    CHECK(minX == toNm(17.0));
    CHECK(maxX == toNm(83.0));
    CHECK(minZ == -toNm(5.0));
    // The sketch moves 10 mm: the toolpath is out of date and follows it.
    const auto statusBefore = e.engine->status(e.state, e.build).at(opId(1)).status;
    CHECK(statusBefore == OpStatus::UpToDate);
    e.sketch = rectangle(30);
    CHECK(e.engine->status(e.state, e.build).at(opId(1)).status == OpStatus::Stale);
    // A curve taken out of the sketch: the reference is broken, saying to pick again.
    e.sketch.curves.erase(curve(3));
    const OpState broken = e.engine->status(e.state, e.build).at(opId(1));
    CHECK(broken.status == OpStatus::ReferenceBroken);
    CHECK_THAT(broken.message, ContainsSubstring("pick the curves again"));
}

TEST_CASE("a pocket inside sketch curves, a set depth below the sketch", "[cam][sketch]")
{
    Env e;
    e.state = exec(e.state, command("cam.operation.edit",
                                    R"({"id":")" + id('c', 1) +
                                        R"(","type":"pocket2d","params":{"area":"outside","bottomOffset":-3}})"));
    auto tp = e.generate();
    INFO((tp ? std::string() : tp.error().message));
    REQUIRE(tp);
    Nm minX = std::numeric_limits<Nm>::max(), maxX = std::numeric_limits<Nm>::min(), minZ = 0;
    for (const Move& m : (*tp)->moves) {
        if (m.role != MoveRole::Cut)
            continue;
        minX = std::min(minX, m.x);
        maxX = std::max(maxX, m.x);
        minZ = std::min(minZ, m.z);
    }
    // Inside the rectangle (20..80), the 6 mm tool's centre at least 3 mm in, down to 3 below the sketch.
    CHECK(minX >= toNm(23.0) - 1000);
    CHECK(maxX <= toNm(77.0) + 1000);
    CHECK(minZ == -toNm(3.0));
}

TEST_CASE("the curves of a sketch model, construction left out", "[cam][sketch]")
{
    sketch::Sketch s;
    const auto pt = [&](int k, double x, double y) {
        SketchEntId id{Uuid::fromString("a5000000-0000-4000-8000-00000000000" + std::to_string(k))};
        s.entities.push_back(sketch::Entity{id, sketch::Point{Vec2{x, y}}, false});
        return id;
    };
    const SketchEntId p1 = pt(1, 0, 0), p2 = pt(2, 10, 0), p3 = pt(3, 0, 5);
    s.entities.push_back(sketch::Entity{SketchEntId{curve(1)}, sketch::Line{p1, p2}, false});
    s.entities.push_back(sketch::Entity{SketchEntId{curve(2)}, sketch::Line{p1, p3}, true}); // construction
    s.entities.push_back(sketch::Entity{SketchEntId{curve(3)}, sketch::Circle{p3, 2.0}, false});
    const auto curves = api::cam_sketch::curvesOf(s);
    REQUIRE(curves.size() == 2);
    CHECK(curves.at(curve(1)).kind == kernel::ProfileCurve::Kind::Line);
    CHECK(curves.at(curve(1)).pts[1].x == 10.0);
    CHECK(curves.at(curve(3)).radius == 2.0);
}
