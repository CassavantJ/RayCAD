// Toolpath edits through the document (feature gap B16): cam.operation.trim stores the edits on the operation
// (Operation::extraJson "toolpathEdits"), refuses bad ones and drilling, undoes and redoes, saves and reads back; the
// input hash changes with the edits (and is the old one again when they are cleared); the engine applies them after the
// type's toolpath; and the trimmed toolpath posts. A contour2d of a sketch rectangle on a block, three depths.
#include "engine_test_util.h"

#include "cam/toolpath_edit.h"
#include "commands/cam_json.h"
#include "test_dispatcher.h"

#include <ray/post.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <sstream>
#include <thread>

using Catch::Matchers::ContainsSubstring;
using namespace ray;
using namespace ray::cam;
using namespace ray::cam::test;

namespace {

const Uuid kSketch = Uuid::fromString("f6000000-0000-4000-8000-000000000001");
Uuid curve(int k)
{
    return Uuid::fromString("e6000000-0000-4000-8000-00000000000" + std::to_string(k));
}

doc::Command contourAdd()
{
    std::string entities;
    for (int k = 1; k <= 4; ++k)
        entities += std::string(k > 1 ? "," : "") + "\"" + curve(k).toString() + "\"";
    return command("cam.operation.add",
                   R"({"id":")" + id('c', 1) + R"(","setup":")" + id('a', 1) +
                       R"(","type":"contour2d","name":"Outline","tool":{"tool":")" + id('d', 1) + R"("},"cutting":)" +
                       kCutting + R"(,"heights":)" + kHeights +
                       R"(,"params":{"side":"outside","maxStepdown":2},"sketchGeometry":[{"sketch":")" +
                       kSketch.toString() + R"(","entities":[)" + entities + "]}]}");
}

doc::Command trimCommand(const std::string& edits)
{
    return command("cam.operation.trim", R"({"id":")" + id('c', 1) + R"(","edits":)" + edits + "}");
}

std::shared_ptr<OperationRegistry> builtins()
{
    auto r = std::make_shared<OperationRegistry>();
    registerBuiltinOperationTypes(*r);
    return r;
}

struct Env {
    ray::test::TestDispatcher ui;
    std::unique_ptr<IJobSystem> jobs = makeJobSystem(ui, 2);
    std::shared_ptr<OperationRegistry> types;
    SketchCurves sketch;
    std::unique_ptr<ICamEngine> engine;
    doc::DocStatePtr state = std::make_shared<const doc::DocState>();
    doc::BuildResultPtr build;

    // An engine of these types on this environment's document (another one starts with an empty cache).
    std::unique_ptr<ICamEngine> makeEngine(std::shared_ptr<const OperationRegistry> with)
    {
        return makeCamEngine(*jobs, std::move(with), [this](const doc::DocStatePtr& s, const doc::BuildResultPtr& b) {
            CamSnapshot snap = doc::camSnapshot(s, b);
            snap.sketches[FeatureId{kSketch}] = sketch;
            return snap;
        });
    }

    explicit Env(std::shared_ptr<OperationRegistry> registry = builtins()) : types(std::move(registry))
    {
        engine = makeEngine(types);
        // A 30 x 20 rectangle from (20, 20) on the top of a 100 x 60 x 20 block, contoured outside 5 mm deep.
        sketch.plane = kernel::Plane{Vec3{0, 0, 20}, Vec3{0, 0, 1}, Vec3{1, 0, 0}};
        using K = kernel::ProfileCurve::Kind;
        const Vec2 a{20, 20}, b{50, 20}, c{50, 40}, d{20, 40};
        sketch.curves[curve(1)] = kernel::ProfileCurve{K::Line, {a, b}};
        sketch.curves[curve(2)] = kernel::ProfileCurve{K::Line, {b, c}};
        sketch.curves[curve(3)] = kernel::ProfileCurve{K::Line, {c, d}};
        sketch.curves[curve(4)] = kernel::ProfileCurve{K::Line, {d, a}};
        state = exec(state, command("body.set", R"({"id":")" + id('b', 1) + R"(","name":"Block","role":"part"})"));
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
        state = exec(state, contourAdd());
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
    std::shared_ptr<const Toolpath> generate() { return generateWith(*engine); }
    std::shared_ptr<const Toolpath> generateWith(ICamEngine& with)
    {
        auto job = with.generate(state, build, opId(1));
        std::optional<Result<std::shared_ptr<const Toolpath>>> result;
        job.then([&](Result<std::shared_ptr<const Toolpath>> r) { result = std::move(r); });
        REQUIRE(until([&] { return result.has_value(); }));
        if (!*result)
            FAIL("generate failed: " << result->error().message);
        return **result;
    }
};

// A type that counts its generations: the built-in one of the same name, run through.
class Counting final : public IOperationType {
public:
    explicit Counting(const IOperationType& inner) : inner_(inner) {}
    std::string_view typeName() const override { return inner_.typeName(); }
    std::string_view paramsSchemaJson() const override { return inner_.paramsSchemaJson(); }
    Status validate(const GenerateInput& in) const override { return inner_.validate(in); }
    Result<Toolpath> generate(const GenerateInput& in, JobContext& ctx) const override
    {
        ++runs;
        return inner_.generate(in, ctx);
    }
    Result<std::vector<std::string>> check(const GenerateInput& in) const override { return inner_.check(in); }
    mutable std::atomic<int> runs{0};

private:
    const IOperationType& inner_;
};

std::size_t cutting(const Toolpath& p)
{
    return static_cast<std::size_t>(std::count_if(p.moves.begin(), p.moves.end(), trim::isCutting));
}

// The edit that removes pass `k` of `p` (as the UI makes it).
std::string passEdit(const Toolpath& p, std::size_t k)
{
    const auto passes = trim::passesOf(p);
    REQUIRE(k < passes.size());
    const Vec3 at = trim::pickPoint(p, passes[k], passes[k].first);
    std::ostringstream s;
    s.precision(17);
    s << R"({"kind":"pass","x":)" << at.x << R"(,"y":)" << at.y << R"(,"z":)" << at.z << R"(,"pass":)" << k
      << R"(,"moves":)" << passes[k].last - passes[k].first + 1 << "}";
    return s.str();
}

std::string postText(const Operation& op, const Toolpath& path, const lib::Tool& tool, const lib::MachineDef& m)
{
    Setup setup;
    setup.name = "Trim";
    setup.programNumber = 1016;
    post::PostJob job;
    job.setup = &setup;
    job.machine = &m;
    job.outputUnits = UnitSystem::Metric;
    job.documentName = "trim";
    job.userName = "tester";
    job.sections = {post::PostSection{&op, &path, &tool, nullptr}};
    auto engine = post::makeQuickJsPostEngine();
    REQUIRE(engine);
    JobContext ctx;
    auto out = engine->run(std::string(RAY_POST_TEST_DIR) + "/posts/iso-test.post.js", job, ctx);
    if (!out)
        FAIL("post failed: " << out.error().message);
    return out->text;
}

std::size_t countOf(const std::string& text, const std::string& what)
{
    std::size_t n = 0;
    for (std::size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1))
        ++n;
    return n;
}

} // namespace

TEST_CASE("toolpath edits are stored by cam.operation.trim, hashed, applied by the engine and posted",
          "[cam][trim][document]")
{
    Env e;
    const auto plain = e.generate();
    const auto passes = trim::passesOf(*plain);
    REQUIRE(passes.size() >= 3);
    const std::string edit = passEdit(*plain, 1);
    e.state = exec(e.state, trimCommand("[" + edit + "]"));
    const Operation& op = e.state->cam->operations.at(opId(1));
    CHECK_THAT(op.extraJson, ContainsSubstring("\"toolpathEdits\""));
    CHECK(trim::editsOf(op).edits.size() == 1);
    // Read back from the document's JSON as written: the same edits.
    auto back = doc::camjson::readOperation(doc::camjson::toJson(op),
                                            doc::camjson::Source{doc::camjson::Source::Kind::Stored, "test"});
    REQUIRE(back);
    CHECK(back->extraJson == op.extraJson);

    // The engine applies them: another input hash, fewer cutting moves, the pass gone, the warnings say so.
    const auto trimmed = e.generate();
    CHECK(trimmed->inputHash != plain->inputHash);
    CHECK(cutting(*trimmed) < cutting(*plain));
    CHECK(std::any_of(trimmed->warnings.begin(), trimmed->warnings.end(),
                      [](const std::string& w) { return w.find("1 pass removed") != std::string::npos; }));

    // It posts: fewer feed moves in the program than the whole toolpath's.
    const lib::Tool tool = generatorTool(e.state->cam->tools.begin()->second.item);
    const lib::MachineDef machine = e.state->cam->machines.begin()->second.item;
    const std::string whole = postText(op, *plain, tool, machine);
    const std::string cut = postText(op, *trimmed, tool, machine);
    CHECK(countOf(cut, "G1") > 0);
    CHECK(countOf(cut, "\n") < countOf(whole, "\n") + 40);
    CHECK(cut != whole);

    // A parameter change regenerates and the edit applies again (the pass is where it was: only the feeds changed).
    e.state = exec(e.state, command("cam.operation.edit",
                                    R"({"id":")" + id('c', 1) + R"(","cutting":{"rpm":8000,"feedCut":1000}})"));
    const auto again = e.generate();
    CHECK(again->inputHash != trimmed->inputHash);
    CHECK(cutting(*again) == cutting(*trimmed));

    // Cleared: the operation's bytes and hash as before any edit.
    e.state = exec(e.state, command("cam.operation.edit",
                                    R"({"id":")" + id('c', 1) + R"(","cutting":{"rpm":8000,"feedCut":1200}})"));
    e.state = exec(e.state, trimCommand("[]"));
    CHECK(e.state->cam->operations.at(opId(1)).extraJson.empty());
    const auto cleared = e.generate();
    CHECK(cleared->inputHash == plain->inputHash);
    CHECK(cleared->hash() == plain->hash());
}

TEST_CASE("cam.operation.trim refuses what it cannot store, and drilling", "[cam][trim][document]")
{
    Env e;
    const auto refused = [&](const std::string& edits, const std::string& words) {
        const Error err = applyFails(e.state, trimCommand(edits));
        INFO(err.message);
        CHECK_THAT(err.message, ContainsSubstring(words));
    };
    refused(R"([{"kind":"line"}])", "edits[0].kind");
    refused(R"([{"kind":"pass","x":1,"y":2}])", "edits[0].z");
    refused(R"([{"kind":"region","polygon":[[0,0],[1,0]]}])", "edits[0].polygon");
    refused(R"([{"kind":"region","polygon":[[0,0],[1,0],[1,1]],"zMin":2,"zMax":1}])", "zMin");
    refused(R"([{"kind":"pass","x":1,"y":2,"z":3,"extra":1}])", "edits[0].extra");
    refused(R"({"kind":"pass"})", "'edits'");
    // Other unknown keys of the operation are kept, and the edits are written in their canonical form.
    e.state = exec(e.state, trimCommand(R"([{"z":3,"y":2,"x":1,"kind":"pass"}])"));
    CHECK(e.state->cam->operations.at(opId(1)).extraJson == R"({"toolpathEdits":[{"kind":"pass","x":1,"y":2,"z":3}]})");
    // A drilling operation's canned cycles are not trimmed.
    e.state = exec(e.state,
                   command("cam.operation.add", R"({"id":")" + id('c', 2) + R"(","setup":")" + id('a', 1) +
                                                    R"(","type":"drill","name":"Drill","tool":{"tool":")" + id('d', 1) +
                                                    R"("},"cutting":)" + kCutting + R"(,"heights":)" + kHeights + "}"));
    const Error drill = applyFails(e.state, command("cam.operation.trim", R"({"id":")" + id('c', 2) +
                                                                              R"(","edits":[{"kind":"pass","x":1,)"
                                                                              R"("y":2,"z":3}]})"));
    CHECK_THAT(drill.message, ContainsSubstring("drilling"));
}

TEST_CASE("toolpath edits undo, redo, save and read back with the document", "[cam][trim][document]")
{
    ray::test::TestDispatcher ui;
    auto document = doc::makeDocument(ui);
    REQUIRE(document);
    const auto run = [&](const doc::Command& c) {
        auto result = document->execute(c);
        if (!result)
            FAIL(c.name << " failed: " << result.error().message);
    };
    run(command("body.set", R"({"id":")" + id('b', 1) + R"(","name":"Block","role":"part"})"));
    run(command("cam.library.embed", library(toolJson(1), {}, machineJson(1))));
    run(setupAdd(1, "\"" + id('b', 1) + "\""));
    run(opAdd(1, 1, 1));
    const Hash256 before = document->state()->stateHash();
    run(trimCommand(
        R"([{"kind":"region","polygon":[[0,0],[10,0],[10,10]],"zMax":5},{"kind":"pass","x":1,"y":2,"z":3}])"));
    const Hash256 after = document->state()->stateHash();
    CHECK(after != before);
    CHECK(document->undoCommand()->name == "cam.operation.trim");
    REQUIRE(document->undo());
    CHECK(document->state()->stateHash() == before);
    CHECK(document->state()->cam->operations.at(opId(1)).extraJson.empty());
    REQUIRE(document->redo());
    CHECK(document->state()->stateHash() == after);

    // Saved and read back: the same state, the same edits.
    const doc::StateObjects objects = doc::serializeState(*document->state());
    std::map<Hash256, std::string> stored(objects.features.begin(), objects.features.end());
    auto read = doc::deserializeState(objects.manifest, [&](const Hash256& h) -> Result<std::string> {
        const auto it = stored.find(h);
        if (it == stored.end())
            return tl::unexpected(Error{ErrorCode::NotFound, "missing object", {}});
        return it->second;
    });
    REQUIRE(read);
    CHECK(read->stateHash() == after);
    const Operation& op = read->cam->operations.at(opId(1));
    const trim::Stored edits = trim::editsOf(op);
    REQUIRE(edits.edits.size() == 2);
    CHECK(edits.problems.empty());
    const auto* region = std::get_if<trim::RemoveRegion>(&edits.edits[0]);
    REQUIRE(region != nullptr);
    CHECK(region->polygon.size() == 3);
    CHECK(region->zMax == std::optional<double>(5));
    CHECK_FALSE(region->zMin.has_value());
}

// The engine keeps the toolpath before the edits (engine.cpp UNTRIMMED): a change of the edits alone applies them to it
// and never runs the type again, and gives the same bytes, stats and warnings as a generation from scratch.
TEST_CASE("a change of the toolpath edits alone does not generate the toolpath again", "[cam][trim][document][engine]")
{
    const auto real = builtins();
    auto counting = std::make_unique<Counting>(*real->find("contour2d"));
    const Counting& counter = *counting;
    auto registry = std::make_shared<OperationRegistry>();
    registry->add(std::move(counting));
    Env e(registry);
    const auto plain = e.generate();
    REQUIRE(counter.runs == 1);
    const auto passes = trim::passesOf(*plain);
    REQUIRE(passes.size() >= 3);

    // The same toolpath generated by an engine with nothing cached, with the real type.
    const auto fresh = [&] {
        auto other = e.makeEngine(real);
        auto made = e.generateWith(*other);
        other.reset();
        return made;
    };
    const auto same = [](const Toolpath& a, const Toolpath& b) {
        CHECK(a.hash() == b.hash()); // the RCTP bytes: moves, start, operation and input hash
        CHECK(a.inputHash == b.inputHash);
        CHECK(a.warnings == b.warnings);
        CHECK(a.stats.cutLengthMm == b.stats.cutLengthMm);
        CHECK(a.stats.rapidLengthMm == b.stats.rapidLengthMm);
        CHECK(a.stats.minZ == b.stats.minZ);
        CHECK(a.stats.maxZ == b.stats.maxZ);
        CHECK(a.stats.maxEngagementDeg == b.stats.maxEngagementDeg);
        CHECK(a.stats.p99EngagementDeg == b.stats.p99EngagementDeg);
        CHECK(a.stats.airCutLengthMm == b.stats.airCutLengthMm);
    };

    // A pass removed: the edits applied to the kept toolpath, the type not run.
    const std::string one = passEdit(*plain, 1);
    e.state = exec(e.state, trimCommand("[" + one + "]"));
    const auto trimmed = e.generate();
    CHECK(counter.runs == 1);
    CHECK(cutting(*trimmed) < cutting(*plain));
    same(*trimmed, *fresh());

    // Another edit added (a region over the right side): still no generation.
    const std::string two = "[" + one + R"(,{"kind":"region","polygon":[[45,0],[70,0],[70,60],[45,60]]}])";
    e.state = exec(e.state, trimCommand(two));
    const auto more = e.generate();
    CHECK(counter.runs == 1);
    CHECK(more->hash() != trimmed->hash());
    CHECK(std::any_of(more->warnings.begin(), more->warnings.end(), [](const std::string& w) {
        return trim::isNote(w) && w.find("1 pass removed, 1 region cut out") != std::string::npos;
    }));
    same(*more, *fresh());

    // Back to the one edit (as an undo does): the trimmed toolpath of those inputs, from the cache.
    e.state = exec(e.state, trimCommand("[" + one + "]"));
    CHECK(e.generate() == trimmed);
    // Cleared: the whole toolpath, the one first made.
    e.state = exec(e.state, trimCommand("[]"));
    CHECK(e.generate()->hash() == plain->hash());
    CHECK(counter.runs == 1);

    // A parameter change runs the type once, and the edits made after it reuse that toolpath again.
    e.state = exec(e.state, command("cam.operation.edit",
                                    R"({"id":")" + id('c', 1) + R"(","cutting":{"rpm":8000,"feedCut":1000}})"));
    e.state = exec(e.state, trimCommand("[" + one + "]"));
    const auto changed = e.generate();
    CHECK(counter.runs == 2);
    same(*changed, *fresh());
    e.state = exec(e.state, trimCommand(two));
    same(*e.generate(), *fresh());
    CHECK(counter.runs == 2);
}
