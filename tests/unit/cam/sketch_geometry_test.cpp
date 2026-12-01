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
#include <set>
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

Uuid pointId(int k)
{
    return Uuid::fromString("d5000000-0000-4000-8000-00000000000" + std::to_string(k));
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
    // A slot outline 6 mm wide above it (curves 5 to 8): two lines and two half circles.
    s.curves[curve(5)] = kernel::ProfileCurve{K::Line, {Vec2{30, 49}, Vec2{70, 49}}};
    s.curves[curve(6)] = kernel::ProfileCurve{K::Arc, {Vec2{70, 49}, Vec2{70, 55}, Vec2{70, 52}}, 3, true};
    s.curves[curve(7)] = kernel::ProfileCurve{K::Line, {Vec2{70, 55}, Vec2{30, 55}}};
    s.curves[curve(8)] = kernel::ProfileCurve{K::Arc, {Vec2{30, 55}, Vec2{30, 49}, Vec2{30, 52}}, 3, true};
    // A circle (curve 9) and a standalone point (point 1) to drill at.
    s.curves[curve(9)] = kernel::ProfileCurve{K::Circle, {Vec2{60, 30}}, 3, true};
    s.points[pointId(1)] = Vec2{40, 30};
    return s;
}

std::string entitiesJson(int first, int last)
{
    std::string out;
    for (int k = first; k <= last; ++k)
        out += std::string(k > first ? "," : "") + "\"" + curve(k).toString() + "\"";
    return out;
}

// A 5 mm drill, tool 'd' 8.
std::string drillJson()
{
    return R"({"schema":1,"id":")" + id('d', 8) +
           R"(","name":"Drill 5","type":"drill","flutes":2,"diameter":5,"tipAngle":118,"shankDiameter":5,)"
           R"("fluteLength":40,"overallLength":80,"defaultToolNumber":8})";
}

// A 3 mm ball end mill, tool 'd' 7 (engraving takes a centre-cutting point or ball).
std::string ballJson()
{
    return R"({"schema":1,"id":")" + id('d', 7) +
           R"(","name":"Ball 3","type":"ballEndMill","flutes":2,"diameter":3,"cornerRadius":1.5,"shankDiameter":3,)"
           R"("fluteLength":8,"shoulderLength":10,"overallLength":50,"defaultToolNumber":7})";
}

// A 6.35 mm 90 degree chamfer mill, tool 'd' 9.
std::string chamferJson()
{
    return R"({"schema":1,"id":")" + id('d', 9) +
           R"(","name":"Chamfer 90","type":"chamferMill","flutes":4,"diameter":6.35,"tipAngle":90,"tipDiameter":0,)"
           R"("shankDiameter":6.35,"fluteLength":3.175,"shoulderLength":3.175,"overallLength":63.5,)"
           R"("defaultToolNumber":9})";
}

// A sketch model with an ellipse: centre (50, 30), major radius 20 along X, minor 12.
sketch::Sketch ellipseModel(const Uuid& ellipse)
{
    sketch::Sketch s;
    const SketchEntId c{Uuid::fromString("a5000000-0000-4000-8000-000000000021")};
    const SketchEntId m{Uuid::fromString("a5000000-0000-4000-8000-000000000022")};
    s.entities.push_back(sketch::Entity{c, sketch::Point{Vec2{50, 30}}, false});
    s.entities.push_back(sketch::Entity{m, sketch::Point{Vec2{70, 30}}, false});
    s.entities.push_back(sketch::Entity{SketchEntId{ellipse}, sketch::Ellipse{c, m, 12.0}, false});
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
        state = exec(state, command("cam.library.embed",
                                    library(toolJson(1) + "," + ballJson() + "," + drillJson() + "," + chamferJson(),
                                            {}, machineJson(1))));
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
    // Operation 1 made a `type` with `params` on sketch curves first..last and tool 'd' `tool`, then generated.
    Result<std::shared_ptr<const Toolpath>> generateAs(const std::string& type, const std::string& params, int first,
                                                       int last, int tool = 1)
    {
        state = exec(state, command("cam.operation.edit",
                                    R"({"id":")" + id('c', 1) + R"(","type":")" + type + R"(","params":)" + params +
                                        R"(,"tool":{"tool":")" + id('d', static_cast<std::uint64_t>(tool)) +
                                        R"("},"sketchGeometry":[{"sketch":")" + kSketch.toString() +
                                        R"(","entities":[)" + entitiesJson(first, last) + "]}]}"));
        return generate();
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

namespace {
struct Range {
    Nm minX = std::numeric_limits<Nm>::max(), maxX = std::numeric_limits<Nm>::min();
    Nm minY = std::numeric_limits<Nm>::max(), maxY = std::numeric_limits<Nm>::min();
    Nm minZ = 0;
    std::size_t cuts = 0;
};
Range cutRange(const Toolpath& tp)
{
    Range r;
    for (const Move& m : tp.moves) {
        if (m.role != MoveRole::Cut && m.role != MoveRole::Plunge && m.role != MoveRole::Ramp)
            continue;
        ++r.cuts;
        r.minX = std::min(r.minX, m.x);
        r.maxX = std::max(r.maxX, m.x);
        r.minY = std::min(r.minY, m.y);
        r.maxY = std::max(r.maxY, m.y);
        r.minZ = std::min(r.minZ, m.z);
    }
    return r;
}
} // namespace

TEST_CASE("engrave, adaptive2d and slot on sketch curves", "[cam][sketch]")
{
    Env e;
    SECTION("engrave along the rectangle")
    {
        auto tp = e.generateAs("engrave", R"({"depth":0.3})", 1, 4, 7);
        INFO((tp ? std::string() : tp.error().message));
        REQUIRE(tp);
        const Range r = cutRange(**tp);
        CHECK(r.cuts > 0);
        CHECK(r.minX == toNm(20.0));
        CHECK(r.maxX == toNm(80.0));
        CHECK(r.minZ == -toNm(0.3));
    }
    SECTION("adaptive roughing inside the rectangle")
    {
        auto tp = e.generateAs("adaptive2d", R"({"area":"outside","bottomOffset":-3})", 1, 4);
        INFO((tp ? std::string() : tp.error().message));
        REQUIRE(tp);
        const Range r = cutRange(**tp);
        CHECK(r.minX >= toNm(23.0) - 1000);
        CHECK(r.maxX <= toNm(77.0) + 1000);
        CHECK(r.minZ == -toNm(3.0));
    }
    SECTION("a slot along the slot outline")
    {
        auto tp = e.generateAs("slot", R"({"slotFrom":"edges","bottomOffset":-2})", 5, 8);
        INFO((tp ? std::string() : tp.error().message));
        REQUIRE(tp);
        const Range r = cutRange(**tp);
        // The 6 mm tool along the centre line Y52 from X30 to X70.
        CHECK(r.minY == toNm(52.0));
        CHECK(r.maxY == toNm(52.0));
        CHECK(r.minX == toNm(30.0));
        CHECK(r.maxX == toNm(70.0));
        CHECK(r.minZ == -toNm(2.0));
    }
}

TEST_CASE("drilling at sketch points and circle centres, to a depth given", "[cam][sketch]")
{
    Env e;
    e.state = exec(e.state, command("cam.operation.edit",
                                    R"({"id":")" + id('c', 1) +
                                        R"(","type":"drill","params":{"cycle":"drill","depthFrom":"value","depth":5},)"
                                        R"("tool":{"tool":")" +
                                        id('d', 8) + R"("},"sketchGeometry":[{"sketch":")" + kSketch.toString() +
                                        R"(","entities":[")" + pointId(1).toString() + R"(",")" + curve(9).toString() +
                                        "\"]}]}"));
    auto tp = e.generate();
    INFO((tp ? std::string() : tp.error().message));
    REQUIRE(tp);
    std::set<std::pair<Nm, Nm>> holes;
    for (const Move& m : (*tp)->moves) {
        if (m.kind == MoveKind::CycleDrill)
            holes.insert({m.x, m.y});
    }
    CHECK(holes == std::set<std::pair<Nm, Nm>>{{toNm(40.0), toNm(30.0)}, {toNm(60.0), toNm(30.0)}});
    // Without a depth given there is none in the model to drill to.
    e.state = exec(e.state, command("cam.operation.edit",
                                    R"({"id":")" + id('c', 1) + R"(","params":{"cycle":"drill","depthFrom":"hole"}})"));
    auto refused = e.generate();
    REQUIRE_FALSE(refused);
    CHECK_THAT(refused.error().message, ContainsSubstring("Depth from"));
}

TEST_CASE("a setup with no part body, its stock a body, machined from sketch curves", "[cam][sketch]")
{
    Env e;
    // Setup 2: no part body; the box is its stock.
    e.state = exec(e.state, command("cam.setup.add", R"({"id":")" + id('a', 2) +
                                                         R"(","name":"Plate","partBodies":[],)"
                                                         R"("stock":{"type":"solid","body":")" +
                                                         id('b', 1) + R"("},"machine":")" + id('9', 1) + "\"}"));
    // Box or cylinder stock still needs part bodies.
    (void)applyFails(e.state, command("cam.setup.add", R"({"id":")" + id('a', 3) +
                                                           R"(","name":"Bad","partBodies":[],"machine":")" +
                                                           id('9', 1) + "\"}"));
    e.state = exec(e.state, command("cam.operation.reorder",
                                    R"({"id":")" + id('c', 1) + R"(","index":0,"setup":")" + id('a', 2) + "\"}"));
    auto tp = e.generate();
    INFO((tp ? std::string() : tp.error().message));
    REQUIRE(tp);
    const Range r = cutRange(**tp);
    CHECK(r.minX == toNm(17.0));
    CHECK(r.maxX == toNm(83.0));
}

TEST_CASE("a sketch slot entity gives its sides and end half circles; standalone points", "[cam][sketch]")
{
    sketch::Sketch s;
    const auto pt = [&](int k, double x, double y) {
        SketchEntId id{Uuid::fromString("a5000000-0000-4000-8000-00000000001" + std::to_string(k))};
        s.entities.push_back(sketch::Entity{id, sketch::Point{Vec2{x, y}}, false});
        return id;
    };
    const SketchEntId a = pt(1, 0, 0), b = pt(2, 20, 0);
    pt(3, 5, 5); // stands alone
    const Uuid slot = curve(1);
    s.entities.push_back(sketch::Entity{SketchEntId{slot}, sketch::Slot{a, b, 6.0}, false});
    const auto curves = api::cam_sketch::curvesOf(s);
    REQUIRE(curves.size() == 4);
    const kernel::ProfileCurve& side = curves.at(api::cam_sketch::slotCurveId(slot, 0));
    CHECK(side.kind == kernel::ProfileCurve::Kind::Line);
    CHECK(side.pts[0].y == -3.0);
    CHECK(side.pts[1].x == 20.0);
    const kernel::ProfileCurve& end = curves.at(api::cam_sketch::slotCurveId(slot, 1));
    CHECK(end.kind == kernel::ProfileCurve::Kind::Arc);
    CHECK(end.radius == 3.0);
    const auto points = api::cam_sketch::pointsOf(s);
    REQUIRE(points.size() == 1);
    CHECK(points.begin()->second.x == 5.0);
}

TEST_CASE("a sketch ellipse gives sixteen cubic pieces on it, joined end to end", "[cam][sketch][ellipse]")
{
    const Uuid ellipse = curve(1);
    const sketch::Sketch s = ellipseModel(ellipse);
    const auto curves = api::cam_sketch::curvesOf(s);
    REQUIRE(curves.size() == static_cast<std::size_t>(api::cam_sketch::kEllipsePieces));
    const auto onEllipse = [](Vec2 p) {
        const double u = (p.x - 50) / 20, v = (p.y - 30) / 12;
        return std::abs(u * u + v * v - 1);
    };
    std::optional<Vec2> last;
    for (int k = 0; k < api::cam_sketch::kEllipsePieces; ++k) {
        const kernel::ProfileCurve& c = curves.at(api::cam_sketch::ellipseCurveId(ellipse, k));
        REQUIRE(c.kind == kernel::ProfileCurve::Kind::Bspline);
        REQUIRE(c.pts.size() == 4);
        if (last) {
            CHECK(c.pts[0].x == last->x);
            CHECK(c.pts[0].y == last->y);
        }
        last = c.pts[3];
        // Along the piece (a cubic Bezier) it stays on the ellipse.
        for (const double t : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            const double a = (1 - t) * (1 - t) * (1 - t), b = 3 * (1 - t) * (1 - t) * t, cc = 3 * (1 - t) * t * t,
                         d = t * t * t;
            const Vec2 p{a * c.pts[0].x + b * c.pts[1].x + cc * c.pts[2].x + d * c.pts[3].x,
                         a * c.pts[0].y + b * c.pts[1].y + cc * c.pts[2].y + d * c.pts[3].y};
            CHECK(onEllipse(p) < 1e-6);
        }
    }
    // Closed: the last ends where the first starts, at the end of the major axis.
    CHECK(curves.at(api::cam_sketch::ellipseCurveId(ellipse, 0)).pts[0].x == 70.0);
    CHECK(last->x == 70.0);
    CHECK(last->y == 30.0);
    // Its centre and axis end are no places to drill.
    CHECK(api::cam_sketch::pointsOf(s).empty());
}

TEST_CASE("engrave and a pocket along a sketch ellipse", "[cam][sketch][ellipse]")
{
    Env e;
    const Uuid ellipse = Uuid::fromString("e5000000-0000-4000-8000-0000000000e1");
    std::string entities;
    for (const auto& [id, c] : api::cam_sketch::curvesOf(ellipseModel(ellipse))) {
        e.sketch.curves[id] = c;
    }
    for (int k = 0; k < api::cam_sketch::kEllipsePieces; ++k)
        entities +=
            std::string(k > 0 ? "," : "") + "\"" + api::cam_sketch::ellipseCurveId(ellipse, k).toString() + "\"";
    const auto edit = [&](const std::string& type, const std::string& params, int tool) {
        e.state = exec(e.state, command("cam.operation.edit",
                                        R"({"id":")" + id('c', 1) + R"(","type":")" + type + R"(","params":)" + params +
                                            R"(,"tool":{"tool":")" + id('d', static_cast<std::uint64_t>(tool)) +
                                            R"("},"sketchGeometry":[{"sketch":")" + kSketch.toString() +
                                            R"(","entities":[)" + entities + "]}]}"));
        return e.generate();
    };
    SECTION("engrave on it")
    {
        auto tp = edit("engrave", R"({"depth":0.3})", 7);
        INFO((tp ? std::string() : tp.error().message));
        REQUIRE(tp);
        const Range r = cutRange(**tp);
        CHECK(r.minZ == -toNm(0.3));
        // Every cut ends on the ellipse (within 10 um; arcs fitted to it may pass its extremes between their ends).
        std::size_t onIt = 0;
        for (const Move& m : (*tp)->moves) {
            if (m.role != MoveRole::Cut || m.z != -toNm(0.3))
                continue;
            const double u = (toMm(m.x) - 50) / 20, v = (toMm(m.y) - 30) / 12;
            const double off = std::abs(std::sqrt(u * u + v * v) - 1) * 20; // at most the distance off it, mm
            INFO("cut to X" << toMm(m.x) << " Y" << toMm(m.y));
            CHECK(off < 0.01);
            ++onIt;
        }
        CHECK(onIt >= 16);
        CHECK(r.minX >= toNm(30.0) - 5000);
        CHECK(r.maxX <= toNm(70.0) + 5000);
        CHECK(r.minY >= toNm(18.0) - 5000);
        CHECK(r.maxY <= toNm(42.0) + 5000);
    }
    SECTION("a pocket inside it")
    {
        auto tp = edit("pocket2d", R"({"area":"outside","bottomOffset":-2})", 1);
        INFO((tp ? std::string() : tp.error().message));
        REQUIRE(tp);
        const Range r = cutRange(**tp);
        // The 6 mm tool's centre at least 3 mm inside: X 33..67 at most.
        CHECK(r.minX >= toNm(33.0) - 1000);
        CHECK(r.maxX <= toNm(67.0) + 1000);
        CHECK(r.minZ == -toNm(2.0));
    }
}

TEST_CASE("a chamfer along sketch curves: the material side from its parameter", "[cam][sketch][chamfer]")
{
    Env e;
    SECTION("material inside the outline: the tool runs outside it")
    {
        auto tp = e.generateAs("chamfer2d", R"({"width":0.5,"tipOffset":0.3,"sketchMaterial":"inside"})", 1, 4, 9);
        INFO((tp ? std::string() : tp.error().message));
        REQUIRE(tp);
        const Range r = cutRange(**tp);
        // A 90 degree tool: its axis 0.3 mm (the tip offset) off the edge, the tip 0.5 + 0.3 below it.
        CHECK(r.minX == toNm(19.7));
        CHECK(r.maxX == toNm(80.3));
        CHECK(r.minZ == -toNm(0.8));
    }
    SECTION("material outside it (a hole's rim): the tool runs inside")
    {
        auto tp = e.generateAs("chamfer2d", R"({"width":0.5,"tipOffset":0.3,"sketchMaterial":"outside"})", 1, 4, 9);
        INFO((tp ? std::string() : tp.error().message));
        REQUIRE(tp);
        const Range r = cutRange(**tp);
        CHECK(r.minX == toNm(20.3));
        CHECK(r.maxX == toNm(79.7));
    }
    SECTION("an open chain is refused")
    {
        auto tp = e.generateAs("chamfer2d", R"({"width":0.5,"tipOffset":0.3})", 1, 3, 9);
        REQUIRE_FALSE(tp);
        CHECK_THAT(tp.error().message, ContainsSubstring("do not close"));
    }
}

TEST_CASE("a sketch elliptical arc gives cubic pieces from its start to its end, either way", "[cam][sketch][ellipse]")
{
    const auto model = [](bool ccw) {
        sketch::Sketch s;
        const auto pt = [&](int k, double x, double y) {
            SketchEntId id{Uuid::fromString("a5000000-0000-4000-8000-00000000003" + std::to_string(k))};
            s.entities.push_back(sketch::Entity{id, sketch::Point{Vec2{x, y}}, false});
            return id;
        };
        const SketchEntId c = pt(1, 50, 30), m = pt(2, 70, 30), a = pt(3, 70, 30), b = pt(4, 50, 42);
        s.entities.push_back(sketch::Entity{SketchEntId{curve(2)}, sketch::EllipseArc{c, m, a, b, 12.0, ccw}, false});
        return s;
    };
    for (const bool ccw : {true, false}) {
        INFO((ccw ? "counter-clockwise" : "clockwise"));
        const sketch::Sketch s = model(ccw);
        const auto curves = api::cam_sketch::curvesOf(s);
        // A quarter of the ellipse counter-clockwise (4 pieces), three quarters clockwise (12).
        REQUIRE(curves.size() == (ccw ? 4u : 12u));
        std::optional<Vec2> last;
        for (int k = 0; k < static_cast<int>(curves.size()); ++k) {
            const kernel::ProfileCurve& c = curves.at(api::cam_sketch::ellipseCurveId(curve(2), k));
            if (k == 0) {
                CHECK(c.pts[0].x == 70.0);
                CHECK(c.pts[0].y == 30.0);
            } else {
                CHECK(c.pts[0].x == last->x);
                CHECK(c.pts[0].y == last->y);
            }
            last = c.pts[3];
            const Vec2 mid{(c.pts[0].x + 3 * c.pts[1].x + 3 * c.pts[2].x + c.pts[3].x) / 8,
                           (c.pts[0].y + 3 * c.pts[1].y + 3 * c.pts[2].y + c.pts[3].y) / 8};
            const double u = (mid.x - 50) / 20, v = (mid.y - 30) / 12;
            CHECK(std::abs(u * u + v * v - 1) < 1e-6);
            // Counter-clockwise it stays in the first quadrant; clockwise it goes through the others.
            if (ccw)
                CHECK((mid.x >= 50 && mid.y >= 30));
        }
        CHECK(last->x == 50.0);
        CHECK(last->y == 42.0);
        CHECK(api::cam_sketch::pointsOf(s).empty()); // its own points are no places to drill
    }
}
