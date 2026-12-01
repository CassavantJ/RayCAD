// Feature gap 10: fine and back boring in the drilling operation, and the helical bore operation, on the kernel-built
// golden block (drill_test_util.h goldenBlock; the hole at (15, 15) is a 6.6 mm through hole, 20 mm deep).
#include "drill_test_util.h"

#include "cam/ops/helicalbore.h"

#include <ray/post.h>
#include <ray/sim.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <iostream>
#include <limits>

using namespace ray;
using namespace ray::cam;
using namespace ray::cam::test;

namespace {

const kernel::Shape& block()
{
    static const kernel::Shape s = goldenBlock();
    return s;
}

Case boreCase(const std::string& params, lib::Tool t)
{
    Case c;
    c.op = drillOp(params, 900, 60);
    c.tool = std::move(t);
    c.geom = geometryOn(block(), {holeFace(block(), 15, 15)});
    return c;
}

} // namespace

TEST_CASE("fine boring: one G76 move with the shift in cyclePeck", "[cam][drill][gap10]")
{
    const Case c = boreCase(R"({"cycle":"fineBore","shift":0.3,"dwell":0.2})", tool(lib::ToolType::BoringBar, 6, 0));
    auto plan = c.plan();
    REQUIRE(plan);
    auto p = c.generate();
    REQUIRE(p);
    (void)c.path(); // and the toolpath invariant checker passes it
    int holes = 0;
    for (const Move& m : p->moves) {
        if (m.kind == MoveKind::CycleFineBore) {
            ++holes;
            CHECK(m.cyclePeck == toNm(0.3));
            CHECK(m.z < m.cycleTop);
            CHECK(m.cycleTop <= m.cycleRetract);
            CHECK(m.cycleDwellMs == 200);
        }
    }
    CHECK(holes == 1);
    auto bad = boreCase(R"({"cycle":"fineBore","shift":0.3})", tool(lib::ToolType::Drill, 6, 118)).validate();
    CHECK_FALSE(bad);
}

TEST_CASE("back boring: down through the hole, cut up, levels in cam.h's order", "[cam][drill][gap10]")
{
    const Case c = boreCase(R"({"cycle":"backBore","shift":1,"backBoreDepth":4,"backBoreBelow":3})",
                            tool(lib::ToolType::BoringBar, 10, 0));
    auto p = c.generate();
    REQUIRE(p);
    (void)c.path(); // and the toolpath invariant checker passes it
    bool found = false;
    for (const Move& m : p->moves) {
        if (m.kind != MoveKind::CycleBackBore)
            continue;
        found = true;
        CHECK(m.z == toNm(-3));       // 3 mm below the exit at Z0
        CHECK(m.cycleTop == toNm(4)); // 4 mm up from the exit
        CHECK(m.cycleRetract == m.cycleClearance);
        CHECK(m.cycleReturn == CycleReturn::Initial);
        CHECK(m.cyclePeck == toNm(1));
    }
    CHECK(found);
    // The backplot draws it: down, a feed up, out.
    const sim::Backplot bp = sim::buildBackplot(*p, Xform::identity(), 0.01);
    bool up = false;
    for (std::size_t v = 1; v < bp.lineVertices.size(); ++v) {
        const auto& a = bp.lineVertices[v - 1];
        const auto& b = bp.lineVertices[v];
        if (b.kind == static_cast<std::uint8_t>(MoveKind::Linear) && b.z > a.z)
            up = true;
    }
    CHECK(up);
}

TEST_CASE("fine and back boring through every shipped post", "[cam][drill][gap10][post]")
{
    auto fine =
        boreCase(R"({"cycle":"fineBore","shift":0.3,"dwell":0.2})", tool(lib::ToolType::BoringBar, 6, 0)).generate();
    auto back = boreCase(R"({"cycle":"backBore","shift":1,"backBoreDepth":4,"backBoreBelow":3})",
                         tool(lib::ToolType::BoringBar, 10, 0))
                    .generate();
    REQUIRE(fine);
    REQUIRE(back);
    Setup setup;
    setup.name = "Op 1";
    setup.programNumber = 1010;
    setup.wcs.workOffset = 1;
    const lib::Tool fineTool = tool(lib::ToolType::BoringBar, 6, 0);
    const lib::Tool backTool = tool(lib::ToolType::BoringBar, 10, 0);
    const lib::Holder holder{{}, "ER32", "", {}, 60, "", ""};
    Operation fineOp = drillOp(R"({"cycle":"fineBore","shift":0.3,"dwell":0.2})", 900, 60);
    fineOp.name = "Fine bore";
    fineOp.tool.toolNumber = fineOp.tool.lengthOffset = 1;
    Operation backOp = drillOp(R"({"cycle":"backBore","shift":1,"backBoreDepth":4,"backBoreBelow":3})", 900, 60);
    backOp.name = "Back bore";
    backOp.tool.toolNumber = backOp.tool.lengthOffset = 2;
    const std::string dir = std::string(RAY_POST_TEST_DIR) + "/../../../resources/library/posts/";
    struct Expect {
        const char* post;
        const char* dialect;
        const char* fineCode;
        const char* backCode;
    };
    for (const Expect& e :
         {Expect{"fanuc", "fanuc", "G76", "G87"}, Expect{"haas-ngc", "haas-ngc", "G76", "G77"},
          Expect{"haas-classic", "haas-classic", "G76", "G77"}, Expect{"mazak-smooth", "mazak-smooth", "G76", "G87"},
          Expect{"mazak-matrix", "mazak-matrix", "G76", "G87"},
          Expect{"generic-iso", "generic-iso", nullptr, nullptr}}) {
        lib::MachineDef mill = machine();
        mill.name = "Test mill";
        mill.controlDialect = e.dialect;
        post::PostJob job;
        job.setup = &setup;
        job.machine = &mill;
        job.outputUnits = UnitSystem::Metric;
        job.documentName = "gap10";
        job.sections = {post::PostSection{&fineOp, &*fine, &fineTool, &holder},
                        post::PostSection{&backOp, &*back, &backTool, &holder}};
        auto engine = post::makeQuickJsPostEngine();
        REQUIRE(engine);
        JobContext ctx;
        auto out = engine->run(dir + e.post + ".post.js", job, ctx);
        INFO(e.post);
        if (e.fineCode == nullptr) {
            REQUIRE_FALSE(out);
            CHECK(out.error().message.find("fine boring") != std::string::npos);
            continue;
        }
        if (!out) {
            FAIL(out.error().message);
        }
        CHECK(out->text.find(e.fineCode) != std::string::npos);
        CHECK(out->text.find(e.backCode) != std::string::npos);
        // The cycle blocks, for the record (run with -s): every line naming the cycle codes.
        std::string lines;
        std::size_t at = 0;
        while (at < out->text.size()) {
            const std::size_t end = out->text.find('\n', at);
            const std::string line = out->text.substr(at, end == std::string::npos ? std::string::npos : end - at);
            if (line.find(e.fineCode) != std::string::npos || line.find(e.backCode) != std::string::npos)
                lines += line + "\n";
            at = end == std::string::npos ? out->text.size() : end + 1;
        }
        for (const std::string& w : out->warnings)
            lines += "  warning: " + w + "\n";
        std::cout << e.post << ":\n" << lines; // the record of what each post writes
    }
}

TEST_CASE("helical bore: a helix to depth, a flat circle, a finishing helix up", "[cam][helicalbore][gap10]")
{
    Case c;
    c.op = drillOp(R"({"finishPass":true,"finishAllowance":0.2,"pitch":1})", 6000, 500);
    c.op.type = "helicalbore";
    c.tool = tool(lib::ToolType::FlatEndMill, 4, 0, 30);
    c.geom = geometryOn(block(), {holeFace(block(), 15, 15)});
    JobContext ctx;
    auto plan = ops::planHelicalBore(c.input(), ctx);
    REQUIRE(plan);
    const Toolpath& p = plan->path;
    // Tool centre radii: finished (6.6 - 4) / 2 = 1.3, roughing 1.1.
    const Nm cx = toNm(15), cy = toNm(15);
    Nm lowest = std::numeric_limits<Nm>::max();
    bool rough = false, finish = false;
    for (const Move& m : p.moves) {
        if (m.kind != MoveKind::ArcCCW && m.kind != MoveKind::ArcCW)
            continue;
        CHECK(m.kind == MoveKind::ArcCCW); // climb
        CHECK(m.i == cx);
        CHECK(m.j == cy);
        const Nm r = m.x > cx ? m.x - cx : cx - m.x;
        rough = rough || r == toNm(1.1);
        finish = finish || r == toNm(1.3);
        lowest = std::min(lowest, m.z);
    }
    CHECK(rough);
    CHECK(finish);
    CHECK(lowest == toNm(-1));                // the exit at Z0 less the 1 mm breakthrough
    CHECK(p.moves.back().z == toNm(20 + 15)); // up to the clearance
    // The toolpath invariant checker, with the rules the drilling tests use.
    invariants::ToolpathRules rules;
    rules.rpm = c.op.cutting.spindleRpm;
    rules.stock = c.geom.stockBounds;
    rules.rapidFloorZ = toNm(c.geom.stockBounds.max.z);
    rules.floorZ = toNm(c.geom.stockBounds.min.z) - toNm(10);
    rules.axes = c.machine.axes;
    rules.wcsInMachine = Vec3{100, 100, -400};
    const auto broken = invariants::checkToolpath(p, rules);
    for (const auto& v : broken)
        UNSCOPED_INFO("move " << v.move << ": " << v.rule);
    CHECK(broken.empty());
    // A fixture (a clamp beside the hole) reaching above the clearance height is refused, as the tool travels at that
    // height; one below it is fine.
    const auto clamp = [](double top) {
        auto s = kernel::makeBox(Vec3{30, 0, 20}, Vec3{40, 10, top});
        REQUIRE(s);
        return *s;
    };
    c.geom.fixtureShapes = {clamp(50)};
    const auto high = ops::planHelicalBore(c.input(), ctx);
    REQUIRE_FALSE(high);
    CHECK(high.error().message.find("below the top of the stock, the part or a fixture (Z50)") != std::string::npos);
    c.geom.fixtureShapes = {clamp(30)};
    CHECK(ops::planHelicalBore(c.input(), ctx));
    c.geom.fixtureShapes.clear();
    // Too big a tool is refused.
    c.tool = tool(lib::ToolType::FlatEndMill, 8, 0, 30);
    CHECK_FALSE(ops::planHelicalBore(c.input(), ctx));
}
