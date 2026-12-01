// Rest machining within a setup for adaptive3d (gap A2 and B3) through the CAM engine with the app's simulator
// (ray_api/cam_sim.h makeSetupSimulator): a closed pocket roughed by adaptive3d with a 16 mm end mill, then adaptive3d
// with a 6 mm one and "restMachining": "previous". The rest is given the slices of what the rough leaves (the engine's
// simulation at kCarriedStockCellMm), and:
//   - it cuts far less than the same operation without rest;
//   - it cuts nothing in air beyond the rest rule's reach (rest.h: the regions are the zone within 2 r + kThinNm +
//     kKeepMarginNm of material worth cutting): every cutting move's tool centre is within that of the material the
//     slices hold at its height;
//   - the independent invariant checker finds no gouge (the part with its stock to leave) and no other fault.
// And the same 6 mm adaptive3d, rest off, in a second setup whose stock is carried from the first (FromSetupStock,
// T-075): it cuts only where the carried material is (to the engine's and the slices' tolerances), never rapids into
// it, and the checker finds nothing.
// The generator's input is recorded by a stand-in type that runs adaptive3d (so the test checks against the geometry
// and slices the engine gave it).
#include "engine_test_util.h"
#include "pocket2d_test_util.h"
#include "test_dispatcher.h"

#include "cam/ops/adaptive3d/op.h"
#include "cam/ops/rest.h"

#include <ray/cam.h>
#include <ray/document.h>
#include <ray_api/cam_sim.h>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

using namespace ray;
using namespace ray::cam;
using namespace ray::cam::test;

namespace {

// What adaptive3d was given, per operation.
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

// adaptive3d under another name, recording its input.
class Recording3d final : public IOperationType {
public:
    std::string_view typeName() const override { return "test.adaptive3d"; }
    std::string_view paramsSchemaJson() const override { return inner_->paramsSchemaJson(); }
    Status validate(const GenerateInput& in) const override { return inner_->validate(in); }
    Result<std::vector<std::string>> check(const GenerateInput& in) const override { return inner_->check(in); }
    Result<Toolpath> generate(const GenerateInput& in, JobContext& ctx) const override
    {
        {
            Recorder& r = Recorder::instance();
            std::lock_guard<std::mutex> lock(r.mutex);
            r.seen[in.op.id] = Recorded{in.op, in.geom};
        }
        return inner_->generate(in, ctx);
    }

private:
    std::unique_ptr<IOperationType> inner_ = ops::makeAdaptive3dOperationType();
};

std::string tool3d(std::uint64_t n, double diameter)
{
    return R"({"schema":1,"id":")" + id('d', n) + R"(","name":"Tool )" + std::to_string(n) +
           R"(","type":"flatEndMill","flutes":3,"diameter":)" + std::to_string(diameter) + R"(,"shankDiameter":)" +
           std::to_string(diameter) +
           R"(,"fluteLength":30,"shoulderLength":30,"overallLength":80,"defaultToolNumber":)" + std::to_string(n) + "}";
}

doc::Command add3d(std::uint64_t n, std::uint64_t tool, const std::string& type, const std::string& rest)
{
    return command("cam.operation.add",
                   R"({"id":")" + id('c', n) + R"(","setup":")" + id('a', 1) + R"(","type":")" + type +
                       R"(","name":"Rough )" + std::to_string(n) + R"(","tool":{"tool":")" + id('d', tool) +
                       R"("},"cutting":{"rpm":8000,"feedCut":1200,"feedPlunge":300},"heights":)" + kHeights +
                       R"(,"params":{"stepdown":4,"stepover":25,"stockToLeaveRadial":0.3,"stockToLeaveAxial":0.2,)" +
                       R"("restMachining":")" + rest + R"("}})");
}

// pocketBlock's 60 x 40 x 15 block with a closed pocket x 10..50, y 8..32 (corners r 2) down to Z 7.
const kernel::Shape& part()
{
    static const kernel::Shape s = pocketBlock(10, 8, 50, 32, 2, 7);
    return s;
}

struct Job {
    doc::DocStatePtr state = std::make_shared<const doc::DocState>();
    doc::BuildResultPtr build;

    Job()
    {
        state = exec(state, command("body.set", R"({"id":")" + id('b', 1) + R"(","name":"Body 1","role":"part"})"));
        auto b = std::make_shared<doc::BuildResult>();
        b->bodies[body('b', 1)] =
            doc::BuiltBody{part(), naming::nameImported(FeatureId{Uuid::fromString(id('f', 1))}, part())};
        build = b;
        state = exec(state, command("cam.library.embed",
                                    library(tool3d(1, 16) + "," + tool3d(2, 6), holderJson(1), machineJson(1))));
        state = exec(state, setupAdd(1, "\"" + id('b', 1) + "\"", R"(,"stock":{"type":"box","zPos":2,"zNeg":0})"));
        state = exec(state, add3d(1, 1, "adaptive3d", "off"));           // the rough, 16 mm
        state = exec(state, add3d(2, 2, "test.adaptive3d", "previous")); // the rest, 6 mm
        state = exec(state, add3d(3, 2, "test.adaptive3d", "off"));      // the same without rest
    }
};

struct Env {
    ray::test::TestDispatcher ui;
    std::unique_ptr<IJobSystem> jobs;
    std::unique_ptr<ICamEngine> engine;

    Env() : jobs(makeJobSystem(ui, 4))
    {
        REQUIRE(jobs);
        auto types = std::make_shared<OperationRegistry>();
        registerBuiltinOperationTypes(*types);
        types->add(std::make_unique<Recording3d>());
        CamEngineOptions options;
        options.simulateSetup = api::cam_sim::makeSetupSimulator(*jobs);
        engine = makeCamEngine(*jobs, types, &doc::camSnapshot, std::move(options));
        REQUIRE(engine);
    }
    ~Env()
    {
        engine.reset();
        jobs.reset();
    }
    template <class J> // Job or CarriedJob
    std::shared_ptr<const Toolpath> generate(const J& j, std::uint64_t op)
    {
        auto job = engine->generate(j.state, j.build, opId(op));
        auto slot = std::make_shared<std::optional<Result<std::shared_ptr<const Toolpath>>>>();
        job.then([slot](Result<std::shared_ptr<const Toolpath>> r) { *slot = std::move(r); });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(300);
        while (!slot->has_value() && std::chrono::steady_clock::now() < deadline) {
            ui.runPending();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        REQUIRE(slot->has_value());
        if (!**slot) {
            FAIL("operation " << op << " failed: " << (**slot).error().message);
        }
        return ***slot;
    }
};

Recorded recorded(std::uint64_t op)
{
    Recorder& r = Recorder::instance();
    std::lock_guard<std::mutex> lock(r.mutex);
    const auto it = r.seen.find(opId(op));
    REQUIRE(it != r.seen.end());
    return it->second;
}

// The distance from (x, y) to the material of a slice (its loops even-odd; 0 inside), mm. The slices' loops are
// straight lines (stock.h SLICES).
double distanceToSlice(const std::vector<kernel::ProfileLoop>& loops, double x, double y)
{
    bool inside = false;
    double best = std::numeric_limits<double>::infinity();
    for (const kernel::ProfileLoop& loop : loops) {
        for (const kernel::ProfileCurve& c : loop.curves) {
            REQUIRE(c.kind == kernel::ProfileCurve::Kind::Line);
            const Vec2 a = c.pts.front(), b = c.pts.back();
            if ((a.y <= y && y < b.y) || (b.y <= y && y < a.y)) {
                if (x < a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y)) {
                    inside = !inside;
                }
            }
            const double dx = b.x - a.x, dy = b.y - a.y;
            const double l2 = dx * dx + dy * dy;
            const double t = l2 > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / l2, 0.0, 1.0) : 0.0;
            best = std::min(best, std::hypot(a.x + t * dx - x, a.y + t * dy - y));
        }
    }
    return inside ? 0 : best;
}

// The material at tip height z (adaptive2d op.h STOCK SLICES): the slice at the highest listed Z at or below z; null
// when none is (the whole stock).
const std::vector<kernel::ProfileLoop>* sliceAt(const ResolvedGeometry& g, double z)
{
    const std::vector<kernel::ProfileLoop>* out = nullptr;
    double at = -std::numeric_limits<double>::infinity();
    for (const auto& [level, loops] : *g.stockSlices) {
        if (level <= z + 1e-9 && level > at) {
            at = level;
            out = &loops;
        }
    }
    return out;
}

double cutLength(const Toolpath& p)
{
    double len = 0;
    Nm x = p.startX, y = p.startY;
    for (const Move& m : p.moves) {
        if (m.role == MoveRole::Cut && m.kind == MoveKind::Linear) {
            len += std::hypot(static_cast<double>(m.x - x), static_cast<double>(m.y - y)) / kNmPerMm;
        } else if (m.role == MoveRole::Cut) {
            const double r = std::hypot(static_cast<double>(x - m.i), static_cast<double>(y - m.j));
            const double a0 = std::atan2(static_cast<double>(y - m.j), static_cast<double>(x - m.i));
            const double a1 = std::atan2(static_cast<double>(m.y - m.j), static_cast<double>(m.x - m.i));
            double sweep = m.kind == MoveKind::ArcCCW ? a1 - a0 : a0 - a1;
            while (sweep <= 0) {
                sweep += 2 * kPi;
            }
            len += r * sweep / kNmPerMm;
        }
        x = m.x;
        y = m.y;
    }
    return len;
}

} // namespace

TEST_CASE("adaptive3d rest after a larger adaptive3d through the engine: only what is left, no air, no gouge",
          "[cam][rest][engine][adaptive3d]")
{
    Job j;
    Env e;
    const auto rest = e.generate(j, 2);
    const auto full = e.generate(j, 3);
    const Recorded seen = recorded(2);
    REQUIRE(seen.geom.stockSlices.has_value());
    REQUIRE_FALSE(seen.geom.stockSlices->empty());
    const double restLen = cutLength(*rest), fullLen = cutLength(*full);
    std::printf("adaptive3d rest: %zu moves, cutting moves %.1f mm (without rest %.1f mm), %zu slices, %zu warnings\n",
                rest->moves.size(), restLen, fullLen, seen.geom.stockSlices->size(), rest->warnings.size());
    for (const std::string& w : rest->warnings) {
        std::printf("  warning: %s\n", w.c_str());
    }
    CHECK(restLen > 0);
    CHECK(restLen < 0.5 * fullLen);

    // No air beyond the rest rule's reach: each cutting move's tool centre, every 0.25 mm, within 2 r + kThinNm +
    // kKeepMarginNm (and the fit tolerance) of the material the slices hold at its height.
    const double r = 3.0;
    const double reach = 2 * r + (ops::rest::kThinNm + ops::rest::kKeepMarginNm) / kNmPerMm + 0.02;
    double worst = 0;
    Vec3 worstAt{};
    Nm x = rest->startX, y = rest->startY, z = rest->startZ;
    for (const Move& m : rest->moves) {
        if (m.role == MoveRole::Cut && m.kind == MoveKind::Linear) {
            const double len = std::hypot(static_cast<double>(m.x - x), static_cast<double>(m.y - y)) / kNmPerMm;
            const int n = std::max(1, static_cast<int>(std::ceil(len / 0.25)));
            for (int k = 0; k <= n; ++k) {
                const double px = (static_cast<double>(x) + static_cast<double>(m.x - x) * k / n) / kNmPerMm;
                const double py = (static_cast<double>(y) + static_cast<double>(m.y - y) * k / n) / kNmPerMm;
                const double pz = (static_cast<double>(z) + static_cast<double>(m.z - z) * k / n) / kNmPerMm;
                const auto* loops = sliceAt(seen.geom, pz);
                const double d = loops != nullptr ? distanceToSlice(*loops, px, py) : 0;
                if (d > worst) {
                    worst = d;
                    worstAt = Vec3{px, py, pz};
                }
            }
        }
        x = m.x;
        y = m.y;
        z = m.z;
    }
    INFO("farthest cutting point from the material left: " << worst << " mm at (" << worstAt.x << ", " << worstAt.y
                                                           << ", " << worstAt.z << "); the rule allows " << reach);
    CHECK(worst <= reach);

    // Air (measured, gap A2 "previous"): what the 16 mm tool truly leaves for the 6 mm one is in the pocket's four
    // corners (its corner radius 8.3 against the pocket's 2, both with the 0.3 mm stock). Cutting moves whose tool
    // centre is more than 9 mm (Chebyshev) from every corner run along the walls, in the simulation's fattening of
    // them (a cell of 0.25 mm and its growth by one cell, stock.h SLICES), not in material.
    const Xform& f = seen.geom.wcsFromModel;
    const auto wcs = [&](double mx, double my) {
        return Vec2{f.m[0] * mx + f.m[1] * my + f.m[2] * 15 + f.m[3], f.m[4] * mx + f.m[5] * my + f.m[6] * 15 + f.m[7]};
    };
    const std::array<Vec2, 4> corners = {wcs(10, 8), wcs(50, 8), wcs(10, 32), wcs(50, 32)};
    double nearCorners = 0, alongWalls = 0;
    x = rest->startX;
    y = rest->startY;
    for (const Move& m : rest->moves) {
        if (m.role == MoveRole::Cut && m.kind == MoveKind::Linear) {
            const double len = std::hypot(static_cast<double>(m.x - x), static_cast<double>(m.y - y)) / kNmPerMm;
            const double mx = (static_cast<double>(x + m.x) / 2) / kNmPerMm,
                         my = (static_cast<double>(y + m.y) / 2) / kNmPerMm;
            double d = 1e9;
            for (const Vec2& c : corners) {
                d = std::min(d, std::max(std::abs(mx - c.x), std::abs(my - c.y)));
            }
            (d <= 9 ? nearCorners : alongWalls) += len;
        }
        x = m.x;
        y = m.y;
    }
    std::printf("adaptive3d rest: straight cutting moves %.1f mm near the corners, %.1f mm away from them (along the "
                "walls, in air)\n",
                nearCorners, alongWalls);

    // The independent checker: no gouge into the part with its stock to leave, nothing else wrong.
    lib::Tool tool = endMill(6, 30);
    tool.shoulderLength = 30;
    tool.overallLength = 80;
    const lib::MachineDef machine = ray::cam::test::machine();
    invariants::Claims k = invariants::claimsFor(seen.op, seen.geom);
    k.wcsInMachine = Vec3{100, 100, -400};
    k.stockToLeaveWall = 0.3;
    k.stockToLeaveFloor = 0.2;
    k.direction = invariants::Direction::Any;
    k.maxRampAngleDeg = 2 + 1e-6;
    k.helixMinDiameter = 6 * 0.30 - 1e-5;
    k.centreCutting = true; // the checker's stock is the box: descents through what the 16 mm tool cleared
    const auto found = invariants::check(invariants::CheckInput{*rest, seen.geom, tool, nullptr, &machine, k});
    INFO(invariants::describe(found));
    CHECK(found.empty());
}

namespace {

// T-075 with adaptive3d: setup 1 roughs pocketBlock's block with adaptive3d and a 16 mm end mill; setup 2 starts from
// the stock setup 1 leaves (FromSetupStock, the same orientation) and runs adaptive3d with a 6 mm one, rest off: its
// slices are the carried stock's (cam.h resolveSetupGeometry). Setup 3 runs the same 6 mm operation on the fresh stock
// box, for comparison.
doc::Command add3dIn(std::uint64_t n, std::uint64_t setup, std::uint64_t tool)
{
    return command("cam.operation.add",
                   R"({"id":")" + id('c', n) + R"(","setup":")" + id('a', setup) + R"(","type":")" +
                       (n == 11 ? "adaptive3d" : "test.adaptive3d") + R"(","name":"Rough )" + std::to_string(n) +
                       R"(","tool":{"tool":")" + id('d', tool) +
                       R"("},"cutting":{"rpm":8000,"feedCut":1200,"feedPlunge":300},"heights":)" + kHeights +
                       R"(,"params":{"stepdown":4,"stepover":25,"stockToLeaveRadial":0.3,"stockToLeaveAxial":0.2}})");
}

struct CarriedJob {
    doc::DocStatePtr state = std::make_shared<const doc::DocState>();
    doc::BuildResultPtr build;

    CarriedJob()
    {
        state = exec(state, command("body.set", R"({"id":")" + id('b', 1) + R"(","name":"Body 1","role":"part"})"));
        auto b = std::make_shared<doc::BuildResult>();
        b->bodies[body('b', 1)] =
            doc::BuiltBody{part(), naming::nameImported(FeatureId{Uuid::fromString(id('f', 1))}, part())};
        build = b;
        state = exec(state, command("cam.library.embed",
                                    library(tool3d(1, 16) + "," + tool3d(2, 6), holderJson(1), machineJson(1))));
        const std::string partRef = "\"" + id('b', 1) + "\"";
        state = exec(state, setupAdd(1, partRef, R"(,"stock":{"type":"box","zPos":2,"zNeg":0})"));
        state = exec(state, add3dIn(11, 1, 1)); // setup 1: the rough, 16 mm
        state = exec(state, setupAdd(2, partRef, R"(,"stock":{"type":"fromSetup","setup":")" + id('a', 1) + R"("})"));
        state = exec(state, add3dIn(12, 2, 2)); // setup 2: 6 mm on what setup 1 left
        state = exec(state, setupAdd(3, partRef, R"(,"stock":{"type":"box","zPos":2,"zNeg":0})"));
        state = exec(state, add3dIn(13, 3, 2)); // setup 3: 6 mm on the whole stock
    }
};

// The tool centre's positions along a move, every `step` mm or closer (lines and XY arcs; Z linear), with the XY
// length each stands for.
template <class F>
void alongMove(Nm x, Nm y, Nm z, const Move& m, double step, F&& f)
{
    const double x0 = static_cast<double>(x) / kNmPerMm, y0 = static_cast<double>(y) / kNmPerMm,
                 z0 = static_cast<double>(z) / kNmPerMm;
    const double x1 = static_cast<double>(m.x) / kNmPerMm, y1 = static_cast<double>(m.y) / kNmPerMm,
                 z1 = static_cast<double>(m.z) / kNmPerMm;
    if (m.kind == MoveKind::ArcCW || m.kind == MoveKind::ArcCCW) {
        const double cx = static_cast<double>(m.i) / kNmPerMm, cy = static_cast<double>(m.j) / kNmPerMm;
        const double r = std::hypot(x0 - cx, y0 - cy);
        const double a0 = std::atan2(y0 - cy, x0 - cx);
        const double a1 = std::atan2(y1 - cy, x1 - cx);
        double sweep = m.kind == MoveKind::ArcCCW ? a1 - a0 : a0 - a1;
        while (sweep <= 1e-12) {
            sweep += 2 * kPi;
        }
        const int n = std::max(1, static_cast<int>(std::ceil(r * sweep / step)));
        for (int k = 0; k <= n; ++k) {
            const double a = a0 + (m.kind == MoveKind::ArcCCW ? 1 : -1) * sweep * k / n;
            f(cx + r * std::cos(a), cy + r * std::sin(a), z0 + (z1 - z0) * k / n, k == 0 ? 0 : r * sweep / n);
        }
        return;
    }
    const double len = std::hypot(x1 - x0, y1 - y0);
    const int n = std::max(1, static_cast<int>(std::ceil(std::max(len, std::abs(z1 - z0)) / step)));
    for (int k = 0; k <= n; ++k) {
        f(x0 + (x1 - x0) * k / n, y0 + (y1 - y0) * k / n, z0 + (z1 - z0) * k / n, k == 0 ? 0 : len / n);
    }
}

} // namespace

TEST_CASE("adaptive3d on stock carried from an earlier setup through the engine: only what is left, no air, no gouge",
          "[cam][carried][engine][adaptive3d]")
{
    CarriedJob j;
    Env e;
    const auto carried = e.generate(j, 12);
    const auto fresh = e.generate(j, 13);
    const Recorded seen = recorded(12);
    REQUIRE(seen.geom.stockSlices.has_value());
    REQUIRE_FALSE(seen.geom.stockSlices->empty());
    const double carriedLen = cutLength(*carried), freshLen = cutLength(*fresh);
    std::printf("adaptive3d on carried stock: %zu moves, cutting moves %.1f mm (on the fresh box %.1f mm), %zu slices, "
                "%zu warnings\n",
                carried->moves.size(), carriedLen, freshLen, seen.geom.stockSlices->size(), carried->warnings.size());
    for (const std::string& w : carried->warnings) {
        std::printf("  warning: %s\n", w.c_str());
    }
    CHECK(carriedLen > 0);
    CHECK(carriedLen < 0.5 * freshLen);
    // Cutting only where carried material is. The slices err toward more material by up to a cell and a half (cam.h
    // kCarriedStockCellMm), so a cut in air reads nearer to it than it is, never farther. Every cutting move's tool
    // centre, every 0.25 mm: within the tool's radius of the material the slices hold above its tip, plus the engine's
    // tolerance and the arc fitting's (0.1 mm and 0.02 mm); the engine's passes curve into the material from outside it
    // (its stock is that material united with the part grown by the stock to leave), so a few short stretches reach a
    // little farther: at most a cell beyond that, and at most 5 mm of cutting in all beyond it (seen: 1.0 mm in 884 mm,
    // at most 0.23 mm beyond). The same 6 mm operation on the fresh stock box cuts 3,896 mm.
    // Rapids: never with material above the tip within the tool's radius, less the slices' cell and a half. (Links at
    // feed are not judged against the slices: the engine's links within a level run through what this operation has
    // just cleared, which the slices, the stock before it, still hold.)
    const double r = 3.0, cell = kCarriedStockCellMm;
    const double reach = r + 0.1 + 0.02;
    double worst = 0, air = 0, clearWorst = std::numeric_limits<double>::infinity();
    Vec3 worstAt{}, clearAt{};
    Nm x = carried->startX, y = carried->startY, z = carried->startZ;
    for (const Move& m : carried->moves) {
        const bool cutting = m.role == MoveRole::Cut &&
                             (m.kind == MoveKind::Linear || m.kind == MoveKind::ArcCW || m.kind == MoveKind::ArcCCW);
        if (cutting || m.kind == MoveKind::Rapid) {
            alongMove(x, y, z, m, 0.25, [&](double px, double py, double pz, double ds) {
                const auto* loops = sliceAt(seen.geom, pz);
                const double d = loops != nullptr ? distanceToSlice(*loops, px, py) : 0;
                if (!cutting) {
                    if (d < clearWorst) {
                        clearWorst = d;
                        clearAt = Vec3{px, py, pz};
                    }
                    return;
                }
                if (d > worst) {
                    worst = d;
                    worstAt = Vec3{px, py, pz};
                }
                if (d > reach) {
                    air += ds;
                }
            });
        }
        x = m.x;
        y = m.y;
        z = m.z;
    }
    std::printf("adaptive3d on carried stock: cutting up to %.3f mm from the material (at %.2f %.2f %.2f), %.1f mm of "
                "cutting farther than %.2f; rapids at least %.3f mm from material above the tip\n",
                worst, worstAt.x, worstAt.y, worstAt.z, air, reach, clearWorst);
    INFO("farthest cutting point from the carried material: " << worst << " mm at (" << worstAt.x << ", " << worstAt.y
                                                              << ", " << worstAt.z << ")");
    CHECK(worst <= reach + cell);
    CHECK(air <= 5);
    INFO("nearest rapid to the carried material above its tip: " << clearWorst << " mm at (" << clearAt.x << ", "
                                                                 << clearAt.y << ", " << clearAt.z << ")");
    CHECK(clearWorst >= r - 1.5 * cell);

    // The independent checker: no gouge into the part with its stock to leave, nothing else wrong.
    lib::Tool tool = endMill(6, 30);
    tool.shoulderLength = 30;
    tool.overallLength = 80;
    const lib::MachineDef machine = ray::cam::test::machine();
    invariants::Claims k = invariants::claimsFor(seen.op, seen.geom);
    k.wcsInMachine = Vec3{100, 100, -400};
    k.stockToLeaveWall = 0.3;
    k.stockToLeaveFloor = 0.2;
    k.direction = invariants::Direction::Any;
    k.maxRampAngleDeg = 2 + 1e-6;
    k.helixMinDiameter = 6 * 0.30 - 1e-5;
    k.centreCutting = true; // the checker's stock is the box: descents through what setup 1 cleared
    const auto found = invariants::check(invariants::CheckInput{*carried, seen.geom, tool, nullptr, &machine, k});
    INFO(invariants::describe(found));
    CHECK(found.empty());
}
