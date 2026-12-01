// Duplicate, copy and paste of operations and setups (gap 5): cam.operation.paste, cam.setup.paste and the arguments
// ray_api/cam_clipboard.h makes for them.
#include "engine_test_util.h"

#include "commands/cam_json.h"

#include <ray_api/cam_clipboard.h>
#include <ray_api/cam_sim.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using Catch::Matchers::ContainsSubstring;
using namespace ray;
using namespace ray::cam;
using namespace ray::cam::test;
namespace cc = ray::api::cam_clipboard;

namespace {

kernel::Shape box(double x, double y, double z)
{
    auto shape = kernel::makeBox(Vec3{0, 0, 0}, Vec3{x, y, z});
    REQUIRE(shape);
    return *shape;
}

doc::BuiltBody built(std::uint64_t feature, const kernel::Shape& shape)
{
    return doc::BuiltBody{shape, naming::nameImported(FeatureId{Uuid::fromString(id('f', feature))}, shape)};
}

// Bodies b1 and b2; setup 1 on b1 with operation 1 on b1's top face, setup 2 on b2, setup 3 on b1 and b2.
struct Fixture {
    doc::DocStatePtr state = std::make_shared<const doc::DocState>();
    doc::BuildResultPtr build;
    std::string topRef;
    std::uint64_t next = 0x100;
    std::function<Uuid()> newId = [this] {
        return Uuid::fromString(id('c', ++next));
    };

    Fixture()
    {
        for (int n = 1; n <= 2; ++n) {
            state = exec(state, command("body.set", R"({"id":")" + id('b', n) + R"(","name":"Body )" +
                                                        std::to_string(n) + R"(","role":"part"})"));
        }
        auto b = std::make_shared<doc::BuildResult>();
        b->bodies[body('b', 1)] = built(1, box(40, 20, 10));
        b->bodies[body('b', 2)] = built(2, box(30, 30, 5));
        build = b;
        const auto snap = doc::camSnapshot(state, build);
        const auto resolver = naming::makeResolver(snap.bodies);
        const kernel::Shape& a = build->bodies.at(body('b', 1)).shape;
        const auto top = findFace(a, [](const kernel::SurfaceInfo& s) { return s.centroid.z > 9.99; });
        topRef = naming::toJson(resolver->makeRef(body('b', 1), top));
        state = exec(state, command("cam.library.embed", library(toolJson(1), holderJson(1), machineJson(1))));
        state = exec(state, setupAdd(1, "\"" + id('b', 1) + "\""));
        state = exec(state, setupAdd(2, "\"" + id('b', 2) + "\""));
        state = exec(state, setupAdd(3, "\"" + id('b', 1) + "\",\"" + id('b', 2) + "\""));
        state = exec(state, opAdd(1, 1, 1, "[" + topRef + "]", R"({"mode":"plain","depth":3})", {},
                                  R"(,"holder":")" + id('e', 1) + "\""));
    }

    Result<Hash256> hashOf(const OperationId& op) const
    {
        const auto snap = doc::camSnapshot(state, build);
        const auto resolver = naming::makeResolver(snap.bodies);
        return operationInputHash(snap, *resolver, op);
    }

    const Setup& setup(std::uint64_t n) const
    {
        for (const Setup& s : state->cam->setups) {
            if (s.id.value == Uuid::fromString(id('a', n))) {
                return s;
            }
        }
        FAIL("no setup " << n);
        return state->cam->setups.front();
    }

    SetupId setupId(std::uint64_t n) const { return SetupId{Uuid::fromString(id('a', n))}; }

    doc::DocStatePtr paste(const cc::Clip& clip, std::uint64_t setupN, std::optional<std::size_t> at)
    {
        auto p = cc::pasteOperations(*state, clip, setupId(setupN), at, newId);
        REQUIRE(p);
        return exec(state, command(p->command, p->argsJson));
    }
};

} // namespace

TEST_CASE("copy names count on", "[cam][clipboard]")
{
    CHECK(cc::copyName("Pocket", {}) == "Pocket (2)");
    CHECK(cc::copyName("Pocket", {"Pocket (2)"}) == "Pocket (3)");
    CHECK(cc::copyName("Pocket (2)", {"Pocket (2)"}) == "Pocket (3)");
    CHECK(cc::copyName("Drill (M6)", {}) == "Drill (M6) (2)");
}

TEST_CASE("an operation duplicated in place is a copy after it with a new id and name", "[cam][clipboard]")
{
    Fixture f;
    const OperationId original = opId(1);
    auto clip = cc::copyOperations(*f.state, std::vector<OperationId>{original});
    REQUIRE(clip);
    f.state = f.paste(*clip, 1, 1);
    const Setup& s = f.setup(1);
    REQUIRE(s.operations.size() == 2);
    CHECK(s.operations[0] == original);
    const Operation& copy = f.state->cam->operations.at(s.operations[1]);
    const Operation& op = f.state->cam->operations.at(original);
    CHECK(copy.id != original);
    CHECK(copy.name == "Op 1 (2)");
    CHECK(copy.type == op.type);
    CHECK(copy.paramsJson == op.paramsJson);
    CHECK(copy.tool.tool == op.tool.tool);
    CHECK(copy.tool.holder == op.tool.holder);
    CHECK(copy.heights.bottom == op.heights.bottom);
    CHECK(copy.geometry.size() == 1);
    // Same inputs as the original: the engine generates the same toolpath for it.
    auto a = f.hashOf(original);
    auto b = f.hashOf(copy.id);
    REQUIRE(a);
    REQUIRE(b);
    CHECK(*a == *b);
}

TEST_CASE("operations pasted to a setup of another body keep their references, to select again", "[cam][clipboard]")
{
    Fixture f;
    auto clip = cc::copyOperations(*f.state, std::vector<OperationId>{opId(1)});
    REQUIRE(clip);
    // Setup 3 machines b1 too: the reference carries over and resolves.
    f.state = f.paste(*clip, 3, std::nullopt);
    const OperationId inThree = f.setup(3).operations.back();
    CHECK(f.hashOf(inThree));
    // Setup 2 machines only b2: kept as it is, reported broken (never pointed at other geometry).
    f.state = f.paste(*clip, 2, std::nullopt);
    const OperationId inTwo = f.setup(2).operations.back();
    CHECK(f.state->cam->operations.at(inTwo).name == "Op 1 (3)");
    auto hash = f.hashOf(inTwo);
    REQUIRE_FALSE(hash);
    CHECK(hash.error().code == ErrorCode::ReferenceBroken);
    CHECK_THAT(hash.error().message, ContainsSubstring("not on a part body"));
    // Edits that leave the reference alone still work; a new reference on b1 is refused, as for any operation.
    f.state =
        exec(f.state, command("cam.operation.edit", R"({"id":")" + inTwo.value.toString() + R"(","name":"Renamed"})"));
    f.state = exec(f.state, command("cam.setup.edit", R"({"id":")" + id('a', 2) + R"(","name":"Two"})"));
    (void)applyFails(f.state,
                     command("cam.operation.add", R"({"id":")" + id('c', 0x900) + R"(","setup":")" + id('a', 2) +
                                                      R"(","type":"test.op","name":"X","tool":{"tool":")" + id('d', 1) +
                                                      R"("},"cutting":)" + kCutting + R"(,"heights":)" + kHeights +
                                                      R"(,"geometry":[)" + f.topRef + "]}"));
    // Selecting again (no geometry here) makes it generate.
    f.state =
        exec(f.state, command("cam.operation.edit", R"({"id":")" + inTwo.value.toString() + R"(","geometry":[]})"));
    CHECK(f.hashOf(inTwo));
}

TEST_CASE("a cut operation pasted keeps its name; a pasted id must be new", "[cam][clipboard]")
{
    Fixture f;
    auto clip = cc::copyOperations(*f.state, std::vector<OperationId>{opId(1)});
    REQUIRE(clip);
    f.state = exec(f.state, command("cam.operation.remove", R"({"id":")" + id('c', 1) + R"("})"));
    f.state = f.paste(*clip, 1, std::nullopt);
    REQUIRE(f.setup(1).operations.size() == 1);
    CHECK(f.state->cam->operations.at(f.setup(1).operations[0]).name == "Op 1");
    // The same arguments again: the ids are taken now.
    auto again = cc::pasteOperations(*f.state, *clip, f.setupId(1), std::nullopt,
                                     [] { return Uuid::fromString(id('c', 0x101)); });
    REQUIRE(again);
    const Error e = applyFails(f.state, command(again->command, again->argsJson));
    CHECK_THAT(e.message, ContainsSubstring("new operation id"));
}

TEST_CASE("several parts per setup: set by cam.setup.edit, stored only when there are several", "[cam][parts]")
{
    Fixture f;
    const auto stored = [&](const doc::DocStatePtr& s) {
        return doc::json::write(doc::camjson::toJson(s->cam->setups.front()));
    };
    const std::string before = stored(f.state);
    CHECK(before.find("\"parts\"") == std::string::npos);
    // Two more work offsets, each tool on every part.
    f.state = exec(f.state, command("cam.setup.edit", R"({"id":")" + id('a', 1) +
                                                          R"(","parts":{"mode":"offsets","order":"byTool",)"
                                                          R"("copies":[{"workOffset":2,"x":100},{"workOffset":3}]}})"));
    const cam::Setup& s = f.state->cam->setups.front();
    REQUIRE(s.parts.copies.size() == 2);
    CHECK(s.parts.order == PartInstances::Order::ByTool);
    CHECK(partInstances(s).size() == 3);
    CHECK(partInstances(s)[1].dx == toNm(100.0));
    CHECK_FALSE(partInstances(s)[1].translated);
    // Stored and read back the same; not in the operation's input hash.
    auto parsed = doc::json::parse(stored(f.state));
    REQUIRE(parsed);
    auto back = doc::camjson::readSetup(*parsed, doc::camjson::Source{doc::camjson::Source::Kind::Stored, "test"});
    REQUIRE(back);
    CHECK(doc::json::write(doc::camjson::toJson(*back)) == stored(f.state));
    // A grid that is not one; then back to one part: the stored setup is what it was.
    (void)applyFails(
        f.state, command("cam.setup.edit", R"({"id":")" + id('a', 1) + R"(","parts":{"mode":"pattern","countX":2}})"));
    f.state = exec(f.state, command("cam.setup.edit", R"({"id":")" + id('a', 1) +
                                                          R"(","parts":{"mode":"pattern","countX":2,"pitchX":60}})"));
    CHECK(partInstances(f.state->cam->setups.front())[1].translated);
    f.state = exec(
        f.state, command("cam.setup.edit", R"({"id":")" + id('a', 1) + R"(","parts":{"mode":"offsets","copies":[]}})"));
    CHECK(stored(f.state) == before);
}

TEST_CASE("several parts in the simulation: the program and the stock and part repeated, fixtures as modelled",
          "[cam][parts]")
{
    Fixture f;
    f.state =
        exec(f.state, command("cam.setup.edit", R"({"id":")" + id('a', 1) + R"(","fixtureBodies":[")" + id('b', 2) +
                                                    R"("],"parts":{"mode":"pattern","countX":2,"pitchX":60}})"));
    auto path = std::make_shared<cam::Toolpath>();
    path->operation = opId(1);
    cam::Move m{};
    m.kind = cam::MoveKind::Rapid;
    m.x = toNm(5.0);
    m.y = toNm(5.0);
    m.z = toNm(20.0);
    path->moves.push_back(m);
    const std::vector<std::shared_ptr<const cam::Toolpath>> paths{path};
    JobContext ctx;
    api::cam_sim::ProgramOptions one;
    auto a = api::cam_sim::buildSimProgram(f.state, f.build, f.setupId(1), paths, one, ctx);
    REQUIRE(a);
    api::cam_sim::ProgramOptions all;
    all.parts = true;
    auto b = api::cam_sim::buildSimProgram(f.state, f.build, f.setupId(1), paths, all, ctx);
    REQUIRE(b);
    REQUIRE(b->program.toolpaths.size() == 2);
    CHECK(b->program.toolpaths[0] == path);
    CHECK(b->program.toolpaths[1]->moves[0].x == toNm(65.0));
    CHECK(b->program.ops[1] == b->program.ops[0]);
    CHECK(b->program.stockSolid.positions.size() == 2 * a->program.stockSolid.positions.size());
    CHECK(b->program.partSolid.positions.size() == 2 * a->program.partSolid.positions.size());
    CHECK(b->program.fixtureSolids.size() == a->program.fixtureSolids.size()); // not repeated per part
    // The carried stock (parts off, the default) is the first part's only.
    CHECK(a->program.toolpaths.size() == 1);
}

TEST_CASE("a setup duplicated comes with copies of its operations", "[cam][clipboard]")
{
    Fixture f;
    auto clip = cc::copySetup(*f.state, f.setupId(1));
    REQUIRE(clip);
    auto p = cc::pasteSetup(*f.state, *clip, 1, f.newId);
    REQUIRE(p);
    f.state = exec(f.state, command(p->command, p->argsJson));
    REQUIRE(f.state->cam->setups.size() == 4);
    const Setup& copy = f.state->cam->setups[1];
    CHECK(copy.name == "Setup 1 (2)");
    CHECK(copy.partBodies == f.setup(1).partBodies);
    REQUIRE(copy.operations.size() == 1);
    CHECK(copy.operations[0] != opId(1));
    CHECK(f.state->cam->operations.at(copy.operations[0]).name == "Op 1 (2)");
    CHECK(f.hashOf(copy.operations[0]));
}
