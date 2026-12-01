// The 3D operations in combination, through the document and the CAM engine with the app's simulator
// (ray_api/cam_sim.h makeSetupSimulator), on one part: a 60 x 40 block with a round boss (r 6, Z 10) whose base has a
// concave fillet of radius 2 and a sphere cap (r 10, top Z 6), and a vise jaw as a fixture body of the setup, 1 mm off
// the block's left side and 1 mm above its top.
//
// FINISHING COMBINATIONS. Each 3D finishing type (parallel3d, waterline3d, scallop3d, pencil3d, flatarea3d) with arc
// leads on, after an adaptive3d rough and an adaptive3d rest operation ("restMachining": "previous") in the same setup,
// with the fixture present, and with toolpath edits applied (a middle pass and a region over the boss removed through
// cam.operation.trim). None of the five has a rest machining option (docs/operation_types.md, "Known limits"): they
// finish the part, whatever the earlier operations left. Each trimmed toolpath goes through the independent invariant
// checker (tests/unit/cam/invariants) with the geometry the engine gave the type (the part and the fixture meshed, the
// real tool shape): no gouge into the part or the fixture, no rapid into material, no link through it. The rest
// operation is checked the same way, against the stock box. All [slow] but flatarea3d's (the tests/tiers.cmake slow
// tier: ray_cam_combo3d_slow).
//
// AS MACHINED. adaptive3d, then waterline3d, then pencil3d in one setup, simulated as the app simulates a setup
// (ray_api/cam_sim.h buildSimProgram, sim::makeSimulator, a 0.1 mm cell), and the simulated stock compared with the
// design part by sim::DeviationField (the colour map's distances): the signed distance to the part (+ stock left,
// - gouge) at every vertex of the stock's mesh, and at points every 0.2 mm on its triangles (its vertices alone miss
// the walls). Reported by region (steep wall, the fillet's corner, shallow areas) as max and percentiles; checked: no
// simulation error (gouge, rapid into stock, the jaw hit), nowhere below the part beyond the cell and the tolerances,
// and on the steep wall and in the corner, where the finishing operations reach, no more stock left than their scallop
// (waterline: a ball of radius R at stepdown s leaves R - sqrt(R^2 - s^2 / 4)) or the corner a ball of radius R > the
// fillet's r cannot enter ((R - r)(sqrt 2 - 1)), plus the cell, the tolerance and the chords. The shallow areas only
// the rough reaches (no finishing type here cuts them) are reported, not bounded; the most stock left anywhere is along
// the block's left edge by the jaw, which every operation keeps off. [slow].
#include "engine_test_util.h"
#include "pocket2d_test_util.h"
#include "test_dispatcher.h"

#include "cam/toolpath_edit.h"
#include "checker.h"

#include <ray/cam.h>
#include <ray/document.h>
#include <ray/sim.h>
#include <ray_api/cam_sim.h>
#include <ray_api/cam_trim.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace ray;
using namespace ray::cam;
using namespace ray::cam::test;

namespace {

// ---------- The part and the fixture ----------
constexpr double kBossX = 40, kBossY = 20, kBossR = 6, kFillet = 2, kBossTop = 10;
constexpr double kCapX = 16, kCapY = 20, kCapCz = -4, kCapR = 10;

kernel::Shape unite(const kernel::Shape& a, const kernel::Shape& b)
{
    JobContext ctx;
    auto r = kernel::boolean(kernel::BoolOp::Union, a, b, ctx);
    if (!r)
        FAIL("union failed: " << r.error().message);
    return r->shape;
}

kernel::Shape revolved(const kernel::ProfileLoop& loop, double cx, double cy)
{
    const kernel::Profile p{kernel::Plane{Vec3{cx, cy, 0}, Vec3{0, -1, 0}, Vec3{1, 0, 0}}, {loop}};
    JobContext ctx;
    auto r = kernel::revolve(p, Vec3{cx, cy, 0}, Vec3{0, 0, 1}, 2 * kPi, ctx);
    if (!r)
        FAIL("revolve failed: " << r.error().message);
    return r->op.shape;
}

const kernel::Shape& comboPart()
{
    static const kernel::Shape part = [] {
        kernel::Shape s = box(Vec3{0, 0, -10}, Vec3{60, 40, 0});
        // The boss: r 6 up to Z 10, a concave fillet of r 2 at its base (footprint r 8).
        kernel::ProfileLoop boss;
        const double r = kBossR, f = kFillet;
        boss.curves = {lineC({0, 0}, {r + f, 0}), arcC({r, f}, {r + f, 0}, {r + f, f}, f), lineC({r, f}, {r, kBossTop}),
                       lineC({r, kBossTop}, {0, kBossTop}), lineC({0, kBossTop}, {0, 0})};
        s = unite(s, revolved(boss, kBossX, kBossY));
        // The sphere cap: r 10 about (16, 20, -4), cut at Z 0 (base r 9.165, top Z 6).
        const double base = std::sqrt(kCapR * kCapR - kCapCz * kCapCz), top = kCapCz + kCapR;
        kernel::ProfileLoop cap;
        cap.curves = {lineC({0, 0}, {base, 0}), arcC({base, 0}, {0, top}, {0, kCapCz}, kCapR), lineC({0, top}, {0, 0})};
        s = unite(s, revolved(cap, kCapX, kCapY));
        return s;
    }();
    return part;
}

// A vise jaw left of the block: x -8..-1, y 5..35, up to Z 1 (1 mm above the block's top).
const kernel::Shape& jaw()
{
    static const kernel::Shape s = box(Vec3{-8, 5, -10}, Vec3{-1, 35, 1});
    return s;
}

// ---------- The types, recording what the engine gave them ----------
struct Recorded {
    Operation op;
    ResolvedGeometry geom;
};
struct Recorder {
    std::mutex mutex;
    std::map<OperationId, Recorded> seen;
    static Recorder& instance()
    {
        static Recorder r;
        return r;
    }
};

class Recording final : public IOperationType {
public:
    explicit Recording(const IOperationType& inner) : inner_(inner) {}
    std::string_view typeName() const override { return inner_.typeName(); }
    std::string_view paramsSchemaJson() const override { return inner_.paramsSchemaJson(); }
    Status validate(const GenerateInput& in) const override { return inner_.validate(in); }
    Result<std::vector<std::string>> check(const GenerateInput& in) const override { return inner_.check(in); }
    Result<Toolpath> generate(const GenerateInput& in, JobContext& ctx) const override
    {
        {
            Recorder& r = Recorder::instance();
            std::lock_guard<std::mutex> lock(r.mutex);
            r.seen[in.op.id] = Recorded{in.op, in.geom};
        }
        return inner_.generate(in, ctx);
    }

private:
    const IOperationType& inner_;
};

// Every built-in type, recording.
std::shared_ptr<const OperationRegistry> recordingTypes()
{
    static const std::shared_ptr<OperationRegistry> builtins = [] {
        auto r = std::make_shared<OperationRegistry>();
        registerBuiltinOperationTypes(*r);
        return r;
    }();
    auto out = std::make_shared<OperationRegistry>();
    for (const std::string_view name : builtins->types())
        out->add(std::make_unique<Recording>(*builtins->find(name)));
    return out;
}

Recorded recorded(const OperationId& id)
{
    Recorder& r = Recorder::instance();
    std::lock_guard<std::mutex> lock(r.mutex);
    const auto it = r.seen.find(id);
    REQUIRE(it != r.seen.end());
    return it->second;
}

// ---------- The document ----------
std::string toolJson3d(std::uint64_t n, const char* type, double diameter, double corner)
{
    std::string out = R"({"schema":1,"id":")" + id('d', n) + R"(","name":"Tool )" + std::to_string(n) +
                      R"(","type":")" + type + R"(","flutes":3,"diameter":)" + std::to_string(diameter);
    if (corner > 0)
        out += R"(,"cornerRadius":)" + std::to_string(corner);
    return out + R"(,"shankDiameter":)" + std::to_string(diameter) +
           R"(,"fluteLength":30,"shoulderLength":30,"overallLength":80,"defaultToolNumber":)" + std::to_string(n) + "}";
}

// Tools: 1 flat 10, 2 flat 6, 3 ball 6, 4 ball 5.
constexpr std::uint64_t kFlat10 = 1, kFlat6 = 2, kBall6 = 3, kBall5 = 4;

doc::Command addOp(std::uint64_t n, const std::string& type, std::uint64_t tool, const std::string& params)
{
    return command("cam.operation.add", R"({"id":")" + id('c', n) + R"(","setup":")" + id('a', 1) + R"(","type":")" +
                                            type + R"(","name":")" + type + " " + std::to_string(n) +
                                            R"(","tool":{"tool":")" + id('d', tool) +
                                            R"("},"cutting":{"rpm":8000,"feedCut":1200,"feedPlunge":300},"heights":)" +
                                            kHeights + R"(,"params":)" + params + "}");
}

constexpr const char* kRough = R"({"stepdown":3,"stepover":25,"stockToLeaveRadial":0.3,"stockToLeaveAxial":0.2})";
constexpr const char* kRest =
    R"({"stepdown":3,"stepover":25,"stockToLeaveRadial":0.3,"stockToLeaveAxial":0.2,"restMachining":"previous"})";

struct Doc {
    doc::DocStatePtr state = std::make_shared<const doc::DocState>();
    doc::BuildResultPtr build;

    Doc()
    {
        state = exec(state, command("body.set", R"({"id":")" + id('b', 1) + R"(","name":"Part","role":"part"})"));
        state = exec(state, command("body.set", R"({"id":")" + id('b', 2) + R"(","name":"Jaw","role":"fixture"})"));
        auto b = std::make_shared<doc::BuildResult>();
        b->bodies[body('b', 1)] =
            doc::BuiltBody{comboPart(), naming::nameImported(FeatureId{Uuid::fromString(id('f', 1))}, comboPart())};
        b->bodies[body('b', 2)] =
            doc::BuiltBody{jaw(), naming::nameImported(FeatureId{Uuid::fromString(id('f', 2))}, jaw())};
        build = b;
        state = exec(state, command("cam.library.embed", library(toolJson3d(kFlat10, "flatEndMill", 10, 0) + "," +
                                                                     toolJson3d(kFlat6, "flatEndMill", 6, 0) + "," +
                                                                     toolJson3d(kBall6, "ballEndMill", 6, 3) + "," +
                                                                     toolJson3d(kBall5, "ballEndMill", 5, 2.5),
                                                                 {}, machineJson(1))));
        state = exec(
            state, setupAdd(1, "\"" + id('b', 1) + "\"",
                            R"(,"fixtureBodies":[")" + id('b', 2) + R"("],"stock":{"type":"box","zPos":2,"zNeg":0})"));
    }
    void add(const doc::Command& c) { state = exec(state, c); }
    lib::Tool tool(std::uint64_t op) const
    {
        const Operation& o = state->cam->operations.at(opId(op));
        return generatorTool(state->cam->tools.at(o.tool.tool).item);
    }
};

struct Env {
    ray::test::TestDispatcher ui;
    std::unique_ptr<IJobSystem> jobs;
    std::unique_ptr<ICamEngine> engine;

    Env() : jobs(makeJobSystem(ui, 4))
    {
        REQUIRE(jobs);
        CamEngineOptions options;
        options.simulateSetup = api::cam_sim::makeSetupSimulator(*jobs);
        engine = makeCamEngine(*jobs, recordingTypes(), &doc::camSnapshot, std::move(options));
        REQUIRE(engine);
    }
    ~Env()
    {
        engine.reset();
        jobs.reset();
    }
    std::shared_ptr<const Toolpath> generate(const Doc& d, std::uint64_t op)
    {
        auto job = engine->generate(d.state, d.build, opId(op));
        auto slot = std::make_shared<std::optional<Result<std::shared_ptr<const Toolpath>>>>();
        job.then([slot](Result<std::shared_ptr<const Toolpath>> r) { *slot = std::move(r); });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(900);
        while (!slot->has_value() && std::chrono::steady_clock::now() < deadline) {
            ui.runPending();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        REQUIRE(slot->has_value());
        if (!**slot)
            FAIL("operation " << op << " failed: " << (**slot).error().message);
        return ***slot;
    }
};

std::size_t countRole(const Toolpath& p, MoveRole role)
{
    return static_cast<std::size_t>(
        std::count_if(p.moves.begin(), p.moves.end(), [&](const Move& m) { return m.role == role; }));
}

void printWarnings(const char* what, const Toolpath& p)
{
    std::printf("%s: %zu moves, %zu lead-ins, cut %.1f mm, rapid %.1f mm, %zu warnings\n", what, p.moves.size(),
                countRole(p, MoveRole::LeadIn), p.stats.cutLengthMm, p.stats.rapidLengthMm, p.warnings.size());
    for (const std::string& w : p.warnings)
        std::printf("  %s %s\n", trim::isNote(w) ? "note:" : "warning:", w.c_str());
}

// The finishing operation `type` (operation 3, tool `tool`, arc leads) after the rough (1) and the rest (2), its
// middle pass and a region over the boss's right half removed: the trimmed toolpath through the checker.
void finishingCombination(const std::string& type, std::uint64_t tool, const std::string& params)
{
    Doc d;
    d.add(addOp(1, "adaptive3d", kFlat10, kRough));
    d.add(addOp(2, "adaptive3d", kFlat6, kRest));
    d.add(addOp(3, type, tool, params));
    Env e;
    const auto t0 = std::chrono::steady_clock::now();
    const auto plain = e.generate(d, 3);
    printWarnings((type + ", whole").c_str(), *plain);
    CHECK(countRole(*plain, MoveRole::LeadIn) > 0); // leads were proven somewhere
    const auto passes = api::cam_trim::passesOf(*plain);
    REQUIRE(passes.size() >= 3);
    const std::size_t k = passes.size() / 2;
    const std::string passEdit = api::cam_trim::passEditJson(*plain, k, passes[k].first);
    // The region over the boss's right half, in the setup's WCS (the edits' frame; the recorded geometry's).
    const Xform wcsFromModel = recorded(opId(3)).geom.wcsFromModel;
    std::vector<Vec2> polygon;
    for (const Vec2 q : {Vec2{kBossX, kBossY - 12}, Vec2{kBossX + 12, kBossY - 12}, Vec2{kBossX + 12, kBossY + 12},
                         Vec2{kBossX, kBossY + 12}}) {
        const Vec3 w = api::cam_trim::apply(wcsFromModel, Vec3{q.x, q.y, 0});
        polygon.push_back(Vec2{w.x, w.y});
    }
    const std::string region = api::cam_trim::regionEditJson(polygon);
    d.add(command("cam.operation.trim", api::cam_trim::trimArgsJson(opId(3), {passEdit, region})));
    const auto trimmed = e.generate(d, 3);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    printWarnings((type + ", trimmed").c_str(), *trimmed);
    CHECK(trimmed->hash() != plain->hash());
    CHECK(std::any_of(trimmed->warnings.begin(), trimmed->warnings.end(), [](const std::string& w) {
        return trim::isNote(w) && w.find("1 pass removed") != std::string::npos;
    }));

    const Recorded seen = recorded(opId(3));
    REQUIRE(seen.geom.fixtureShapes.size() == 1); // the jaw
    const lib::Tool t = d.tool(3);
    const lib::MachineDef machine = ray::cam::test::machine();
    invariants::Claims claims = invariants::claimsFor(seen.op, seen.geom);
    claims.wcsInMachine = Vec3{100, 100, -400};
    claims.direction = invariants::Direction::Any;
    claims.initialStock = invariants::InitialStock::Part; // finishing: the earlier operations left the part
    const auto c0 = std::chrono::steady_clock::now();
    const auto found = invariants::check(invariants::CheckInput{*trimmed, seen.geom, t, nullptr, &machine, claims});
    std::printf("%s: engine %.1f s, checker %.1f s, %zu findings\n", type.c_str(), seconds,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - c0).count(), found.size());
    INFO(invariants::describe(found));
    CHECK(found.empty());
}

} // namespace

TEST_CASE("combination: flatarea3d with leads, after rough and rest, beside a fixture, trimmed",
          "[cam][combo3d][flatarea3d]")
{
    finishingCombination("flatarea3d", kFlat6, R"({"stepover":40,"leads":"arc","leadRadius":2})");
}

TEST_CASE("combination: parallel3d with leads, after rough and rest, beside a fixture, trimmed",
          "[cam][combo3d][parallel3d][slow]")
{
    finishingCombination("parallel3d", kBall6, R"({"stepover":1.5,"leads":"arc","leadRadius":2})");
}

TEST_CASE("combination: waterline3d with leads, after rough and rest, beside a fixture, trimmed",
          "[cam][combo3d][waterline3d][slow]")
{
    finishingCombination("waterline3d", kBall6, R"({"stepdown":1,"leads":"arc","leadRadius":2})");
}

TEST_CASE("combination: scallop3d with leads, after rough and rest, beside a fixture, trimmed",
          "[cam][combo3d][scallop3d][slow]")
{
    finishingCombination("scallop3d", kBall6, R"({"stepover":1.5,"leads":"arc","leadRadius":2})");
}

TEST_CASE("combination: pencil3d with leads, after rough and rest, beside a fixture, trimmed",
          "[cam][combo3d][pencil3d][slow]")
{
    finishingCombination("pencil3d", kBall5, R"({"passes":2,"stepover":0.8,"leads":"arc","leadRadius":2})");
}

TEST_CASE("combination: adaptive3d rest machining beside a fixture through the engine", "[cam][combo3d][rest][slow]")
{
    Doc d;
    d.add(addOp(1, "adaptive3d", kFlat10, kRough));
    d.add(addOp(2, "adaptive3d", kFlat6, kRest));
    Env e;
    const auto rest = e.generate(d, 2);
    printWarnings("adaptive3d rest", *rest);
    const Recorded seen = recorded(opId(2));
    REQUIRE(seen.geom.stockSlices.has_value());
    REQUIRE(seen.geom.fixtureShapes.size() == 1);
    const lib::Tool t = d.tool(2);
    const lib::MachineDef machine = ray::cam::test::machine();
    invariants::Claims k = invariants::claimsFor(seen.op, seen.geom);
    k.wcsInMachine = Vec3{100, 100, -400};
    k.stockToLeaveWall = 0.3;
    k.stockToLeaveFloor = 0.2;
    k.direction = invariants::Direction::Any;
    k.maxRampAngleDeg = 2 + 1e-6;
    k.helixMinDiameter = 6 * 0.30 - 1e-5;
    k.centreCutting = true; // the checker's stock is the box: descents through what the rough cleared
    const auto found = invariants::check(invariants::CheckInput{*rest, seen.geom, t, nullptr, &machine, k});
    INFO(invariants::describe(found));
    CHECK(found.empty());
}

namespace {

// ---------- As machined ----------
struct Stats {
    std::vector<double> d;
    void add(double v) { d.push_back(v); }
    double pct(double p)
    {
        if (d.empty())
            return 0;
        std::sort(d.begin(), d.end());
        const std::size_t i = std::min(d.size() - 1, static_cast<std::size_t>(p / 100.0 * (d.size() - 1) + 0.5));
        return d[i];
    }
    double max() { return d.empty() ? 0 : *std::max_element(d.begin(), d.end()); }
    double min() { return d.empty() ? 0 : *std::min_element(d.begin(), d.end()); }
    void print(const char* what)
    {
        std::printf("  %-34s %7zu vertices: min %+.4f, p50 %+.4f, p95 %+.4f, p99 %+.4f, max %+.4f mm\n", what, d.size(),
                    min(), pct(50), pct(95), pct(99), max());
    }
};

} // namespace

TEST_CASE("as machined: adaptive3d, waterline3d and pencil3d simulated, the stock left against the design",
          "[cam][combo3d][sim][deviation][slow]")
{
    constexpr double kStepdown = 0.4, kTol = 0.01;
    // The simulation's cell: 0.1 mm; RAY_COMBO_CELL_MM sets another, to see what the cell accounts for (measured by
    // hand: the deepest point below the part was -0.0625 mm at 0.1 and -0.0332 at 0.05, on the boss's wall just above
    // its fillet; the simulator's own gouge check, exact against the part, found none above its 0.05 mm at either).
    const double kCellMm =
        std::getenv("RAY_COMBO_CELL_MM") != nullptr ? std::atof(std::getenv("RAY_COMBO_CELL_MM")) : 0.1;
    Doc d;
    d.add(addOp(1, "adaptive3d", kFlat10, kRough));
    d.add(addOp(2, "waterline3d", kBall6, R"({"stepdown":0.4})"));
    d.add(addOp(3, "pencil3d", kBall5, "{}"));
    Env e;
    std::vector<std::shared_ptr<const Toolpath>> toolpaths;
    for (std::uint64_t op = 1; op <= 3; ++op) {
        toolpaths.push_back(e.generate(d, op));
        printWarnings(d.state->cam->operations.at(opId(op)).type.c_str(), *toolpaths.back());
    }

    // The setup simulated as the app simulates it (the simulation panel's program, its checks on).
    JobContext ctx;
    api::cam_sim::ProgramOptions options;
    auto program =
        api::cam_sim::buildSimProgram(d.state, d.build, SetupId{Uuid::fromString(id('a', 1))}, toolpaths, options, ctx);
    if (!program)
        FAIL("program: " << program.error().message);
    auto simulator = sim::makeSimulator(*e.jobs, nullptr);
    REQUIRE(simulator);
    sim::SimOptions run;
    run.resolution = sim::StockResolution{kCellMm};
    const auto s0 = std::chrono::steady_clock::now();
    if (auto st = simulator->run(program->program, run, ctx); !st)
        FAIL("simulation: " << st.error().message);
    const double simSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - s0).count();
    std::size_t errors = 0;
    for (const sim::SimEvent& ev : simulator->events()) {
        if (ev.severity == sim::Severity::Error) {
            ++errors;
            if (errors <= 10)
                std::printf("  simulation error: %s (%.4f mm at %.3f %.3f %.3f)\n", ev.message.c_str(), ev.amountMm,
                            ev.position.x, ev.position.y, ev.position.z);
        }
    }
    CHECK(errors == 0); // no gouge, no rapid into stock, nothing hits the jaw

    // The colour map's distances: the simulated stock's vertices against the design part.
    const kernel::TriSoup stock = simulator->finalStock();
    REQUIRE_FALSE(stock.positions.empty());
    auto field = sim::DeviationField::make(program->program.partSolid, 5.0);
    REQUIRE(field);
    auto map = (*field)->map(stock.positions, ctx);
    REQUIRE(map);
    const std::vector<float>& dev = map->perVertexMm;
    REQUIRE(dev.size() * 3 == stock.positions.size());

    // The stock's surface sampled (its mesh's vertices alone miss the walls: the simulator's mesh spans a vertical wall
    // with triangles from its top to its bottom): each triangle at points at most kSampleMm apart, each point by the
    // part's surface nearest it (the model frame; the setup's WCS may be another).
    constexpr double kSampleMm = 0.2;
    const Xform& m = program->program.modelFromWcs;
    Stats wall, corner, capTop, floorTop, bossTop;
    std::size_t samples = 0;
    const auto vertex = [&](std::uint32_t k) {
        return Vec3{stock.positions[3 * k], stock.positions[3 * k + 1], stock.positions[3 * k + 2]};
    };
    for (std::size_t t = 0; t + 2 < stock.indices.size(); t += 3) {
        const Vec3 a = vertex(stock.indices[t]), b = vertex(stock.indices[t + 1]), c = vertex(stock.indices[t + 2]);
        const double longest =
            std::max({std::hypot(b.x - a.x, b.y - a.y, b.z - a.z), std::hypot(c.x - b.x, c.y - b.y, c.z - b.z),
                      std::hypot(a.x - c.x, a.y - c.y, a.z - c.z)});
        const int n = std::max(1, static_cast<int>(std::ceil(longest / kSampleMm)));
        for (int i = 0; i <= n; ++i) {
            for (int j = 0; i + j <= n; ++j) {
                const double u = static_cast<double>(i) / n, v = static_cast<double>(j) / n, w = 1 - u - v;
                const Vec3 q{w * a.x + u * b.x + v * c.x, w * a.y + u * b.y + v * c.y, w * a.z + u * b.z + v * c.z};
                const Vec3 pm = api::cam_trim::apply(m, q);
                const double rb = std::hypot(pm.x - kBossX, pm.y - kBossY), rs = std::hypot(pm.x - kCapX, pm.y - kCapY);
                Stats* into = nullptr;
                if (rb > kBossR - 0.5 && rb < kBossR + 1.5 && pm.z > kFillet + 1 && pm.z < kBossTop - 0.5)
                    into = &wall; // the boss's vertical wall: waterline3d's
                else if (rb > kBossR - 0.5 && rb < kBossR + kFillet && pm.z > -0.5 && pm.z < kFillet)
                    into = &corner; // the fillet at the boss's base: below and inside its centre (r 8, Z 2)
                else if (rs < 4.5 && pm.z > 1)
                    into = &capTop; // the cap's top, under 27 degrees: shallow, below waterline3d's 30
                else if (rb < kBossR - 1 && pm.z > kBossTop - 0.5)
                    into = &bossTop; // the boss's flat top
                else if (std::abs(pm.z) < 0.6 && rb > 10 && rs > 11 && pm.x > 3 && pm.x < 57 && pm.y > 3 && pm.y < 37)
                    into = &floorTop; // the block's flat top, away from everything
                if (into != nullptr) {
                    into->add((*field)->at(q));
                    ++samples;
                }
            }
        }
    }
    // The whole stock at its vertices, and where its extremes are.
    Stats all;
    std::size_t deepest = 0, most = 0;
    for (std::size_t i = 0; i < dev.size(); ++i) {
        all.add(dev[i]);
        deepest = dev[i] < dev[deepest] ? i : deepest;
        most = dev[i] > dev[most] ? i : most;
    }
    const Vec3 deepAt = api::cam_trim::apply(m, vertex(static_cast<std::uint32_t>(deepest)));
    const Vec3 mostAt = api::cam_trim::apply(m, vertex(static_cast<std::uint32_t>(most)));
    std::printf(
        "  deepest below the part %.4f mm at model (%.3f, %.3f, %.3f); most left %.4f mm at (%.3f, %.3f, %.3f); "
        "%zu surface samples\n",
        dev[deepest], deepAt.x, deepAt.y, deepAt.z, dev[most], mostAt.x, mostAt.y, mostAt.z, samples);
    const double R = 3.0, r5 = 2.5;
    const double scallop = R - std::sqrt(R * R - kStepdown * kStepdown / 4);
    const double chords = 2 * api::cam_sim::kSimSolidChordMm;
    const double wallBound = scallop + kTol + kCellMm + chords;
    const double cornerBound = (r5 - kFillet) * (std::sqrt(2.0) - 1) + kTol + kCellMm + chords;
    const double gougeBound = -(kTol + kCellMm + chords);
    std::printf("as machined (cell %.2f mm, simulation %.1f s, %zu stock vertices, regions sampled every %.1f mm; "
                "deepest gouge %.4f, most left %.4f; "
                "wall bound %.4f, corner bound %.4f):\n",
                kCellMm, simSeconds, dev.size(), kSampleMm, map->maxGouge, map->maxLeftover, wallBound, cornerBound);
    wall.print("steep wall (boss, waterline3d)");
    corner.print("corner (fillet r 2, pencil3d ball 5)");
    capTop.print("shallow: cap top (rough only)");
    bossTop.print("shallow: boss top (rough only)");
    floorTop.print("shallow: block top (rough only)");
    all.print("everything (its vertices)");
    CHECK(wall.d.size() > 100);
    CHECK(corner.d.size() > 100);
    CHECK(all.min() >= gougeBound);
    CHECK(wall.min() >= gougeBound);
    CHECK(corner.min() >= gougeBound);
    CHECK(wall.max() <= wallBound);
    CHECK(corner.max() <= cornerBound);
}
