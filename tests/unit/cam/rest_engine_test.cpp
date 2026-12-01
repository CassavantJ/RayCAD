// Rest machining within a setup through the CAM engine (gap A2; src/cam/stock.h REST STOCK), with a stand-in simulator
// that records what it was asked: an operation asking for "restMachining": "previous" is given the slices of what the
// operations before it in its setup leave, made from their toolpaths (generated on the way and filed); an edit, a
// suppression or a reorder of an earlier operation makes it stale and simulates again, its own edits do not; an
// operation without the option is untouched by edits of the others; first in its setup it gets the setup's stock;
// an engine that cannot simulate refuses it.
#include "engine_test_util.h"
#include "test_dispatcher.h"

#include <ray/cam.h>
#include <ray/document.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

using Catch::Matchers::ContainsSubstring;
using namespace ray;
using namespace ray::cam;
using namespace ray::cam::test;

namespace {

struct Seen {
    std::optional<std::vector<std::pair<double, std::vector<kernel::ProfileLoop>>>> slices;
};
struct Probe {
    std::mutex mutex;
    std::map<OperationId, Seen> seen;
    static Probe& instance()
    {
        static Probe p;
        return p;
    }
};

// An operation type with the rest parameter that records the slices it was given.
class RestProbe final : public IOperationType {
public:
    std::string_view typeName() const override { return "test.restprobe"; }
    std::string_view paramsSchemaJson() const override
    {
        return R"({"type":"object","properties":{"restMachining":{"enum":["off","previous"],"default":"off"}}})";
    }
    Status validate(const GenerateInput&) const override { return {}; }
    Result<Toolpath> generate(const GenerateInput& in, JobContext&) const override
    {
        {
            Probe& p = Probe::instance();
            std::lock_guard<std::mutex> lock(p.mutex);
            p.seen[in.op.id] = Seen{in.geom.stockSlices};
        }
        Toolpath tp{};
        Move a{};
        a.kind = MoveKind::Rapid;
        a.role = MoveRole::Approach;
        a.z = toNm(in.geom.stockBounds.max.z + 5);
        Move b{};
        b.kind = MoveKind::Linear;
        b.role = MoveRole::Cut;
        b.feedMicronPerMin = 1000;
        b.z = toNm(in.geom.stockBounds.max.z - 1);
        tp.moves = {a, b};
        return tp;
    }
};

// The stand-in simulator: the setup's stock box with its top 2 mm lower; records the operations it was given.
struct FakeSimulator {
    std::atomic<int> calls{0};
    std::mutex mutex;
    std::vector<OperationId> lastOps;

    Result<kernel::TriSoup> run(const SimulateSetupRequest& r, JobContext&)
    {
        ++calls;
        {
            std::lock_guard<std::mutex> lock(mutex);
            lastOps.clear();
            for (const auto& t : r.toolpaths) {
                lastOps.push_back(t->operation);
            }
        }
        CHECK(r.cellMm == kCarriedStockCellMm);
        const Box3& b = r.resolved.stockBounds;
        kernel::TriSoup s;
        const Vec3 lo = b.min, hi{b.max.x, b.max.y, b.max.z - 2};
        for (int k = 0; k < 8; ++k) {
            s.positions.push_back((k & 1) ? hi.x : lo.x);
            s.positions.push_back((k & 2) ? hi.y : lo.y);
            s.positions.push_back((k & 4) ? hi.z : lo.z);
        }
        s.indices = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4,
                     2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
        return s;
    }
    std::vector<OperationId> ops()
    {
        std::lock_guard<std::mutex> lock(mutex);
        return lastOps;
    }
};

doc::Command probeAdd(std::uint64_t n, const std::string& rest)
{
    return command("cam.operation.add", R"({"id":")" + id('c', n) + R"(","setup":")" + id('a', 1) +
                                            R"(","type":"test.restprobe","name":"Rest )" + std::to_string(n) +
                                            R"(","tool":{"tool":")" + id('d', 1) + R"("},"cutting":{"rpm":)" +
                                            std::to_string(8000 + n) +
                                            R"(,"feedCut":1200,"feedPlunge":300},"heights":)" + kHeights +
                                            R"(,"params":{"restMachining":")" + rest + R"("}})");
}

// The 40 x 20 x 10 block b1; setup 1 on it (box stock 2 above, 1 below) with c1, c2 (test.op), c3 (rest from the
// operations before it) and c4 (the probe without rest).
struct Job {
    doc::DocStatePtr state = std::make_shared<const doc::DocState>();
    doc::BuildResultPtr build;

    Job()
    {
        state = exec(state, command("body.set", R"({"id":")" + id('b', 1) + R"(","name":"Body 1","role":"part"})"));
        auto b = std::make_shared<doc::BuildResult>();
        auto shape = kernel::makeBox(Vec3{0, 0, 0}, Vec3{40, 20, 10});
        REQUIRE(shape);
        b->bodies[body('b', 1)] =
            doc::BuiltBody{*shape, naming::nameImported(FeatureId{Uuid::fromString(id('f', 1))}, *shape)};
        build = b;
        state = exec(state, command("cam.library.embed", library(toolJson(1), holderJson(1), machineJson(1))));
        state = exec(state, setupAdd(1, "\"" + id('b', 1) + "\"", R"(,"stock":{"type":"box","zPos":2,"zNeg":1})"));
        state = exec(state, opAdd(1, 1, 1));
        state = exec(state, opAdd(2, 1, 1, "[]", R"({"mode":"plain","depth":1})"));
        state = exec(state, probeAdd(3, "previous"));
        state = exec(state, probeAdd(4, "off"));
    }
    void run(const doc::Command& c) { state = exec(state, c); }
};

std::shared_ptr<const OperationRegistry> registry()
{
    auto r = std::make_shared<OperationRegistry>();
    r->add(std::make_unique<TestOperation>());
    r->add(std::make_unique<RestProbe>());
    return r;
}

struct Env {
    ray::test::TestDispatcher ui;
    std::unique_ptr<IJobSystem> jobs;
    FakeSimulator fake;
    std::unique_ptr<ICamEngine> engine;

    explicit Env(bool simulate = true) : jobs(makeJobSystem(ui, 4))
    {
        REQUIRE(jobs);
        CamEngineOptions options;
        if (simulate) {
            options.simulateSetup = [this](const SimulateSetupRequest& r, JobContext& ctx) {
                return fake.run(r, ctx);
            };
        }
        engine = makeCamEngine(*jobs, registry(), &doc::camSnapshot, std::move(options));
        REQUIRE(engine);
        Gate::instance().reset();
    }
    ~Env()
    {
        engine.reset();
        jobs.reset();
    }

    OpStatus statusOf(const Job& j, std::uint64_t op)
    {
        const auto all = engine->status(j.state, j.build);
        const auto it = all.find(opId(op));
        REQUIRE(it != all.end());
        INFO(it->second.message);
        return it->second.status;
    }
    Result<std::shared_ptr<const Toolpath>> generate(const Job& j, std::uint64_t op)
    {
        auto job = engine->generate(j.state, j.build, opId(op));
        auto slot = std::make_shared<std::optional<Result<std::shared_ptr<const Toolpath>>>>();
        job.then([slot](Result<std::shared_ptr<const Toolpath>> r) { *slot = std::move(r); });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (!slot->has_value() && std::chrono::steady_clock::now() < deadline) {
            ui.runPending();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        REQUIRE(slot->has_value());
        return **slot;
    }
    void generated(const Job& j, std::uint64_t op)
    {
        auto r = generate(j, op);
        if (!r) {
            FAIL("generation of op " << op << " failed: " << r.error().message);
        }
    }
};

Seen seenBy(std::uint64_t op)
{
    Probe& p = Probe::instance();
    std::lock_guard<std::mutex> lock(p.mutex);
    const auto it = p.seen.find(opId(op));
    REQUIRE(it != p.seen.end());
    return it->second;
}

} // namespace

TEST_CASE("rest from earlier operations: the slices of what they leave, and staleness when they change",
          "[cam][rest][engine]")
{
    Job j;
    Env e;
    CHECK(e.statusOf(j, 3) == OpStatus::Stale);
    e.generated(j, 3);
    CHECK(e.fake.calls == 1);
    CHECK(e.fake.ops() == std::vector<OperationId>{opId(1), opId(2)}); // the operations before it, in order
    REQUIRE(seenBy(3).slices.has_value());
    CHECK_FALSE(seenBy(3).slices->empty());
    // The earlier toolpaths were made on the way and filed.
    CHECK(e.statusOf(j, 1) == OpStatus::UpToDate);
    CHECK(e.statusOf(j, 2) == OpStatus::UpToDate);
    CHECK(e.statusOf(j, 3) == OpStatus::UpToDate);

    // The operation without rest: no simulation, no slices (a box stock), and not stale when the others change.
    e.generated(j, 4);
    CHECK(e.fake.calls == 1);
    CHECK_FALSE(seenBy(4).slices.has_value());

    const doc::DocStatePtr start = j.state;
    int calls = 1;
    const auto stale = [&](const doc::Command& c, const char* what) {
        INFO(what);
        j.state = start;
        j.run(c);
        CHECK(e.statusOf(j, 3) == OpStatus::Stale);
        CHECK(e.statusOf(j, 4) == OpStatus::UpToDate);
        e.generated(j, 3); // simulated again: the rest key changed
        CHECK(e.fake.calls == ++calls);
        CHECK(e.statusOf(j, 1) != OpStatus::Stale); // the earlier ones were made first
    };
    stale(command("cam.operation.edit", R"({"id":")" + id('c', 1) + R"(","cutting":{"feedCut":900}})"),
          "an earlier operation's cutting data");
    stale(command("cam.operation.edit", R"({"id":")" + id('c', 2) + R"(","params":{"mode":"plain","depth":2}})"),
          "an earlier operation's parameters");
    stale(command("cam.operation.reorder", R"({"id":")" + id('c', 2) + R"(","index":0})"), "the earlier order");
    stale(command("cam.operation.suppress", R"({"id":")" + id('c', 2) + R"(","suppressed":true})"),
          "a suppression before it");
    CHECK(e.fake.ops() == std::vector<OperationId>{opId(1)});

    // Its own edits, and edits of what comes after it, do not simulate again.
    j.state = start;
    j.run(command("cam.operation.edit", R"({"id":")" + id('c', 3) + R"(","cutting":{"rpm":7000}})"));
    CHECK(e.statusOf(j, 3) == OpStatus::Stale);
    e.generated(j, 3);
    CHECK(e.fake.calls == calls);
    j.run(command("cam.operation.edit", R"({"id":")" + id('c', 4) + R"(","cutting":{"rpm":7100}})"));
    CHECK(e.statusOf(j, 3) == OpStatus::UpToDate);

    // First in its setup: the setup's own stock, no simulation.
    j.state = start;
    j.run(command("cam.operation.reorder", R"({"id":")" + id('c', 3) + R"(","index":0})"));
    CHECK(e.statusOf(j, 3) == OpStatus::Stale);
    e.generated(j, 3);
    CHECK(e.fake.calls == calls);
    CHECK_FALSE(seenBy(3).slices.has_value());
}

TEST_CASE("rest from earlier operations needs an engine that can simulate", "[cam][rest][engine]")
{
    Job j;
    Env e(false);
    auto r = e.generate(j, 3);
    REQUIRE_FALSE(r);
    CHECK(r.error().code == ErrorCode::InvalidArgument);
    CHECK_THAT(r.error().message, ContainsSubstring("cannot simulate"));
    e.generated(j, 4); // without rest: as before
}
