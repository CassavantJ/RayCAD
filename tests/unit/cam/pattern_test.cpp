// A pattern of an operation (gap row 2.10, cam.h OpPattern, cam/pattern.h): the copies of a toolpath on a grid and
// round a centre, the links between them, the refusals; stored with the operation and read back, in the input hash,
// and made by the engine after the type's own toolpath (contour2d on a sketch rectangle above a box).
#include "engine_test_util.h"

#include "cam/pattern.h"
#include "commands/cam_json.h"
#include "test_dispatcher.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <chrono>
#include <thread>

using Catch::Matchers::ContainsSubstring;
using namespace ray;
using namespace ray::cam;
using namespace ray::cam::test;

namespace {

Move mv(MoveKind kind, double x, double y, double z)
{
    Move m{};
    m.kind = kind;
    m.role = kind == MoveKind::Rapid ? MoveRole::Link : MoveRole::Cut;
    m.plane = ArcPlane::XY;
    m.feedMicronPerMin = kind == MoveKind::Rapid ? 0 : 500'000;
    m.x = toNm(x);
    m.y = toNm(y);
    m.z = toNm(z);
    return m;
}

// A small path: from above (10, 0) down, a quarter arc about (0, 0) to (0, 10), up.
Toolpath quarter()
{
    Toolpath t;
    t.startX = toNm(10);
    t.startY = 0;
    t.startZ = toNm(5);
    t.moves.push_back(mv(MoveKind::Linear, 10, 0, -1));
    Move a = mv(MoveKind::ArcCCW, 0, 10, -1);
    a.i = 0;
    a.j = 0;
    t.moves.push_back(a);
    t.moves.push_back(mv(MoveKind::Rapid, 0, 10, 5));
    t.stats.cutLengthMm = 6 + 15.7;
    t.stats.rapidLengthMm = 6;
    t.stats.maxZ = 5;
    return t;
}

bool at(const Move& m, double x, double y, double z)
{
    return std::abs(toMm(m.x) - x) < 1e-6 && std::abs(toMm(m.y) - y) < 1e-6 && std::abs(toMm(m.z) - z) < 1e-6;
}

const Uuid kSketch = Uuid::fromString("f5000000-0000-4000-8000-000000000001");
Uuid curve(int k)
{
    return Uuid::fromString("e5000000-0000-4000-8000-00000000000" + std::to_string(k));
}

struct Env {
    ray::test::TestDispatcher ui;
    std::unique_ptr<IJobSystem> jobs = makeJobSystem(ui, 2);
    std::shared_ptr<OperationRegistry> types = [] {
        auto r = std::make_shared<OperationRegistry>();
        registerBuiltinOperationTypes(*r);
        return r;
    }();
    SketchCurves sketch;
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
        // A 20 x 10 rectangle from (10, 10) on the top of a 100 x 60 x 20 box, contoured outside.
        sketch.plane = kernel::Plane{Vec3{0, 0, 20}, Vec3{0, 0, 1}, Vec3{1, 0, 0}};
        using K = kernel::ProfileCurve::Kind;
        const Vec2 a{10, 10}, b{30, 10}, c{30, 20}, d{10, 20};
        sketch.curves[curve(1)] = kernel::ProfileCurve{K::Line, {a, b}};
        sketch.curves[curve(2)] = kernel::ProfileCurve{K::Line, {b, c}};
        sketch.curves[curve(3)] = kernel::ProfileCurve{K::Line, {c, d}};
        sketch.curves[curve(4)] = kernel::ProfileCurve{K::Line, {d, a}};
        state = exec(state, command("body.set", R"({"id":")" + id('b', 1) + R"(","name":"Plate","role":"part"})"));
        auto withSketch = std::make_shared<doc::DocState>(*state);
        withSketch->features.push_back(doc::Feature{FeatureId{kSketch}, "sketch", "Sketch 1", "{}", false, ""});
        state = withSketch;
        auto bb = std::make_shared<doc::BuildResult>();
        auto box = kernel::makeBox(Vec3{0, 0, 0}, Vec3{100, 60, 20});
        REQUIRE(box);
        bb->bodies[body('b', 1)] =
            doc::BuiltBody{*box, naming::nameImported(FeatureId{Uuid::fromString(id('f', 1))}, *box)};
        build = bb;
        state = exec(state, command("cam.library.embed", library(toolJson(1), {}, machineJson(1))));
        state = exec(state, setupAdd(1, "\"" + id('b', 1) + "\""));
        std::string entities;
        for (int k = 1; k <= 4; ++k)
            entities += std::string(k > 1 ? "," : "") + "\"" + curve(k).toString() + "\"";
        state = exec(state, command("cam.operation.add",
                                    R"({"id":")" + id('c', 1) + R"(","setup":")" + id('a', 1) +
                                        R"(","type":"contour2d","name":"Pocket outline","tool":{"tool":")" +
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

TEST_CASE("a pattern: copies on a grid, linked over the top", "[cam][pattern]")
{
    const Toolpath t = quarter();
    OpPattern p;
    p.countX = 2;
    p.pitchX = 50;
    p.countY = 2;
    p.pitchY = -30;
    auto out = applyPattern(t, p);
    REQUIRE(out);
    // Four copies of 3 moves; between copies a rapid across (already at the top, Z 5) and none down (the start is at
    // Z 5 too): one link each.
    REQUIRE(out->moves.size() == 4 * 3 + 3);
    // The second copy: across to above its start (60, 0), then its moves moved by 50 along X, the arc centre too.
    CHECK(at(out->moves[3], 60, 0, 5));
    CHECK(out->moves[3].kind == MoveKind::Rapid);
    CHECK(at(out->moves[4], 60, 0, -1));
    CHECK(at(out->moves[5], 50, 10, -1));
    CHECK(toMm(out->moves[5].i) == Catch::Approx(50));
    // Row by row, X fastest: the third copy is at (0, -30).
    CHECK(at(out->moves[8], 10, -30, -1));
    CHECK(out->stats.cutLengthMm == Catch::Approx(4 * t.stats.cutLengthMm));
    CHECK(out->stats.rapidLengthMm > 4 * t.stats.rapidLengthMm);
    REQUIRE(out->warnings.size() == 1);
    CHECK_THAT(out->warnings.front(), ContainsSubstring("4 copies"));
    // One copy: the path as it is, no warning.
    p.countX = p.countY = 1;
    auto one = applyPattern(t, p);
    REQUIRE(one);
    CHECK(one->moves.size() == t.moves.size());
    CHECK(one->warnings.empty());
}

TEST_CASE("a pattern: copies round a centre, and what is refused", "[cam][pattern]")
{
    Toolpath t = quarter();
    OpPattern p;
    p.mode = OpPattern::Mode::Circular;
    p.count = 4; // 90 degrees apart
    auto out = applyPattern(t, p);
    REQUIRE(out);
    // Each copy ends above where the next starts (the quarter arc turned by a quarter turn): no link is needed.
    REQUIRE(out->moves.size() == 4 * 3);
    // The second copy turned by 90 degrees: its plunge at (0, 10), its arc to (-10, 0) about (0, 0), still
    // counter-clockwise.
    CHECK(at(out->moves[3], 0, 10, -1));
    CHECK(at(out->moves[4], -10, 0, -1));
    CHECK(out->moves[4].kind == MoveKind::ArcCCW);
    // About another centre, a given angle.
    p.count = 2;
    p.angleDeg = 180;
    p.centerX = 20;
    out = applyPattern(t, p);
    REQUIRE(out);
    CHECK(at(out->moves[4], 30, 0, -1)); // (10, 0) turned half a turn about (20, 0)

    // Refused: no copies, a grid without spacing, too many, arcs that cannot be turned.
    OpPattern bad;
    bad.countX = 0;
    CHECK_FALSE(checkPattern(bad));
    bad.countX = 2;
    CHECK_THAT(checkPattern(bad).error().message, ContainsSubstring("must not be 0"));
    bad.pitchX = 10;
    bad.countY = 1001;
    CHECK_FALSE(checkPattern(bad));
    Move xz = mv(MoveKind::ArcCW, 10, 0, -3);
    xz.plane = ArcPlane::XZ;
    t.moves.push_back(xz);
    p.angleDeg = 90;
    CHECK_THAT(applyPattern(t, p).error().message, ContainsSubstring("outside the XY plane"));
    p.angleDeg = 360; // a whole turn moves nothing
    p.count = 1;
    CHECK(applyPattern(t, p));
}

TEST_CASE("a pattern is stored with the operation, in its hash, and made by the engine", "[cam][pattern]")
{
    Env e;
    CHECK_FALSE(e.state->cam->operations.at(opId(1)).pattern.has_value());
    auto plain = e.generate();
    REQUIRE(plain);
    const std::size_t one = (*plain)->moves.size();
    const Hash256 before = (*plain)->inputHash;
    // A grid of 3 by 2, 30 mm and 20 mm apart.
    e.state =
        exec(e.state, command("cam.operation.edit",
                              R"({"id":")" + id('c', 1) +
                                  R"(","pattern":{"mode":"linear","countX":3,"pitchX":30,"countY":2,"pitchY":20}})"));
    const Operation& op = e.state->cam->operations.at(opId(1));
    REQUIRE(op.pattern.has_value());
    CHECK(op.pattern->copies() == 6);
    // Read back from the document's JSON as written.
    auto back = doc::camjson::readOperation(doc::camjson::toJson(op),
                                            doc::camjson::Source{doc::camjson::Source::Kind::Stored, "test"});
    REQUIRE(back);
    REQUIRE(back->pattern.has_value());
    CHECK(back->pattern->countX == 3);
    CHECK(back->pattern->pitchY == 20);
    auto made = e.generate();
    REQUIRE(made);
    CHECK((*made)->inputHash != before);
    CHECK((*made)->moves.size() >= 6 * one);
    CHECK((*made)->moves.size() <= 6 * one + 3 * 5);
    // Every point of the last copy is the first copy's moved by (60, 20).
    const auto& first = (*plain)->moves;
    const auto& all = (*made)->moves;
    for (std::size_t k = 0; k < one; ++k) {
        const Move& a = first[k];
        const Move& b = all[all.size() - one + k];
        if (a.kind == MoveKind::Dwell)
            continue;
        CHECK(b.x - a.x == toNm(60));
        CHECK(b.y - a.y == toNm(20));
        CHECK(b.z == a.z);
    }
    // Taken away: the toolpath and its hash are as before.
    e.state = exec(e.state, command("cam.operation.edit", R"({"id":")" + id('c', 1) + R"(","pattern":null})"));
    CHECK_FALSE(e.state->cam->operations.at(opId(1)).pattern.has_value());
    auto again = e.generate();
    REQUIRE(again);
    CHECK((*again)->inputHash == before);
    CHECK((*again)->moves.size() == one);
    // A bad pattern is refused by the command, naming the member.
    const Error refused =
        applyFails(e.state, command("cam.operation.edit",
                                    R"({"id":")" + id('c', 1) + R"(","pattern":{"mode":"linear","countX":2}})"));
    CHECK_THAT(refused.message, ContainsSubstring("pitchX"));
}

// Mirror: the type generates the second toolpath on the reflected geometry, so it cuts the mirrored rectangle in the
// same direction as the first (a reflected toolpath would run the other way round).
TEST_CASE("a mirror pattern: the type generates the mirrored copy, cut the same way round", "[cam][pattern]")
{
    Env e;
    auto plain = e.generate();
    REQUIRE(plain);
    const std::size_t one = (*plain)->moves.size();
    // The box is 100 wide: mirrored across X at 50 the rectangle from (10, 10) to (30, 20) goes to (70..90, 10..20).
    e.state = exec(e.state, command("cam.operation.edit", R"({"id":")" + id('c', 1) +
                                                              R"(","pattern":{"mode":"mirror","axis":"x","at":50}})"));
    const Operation& op = e.state->cam->operations.at(opId(1));
    REQUIRE(op.pattern.has_value());
    CHECK(op.pattern->mode == OpPattern::Mode::Mirror);
    CHECK(op.pattern->mirrorAt == 50);
    auto back = doc::camjson::readOperation(doc::camjson::toJson(op),
                                            doc::camjson::Source{doc::camjson::Source::Kind::Stored, "test"});
    REQUIRE(back);
    REQUIRE(back->pattern.has_value());
    CHECK(back->pattern->mode == OpPattern::Mode::Mirror);
    CHECK(back->pattern->mirrorAt == 50);
    auto made = e.generate();
    REQUIRE(made);
    CHECK((*made)->inputHash != (*plain)->inputHash);
    const auto& all = (*made)->moves;
    REQUIRE(all.size() > one);
    // The signed area the cutting moves sweep round (shoelace over their end points), per half.
    const auto turning = [](const std::vector<Move>& moves, std::size_t from, std::size_t to, double* minX,
                            double* maxX) {
        double area = 0;
        bool have = false;
        double px = 0, py = 0;
        *minX = 1e9;
        *maxX = -1e9;
        for (std::size_t k = from; k < to; ++k) {
            const Move& m = moves[k];
            if (m.role != MoveRole::Cut)
                continue;
            const double x = toMm(m.x), y = toMm(m.y);
            *minX = std::min(*minX, x);
            *maxX = std::max(*maxX, x);
            if (have)
                area += px * y - x * py;
            px = x;
            py = y;
            have = true;
        }
        return area;
    };
    double lo1 = 0, hi1 = 0, lo2 = 0, hi2 = 0;
    const double a1 = turning(all, 0, one, &lo1, &hi1);
    const double a2 = turning(all, one, all.size(), &lo2, &hi2);
    CHECK(hi1 < 50);
    CHECK(lo2 > 50);
    CHECK(lo2 == Catch::Approx(100 - hi1).margin(1e-3));
    CHECK(a1 != 0);
    CHECK((a1 > 0) == (a2 > 0)); // the same way round: climb stays climb
    // The first half is the toolpath as generated alone.
    for (std::size_t k = 0; k < one; ++k)
        CHECK(
            (all[k].x == (*plain)->moves[k].x && all[k].y == (*plain)->moves[k].y && all[k].z == (*plain)->moves[k].z));
    bool warned = false;
    for (const std::string& w : (*made)->warnings)
        warned = warned || w.find("mirrored copy") != std::string::npos;
    CHECK(warned);
}
