// A section whose toolpath has no moves (a rest operation with nothing left to cut, gap A2: an empty toolpath with a
// warning, never an error) downstream: every shipped post leaves it out (no tool change, no spindle start, no move to
// its start for nothing), its program the same text as the program without it, with a warning naming it and the line
// map keeping the other sections' indices; the setup sheet says it has no moves; the cycle time counts no tool change
// and no time for it.
#include "engine.h"
#include "post_test_util.h"
#include "setupsheet.h"
#include "shipped_matrix.h"

#include <ray/cam.h>
#include <ray/post.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <vector>

using namespace ray;
using namespace ray::post;
using namespace ray::post::test;
using namespace ray::post::test::shipped;
using Catch::Matchers::ContainsSubstring;

namespace {

// Face with T1, [an empty rest operation with T2,] a contour with T3.
Program program(bool withEmpty)
{
    Program p = titled(3101, "Empty rest");
    {
        cam::Toolpath& t =
            millSection(p, "Face top", 1, makeTool("50 mm face mill", lib::ToolType::FaceMill, 50, 5), 2500);
        t.moves.push_back(rapid(-mm(30), mm(12), mm(25)));
        t.moves.push_back(rapid(-mm(30), mm(12), mm(2)));
        t.moves.push_back(linear(-mm(30), mm(12), 0, mmPerMin(400), cam::MoveRole::Plunge));
        t.moves.push_back(linear(mm(80), mm(12), 0, mmPerMin(1200)));
        t.moves.push_back(rapid(mm(80), mm(12), mm(25)));
    }
    if (withEmpty) {
        // As the rest operations give it: no moves, starting at the clearance height.
        millSection(p, "Rest corners", 2, endMill(3, "3 mm end mill"), 12000);
        p.ops.back().type = "adaptive2d";
        p.ops.back().paramsJson = R"({"restMachining":"previous"})";
        p.paths.back().warnings.push_back("Rest machining: nothing is left for the 3 mm flat end mill to cut");
    }
    {
        cam::Toolpath& t = millSection(p, "Contour", 3, endMill(10, "10 mm end mill"), 6000);
        t.moves.push_back(rapid(-mm(10), -mm(10), mm(25)));
        t.moves.push_back(rapid(-mm(10), -mm(10), mm(2)));
        t.moves.push_back(linear(-mm(10), -mm(10), -mm(5), mmPerMin(300), cam::MoveRole::Plunge));
        t.moves.push_back(linear(mm(60), -mm(10), -mm(5), mmPerMin(900)));
        t.moves.push_back(rapid(mm(60), -mm(10), mm(25)));
    }
    return p;
}

} // namespace

TEST_CASE("a section without moves is left out of the program by every shipped post", "[post][shipped][empty]")
{
    for (const std::string& post : allPosts()) {
        INFO(post);
        Program with = program(true);
        Program without = program(false);
        with.machine = machineFor(post);
        without.machine = machineFor(post);
        with.properties = without.properties = postProperties(post, "tools");
        const auto a = postRun(post, with, "2026-12-01");
        const auto b = postRun(post, without, "2026-12-01");
        if (!a) {
            FAIL("posting with the empty section failed: " << a.error().message);
        }
        REQUIRE(b);
        CHECK(a->text == b->text);
        REQUIRE_FALSE(a->warnings.empty());
        CHECK_THAT(a->warnings.front(), ContainsSubstring("section 1 (Rest corners) has no moves"));
        // The line map keeps the caller's indices: the contour is section 2 there.
        bool contour = false, rest = false;
        for (const GcodeLineMap& m : a->lineMap) {
            contour = contour || m.sectionIndex == 2;
            rest = rest || m.sectionIndex == 1;
        }
        CHECK(contour);
        CHECK_FALSE(rest);
        for (const GcodeLineMap& m : b->lineMap) {
            CHECK(m.sectionIndex <= 1);
        }
    }
}

TEST_CASE("a section without moves: the setup sheet says so, the cycle time counts nothing for it",
          "[post][setupsheet][empty]")
{
    Program with = program(true);
    Program without = program(false);
    const auto timeOf = [](const Program& p) {
        std::vector<cam::CycleTimeOperation> ops;
        for (std::size_t i = 0; i < p.ops.size(); ++i) {
            ops.push_back(cam::CycleTimeOperation{&p.paths[i], p.ops[i].tool.toolNumber});
        }
        return cam::estimateCycleTime(ops, p.machine);
    };
    const cam::CycleTime tw = timeOf(with), to = timeOf(without);
    CHECK(tw.toolChanges == to.toolChanges);
    CHECK(tw.totalSec == to.totalSec);
    REQUIRE(tw.operations.size() == 3);
    CHECK(tw.operations[1].totalSec == 0);
    CHECK(tw.operations[1].toolChanges == 0);

    PostJob job = with.job();
    job.fixedDate = "2026-12-01";
    SetupSheetInput input;
    input.job = &job;
    input.time = tw;
    input.stock = Box3{{0, 0, -11.5}, {120, 80, 0}};
    const auto html = renderSetupSheetHtml(input);
    REQUIRE(html);
    CHECK_THAT(*html, ContainsSubstring("no moves: nothing to cut, left out of the program"));
}
